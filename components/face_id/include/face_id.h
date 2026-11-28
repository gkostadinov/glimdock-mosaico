// SPDX-License-Identifier: Apache-2.0
// components/face_id/include/face_id.h — on-device face enrollment and recognition. Face data never leaves the board.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef enum { FACE_ID_OK = 0, FACE_ID_NO_CAMERA, FACE_ID_NO_FACE, FACE_ID_MANY_FACES, FACE_ID_NO_MATCH,
               FACE_ID_BUSY, FACE_ID_CANCELLED, FACE_ID_TIMEOUT, FACE_ID_ERROR
             } face_id_result_t;
typedef struct {
    face_id_result_t result;
    uint8_t profile;
    float similarity;
} face_id_match_t;
bool face_id_available(void);   // camera module present and model ready
// Enrollment takes a set of poses: looking straight, then turning a little to
// one side and to the other (the preview says which). It replaces the
// profile's faces; _more adds another set (glasses, a hat) after the first,
// replacing an earlier extra one. A profile matches by its best template.
bool face_id_enroll_start(uint8_t profile, void (*done)(face_id_result_t, void *user), void *user);  // done on the LVGL task
bool face_id_enroll_more(uint8_t profile, void (*done)(face_id_result_t, void *user), void *user);   // false: none enrolled yet
int face_id_looks(uint8_t profile);  // templates kept (0: not enrolled)
bool face_id_identify_start(uint32_t timeout_ms, void (*done)(face_id_match_t, void *user), void *user);  // done on the LVGL task
void face_id_cancel(void);
bool face_id_enrolled(uint8_t profile);
void face_id_forget(uint8_t profile);
lv_obj_t *face_id_preview_create(lv_obj_t *parent, int x, int y, int size);  // live round preview; LVGL task

// Additions to the interface above (see README.md for the full contract).
// The shell calls this once on the LVGL task: camera_ready starts the camera
// app (camera_app_start on its screen), which face ID borrows frames from.
// It loads the enrolled templates and registers the test RPC (54 · 62).
void face_id_init(void (*camera_ready)(void));
// Require some head movement before a match counts (on by default; saved).
void face_id_set_liveness(bool on);

// A look through the camera, for shortcuts ("when the camera sees ..."): a
// second or two of frames, then what was in them. Motion compares the view
// with the previous look's (within ten minutes, the same side of the board)
// and the frames with one another; faces runs the detector; identify also
// measures a face and matches it against the enrolled profiles, without the
// head-movement check (a look watches, it doesn't sign anyone in). Frames stay
// on the board. Looks wait their turn: false while an enrollment or an
// identification runs. done on the LVGL task; LVGL task.
typedef struct {
    face_id_result_t result;  // FACE_ID_OK: looked; NO_CAMERA, BUSY (another mode has the camera), ERROR
    float motion;             // the largest share of the view (0..1) that changed
    uint8_t faces;            // the most faces in one frame
    int8_t profile;           // the enrolled profile recognised, -1 none
    bool stranger;            // a face was measured and matched no profile
    float similarity;         // the profile's, or the best seen
    uint16_t frames, ms;
} face_id_look_t;
#define FACE_ID_LOOK_FACES 1u     // run the face detector
#define FACE_ID_LOOK_IDENTIFY 2u  // and match faces against the profiles (implies faces)
bool face_id_look_start(uint32_t duration_ms, unsigned what, void (*done)(const face_id_look_t *look, void *user),
                        void *user);
// Ends a look in progress (its done hears FACE_ID_CANCELLED) and gives the
// camera's memory back: the AI key does, before Swifty's speech connects.
void face_id_look_cancel(void);
// The share of the view a look counts as motion: MOTION_DEFAULT, or less to
// notice smaller things.
#define FACE_ID_MOTION_DEFAULT 0.03f
#ifdef __cplusplus
}
#endif
