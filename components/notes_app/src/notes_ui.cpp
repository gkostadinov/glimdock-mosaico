// SPDX-License-Identifier: Apache-2.0
// The Notes app's screens: the list with the mic, a note, dictating (the
// words as they come, then Swifty tidying them), renaming and deleting.
#include "notes_ui.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <atomic>
#include <mutex>

#include "mui.h"
#include "notes_app.h"

const mui::Accent notes_accent = {0xFFF3A6, 0xD99A16, 0xFFCF3D, 0x241800, 0x3A2C0C, 0x1A1306};

namespace notes {
namespace {
using namespace mui;
const Accent &ACC = notes_accent;
constexpr int LIST_X = 38, LIST_Y = 76, LIST_W = 404, LIST_H = 378, ROW_H = 64, MAX_ROWS = 200;
constexpr int MIC = 76, MIC_X = (PANEL - MIC) / 2, MIC_Y = 390;      // the list's mic
constexpr int BIG = 104, BIG_X = (PANEL - BIG) / 2, BIG_Y = 318;     // the listening screen's
constexpr int BODY_X = 30, BODY_Y = 70, BODY_W = 420, BODY_H = 314;  // a note's text
constexpr uint32_t TOAST_MS = 3200;

struct {
    bool built = false, active = false;
    void (*exit)() = nullptr;
    Screen at = Screen::List;
    // The list
    lv_obj_t *screen = nullptr, *title = nullptr, *subtitle = nullptr, *list = nullptr, *message = nullptr, *mic = nullptr;
    std::vector<Entry> entries;
    bool loading = false, listed = false;
    // A note
    lv_obj_t *viewer = nullptr, *viewer_title = nullptr, *viewer_body = nullptr, *actions = nullptr;
    Entry current;
    std::string current_md;
    bool original_shown = false;
    // Dictating
    lv_obj_t *listen = nullptr, *listen_title = nullptr, *clock = nullptr, *words_box = nullptr, *words = nullptr,
              *ring = nullptr, *big = nullptr, *big_icon = nullptr, *spinner = nullptr, *stage = nullptr, *hint = nullptr,
               *discard = nullptr, *retry = nullptr;
    std::string add_to, add_to_title;
    bool by_key = false;
    uint32_t started = 0;
    int preview_seconds = -1;
    // Renaming, deleting, toasts
    lv_obj_t *rename = nullptr, *rename_ta = nullptr, *confirm = nullptr, *toast = nullptr;
    lv_timer_t *toast_timer = nullptr;
    // From the app's tasks
    std::mutex lock;
    std::vector<std::function<void()>> posts;
    std::string heard;
    bool heard_dirty = false;
    std::atomic<float> level{0};
} U;

void show_list();
void open_viewer(const Entry &e, const std::string &markdown);
void start_listening(bool by_key);
void finish_listening();

// ---- small parts -------------------------------------------------------------------------------
lv_obj_t *round_button(lv_obj_t *parent, int x, int y, int size, const char *ic, uint32_t fill, uint32_t ink, lv_event_cb_t cb)
{
    lv_obj_t *b = box(parent, x, y, size, size, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_color(b, lv_color_hex(fill), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    press_fx(b);
    const int s = size * 11 / 20;
    icon(b, ic, (size - s) / 2, (size - s) / 2, s, ink, 2.0f);
    if (cb) {
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
    }
    return b;
}

lv_obj_t *back_button(lv_obj_t *parent, int y, lv_event_cb_t cb)
{
    lv_obj_t *back = box(parent, 56, y, 44, 44, 22);
    lv_obj_set_style_bg_color(back, lv_color_hex(FIELD), 0);
    lv_obj_set_style_bg_opa(back, LV_OPA_COVER, 0);
    icon(back, "back", 10, 10, 24, TEXT, 2.0f);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    press_fx(back);
    lv_obj_add_event_cb(back, cb, LV_EVENT_CLICKED, nullptr);
    return back;
}

// A pill with an icon and a word.
lv_obj_t *action(lv_obj_t *parent, int x, int y, int w, const char *ic, const char *text, uint32_t color, lv_event_cb_t cb)
{
    lv_obj_t *b = box(parent, x, y, w, 48, 24);
    lv_obj_set_style_bg_color(b, lv_color_hex(FIELD), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    press_fx(b);
    const int tw = text_width(text, 15, true);
    const int x0 = (w - (20 + 7 + tw)) / 2;
    icon(b, ic, x0, 14, 20, color, 2.0f);
    label(b, text, x0 + 27, 14, tw + 4, color, 15, true);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
    return b;
}

lv_obj_t *overlay()
{
    lv_obj_t *o = box(U.screen, 0, 0, PANEL, PANEL);
    lv_obj_set_style_bg_color(o, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_add_flag(o, lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN));
    return o;
}

lv_obj_t *column(lv_obj_t *parent, int w)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_width(c, w);
    lv_obj_set_height(c, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 10, 0);
    lv_obj_remove_flag(c, lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
    lv_obj_add_flag(c, LV_OBJ_FLAG_EVENT_BUBBLE);
    return c;
}

// A pill that sizes itself to its words, above the bottom buttons.
void toast(const std::string &text, uint32_t color = TEXT)
{
    constexpr int MAX_W = 380, PAD = 22, LINE = 15;
    if (!U.toast) {
        U.toast = box(U.screen, 0, 0, MAX_W, 44, 22);
        lv_obj_set_style_bg_color(U.toast, lv_color_hex(0x262626), 0);
        lv_obj_set_style_bg_opa(U.toast, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(U.toast, lv_color_hex(EDGE), 0);
        lv_obj_set_style_border_width(U.toast, 1, 0);
        label(U.toast, "", PAD, 0, MAX_W - 2 * PAD, TEXT, LINE, true, LV_TEXT_ALIGN_CENTER);
        wrap_label(lv_obj_get_child(U.toast, 0));
    }
    lv_obj_t *l = lv_obj_get_child(U.toast, 0);
    const int w = std::min(MAX_W, text_width(text.c_str(), LINE, true) + 2 * PAD + 4);
    lv_obj_set_width(l, w - 2 * PAD);
    lv_label_set_text(l, text.c_str());
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_update_layout(l);
    const int h = std::max(44, int(lv_obj_get_height(l)) + 22);
    lv_obj_set_size(U.toast, w, h);
    lv_obj_set_pos(U.toast, (PANEL - w) / 2, 380 - h);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
    lv_obj_remove_flag(U.toast, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(U.toast);
    if (U.toast_timer) {
        lv_timer_reset(U.toast_timer);
        lv_timer_resume(U.toast_timer);
    } else {
        U.toast_timer = lv_timer_create([](lv_timer_t *t) {
            lv_obj_add_flag(U.toast, LV_OBJ_FLAG_HIDDEN);
            lv_timer_pause(t);
        }, TOAST_MS, nullptr);
    }
}

void set_screen(Screen s)
{
    U.at = s;
    set_hidden(U.viewer, !(s == Screen::View || s == Screen::Rename || s == Screen::Confirm));
    set_hidden(U.listen, !(s == Screen::Listen || s == Screen::Work));
    set_hidden(U.rename, s != Screen::Rename);
    set_hidden(U.confirm, s != Screen::Confirm);
    if (s == Screen::Rename) {
        lv_obj_move_foreground(U.rename);
    }
    if (s == Screen::Confirm) {
        lv_obj_move_foreground(U.confirm);
    }
}

std::string size_text(uint64_t n)
{
    char t[24];
    if (n < 1024) {
        snprintf(t, sizeof(t), "%u B", unsigned(n));
    } else {
        snprintf(t, sizeof(t), "%.1f KB", double(n) / 1024.0);
    }
    return t;
}

// ---- the list ----------------------------------------------------------------------------------
void row_cb(lv_event_t *e)
{
    const int i = int(intptr_t(lv_event_get_user_data(e)));
    if (i < 0 || i >= int(U.entries.size())) {
        return;
    }
    open_viewer(U.entries[size_t(i)], "");
    app_open(U.entries[size_t(i)]);
}

void render_list()
{
    lv_obj_clean(U.list);
    lv_obj_scroll_to_y(U.list, 0, LV_ANIM_OFF);
    const bool edit = app_can_edit();
    set_hidden(U.mic, !edit);
    lv_label_set_text(U.subtitle, app_place().c_str());
    lv_obj_t *head = lv_obj_get_child(U.message, 0), *msg = lv_obj_get_child(U.message, 1);
    if (U.entries.empty()) {
        lv_label_set_text(head, U.loading ? "Loading\xE2\x80\xA6" : edit ? "No notes yet" : "No notes here");
        lv_label_set_text(msg, U.loading || !edit ? ""
                          : "Tap the mic and speak. Swifty tidies up the words, gives the note a title and keeps it "
                          "in its folder, where a computer or phone can open it too.");
        lv_obj_remove_flag(U.message, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_add_flag(U.message, LV_OBJ_FLAG_HIDDEN);
    const int64_t now = int64_t(time(nullptr));
    const int shown = std::min<int>(int(U.entries.size()), MAX_ROWS);
    for (int i = 0; i < shown; ++i) {
        const Entry &e = U.entries[size_t(i)];
        lv_obj_t *r = box(U.list, 0, i * ROW_H, LIST_W, ROW_H - 6, 18);
        lv_obj_set_style_bg_color(r, lv_color_hex(CARD), 0);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
        lv_obj_add_flag(r, lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLL_CHAIN_VER));
        press_fx(r);
        icon(r, "note", 14, 15, 28, ACC.glow, 1.7f);
        lv_obj_t *t = label(r, e.title.c_str(), 54, 8, 334, TEXT, 17, true);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(t, 23);
        std::string detail = when_text(e.when, now);
        detail += (detail.empty() ? "" : " \xC2\xB7 ") + size_text(e.size);
        if (e.local) {
            detail += " \xC2\xB7 on the board";
        }
        lv_obj_t *d = label(r, detail.c_str(), 54, 32, 334, e.local ? WARN : TEXT3, 13);
        lv_label_set_long_mode(d, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(d, 18);
        lv_obj_add_event_cb(r, row_cb, LV_EVENT_CLICKED, reinterpret_cast<void *>(intptr_t(i)));
    }
    if (int(U.entries.size()) > shown) {
        label(U.list, "Only the newest 200 are shown.", 10, shown * ROW_H + 4, 380, TEXT3, 14);
    }
}

void back_cb(lv_event_t *)
{
    switch (U.at) {
    case Screen::View:
        show_list();
        break;
    case Screen::Rename:
    case Screen::Confirm:
        set_screen(Screen::View);
        break;
    case Screen::Listen:
    case Screen::Work:
        break;  // its own buttons
    case Screen::List:
        if (U.exit) {
            U.exit();
        }
        break;
    }
}

void show_list()
{
    set_screen(Screen::List);
    render_list();
}

// ---- a note ------------------------------------------------------------------------------------
void original_cb(lv_event_t *e)
{
    lv_obj_t *holder = static_cast<lv_obj_t *>(lv_event_get_user_data(e));
    U.original_shown = !U.original_shown;
    set_hidden(holder, !U.original_shown);
    lv_obj_t *b = lv_event_get_current_target_obj(e);
    lv_label_set_text(lv_obj_get_child(b, 0), U.original_shown ? "Hide what was heard" : "Show what was heard");
}

void render_note(const std::string &markdown, const std::string &error)
{
    lv_obj_clean(U.viewer_body);
    lv_obj_scroll_to_y(U.viewer_body, 0, LV_ANIM_OFF);
    if (!error.empty()) {
        lv_obj_t *l = label(U.viewer_body, error.c_str(), 0, 0, BODY_W, WARN, 16, true, LV_TEXT_ALIGN_CENTER);
        wrap_label(l);
        return;
    }
    if (markdown.empty()) {
        label(U.viewer_body, "Opening\xE2\x80\xA6", 0, 0, BODY_W, TEXT2, 16, true, LV_TEXT_ALIGN_CENTER);
        return;
    }
    const Doc doc = parse(markdown);
    if (!doc.meta.empty()) {
        lv_obj_t *m = label(U.viewer_body, doc.meta.c_str(), 0, 0, BODY_W, TEXT3, 13);
        lv_label_set_long_mode(m, LV_LABEL_LONG_MODE_DOTS);
    }
    lv_obj_t *text = column(U.viewer_body, BODY_W);
    ui_markdown(text, doc.body.empty() ? "_(empty)_" : doc.body, BODY_W);
    if (!doc.original.empty() && doc.original != doc.body) {
        lv_obj_t *b = field_button(U.viewer_body, 0, 0, 220, 38, "Show what was heard", 14, TEXT2);
        lv_obj_t *holder = column(U.viewer_body, BODY_W);
        lv_obj_t *o = label(holder, doc.original.c_str(), 0, 0, BODY_W, TEXT2, 15);
        wrap_label(o);
        U.original_shown = false;
        lv_obj_add_flag(holder, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_event_cb(b, original_cb, LV_EVENT_CLICKED, holder);
    }
    // Room to scroll the end clear of the buttons.
    box(U.viewer_body, 0, 0, BODY_W, 12);
}

void open_viewer(const Entry &e, const std::string &markdown)
{
    U.current = e;
    U.current_md = markdown;
    lv_label_set_text(U.viewer_title, e.title.c_str());
    set_hidden(U.actions, !app_can_edit());
    render_note(markdown, "");
    set_screen(Screen::View);
}

void add_cb(lv_event_t *)
{
    start_listening(false);
}

void rename_cb(lv_event_t *)
{
    if (U.current_md.empty()) {
        return;  // still opening
    }
    lv_textarea_set_text(U.rename_ta, U.current.title.c_str());
    lv_obj_add_state(U.rename_ta, LV_STATE_FOCUSED);
    set_screen(Screen::Rename);
}

void delete_cb(lv_event_t *)
{
    lv_obj_t *t = static_cast<lv_obj_t *>(lv_obj_get_user_data(U.confirm));
    lv_label_set_text(t, ("\xE2\x80\x9C" + U.current.title + "\xE2\x80\x9D").c_str());
    set_screen(Screen::Confirm);
}

void rename_done(lv_event_t *)
{
    std::string title = lv_textarea_get_text(U.rename_ta);
    set_screen(Screen::View);
    title = clean_title(title);
    if (title == U.current.title) {
        return;
    }
    toast("Renaming\xE2\x80\xA6");
    app_rename(U.current, title);
}

// ---- dictating ---------------------------------------------------------------------------------
void listen_ui(bool working)
{
    set_hidden(U.big, working);
    set_hidden(U.ring, working);
    set_hidden(U.spinner, !working);
    set_hidden(U.retry, true);
    set_hidden(U.discard, working);
    set_hidden(U.clock, working);
    set_text(U.hint, working ? "" : "Tap to finish");
    set_hidden(U.stage, !working);
    lv_obj_set_pos(U.stage, 60, BIG_Y + 82);
    lv_label_set_text(U.listen_title, U.add_to.empty() ? (working ? "New note" : "Listening")
                      : ("Adding to \xE2\x80\x9C" + U.add_to_title + "\xE2\x80\x9D").c_str());
}

void set_words(const std::string &text)
{
    const bool empty = text.empty();
    lv_label_set_text(U.words, empty ? "Speak: Swifty fixes the words and adds the punctuation after." : text.c_str());
    lv_obj_set_style_text_color(U.words, lv_color_hex(empty ? TEXT3 : TEXT), 0);
    lv_obj_update_layout(U.words_box);
    lv_obj_scroll_to_y(U.words_box, LV_COORD_MAX, LV_ANIM_OFF);
}

void start_listening(bool by_key)
{
    if (!app_can_edit()) {
        toast("Notes are read-only for this profile.", WARN);
        return;
    }
    if (U.at == Screen::Listen || U.at == Screen::Work) {
        return;
    }
    const bool adding = U.at == Screen::View && !U.current.file.empty();
    std::string why;
    if (!app_dictate_start(&why)) {
        toast(why, WARN);
        return;
    }
    app_haptic();
    U.add_to = adding ? U.current.file : "";
    U.add_to_title = adding ? U.current.title : "";
    U.by_key = by_key;
    U.started = lv_tick_get();
    U.preview_seconds = -1;
    {
        std::lock_guard<std::mutex> g(U.lock);
        U.heard.clear();
        U.heard_dirty = false;
    }
    U.level = 0;
    set_words("");
    listen_ui(false);
    set_screen(Screen::Listen);
}

void finish_listening()
{
    if (U.at != Screen::Listen) {
        return;
    }
    app_haptic();
    listen_ui(true);
    set_text(U.stage, "Recognizing\xE2\x80\xA6");
    set_screen(Screen::Work);
    app_dictate_finish(U.add_to);
}

void big_cb(lv_event_t *)
{
    finish_listening();
}

void discard_cb(lv_event_t *)
{
    if (U.at == Screen::Listen) {
        app_dictate_cancel();
    } else {
        app_discard();
    }
    set_screen(U.add_to.empty() ? Screen::List : Screen::View);
    if (U.at == Screen::List) {
        render_list();
    }
}

void retry_cb(lv_event_t *)
{
    listen_ui(true);
    set_text(U.stage, "Saving\xE2\x80\xA6");
    app_retry();
}

void mic_cb(lv_event_t *)
{
    start_listening(false);
}

void tick(lv_timer_t *)
{
    std::vector<std::function<void()>> todo;
    std::string heard;
    bool dirty = false;
    {
        std::lock_guard<std::mutex> g(U.lock);
        todo.swap(U.posts);
        if (U.heard_dirty) {
            heard = U.heard;
            dirty = true;
            U.heard_dirty = false;
        }
    }
    for (auto &fn : todo) {
        fn();
    }
    if (U.at != Screen::Listen) {
        return;
    }
    if (dirty) {
        set_words(heard);
    }
    const float l = std::clamp(U.level.load(), 0.0f, 1.0f);
    const int size = BIG + int(l * 56.0f);
    if (lv_obj_get_width(U.ring) != size) {
        lv_obj_set_size(U.ring, size, size);
        lv_obj_set_pos(U.ring, (PANEL - size) / 2, BIG_Y + BIG / 2 - size / 2);
    }
    const int s = U.preview_seconds >= 0 ? U.preview_seconds : int(lv_tick_elaps(U.started) / 1000);
    char t[24];
    snprintf(t, sizeof(t), "%d:%02d", s / 60, s % 60);
    set_text(U.clock, t);
}

// ---- building ----------------------------------------------------------------------------------
void build_list(lv_obj_t *s)
{
    back_button(s, 14, back_cb);
    U.title = label(s, "Notes", 112, 12, 300, TEXT, 24, true);
    U.subtitle = label(s, "", 112, 44, 300, TEXT3, 13);
    lv_label_set_long_mode(U.subtitle, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(U.subtitle, 18);
    U.list = box(s, LIST_X, LIST_Y, LIST_W, LIST_H);
    lv_obj_add_flag(U.list, lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM));
    lv_obj_set_scroll_dir(U.list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(U.list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_bottom(U.list, MIC + 18, 0);  // the last note scrolls clear of the mic
    U.message = box(s, 50, 150, 380, 180);
    icon(U.message, "note", 166, 0, 48, ACC.glow, 1.6f);
    lv_obj_t *head = label(U.message, "", 0, 62, 380, TEXT, 20, true, LV_TEXT_ALIGN_CENTER);
    lv_obj_t *m = label(U.message, "", 10, 96, 360, TEXT3, 15, false, LV_TEXT_ALIGN_CENTER);
    wrap_label(m);
    lv_obj_move_to_index(head, 0);
    lv_obj_move_to_index(m, 1);
    lv_obj_add_flag(U.message, LV_OBJ_FLAG_HIDDEN);
    // The mic, with a black halo over the list.
    lv_obj_t *halo = box(s, MIC_X - 8, MIC_Y - 8, MIC + 16, MIC + 16, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_color(halo, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(halo, LV_OPA_70, 0);
    U.mic = halo;
    lv_obj_t *mic = round_button(halo, 8, 8, MIC, "mic", ACC.glow, ACC.ink, mic_cb);
    style_fill(mic, ACC);
}

void build_viewer()
{
    U.viewer = overlay();
    back_button(U.viewer, 12, back_cb);
    U.viewer_title = label(U.viewer, "", 112, 22, 300, TEXT, 19, true);
    lv_label_set_long_mode(U.viewer_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(U.viewer_title, 26);
    U.viewer_body = box(U.viewer, BODY_X, BODY_Y, BODY_W, BODY_H);
    lv_obj_set_flex_flow(U.viewer_body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(U.viewer_body, 10, 0);
    lv_obj_add_flag(U.viewer_body, lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM));
    lv_obj_set_scroll_dir(U.viewer_body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(U.viewer_body, LV_SCROLLBAR_MODE_OFF);
    // Add, Rename, Delete: clear of the bottom corners.
    U.actions = box(U.viewer, 60, 394, 360, 48);
    action(U.actions, 0, 0, 112, "mic", "Add", ACC.glow, add_cb);
    action(U.actions, 124, 0, 112, "pencil", "Rename", TEXT, rename_cb);
    action(U.actions, 248, 0, 112, "trash", "Delete", RED, delete_cb);
}

void build_listen()
{
    U.listen = overlay();
    U.listen_title = label(U.listen, "Listening", 70, 30, 340, TEXT, 21, true, LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(U.listen_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(U.listen_title, 28);
    U.clock = label(U.listen, "0:00", 140, 62, 200, ACC.glow, 14, true, LV_TEXT_ALIGN_CENTER);
    U.words_box = box(U.listen, 44, 92, 392, 208, 22);
    lv_obj_set_style_bg_color(U.words_box, lv_color_hex(CARD), 0);
    lv_obj_set_style_bg_opa(U.words_box, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(U.words_box, 16, 0);
    lv_obj_add_flag(U.words_box, lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM));
    lv_obj_set_scroll_dir(U.words_box, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(U.words_box, LV_SCROLLBAR_MODE_OFF);
    U.words = label(U.words_box, "", 0, 0, 360, TEXT, 18);
    wrap_label(U.words);
    // The loudness ring behind the stop button.
    U.ring = box(U.listen, BIG_X, BIG_Y, BIG, BIG, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_color(U.ring, lv_color_hex(ACC.glow), 0);
    lv_obj_set_style_bg_opa(U.ring, LV_OPA_20, 0);
    U.big = round_button(U.listen, BIG_X, BIG_Y, BIG, "stop", ACC.glow, ACC.ink, big_cb);
    style_fill(U.big, ACC);
    U.spinner = lv_spinner_create(U.listen);
    lv_obj_set_size(U.spinner, 64, 64);
    lv_obj_set_pos(U.spinner, (PANEL - 64) / 2, BIG_Y + 6);
    lv_obj_set_style_arc_color(U.spinner, lv_color_hex(EDGE), LV_PART_MAIN);
    lv_obj_set_style_arc_color(U.spinner, lv_color_hex(ACC.glow), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(U.spinner, 6, LV_PART_MAIN);
    lv_obj_set_style_arc_width(U.spinner, 6, LV_PART_INDICATOR);
    U.stage = label(U.listen, "", 60, BIG_Y + 82, 360, TEXT2, 16, true, LV_TEXT_ALIGN_CENTER);
    wrap_label(U.stage);
    U.hint = label(U.listen, "Tap to finish", 140, BIG_Y + BIG + 12, 200, TEXT3, 13, false, LV_TEXT_ALIGN_CENTER);
    U.discard = round_button(U.listen, BIG_X - 112, BIG_Y + (BIG - 56) / 2, 56, "x", FIELD, TEXT2, discard_cb);
    // After a failure that kept the words: try again, or let them go.
    U.retry = box(U.listen, 90, BIG_Y + 56, 300, 48);
    action(U.retry, 0, 0, 144, "send", "Try again", ACC.glow, retry_cb);
    action(U.retry, 156, 0, 144, "x", "Discard", TEXT2, discard_cb);
    lv_obj_add_flag(U.retry, LV_OBJ_FLAG_HIDDEN);
}

void build_rename()
{
    U.rename = overlay();
    back_button(U.rename, 14, back_cb);
    label(U.rename, "Rename", 112, 22, 300, TEXT, 21, true);
    U.rename_ta = lv_textarea_create(U.rename);
    lv_obj_set_pos(U.rename_ta, 40, 76);
    lv_obj_set_size(U.rename_ta, 400, 58);
    lv_textarea_set_one_line(U.rename_ta, true);
    lv_textarea_set_max_length(U.rename_ta, TITLE_MAX);
    lv_obj_set_style_bg_color(U.rename_ta, lv_color_hex(FIELD), 0);
    lv_obj_set_style_bg_opa(U.rename_ta, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(U.rename_ta, 0, 0);
    lv_obj_set_style_radius(U.rename_ta, 20, 0);
    lv_obj_set_style_text_color(U.rename_ta, lv_color_hex(TEXT), 0);
    lv_obj_set_style_text_font(U.rename_ta, font(19, false), 0);
    lv_obj_set_style_pad_all(U.rename_ta, 15, 0);
    lv_obj_set_style_bg_color(U.rename_ta, lv_color_hex(ACC.glow), LV_PART_CURSOR);
    lv_obj_set_style_bg_opa(U.rename_ta, LV_OPA_COVER, LV_PART_CURSOR);
    lv_obj_set_style_width(U.rename_ta, 2, LV_PART_CURSOR);
    label(U.rename, "The file on the NAS is renamed too.", 60, 146, 360, TEXT3, 13, false, LV_TEXT_ALIGN_CENTER);
    KeyboardConfig kc;
    kc.action = "Save";
    kc.accent = &ACC;
    keyboard(U.rename, U.rename_ta, 0, 238, PANEL, 236, kc);
    lv_obj_add_event_cb(U.rename_ta, [](lv_event_t *) {
        // Not from inside the text area's own event.
        lv_async_call([](void *) {
            rename_done(nullptr);
        }, nullptr);
    }, LV_EVENT_READY, nullptr);
}

void build_confirm()
{
    U.confirm = box(U.screen, 0, 0, PANEL, PANEL);
    lv_obj_set_style_bg_color(U.confirm, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(U.confirm, LV_OPA_80, 0);
    lv_obj_add_flag(U.confirm, lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN));
    lv_obj_t *card = box(U.confirm, 50, 130, 380, 220, 30);
    lv_obj_set_style_bg_color(card, lv_color_hex(CARD), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(EDGE), 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    label(card, "Delete this note?", 20, 24, 340, TEXT, 20, true, LV_TEXT_ALIGN_CENTER);
    lv_obj_t *t = label(card, "", 24, 58, 332, ACC.glow, 16, true, LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(t, 22);
    lv_obj_set_user_data(U.confirm, t);
    lv_obj_t *w = label(card, "Its file goes from Swifty's folder for good.", 24, 90, 332, TEXT3, 14, false, LV_TEXT_ALIGN_CENTER);
    wrap_label(w);
    lv_obj_t *no = field_button(card, 24, 146, 158, 50, "Keep", 16, TEXT);
    lv_obj_add_event_cb(no, back_cb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *yes = field_button(card, 198, 146, 158, 50, "Delete", 16, RED);
    lv_obj_add_event_cb(yes, [](lv_event_t *) {
        set_screen(Screen::View);
        toast("Deleting\xE2\x80\xA6");
        app_delete(U.current);
    }, LV_EVENT_CLICKED, nullptr);
}
}  // namespace

// ---- the screens, for the app ----------------------------------------------------------------
void ui_post(std::function<void()> fn)
{
    std::lock_guard<std::mutex> g(U.lock);
    U.posts.push_back(std::move(fn));
}

void ui_listed(const std::vector<Entry> &entries, const std::string &error)
{
    U.loading = false;
    U.listed = true;
    U.entries = entries;
    if (U.at == Screen::List) {
        render_list();
    }
    if (!error.empty()) {
        toast(error, WARN);
    }
}

void ui_opened(const Entry &e, const std::string &markdown, const std::string &error)
{
    if (U.at != Screen::View || e.file != U.current.file) {
        return;  // gone meanwhile
    }
    U.current = e;
    U.current_md = markdown;
    lv_label_set_text(U.viewer_title, e.title.c_str());
    render_note(markdown, error);
}

void ui_words(const std::string &text)
{
    std::lock_guard<std::mutex> g(U.lock);
    U.heard = text;
    U.heard_dirty = true;
}

void ui_level(float level)
{
    U.level = level;
}

void ui_stage(const std::string &what)
{
    if (U.at == Screen::Work) {
        set_text(U.stage, what.c_str());
    }
}

void ui_saved(const Entry &e, const std::string &markdown, const std::string &note)
{
    open_viewer(e, markdown);
    toast(note.empty() ? (e.local ? "Saved on the board" : "Saved") : note, note.empty() ? TEXT : WARN);
    app_list();
}

void ui_failed(const std::string &error, bool keep)
{
    if (U.at == Screen::Work) {
        if (keep) {
            set_hidden(U.spinner, true);
            set_hidden(U.retry, false);
            set_text(U.stage, error.c_str());
            lv_obj_set_pos(U.stage, 60, BIG_Y - 4);
            return;
        }
        set_screen(U.add_to.empty() ? Screen::List : Screen::View);
        if (U.at == Screen::List) {
            render_list();
        }
    }
    toast(error, WARN);
}

void ui_deleted(const Entry &e)
{
    U.entries.erase(std::remove_if(U.entries.begin(), U.entries.end(), [&](const Entry & x) {
        return x.file == e.file && x.local == e.local;
    }), U.entries.end());
    show_list();
    toast("Deleted");
}

void ui_build(lv_obj_t *screen, void (*exit)())
{
    if (U.built) {
        return;
    }
    U.screen = screen;
    U.exit = exit;
    build_list(screen);
    build_viewer();
    build_listen();
    build_rename();
    build_confirm();
    lv_timer_create(tick, 30, nullptr);
    U.built = true;
    U.loading = true;
    show_list();
}

bool ui_built()
{
    return U.built;
}

void ui_set_active(bool active)
{
    if (!U.built) {
        return;
    }
    const bool was = U.active;
    U.active = active;
    if (!active && U.at == Screen::Listen) {
        finish_listening();  // what was said is kept
    }
    if (active && !was) {
        if (U.at == Screen::List) {
            U.loading = !U.listed;
            render_list();
        }
        app_list();
    }
}

bool ui_talk(bool pressed)
{
    if (!U.built || !U.active) {
        return false;
    }
    if (pressed) {
        if (U.at == Screen::List || U.at == Screen::View) {
            start_listening(true);
        }
    } else if (U.at == Screen::Listen && U.by_key) {
        finish_listening();
    }
    return true;
}

bool ui_busy()
{
    return U.built && (U.at == Screen::Listen || U.at == Screen::Work);
}

void ui_refresh()
{
    if (!U.built) {
        return;
    }
    if (U.at == Screen::View || U.at == Screen::Rename || U.at == Screen::Confirm) {
        set_screen(Screen::List);
    }
    U.entries.clear();
    U.listed = false;
    U.loading = true;
    if (U.at == Screen::List) {
        render_list();
    }
    app_list();
}

Screen ui_screen()
{
    return U.at;
}

void ui_preview_listen(const std::string &words, float level, int seconds, const std::string &add_to_title)
{
    U.add_to = add_to_title.empty() ? "" : "preview";
    U.add_to_title = add_to_title;
    U.preview_seconds = seconds;  // -1: the clock runs from now
    U.started = lv_tick_get();
    U.level = level;
    listen_ui(false);
    set_screen(Screen::Listen);
    set_words(words);
}

void ui_preview_work(const std::string &words, const std::string &stage)
{
    set_words(words);
    listen_ui(true);
    set_text(U.stage, stage.c_str());
    set_screen(Screen::Work);
}

void ui_preview_rename()
{
    rename_cb(nullptr);
}

void ui_preview_confirm()
{
    delete_cb(nullptr);
}

void ui_open_index(int index)
{
    if (index < 0 || index >= int(U.entries.size())) {
        return;
    }
    if (U.at != Screen::List) {
        show_list();
    }
    open_viewer(U.entries[size_t(index)], "");
    app_open(U.entries[size_t(index)]);
}

}  // namespace notes
