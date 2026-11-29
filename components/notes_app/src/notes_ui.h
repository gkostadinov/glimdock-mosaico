// SPDX-License-Identifier: Apache-2.0
// The Notes app's screens (notes_ui.cpp) and what they ask of the app behind
// them: notes_app.cpp on the board (dictation, Swifty, the NAS), and
// host/notes_host.cpp in the preview (made-up notes). The screens run on the
// LVGL task; the app answers through ui_post from its own tasks.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "lvgl.h"
#include "notes_model.h"

namespace notes {

// ---- the app, for the screens: each returns at once ---------------------------------------
// Where the notes are kept, for the screen ("Swifty/Notes/Ann on the NAS").
std::string app_place();
bool app_can_edit();
void app_list();                  // -> ui_listed
void app_open(const Entry &e);    // -> ui_opened
// Starts listening (false and why when it cannot).
bool app_dictate_start(std::string *why);
// Stops: the words are tidied and saved, as a new note or added to add_to
// (its file). -> ui_stage ..., then ui_saved or ui_failed.
void app_dictate_finish(const std::string &add_to);
void app_dictate_cancel();
// The last words that could not be saved, again (after ui_failed with keep).
void app_retry();
void app_discard();
void app_rename(const Entry &e, const std::string &title);  // -> ui_saved or ui_failed
void app_delete(const Entry &e);                            // -> ui_deleted or ui_failed
void app_haptic();

// ---- the screens, for the app ----------------------------------------------------------------
// Runs fn on the LVGL task (from any task).
void ui_post(std::function<void()> fn);
void ui_listed(const std::vector<Entry> &entries, const std::string &error);
void ui_opened(const Entry &e, const std::string &markdown, const std::string &error);
// While listening (any task): the words so far, and the loudness 0..1.
void ui_words(const std::string &text);
void ui_level(float level);
// What happens to the dictation now ("Swifty is tidying it up").
void ui_stage(const std::string &what);
// A note was saved (made, added to or renamed): it opens. note: a line on
// how ("Saved as heard: Swifty did not answer"), or "".
void ui_saved(const Entry &e, const std::string &markdown, const std::string &note);
// It failed. keep: the words are kept for app_retry (or app_discard).
void ui_failed(const std::string &error, bool keep);
void ui_deleted(const Entry &e);

// notes_app.h's calls on the screens.
void ui_build(lv_obj_t *screen, void (*exit)());
bool ui_built();
void ui_set_active(bool active);
bool ui_talk(bool pressed);
bool ui_busy();
void ui_refresh();
// Renders Markdown into parent (a flex column, width wide): Swifty's renderer.
void ui_markdown(lv_obj_t *parent, const std::string &text, int width);

// Preview and test hooks (host/preview_main.cpp, RPC 56).
enum class Screen { List, View, Listen, Work, Rename, Confirm };
Screen ui_screen();
// seconds: the clock shown (-1: it runs from now).
void ui_preview_listen(const std::string &words, float level, int seconds, const std::string &add_to_title);
void ui_preview_work(const std::string &words, const std::string &stage);
void ui_preview_rename();
void ui_preview_confirm();
// Taps a row of the list (0 the newest).
void ui_open_index(int index);

}  // namespace notes
