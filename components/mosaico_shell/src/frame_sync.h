// SPDX-License-Identifier: Apache-2.0
// Tear-free display updates (frame_sync.cpp): whole frames in PSRAM, sent to
// the panel behind its TE-marked scan. Call frame_sync_start with the display
// lock held, in place of strip buffers; false leaves the display as it was.
#pragma once

#include "lvgl.h"

bool frame_sync_start(lv_display_t *display);
// Waits (up to timeout_ms) until no frame is being sent, e.g. before the
// panel's orientation changes. True when idle.
bool frame_sync_wait_idle(int timeout_ms);
// Sets the panel's brightness between frames. It is a command on the frames'
// SPI link: sent while a frame was going out, it corrupted the SPI driver's
// count of transfers in flight and the display hung (dragging Settings'
// brightness slider froze the UI). Any task: it waits for the frame being sent
// (~25 ms at most) and holds the next one back until the command is done.
void frame_sync_brightness(int percent);
// The measured refresh period in microseconds (0 until TE has been seen).
int frame_sync_te_period_us();
// Time the LVGL task spent waiting to hand a frame to the sender since the last
// call (the previous frame was still going out).
int64_t frame_sync_take_wait_us();
// How long frames take to reach the panel since the last reset, rows (rotation
// 0 and 180) and column strips (90 and 270) apart: count, average and worst,
// how many took over two refreshes (then a seam shows), and how many column
// frames had their strips made taller not to outrun the scan. A line for RPC 11.
int frame_sync_stats(char *out, size_t capacity, bool reset);
