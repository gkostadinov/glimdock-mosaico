// SPDX-License-Identifier: Apache-2.0
// Games for the ESP-Mosaico shell: ten retro 3D games on one small engine
// (Ember Crypt, a lantern-lit maze crawl; Starbore, a neon tunnel flyer;
// Skyglide, a glider over voxel hills; Jellystorm, a wave shooter; Lunar
// Flip, pinball; Ridge Rally, a road racer; Tiltway, a marble run; Grid
// Siege, a vector tank battle; Echo Court, a tunnel paddle duel; Ridgeback,
// an off-road expedition), a picker, title screens, best scores and saved
// progress kept in NVS.
// Played by touch, or by tilting and turning the board (accelerometer and
// gyroscope), with the Interaction sub-board's buttons and lights when one is
// fitted. UI calls run on the LVGL task (or with its lock held).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

// Short sounds the games ask for (games_hooks_t.sound).
typedef enum {
    GAMES_SOUND_PICKUP = 0,
    GAMES_SOUND_HIT,
    GAMES_SOUND_LEVEL,
    GAMES_SOUND_OVER,
    GAMES_SOUND_POWER,
    GAMES_SOUND_WARN,
    GAMES_SOUND_START,
    GAMES_SOUND_SPLASH,
} games_sound_t;

typedef struct {
    float gravity[3];  // g, the way down, in UI coordinates: x right, y down, z into the glass
    float rate[3];     // rad/s about the same axes (0 without a gyroscope)
    float yaw;         // the board's turn about the vertical since start-up, rad, + to the right
    bool gyro;         // rate and yaw are measured
} games_motion_t;

typedef struct {
    void (*exit)(void);
    // The board's motion (any task); false without an IMU.
    bool (*motion)(games_motion_t *out);
    // While a game is played: keep the UI's rotation and read the IMU faster.
    void (*hold)(bool playing);
    void (*haptic)(bool strong);
    void (*sound)(games_sound_t sound);  // only called while the app's sound is on
    // A game's engine hum: revs and load, a winch's whine and tyres' slip, all
    // 0..1, about every frame while it runs (it fades out by itself soon after
    // the last call); only while the app's sound is on. May be null.
    void (*engine)(float revs, float load, float whine, float slip);
    // The world's sound bed (wind, rain, birds, crickets, 0..1), about every
    // frame while a game is played; it fades out soon after the last call. May
    // be null.
    void (*ambient)(float wind, float rain, float birds, float crickets);
    // The Interaction sub-board, when fitted (any task): look for it while
    // on, its two buttons, and a colour flash on its lights.
    void (*board_link)(bool on);
    bool (*board_buttons)(bool *left, bool *right);
    void (*board_flash)(uint32_t rgb);
} games_hooks_t;

void games_app_init(const games_hooks_t *hooks);
void games_app_open(lv_obj_t *screen);
// Leaving the app pauses a game (and stops drawing).
void games_app_set_active(bool active);
// A game is being played (not paused): the always-on display waits.
bool games_app_playing(void);
// Straight to a game's title screen (0 Ember Crypt, 1 Starbore, 2 Skyglide,
// 3 Jellystorm, 4 Lunar Flip, 5 Ridge Rally, 6 Tiltway, 7 Grid Siege, 8 Echo
// Court, 9 Ridgeback), -1 the picker.
void games_app_select(int game);

#ifdef __cplusplus
}
#endif
