#include "radio.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <strings.h>
#include <vector>

#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "application.h"
#include "audio_codec.h"
#include "board.h"
#include "esp_aac_dec.h"
#include "esp_ae_rate_cvt.h"
#include "esp_audio_simple_dec.h"
#include "esp_audio_simple_dec_default.h"
#include "esp_mp3_dec.h"
#include "mcp_server.h"
#include "radio_stations.h"
#include "settings.h"

#define TAG "Radio"

namespace {
constexpr int kCount = sizeof(kRadioStations) / sizeof(kRadioStations[0]);
constexpr size_t kReadSize = 1024;

std::atomic<bool> s_running{false};  // task masih hidup
std::atomic<bool> s_wanted{false};   // pengguna ingin radio menyala
std::atomic<int> s_station{0};
std::atomic<const char*> s_status{""};
std::atomic<int64_t> s_started_us{0};

// Alasan gagal ditampilkan di layar. Font layar hanya huruf besar, angka, ':' '-' '.'
char s_error[32] = "";

void Fail(const char* reason) {
    std::snprintf(s_error, sizeof(s_error), "%s", reason);
    s_status = s_error;
    ESP_LOGW(TAG, "%s: %s (heap %u, blok terbesar %u)", kRadioStations[s_station].name, reason,
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
}

void Fail(const char* reason, int value) {
    char text[32];
    std::snprintf(text, sizeof(text), "%s %d", reason, value);
    Fail(text);
}

// Dipakai selama satu task radio
struct Player {
    esp_audio_simple_dec_handle_t decoder = nullptr;
    esp_ae_rate_cvt_handle_t resampler = nullptr;
    uint32_t source_rate = 0;
    std::vector<uint8_t> input = std::vector<uint8_t>(kReadSize);
    std::vector<uint8_t> pcm = std::vector<uint8_t>(4608);  // satu frame MP3 stereo
    std::vector<int16_t> out;
    int errors = 0;  // error dekode berturut-turut

    ~Player() { Reset(); }

    void Reset() {
        if (decoder != nullptr) esp_audio_simple_dec_close(decoder);
        if (resampler != nullptr) esp_ae_rate_cvt_close(resampler);
        decoder = nullptr;
        resampler = nullptr;
        source_rate = 0;
    }

    bool Open(bool aac) {
        Reset();
        errors = 0;
        esp_audio_simple_dec_cfg_t cfg = {};
        cfg.dec_type = aac ? ESP_AUDIO_SIMPLE_DEC_TYPE_AAC : ESP_AUDIO_SIMPLE_DEC_TYPE_MP3;
        esp_aac_dec_cfg_t aac_cfg = ESP_AAC_DEC_CONFIG_DEFAULT();
        aac_cfg.aac_plus_enable = false;  // hemat RAM; true = AAC+ penuh
        if (aac) {
            cfg.dec_cfg = &aac_cfg;
            cfg.cfg_size = sizeof(aac_cfg);
        }
        return esp_audio_simple_dec_open(&cfg, &decoder) == ESP_AUDIO_ERR_OK;
    }

    // Ubah ke mono dan sample rate speaker, lalu kirim ke I2S
    bool Play(size_t bytes, const esp_audio_simple_dec_info_t& info) {
        if (info.bits_per_sample != 16 || info.channel < 1 || info.channel > 2) return false;
        auto* codec = Board::GetInstance().GetAudioCodec();
        auto* samples = reinterpret_cast<int16_t*>(pcm.data());
        uint32_t count = bytes / sizeof(int16_t) / info.channel;
        if (info.channel == 2) {
            for (uint32_t i = 0; i < count; ++i) {
                samples[i] = static_cast<int16_t>((samples[2 * i] + samples[2 * i + 1]) / 2);
            }
        }
        const uint32_t target = codec->output_sample_rate();
        if (info.sample_rate == target) {
            out.assign(samples, samples + count);
        } else {
            if (resampler == nullptr || source_rate != info.sample_rate) {
                if (resampler != nullptr) esp_ae_rate_cvt_close(resampler);
                resampler = nullptr;
                esp_ae_rate_cvt_cfg_t cfg = {};
                cfg.src_rate = info.sample_rate;
                cfg.dest_rate = target;
                cfg.channel = 1;
                cfg.bits_per_sample = ESP_AUDIO_BIT16;
                cfg.complexity = 2;
                cfg.perf_type = ESP_AE_RATE_CVT_PERF_TYPE_SPEED;
                esp_ae_rate_cvt_open(&cfg, &resampler);
                if (resampler == nullptr) return false;
                source_rate = info.sample_rate;
            }
            uint32_t produced = 0;
            esp_ae_rate_cvt_get_max_out_sample_num(resampler, count, &produced);
            out.resize(produced);
            esp_ae_rate_cvt_process(resampler, (esp_ae_sample_t)samples, count,
                                    (esp_ae_sample_t)out.data(), &produced);
            out.resize(produced);
        }
        if (!out.empty()) {
            Application::GetInstance().GetAudioService().KeepOutputAlive();
            codec->OutputData(out);
        }
        return true;
    }

    bool Feed(size_t length) {
        esp_audio_simple_dec_raw_t raw = {};
        raw.buffer = input.data();
        raw.len = length;
        while (raw.len > 0) {
            esp_audio_simple_dec_out_t frame = {};
            frame.buffer = pcm.data();
            frame.len = pcm.size();
            const auto result = esp_audio_simple_dec_process(decoder, &raw, &frame);
            if (result == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH && frame.needed_size > pcm.size()) {
                pcm.resize(frame.needed_size);
                continue;
            }
            if (result != ESP_AUDIO_ERR_OK) {
                // Stream langsung sering mulai di tengah frame: lewati, jangan langsung putus
                if (result != ESP_AUDIO_ERR_MEM_LACK && ++errors < 50) break;
                Fail("GAGAL DEKODE", static_cast<int>(result));
                return false;
            }
            if (frame.decoded_size > 0) {
                esp_audio_simple_dec_info_t info = {};
                if (esp_audio_simple_dec_get_info(decoder, &info) != ESP_AUDIO_ERR_OK ||
                    !Play(frame.decoded_size, info)) {
                    Fail("GAGAL AUDIO");
                    return false;
                }
                errors = 0;
                s_status = "MEMUTAR";
            }
            if (raw.consumed == 0 && frame.decoded_size == 0) break;
            raw.buffer += raw.consumed;
            raw.len -= raw.consumed;
        }
        return true;
    }
};

bool KeepPlaying(int station) {
    return s_wanted && s_station == station &&
           Application::GetInstance().GetDeviceState() == kDeviceStateIdle;
}

// Kenali AAC/AAC+ dari header Content-Type balasan server
esp_err_t OnHttpEvent(esp_http_client_event_t* e) {
    if (e->event_id == HTTP_EVENT_ON_HEADER && strcasecmp(e->header_key, "Content-Type") == 0) {
        *static_cast<bool*>(e->user_data) = strncasecmp(e->header_value, "audio/aac", 9) == 0 ||
                                            strncasecmp(e->header_value, "audio/x-aac", 11) == 0;
    }
    return ESP_OK;
}

// Putar satu stasiun sampai dihentikan, diganti, atau sambungan putus
void Stream(Player& player, int station) {
    esp_http_client_config_t cfg = {};
    cfg.url = kRadioStations[station].url;
    cfg.timeout_ms = 7000;
    cfg.buffer_size = 1024;
    cfg.user_agent = "EpinRadio/1.0";
    cfg.crt_bundle_attach = esp_crt_bundle_attach;  // untuk https
    bool aac = false;
    cfg.event_handler = OnHttpEvent;
    cfg.user_data = &aac;
    auto client = esp_http_client_init(&cfg);
    if (client == nullptr) {
        Fail("GAGAL MEMORI");
        return;
    }

    int code = 0;
    const char* error = nullptr;
    for (int hop = 0; hop < 4; ++hop) {
        if (esp_http_client_open(client, 0) != ESP_OK) {
            error = "GAGAL SAMBUNG";  // DNS, port diblokir, atau server mati
            break;
        }
        if (esp_http_client_fetch_headers(client) < 0) {
            error = "GAGAL HEADER";  // server tidak membalas dengan HTTP biasa
            break;
        }
        code = esp_http_client_get_status_code(client);
        if (code != 301 && code != 302 && code != 303 && code != 307 && code != 308) break;
        esp_http_client_set_redirection(client);
        esp_http_client_close(client);
    }

    if (error != nullptr) {
        Fail(error);
    } else if (code != 200) {
        Fail("GAGAL HTTP", code);
    } else if (!player.Open(aac)) {
        Fail("GAGAL MEMORI");
    } else {
        ESP_LOGI(TAG, "Memutar %s, DRAM bebas %u, blok terbesar %u", kRadioStations[station].name,
                 static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                 static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
        int timeouts = 0;
        while (KeepPlaying(station)) {
            const int n = esp_http_client_read(client, reinterpret_cast<char*>(player.input.data()),
                                               player.input.size());
            if (n == -ESP_ERR_HTTP_EAGAIN && ++timeouts < 3) continue;
            if (n <= 0) {
                Fail("GAGAL: PUTUS");
                break;
            }
            timeouts = 0;
            if (!player.Feed(n)) break;
        }
    }
    player.Reset();
    esp_http_client_cleanup(client);
}

// Perubahan mesin audio dan daya dijalankan di task utama
void SetRadioMode(bool on) {
    Application::GetInstance().Schedule([on]() {
        auto& app = Application::GetInstance();
        // Sambungan server harus pulih apa pun keadaan perangkat saat radio berhenti
        if (!on) {
            app.GetAudioService().ResumeFromRadio();
            app.ResumeProtocol();
        }
        if (app.GetDeviceState() != kDeviceStateIdle) return;  // percakapan mengatur sendiri
        auto& audio = app.GetAudioService();
        if (on) {
            // Wake word dimatikan: RAM dipakai dekoder, dan suara radio bisa memicunya
            audio.EnableWakeWordDetection(false);
            audio.ReleaseWakeWordResources();
            // Putuskan MQTT/TLS: tanpa ini RAM tidak cukup untuk dekoder MP3
            app.ResetProtocol();
            audio.SuspendForRadio();
            Board::GetInstance().SetPowerSaveLevel(PowerSaveLevel::PERFORMANCE);
        } else {
            audio.EnableWakeWordDetection(true);
            Board::GetInstance().SetPowerSaveLevel(PowerSaveLevel::LOW_POWER);
        }
    });
}

// Jika diminta lewat suara, tunggu asisten selesai menjawab lalu tutup percakapan
bool WaitForIdle() {
    auto& app = Application::GetInstance();
    bool spoke = false, closing = false;
    for (int ms = 0; s_wanted && ms < 30000; ms += 100) {
        const DeviceState state = app.GetDeviceState();
        if (state == kDeviceStateIdle) return true;
        if (state == kDeviceStateSpeaking) {
            spoke = true;
        } else if (state == kDeviceStateListening && !closing && (spoke || ms > 5000)) {
            app.ToggleChatState();
            closing = true;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return false;
}

void Run() {
    s_status = "MENUNGGU";
    if (!WaitForIdle()) return;
    SetRadioMode(true);
    vTaskDelay(pdMS_TO_TICKS(2500));
    {
        Player player;
        int failures = 0;
        int last = -1;
        while (s_wanted && Application::GetInstance().GetDeviceState() == kDeviceStateIdle) {
            const int station = s_station;
            if (station != last) {
                last = station;
                failures = 0;
                Settings("epin_radio", true).SetInt("stasiun", station);
            }
            if (failures >= 3) {
                s_status = s_error;  // biarkan alasannya terbaca
                for (int ms = 0; ms < 60000 && KeepPlaying(station); ms += 100) vTaskDelay(pdMS_TO_TICKS(100));
                if (s_station == station) break;
                continue;
            }
            s_status = "MENYAMBUNG";
            const int64_t begin = esp_timer_get_time();
            Stream(player, station);
            if (!KeepPlaying(station)) continue;
            // Putus sebelum 30 detik dihitung gagal
            failures = esp_timer_get_time() - begin > 30000000 ? 0 : failures + 1;
            vTaskDelay(pdMS_TO_TICKS(1500));
        }
    }
    SetRadioMode(false);
}

void RadioTask(void*) {
    Run();
    s_wanted = false;
    s_running = false;
    vTaskDelete(nullptr);
}

std::string Lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

__attribute__((noinline)) void AddPlayTool() {
    McpServer::GetInstance().AddTool("self.radio.putar",
        "Memutar radio online Indonesia di perangkat. stasiun: nama stasiun, boleh kosong untuk yang terakhir. "
        "Lihat daftar dengan self.radio.daftar. Jawab sangat singkat setelah memanggil.",
        PropertyList({Property("stasiun", kPropertyTypeString, std::string(""))}),
        [](const PropertyList& p) -> ReturnValue {
            const std::string want = Lower(p["stasiun"].value<std::string>());
            int station = -1;
            for (int i = 0; !want.empty() && i < kCount; ++i) {
                if (Lower(kRadioStations[i].name).find(want) != std::string::npos) {
                    station = i;
                    break;
                }
            }
            if (!want.empty() && station < 0) {
                return std::string("Stasiun tidak ada. Panggil self.radio.daftar.");
            }
            RadioStart(station);
            return std::string("Radio akan diputar setelah jawaban selesai. Klik tombol untuk berhenti.");
        });
}

__attribute__((noinline)) void AddListTool() {
    McpServer::GetInstance().AddTool("self.radio.daftar", "Daftar stasiun radio yang tersedia.", PropertyList(),
        [](const PropertyList&) -> ReturnValue {
            std::string names;
            for (int i = 0; i < kCount; ++i) {
                if (i > 0) names += ", ";
                names += kRadioStations[i].name;
            }
            return names;
        });
}

__attribute__((noinline)) void AddStopTool() {
    McpServer::GetInstance().AddTool("self.radio.stop", "Menghentikan radio.", PropertyList(),
        [](const PropertyList&) -> ReturnValue {
            RadioStop();
            return std::string("Radio dihentikan.");
        });
}
}  // namespace

void RadioInit() {
    esp_mp3_dec_register();
    esp_aac_dec_register();
    esp_audio_simple_dec_register_default();
    AddPlayTool();
    AddListTool();
    AddStopTool();
}

void RadioStart(int station) {
    if (station < 0) station = Settings("epin_radio").GetInt("stasiun", 0);
    s_station = station >= 0 && station < kCount ? station : 0;
    s_started_us = esp_timer_get_time();
    s_wanted = true;
    bool expected = false;
    if (!s_running.compare_exchange_strong(expected, true)) return;
    if (xTaskCreate(RadioTask, "epin_radio", 8192, nullptr, 2, nullptr) != pdPASS) {
        ESP_LOGE(TAG, "Memori tidak cukup untuk radio");
        s_wanted = false;
        s_running = false;
    }
}

void RadioStop() { s_wanted = false; }

void RadioButtonClick() {
    // Klik sisa dari menahan tombol di menu tidak boleh langsung mematikan radio
    if (esp_timer_get_time() - s_started_us > 1000000) RadioStop();
}

void RadioNext() { s_station = (s_station + 1) % kCount; }
bool RadioActive() { return s_wanted; }
const char* RadioName() { return kRadioStations[s_station].name; }
const char* RadioStatus() { return s_status; }
