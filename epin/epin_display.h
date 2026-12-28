// Layar OLED Xiaozhi ditambah pencatatan emosi dan pesan untuk wajah animasi
#pragma once
#include <atomic>
#include <cstdint>

#include "display/oled_display.h"
#include "face_core.h"

class EpinDisplay : public OledDisplay {
public:
    using OledDisplay::OledDisplay;
    using OledDisplay::ShowNotification;

    bool SetEmotion(const char* emotion) override;
    void SetChatMessage(const char* role, const char* content) override;
    void ClearChatMessages() override;
    void ShowNotification(const char* notification, int duration_ms = 3000) override;

    bool NeedsText();            // ada pesan sistem atau notifikasi yang harus dibaca
    Face EmotionFace();          // emosi terbaru (berlaku 3 detik), kNone jika tidak ada
    bool Thinking() const { return thinking_; }
    void StopThinking() { thinking_ = false; }

private:
    std::atomic<bool> system_text_{false};
    std::atomic<bool> thinking_{false};
    std::atomic<Face> emotion_{Face::kNone};
    std::atomic<uint32_t> emotion_at_{0};
    std::atomic<uint32_t> notice_until_{0};
};
