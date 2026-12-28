#include "game_core.h"

#include <cstdio>
#include <cstring>

namespace {
constexpr int kMenuHoldMs = 800;    // tahan di menu = mulai game
constexpr int kExitHoldMs = 2000;   // tahan saat di game = keluar
constexpr int kIdleExitMs = 60000;  // tidak disentuh = kembali ke asisten
constexpr int kOverLockMs = 500;    // cegah langsung mulai lagi setelah kalah
// Di Breakout tombol memang ditahan untuk bergerak, jadi batas keluarnya lebih lama
constexpr int kBreakoutExitHoldMs = 5000;

constexpr int kPaddleW = 26, kPaddleY = 60;
constexpr int kBrickCols = 8, kBrickRows = 3, kBrickTop = 10;
constexpr int kShipX = 8, kShipW = 8, kShipH = 6, kRockW = 7;
constexpr int LaneY(int lane) { return 18 + lane * 17; }

const char* const kNames[] = {"DINO", "FLAPPY", "TUMPUK BALOK", "SNAKE", "BREAKOUT", "METEOR", "RADIO"};
const char* const kTitles[] = {"LOMPAT DINO", "FLAPPY BIRD", "TUMPUK BALOK", "SNAKE", "BREAKOUT",
                               "HINDARI METEOR"};
const uint16_t kShip[kShipH] = {0xC0, 0xF0, 0xFF, 0xFF, 0xF0, 0xC0};
const uint16_t kRock[kRockW] = {0x1C, 0x3E, 0x77, 0x7F, 0x6F, 0x3E, 0x1C};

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
    if (game == kStack) {
        tower_[0] = {44, 40};
        layers_ = 1;
        moving_ = {0, 40};
        dir_x_ = 1;
    } else if (game == kSnake) {
        len_ = 3;
        heading_ = turns_ = 0;  // 0 kanan, 1 bawah, 2 kiri, 3 atas
        for (int i = 0; i < len_; ++i) {
            sx_[i] = 8 - i;
            sy_[i] = 7;
        }
        PlaceFood();
    } else if (game == kBreakout) {
        lives_ = 3;
        bricks_ = (1u << (kBrickCols * kBrickRows)) - 1;
        paddle_ = (W - kPaddleW) / 2;
        Serve();
    } else if (game == kMeteor) {
        lane_ = 1;
        lane_dir_ = 1;
        int mx = W;
        for (auto& o : obs_) {
            o = {mx, kRockW, Random(3), false};
            mx += 56;
        }
        return;
    }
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
        // Di Dino dan Flappy tekanan pertama langsung melompat
        if (game != kDino && game != kFlappy) return;
    }
    if (mode != kPlay) return;
    switch (game) {
        case kDino:
            if (y_ >= (kGround - kDinoH) * 16) vy_ = -96;
            break;
        case kFlappy: vy_ = -42; break;
        case kStack: DropBlock(); break;
        case kSnake:
            if (turns_ < 2) ++turns_;
            break;
        case kMeteor:
            if (lane_ + lane_dir_ < 0 || lane_ + lane_dir_ > 2) lane_dir_ = -lane_dir_;
            lane_ += lane_dir_;
            break;
        default: break;  // Breakout membaca tombol yang ditahan
    }
}

void GameCore::Release() {
    if (!held_) return;
    held_ = false;
    idle_ms_ = 0;
    if (used_) return;
    if (mode == kMenu) {
        game = static_cast<Game>((game + 1) % (kRadio + 1));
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
        } else if (mode != kMenu && held_ms_ >= (game == kBreakout && mode == kPlay ? kBreakoutExitHoldMs : kExitHoldMs)) {
            mode = kExit;
            return;
        }
    }
    if (mode == kPlay) {
        ++frame_;
        switch (game) {
            case kDino: StepDino(); break;
            case kFlappy: StepFlappy(); break;
            case kStack: StepStack(); break;
            case kSnake: StepSnake(); break;
            case kBreakout: StepBreakout(); break;
            case kMeteor: StepMeteor(); break;
            default: break;
        }
        // Tumpuk Balok tidak bisa kalah sendiri, jadi tetap keluar kalau ditinggal
        if (game == kStack) {
            idle_ms_ += FRAME_MS;
            if (idle_ms_ >= kIdleExitMs) {
                mode = kExit;
                return;
            }
        }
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

void GameCore::DropBlock() {
    const Block& top = tower_[layers_ - 1];
    Block b = moving_;
    if (b.x - top.x >= -2 && b.x - top.x <= 2) b.x = top.x;  // hampir pas = pas
    const int left = b.x > top.x ? b.x : top.x;
    const int right = b.x + b.w < top.x + top.w ? b.x + b.w : top.x + top.w;
    if (right <= left) {
        Die();
        return;
    }
    if (layers_ == kLayers) {
        std::memmove(tower_, tower_ + 1, sizeof(Block) * (kLayers - 1));
        --layers_;
    }
    tower_[layers_++] = {left, right - left};
    ++score;
    moving_ = {0, right - left};
    dir_x_ = 1;
}

void GameCore::StepStack() {
    int speed = 2 + score / 8;
    if (speed > 5) speed = 5;
    moving_.x += dir_x_ * speed;
    if (moving_.x <= 0) {
        moving_.x = 0;
        dir_x_ = 1;
    } else if (moving_.x + moving_.w >= W) {
        moving_.x = W - moving_.w;
        dir_x_ = -1;
    }
}

void GameCore::PlaceFood() {
    bool taken = true;
    while (taken) {
        food_x_ = Random(kCols);
        food_y_ = Random(kRows);
        taken = false;
        for (int i = 0; i < len_; ++i) {
            if (sx_[i] == food_x_ && sy_[i] == food_y_) taken = true;
        }
    }
}

void GameCore::StepSnake() {
    const int every = score < 8 ? 4 : score < 20 ? 3 : 2;
    if (frame_ % every) return;
    if (turns_ > 0) {
        heading_ = (heading_ + 1) % 4;
        --turns_;
    }
    const int x = sx_[0] + (heading_ == 0) - (heading_ == 2);
    const int y = sy_[0] + (heading_ == 1) - (heading_ == 3);
    if (x < 0 || x >= kCols || y < 0 || y >= kRows) {
        Die();
        return;
    }
    const bool eat = x == food_x_ && y == food_y_;
    const bool grow = eat && len_ < kMaxLen;
    // Ujung ekor ikut bergeser, kecuali sedang memanjang
    for (int i = 0; i < len_ - (grow ? 0 : 1); ++i) {
        if (sx_[i] == x && sy_[i] == y) {
            Die();
            return;
        }
    }
    if (grow) ++len_;
    std::memmove(sx_ + 1, sx_, len_ - 1);
    std::memmove(sy_ + 1, sy_, len_ - 1);
    sx_[0] = x;
    sy_[0] = y;
    if (eat) {
        ++score;
        PlaceFood();
    }
}

void GameCore::Serve() {
    bx_ = (paddle_ + kPaddleW / 2) * 16;
    by_ = (kPaddleY - 8) * 16;
    bvx_ = Random(2) ? 18 : -18;
    bvy_ = -24;
}

void GameCore::StepBreakout() {
    paddle_ += held_ ? 5 : -5;
    if (paddle_ < 0) paddle_ = 0;
    if (paddle_ > W - kPaddleW) paddle_ = W - kPaddleW;

    bx_ += bvx_;
    by_ += bvy_;
    if (bx_ < 0) {
        bx_ = 0;
        bvx_ = -bvx_;
    } else if (bx_ > (W - 2) * 16) {
        bx_ = (W - 2) * 16;
        bvx_ = -bvx_;
    }
    if (by_ < 0) {
        by_ = 0;
        bvy_ = -bvy_;
    }
    const int x = bx_ / 16, y = by_ / 16;

    if (y >= kBrickTop && y < kBrickTop + kBrickRows * 5) {
        const int bit = (y - kBrickTop) / 5 * kBrickCols + x / 16;
        if (bricks_ & (1u << bit)) {
            bricks_ &= ~(1u << bit);
            bvy_ = -bvy_;
            ++score;
            if (bricks_ == 0) {  // papan bersih: isi lagi, bola lebih cepat
                bricks_ = (1u << (kBrickCols * kBrickRows)) - 1;
                const int up = score / 24 * 4;
                Serve();
                bvy_ -= up > 12 ? 12 : up;
                return;
            }
        }
    }
    if (bvy_ > 0 && y + 2 >= kPaddleY && y < kPaddleY + 2 && x + 2 > paddle_ && x < paddle_ + kPaddleW) {
        bvy_ = -bvy_;
        bvx_ = (x + 1 - (paddle_ + kPaddleW / 2)) * 2;  // pantulan mengikuti titik kena
        if (bvx_ >= 0 && bvx_ < 8) bvx_ = 8;
        if (bvx_ < 0 && bvx_ > -8) bvx_ = -8;
    } else if (y >= H) {
        if (--lives_ == 0) {
            Die();
        } else {
            Serve();
        }
    }
}

void GameCore::StepMeteor() {
    int speed = 2 + score / 6;
    if (speed > 5) speed = 5;
    for (auto& o : obs_) {
        o.x -= speed;
        if (o.h == lane_ && o.x < kShipX + kShipW - 2 && o.x + o.w > kShipX + 1) Die();
        if (!o.passed && o.x + o.w < kShipX) {
            o.passed = true;
            ++score;
        }
        if (o.x + o.w < 0) {
            int last = W - 56;
            for (const auto& p : obs_) {
                if (p.x > last) last = p.x;
            }
            o = {last + 56 + Random(20), kRockW, Random(3), false};
        }
    }
}

void GameCore::DrawStack() {
    for (int i = 0; i < layers_; ++i) Rect(tower_[i].x, H - 5 * (i + 1), tower_[i].w, 4);
    if (mode != kOver) Rect(moving_.x, H - 5 * (layers_ + 1), moving_.w, 4);
    else Rect(moving_.x, H - 5 * (layers_ + 1) + 1, moving_.w, 2);
}

void GameCore::DrawSnake() {
    Rect(0, 7, W, 1);  // batas atas
    for (int i = 0; i < len_; ++i) Rect(sx_[i] * 4, 8 + sy_[i] * 4, 3, 3);
    Rect(food_x_ * 4 + 1, 8 + food_y_ * 4, 2, 4);
    Rect(food_x_ * 4, 9 + food_y_ * 4, 4, 2);
}

void GameCore::DrawBreakout() {
    for (int r = 0; r < kBrickRows; ++r) {
        for (int i = 0; i < kBrickCols; ++i) {
            if (bricks_ & (1u << (r * kBrickCols + i))) Rect(i * 16 + 1, kBrickTop + r * 5, 14, 4);
        }
    }
    Rect(paddle_, kPaddleY, kPaddleW, 3);
    Rect(bx_ / 16, by_ / 16, 2, 2);
    for (int i = 0; i < lives_; ++i) Rect(1 + i * 5, 2, 3, 3);  // sisa nyawa
}

void GameCore::DrawMeteor() {
    for (int i = 0; i < 12; ++i) Pixel((i * 37 + W * 8 - frame_) % W, (i * 23) % H);  // bintang
    Sprite(kShipX, LaneY(lane_), kShip, kShipW, kShipH);
    for (const auto& o : obs_) Sprite(o.x, LaneY(o.h), kRock, kRockW, kRockW);
}

void GameCore::Clear(int x, int y, int w, int h) {
    for (int j = y; j < y + h; ++j) {
        for (int i = x; i < x + w; ++i) fb[i + (j / 8) * W] &= ~(1 << (j % 8));
    }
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

// Angka besar tinggi 30, tebal 4. Angka 1 hanya selebar 4 piksel.
void GameCore::BigDigit(int x, int d) {
    constexpr int y = 15;
    if (d == 1) {
        Rect(x, y, 4, 30);
        return;
    }
    // Segmen: bit 0=atas, 1=kanan atas, 2=kanan bawah, 3=bawah, 4=kiri bawah, 5=kiri atas, 6=tengah
    static const uint8_t kSeg[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};
    const uint8_t s = kSeg[d];
    if (s & 0x01) Rect(x, y, 20, 4);
    if (s & 0x02) Rect(x + 16, y, 4, 17);
    if (s & 0x04) Rect(x + 16, y + 13, 4, 17);
    if (s & 0x08) Rect(x, y + 26, 20, 4);
    if (s & 0x10) Rect(x, y + 13, 4, 17);
    if (s & 0x20) Rect(x, y, 4, 17);
    if (s & 0x40) Rect(x, y + 13, 20, 4);
}

void GameCore::DrawClock(const std::tm& now, int bars) {
    static const char* const kDays[7] = {"MINGGU", "SENIN", "SELASA", "RABU", "KAMIS", "JUMAT", "SABTU"};
    static const char* const kMonths[12] = {"JANUARI", "FEBRUARI", "MARET", "APRIL", "MEI", "JUNI",
        "JULI", "AGUSTUS", "SEPTEMBER", "OKTOBER", "NOVEMBER", "DESEMBER"};
    std::memset(fb, 0, sizeof(fb));

    Text(2, 2, kDays[now.tm_wday]);
    for (int i = 0; i < bars && i < 3; ++i) Rect(117 + i * 3, 5 - i * 2, 2, 2 + i * 2);
    Rect(0, 10, W, 1);

    const int digits[4] = {now.tm_hour / 10, now.tm_hour % 10, now.tm_min / 10, now.tm_min % 10};
    int width = 4 + 3 * 3;  // titik dua + tiga celah antar angka/titik dua
    for (int d : digits) width += d == 1 ? 4 : 20;
    width += 3;
    int x = (W - width) / 2;
    for (int i = 0; i < 4; ++i) {
        BigDigit(x, digits[i]);
        x += (digits[i] == 1 ? 4 : 20) + 3;
        if (i == 1) {
            Rect(x, 23, 4, 4);
            Rect(x, 33, 4, 4);
            x += 4 + 3;
        }
    }

    char date[40];
    std::snprintf(date, sizeof(date), "%d %s %d", now.tm_mday, kMonths[now.tm_mon], now.tm_year + 1900);
    Center(49, date);

    // Bar detik: bingkai 1 piksel, isi penuh pada detik ke-59
    Rect(4, 58, 120, 1);
    Rect(4, 62, 120, 1);
    Rect(4, 58, 1, 5);
    Rect(123, 58, 1, 5);
    const int sec = now.tm_sec > 59 ? 59 : now.tm_sec;
    Rect(6, 59, sec * 116 / 59, 3);
}

void GameCore::Draw() {
    std::memset(fb, 0, sizeof(fb));
    char line[32];
    if (mode == kMenu) {
        Center(1, "PILIH MENU");
        for (int i = 0; i <= kRadio; ++i) Text(40, 9 + 7 * i, kNames[i]);
        Text(30, 9 + 7 * game, ">");
        Center(58, "TEKAN:GANTI TAHAN:PILIH");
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
    } else if (game == kFlappy) {
        Rect(0, H - 1, W, 1);
        for (const auto& o : obs_) {
            Rect(o.x + 1, 0, o.w - 2, o.h - 3);
            Rect(o.x, o.h - 3, o.w, 3);
            Rect(o.x, o.h + kPipeGap, o.w, 3);
            Rect(o.x + 1, o.h + kPipeGap + 3, o.w - 2, H - o.h - kPipeGap - 3);
        }
        Sprite(kBirdX, y_ / 16, kBird, kBirdW, kBirdH);
    } else if (game == kStack) {
        DrawStack();
    } else if (game == kSnake) {
        DrawSnake();
    } else if (game == kBreakout) {
        DrawBreakout();
    } else {
        DrawMeteor();
    }
    // Skor di kanan atas, latarnya dikosongkan agar terbaca di atas pipa
    std::snprintf(line, sizeof(line), "%d", score);
    const int tw = static_cast<int>(std::strlen(line)) * 4 + 1;
    Clear(W - tw - 1, 0, tw + 1, 7);
    Text(W - tw, 1, line);

    if (mode == kReady) {
        Clear(22, 12, 84, 17);
        Center(14, kTitles[game]);
        Center(22, "TEKAN UNTUK MULAI");
    } else if (mode == kOver) {
        Clear(22, 8, 84, 40);
        Center(11, "GAME OVER");
        std::snprintf(line, sizeof(line), "SKOR %d  TOP %d", score, best[game]);
        Center(20, line);
        Center(31, "TEKAN: LAGI");
        Center(40, "TAHAN: KELUAR");
    }
}
