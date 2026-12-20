// Drawing and display plumbing follow SkyGlass's LVGL custom-draw approach.
// Positive pitch = nose up; positive roll = right wing down. In screen
// coordinates the world rotates by -roll and the horizon moves down with pitch.
#include "attitude_view.h"
#include "touch_hold.h"
#include "config.h"
#include <lvgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <initializer_list>

namespace {
constexpr float kRad = 0.017453292519943295f;
lv_obj_t *s_view = nullptr;
float s_pitch = 0, s_roll = 0, s_turn = 0, s_slip = 0;
uint8_t s_style = 0;
struct Palette { uint32_t sky, ground, ink, accent, panel, muted; const char *name; };
const Palette palettes[] = {
    {0x17669E,0x87522F,0xFFFFFF,0xFFE56B,0x111B25,0x9EB2C5,"CLASSIC"},
    {0x0879C2,0x49362C,0xFFFFFF,0xFF62DE,0x09141D,0x77D7EE,"GLASS COCKPIT"},
    {0x456B76,0x66513D,0xF5E9C8,0xFFC86A,0x211F1A,0xC9BB94,"VINTAGE"},
    {0x071B17,0x10110B,0x83C595,0xB5FF86,0x070E0B,0x659977,"NIGHT"},
    {0x10151B,0x10151B,0xF2F3ED,0xFFFFFF,0x080D12,0xAAB4BD,"TILT INDICATOR"},
    {0x1274BC,0x754728,0xFFFFFF,0xFFE343,0x080C12,0xB9D2DF,"BOEING INSPIRED"},
    {0x1687C9,0x81502F,0xFFFFFF,0xFFFF00,0x080D12,0x83D4EA,"AIRBUS INSPIRED"},
    {0x367A9B,0x79543C,0xFFF3D4,0xFFB640,0x1A1916,0xD5C6A5,"CESSNA INSPIRED"}
};
bool s_valid = false, s_calibrating = false, s_demo = false;
char s_status[64] = "Starting sensor";
int s_battery = -1;
bool s_charging = false;
bool s_settings_page = false, s_power_waiting = false;
enum class SettingsTarget { None, Rotate, Shutdown };
SettingsTarget s_settings_target = SettingsTarget::None;
uint16_t s_rotation = 0;
const char *s_power_message = nullptr;
void (*s_power_cb)() = nullptr;
void (*s_rotate_cb)() = nullptr;
bool (*s_calibrate_cb)() = nullptr;
bool (*s_face_step_cb)(int) = nullptr;
TouchHold s_touch_hold;
const char *s_touch_message = nullptr;
uint32_t s_touch_message_at = 0;
bool s_touch_message_persistent = false;

void touch_message(const char *message, uint32_t now, bool persistent = false) {
    if (message != s_touch_message && s_view) lv_obj_invalidate(s_view);
    s_touch_message = message;
    s_touch_message_at = now;
    s_touch_message_persistent = persistent;
}

lv_point_t point(float x, float y) {
    return {static_cast<lv_coord_t>(lroundf(x)), static_cast<lv_coord_t>(lroundf(y))};
}

void line(lv_draw_ctx_t *ctx, lv_point_t a, lv_point_t b, uint32_t color, int width = 2) {
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(color);
    d.width = UI_S(width);
    d.round_start = d.round_end = 1;
    lv_draw_line(ctx, &d, &a, &b);
}

void text(lv_draw_ctx_t *ctx, int cx, int y, int width, const char *value,
          uint32_t color, const lv_font_t *font = &lv_font_montserrat_14) {
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.color = lv_color_hex(color);
    d.font = font;
    d.align = LV_TEXT_ALIGN_CENTER;
    lv_area_t a = {static_cast<lv_coord_t>(cx - width / 2), static_cast<lv_coord_t>(y),
                   static_cast<lv_coord_t>(cx + width / 2),
                   static_cast<lv_coord_t>(y + font->line_height + UI_S(4))};
    lv_draw_label(ctx, &d, &a, value, nullptr);
}

void panel(lv_draw_ctx_t *ctx, int cx, int y, int width, int height, uint32_t color) {
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(color);
    d.bg_opa = LV_OPA_COVER;
    d.radius = UI_S(7);
    lv_area_t a = {static_cast<lv_coord_t>(cx - width / 2), static_cast<lv_coord_t>(y),
                   static_cast<lv_coord_t>(cx + width / 2), static_cast<lv_coord_t>(y + height)};
    lv_draw_rect(ctx, &d, &a);
}

void disc(lv_draw_ctx_t *ctx, int x, int y, int r, uint32_t color) {
    lv_draw_rect_dsc_t d; lv_draw_rect_dsc_init(&d);
    d.bg_color=lv_color_hex(color); d.bg_opa=LV_OPA_COVER; d.radius=LV_RADIUS_CIRCLE;
    lv_area_t a={lv_coord_t(x-r),lv_coord_t(y-r),lv_coord_t(x+r),lv_coord_t(y+r)};
    lv_draw_rect(ctx,&d,&a);
}
void coordinator(lv_draw_ctx_t *ctx, int cx, int cy) {
    const Palette &p=palettes[4];
    text(ctx,cx,cy-UI_S(145),UI_S(290),"TILT INDICATOR",p.ink,&lv_font_montserrat_20);
    const int centerY=cy-UI_S(5);
    for (int side : {-1,1}) {
        for (int angle : {0,30}) {
            const float a=angle*kRad;
            line(ctx,point(cx+side*cosf(a)*UI_S(133),centerY+sinf(a)*UI_S(133)),
                     point(cx+side*cosf(a)*UI_S(151),centerY+sinf(a)*UI_S(151)),p.ink,3);
        }
        text(ctx,cx+side*UI_S(153),cy+UI_S(34),UI_S(24),side<0 ? "L" : "R",p.ink);
    }
    if (s_valid) {
        const float a=s_roll*kRad;
        const auto wing=[&](float x,float y) { return point(cx+0.82f*x*SCREEN_W/UI_DESIGN_W*cosf(a)-0.82f*y*SCREEN_W/UI_DESIGN_W*sinf(a),
                                                            centerY+0.82f*x*SCREEN_W/UI_DESIGN_W*sinf(a)+0.82f*y*SCREEN_W/UI_DESIGN_W*cosf(a)); };
        lv_draw_rect_dsc_t shape; lv_draw_rect_dsc_init(&shape);
        shape.bg_color=lv_color_hex(p.ink); shape.bg_opa=LV_OPA_COVER;
        // Rear-view aircraft silhouette: tapered wings with dihedral, tailplane,
        // vertical fin and round fuselage. Each polygon is convex for LVGL.
        for (int side : {-1,1}) {
            lv_point_t wingShape[]={wing(side*7,0),wing(side*120,-13),wing(side*120,-6),wing(side*7,12)};
            lv_draw_polygon(ctx,&shape,wingShape,4);
            lv_point_t tail[]={wing(side*3,-21),wing(side*39,-27),wing(side*40,-22),wing(side*4,-15)};
            lv_draw_polygon(ctx,&shape,tail,4);
        }
        lv_point_t fin[]={wing(-4,-3),wing(-3,-44),wing(3,-44),wing(8,-3)};
        lv_draw_polygon(ctx,&shape,fin,4);
        disc(ctx,cx,centerY,UI_S(11),p.ink);
        disc(ctx,cx,centerY,UI_S(5),0x52606B);
    }
    // Simple side-tilt ball: same calibrated roll angle as the aircraft.
    panel(ctx,cx,cy+UI_S(96),UI_S(188),UI_S(24),0x616C74);
    panel(ctx,cx,cy+UI_S(99),UI_S(182),UI_S(18),0xD2D8D8);
    for (int side : {-1,1}) line(ctx,point(cx+side*UI_S(14),cy+UI_S(96)),
        point(cx+side*UI_S(14),cy+UI_S(120)),0x10151B,2);
    if (s_valid) disc(ctx,cx+int(fmaxf(-30.f,fminf(30.f,s_roll))/30.f*UI_S(75)),cy+UI_S(108),UI_S(8),0x10151B);
}

void draw(lv_event_t *event) {
    const Palette &p=palettes[s_style];
    const bool turn=s_style==4;
    lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(event);
    lv_area_t bounds;
    lv_obj_get_coords(s_view, &bounds);
    const int cx = bounds.x1 + SCREEN_W / 2;
    const int cy = bounds.y1 + SCREEN_H / 2;
    if (s_settings_page) {
        text(ctx, cx, cy - UI_S(176), UI_S(270), "SETTINGS", 0xFFFFFF, &lv_font_montserrat_20);
        char rotation[32];
        snprintf(rotation, sizeof(rotation), "Rotation: %u\xC2\xB0", unsigned(s_rotation));
        text(ctx, cx, cy - UI_S(134), UI_S(300), rotation, 0xAAB4BD);
        panel(ctx, cx, cy - UI_S(104), UI_S(252), UI_S(56), s_power_waiting ? 0x19212A : 0x263D52);
        text(ctx, cx, cy - UI_S(87), UI_S(250), "Rotate 90\xC2\xB0",
             s_power_waiting ? 0x7C8791 : 0xFFFFFF, &lv_font_montserrat_20);
        text(ctx, cx, cy - UI_S(35), UI_S(350), "Hold for one second, then release", 0xAAB4BD);
        panel(ctx, cx, cy, UI_S(252), UI_S(56), s_power_waiting ? 0x263D52 : 0x7D262B);
        text(ctx, cx, cy + UI_S(17), UI_S(250), s_power_waiting ? "Cancel shutdown" : "Shut down",
             0xFFFFFF, &lv_font_montserrat_20);
        if (s_power_message) text(ctx, cx, cy + UI_S(67), UI_S(360), s_power_message, 0xFFE56B);
        if (s_settings_target != SettingsTarget::None && s_touch_message)
            text(ctx, cx, cy + UI_S(89), UI_S(320), s_touch_message, 0xFFFFFF);
        text(ctx, cx, cy + UI_S(117), UI_S(325), "Reconnect USB to turn it back on", 0xAAB4BD);
        text(ctx, cx, cy + UI_S(152), UI_S(235), "Swipe to return", 0xAAB4BD);
        return;
    }
    const int radius = UI_S(217);
    lv_area_t circle = {static_cast<lv_coord_t>(cx - radius), static_cast<lv_coord_t>(cy - radius),
                        static_cast<lv_coord_t>(cx + radius), static_cast<lv_coord_t>(cy + radius)};
    lv_draw_mask_radius_param_t mask;
    lv_draw_mask_radius_init(&mask, &circle, LV_RADIUS_CIRCLE, false);
    const int16_t mask_id = lv_draw_mask_add(&mask, nullptr);

    lv_draw_rect_dsc_t fill;
    lv_draw_rect_dsc_init(&fill);
    fill.bg_color = lv_color_hex(s_valid ? p.sky : 0x15202C);
    fill.bg_opa = LV_OPA_COVER;
    lv_draw_rect(ctx, &fill, &circle);

    if (!turn) {
    if (s_valid) {
        const float c = cosf(s_roll * kRad), s = sinf(s_roll * kRad);
        const float offset = s_pitch * UI_S(3);
        const auto world = [&](float x, float y) {
            return point(cx + x * c + y * s, cy - x * s + y * c);
        };
        const float extent = SCREEN_W * 3.0f;
        lv_point_t earth[4] = {world(-extent, offset), world(extent, offset),
                               world(extent, extent), world(-extent, extent)};
        fill.bg_color = lv_color_hex(p.ground);
        lv_draw_polygon(ctx, &fill, earth, 4);
        line(ctx, world(-extent, offset), world(extent, offset), p.ink, 3);

        // Fixed marks are world pitch values; nose-up moves the positive ladder
        // mark toward the aircraft. Labels stay upright for small-screen reading.
        for (int mark = -80; mark <= 80; mark += 5) {
            if (mark == 0) continue;
            const float y = offset - mark * UI_S(3);
            if (fabsf(y) > UI_S(110)) continue;
            const bool major = mark % 10 == 0;
            const float half = UI_S(major ? (s_style==7 ? 48 : s_style==6 ? 40 : 35) : 18);
            if (mark < 0) {
                line(ctx, world(-half, y), world(-UI_S(5), y), p.ink);
                line(ctx, world(UI_S(5), y), world(half, y), p.ink);
            } else {
                line(ctx, world(-half, y), world(half, y), p.ink);
            }
            if (major) {
                char number[8];
                snprintf(number, sizeof(number), "%d", mark < 0 ? -mark : mark);
                const lv_point_t a = world(-half - UI_S(20), y);
                const lv_point_t b = world(half + UI_S(20), y);
                text(ctx, a.x, a.y - UI_S(7), UI_S(30), number, p.ink);
                text(ctx, b.x, b.y - UI_S(7), UI_S(30), number, p.ink);
            }
        }
    }

    // Fixed bank scale, and a world-aligned index above it.
    const auto bankpoint = [&](float angle, float r) {
        return point(cx + sinf(angle * kRad) * r, cy - cosf(angle * kRad) * r);
    };
    const int ticks[] = {-60, -45, -30, -20, -10, 0, 10, 20, 30, 45, 60};
    for (int angle : ticks) {
        const int length = angle % 30 == 0 ? 15 : 9;
        line(ctx, bankpoint(angle, UI_S(173)), bankpoint(angle, UI_S(173 - length)), p.ink);
    }
    if (s_valid) {
        lv_point_t index[3] = {bankpoint(-s_roll, UI_S(175)), bankpoint(-s_roll - 3, UI_S(190)),
                                bankpoint(-s_roll + 3, UI_S(190))};
        fill.bg_color = lv_color_hex(p.accent);
        lv_draw_polygon(ctx, &fill, index, 3);
    }

    // The aircraft stays fixed to the instrument face. Black under-stroke
    // preserves contrast as the white horizon and pitch ladder pass behind it.
    const auto fixed = [&](int x, int y) { return point(cx + UI_S(x), cy + UI_S(y)); };
    for (int pass = 0; pass < 2; ++pass) {
        const uint32_t color = pass ? p.accent : 0x101820;
        const int width = pass ? 4 : 8;
        if (s_style==5) { // Boeing-inspired stepped, outlined reference wings.
            line(ctx,fixed(-85,0),fixed(-30,0),color,width+1);
            line(ctx,fixed(-30,0),fixed(-30,12),color,width+1);
            line(ctx,fixed(30,12),fixed(30,0),color,width+1);
            line(ctx,fixed(30,0),fixed(85,0),color,width+1);
            line(ctx,fixed(-5,0),fixed(5,0),color,width+2);
            continue;
        }
        if (s_style==6) { // Airbus-inspired L brackets and hollow centre box.
            line(ctx,fixed(-86,0),fixed(-35,0),color,width);
            line(ctx,fixed(-35,0),fixed(-35,16),color,width);
            line(ctx,fixed(35,16),fixed(35,0),color,width);
            line(ctx,fixed(35,0),fixed(86,0),color,width);
            line(ctx,fixed(-6,-6),fixed(6,-6),color,width);
            line(ctx,fixed(6,-6),fixed(6,6),color,width);
            line(ctx,fixed(6,6),fixed(-6,6),color,width);
            line(ctx,fixed(-6,6),fixed(-6,-6),color,width);
            continue;
        }
        if (s_style==7) { // Cessna-inspired analogue miniature aircraft.
            line(ctx,fixed(-83,6),fixed(-17,0),color,width+1);
            line(ctx,fixed(-17,0),fixed(17,0),color,width+1);
            line(ctx,fixed(17,0),fixed(83,6),color,width+1);
            line(ctx,fixed(0,-13),fixed(0,13),color,width);
            continue;
        }
        if (s_style==1) {
            line(ctx,fixed(-70,12),fixed(0,0),color,width);
            line(ctx,fixed(0,0),fixed(70,12),color,width);
            continue;
        }
        line(ctx, fixed(-80, 0), fixed(-30, 0), color, width);
        line(ctx, fixed(-30, 0), fixed(-30, 10), color, width);
        line(ctx, fixed(30, 10), fixed(30, 0), color, width);
        line(ctx, fixed(30, 0), fixed(80, 0), color, width);
        line(ctx, fixed(-12, 6), fixed(0, 0), color, width);
        line(ctx, fixed(0, 0), fixed(12, 6), color, width);
    }

    } else { coordinator(ctx,cx,cy); }

    if (!s_valid || s_calibrating || s_demo || s_touch_message) {
        const char *label = s_touch_message ? s_touch_message : (s_calibrating ? "KEEP STILL - LEVELING" :
                            (!s_valid ? (turn ? "TILT DATA UNAVAILABLE" : "ATTITUDE UNAVAILABLE") : "DEMO"));
        // Touch feedback takes priority briefly so a refused request is visible.
        const uint32_t color = (!s_valid && !s_calibrating && !s_touch_message) ? 0xFF8585 : 0xFFE56B;
        panel(ctx, cx, cy + UI_S(61), UI_S(236), UI_S(29), p.panel);
        text(ctx, cx, cy + UI_S(67), UI_S(230), label, color);
    }
    // Demo remains explicitly labelled even if calibration is also in progress.
    if (s_demo && (s_calibrating || !s_valid || s_touch_message)) {
        text(ctx, cx, cy + UI_S(95), UI_S(120), "DEMO", 0xFFE56B);
    }

    panel(ctx, cx, cy + UI_S(122), UI_S(248), UI_S(54), p.panel);
    char pitch[24], roll[24];
    if (s_valid) {
        snprintf(pitch, sizeof(pitch), "%+.1f\xC2\xB0", static_cast<double>(s_pitch));
        snprintf(roll, sizeof(roll), "%+.1f\xC2\xB0", static_cast<double>(s_roll));
    } else {
        strcpy(pitch, "--");
        strcpy(roll, "--");
    }
    text(ctx, cx - UI_S(63), cy + UI_S(126), UI_S(112), "PITCH", p.muted, &lv_font_montserrat_12);
    text(ctx, cx + UI_S(63), cy + UI_S(126), UI_S(112), "ROLL", p.muted, &lv_font_montserrat_12);
    text(ctx, cx - UI_S(63), cy + UI_S(143), UI_S(112), pitch, p.ink, &lv_font_montserrat_20);
    text(ctx, cx + UI_S(63), cy + UI_S(143), UI_S(112), roll, p.ink, &lv_font_montserrat_20);
    if (*s_status) {
        text(ctx, cx, cy + UI_S(181), UI_S(235), s_status, p.ink, &lv_font_montserrat_12);
    } else if (s_battery >= 0) {
        const char *icon = s_battery > 80 ? LV_SYMBOL_BATTERY_FULL :
                           s_battery > 55 ? LV_SYMBOL_BATTERY_3 :
                           s_battery > 35 ? LV_SYMBOL_BATTERY_2 :
                           s_battery > 12 ? LV_SYMBOL_BATTERY_1 : LV_SYMBOL_BATTERY_EMPTY;
        char gauge[32];
        snprintf(gauge, sizeof(gauge), "%s%s %d%%", s_charging ? LV_SYMBOL_CHARGE : "", icon, s_battery);
        text(ctx, cx, cy + UI_S(181), UI_S(235), gauge,
             s_battery <= 15 && !s_charging ? 0xFF8585 : p.ink);
    }
    text(ctx, cx, cy - UI_S(205), UI_S(260), turn ? "SKYATTITUDE" : p.name, p.ink, &lv_font_montserrat_12);

    if (mask_id != LV_MASK_ID_INV) lv_draw_mask_remove_id(mask_id);
    lv_draw_mask_free_param(&mask);
    lv_draw_arc_dsc_t rim;
    lv_draw_arc_dsc_init(&rim);
    rim.color = lv_color_hex(0x536477);
    rim.width = UI_S(2);
    const lv_point_t center = point(cx, cy);
    lv_draw_arc(ctx, &rim, &center, radius, 0, 360);
}

void event(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_DRAW_MAIN) draw(e);
    else if (lv_event_get_code(e) == LV_EVENT_DELETE) s_view = nullptr;
}
} // namespace

void attitude_view_create() {
    if (s_view) return;
    lv_obj_set_style_bg_color(lv_scr_act(), lv_color_black(), 0);
    s_view = lv_obj_create(lv_scr_act());
    lv_obj_remove_style_all(s_view);
    lv_obj_set_size(s_view, SCREEN_W, SCREEN_H);
    lv_obj_center(s_view);
    lv_obj_clear_flag(s_view, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_view, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_view, event, LV_EVENT_ALL, nullptr);
}

void attitude_view_update(float pitch, float roll, bool valid, bool calibrating, bool demo, float turnRate, float slip) {
    valid = valid && isfinite(pitch) && isfinite(roll) && isfinite(turnRate) && isfinite(slip);
    const float next_turn=valid ? turnRate : 0;
    const float next_slip=valid ? fmaxf(-20.f,fminf(20.f,slip)) : 0;
    const float next_pitch = valid ? fmaxf(-90.0f, fminf(90.0f, pitch)) : 0;
    const float next_roll = valid ? remainderf(roll, 360.0f) : 0;
    if (fabsf(next_pitch - s_pitch) < 0.02f && fabsf(next_roll - s_roll) < 0.02f &&
        fabsf(next_turn-s_turn)<0.02f && fabsf(next_slip-s_slip)<0.02f &&
        valid == s_valid && calibrating == s_calibrating && demo == s_demo) return;
    s_turn=next_turn; s_slip=next_slip;
    s_pitch = next_pitch;
    s_roll = next_roll;
    s_valid = valid;
    s_calibrating = calibrating;
    s_demo = demo;
    if (s_view && !s_settings_page) lv_obj_invalidate(s_view);
}

void attitude_view_set_status(const char *value) {
    if (!value) value = "";
    if (strncmp(s_status, value, sizeof(s_status) - 1) == 0) return;
    snprintf(s_status, sizeof(s_status), "%s", value);
    if (s_view && !s_settings_page) lv_obj_invalidate(s_view);
}

void attitude_view_set_battery(int percent, bool charging) {
    if (percent < 0 || percent > 100) percent = -1;
    if (s_battery == percent && s_charging == charging) return;
    s_battery = percent;
    s_charging = charging;
    if (s_view && !s_settings_page && !*s_status) lv_obj_invalidate(s_view);
}

void attitude_view_set_settings_page(bool visible) {
    if (s_settings_page == visible) return;
    s_settings_page = visible;
    s_settings_target = SettingsTarget::None;
    if (s_view) lv_obj_invalidate(s_view);
}
void attitude_view_set_rotation(uint16_t degrees) {
    if (s_rotation == degrees) return;
    s_rotation = degrees;
    if (s_view && s_settings_page) lv_obj_invalidate(s_view);
}

void attitude_view_set_rotate_cb(void (*cb)()) { s_rotate_cb = cb; }

void attitude_view_set_power_message(const char *message, bool waiting) {
    if (s_power_message == message && s_power_waiting == waiting) return;
    s_power_message = message;
    s_power_waiting = waiting;
    if (s_view && s_settings_page) lv_obj_invalidate(s_view);
}

void attitude_view_set_power_cb(void (*cb)()) { s_power_cb = cb; }

void attitude_view_set_calibrate_cb(bool (*cb)()) { s_calibrate_cb = cb; }

void attitude_view_set_face_step_cb(bool (*cb)(int step)) { s_face_step_cb = cb; }

bool attitude_view_touch_sample(int contacts, uint32_t nowMs, int x, int y) {
    const TouchHold::Result result = s_touch_hold.update(contacts, nowMs, x, y);
    if (s_settings_page && contacts == 1 && result.pressed) {
        SettingsTarget target = SettingsTarget::None;
        if (abs(x - SCREEN_W / 2) <= UI_S(126)) {
            const int dy = y - SCREEN_H / 2;
            if (!s_power_waiting && dy >= -UI_S(104) && dy <= -UI_S(48))
                target = SettingsTarget::Rotate;
            else if (dy >= 0 && dy <= UI_S(56))
                target = SettingsTarget::Shutdown;
        }
        if (result.heldMs == 0) s_settings_target = target;
        else if (target != s_settings_target) s_settings_target = SettingsTarget::None;
    }
    if (result.trigger) {
        if (s_settings_page) {
            if (s_settings_target == SettingsTarget::Shutdown && s_power_cb) s_power_cb();
            else if (s_settings_target == SettingsTarget::Rotate && s_rotate_cb) s_rotate_cb();
            touch_message(nullptr, nowMs);
        } else {
            const bool accepted = s_calibrate_cb && s_calibrate_cb();
            touch_message(accepted ? "KEEP STILL - LEVELING" : "LEVEL REQUEST REFUSED", nowMs);
        }
    } else if (result.cancelled) {
        touch_message("TOUCH LOST - TRY AGAIN", nowMs);
    } else if (result.faceStep) {
        const bool saved = s_face_step_cb && s_face_step_cb(result.faceStep);
        touch_message(saved ? nullptr : "COULD NOT SAVE FACE", nowMs);
    } else if (result.pressed && !result.moved &&
               (!s_settings_page || s_settings_target != SettingsTarget::None)) {
        const char *prompt = s_settings_page ? (result.armed ? "Release to confirm" : "Keep holding") :
                             (result.armed ? "RELEASE TO LEVEL" : "HOLD 1 SECOND TO LEVEL");
        touch_message(prompt, nowMs, true);
    } else if (s_touch_message_persistent ||
               (s_touch_message && uint32_t(nowMs - s_touch_message_at) >= 2500)) {
        touch_message(nullptr, nowMs);
    }
    if (!result.pressed) s_settings_target = SettingsTarget::None;
    return result.pressed;
}

void attitude_view_set_style(uint8_t style) {
    if (style>7) style=0;
    if (s_style==style) return;
    s_style=style;
    if (s_view) lv_obj_invalidate(s_view);
}
