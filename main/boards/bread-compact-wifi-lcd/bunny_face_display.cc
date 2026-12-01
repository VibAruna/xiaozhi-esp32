#include "bunny_face_display.h"

#if CONFIG_BREAD_COMPACT_WIFI_LCD_BUNNY_FACE

#include "application.h"
#include "assets/lang_config.h"

#include <esp_log.h>
#include <esp_random.h>
#include <algorithm>
#include <cstring>

#define TAG "BunnyFace"

using Expression = BunnyFaceDisplay::Expression;

namespace {

// Palette
constexpr uint32_t kFaceColor = 0xFFF7F2;       // creamy white fur
constexpr uint32_t kEyeColor = 0x2E2430;        // soft black
constexpr uint32_t kHighlightColor = 0xFFFFFF;  // eye sparkle
constexpr uint32_t kBlushColor = 0xFFAFC2;      // pink cheeks
constexpr uint32_t kAngryBlushColor = 0xFF7F86;  // red-ish cheeks when angry
constexpr uint32_t kNoseColor = 0xFF8FAB;       // pink nose
constexpr uint32_t kLineColor = 0x5A3D45;       // mouth lines
constexpr uint32_t kMouthColor = 0x8C2F45;      // open mouth inside
constexpr uint32_t kTongueColor = 0xFF7F9A;     // tongue
constexpr uint32_t kHeartColor = 0xFF4D7A;      // heart eyes
constexpr uint32_t kTearColor = 0x6EC6FF;       // tear drop

// Geometry. Offsets are relative to the screen center (designed for 240x240 round).
// Each eye is drawn inside its own transparent object; the eye itself sits in the
// middle of it, with room above for eyebrows and below for a falling tear.
constexpr int kEyeObjWidth = 76;
constexpr int kEyeObjHeight = 112;
constexpr int kEyeWidth = 42;
constexpr int kEyeHeight = 54;
constexpr int kEyeMinHeight = 6;  // closed eye looks like a soft line
constexpr int kEyeOffsetX = 48;
constexpr int kEyeOffsetY = -22;

constexpr int kBlushWidth = 38;
constexpr int kBlushHeight = 20;
constexpr int kBlushOffsetX = 80;
constexpr int kBlushOffsetY = 22;

constexpr int kNoseWidth = 24;
constexpr int kNoseHeight = 16;
constexpr int kNoseOffsetY = 16;

constexpr int kLineWidth = 3;
constexpr int kMouthJunctionY = 33;  // where the nose line meets the mouth
// The mouth object; the junction point is at (kMouthObjWidth / 2, kMouthJunctionLocalY).
constexpr int kMouthObjWidth = 84;
constexpr int kMouthObjHeight = 60;
constexpr int kMouthJunctionLocalY = 11;
constexpr int kMouthMinHeight = 6;
constexpr int kMouthMaxHeight = 30;

// Timing
constexpr uint32_t kTickMs = 33;  // ~30 fps
constexpr uint32_t kBlinkCloseMs = 70;
constexpr uint32_t kBlinkHoldMs = 40;
constexpr uint32_t kBlinkOpenMs = 90;
constexpr uint32_t kBlinkMinGapMs = 2000;
constexpr uint32_t kBlinkMaxGapMs = 6000;
constexpr uint32_t kDoubleBlinkGapMs = 120;
constexpr uint32_t kMouthStepMs = 110;
constexpr uint32_t kIdleResetMs = 60 * 1000;  // back to happy after 1 minute of silence
constexpr uint32_t kStateStatusHideMs = 3000;  // "Standby" disappears after this

// Top banner: semi-transparent pill. The round screen is narrow near the top, so
// keep it a little way down and limit its width.
constexpr int kBannerTopY = 18;
constexpr int kBannerMaxWidth = 150;

struct EmotionMapping {
    const char* name;
    Expression expression;
};

// Server emotion names (see noto_emoji list) grouped into bunny expressions.
constexpr EmotionMapping kEmotionMap[] = {
    {"neutral", Expression::kHappy},       {"happy", Expression::kHappy},
    {"confident", Expression::kHappy},     {"cool", Expression::kHappy},
    {"relaxed", Expression::kHappy},       {"laughing", Expression::kLaughing},
    {"funny", Expression::kLaughing},      {"silly", Expression::kLaughing},
    {"loving", Expression::kLove},         {"kissy", Expression::kLove},
    {"sad", Expression::kSad},             {"crying", Expression::kCrying},
    {"surprised", Expression::kSurprised}, {"shocked", Expression::kSurprised},
    {"angry", Expression::kAngry},         {"sleepy", Expression::kSleepy},
    {"winking", Expression::kWink},        {"delicious", Expression::kWink},
    {"thinking", Expression::kThinking},   {"confused", Expression::kThinking},
    {"embarrassed", Expression::kShy},
};

uint32_t RandomRange(uint32_t min, uint32_t max) {
    return min + esp_random() % (max - min + 1);
}

lv_obj_t* CreateBlob(lv_obj_t* parent, int w, int h, uint32_t color, lv_opa_t opa = LV_OPA_COVER) {
    lv_obj_t* obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_radius(obj, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, opa, 0);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

// ---- Drawing helpers (absolute screen coordinates) ----

void FillRoundRect(lv_layer_t* layer, int x1, int y1, int x2, int y2, int radius, uint32_t color,
                   lv_opa_t opa = LV_OPA_COVER) {
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = lv_color_hex(color);
    dsc.bg_opa = opa;
    dsc.radius = radius;
    dsc.border_width = 0;
    dsc.outline_width = 0;
    dsc.shadow_width = 0;
    lv_area_t area = {x1, y1, x2, y2};
    lv_draw_rect(layer, &dsc, &area);
}

void FillEllipse(lv_layer_t* layer, int cx, int cy, int w, int h, uint32_t color,
                 lv_opa_t opa = LV_OPA_COVER) {
    int x1 = cx - w / 2;
    int y1 = cy - h / 2;
    FillRoundRect(layer, x1, y1, x1 + w - 1, y1 + h - 1, LV_RADIUS_CIRCLE, color, opa);
}

// Angles: 0 = 3 o'clock, clockwise (90 = 6 o'clock, 270 = 12 o'clock)
void DrawArc(lv_layer_t* layer, int cx, int cy, int radius, int start, int end, int width,
             uint32_t color) {
    lv_draw_arc_dsc_t dsc;
    lv_draw_arc_dsc_init(&dsc);
    dsc.color = lv_color_hex(color);
    dsc.opa = LV_OPA_COVER;
    dsc.width = width;
    dsc.center.x = cx;
    dsc.center.y = cy;
    dsc.radius = radius;
    dsc.start_angle = start;
    dsc.end_angle = end;
    dsc.rounded = 1;
    lv_draw_arc(layer, &dsc);
}

void DrawLine(lv_layer_t* layer, int x1, int y1, int x2, int y2, int width, uint32_t color) {
    lv_draw_line_dsc_t dsc;
    lv_draw_line_dsc_init(&dsc);
    dsc.color = lv_color_hex(color);
    dsc.opa = LV_OPA_COVER;
    dsc.width = width;
    dsc.p1.x = x1;
    dsc.p1.y = y1;
    dsc.p2.x = x2;
    dsc.p2.y = y2;
    dsc.round_start = 1;
    dsc.round_end = 1;
    lv_draw_line(layer, &dsc);
}

void FillTriangle(lv_layer_t* layer, int x0, int y0, int x1, int y1, int x2, int y2,
                  uint32_t color, lv_opa_t opa = LV_OPA_COVER) {
    lv_draw_triangle_dsc_t dsc;
    lv_draw_triangle_dsc_init(&dsc);
    dsc.color = lv_color_hex(color);
    dsc.opa = opa;
    dsc.p[0].x = x0;
    dsc.p[0].y = y0;
    dsc.p[1].x = x1;
    dsc.p[1].y = y1;
    dsc.p[2].x = x2;
    dsc.p[2].y = y2;
    lv_draw_triangle(layer, &dsc);
}

void DrawHeart(lv_layer_t* layer, int cx, int cy, int r, uint32_t color) {
    // Two round lobes plus a triangle pointing down
    FillEllipse(layer, cx - r * 3 / 4, cy - r * 3 / 10, r * 2, r * 2, color);
    FillEllipse(layer, cx + r * 3 / 4, cy - r * 3 / 10, r * 2, r * 2, color);
    FillTriangle(layer, cx - r * 17 / 10, cy + r / 10, cx + r * 17 / 10, cy + r / 10, cx,
                 cy + r * 19 / 10, color);
    // Shine on the left lobe
    FillEllipse(layer, cx - r, cy - r * 3 / 5, r * 2 / 3, r * 2 / 3, kHighlightColor, LV_OPA_80);
}

void DrawOpenMouth(lv_layer_t* layer, int cx, int top, int w, int h) {
    FillRoundRect(layer, cx - w / 2, top, cx + w / 2, top + h - 1, std::min(w, h) / 2,
                  kMouthColor);
    if (h >= 12) {
        int tw = w * 6 / 10;
        int th = std::min(10, h / 3 + 2);
        int bottom = top + h - 3;
        FillRoundRect(layer, cx - tw / 2, bottom - th, cx + tw / 2, bottom, th / 2, kTongueColor);
    }
}

void DrawOmega(lv_layer_t* layer, int jx, int jy) {
    // Two bottom half-circles side by side: the bunny "ω" smile
    DrawArc(layer, jx - 11, jy, 12, 0, 180, kLineWidth, kLineColor);
    DrawArc(layer, jx + 11, jy, 12, 0, 180, kLineWidth, kLineColor);
}

bool ExpressionBlinks(Expression ex) {
    return ex != Expression::kLaughing && ex != Expression::kLove;
}

}  // namespace

BunnyFaceDisplay::~BunnyFaceDisplay() {
    DisplayLockGuard lock(this);
    if (anim_timer_ != nullptr) {
        lv_timer_delete(anim_timer_);
        anim_timer_ = nullptr;
    }
}

void BunnyFaceDisplay::SetupUI() {
    if (face_ != nullptr) {
        return;
    }
    // Build the standard UI first so status bar / notification objects used by the
    // base classes stay valid, then cover it with the face layer.
    SpiLcdDisplay::SetupUI();

    DisplayLockGuard lock(this);
    BuildFace();
}

void BunnyFaceDisplay::BuildFace() {
    auto screen = lv_screen_active();

    face_ = lv_obj_create(screen);
    lv_obj_remove_style_all(face_);
    lv_obj_set_size(face_, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(face_, lv_color_hex(kFaceColor), 0);
    lv_obj_set_style_bg_opa(face_, LV_OPA_COVER, 0);
    lv_obj_remove_flag(face_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(face_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(face_);

    // Cheeks (drawn first so they sit behind everything else)
    for (int i = 0; i < 2; i++) {
        int side = (i == 0) ? -1 : 1;
        blushes_[i] = CreateBlob(face_, kBlushWidth, kBlushHeight, kBlushColor, LV_OPA_70);
        lv_obj_align(blushes_[i], LV_ALIGN_CENTER, side * kBlushOffsetX, kBlushOffsetY);
    }

    // Eyes: transparent objects with a custom draw callback per expression
    for (int i = 0; i < 2; i++) {
        int side = (i == 0) ? -1 : 1;
        eyes_[i] = lv_obj_create(face_);
        lv_obj_remove_style_all(eyes_[i]);
        lv_obj_set_size(eyes_[i], kEyeObjWidth, kEyeObjHeight);
        lv_obj_remove_flag(eyes_[i], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(eyes_[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(eyes_[i], LV_ALIGN_CENTER, side * kEyeOffsetX, kEyeOffsetY);
        lv_obj_add_event_cb(eyes_[i], DrawEventCb, LV_EVENT_DRAW_MAIN, this);
    }

    // Line from nose down to the mouth
    lv_obj_t* philtrum = lv_obj_create(face_);
    lv_obj_remove_style_all(philtrum);
    lv_obj_set_size(philtrum, kLineWidth, kMouthJunctionY - kNoseOffsetY);
    lv_obj_set_style_bg_color(philtrum, lv_color_hex(kLineColor), 0);
    lv_obj_set_style_bg_opa(philtrum, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(philtrum, 1, 0);
    lv_obj_align(philtrum, LV_ALIGN_CENTER, 0, (kNoseOffsetY + kMouthJunctionY) / 2);

    // Mouth: custom drawn, top-left placed so the junction lines up with the nose line
    mouth_ = lv_obj_create(face_);
    lv_obj_remove_style_all(mouth_);
    lv_obj_set_size(mouth_, kMouthObjWidth, kMouthObjHeight);
    lv_obj_remove_flag(mouth_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(mouth_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(mouth_, LV_ALIGN_CENTER, 0,
                 kMouthJunctionY - kMouthJunctionLocalY + kMouthObjHeight / 2);
    lv_obj_add_event_cb(mouth_, DrawEventCb, LV_EVENT_DRAW_MAIN, this);

    // Nose (on top of the nose line), with a tiny shine
    lv_obj_t* nose = CreateBlob(face_, kNoseWidth, kNoseHeight, kNoseColor);
    lv_obj_set_style_radius(nose, 8, 0);
    lv_obj_align(nose, LV_ALIGN_CENTER, 0, kNoseOffsetY);
    lv_obj_t* nose_shine = CreateBlob(nose, 7, 4, kHighlightColor, LV_OPA_80);
    lv_obj_align(nose_shine, LV_ALIGN_TOP_LEFT, 5, 3);

    // Small bubble for important system messages (Wi-Fi setup, activation code...)
    // Do NOT set a font on this label: it inherits the screen font, which the base
    // display rebinds when assets replace the theme font. A locally set font would
    // keep pointing at the freed old font and crash LVGL.
    system_label_ = lv_label_create(face_);
    lv_obj_set_width(system_label_, width_ * 3 / 4);
    lv_label_set_long_mode(system_label_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(system_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(system_label_, lv_color_hex(kEyeColor), 0);
    lv_obj_set_style_bg_color(system_label_, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(system_label_, LV_OPA_90, 0);
    lv_obj_set_style_radius(system_label_, 10, 0);
    lv_obj_set_style_pad_all(system_label_, 4, 0);
    lv_obj_align(system_label_, LV_ALIGN_BOTTOM_MID, 0, -22);
    lv_label_set_text(system_label_, "");
    lv_obj_add_flag(system_label_, LV_OBJ_FLAG_HIDDEN);

    // Status / notification banner at the top (font inherited from the screen, see above)
    banner_ = lv_label_create(face_);
    lv_obj_set_width(banner_, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(banner_, kBannerMaxWidth, 0);
    lv_label_set_long_mode(banner_, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(banner_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(banner_, lv_color_hex(kEyeColor), 0);
    lv_obj_set_style_bg_color(banner_, lv_color_hex(kBlushColor), 0);
    lv_obj_set_style_bg_opa(banner_, LV_OPA_40, 0);
    lv_obj_set_style_radius(banner_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_hor(banner_, 12, 0);
    lv_obj_set_style_pad_ver(banner_, 3, 0);
    lv_obj_align(banner_, LV_ALIGN_TOP_MID, 0, kBannerTopY);
    lv_label_set_text(banner_, "");
    lv_obj_add_flag(banner_, LV_OBJ_FLAG_HIDDEN);

    uint32_t now = lv_tick_get();
    last_activity_ = now;
    ApplyBlush();
    ScheduleNextBlink(now);
    anim_timer_ = lv_timer_create(
        [](lv_timer_t* timer) {
            static_cast<BunnyFaceDisplay*>(lv_timer_get_user_data(timer))->OnTick();
        },
        kTickMs, this);

    ESP_LOGI(TAG, "Bunny face ready");
}

void BunnyFaceDisplay::DrawEventCb(lv_event_t* e) {
    auto self = static_cast<BunnyFaceDisplay*>(lv_event_get_user_data(e));
    lv_obj_t* obj = lv_event_get_target_obj(e);
    lv_layer_t* layer = lv_event_get_layer(e);
    lv_area_t area;
    lv_obj_get_coords(obj, &area);
    if (obj == self->mouth_) {
        self->DrawMouth(layer, area);
    } else {
        self->DrawEye(layer, area, obj == self->eyes_[0] ? -1 : 1);
    }
}

// side: -1 = left eye, +1 = right eye
void BunnyFaceDisplay::DrawEye(lv_layer_t* layer, const lv_area_t& area, int side) {
    const int cx0 = area.x1 + kEyeObjWidth / 2;
    const int cy0 = area.y1 + kEyeObjHeight / 2;
    const int inner = -side;  // x direction toward the face center
    const Expression ex = expression_;

    // Closed happy "^" eyes (laughing both, winking the right one)
    if (ex == Expression::kLaughing || (ex == Expression::kWink && side > 0)) {
        DrawArc(layer, cx0, cy0 + 10, 18, 200, 340, 6, kEyeColor);
        return;
    }

    // Pulsing heart eyes
    if (ex == Expression::kLove) {
        uint32_t phase = lv_tick_get() % 900;
        int s = phase < 450 ? phase : 900 - phase;
        DrawHeart(layer, cx0, cy0 - 4, 12 + s * 2 / 450, kHeartColor);
        return;
    }

    int w = kEyeWidth;
    int h = kEyeHeight;
    int look_x = 0;
    int look_y = 0;
    int max_open = 1000;
    switch (ex) {
        case Expression::kSurprised:
            w = 48;
            h = 60;
            break;
        case Expression::kSleepy:
            max_open = 350;
            break;
        case Expression::kSad:
        case Expression::kCrying:
            look_y = 4;
            break;
        case Expression::kThinking:
            look_x = 6;  // looking up to the side
            look_y = -8;
            break;
        case Expression::kShy:
            look_x = -6;  // looking down and away
            look_y = 6;
            break;
        default:
            break;
    }

    int open = std::min(eye_openness_, max_open);
    int eh = kEyeMinHeight + (h - kEyeMinHeight) * open / 1000;
    int cx = cx0 + look_x;
    int cy = cy0 + look_y;
    FillEllipse(layer, cx, cy, w, eh, kEyeColor);
    if (open > 600) {
        FillEllipse(layer, cx - w / 2 + 14, cy - eh / 2 + 15, 15, 15, kHighlightColor);
        FillEllipse(layer, cx + w / 2 - 12, cy + eh / 2 - 14, 7, 7, kHighlightColor);
    }

    // Eyelid cut-outs (face colored triangles) and eyebrows
    const int xi = cx + inner * (w / 2 + 6);
    const int xo = cx - inner * (w / 2 + 6);
    const int top = cy - h / 2 - 6;
    if (ex == Expression::kAngry) {
        FillTriangle(layer, xi, top, xo, top, xi, cy - 4, kFaceColor);
        DrawLine(layer, cx0 - inner * 18, cy0 - 44, cx0 + inner * 16, cy0 - 34, 6, kEyeColor);
    } else if (ex == Expression::kSad || ex == Expression::kCrying) {
        FillTriangle(layer, xo, top, xi, top, xo, cy - 2, kFaceColor);
        DrawLine(layer, cx0 - inner * 18, cy0 - 34, cx0 + inner * 16, cy0 - 44, 5, kEyeColor);
    }

    // Falling tear on the outer side
    if (ex == Expression::kCrying) {
        uint32_t phase = lv_tick_get() % 1400;
        int ty = cy0 + 30 + static_cast<int>(phase) * 18 / 1400;
        int tx = cx0 - inner * 16;
        lv_opa_t opa = static_cast<lv_opa_t>(phase < 1000 ? 255 : 255 * (1400 - phase) / 400);
        FillEllipse(layer, tx, ty, 12, 12, kTearColor, opa);
        FillTriangle(layer, tx - 5, ty - 2, tx + 5, ty - 2, tx, ty - 13, kTearColor, opa);
    }
}

void BunnyFaceDisplay::DrawMouth(lv_layer_t* layer, const lv_area_t& area) {
    const int jx = area.x1 + kMouthObjWidth / 2;
    const int jy = area.y1 + kMouthJunctionLocalY;
    const int talk = mouth_height_;
    const bool talking = talk >= kMouthMinHeight / 2;

    switch (expression_) {
        case Expression::kLaughing:
            DrawOpenMouth(layer, jx, jy + 3, 34, std::max(18, talk));
            DrawOmega(layer, jx, jy);
            break;
        case Expression::kSad:
        case Expression::kCrying:
            if (talking) {
                DrawOpenMouth(layer, jx, jy + 8, 24, talk);
            } else {
                DrawArc(layer, jx, jy + 24, 12, 215, 325, kLineWidth, kLineColor);  // frown
            }
            break;
        case Expression::kAngry:
            if (talking) {
                DrawOpenMouth(layer, jx, jy + 8, 24, talk);
            } else {
                DrawArc(layer, jx, jy + 34, 20, 240, 300, kLineWidth, kLineColor);  // pout
            }
            break;
        case Expression::kSurprised:
            DrawOpenMouth(layer, jx, jy + 6, 20, std::max(14, talk));  // little "o"
            break;
        case Expression::kThinking:
            if (talking) {
                DrawOpenMouth(layer, jx, jy + 6, 22, talk);
            } else {
                DrawLine(layer, jx - 9, jy + 15, jx + 9, jy + 12, kLineWidth, kLineColor);
            }
            break;
        default:  // happy, love, sleepy, wink, shy: "ω" smile
            if (talking) {
                DrawOpenMouth(layer, jx, jy + 3, 28, talk);
            }
            DrawOmega(layer, jx, jy);
            break;
    }
}

// Runs inside the LVGL task with the display lock held.
void BunnyFaceDisplay::OnTick() {
    uint32_t now = lv_tick_get();
    UpdateExpression(now);
    UpdateBlink(now);
    UpdateMouth(now);
    UpdateBanner(now);
    // Continuous animations: pulsing hearts, falling tears
    if (expression_ == Expression::kLove || expression_ == Expression::kCrying) {
        lv_obj_invalidate(eyes_[0]);
        lv_obj_invalidate(eyes_[1]);
    }
}

void BunnyFaceDisplay::UpdateExpression(uint32_t now) {
    auto& app = Application::GetInstance();
    auto state = app.GetDeviceState();
    bool active = state == kDeviceStateSpeaking ||
                  (state == kDeviceStateListening && app.GetAudioService().IsVoiceDetected());
    if (active) {
        last_activity_ = now;
    }
    if (pending_expression_ != Expression::kHappy && now - last_activity_ >= kIdleResetMs) {
        pending_expression_ = Expression::kHappy;
    }
    if (pending_expression_ == expression_) {
        return;
    }
    expression_ = pending_expression_;
    blinking_ = false;
    eye_openness_ = 1000;
    ScheduleNextBlink(now);
    ApplyBlush();
    lv_obj_invalidate(eyes_[0]);
    lv_obj_invalidate(eyes_[1]);
    lv_obj_invalidate(mouth_);
}

void BunnyFaceDisplay::ApplyBlush() {
    lv_opa_t opa = LV_OPA_70;
    uint32_t color = kBlushColor;
    switch (expression_) {
        case Expression::kLove:
        case Expression::kShy:
            opa = LV_OPA_COVER;
            break;
        case Expression::kLaughing:
            opa = LV_OPA_80;
            break;
        case Expression::kSad:
        case Expression::kCrying:
            opa = LV_OPA_40;
            break;
        case Expression::kAngry:
            color = kAngryBlushColor;
            opa = LV_OPA_80;
            break;
        default:
            break;
    }
    for (auto blush : blushes_) {
        lv_obj_set_style_bg_color(blush, lv_color_hex(color), 0);
        lv_obj_set_style_bg_opa(blush, opa, 0);
    }
}

void BunnyFaceDisplay::ScheduleNextBlink(uint32_t now) {
    next_blink_at_ = now + RandomRange(kBlinkMinGapMs, kBlinkMaxGapMs);
    // Sometimes do a cute double blink
    extra_blinks_ = (esp_random() % 4 == 0) ? 1 : 0;
}

void BunnyFaceDisplay::UpdateBlink(uint32_t now) {
    if (!ExpressionBlinks(expression_)) {
        return;
    }
    if (!blinking_) {
        if (static_cast<int32_t>(now - next_blink_at_) < 0) {
            return;
        }
        blinking_ = true;
        blink_start_ = now;
    }

    // Sleepy bunny blinks slowly
    const uint32_t slow = expression_ == Expression::kSleepy ? 4 : 1;
    const uint32_t close_ms = kBlinkCloseMs * slow;
    const uint32_t hold_ms = kBlinkHoldMs * slow;
    const uint32_t open_ms = kBlinkOpenMs * slow;

    uint32_t t = now - blink_start_;
    int openness;
    if (t < close_ms) {
        openness = 1000 - static_cast<int>(t * 1000 / close_ms);
    } else if (t < close_ms + hold_ms) {
        openness = 0;
    } else if (t < close_ms + hold_ms + open_ms) {
        openness = static_cast<int>((t - close_ms - hold_ms) * 1000 / open_ms);
    } else {
        openness = 1000;
        blinking_ = false;
        if (extra_blinks_ > 0) {
            extra_blinks_--;
            next_blink_at_ = now + kDoubleBlinkGapMs;
        } else {
            ScheduleNextBlink(now);
        }
    }
    if (openness != eye_openness_) {
        eye_openness_ = openness;
        lv_obj_invalidate(eyes_[0]);
        lv_obj_invalidate(eyes_[1]);
    }
}

void BunnyFaceDisplay::UpdateMouth(uint32_t now) {
    auto& app = Application::GetInstance();
    // Move the mouth only while audio is actually playing, so it rests during the
    // short pauses between sentences.
    bool speaking = app.GetDeviceState() == kDeviceStateSpeaking &&
                    !app.GetAudioService().IsPlaybackIdle();

    if (speaking) {
        if (now - last_mouth_change_ >= kMouthStepMs) {
            last_mouth_change_ = now;
            // Mostly open, sometimes nearly closed, for a chatty rhythm
            mouth_target_ = (esp_random() % 5 == 0)
                                ? kMouthMinHeight
                                : static_cast<int>(RandomRange(kMouthMinHeight + 6, kMouthMaxHeight));
        }
    } else {
        mouth_target_ = 0;
    }

    int diff = mouth_target_ - mouth_height_;
    int next = (diff > -2 && diff < 2) ? mouth_target_ : mouth_height_ + diff / 2;
    if (next == mouth_height_) {
        return;
    }
    mouth_height_ = next;
    lv_obj_invalidate(mouth_);
}

bool BunnyFaceDisplay::SetEmotion(const char* emotion) {
    if (emotion == nullptr) {
        return false;
    }
    for (const auto& m : kEmotionMap) {
        if (strcmp(m.name, emotion) == 0) {
            DisplayLockGuard lock(this);
            pending_expression_ = m.expression;
            last_activity_ = lv_tick_get();
            return face_ != nullptr;
        }
    }
    ESP_LOGD(TAG, "Unknown emotion '%s', keeping current face", emotion);
    return false;
}

void BunnyFaceDisplay::SetChatMessage(const char* role, const char* content) {
    if (role == nullptr || strcmp(role, "system") != 0) {
        return;  // Hide user/assistant chat text
    }
    DisplayLockGuard lock(this);
    if (system_label_ == nullptr) {
        return;
    }
    if (content == nullptr || content[0] == '\0') {
        HideSystemMessage();
        return;
    }
    lv_label_set_text(system_label_, content);
    lv_obj_remove_flag(system_label_, LV_OBJ_FLAG_HIDDEN);
}

void BunnyFaceDisplay::RemoveChatMessage(const char* role, const char* content) {
    DisplayLockGuard lock(this);
    if (system_label_ == nullptr || content == nullptr ||
        strcmp(lv_label_get_text(system_label_), content) != 0) {
        return;
    }
    HideSystemMessage();
}

void BunnyFaceDisplay::ClearChatMessages() {
    DisplayLockGuard lock(this);
    if (system_label_ != nullptr) {
        HideSystemMessage();
    }
}

void BunnyFaceDisplay::UpdateStatusBar(bool update_all) {
    // The base status bar update shows the clock (HH:MM) through SetStatus() while
    // idle. Remember which task is running it so SetStatus() can drop the clock.
    status_bar_task_ = xTaskGetCurrentTaskHandle();
    SpiLcdDisplay::UpdateStatusBar(update_all);
    status_bar_task_ = nullptr;
}

void BunnyFaceDisplay::SetStatus(const char* status) {
    if (status_bar_task_ != nullptr && status_bar_task_ == xTaskGetCurrentTaskHandle()) {
        return;  // Clock from UpdateStatusBar(): not shown on the bunny face
    }
    bool hide = status == nullptr || status[0] == 0 ||
                strcmp(status, Lang::Strings::LISTENING) == 0 ||
                strcmp(status, Lang::Strings::SPEAKING) == 0;
    // "Standby" only needs a short glance; progress messages such as "Logging in..."
    // stay until the next status replaces them.
    uint32_t hide_after_ms =
        (!hide && strcmp(status, Lang::Strings::STANDBY) == 0) ? kStateStatusHideMs : 0;
    DisplayLockGuard lock(this);
    // Listening / Speaking are not shown; they just clear any older message.
    ShowBanner(hide ? nullptr : status, hide_after_ms);
}

void BunnyFaceDisplay::ShowNotification(const char* notification, int duration_ms) {
    DisplayLockGuard lock(this);
    ShowBanner(notification, duration_ms > 0 ? duration_ms : kStateStatusHideMs);
}

// Call with the display lock held. hide_after_ms == 0 keeps the banner until replaced.
void BunnyFaceDisplay::ShowBanner(const char* text, uint32_t hide_after_ms) {
    if (banner_ == nullptr) {
        return;
    }
    if (text == nullptr || text[0] == '\0') {
        banner_hide_pending_ = false;
        lv_obj_add_flag(banner_, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_label_set_text(banner_, text);
    lv_obj_remove_flag(banner_, LV_OBJ_FLAG_HIDDEN);
    banner_hide_pending_ = hide_after_ms > 0;
    banner_hide_at_ = lv_tick_get() + hide_after_ms;
}

void BunnyFaceDisplay::UpdateBanner(uint32_t now) {
    if (banner_hide_pending_ && static_cast<int32_t>(now - banner_hide_at_) >= 0) {
        banner_hide_pending_ = false;
        lv_obj_add_flag(banner_, LV_OBJ_FLAG_HIDDEN);
    }
}

void BunnyFaceDisplay::HideSystemMessage() {
    lv_label_set_text(system_label_, "");
    lv_obj_add_flag(system_label_, LV_OBJ_FLAG_HIDDEN);
}

#endif  // CONFIG_BREAD_COMPACT_WIFI_LCD_BUNNY_FACE
