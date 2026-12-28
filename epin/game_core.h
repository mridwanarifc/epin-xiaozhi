// Logika game Dino & Flappy. C++ murni (tanpa ESP-IDF) supaya bisa diuji di komputer.
#pragma once
#include <cstdint>

struct GameCore {
    static constexpr int W = 128;
    static constexpr int H = 64;
    static constexpr int FRAME_MS = 50;

    enum Mode { kMenu, kReady, kPlay, kOver, kExit };
    enum Game { kDino = 0, kFlappy = 1, kRadio = 2 };  // kRadio hanya pilihan menu

    Mode mode = kMenu;
    Game game = kDino;
    bool radio_requested = false;  // RADIO dipilih di menu
    int score = 0;
    int best[2] = {0, 0};
    // Format SSD1306: 8 halaman x 128 kolom, bit 0 = piksel paling atas
    uint8_t fb[W * H / 8] = {};

    void Open(Mode start, Game g, uint32_t seed);
    void Press();    // tombol ditekan
    void Release();  // tombol dilepas
    void Tick();     // satu frame: fisika + gambar ke fb
    void DrawRadio(const char* name, const char* status, uint32_t t);

private:
    struct Obstacle { int x, w, h; bool passed; };  // h: tinggi kaktus / posisi atas celah pipa

    bool held_ = false, used_ = false;
    int held_ms_ = 0, idle_ms_ = 0, over_ms_ = 0;
    int y_ = 0, vy_ = 0, frame_ = 0;  // y_ dan vy_ dalam 1/16 piksel
    uint32_t rng_ = 1;
    Obstacle obs_[3] = {};

    int Random(int n);
    void Reset();
    void Spawn(Obstacle& o, int x);
    void StepDino();
    void StepFlappy();
    void Die();
    void Draw();
    void Pixel(int x, int y);
    void Rect(int x, int y, int w, int h);
    void Sprite(int x, int y, const uint16_t* rows, int w, int h);
    void Text(int x, int y, const char* s);
    void Center(int y, const char* s);
};
