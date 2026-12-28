#include "epin_game.h"

#include <atomic>
#include <ctime>
#include <string>

#include <esp_log.h>
#include <esp_lvgl_port.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <wifi_manager.h>

#include "application.h"
#include "game_core.h"
#include "mcp_server.h"
#include "radio.h"
#include "settings.h"

#define TAG "EpinGame"

namespace {
esp_lcd_panel_handle_t s_panel = nullptr;
QueueHandle_t s_queue = nullptr;
std::atomic<bool> s_active{false};
GameCore s_core;  // statis: tidak membebani stack task
// Nama di Settings dan perintah suara, urutannya sama dengan GameCore::Game
const char* const kKeys[GameCore::kGames] = {"dino", "flappy", "tumpuk", "snake", "breakout", "meteor"};
GameCore::Mode s_start_mode;
GameCore::Game s_start_game;
EpinDisplay* s_display = nullptr;
uint8_t s_face_fb[1024];
constexpr uint32_t kSleepAfterMs = 60000;  // siaga selama ini = wajah mengantuk
constexpr int kUtcOffsetHours = 7;        // zona waktu jam standby: WIB = 7, WITA = 8, WIT = 9

// Sisa persiapan game yang dibuka dari tombol atau suara
void OpenGame() {
    Settings settings("epin_game");
    for (int i = 0; i < GameCore::kGames; ++i) s_core.best[i] = settings.GetInt(kKeys[i], 0);
    s_core.Open(s_start_mode, s_start_game, esp_random());
}

void SaveBest() {
    Settings settings("epin_game", true);
    const char* key = kKeys[s_core.game];
    if (s_core.best[s_core.game] > settings.GetInt(key, 0)) {
        settings.SetInt(key, s_core.best[s_core.game]);
    }
}

// Wajah yang cocok dengan keadaan perangkat
Face PickFace(DeviceState state, uint32_t idle_ms) {
    if (state == kDeviceStateConnecting) return Face::kPikir;
    const Face emotion = s_display->EmotionFace();
    if (emotion != Face::kNone) return emotion;
    switch (state) {
        case kDeviceStateListening: return s_display->Thinking() ? Face::kPikir : Face::kDengar;
        case kDeviceStateSpeaking:
        case kDeviceStateNotifying: return Face::kBicara;
        default: return idle_ms >= kSleepAfterMs ? Face::kTidur : Face::kSiaga;
    }
}

// Gambar jam standby ke s_core.fb; false jika waktu belum tersinkron dari server
bool DrawStandbyClock() {
    const time_t utc = time(nullptr);
    if (utc < 1700000000) return false;
    const time_t local = utc + kUtcOffsetHours * 3600;
    std::tm now{};
    gmtime_r(&local, &now);

    int bars = 0;
    auto& wifi = WifiManager::GetInstance();
    if (wifi.IsConnected()) {
        const int rssi = wifi.GetRssi();
        bars = rssi >= -65 ? 3 : rssi >= -75 ? 2 : 1;
    }
    s_core.DrawClock(now, bars);
    return true;
}

// Satu-satunya task yang menentukan isi layar: teks asli, jam, wajah, atau game
void ScreenTask(void*) {
    auto& app = Application::GetInstance();
    lv_obj_t* text_screen = nullptr;  // layar asli Xiaozhi
    lv_obj_t* blank_screen = nullptr;
    bool drawing = false;  // true = layar kosong aktif, panel ditulis langsung

    bool playing = false, settled = false, spoke = false, closing = false;
    uint32_t wait_ms = 0, idle_ms = 0, face_frame = 3;
    Face face = Face::kSiaga;
    DeviceState last_state = kDeviceStateUnknown;
    TickType_t wake = xTaskGetTickCount();

    while (true) {
        const DeviceState state = app.GetDeviceState();
        if (state != last_state) {
            if (state != kDeviceStateListening) s_display->StopThinking();
            last_state = state;
            idle_ms = 0;
        }
        const bool system_state =
            state == kDeviceStateUnknown || state == kDeviceStateStarting ||
            state == kDeviceStateWifiConfiguring || state == kDeviceStateActivating ||
            state == kDeviceStateUpgrading || state == kDeviceStateAudioTesting ||
            state == kDeviceStateFatalError;

        if (s_active && !playing) {
            OpenGame();
            playing = true;
            settled = spoke = closing = false;
            wait_ms = 0;
        }

        if (playing) {
            bool pressed;
            while (xQueueReceive(s_queue, &pressed, 0) == pdTRUE) {
                pressed ? s_core.Press() : s_core.Release();
            }
            const GameCore::Mode before = s_core.mode;
            s_core.Tick();
            if (before == GameCore::kPlay && s_core.mode == GameCore::kOver) SaveBest();

            bool leave = s_core.mode == GameCore::kExit || system_state;
            if (!settled) {
                // Jika dibuka lewat suara, tunggu asisten selesai menjawab lalu tutup percakapan
                wait_ms += GameCore::FRAME_MS;
                if (state == kDeviceStateIdle) {
                    settled = true;
                } else if (state == kDeviceStateSpeaking) {
                    spoke = true;
                } else if (state == kDeviceStateListening && !closing && (spoke || wait_ms > 5000)) {
                    app.ToggleChatState();
                    closing = true;
                }
            } else if (state != kDeviceStateIdle) {
                leave = true;  // wake word atau notifikasi: kembali ke asisten
            }
            if (leave) {
                playing = false;
                s_active = false;
                idle_ms = 0;
                if (s_core.radio_requested && !system_state) {
                    s_core.radio_requested = false;
                    RadioStart();
                }
            }
        }

        const bool want_draw = s_display->IsSetupUICalled() &&
                               (playing || (!system_state && !s_display->NeedsText()));
        const uint8_t* frame = s_core.fb;
        if (want_draw && !playing && RadioActive()) {
            s_core.DrawRadio(RadioName(), RadioStatus(), face_frame++);
            idle_ms = 0;
        } else if (want_draw && !playing && state == kDeviceStateIdle && DrawStandbyClock()) {
            face = Face::kNone;  // animasi wajah mulai dari awal saat mendengarkan lagi
        } else if (want_draw && !playing) {
            const Face next = PickFace(state, idle_ms);
            if (next != face) {
                face = next;
                face_frame = 3;  // animasi mulai dari awal tanpa langsung berkedip
            }
            RenderFace(face, face_frame++, s_face_fb);
            frame = s_face_fb;
        }

        if ((drawing || want_draw) && lvgl_port_lock(100)) {
            if (want_draw && !drawing) {
                // Update UI asisten tetap jalan di layar aslinya tetapi tidak digambar
                text_screen = lv_screen_active();
                if (blank_screen == nullptr) blank_screen = lv_obj_create(nullptr);
                lv_screen_load(blank_screen);
                drawing = true;
            } else if (!want_draw && drawing) {
                lv_screen_load(text_screen);
                lv_obj_invalidate(text_screen);
                drawing = false;
            }
            if (drawing) {
                esp_err_t err = esp_lcd_panel_draw_bitmap(s_panel, 0, 0, GameCore::W, GameCore::H, frame);
                if (err != ESP_OK) ESP_LOGW(TAG, "Gagal menggambar: %s", esp_err_to_name(err));
            }
            lvgl_port_unlock();
        }

        const uint32_t period = playing ? GameCore::FRAME_MS : 100;
        if (idle_ms < kSleepAfterMs) idle_ms += period;
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(period));
    }
}

bool Start(GameCore::Mode mode, GameCore::Game game) {
    if (s_queue == nullptr || s_active) return false;
    RadioStop();
    s_start_mode = mode;
    s_start_game = game;
    xQueueReset(s_queue);
    bool expected = false;
    return s_active.compare_exchange_strong(expected, true);
}
}  // namespace

void EpinGameInit(esp_lcd_panel_handle_t panel, EpinDisplay* display) {
    s_panel = panel;
    s_display = display;
    s_queue = xQueueCreate(8, sizeof(bool));
    // Prioritas 1 agar tidak mengganggu audio
    if (s_queue == nullptr || xTaskCreate(ScreenTask, "epin_screen", 4096, nullptr, 1, nullptr) != pdPASS) {
        ESP_LOGE(TAG, "Memori tidak cukup untuk wajah dan game");
        s_queue = nullptr;  // layar asli Xiaozhi tetap dipakai
        return;
    }
    RadioInit();

    McpServer::GetInstance().AddTool("self.game.mulai",
        "Membuka game di layar perangkat. jenis: dino (lompat dino), flappy (flappy bird), tumpuk (tumpuk balok), snake, "
        "breakout, meteor (hindari meteor), atau menu. "
        "Pemain memakai tombol fisik; tahan tombol 2 detik untuk keluar. Jawab singkat setelah memanggil.",
        PropertyList({Property("jenis", kPropertyTypeString)}),
        [](const PropertyList& p) -> ReturnValue {
            const std::string jenis = p["jenis"].value<std::string>();
            GameCore::Mode mode = GameCore::kMenu;
            GameCore::Game game = GameCore::kDino;
            for (int i = 0; i < GameCore::kGames; ++i) {
                if (jenis == kKeys[i]) {
                    game = static_cast<GameCore::Game>(i);
                    mode = GameCore::kReady;
                }
            }
            return std::string(Start(mode, game) ? "Game dibuka. Tekan tombol untuk bermain."
                                                 : "Game tidak bisa dibuka (mungkin sudah berjalan).");
        });
}

bool EpinGameActive() { return s_active; }

void EpinGameOpenMenu() {
    if (Application::GetInstance().GetDeviceState() == kDeviceStateIdle) {
        Start(GameCore::kMenu, GameCore::kDino);
    }
}

void EpinGameButton(bool pressed) {
    if (s_active) xQueueSend(s_queue, &pressed, 0);
}
