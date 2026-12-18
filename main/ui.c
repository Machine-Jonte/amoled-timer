#include "ui.h"

#include <stdio.h>
#include <string.h>

#include "lvgl.h"

LV_FONT_DECLARE(font_light_96);
LV_FONT_DECLARE(font_light_72);
LV_FONT_DECLARE(font_light_56);
LV_FONT_DECLARE(font_light_40);
LV_FONT_DECLARE(font_regular_22);

#define SCREEN        466
#define C_BG          lv_color_hex(0x000000)
#define C_ALARM       lv_color_hex(0xB3122E)   /* deep red */
#define C_TEXT        lv_color_hex(0xF2F2F2)
#define C_SOFT        lv_color_hex(0xA6A6A6)
#define C_DIM         lv_color_hex(0x6E6E6E)
#define C_FAINT       lv_color_hex(0x2A2A2A)
#define C_ACCENT      lv_color_hex(0xE8A33D)   /* amber */

#define REFRESH_MS    50
#define SHIFT_MS      (60 * 1000)              /* move everything a little against burn-in */
#define FLASH_US      (500 * 1000)

static const timekeeper_t *s_tk;
static ui_callbacks_t s_cb;

static lv_obj_t *s_root;       /* holds everything; shifted against burn-in */
static lv_obj_t *s_arc;        /* timer progress around the edge */
static lv_obj_t *s_digits_row;
static lv_obj_t *s_digits;
static lv_obj_t *s_tenths;
static lv_obj_t *s_wheels;     /* the timer's H : M : S rollers */
static lv_obj_t *s_roll_h, *s_roll_m, *s_roll_s;
static lv_obj_t *s_status;
static lv_obj_t *s_reset;
static lv_obj_t *s_battery;
static lv_obj_t *s_catcher;    /* full-screen touch target while the alarm rings */

static char s_last_digits[16];
static char s_last_tenths[4];
static int s_shift_step;
static bool s_flash_red;

static void set_text_if(lv_obj_t *label, const char *text)
{
    const char *cur = lv_label_get_text(label);
    if (!cur || strcmp(cur, text) != 0) {
        lv_label_set_text(label, text);
    }
}

static void set_hidden(lv_obj_t *obj, bool hidden)
{
    if (hidden != lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        if (hidden) {
            lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_label_set_text(l, "");
    return l;
}

static lv_obj_t *bare(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static int32_t wheels_seconds(void)
{
    return (int32_t)lv_roller_get_selected(s_roll_h) * 3600
         + (int32_t)lv_roller_get_selected(s_roll_m) * 60
         + (int32_t)lv_roller_get_selected(s_roll_s);
}

static void wheel_changed(lv_event_t *e)
{
    (void)e;
    if (s_cb.preset_changed) {
        s_cb.preset_changed(wheels_seconds());
    }
    ui_refresh();
}

static lv_obj_t *roller(lv_obj_t *parent, const char *options, lv_roller_mode_t mode, int width)
{
    lv_obj_t *r = lv_roller_create(parent);
    lv_roller_set_options(r, options, mode);
    lv_obj_set_width(r, width);
    lv_obj_set_style_text_font(r, &font_light_56, 0);
    lv_obj_set_style_text_color(r, lv_color_hex(0x4A4A4A), 0);
    lv_obj_set_style_text_align(r, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(r, 14, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_set_style_pad_all(r, 0, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, LV_PART_SELECTED);
    lv_obj_set_style_text_color(r, C_TEXT, LV_PART_SELECTED);
    lv_obj_set_style_text_font(r, &font_light_56, LV_PART_SELECTED);
    lv_obj_set_style_anim_duration(r, 180, 0);
    lv_roller_set_visible_row_count(r, 3);   /* after the font and spacing: it sizes from them */
    lv_obj_add_event_cb(r, wheel_changed, LV_EVENT_VALUE_CHANGED, NULL);
    return r;
}

static lv_obj_t *colon(lv_obj_t *parent)
{
    lv_obj_t *c = label(parent, &font_light_56, C_SOFT);
    lv_label_set_text(c, ":");
    lv_obj_set_style_pad_bottom(c, 6, 0);
    return c;
}

static void reset_clicked(lv_event_t *e)
{
    (void)e;
    if (s_cb.reset) {
        s_cb.reset();
    }
    ui_sync_preset();
    ui_refresh();
}

static void catcher_pressed(lv_event_t *e)
{
    (void)e;
    if (s_cb.dismiss) {
        s_cb.dismiss();
    }
    ui_refresh();
}

static void refresh_timer_cb(lv_timer_t *t)
{
    (void)t;
    ui_refresh();
}

static void shift_cb(lv_timer_t *t)
{
    (void)t;
    /* Eight positions on a 4 px circle around the centre, one step a minute. */
    static const int8_t dx[] = { 0, 3, 4, 3, 0, -3, -4, -3 };
    static const int8_t dy[] = { -4, -3, 0, 3, 4, 3, 0, -3 };
    s_shift_step = (s_shift_step + 1) % 8;
    lv_obj_set_pos(s_root, dx[s_shift_step], dy[s_shift_step]);
}

void ui_init(const timekeeper_t *tk, const ui_callbacks_t *cb)
{
    s_tk = tk;
    s_cb = *cb;

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, C_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    s_root = bare(scr);
    lv_obj_set_size(s_root, SCREEN, SCREEN);

    s_arc = lv_arc_create(s_root);
    lv_obj_set_size(s_arc, SCREEN - 14, SCREEN - 14);
    lv_obj_center(s_arc);
    lv_arc_set_rotation(s_arc, 270);
    lv_arc_set_bg_angles(s_arc, 0, 360);
    lv_arc_set_range(s_arc, 0, 1000);
    lv_obj_remove_style(s_arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(s_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(s_arc, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_arc, C_FAINT, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_arc, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_arc, C_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(s_arc, false, LV_PART_INDICATOR);

    /* Big digits and, for the stopwatch under an hour, smaller tenths on the same baseline. */
    s_digits_row = bare(s_root);
    lv_obj_set_size(s_digits_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_digits_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_digits_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_align(s_digits_row, LV_ALIGN_CENTER, 0, -6);
    s_digits = label(s_digits_row, &font_light_96, C_TEXT);
    s_tenths = label(s_digits_row, &font_light_40, C_SOFT);
    lv_obj_set_style_pad_bottom(s_tenths, font_light_96.base_line - font_light_40.base_line, 0);

    s_wheels = bare(s_root);
    lv_obj_set_size(s_wheels, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_wheels, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_wheels, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_wheels, 4, 0);
    lv_obj_align(s_wheels, LV_ALIGN_CENTER, 0, -22);
    s_roll_h = roller(s_wheels, "0\n1\n2\n3\n4\n5\n6\n7\n8\n9", LV_ROLLER_MODE_NORMAL, 64);
    colon(s_wheels);
    static char sixty[60 * 3];
    char *p = sixty;
    for (int i = 0; i < 60; i++) {
        p += sprintf(p, i ? "\n%02d" : "%02d", i);
    }
    s_roll_m = roller(s_wheels, sixty, LV_ROLLER_MODE_INFINITE, 100);
    colon(s_wheels);
    s_roll_s = roller(s_wheels, sixty, LV_ROLLER_MODE_INFINITE, 100);

    s_status = label(s_root, &font_regular_22, C_SOFT);
    lv_obj_align(s_status, LV_ALIGN_CENTER, 0, 86);

    s_reset = lv_button_create(s_root);
    lv_obj_remove_style_all(s_reset);
    lv_obj_set_size(s_reset, 148, 54);
    lv_obj_set_style_radius(s_reset, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(s_reset, 2, 0);
    lv_obj_set_style_border_color(s_reset, lv_color_hex(0x505050), 0);
    lv_obj_set_style_bg_color(s_reset, lv_color_hex(0x262626), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(s_reset, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(s_reset, 16);
    lv_obj_align(s_reset, LV_ALIGN_CENTER, 0, 136);
    lv_obj_t *rl = label(s_reset, &font_regular_22, C_TEXT);
    lv_label_set_text(rl, "Reset");
    lv_obj_center(rl);
    lv_obj_add_event_cb(s_reset, reset_clicked, LV_EVENT_CLICKED, NULL);

    s_battery = label(s_root, &font_regular_22, C_DIM);
    lv_obj_align(s_battery, LV_ALIGN_BOTTOM_MID, 0, -36);
    set_hidden(s_battery, true);

    s_catcher = bare(scr);
    lv_obj_set_size(s_catcher, SCREEN, SCREEN);
    lv_obj_add_flag(s_catcher, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_catcher, catcher_pressed, LV_EVENT_PRESSED, NULL);
    set_hidden(s_catcher, true);

    ui_sync_preset();
    ui_refresh();
    lv_timer_create(refresh_timer_cb, REFRESH_MS, NULL);
    lv_timer_create(shift_cb, SHIFT_MS, NULL);
}

void ui_sync_preset(void)
{
    int32_t s = s_tk->tm_preset_s;
    lv_roller_set_selected(s_roll_h, (uint32_t)(s / 3600), LV_ANIM_OFF);
    lv_roller_set_selected(s_roll_m, (uint32_t)((s / 60) % 60), LV_ANIM_OFF);
    lv_roller_set_selected(s_roll_s, (uint32_t)(s % 60), LV_ANIM_OFF);
}

void ui_refresh(void)
{
    if (!s_tk) {
        return;
    }
    const timekeeper_t *tk = s_tk;
    /* Bean draws the screen itself (bean_mode.c); the timer hides underneath. */
    bool bean = tk->mode == TK_MODE_BEAN;
    set_hidden(s_root, bean);
    if (bean) {
        return;
    }
    int64_t now = s_cb.now_us();
    bool timer = tk->mode == TK_MODE_TIMER;
    tk_state_t st = timer ? tk->tm_state : tk->sw_state;
    bool setting = timer && st == TK_IDLE;
    bool ringing = tk_ringing(tk);

    /* Digits */
    char digits[16], tenths[4];
    if (timer) {
        tk_format(tk_timer_left_us(tk, now), true, tk->tm_preset_s >= 3600, digits, sizeof(digits),
                  tenths, sizeof(tenths));
    } else {
        tk_format(tk_stopwatch_us(tk, now), false, false, digits, sizeof(digits), tenths, sizeof(tenths));
    }
    if (strcmp(digits, s_last_digits) != 0) {
        const lv_font_t *f = strlen(digits) > 5 ? &font_light_72 : &font_light_96;
        if (lv_obj_get_style_text_font(s_digits, 0) != f) {
            lv_obj_set_style_text_font(s_digits, f, 0);
            /* Sit the tenths on the big digits' baseline. */
            lv_obj_set_style_pad_bottom(s_tenths, f->base_line - font_light_40.base_line, 0);
        }
        lv_label_set_text(s_digits, digits);
        strcpy(s_last_digits, digits);
    }
    if (strcmp(tenths, s_last_tenths) != 0) {
        char t[6];
        snprintf(t, sizeof(t), tenths[0] ? ".%s" : "", tenths);
        lv_label_set_text(s_tenths, t);
        strcpy(s_last_tenths, tenths);
    }
    set_hidden(s_digits_row, setting);
    set_hidden(s_wheels, !setting);
    lv_obj_set_style_text_color(s_digits, st == TK_PAUSED ? C_SOFT : C_TEXT, 0);

    /* Progress ring: the share of the timer left. */
    bool show_arc = timer && (st == TK_RUNNING || st == TK_PAUSED);
    set_hidden(s_arc, !show_arc);
    if (show_arc && tk->tm_preset_s > 0) {
        int64_t total = (int64_t)tk->tm_preset_s * 1000000;
        int32_t v = (int32_t)(tk_timer_left_us(tk, now) * 1000 / total);
        if (lv_arc_get_value(s_arc) != v) {
            lv_arc_set_value(s_arc, v);
        }
    }

    /* Status line */
    const char *status = "";
    if (ringing) {
        status = "Time is up";
    } else if (st == TK_PAUSED) {
        status = "Paused";
    } else if (setting) {
        status = tk->tm_preset_s > 0 ? "Press PWR to start" : "Set a time";
    } else if (!timer && st == TK_IDLE) {
        status = "Press PWR to start";
    }
    set_text_if(s_status, status);
    lv_obj_set_style_text_color(s_status, st == TK_PAUSED ? C_ACCENT : C_SOFT, 0);

    set_hidden(s_reset, st != TK_PAUSED);

    /* Alarm: the whole screen flashes red, any touch dismisses it. */
    set_hidden(s_catcher, !ringing);
    bool red = ringing && ((now / FLASH_US) % 2 == 0);
    if (red != s_flash_red) {
        lv_obj_set_style_bg_color(lv_screen_active(), red ? C_ALARM : C_BG, 0);
        s_flash_red = red;
    }
}

void ui_set_battery(bool present, int percent, bool charging)
{
    set_hidden(s_battery, !present);
    if (present) {
        char text[24];
        snprintf(text, sizeof(text), charging ? "%d%%  charging" : "%d%%", percent);
        set_text_if(s_battery, text);
    }
}
