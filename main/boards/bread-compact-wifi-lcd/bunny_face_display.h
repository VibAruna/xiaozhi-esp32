#ifndef BUNNY_FACE_DISPLAY_H
#define BUNNY_FACE_DISPLAY_H

#include <sdkconfig.h>

#if CONFIG_BREAD_COMPACT_WIFI_LCD_BUNNY_FACE

#include "lcd_display.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lvgl.h>

// Full-screen animated bunny face (eyes, nose, mouth) for round 240x240 panels.
// The face follows the emotion sent by the server with each reply, blinks, and
// moves its mouth while audio is playing. After one minute of silence it goes back
// to the default happy face.
// Chat text is hidden; only "system" messages (Wi-Fi setup, activation code,
// upgrade progress) are shown in a small bubble so the device stays usable.
class BunnyFaceDisplay : public SpiLcdDisplay {
public:
    using SpiLcdDisplay::SpiLcdDisplay;
    ~BunnyFaceDisplay();

    void SetupUI() override;
    void SetStatus(const char* status) override;
    void UpdateStatusBar(bool update_all = false) override;
    void ShowNotification(const char* notification, int duration_ms = 3000) override;
    using SpiLcdDisplay::ShowNotification;
    bool SetEmotion(const char* emotion) override;
    void SetChatMessage(const char* role, const char* content) override;
    void RemoveChatMessage(const char* role, const char* content) override;
    void ClearChatMessages() override;

    enum class Expression {
        kHappy,
        kLaughing,
        kLove,
        kSad,
        kCrying,
        kSurprised,
        kAngry,
        kSleepy,
        kWink,
        kThinking,
        kShy,
    };

private:
    lv_obj_t* face_ = nullptr;
    lv_obj_t* eyes_[2] = {nullptr, nullptr};  // [0] = left, [1] = right
    lv_obj_t* blushes_[2] = {nullptr, nullptr};
    lv_obj_t* mouth_ = nullptr;
    lv_obj_t* system_label_ = nullptr;
    lv_obj_t* banner_ = nullptr;  // status / notification pill at the top
    lv_timer_t* anim_timer_ = nullptr;
    // Task currently inside UpdateStatusBar(); its SetStatus() calls (the clock) are ignored
    volatile TaskHandle_t status_bar_task_ = nullptr;

    // Expression state. All fields below are only touched with the display lock held.
    Expression expression_ = Expression::kHappy;
    Expression pending_expression_ = Expression::kHappy;
    uint32_t last_activity_ = 0;

    // Blink state (LVGL ticks, ms)
    bool blinking_ = false;
    int extra_blinks_ = 0;
    uint32_t blink_start_ = 0;
    uint32_t next_blink_at_ = 0;
    int eye_openness_ = 1000;  // 0 = closed, 1000 = fully open

    // Banner auto-hide (only valid when banner_hide_pending_ is true)
    bool banner_hide_pending_ = false;
    uint32_t banner_hide_at_ = 0;

    // Mouth state
    int mouth_height_ = 0;
    int mouth_target_ = 0;
    uint32_t last_mouth_change_ = 0;

    void BuildFace();
    void OnTick();
    void UpdateExpression(uint32_t now);
    void UpdateBlink(uint32_t now);
    void UpdateMouth(uint32_t now);
    void ScheduleNextBlink(uint32_t now);
    void ApplyBlush();
    void HideSystemMessage();
    void ShowBanner(const char* text, uint32_t hide_after_ms);
    void UpdateBanner(uint32_t now);

    void DrawEye(lv_layer_t* layer, const lv_area_t& area, int side);
    void DrawMouth(lv_layer_t* layer, const lv_area_t& area);
    static void DrawEventCb(lv_event_t* e);
};

#endif  // CONFIG_BREAD_COMPACT_WIFI_LCD_BUNNY_FACE

#endif  // BUNNY_FACE_DISPLAY_H
