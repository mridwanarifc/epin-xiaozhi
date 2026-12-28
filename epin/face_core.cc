#include "face_core.h"

#include <cmath>
#include <cstring>
#include <initializer_list>

namespace {
constexpr int L = 40, R = 88;  // pusat mata kiri dan kanan

int Round(double v) { return static_cast<int>(std::floor(v + 0.5)); }
int Max3(int a, int b) { int m = a > b ? a : b; return m > 0 ? m : 0; }

struct Canvas {
    uint8_t* fb;

    void Pixel(int x, int y, bool on) {
        if (x < 0 || x >= 128 || y < 0 || y >= 64) return;
        if (on) fb[x + (y / 8) * 128] |= 1 << (y % 8);
        else fb[x + (y / 8) * 128] &= ~(1 << (y % 8));
    }
    // Kotak bersudut bulat (hitungan setengah piksel, tanpa pecahan)
    void Box(int x, int y, int w, int h, int r, bool on = true) {
        if (r > w / 2) r = w / 2;
        if (r > h / 2) r = h / 2;
        for (int j = 0; j < h; ++j) {
            for (int i = 0; i < w; ++i) {
                const int dx = Max3(2 * r - 2 * i - 1, 2 * i + 1 - 2 * (w - r));
                const int dy = Max3(2 * r - 2 * j - 1, 2 * j + 1 - 2 * (h - r));
                if (dx * dx + dy * dy <= 4 * r * r) Pixel(x + i, y + j, on);
            }
        }
    }
    void Disc(int cx, int cy, int r, bool on = true) { Box(cx - r, cy - r, r * 2, r * 2, r, on); }
    void Line(int x0, int y0, int x1, int y1, int th = 2) {
        const int ax = std::abs(x1 - x0), ay = std::abs(y1 - y0);
        int n = ax > ay ? ax : ay;
        if (n < 1) n = 1;
        for (int k = 0; k <= n; ++k) {
            Box(Round(x0 + static_cast<double>((x1 - x0) * k) / n),
                Round(y0 + static_cast<double>((y1 - y0) * k) / n), th, th, 0);
        }
    }
    void Eye(int cx, int cy, int w, int h, int r = 9) { Box(cx - w / 2, cy - h / 2, w, h, r); }
    void Smile(int cx, int y, int half, int depth) {
        for (int i = -half; i <= half; ++i) {
            Box(cx + i, y + Round(depth * (1.0 - static_cast<double>(i * i) / (half * half))), 1, 2, 0);
        }
    }
    // Kelopak miring: menghapus bagian atas mata
    void Lid(int cx, int top, int outer, int inner, bool left) {
        for (int i = -14; i <= 14; ++i) {
            const double k = (i + 14) / 28.0;
            const int cut = Round(outer + (inner - outer) * (left ? k : 1 - k));
            Box(cx + i, top, 1, cut, 0, false);
        }
    }
};
}  // namespace

Face FaceFromEmotion(const char* emotion) {
    static const struct { const char* name; Face face; } kMap[] = {
        {"happy", Face::kSenang},      {"laughing", Face::kSenang},  {"funny", Face::kSenang},
        {"delicious", Face::kSenang},  {"silly", Face::kSenang},     {"sad", Face::kSedih},
        {"crying", Face::kSedih},      {"angry", Face::kMarah},      {"surprised", Face::kKaget},
        {"shocked", Face::kKaget},     {"loving", Face::kSayang},    {"kissy", Face::kSayang},
        {"winking", Face::kKedip},     {"cool", Face::kKedip},       {"confident", Face::kKedip},
        {"confused", Face::kBingung},  {"embarrassed", Face::kBingung},
        {"thinking", Face::kPikir},    {"sleepy", Face::kTidur},
    };
    if (emotion != nullptr) {
        for (const auto& e : kMap) {
            if (std::strcmp(emotion, e.name) == 0) return e.face;
        }
    }
    return Face::kNone;
}

void RenderFace(Face face, uint32_t frame, uint8_t* fb) {
    std::memset(fb, 0, 1024);
    Canvas c{fb};
    const int t = static_cast<int>(frame % 1000000);
    const int phase = t % 36;
    const int blink = phase == 0 ? 8 : phase == 1 ? 26 : phase == 2 ? 8 : 0;
    auto open = [blink](int h) { return h - blink > 3 ? h - blink : 3; };

    switch (face) {
        case Face::kNone:
        case Face::kSiaga: {
            const int s = (t / 20) % 5;
            const int look = s == 1 ? -6 : s == 3 ? 6 : 0;
            c.Eye(L + look, 27, 24, open(30));
            c.Eye(R + look, 27, 24, open(30));
            c.Smile(64 + look / 2, 50, 7, 3);
            break;
        }
        case Face::kDengar:
            c.Eye(L, 29, 28, open(36), 11);
            c.Eye(R, 29, 28, open(36), 11);
            c.Box(59, 54, 10, 3, 1);
            for (int i = 0; i < 3; ++i) {
                const int h = 4 + ((t + i * 2) % 6) * (3 - i);
                c.Box(2 + i * 5, 32 - h / 2, 2, h, 0);
                c.Box(124 - i * 5, 32 - h / 2, 2, h, 0);
            }
            break;
        case Face::kPikir: {
            c.Eye(L + 6, 22, 22, open(24));
            c.Eye(R + 6, 22, 22, open(24));
            const int n = (t / 3) % 4;
            for (int i = 0; i < 3; ++i) c.Disc(52 + i * 12, 52, i < n ? 4 : 2);
            break;
        }
        case Face::kBicara: {
            c.Eye(L, 23, 22, open(26));
            c.Eye(R, 23, 22, open(26));
            static const int kMouth[8] = {3, 9, 14, 7, 12, 4, 10, 6};
            const int m = kMouth[t % 8];
            const int w = 30 - m / 2;
            c.Box(64 - w / 2, 50 - m / 2, w, m, 6);
            if (m > 7) c.Box(64 - w / 2 + 3, 50 - m / 2 + 3, w - 6, m - 6, 3, false);
            break;
        }
        case Face::kSenang: {
            const int d = (t / 3) % 2 * 2;
            for (int cx : {L, R}) {
                c.Disc(cx, 28 + d, 14);
                c.Disc(cx, 35 + d, 14, false);
                c.Box(cx - 14, 34 + d, 28, 10, 0, false);
            }
            c.Box(48, 40 + d, 32, 18, 9);
            c.Box(48, 40 + d, 32, 7, 0, false);
            break;
        }
        case Face::kSedih: {
            c.Eye(L, 28, 24, open(26));
            c.Eye(R, 28, 24, open(26));
            c.Lid(L, 14, 15, 2, true);
            c.Lid(R, 14, 15, 2, false);
            for (int i = -8; i <= 8; ++i) c.Box(64 + i, 50 + Round(i * i / 14.0), 1, 2, 0);
            const int y = 42 + (t % 14);
            c.Disc(30, y, 3);
            c.Line(29, y - 5, 29, y - 3, 2);
            break;
        }
        case Face::kMarah: {
            const int j = t % 4 < 2 ? 0 : 1;
            c.Eye(L + j, 30, 26, open(24), 7);
            c.Eye(R + j, 30, 26, open(24), 7);
            c.Lid(L + j, 18, 2, 15, true);
            c.Lid(R + j, 18, 2, 15, false);
            c.Line(L - 13 + j, 11, L + 11 + j, 21, 3);
            c.Line(R + 11 + j, 11, R - 13 + j, 21, 3);
            c.Box(53 + j, 51, 22, 4, 1);
            break;
        }
        case Face::kKaget: {
            const int g = t % 30 < 3 ? t % 30 : 3;
            for (int cx : {L, R}) {
                c.Disc(cx, 26, 13 + g);
                c.Disc(cx, 26, 8 + g, false);
                c.Disc(cx, 26, 5);
            }
            c.Disc(64, 52, 4 + g);
            c.Disc(64, 52, 1 + g, false);
            break;
        }
        case Face::kSayang: {
            const int s = t % 8 < 4 ? 0 : 2;
            for (int cx : {L, R}) {
                c.Disc(cx - 6, 22, 7 + s);
                c.Disc(cx + 6, 22, 7 + s);
                const int half = 13 + s;
                for (int j = 0; j <= half + 1; ++j) c.Box(cx - half + j, 24 + j, (half - j) * 2, 1, 0);
            }
            c.Smile(64, 50, 9, 5);
            break;
        }
        case Face::kKedip:
            c.Eye(L, 27, 24, open(30));
            if (t % 24 < 8) {
                c.Line(R - 11, 29, R, 24, 3);
                c.Line(R, 24, R + 11, 29, 3);
            } else {
                c.Eye(R, 27, 24, 30);
            }
            c.Smile(66, 48, 12, 6);
            break;
        case Face::kBingung: {
            c.Eye(L, 30, 26, open(30));
            c.Eye(R - 4, 30, 18, open(18), 7);
            for (int i = 0; i < 24; ++i) c.Box(52 + i, 52 + Round(std::sin((i + t) / 2.5) * 2), 1, 2, 0);
            const int y = 4 + (t % 12 < 6 ? 0 : 2);
            c.Line(108, y + 4, 108, y + 2, 3);
            c.Line(109, y, 115, y, 3);
            c.Line(117, y + 2, 117, y + 6, 3);
            c.Line(116, y + 8, 112, y + 11, 3);
            c.Line(112, y + 12, 112, y + 15, 3);
            c.Box(112, y + 21, 3, 3, 0);
            break;
        }
        case Face::kTidur: {
            const int d = t % 30 < 15 ? 0 : 1;
            c.Box(L - 13, 32 + d, 26, 4, 2);
            c.Box(R - 13, 32 + d, 26, 4, 2);
            c.Disc(64, 50 + d, 3 + d * 2);
            c.Disc(64, 50 + d, 1 + d * 2, false);
            for (int i = 0; i < 3; ++i) {
                const int p = (t + i * 10) % 30;
                const int x = 96 + p / 2, y = 24 - p * 4 / 5, s = 4 + p / 6;
                c.Line(x, y, x + s, y, 1);
                c.Line(x + s, y, x, y + s, 1);
                c.Line(x, y + s, x + s, y + s, 1);
            }
            break;
        }
    }
}
