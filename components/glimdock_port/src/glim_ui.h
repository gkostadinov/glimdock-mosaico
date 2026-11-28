// SPDX-License-Identifier: Apache-2.0
// Glimdock for ESP-Mosaico: a full-panel UI written for the round-cornered
// 480x480 AMOLED on the Mosaico kit (mui.h). It reads the same data layer as
// the desk firmware (network.cpp: snapshots, node selection, connection
// settings); the firmware's own 320x240 UI is not used here.
#pragma once

#include <stddef.h>

#include "lvgl.h"

// Builds the UI on screen (a full-panel LVGL screen) and starts the network
// worker. Call once, on the LVGL task.
void glim_ui_start(lv_obj_t *screen);
// While inactive the UI is not rebuilt; the network keeps polling.
void glim_ui_set_active(bool active);
// Opens a page (0 Systems, 1 Clock, 2 Settings, 3 Overview, ...), as its tab.
void glim_ui_select(int page);
// The profile's access (glimdock_app_set_access).
void glim_ui_set_access(bool read_only, bool collector_changes);
// Who may restart, shut down or start machines (glimdock_app_set_machine_policy).
typedef bool (*glim_machine_policy_t)(const char *target, const char *action, char *why, size_t capacity);
void glim_ui_set_machine_policy(glim_machine_policy_t policy);
// For Swifty (LVGL task or the display lock held): the machines this board may
// act on, as text; and the power sheet opened at its "are you sure" step for a
// machine named (its name or id, any case). Null, or why not.
void glim_ui_machines(char *out, size_t capacity);
const char *glim_ui_ask_machine(const char *machine, const char *action);

// Host preview only.
void glim_ui_preview(int page, int node, bool demo);
void glim_ui_preview_overlay(int which);
