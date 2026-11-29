// SPDX-License-Identifier: Apache-2.0
// Swifty on the ESP-Mosaico: Swifty Home's bird in 3D, a chat with an
// OpenAI-compatible model (Markdown replies, camera photos in and out, web
// images), and push-to-talk through the Swifty speech service. UI calls run
// on the LVGL task (or with its lock held).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    void (*exit)(void);          // back to the launcher
    void (*camera_ready)(void);  // make sure the camera app is started (camera_app_start)
    void (*pick_photo)(void);    // open the Camera viewfinder; the shot comes back via swifty_app_attach_photo
} swifty_hooks_t;

// Loads the configuration and registers its RPC; call once at start-up.
void swifty_app_init(const swifty_hooks_t *hooks);
// First call builds the UI on screen (a full-panel LVGL screen).
void swifty_app_open(lv_obj_t *screen);
void swifty_app_set_active(bool active);
// Push-to-talk from the AI key: pressed starts listening, released sends.
void swifty_app_talk(bool pressed);
// A speech connection kept ready for the next press (on), or let go (off;
// kept while Swifty is open). The shell keeps it while the board is in use,
// so the AI key starts recognising at once from any screen. Any task.
void swifty_app_prewarm(bool on);
// Attach a camera photo (by index) to the next message.
void swifty_app_attach_photo(int index);

typedef struct {
    bool configured, busy, listening;
    char status[64];
    char last[120];  // the start of Swifty's last reply
} swifty_summary_t;
void swifty_app_summary(swifty_summary_t *out);

// Other apps' sections of the board configuration, loaded together with
// Swifty's by tools/mosaico-config.py (service 0x4744 method 40).
// apply gets the section as JSON and returns NULL, "restart" (saved; applies
// after a restart) or an error; status writes the section's state as JSON,
// never secrets.
typedef const char *(*swifty_section_apply_t)(const char *json, size_t length);
typedef void (*swifty_section_status_t)(char *json, size_t capacity);
void swifty_app_config_section(const char *name, swifty_section_apply_t apply, swifty_section_status_t status);
// The whole board configuration as JSON, as tools/mosaico-config.py --status
// shows it (addresses, and whether each key is set; never a key). Allocated:
// free() it. NULL when out of memory.
char *swifty_app_config_status(void);
// A change in the JSON tools/mosaico-config.py sends ({"swifty": {...},
// "glimdock": {...}, ...}). reply gets "ok", "ok restart" (saved; applies
// after a restart) or the first error. json is wiped.
void swifty_app_config_apply(char *json, size_t length, char *reply, size_t capacity);

// Tools other apps give Swifty. parameters_json is a JSON-schema object
// (e.g. {"type":"object","properties":{...}}). fn runs on Swifty's agent task
// with the call's arguments as JSON text and writes a short text result; it
// must take the display lock (bsp_display_lock) for anything on the UI.
typedef void (*swifty_tool_fn)(const char *args_json, char *out, size_t capacity);
void swifty_app_add_tool(const char *name, const char *description, const char *parameters_json, swifty_tool_fn fn);

// A still of Swifty (ARGB8888, size x size) for the launcher; rendered once.
const lv_image_dsc_t *swifty_app_portrait(int size);

// Who is signed in (the shell's profiles), so Swifty offers and runs only the
// tools they may use and knows their limits. Copied; any member may be null.
typedef struct {
    bool (*tool_allowed)(const char *name);        // any task: offer and run this tool
    void (*describe)(char *out, size_t capacity);  // any task: a line for the system prompt
    bool (*developer)(void);                       // any task: developer mode (code, longer answers)
} swifty_policy_t;
void swifty_app_set_policy(const swifty_policy_t *policy);
// A new conversation, as the + button: the chat and what the model was told
// go (another person signed in). Stops a reply under way. LVGL task.
void swifty_app_new_conversation(void);
// One question to Swifty's model outside the chat (a shortcut's "ask" step
// and its "sees" check), with a photo if jpeg is set: no tools, no history,
// a short plain answer. Blocks (up to timeout_ms, 0: a minute): any task but
// the LVGL task. False: answer holds why it failed instead.
bool swifty_app_ask(const char *question, const uint8_t *jpeg, size_t jpeg_size, char *answer, size_t capacity,
                    uint32_t timeout_ms);

// ---- for other apps (the Notes app) ------------------------------------------------------
// Whether the speech service and the model are set up (any task).
bool swifty_app_speech_ready(void);
bool swifty_app_model_ready(void);
// One job for Swifty's model with the caller's own instructions (a dictated
// note to tidy): no tools, no history, up to max_tokens. Blocks (up to
// timeout_ms, 0: two minutes): any task but the LVGL task. The answer is
// allocated (free() it); NULL on failure, with error saying why.
char *swifty_app_complete(const char *instructions, const char *text, int max_tokens, uint32_t timeout_ms, char *error,
                          size_t capacity);
// Dictation through Swifty's speech recogniser (the microphone, up to five
// minutes; one recognition at a time, Swifty's own push-to-talk included).
// words gets the text so far (replace-only) and level the loudness (0..1),
// both on the recogniser's tasks. False when the microphone or the speech
// service is not available.
typedef void (*swifty_words_fn)(const char *text, void *user);
typedef void (*swifty_level_fn)(float level, void *user);
bool swifty_app_dictate_start(swifty_words_fn words, swifty_level_fn level, void *user);
// Stops the microphone and waits for the last words (seconds): not on the
// LVGL task. Allocated (free() it); NULL when nothing was heard. error is
// set when recognition failed, with or without words (they may be cut short).
char *swifty_app_dictate_finish(char *error, size_t capacity);
// Drops a dictation without waiting.
void swifty_app_dictate_cancel(void);
bool swifty_app_dictating(void);
// Markdown as LVGL objects, as Swifty's replies: replaces parent's children
// (parent: a flex column, width wide). LVGL task.
void swifty_app_markdown(lv_obj_t *parent, const char *text, int width);

#ifdef __cplusplus
}
#endif
