#pragma once
#include <esp_lcd_panel_ops.h>

// Dipanggil sekali oleh board setelah layar OLED 128x64 siap
void EpinGameInit(esp_lcd_panel_handle_t panel);
bool EpinGameActive();
void EpinGameOpenMenu();               // hanya saat perangkat siaga
void EpinGameButton(bool pressed);     // diabaikan jika game tidak aktif
