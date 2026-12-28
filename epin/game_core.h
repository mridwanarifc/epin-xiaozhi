// Logika game Dino, Flappy, Tumpuk Balok, Snake, Breakout, Hindari Meteor. C++ murni (tanpa ESP-IDF) supaya bisa diuji di komputer.
#pragma once
#include <cstdint>
#include <ctime>

struct GameCore {
    static constexpr int W = 128;
    static constexpr int H = 64;
    static constexpr int FRAME_MS = 50;

    enum Mode { kMenu, kReady, kPlay, kOver, kExit };
    enum Game { kDino, kFlappy, kStack, kSnake, kBreakout, kMeteor, kRadio };  // kRadio hanya pilihan menu
    static constexpr int kGames = kRadio;  // jumlah game

    Mode mode = kMenu;
    Game game = kDino;
    bool radio_requested = false;  // RADIO dipilih di menu
    int score = 0;
    int best[kGames] = {};
    // Format SSD1306: 8 halaman x 128 kolom, bit 0 = piksel paling atas
    uint8_t fb[W * H / 8] = {};

    void Open(Mode start, Game g, uint32_t seed);
    void Press();    // tombol ditekan
    void Release();  // tombol dilepas
    void Tick();     // satu frame: fisika + gambar ke fb
    void DrawRadio(const char* name, const char* status, uint32_t t);
    void DrawClock(const std::tm& now, int bars);  // jam standby; bars = sinyal WiFi 0..3

private:
    struct Obstacle { int x, w, h; bool passed; };  // h: tinggi kaktus / posisi atas celah pipa

    bool held_ = false, used_ = false;
    int held_ms_ = 0, idle_ms_ = 0, over_ms_ = 0;
    int y_ = 0, vy_ = 0, frame_ = 0;  // y_ dan vy_ dalam 1/16 piksel
    uint32_t rng_ = 1;
    Obstacle obs_[3] = {};

    // Tumpuk Balok
    static constexpr int kLayers = 9;
    struct Block { int x, w; };
    Block tower_[kLayers] = {};
    Block moving_ = {};
    int layers_ = 0, dir_x_ = 1;
    // Snake: kotak 4x4 piksel, mulai di bawah baris skor
    static constexpr int kCols = 32, kRows = 14, kMaxLen = 96;
    uint8_t sx_[kMaxLen] = {}, sy_[kMaxLen] = {};
    int len_ = 0, heading_ = 0, turns_ = 0, food_x_ = 0, food_y_ = 0;
    // Breakout: posisi bola dalam 1/16 piksel, bricks_ = 1 bit per bata
    int paddle_ = 0, bx_ = 0, by_ = 0, bvx_ = 0, bvy_ = 0, lives_ = 0;
    uint32_t bricks_ = 0;
    // Hindari Meteor
    int lane_ = 1, lane_dir_ = 1;

    int Random(int n);
    void Reset();
    void Spawn(Obstacle& o, int x);
    void StepDino();
    void StepFlappy();
    void StepStack();
    void StepSnake();
    void StepBreakout();
    void StepMeteor();
    void DropBlock();
    void PlaceFood();
    void Serve();
    void DrawStack();
    void DrawSnake();
    void DrawBreakout();
    void DrawMeteor();
    void Clear(int x, int y, int w, int h);
    void Die();
    void Draw();
    void Pixel(int x, int y);
    void Rect(int x, int y, int w, int h);
    void Sprite(int x, int y, const uint16_t* rows, int w, int h);
    void Text(int x, int y, const char* s);
    void Center(int y, const char* s);
    void BigDigit(int x, int digit);
};
