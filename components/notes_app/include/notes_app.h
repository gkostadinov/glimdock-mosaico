// SPDX-License-Identifier: Apache-2.0
// Notes for the ESP-Mosaico shell: dictate a note, Swifty tidies it up
// (misheard words, punctuation, paragraphs) and gives it a title, and it is
// kept as Markdown in Swifty's folder on the NAS ("Notes/", one folder per
// profile), where a computer or a phone reads it too. Without a share the
// notes stay on the board's storage; one that could not reach the NAS waits
// there and moves over later. The app lists the notes (those written
// elsewhere too), opens, renames, adds to and deletes them.
// UI calls run on the LVGL task (or with its lock held).
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    void (*exit)(void);
    // The folder in "Notes/" for whoever is signed in ("" for the board's
    // owner when there are no profiles). Any task.
    void (*folder)(char *out, size_t capacity);
    // Whether the person signed in may change notes (dictate, rename,
    // delete) and whether Swifty may tidy them. Any task. Unset: yes.
    bool (*can_edit)(void);
    bool (*swifty_allowed)(void);
    void (*haptic)(void);
} notes_hooks_t;

// Registers RPC 56 and starts the worker; call once at start-up.
void notes_app_init(const notes_hooks_t *hooks);
// First call builds the UI on screen (a full-panel LVGL screen).
void notes_app_open(lv_obj_t *screen);
// Leaving the app while it listens keeps what was said: the note is saved.
void notes_app_set_active(bool active);
// The AI key held in the app: pressed starts dictating (a new note, or more
// for the open note), released stops. True when the app took it.
bool notes_app_talk(bool pressed);
// Listening or saving: the always-on display waits.
bool notes_app_busy(void);
// Who is signed in changed: the list is read again (their folder).
void notes_app_profile_changed(void);

#ifdef __cplusplus
}

namespace mui {
struct Accent;
}
// The Notes colour (a warm lemon), for its home screen icon.
extern const mui::Accent notes_accent;
#endif
