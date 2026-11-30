// SPDX-License-Identifier: Apache-2.0
// Glimdock (the homelab monitor) as one application of the ESP-Mosaico shell. All calls run on the LVGL task (or with its lock held).
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

// Wi-Fi provisioned by the platform (Vibe Mode). Glimdock uses it until its
// own settings are saved. Copied; the caller clears its buffers.
void glimdock_app_set_platform_wifi(const char *ssid, const char *password);

// First call builds the UI on screen (a full-panel LVGL screen) and starts
// the network. Nothing is shown until the shell loads that screen.
void glimdock_app_start(lv_obj_t *screen);
bool glimdock_app_started(void);
// Starts if needed and makes Glimdock the active application.
void glimdock_app_open(lv_obj_t *screen);
// While inactive the UI is not rebuilt; the network keeps polling.
void glimdock_app_set_active(bool active);
// Opens a Glimdock page (0 Systems, 1 Clock, 2 Settings, 3 Overview, ... 10 Agents).
void glimdock_app_select(int page);
// Touch transitions (kept for the shell; unused by the Mosaico UI).
void glimdock_app_note_touch(bool pressed);
// What the person signed in may change (the shell's profiles). Read-only:
// every page, no settings ("Read-only for this profile"). Without
// collector_changes: no connection or collector node edits. Both on until set.
void glimdock_app_set_access(bool read_only, bool collector_changes);
// Who may restart, shut down or start machines through the collector's
// machine control (the shell: full mode, machine_policy.cpp). Asked before the
// buttons are shown (target and action null) and again just before an action
// is sent; on a refusal, why gets the reason. Unset: no machine actions.
typedef bool (*glimdock_machine_policy_t)(const char *target, const char *action, char *why, size_t capacity);
void glimdock_app_set_machine_policy(glimdock_machine_policy_t policy);
// For Swifty's restart_machine (LVGL task or the display lock held): the
// machines this board may act on, as text; and Glimdock's power sheet opened
// at its "are you sure" step for one of them (by name or id, any case). The
// person still taps to confirm. Returns null, or why it could not.
void glimdock_app_machines(char *out, size_t capacity);
const char *glimdock_app_ask_machine(const char *machine, const char *action);
// This board's machine-control identity, as the collector's control file
// names it: a device id (lowercase letters, digits, . _ -) and its key (64 hex
// digits, from the collector's `control-key`). Kept in NVS "homelab"; both
// empty forget them. Applies at once. Returns null, or why they were refused.
const char *glimdock_app_store_control(const char *device, const char *key);

// What the launcher shows on the Glimdock page. Values are NAN when unknown.
typedef struct {
    bool started, ready, fresh;
    int nodes, healthy, alerts;  // nodes = 0: a single system
    float cpu, memory;
    float history[32];           // fleet CPU, oldest first
    int history_count;
    struct {
        char name[28], note[20];
        uint8_t state;  // 0 healthy, 1 degraded or stale, 2 offline
    } items[3];
    int item_count;
    char status[72];
} glimdock_summary_t;
void glimdock_app_summary(glimdock_summary_t *out);

// For Swifty: the homelab as text. topic: "fleet" (every system), "system"
// (the one shown: load, memory, guests, storage, disks, alerts), "agents"
// (Kordlet cards and sessions), or empty for all of it, briefly. Any task.
void glimdock_app_report(const char *topic, char *out, size_t capacity);

// Connection settings, stored as one set the way the setup portal stores them
// (NVS "homelab"). A null field keeps the saved value; with no Wi-Fi saved or
// given, Vibe Mode's network is used. Validated as the portal validates
// (an https:// endpoint needs its CA). Applies after a restart. Returns null,
// or why the settings were refused.
typedef struct {
    const char *ssid, *password, *endpoint, *token, *setup_token, *ca;
} glimdock_connection_t;
const char *glimdock_app_store_connection(const glimdock_connection_t *settings);
typedef struct {
    char ssid[33], endpoint[241];
    bool password, token, setup_token, ca;
    char control_device[33];  // machine control: the device id, and whether a key is saved
    bool control_key;
} glimdock_connection_info_t;
void glimdock_app_connection_info(glimdock_connection_info_t *out);
// The reminder chime on the speaker (three rising notes, twice), queued:
// returns at once. Plays whatever Glimdock's own sound setting.
bool glimdock_app_play_reminder(void);
// A Games app effect (games_sound_t) on the speaker, at Glimdock's sound
// volume (silent at 0); false when the speaker is busy or missing.
bool glimdock_app_play_game_sound(int sound);
// A game's engine (revs and load, a winch motor's whine, tyres' slip; 0..1):
// a hum on the speaker that follows them, at Glimdock's sound volume. Call it
// about every frame while the engine runs; the hum stops by itself about
// 0.3 s after the last call.
void glimdock_app_game_engine(float revs, float load, float whine, float slip);
// A game's sound bed (wind, rain, birds, crickets; 0..1), mixed under its
// effects and hum. Call it about every frame; it fades out by itself.
void glimdock_app_game_ambient(float wind, float rain, float birds, float crickets);

#ifdef __cplusplus
}
#endif
