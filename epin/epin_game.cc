#include "epin_game.h"

#include <atomic>
#include <string>

#include <esp_log.h>
#include <esp_lvgl_port.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#include "application.h"
#include "game_core.h"
#include "mcp_server.h"
#include "settings.h"

#define TAG "EpinGame"

namespace {
esp_lcd_panel_handle_t s_panel = nullptr;
QueueHandle_t s_queue = nullptr;
std::atomic<bool> s_active{false};
GameCore s_core;  // statis: tidak membebani stack task
GameCore::Mode s_start_mode;
GameCore::Game s_start_game;

void GameTask(void*) {
    auto& app = Application::GetInstance();
    {
        Settings settings("epin_game");
        s_core.best[GameCore::kDino] = settings.GetInt("dino", 0);
        s_core.best[GameCore::kFlappy] = settings.GetInt("flappy", 0);
    }
    s_core.Open(s_start_mode, s_start_game, esp_random());

    // Pindah ke layar kosong: update UI asisten tetap jalan tetapi tidak digambar,
    // sehingga game bisa menulis langsung ke panel
    lv_obj_t* old_screen = nullptr;
    lv_obj_t* game_screen = nullptr;
    if (lvgl_port_lock(1000)) {
        old_screen = lv_screen_active();
        game_screen = lv_obj_create(nullptr);
        lv_screen_load(game_screen);
        lvgl_port_unlock();
    }

    // Jika dibuka lewat suara, tunggu asisten selesai menjawab lalu tutup percakapan
    bool settled = false, spoke = false, closing = false;
    int wait_ms = 0;
    TickType_t wake = xTaskGetTickCount();

    while (game_screen != nullptr && s_core.mode != GameCore::kExit) {
        bool pressed;
        while (xQueueReceive(s_queue, &pressed, 0) == pdTRUE) {
            pressed ? s_core.Press() : s_core.Release();
        }

        const GameCore::Mode before = s_core.mode;
        s_core.Tick();
        if (before == GameCore::kPlay && s_core.mode == GameCore::kOver) {
            Settings settings("epin_game", true);
            const char* key = s_core.game == GameCore::kDino ? "dino" : "flappy";
            if (s_core.best[s_core.game] > settings.GetInt(key, 0)) {
                settings.SetInt(key, s_core.best[s_core.game]);
            }
        }

        const DeviceState state = app.GetDeviceState();
        if (state == kDeviceStateUpgrading || state == kDeviceStateWifiConfiguring ||
            state == kDeviceStateActivating || state == kDeviceStateFatalError) {
            break;
        }
        if (!settled) {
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
            break;  // wake word atau notifikasi: kembali ke asisten
        }

        if (s_core.mode != GameCore::kExit && lvgl_port_lock(100)) {
            esp_err_t err = esp_lcd_panel_draw_bitmap(s_panel, 0, 0, GameCore::W, GameCore::H, s_core.fb);
            lvgl_port_unlock();
            if (err != ESP_OK) ESP_LOGW(TAG, "Gagal menggambar: %s", esp_err_to_name(err));
        }
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(GameCore::FRAME_MS));
    }

    if (game_screen != nullptr) {
        // Layar asisten wajib dipulihkan, jadi tunggu kunci sampai dapat
        while (!lvgl_port_lock(1000)) {
        }
        lv_screen_load(old_screen);
        lv_obj_delete(game_screen);
        lv_obj_invalidate(old_screen);
        lvgl_port_unlock();
    }
    s_active = false;
    vTaskDelete(nullptr);
}

bool Start(GameCore::Mode mode, GameCore::Game game) {
    if (s_panel == nullptr || s_queue == nullptr) return false;
    bool expected = false;
    if (!s_active.compare_exchange_strong(expected, true)) return false;
    s_start_mode = mode;
    s_start_game = game;
    xQueueReset(s_queue);
    if (xTaskCreate(GameTask, "epin_game", 4096, nullptr, 2, nullptr) != pdPASS) {
        ESP_LOGE(TAG, "Memori tidak cukup untuk game");
        s_active = false;
        return false;
    }
    return true;
}
}  // namespace

void EpinGameInit(esp_lcd_panel_handle_t panel) {
    s_panel = panel;
    s_queue = xQueueCreate(8, sizeof(bool));

    McpServer::GetInstance().AddTool("self.game.mulai",
        "Membuka game di layar perangkat. jenis: dino (lompat dino), flappy (flappy bird), atau menu. "
        "Pemain memakai tombol fisik; tahan tombol 2 detik untuk keluar. Jawab singkat setelah memanggil.",
        PropertyList({Property("jenis", kPropertyTypeString)}),
        [](const PropertyList& p) -> ReturnValue {
            const std::string jenis = p["jenis"].value<std::string>();
            GameCore::Mode mode = GameCore::kReady;
            GameCore::Game game = GameCore::kDino;
            if (jenis == "flappy") {
                game = GameCore::kFlappy;
            } else if (jenis != "dino") {
                mode = GameCore::kMenu;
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
