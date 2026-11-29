// SPDX-License-Identifier: Apache-2.0
#include "mui.h"

#include <stdint.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <map>
#include <tuple>
#include <vector>

#include "home_icons.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#else
#include <mutex>
#endif

#ifdef ESP_PLATFORM
extern const uint8_t inter_regular_ttf_start[] asm("_binary_Inter_Regular_ttf_start");
extern const uint8_t inter_regular_ttf_end[] asm("_binary_Inter_Regular_ttf_end");
extern const uint8_t inter_semibold_ttf_start[] asm("_binary_Inter_SemiBold_ttf_start");
extern const uint8_t inter_semibold_ttf_end[] asm("_binary_Inter_SemiBold_ttf_end");
#else
extern "C" const uint8_t inter_regular_ttf[], inter_semibold_ttf[];
extern "C" const size_t inter_regular_ttf_size, inter_semibold_ttf_size;
#define inter_regular_ttf_start inter_regular_ttf
#define inter_regular_ttf_end (inter_regular_ttf + inter_regular_ttf_size)
#define inter_semibold_ttf_start inter_semibold_ttf
#define inter_semibold_ttf_end (inter_semibold_ttf + inter_semibold_ttf_size)
#endif

namespace mui {

const Accent VIOLET = {0x8C73FF, 0x4A2DB0, 0x7A5BF5, 0xFFFFFF, 0x2E224E, 0x100C1C};
const Accent CYAN = {0x6FE3F7, 0x1E8FB0, 0x54D9F2, 0x041820, 0x163A46, 0x081016};
const Accent AMBER = {0xF7CE7E, 0xB07A1E, 0xF0B858, 0x2A1A05, 0x3C2C14, 0x140E06};
const Accent GREEN = {0x8EE6B5, 0x2E7D4F, 0x7AD6A0, 0x06200F, 0x163626, 0x08140C};

namespace {
lv_color_t hex(uint32_t c)
{
    return lv_color_hex(c);
}

template <typename T>
T *state_of(lv_obj_t *o)
{
    return static_cast<T *>(lv_obj_get_user_data(o));
}

template <typename T>
void delete_state(lv_event_t *e)
{
    delete static_cast<T *>(lv_event_get_user_data(e));
}

const lv_font_t *symbols(int px)
{
    if (px >= 40) {
        return &lv_font_montserrat_48;
    }
    if (px >= 28) {
        return &lv_font_montserrat_32;
    }
    if (px >= 22) {
        return &lv_font_montserrat_24;
    }
    if (px >= 18) {
        return &lv_font_montserrat_20;
    }
    if (px >= 15) {
        return &lv_font_montserrat_16;
    }
    if (px >= 13) {
        return &lv_font_montserrat_14;
    }
    return &lv_font_montserrat_12;
}
}  // namespace

// ---- type ------------------------------------------------------------------
namespace {
// tiny_ttf looks every glyph up in LVGL's cache (a red-black tree behind a
// mutex): twice more for the kerning pair, ~24 us a glyph. Measuring a short
// label's text took ~0.8 ms, and labels are measured again on every layout,
// so a Glimdock page spent ~30 ms in layout. A wrapper font answers repeats
// from small direct-mapped tables and asks tiny_ttf only on a miss; drawing
// still goes to tiny_ttf (the wrapper shares its data).
struct FastFont {
    lv_font_t font;  // first: the wrapper LVGL sees
    const lv_font_t *ttf;
    struct Glyph {
        uint32_t letter;
        bool found;
        lv_font_glyph_dsc_t dsc;
    } glyphs[256];
    struct Pair {
        uint32_t a, b;
        uint16_t adv;
    } pairs[512];
};

#ifdef ESP_PLATFORM
portMUX_TYPE fast_lock = portMUX_INITIALIZER_UNLOCKED;  // the draw threads measure text too
struct Locked {
    Locked()
    {
        portENTER_CRITICAL(&fast_lock);
    }
    ~Locked()
    {
        portEXIT_CRITICAL(&fast_lock);
    }
};
#else
std::mutex fast_mutex;
struct Locked {
    std::lock_guard<std::mutex> g{fast_mutex};
};
#endif

bool fast_glyph_dsc(const lv_font_t *font, lv_font_glyph_dsc_t *out, uint32_t letter, uint32_t next)
{
    FastFont *ff = static_cast<FastFont *>(font->user_data);
    const lv_font_t *ttf = ff->ttf;
    if (letter < 0x20) {
        return ttf->get_glyph_dsc(ttf, out, letter, next);
    }
    // Latin-1 keeps its own slot; each block of 256 above it is shifted by 32,
    // so Cyrillic (U+0400-045F) lands on 0x80-0xDF: Latin-1's unused controls
    // and symbols, not the digits and capitals it would share with ASCII.
    FastFont::Glyph &g = ff->glyphs[(letter + (letter >> 8) * 32u) & 255];
    bool hit, found;
    {
        Locked l;
        hit = g.letter == letter;
        if (hit) {
            found = g.found;
            *out = g.dsc;
        }
    }
    if (!hit) {
        lv_font_glyph_dsc_t d = {};
        found = ttf->get_glyph_dsc(ttf, &d, letter, 0);
        *out = d;
        Locked l;
        g.dsc = d, g.found = found, g.letter = letter;
    }
    if (!found || next < 0x20 || font->kerning != LV_FONT_KERNING_NORMAL) {
        return found;
    }
    FastFont::Pair &p = ff->pairs[(letter * 31u + next) & 511];
    uint16_t adv = 0;
    {
        Locked l;
        hit = p.a == letter && p.b == next;
        adv = p.adv;
    }
    if (!hit) {
        lv_font_glyph_dsc_t d = {};
        ttf->get_glyph_dsc(ttf, &d, letter, next);
        adv = d.adv_w;
        Locked l;
        p.adv = adv, p.a = letter, p.b = next;
    }
    out->adv_w = adv;
    return found;
}

lv_font_t *fast_font(lv_font_t *ttf)
{
#ifdef ESP_PLATFORM
    auto *ff = static_cast<FastFont *>(heap_caps_calloc(1, sizeof(FastFont), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#else
    auto *ff = static_cast<FastFont *>(calloc(1, sizeof(FastFont)));
#endif
    if (!ff) {
        return ttf;
    }
    ff->ttf = ttf;
    ff->font = *ttf;  // metrics, the bitmap callbacks and tiny_ttf's data
    ff->font.get_glyph_dsc = fast_glyph_dsc;
    ff->font.user_data = ff;
    return &ff->font;
}
}  // namespace

const lv_font_t *font(int px, bool semi)
{
    static std::map<int, lv_font_t *> cache;
    px = std::max(6, px);
    const int key = px * 2 + (semi ? 1 : 0);
    auto it = cache.find(key);
    if (it != cache.end()) {
        return it->second;
    }
    const uint8_t *start = semi ? inter_semibold_ttf_start : inter_regular_ttf_start;
    const uint8_t *end = semi ? inter_semibold_ttf_end : inter_regular_ttf_end;
    lv_font_t *ttf = lv_tiny_ttf_create_data_ex(start, size_t(end - start), px, LV_FONT_KERNING_NORMAL, px >= 40 ? 64 : 384);  // glyphs kept rendered: a miss redraws from the outline
    if (!ttf) {
        return symbols(px);
    }
    lv_font_t *f = fast_font(ttf);
    f->fallback = symbols(px);
    cache[key] = f;
    return f;
}

int text_width(const char *text, int px, bool semi)
{
    lv_point_t p;
    lv_text_get_size(&p, text, font(px, semi), px >= 30 ? -1 : 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return p.x;
}

// ---- backdrop --------------------------------------------------------------
// Flat, as Vibe Mode: the panel stays true black. Kept as an object so the
// apps can still show or hide "their" background.
lv_obj_t *backdrop(lv_obj_t *parent, const Backdrop &)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_set_size(o, 1, 1);
    return o;
}

// ---- primitives -------------------------------------------------------------
lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, int radius)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, std::max(1, w), std::max(1, h));
    lv_obj_remove_flag(o, lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
    lv_obj_set_style_radius(o, radius, 0);
    return o;
}

lv_obj_t *label(lv_obj_t *parent, const char *text, int x, int y, int w, uint32_t color, int px, bool semi,
                lv_text_align_t align)
{
    // The text comes last: a label measures its text again on every style
    // and size change (six or more times here).
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text_static(l, "");
    lv_obj_set_pos(l, x, y);
    const lv_font_t *f = font(px, semi);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, hex(color), 0);
    lv_obj_set_style_text_align(l, align, 0);
    if (px >= 30) {
        lv_obj_set_style_text_letter_space(l, -1, 0);
    }
    if (w > 0) {
        lv_obj_set_width(l, w);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(l, lv_font_get_line_height(f));
    }
    lv_label_set_text(l, text);
    return l;
}

void wrap_label(lv_obj_t *l)
{
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(l, LV_SIZE_CONTENT);
}

namespace {
// The next character of UTF-8 text (0 at its end).
uint32_t next_char(const char *t, size_t &i)
{
    const uint8_t c = uint8_t(t[i]);
    if (!c) {
        return 0;
    }
    const int n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : 4;
    uint32_t cp = n == 1 ? c : n == 2 ? c & 0x1F : n == 3 ? c & 0x0F : c & 0x07;
    ++i;
    for (int k = 1; k < n && (uint8_t(t[i]) & 0xC0) == 0x80; ++k, ++i) {
        cp = (cp << 6) | (uint8_t(t[i]) & 0x3F);
    }
    return cp;
}
}  // namespace

void center_ink(lv_obj_t *l)
{
    const lv_font_t *f = lv_obj_get_style_text_font(l, LV_PART_MAIN);
    const char *t = lv_label_get_text(l);
    if (!f || !t || !*t) {
        return;
    }
    // Where LVGL draws a glyph: its box's top is the baseline (line_height -
    // base_line from the line's top) less box_h and ofs_y.
    const int baseline = f->line_height - f->base_line;
    int x = 0, left = INT32_MAX, right = INT32_MIN, top = INT32_MAX, bottom = INT32_MIN;
    size_t i = 0;
    for (uint32_t letter = next_char(t, i); letter;) {
        size_t j = i;
        const uint32_t next = next_char(t, j);
        lv_font_glyph_dsc_t g = {};
        if (lv_font_get_glyph_dsc(f, &g, letter, next) && g.box_w && g.box_h) {
            const int gx = x + g.ofs_x, gy = baseline - g.box_h - g.ofs_y;
            left = std::min(left, gx), right = std::max(right, gx + int(g.box_w));
            top = std::min(top, gy), bottom = std::max(bottom, gy + int(g.box_h));
        }
        x += g.adv_w;
        letter = next, i = j;
    }
    if (left > right) {
        return;  // only spaces
    }
    // Twice the shift, rounded half away: the label's box is x by line_height.
    const int dx = x - (left + right), dy = f->line_height - (top + bottom);
    lv_obj_set_style_translate_x(l, (dx + (dx < 0 ? -1 : 1)) / 2, 0);
    lv_obj_set_style_translate_y(l, (dy + (dy < 0 ? -1 : 1)) / 2, 0);
}

void lit_edge(lv_obj_t *) {}

// Vibe Mode surfaces: solid near-black card with a hairline edge.
void style_glass(lv_obj_t *o, const Accent &, lv_opa_t)
{
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, hex(CARD), 0);
    lv_obj_set_style_bg_grad_dir(o, LV_GRAD_DIR_NONE, 0);
    lv_obj_set_style_bg_main_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(o, 1, 0);
    lv_obj_set_style_border_color(o, hex(EDGE), 0);
    lv_obj_set_style_border_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(o, LV_BORDER_SIDE_FULL, 0);
    lv_obj_set_style_shadow_opa(o, LV_OPA_TRANSP, 0);
}

void clear_glass(lv_obj_t *o)
{
    lv_obj_set_style_bg_grad_dir(o, LV_GRAD_DIR_NONE, 0);
    lv_obj_set_style_bg_main_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(o, LV_BORDER_SIDE_FULL, 0);
    lv_obj_set_style_shadow_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_transform_width(o, 0, 0);
    lv_obj_set_style_transform_height(o, 0, 0);
}

lv_obj_t *glass(lv_obj_t *parent, int x, int y, int w, int h, int radius, const Accent &a)
{
    lv_obj_t *o = box(parent, x, y, w, h, radius);
    style_glass(o, a);
    return o;
}

// The accent as one solid colour (no gradient, no glow).
void style_fill(lv_obj_t *o, const Accent &a, bool)
{
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_main_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, hex(a.glow), 0);
    lv_obj_set_style_bg_grad_dir(o, LV_GRAD_DIR_NONE, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_shadow_opa(o, LV_OPA_TRANSP, 0);
}

void press_fx(lv_obj_t *o)
{
    static bool ready = false;
    static lv_style_t normal_small, pressed_small, normal_big, pressed_big;
    static lv_style_transition_dsc_t back, in;
    static const lv_style_prop_t props[] = {LV_STYLE_TRANSFORM_WIDTH, LV_STYLE_TRANSFORM_HEIGHT, LV_STYLE_PROP_INV};
    if (!ready) {
        ready = true;
        lv_style_transition_dsc_init(&back, props, lv_anim_path_overshoot, 220, 0, nullptr);
        lv_style_transition_dsc_init(&in, props, lv_anim_path_ease_out, 60, 0, nullptr);
        for (lv_style_t *s : {
                    &normal_small, &pressed_small, &normal_big, &pressed_big
                }) lv_style_init(s);
        lv_style_set_transition(&normal_small, &back);
        lv_style_set_transition(&normal_big, &back);
        lv_style_set_transition(&pressed_small, &in);
        lv_style_set_transition(&pressed_big, &in);
        lv_style_set_transform_width(&pressed_small, -3);
        lv_style_set_transform_height(&pressed_small, -2);
        lv_style_set_transform_width(&pressed_big, -8);
        lv_style_set_transform_height(&pressed_big, -5);
    }
    // The width as set (buttons and cards have fixed sizes): updating the
    // layout to measure it laid the whole screen out again for every button,
    // ~6 ms each on a Glimdock page (most of a 56 ms rebuild).
    int32_t w = lv_obj_get_style_width(o, LV_PART_MAIN);
    if (!LV_COORD_IS_PX(w)) {
        lv_obj_update_layout(o);
        w = lv_obj_get_width(o);
    }
    const bool big = w > 200;
    lv_obj_add_style(o, big ? &normal_big : &normal_small, 0);
    lv_obj_add_style(o, big ? &pressed_big : &pressed_small, LV_STATE_PRESSED);
}

lv_obj_t *fill_button(lv_obj_t *parent, int x, int y, int w, int h, const char *text, const Accent &a, int px)
{
    lv_obj_t *b = box(parent, x, y, w, h, LV_RADIUS_CIRCLE);
    style_fill(b, a, true);
    const lv_font_t *f = font(px, true);
    label(b, text, 0, (h - lv_font_get_line_height(f)) / 2, w, a.ink, px, true, LV_TEXT_ALIGN_CENTER);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    press_fx(b);
    return b;
}

lv_obj_t *field_button(lv_obj_t *parent, int x, int y, int w, int h, const char *text, int px, uint32_t color)
{
    lv_obj_t *b = box(parent, x, y, w, h, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_color(b, hex(FIELD), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, hex(EDGE), LV_STATE_PRESSED);
    if (text && *text) {
        const lv_font_t *f = font(px, true);
        label(b, text, 0, (h - lv_font_get_line_height(f)) / 2, w, color, px, true, LV_TEXT_ALIGN_CENTER);
    }
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    press_fx(b);
    return b;
}

// ---- toggle -------------------------------------------------------------------
namespace {
struct ToggleState {
    bool on;
    const Accent *a;
    float k;
    lv_obj_t *knob;
};
void anim_x(void *o, int32_t v)
{
    lv_obj_set_x(static_cast<lv_obj_t *>(o), v);
}
void anim_w(void *o, int32_t v)
{
    lv_obj_set_width(static_cast<lv_obj_t *>(o), v);
}

void toggle_style(lv_obj_t *t, ToggleState *s)
{
    if (s->on) {
        style_fill(t, *s->a, false);
    } else {
        lv_obj_set_style_bg_grad_dir(t, LV_GRAD_DIR_NONE, 0);
        lv_obj_set_style_bg_color(t, hex(OFF), 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_main_opa(t, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(t, 0, 0);
        lv_obj_set_style_shadow_opa(t, LV_OPA_TRANSP, 0);
    }
}

void toggle_clicked(lv_event_t *e)
{
    lv_obj_t *t = lv_event_get_current_target_obj(e);
    toggle_set(t, !state_of<ToggleState>(t)->on, true);
    lv_obj_send_event(t, LV_EVENT_VALUE_CHANGED, nullptr);
}
}  // namespace

lv_obj_t *toggle(lv_obj_t *parent, int x, int y, bool on, const Accent &a, float k)
{
    lv_obj_t *t = box(parent, x, y, int(56 * k), int(32 * k), LV_RADIUS_CIRCLE);
    auto *s = new ToggleState{on, &a, k, nullptr};
    lv_obj_set_user_data(t, s);
    lv_obj_add_event_cb(t, delete_state<ToggleState>, LV_EVENT_DELETE, s);
    s->knob = box(t, int((on ? 27 : 3) * k), int(3 * k), int(26 * k), int(26 * k), LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_color(s->knob, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s->knob, LV_OPA_COVER, 0);
    toggle_style(t, s);
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(t, int32_t(8 * k));
    lv_obj_add_event_cb(t, toggle_clicked, LV_EVENT_CLICKED, nullptr);
    return t;
}

bool toggle_on(lv_obj_t *t)
{
    return state_of<ToggleState>(t)->on;
}

void toggle_set(lv_obj_t *t, bool on, bool anim)
{
    ToggleState *s = state_of<ToggleState>(t);
    s->on = on;
    toggle_style(t, s);
    const int32_t to = int32_t((on ? 27 : 3) * s->k);
    lv_anim_delete(s->knob, anim_x);
    if (!anim) {
        lv_obj_set_x(s->knob, to);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s->knob);
    lv_anim_set_exec_cb(&a, anim_x);
    lv_anim_set_values(&a, lv_obj_get_x(s->knob), to);
    lv_anim_set_duration(&a, 220);
    lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
    lv_anim_start(&a);
}

// ---- bar -------------------------------------------------------------------------
namespace {
bool entry_animations = true;
}
void set_entry_animations(bool on)
{
    entry_animations = on;
}

lv_obj_t *bar(lv_obj_t *parent, int x, int y, int w, int h, int pct, const Accent &a, bool grow)
{
    lv_obj_t *track = box(parent, x, y, w, h, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_color(track, hex(EDGE), 0);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    const int fw = std::max(0, std::min(w, w * pct / 100));
    lv_obj_t *fill = box(track, 0, 0, fw, h, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(fill, hex(a.glow), 0);
    if (fw < 1) {
        lv_obj_add_flag(fill, LV_OBJ_FLAG_HIDDEN);
    }
    if (grow && entry_animations && fw > 0) {
        lv_obj_set_width(fill, 1);
        lv_anim_t an;
        lv_anim_init(&an);
        lv_anim_set_var(&an, fill);
        lv_anim_set_exec_cb(&an, anim_w);
        lv_anim_set_values(&an, std::min(h, fw), fw);
        lv_anim_set_duration(&an, 380);
        lv_anim_set_path_cb(&an, lv_anim_path_ease_out);
        lv_anim_start(&an);
    }
    return track;
}

void bar_set(lv_obj_t *b, int pct)
{
    lv_obj_t *fill = lv_obj_get_child(b, 0);
    const int32_t w = lv_obj_get_width(b), fw = std::max<int32_t>(0, std::min<int32_t>(w, w * pct / 100));
    const bool hidden = lv_obj_has_flag(fill, LV_OBJ_FLAG_HIDDEN);
    if (!lv_anim_get(fill, anim_w) && (fw < 1 ? hidden : !hidden && lv_obj_get_style_width(fill, LV_PART_MAIN) == fw)) {
        return;  // as it is: no redraw
    }
    lv_anim_delete(fill, anim_w);
    if (fw < 1) {
        lv_obj_add_flag(fill, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(fill, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_width(fill, fw);
}

void set_text(lv_obj_t *label, const char *text)
{
    const char *now = lv_label_get_text(label);
    if (!now || strcmp(now, text) != 0) {
        lv_label_set_text(label, text);
    }
}

void set_hidden(lv_obj_t *o, bool hidden)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) == hidden) {
        return;
    }
    if (hidden) {
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
}

void set_bg_color(lv_obj_t *o, lv_color_t c)
{
    if (!lv_color_eq(lv_obj_get_style_bg_color(o, LV_PART_MAIN), c)) {
        lv_obj_set_style_bg_color(o, c, 0);
    }
}

void set_text_color(lv_obj_t *o, lv_color_t c)
{
    if (!lv_color_eq(lv_obj_get_style_text_color(o, LV_PART_MAIN), c)) {
        lv_obj_set_style_text_color(o, c, 0);
    }
}

void set_line_color(lv_obj_t *o, lv_color_t c)
{
    if (!lv_color_eq(lv_obj_get_style_line_color(o, LV_PART_MAIN), c)) {
        lv_obj_set_style_line_color(o, c, 0);
    }
}

void set_shadow_color(lv_obj_t *o, lv_color_t c)
{
    if (!lv_color_eq(lv_obj_get_style_shadow_color(o, LV_PART_MAIN), c)) {
        lv_obj_set_style_shadow_color(o, c, 0);
    }
}

void set_shadow_opa(lv_obj_t *o, lv_opa_t opa)
{
    if (lv_obj_get_style_shadow_opa(o, LV_PART_MAIN) != opa) {
        lv_obj_set_style_shadow_opa(o, opa, 0);
    }
}

namespace {
struct {
    int count = 0;
    lv_point_t points[2] = {};
} fingers;
}  // namespace

void note_touches(int count, const lv_point_t *points)
{
    fingers.count = std::max(0, count);
    for (int i = 0; i < std::min(count, 2); ++i) {
        fingers.points[i] = points[i];
    }
}

int touches(lv_point_t points[2])
{
    for (int i = 0; i < std::min(fingers.count, 2); ++i) {
        points[i] = fingers.points[i];
    }
    return fingers.count;
}

// ---- capsule -------------------------------------------------------------------
namespace {
struct CapsuleState {
    int sel, count, pad;
    int x[8], w[8];  // each segment, from the capsule's left edge
    const Accent *a;
    lv_obj_t *ind;
    lv_obj_t *labels[8];
};

void capsule_clicked(lv_event_t *e)
{
    lv_obj_t *c = lv_event_get_current_target_obj(e);
    CapsuleState *s = state_of<CapsuleState>(c);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_area_t a;
    lv_obj_get_coords(c, &a);
    int index = s->count - 1;
    for (int i = 0; i < s->count - 1; ++i) {
        if (p.x - a.x1 < s->x[i] + s->w[i]) {
            index = i;
            break;
        }
    }
    if (index == s->sel) {
        return;
    }
    capsule_select(c, index, true);
    lv_obj_send_event(c, LV_EVENT_VALUE_CHANGED, nullptr);
}
}  // namespace

lv_obj_t *capsule(lv_obj_t *parent, int x, int y, int w, int h, const char *const *labels, int count, int selected,
                  const Accent &a, int px)
{
    count = std::clamp(count, 1, 8);
    lv_obj_t *c = box(parent, x, y, w, h, LV_RADIUS_CIRCLE);
    style_glass(c, a);
    auto *s = new CapsuleState{};
    s->count = count;
    s->sel = selected < 0 ? -1 : std::min(selected, count - 1);  // -1: nothing chosen yet
    s->pad = std::max(4, h / 10);
    // Equal segments, unless a label would not fit its own with some room
    // around it (six Tools tabs crowded each other): then each segment is its
    // label's width plus an equal share of what is left.
    const int inner = w - 2 * s->pad, seg = inner / count, room = std::max(10, px);
    int widths[8], total = 0;
    bool fits = true;
    for (int i = 0; i < count; ++i) {
        widths[i] = text_width(labels[i], px, true);
        total += widths[i];
        fits = fits && widths[i] + room <= seg;
    }
    const int share = fits ? 0 : (inner - total) / count;
    for (int i = 0, at = s->pad; i < count; ++i) {
        s->x[i] = at;
        s->w[i] = fits ? seg : i == count - 1 ? s->pad + inner - at : widths[i] + share;
        at += s->w[i];
    }
    s->a = &a;
    lv_obj_set_user_data(c, s);
    lv_obj_add_event_cb(c, delete_state<CapsuleState>, LV_EVENT_DELETE, s);
    const int first = std::max(0, s->sel);
    s->ind = box(c, s->x[first], s->pad, s->w[first], h - 2 * s->pad, LV_RADIUS_CIRCLE);
    style_fill(s->ind, a, true);
    if (s->sel < 0) {
        lv_obj_add_flag(s->ind, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_style_shadow_width(s->ind, 16, 0);
    const lv_font_t *f = font(px, true);
    for (int i = 0; i < count; ++i) {
        s->labels[i] = label(c, labels[i], s->x[i], (h - lv_font_get_line_height(f)) / 2, s->w[i],
                             i == s->sel ? a.ink : s->sel < 0 ? TEXT : TEXT2, px, true, LV_TEXT_ALIGN_CENTER);
    }
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(c, capsule_clicked, LV_EVENT_CLICKED, nullptr);
    return c;
}

int capsule_selected(lv_obj_t *c)
{
    return state_of<CapsuleState>(c)->sel;
}

void capsule_select(lv_obj_t *c, int index, bool anim)
{
    CapsuleState *s = state_of<CapsuleState>(c);
    index = std::clamp(index, 0, s->count - 1);
    for (int i = 0; i < s->count; ++i) {
        lv_obj_set_style_text_color(s->labels[i], hex(i == index ? s->a->ink : TEXT2), 0);
    }
    const bool was_hidden = lv_obj_has_flag(s->ind, LV_OBJ_FLAG_HIDDEN);
    s->sel = index;
    lv_obj_remove_flag(s->ind, LV_OBJ_FLAG_HIDDEN);
    const int32_t to = s->x[index], to_w = s->w[index];
    lv_anim_delete(s->ind, anim_x);
    lv_anim_delete(s->ind, anim_w);
    if (!anim || was_hidden) {
        lv_obj_set_x(s->ind, to);
        lv_obj_set_width(s->ind, to_w);
        return;
    }
    lv_anim_t an;
    lv_anim_init(&an);
    lv_anim_set_var(&an, s->ind);
    lv_anim_set_exec_cb(&an, anim_x);
    lv_anim_set_values(&an, lv_obj_get_x(s->ind), to);
    lv_anim_set_duration(&an, 260);
    lv_anim_set_path_cb(&an, lv_anim_path_overshoot);
    lv_anim_start(&an);
    if (lv_obj_get_style_width(s->ind, LV_PART_MAIN) != to_w) {  // proportional segments: the width follows
        lv_anim_set_exec_cb(&an, anim_w);
        lv_anim_set_values(&an, lv_obj_get_style_width(s->ind, LV_PART_MAIN), to_w);
        lv_anim_set_path_cb(&an, lv_anim_path_ease_out);
        lv_anim_start(&an);
    }
}

// ---- dot and icons ---------------------------------------------------------------
lv_obj_t *dot(lv_obj_t *parent, int x, int y, int size, uint32_t color, bool glow)
{
    lv_obj_t *d = box(parent, x, y, size, size, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_color(d, hex(color), 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    (void)glow;  // flat: no halo
    return d;
}

namespace {
constexpr float house_0[] = {3, 11, 12, 4, 21, 11};
constexpr float house_1[] = {5, 10, 5, 20, 10, 20, 10, 14, 14, 14, 14, 20, 19, 20, 19, 10};
constexpr home_icons::Path house_paths[] = {{house_0, 3}, {house_1, 8}};
constexpr float sl_0[] = {4, 6, 20, 6}, sl_1[] = {4, 12, 20, 12}, sl_2[] = {4, 18, 20, 18};
constexpr float sl_3[] = {9, 3.5f, 9, 8.5f}, sl_4[] = {15, 9.5f, 15, 14.5f}, sl_5[] = {7, 15.5f, 7, 20.5f};
constexpr home_icons::Path slider_paths[] = {{sl_0, 2}, {sl_1, 2}, {sl_2, 2}, {sl_3, 2}, {sl_4, 2}, {sl_5, 2}};
constexpr float folder_0[] = {3, 6, 9, 6, 11, 9, 21, 9, 21, 19, 3, 19, 3, 6};
constexpr home_icons::Path folder_paths[] = {{folder_0, 7}};
constexpr float file_0[] = {6, 3, 14, 3, 19, 8, 19, 21, 6, 21, 6, 3};
constexpr float file_1[] = {14, 3, 14, 8, 19, 8};
constexpr home_icons::Path file_paths[] = {{file_0, 6}, {file_1, 3}};
constexpr float image_0[] = {3, 5, 21, 5, 21, 19, 3, 19, 3, 5};
constexpr float image_1[] = {3, 17, 9, 11, 13, 15, 16, 12, 21, 17};
constexpr float image_2[] = {16, 8.5f, 16.5f, 8.5f};
constexpr home_icons::Path image_paths[] = {{image_0, 5}, {image_1, 5}, {image_2, 2}};
constexpr float compass_0[] = {21, 12, 20.56f, 14.78f, 19.28f, 17.29f, 17.29f, 19.28f, 14.78f, 20.56f, 12, 21, 9.22f, 20.56f, 6.71f, 19.28f, 4.72f, 17.29f, 3.44f, 14.78f, 3, 12, 3.44f, 9.22f, 4.72f, 6.71f, 6.71f, 4.72f, 9.22f, 3.44f, 12, 3, 14.78f, 3.44f, 17.29f, 4.72f, 19.28f, 6.71f, 20.56f, 9.22f, 21, 12};
constexpr float compass_1[] = {12, 6, 14, 12, 12, 18, 10, 12, 12, 6};
constexpr home_icons::Path compass_paths[] = {{compass_0, 21}, {compass_1, 5}};
constexpr float level_0[] = {3, 9, 21, 9, 21, 15, 3, 15, 3, 9};
constexpr float level_1[] = {13.6f, 12, 13.29f, 12.94f, 12.49f, 13.52f, 11.51f, 13.52f, 10.71f, 12.94f, 10.4f, 12, 10.71f, 11.06f, 11.51f, 10.48f, 12.49f, 10.48f, 13.29f, 11.06f, 13.6f, 12};
constexpr float level_2[] = {9, 9, 9, 15};
constexpr float level_3[] = {15, 9, 15, 15};
constexpr home_icons::Path level_paths[] = {{level_0, 5}, {level_1, 11}, {level_2, 2}, {level_3, 2}};
constexpr float calc_0[] = {5, 3, 19, 3, 19, 21, 5, 21, 5, 3};
constexpr float calc_1[] = {8, 6, 16, 6, 16, 9, 8, 9, 8, 6};
constexpr float calc_2[] = {8, 13, 9.5f, 13};
constexpr float calc_3[] = {11.25f, 13, 12.75f, 13};
constexpr float calc_4[] = {14.5f, 13, 16, 13};
constexpr float calc_5[] = {8, 17, 9.5f, 17};
constexpr float calc_6[] = {11.25f, 17, 12.75f, 17};
constexpr float calc_7[] = {14.5f, 17, 16, 17};
constexpr home_icons::Path calc_paths[] = {{calc_0, 5}, {calc_1, 5}, {calc_2, 2}, {calc_3, 2}, {calc_4, 2}, {calc_5, 2}, {calc_6, 2}, {calc_7, 2}};
constexpr float torch_0[] = {9, 3, 15, 3, 15, 7, 13, 11, 13, 21, 11, 21, 11, 11, 9, 7, 9, 3};
constexpr float torch_1[] = {9, 7, 15, 7};
constexpr float torch_2[] = {12, 14, 12, 16};
constexpr home_icons::Path torch_paths[] = {{torch_0, 9}, {torch_1, 2}, {torch_2, 2}};
constexpr float share_0[] = {4, 8, 4, 20, 20, 20, 20, 8};
constexpr float share_1[] = {12, 3, 12, 14};
constexpr float share_2[] = {8, 7, 12, 3, 16, 7};
constexpr home_icons::Path share_paths[] = {{share_0, 4}, {share_1, 2}, {share_2, 3}};
constexpr float trash_0[] = {4, 7, 20, 7}, trash_1[] = {9, 7, 9, 4, 15, 4, 15, 7}, trash_2[] = {6, 7, 7, 20, 17, 20, 18, 7};
constexpr float trash_3[] = {10, 11, 10, 16}, trash_4[] = {14, 11, 14, 16};
constexpr home_icons::Path trash_paths[] = {{trash_0, 2}, {trash_1, 4}, {trash_2, 4}, {trash_3, 2}, {trash_4, 2}};
constexpr float photos_0[] = {3, 6, 17, 6, 17, 18, 3, 18, 3, 6}, photos_1[] = {7, 3, 21, 3, 21, 15}, photos_2[] = {3, 16, 8, 11, 11, 14, 13, 12, 17, 16};
constexpr home_icons::Path photos_paths[] = {{photos_0, 5}, {photos_1, 3}, {photos_2, 5}};
// A webcam on its stand; the Interaction board as a remote (a big button, two
// small ones and its infrared window at the top).
constexpr float webcam_0[] = {19, 10, 18.76f, 11.81f, 18.06f, 13.5f, 16.95f, 14.95f, 15.5f, 16.06f, 13.81f, 16.76f, 12, 17, 10.19f, 16.76f, 8.5f, 16.06f, 7.05f, 14.95f, 5.94f, 13.5f, 5.24f, 11.81f, 5, 10, 5.24f, 8.19f, 5.94f, 6.5f, 7.05f, 5.05f, 8.5f, 3.94f, 10.19f, 3.24f, 12, 3, 13.81f, 3.24f, 15.5f, 3.94f, 16.95f, 5.05f, 18.06f, 6.5f, 18.76f, 8.19f, 19, 10};
constexpr float webcam_1[] = {14.5f, 10, 14.17f, 11.25f, 13.25f, 12.17f, 12, 12.5f, 10.75f, 12.17f, 9.83f, 11.25f, 9.5f, 10, 9.83f, 8.75f, 10.75f, 7.83f, 12, 7.5f, 13.25f, 7.83f, 14.17f, 8.75f, 14.5f, 10};
constexpr float webcam_2[] = {12, 17, 12, 21}, webcam_3[] = {7, 21, 17, 21};
constexpr home_icons::Path webcam_paths[] = {{webcam_0, 25}, {webcam_1, 13}, {webcam_2, 2}, {webcam_3, 2}};
constexpr float remote_0[] = {9, 2, 15, 2, 17, 4, 17, 20, 15, 22, 9, 22, 7, 20, 7, 4, 9, 2};
constexpr float remote_1[] = {14.5f, 10, 14.17f, 11.25f, 13.25f, 12.17f, 12, 12.5f, 10.75f, 12.17f, 9.83f, 11.25f, 9.5f, 10, 9.83f, 8.75f, 10.75f, 7.83f, 12, 7.5f, 13.25f, 7.83f, 14.17f, 8.75f, 14.5f, 10};
constexpr float remote_2[] = {10, 5, 14, 5}, remote_3[] = {9.5f, 16, 10.5f, 16}, remote_4[] = {13.5f, 16, 14.5f, 16};
constexpr float remote_5[] = {9.5f, 19, 10.5f, 19}, remote_6[] = {13.5f, 19, 14.5f, 19};
constexpr home_icons::Path remote_paths[] = {{remote_0, 9}, {remote_1, 13}, {remote_2, 2}, {remote_3, 2}, {remote_4, 2}, {remote_5, 2}, {remote_6, 2}};
// A game controller: the body with its grips, a cross pad and two buttons.
constexpr float pad_0[] = {6, 7.5f, 18, 7.5f, 20.6f, 9, 22.2f, 14, 22.4f, 17.6f, 21, 19, 19, 18.6f, 16.4f, 15.5f, 7.6f, 15.5f,
                           5, 18.6f, 3, 19, 1.6f, 17.6f, 1.8f, 14, 3.4f, 9, 6, 7.5f
                          };
constexpr float pad_1[] = {7.5f, 9.6f, 7.5f, 13.4f};
constexpr float pad_2[] = {5.6f, 11.5f, 9.4f, 11.5f};
constexpr float pad_3[] = {16.5f, 10, 17.5f, 11, 16.5f, 12, 15.5f, 11, 16.5f, 10};
constexpr float pad_4[] = {19, 11.6f, 20, 12.6f, 19, 13.6f, 18, 12.6f, 19, 11.6f};
constexpr home_icons::Path gamepad_paths[] = {{pad_0, 15}, {pad_1, 2}, {pad_2, 2}, {pad_3, 5}, {pad_4, 5}};
// Shortcuts: a tile in front of another, a bolt on it.
constexpr float shortcut_0[] = {3, 9, 15, 9, 15, 21, 3, 21, 3, 9}, shortcut_1[] = {9, 9, 9, 3, 21, 3, 21, 15, 15, 15};
constexpr float shortcut_2[] = {10, 11, 6.5f, 15.5f, 11, 15.5f, 8, 19.5f};
constexpr home_icons::Path shortcut_paths[] = {{shortcut_0, 5}, {shortcut_1, 5}, {shortcut_2, 4}};
// Notes: a spiral-bound pad with lines of writing.
constexpr float note_0[] = {5, 5, 19, 5, 19, 21, 5, 21, 5, 5}, note_1[] = {8.5f, 3, 8.5f, 7}, note_2[] = {12, 3, 12, 7};
constexpr float note_3[] = {15.5f, 3, 15.5f, 7}, note_4[] = {8.5f, 11, 15.5f, 11}, note_5[] = {8.5f, 14.5f, 15.5f, 14.5f};
constexpr float note_6[] = {8.5f, 18, 12.5f, 18};
constexpr home_icons::Path note_paths[] = {{note_0, 5}, {note_1, 2}, {note_2, 2}, {note_3, 2}, {note_4, 2}, {note_5, 2}, {note_6, 2}};
constexpr home_icons::Icon extra[] = {{"house", house_paths, 2}, {"sliders", slider_paths, 6}, {"folder", folder_paths, 1}, {"file", file_paths, 2}, {"image", image_paths, 3}, {"compass", compass_paths, 2}, {"level", level_paths, 4}, {"calc", calc_paths, 8}, {"torch", torch_paths, 3}, {"share", share_paths, 3}, {"trash", trash_paths, 5}, {"photos", photos_paths, 3}, {"webcam", webcam_paths, 4}, {"remote", remote_paths, 7}, {"gamepad", gamepad_paths, 5}, {"shortcut", shortcut_paths, 3}, {"note", note_paths, 7}};

void draw_icon(lv_event_t *e)
{
    auto *ic = static_cast<const home_icons::Icon *>(lv_event_get_user_data(e));
    lv_obj_t *o = lv_event_get_current_target_obj(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    draw_icon_mask(lv_event_get_layer(e), a, ic, lv_obj_get_style_line_color(o, LV_PART_MAIN),
                   lv_obj_get_style_line_width(o, LV_PART_MAIN), lv_obj_get_style_line_opa(o, LV_PART_MAIN));
}
}  // namespace

// Rasterised icons: per (icon, size, stroke), an A8 mask of round-capped
// strokes with a one-pixel anti-aliased edge.
const lv_image_dsc_t *icon_mask(const home_icons::Icon *ic, int size, int width)
{
    struct Key {
        const home_icons::Icon *icon;
        int size, width;
        bool operator<(const Key &o) const
        {
            return std::tie(icon, size, width) < std::tie(o.icon, o.size, o.width);
        }
    };
    static std::map<Key, lv_image_dsc_t *> cache;
    const Key key{ic, size, width};
    auto it = cache.find(key);
    if (it != cache.end()) {
        return it->second;
    }
#ifdef ESP_PLATFORM
    auto *px = static_cast<uint8_t *>(heap_caps_calloc(1, size_t(size) * size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#else
    auto *px = static_cast<uint8_t *>(calloc(1, size_t(size) * size));
#endif
    if (!px) {
        return nullptr;
    }
    auto *dsc = new lv_image_dsc_t{};
    const float k = float(size) / 24.0f, r = width / 2.0f;
    struct Seg {
        float x1, y1, dx, dy, len2;
    };
    std::vector<Seg> segs;
    for (uint8_t p = 0; p < ic->count; ++p) {
        const auto &path = ic->paths[p];
        for (uint16_t i = 1; i < path.points; ++i) {
            const float x1 = path.xy[2 * i - 2] * k, y1 = path.xy[2 * i - 1] * k;
            const float dx = path.xy[2 * i] * k - x1, dy = path.xy[2 * i + 1] * k - y1;
            segs.push_back({x1, y1, dx, dy, dx * dx + dy * dy});
        }
    }
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const float cx = x + 0.5f, cy = y + 0.5f;
            float best = 1e9f;
            for (const Seg &s : segs) {
                float t = s.len2 > 0 ? ((cx - s.x1) * s.dx + (cy - s.y1) * s.dy) / s.len2 : 0;
                t = t < 0 ? 0 : t > 1 ? 1 : t;
                const float ex = s.x1 + s.dx * t - cx, ey = s.y1 + s.dy * t - cy;
                best = std::min(best, ex * ex + ey * ey);
            }
            const float cover = r + 0.5f - sqrtf(best);
            px[y * size + x] = uint8_t(cover <= 0 ? 0 : cover >= 1 ? 255 : int(cover * 255));
        }
    dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf = LV_COLOR_FORMAT_A8;
    dsc->header.w = uint32_t(size);
    dsc->header.h = uint32_t(size);
    dsc->header.stride = uint32_t(size);
    dsc->data = px;
    dsc->data_size = uint32_t(size * size);
    cache[key] = dsc;
    return dsc;
}

void draw_icon_mask(lv_layer_t *layer, const lv_area_t &a, const home_icons::Icon *ic, lv_color_t color, int width, lv_opa_t opa)
{
    const int size = std::max(1, int(lv_area_get_width(&a)));
    const lv_image_dsc_t *mask = icon_mask(ic, size, std::max(1, width));
    if (!mask) {
        return;
    }
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = mask;
    d.recolor = color;
    d.recolor_opa = LV_OPA_COVER;
    d.opa = opa;
    lv_area_t area = {a.x1, a.y1, a.x1 + size - 1, a.y1 + size - 1};
    lv_draw_image(layer, &d, &area);
}

lv_obj_t *icon(lv_obj_t *parent, const char *name, int x, int y, int size, uint32_t color, float stroke)
{
    lv_obj_t *o = box(parent, x, y, size, size);
    const home_icons::Icon *found = home_icons::find(name);
    for (const auto &ic : extra)
        if (!strcmp(ic.name, name)) {
            found = &ic;
        }
    if (!found) {
        return o;
    }
    lv_obj_set_style_line_color(o, hex(color), 0);
    lv_obj_set_style_line_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_line_width(o, std::max(1, int(lroundf(stroke * size / 24.0f))), 0);
    lv_obj_add_event_cb(o, draw_icon, LV_EVENT_DRAW_MAIN, const_cast<home_icons::Icon *>(found));
    return o;
}

// ---- sparkline ----------------------------------------------------------------------
namespace {
struct SparkState {
    float v[64];
    int n = 0;
    float max = 100;
    uint32_t color;
    int32_t reveal = 1024;  // 0..1024
};

void draw_spark(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target_obj(e);
    SparkState *s = state_of<SparkState>(o);
    if (s->n < 2) {
        return;
    }
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    const int32_t w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    const float step = float(w - 1) / float(s->n - 1);
    auto yat = [&](float x) {
        const float f = std::clamp(x / step, 0.0f, float(s->n - 1));
        const int i = std::min(int(f), s->n - 2);
        const float v = s->v[i] + (s->v[i + 1] - s->v[i]) * (f - i);
        return float(a.y1) + 4 + (1 - std::clamp(v / s->max, 0.0f, 1.0f)) * float(h - 8);
    };
    const int32_t limit = w * s->reveal / 1024;
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = hex(s->color);
    r.bg_opa = 38;
    for (int32_t x = 0; x < limit; x += 3) {
        lv_area_t col = {a.x1 + x, int32_t(lroundf(yat(float(x) + 1))), std::min(a.x1 + x + 2, a.x2), a.y2};
        if (col.y1 < col.y2) {
            lv_draw_rect(layer, &r, &col);
        }
    }
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = hex(s->color);
    line.width = 3;
    line.round_start = line.round_end = true;
    for (lv_draw_line_dsc_t *d : {
                &line
            }) {
        for (int i = 1; i < s->n; ++i) {
            const float x0 = (i - 1) * step, x1 = std::min(i * step, float(limit));
            if (x0 >= limit) {
                break;
            }
            d->p1 = {lv_value_precise_t(lroundf(a.x1 + x0)), lv_value_precise_t(lroundf(yat(x0)))};
            d->p2 = {lv_value_precise_t(lroundf(a.x1 + x1)), lv_value_precise_t(lroundf(yat(x1)))};
            lv_draw_line(layer, d);
        }
    }
}

void spark_reveal(void *o, int32_t v)
{
    state_of<SparkState>(static_cast<lv_obj_t *>(o))->reveal = v;
    lv_obj_invalidate(static_cast<lv_obj_t *>(o));
}
}  // namespace

lv_obj_t *spark(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color)
{
    lv_obj_t *o = box(parent, x, y, w, h);
    auto *s = new SparkState{};
    s->color = color;
    s->reveal = 0;
    lv_obj_set_user_data(o, s);
    lv_obj_add_event_cb(o, delete_state<SparkState>, LV_EVENT_DELETE, s);
    lv_obj_add_event_cb(o, draw_spark, LV_EVENT_DRAW_MAIN, nullptr);
    if (!entry_animations) {
        s->reveal = 1024;
        return o;
    }
    lv_anim_t an;
    lv_anim_init(&an);
    lv_anim_set_var(&an, o);
    lv_anim_set_exec_cb(&an, spark_reveal);
    lv_anim_set_values(&an, 0, 1024);
    lv_anim_set_duration(&an, 520);
    lv_anim_set_path_cb(&an, lv_anim_path_ease_out);
    lv_anim_start(&an);
    return o;
}

void spark_set(lv_obj_t *o, const float *values, int count, float max_value)
{
    SparkState *s = state_of<SparkState>(o);
    count = std::min(count, 64);
    if (count == s->n && max_value == s->max && !memcmp(values, s->v, sizeof(float) * size_t(count))) {
        return;
    }
    memcpy(s->v, values, sizeof(float) * size_t(count));
    s->n = count;
    s->max = max_value > 0 ? max_value : 1;
    lv_obj_invalidate(o);
}

// ---- card fill -----------------------------------------------------------------------
namespace {
struct FillState {
    int pct;
    uint32_t top, bottom;
};

void draw_fill(lv_event_t *e)
{
    auto *s = static_cast<FillState *>(lv_event_get_user_data(e));
    if (s->pct <= 0) {
        return;
    }
    lv_obj_t *o = lv_event_get_current_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    const int32_t w = lv_area_get_width(&a);
    lv_area_t fill = a;
    fill.x2 = a.x1 + std::max<int32_t>(1, w * std::min(s->pct, 100) / 100) - 1;
    const lv_area_t saved = layer->_clip_area;
    const lv_area_t clip = {std::max(saved.x1, fill.x1), std::max(saved.y1, fill.y1), std::min(saved.x2, fill.x2),
                            std::min(saved.y2, fill.y2)
                           };
    if (clip.x1 > clip.x2 || clip.y1 > clip.y2) {
        return;
    }
    layer->_clip_area = clip;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = lv_obj_get_style_radius(o, LV_PART_MAIN);
    d.bg_color = hex(s->bottom);
    lv_draw_rect(layer, &d, &a);
    layer->_clip_area = saved;
}
}  // namespace

void card_fill(lv_obj_t *card, int pct, uint32_t top, uint32_t bottom)
{
    auto *s = new FillState{pct, top, bottom};
    lv_obj_add_event_cb(card, draw_fill, LV_EVENT_DRAW_MAIN, s);
    lv_obj_add_event_cb(card, delete_state<FillState>, LV_EVENT_DELETE, s);
}

void card_fill_set(lv_obj_t *card, int pct, uint32_t top, uint32_t bottom)
{
    const uint32_t n = lv_obj_get_event_count(card);
    for (uint32_t i = 0; i < n; ++i) {
        lv_event_dsc_t *d = lv_obj_get_event_dsc(card, i);
        if (lv_event_dsc_get_cb(d) == draw_fill) {
            auto *s = static_cast<FillState *>(lv_event_dsc_get_user_data(d));
            if (s->pct != pct || s->top != top || s->bottom != bottom) {
                *s = {pct, top, bottom};
                lv_obj_invalidate(card);
            }
            return;
        }
    }
}

// ---- motion -----------------------------------------------------------------------------
namespace {
void rise(void *o, int32_t v)
{
    auto *obj = static_cast<lv_obj_t *>(o);
    lv_obj_set_style_translate_y(obj, 8 * (256 - v) / 256, 0);
    lv_obj_set_style_opa(obj, lv_opa_t(std::clamp<int32_t>(v, 0, 255)), 0);
}
}  // namespace

void stagger(lv_obj_t *parent, uint32_t delay_ms, uint32_t step_ms)
{
    const uint32_t n = lv_obj_get_child_count(parent);
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; ++i) {
        lv_obj_t *child = lv_obj_get_child(parent, int32_t(i));
        if (lv_obj_has_flag(child, LV_OBJ_FLAG_HIDDEN)) {
            continue;
        }
        lv_anim_delete(child, rise);
        rise(child, 0);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, child);
        lv_anim_set_exec_cb(&a, rise);
        lv_anim_set_values(&a, 0, 256);
        lv_anim_set_duration(&a, 180);
        // Quick cascade: later children start together so a page is whole fast.
        lv_anim_set_delay(&a, delay_ms + step_ms * std::min<uint32_t>(k++, 6));
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_start(&a);
    }
}

}  // namespace mui
