#include "game_core.h"

#include <cstdio>
#include <cstring>

namespace {
constexpr int kMenuHoldMs = 800;    // tahan di menu = mulai game
constexpr int kExitHoldMs = 2000;   // tahan saat di game = keluar
constexpr int kIdleExitMs = 60000;  // tidak disentuh = kembali ke asisten
constexpr int kOverLockMs = 500;    // cegah langsung mulai lagi setelah kalah

constexpr int kGround = 56;
constexpr int kDinoX = 10, kDinoW = 12, kDinoH = 13;
constexpr int kBirdX = 24, kBirdW = 8, kBirdH = 6;
constexpr int kPipeW = 10, kPipeGap = 24, kPipeSpacing = 60;

const uint16_t kDinoBody[11] = {0x03F, 0x02F, 0x03F, 0x038, 0x83E, 0xC78,
                                0xFFC, 0xFF8, 0x7F8, 0x3F0, 0x1E0};
const uint16_t kLegsA[2] = {0x130, 0x180};
const uint16_t kLegsB[2] = {0x1A0, 0x030};
const uint16_t kBird[kBirdH] = {0x3C, 0x4A, 0xCA, 0xFF, 0x7C, 0x38};

// Huruf 3x5: lima digit oktal = lima baris
uint16_t Glyph(char c) {
    static const uint16_t letters[26] = {
        025755, 065656, 034443, 065556, 074647, 074644, 034553, 055755, 072227,
        011152, 055655, 044447, 057755, 065555, 025552, 065644, 025573, 065655,
        034216, 072222, 055557, 055552, 055775, 055255, 055222, 071247};
    static const uint16_t digits[10] = {
        075557, 026227, 071747, 071717, 055711, 074717, 074757, 071111, 075757, 075717};
    if (c >= 'A' && c <= 'Z') return letters[c - 'A'];
    if (c >= '0' && c <= '9') return digits[c - '0'];
    if (c == ':') return 002020;
    if (c == '>') return 042124;
    if (c == '.') return 000002;
    if (c == '-') return 000700;
    if (c == '&') return 025253;
    return 0;
}
}  // namespace

void GameCore::Open(Mode start, Game g, uint32_t seed) {
    rng_ = seed ? seed : 1;
    game = g;
    held_ = used_ = false;
    radio_requested = false;
    idle_ms_ = 0;
    Reset();
    mode = start;
    Draw();
}

int GameCore::Random(int n) {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return static_cast<int>(rng_ % static_cast<uint32_t>(n));
}

void GameCore::Spawn(Obstacle& o, int x) {
    o.x = x;
    o.passed = false;
    if (game == kDino) {
        o.w = 4 + Random(6);
        o.h = 8 + Random(7);
    } else {
        o.w = kPipeW;
        o.h = 6 + Random(H - kPipeGap - 12);
    }
}

void GameCore::Reset() {
    score = 0;
    frame_ = 0;
    vy_ = 0;
    over_ms_ = 0;
    y_ = (game == kDino ? kGround - kDinoH : 28) * 16;
    int x = W + 10;
    for (auto& o : obs_) {
        Spawn(o, x);
        x += game == kDino ? 80 + Random(40) : kPipeSpacing;
    }
}

void GameCore::Press() {
    held_ = true;
    used_ = false;
    held_ms_ = 0;
    idle_ms_ = 0;
    if (mode == kReady) {
        mode = kPlay;
    }
    if (mode == kPlay) {
        if (game == kFlappy) {
            vy_ = -42;
        } else if (y_ >= (kGround - kDinoH) * 16) {
            vy_ = -96;
        }
    }
}

void GameCore::Release() {
    if (!held_) return;
    held_ = false;
    idle_ms_ = 0;
    if (used_) return;
    if (mode == kMenu) {
        game = static_cast<Game>((game + 1) % 3);
    } else if (mode == kOver && over_ms_ >= kOverLockMs) {
        Reset();
        mode = kReady;
    }
}

void GameCore::Tick() {
    if (mode == kExit) return;
    if (held_) {
        held_ms_ += FRAME_MS;
        if (!used_ && mode == kMenu && held_ms_ >= kMenuHoldMs) {
            used_ = true;
            if (game == kRadio) {
                radio_requested = true;
                mode = kExit;
                return;
            }
            Reset();
            mode = kReady;
        } else if (mode != kMenu && held_ms_ >= kExitHoldMs) {
            mode = kExit;
            return;
        }
    }
    if (mode == kPlay) {
        ++frame_;
        game == kDino ? StepDino() : StepFlappy();
    } else {
        if (mode == kOver) over_ms_ += FRAME_MS;
        idle_ms_ += FRAME_MS;
        if (idle_ms_ >= kIdleExitMs) {
            mode = kExit;
            return;
        }
    }
    Draw();
}

void GameCore::Die() {
    mode = kOver;
    over_ms_ = 0;
    idle_ms_ = 0;
    if (score > best[game]) best[game] = score;
}

void GameCore::StepDino() {
    const int floor = (kGround - kDinoH) * 16;
    vy_ += 12;
    y_ += vy_;
    if (y_ >= floor) {
        y_ = floor;
        vy_ = 0;
    }
    int speed = 3 + score / 10;
    if (speed > 5) speed = 5;
    const int y = y_ / 16;
    for (auto& o : obs_) {
        o.x -= speed;
        // Kotak tabrakan sedikit lebih kecil dari gambar agar terasa adil
        if (o.x < kDinoX + kDinoW - 3 && o.x + o.w > kDinoX + 3 && y + kDinoH - 1 > kGround - o.h) {
            Die();
        }
        if (!o.passed && o.x + o.w < kDinoX) {
            o.passed = true;
            ++score;
        }
        if (o.x + o.w < 0) {
            int last = W;
            for (const auto& p : obs_) {
                if (p.x > last) last = p.x;
            }
            Spawn(o, last + speed * 18 + Random(50));
        }
    }
    if (mode == kOver && score > best[kDino]) best[kDino] = score;
}

void GameCore::StepFlappy() {
    vy_ += 6;
    if (vy_ > 56) vy_ = 56;
    y_ += vy_;
    if (y_ < 0) {
        y_ = 0;
        vy_ = 0;
    }
    const int y = y_ / 16;
    if (y + kBirdH >= H - 1) Die();
    for (auto& o : obs_) {
        o.x -= 2;
        if (o.x < kBirdX + kBirdW - 1 && o.x + o.w > kBirdX + 1 &&
            (y + 1 < o.h || y + kBirdH - 1 > o.h + kPipeGap)) {
            Die();
        }
        if (!o.passed && o.x + o.w < kBirdX) {
            o.passed = true;
            ++score;
        }
        if (o.x + o.w < 0) Spawn(o, o.x + 3 * kPipeSpacing);
    }
    if (mode == kOver && score > best[kFlappy]) best[kFlappy] = score;
}

void GameCore::Pixel(int x, int y) {
    if (x < 0 || x >= W || y < 0 || y >= H) return;
    fb[x + (y / 8) * W] |= 1 << (y % 8);
}

void GameCore::Rect(int x, int y, int w, int h) {
    for (int j = y; j < y + h; ++j) {
        for (int i = x; i < x + w; ++i) Pixel(i, j);
    }
}

void GameCore::Sprite(int x, int y, const uint16_t* rows, int w, int h) {
    for (int j = 0; j < h; ++j) {
        for (int i = 0; i < w; ++i) {
            if (rows[j] & (1 << (w - 1 - i))) Pixel(x + i, y + j);
        }
    }
}

void GameCore::Text(int x, int y, const char* s) {
    for (; *s; ++s, x += 4) {
        const uint16_t g = Glyph(*s);
        for (int j = 0; j < 5; ++j) {
            for (int i = 0; i < 3; ++i) {
                if (g & (1 << ((4 - j) * 3 + 2 - i))) Pixel(x + i, y + j);
            }
        }
    }
}

void GameCore::Center(int y, const char* s) {
    Text((W - static_cast<int>(std::strlen(s)) * 4) / 2, y, s);
}

void GameCore::DrawRadio(const char* name, const char* status, uint32_t t) {
    std::memset(fb, 0, sizeof(fb));
    Center(3, "RADIO");
    Center(16, name);
    Center(27, status);
    if (std::strcmp(status, "MEMUTAR") == 0) {
        for (int i = 0; i < 12; ++i) {
            const int h = 2 + static_cast<int>((t * (3 + i % 4) + i * 5) % 11);
            Rect(29 + i * 6, 49 - h, 4, h);
        }
    }
    Center(57, "KLIK: STOP  2X: GANTI");
}

void GameCore::Draw() {
    std::memset(fb, 0, sizeof(fb));
    char line[32];
    if (mode == kMenu) {
        Center(3, "PILIH MENU");
        Text(48, 15, "DINO");
        Text(48, 25, "FLAPPY");
        Text(48, 35, "RADIO");
        Text(38, 15 + 10 * game, ">");
        Center(49, "TEKAN: GANTI");
        Center(57, "TAHAN: PILIH");
        return;
    }
    if (game == kDino) {
        Rect(0, kGround, W, 1);
        for (int x = 0; x < W; x += 23) {
            Rect((x + W - (frame_ * 3) % W) % W, kGround + 3 + x % 3, 3, 1);
        }
        const int y = y_ / 16;
        Sprite(kDinoX, y, kDinoBody, kDinoW, 11);
        const bool step = y_ >= (kGround - kDinoH) * 16 && (frame_ / 3) % 2;
        Sprite(kDinoX, y + 11, step ? kLegsB : kLegsA, kDinoW, 2);
        for (const auto& o : obs_) {
            const int mid = o.x + o.w / 2 - 1;
            Rect(mid, kGround - o.h, 2, o.h);
            if (o.w >= 6) {
                Rect(o.x, kGround - o.h + 3, 1, 4);
                Rect(o.x, kGround - o.h + 6, mid - o.x, 1);
                Rect(o.x + o.w - 1, kGround - o.h + 2, 1, 4);
                Rect(mid, kGround - o.h + 5, o.x + o.w - mid, 1);
            }
        }
    } else {
        Rect(0, H - 1, W, 1);
        for (const auto& o : obs_) {
            Rect(o.x + 1, 0, o.w - 2, o.h - 3);
            Rect(o.x, o.h - 3, o.w, 3);
            Rect(o.x, o.h + kPipeGap, o.w, 3);
            Rect(o.x + 1, o.h + kPipeGap + 3, o.w - 2, H - o.h - kPipeGap - 3);
        }
        Sprite(kBirdX, y_ / 16, kBird, kBirdW, kBirdH);
    }
    // Skor di kanan atas, latarnya dikosongkan agar terbaca di atas pipa
    std::snprintf(line, sizeof(line), "%d", score);
    const int tw = static_cast<int>(std::strlen(line)) * 4 + 1;
    for (int y = 0; y < 8; ++y) {
        for (int x = W - tw - 1; x < W; ++x) fb[x + (y / 8) * W] &= ~(1 << y);
    }
    Text(W - tw, 1, line);

    if (mode == kReady) {
        Center(14, game == kDino ? "LOMPAT DINO" : "FLAPPY BIRD");
        Center(22, "TEKAN UNTUK MULAI");
    } else if (mode == kOver) {
        for (int y = 8; y < 48; ++y) {
            for (int x = 22; x < 106; ++x) fb[x + (y / 8) * W] &= ~(1 << (y % 8));
        }
        Center(11, "GAME OVER");
        std::snprintf(line, sizeof(line), "SKOR %d  TOP %d", score, best[game]);
        Center(20, line);
        Center(31, "TEKAN: LAGI");
        Center(40, "TAHAN: KELUAR");
    }
}
