// Wajah animasi 128x64. C++ murni supaya bisa diuji di komputer.
#pragma once
#include <cstdint>

enum class Face : uint8_t {
    kSiaga, kDengar, kPikir, kBicara, kSenang, kSedih,
    kMarah, kKaget, kSayang, kKedip, kBingung, kTidur,
    kNone,
};

// Ubah nama emosi dari server Xiaozhi menjadi wajah; kNone = netral
Face FaceFromEmotion(const char* emotion);
// Gambar frame ke-t (satu frame = 100 ms) ke fb 1024 byte berformat SSD1306
void RenderFace(Face face, uint32_t t, uint8_t* fb);
