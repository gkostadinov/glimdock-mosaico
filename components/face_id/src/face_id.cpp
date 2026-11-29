// SPDX-License-Identifier: Apache-2.0
// Face ID on the board. ESP-DL's face detector (MSR + MNP: a box and five
// landmarks) and MobileFaceNet (a 112 x 112 aligned crop to a unit vector) run
// on 240 x 240 frames borrowed from the camera app; a template per profile is
// the average of several embeddings, kept as int8 in NVS (namespace face_id).
// Nothing about a face (frames, embeddings, templates) leaves the board: the
// test RPC (54 · 62) reports only results, similarities and timings.
//
// Threads: the API, the borrow and every NVS write run on the LVGL task (a
// "pump" timer exists while an operation, a preview or the borrow does). The
// camera's capture task hands frames over in on_frame (a copy for the worker,
// the preview's conversion). The worker (core 1, where the S31's PIE vector
// unit is; priority 1, below the UI and the network; PSRAM stack: it never
// touches flash) runs the models and posts one outcome per operation, tagged
// with the operation's number so a cancelled one is ignored.
#include "face_id.h"
#include "face_id_core.h"
#include "face_match.h"

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <new>

#include "bsp/esp_mosaico.h"
#include "camera_app.h"
#include "esp_heap_caps.h"
#include "esp_iris.h"
#include "iris_ext.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "human_face_detect.hpp"
#include "human_face_recognition.hpp"
#include "nvs.h"

namespace {
using face_core::Status;
const char *TAG = "face_id";

constexpr int FRAME = 240;  // the camera's 640 x 640 centre at 6/16: faces at arm's length span ~100 px
constexpr size_t FRAME_BYTES = size_t(FRAME) * FRAME * 3;
// Eye distance in frame pixels (~56 at 40 cm, ~28 at 80 cm): below these the
// 112 x 112 crop is mostly upscaled blur, and landmark jitter swamps the
// liveness check's movement.
constexpr float MIN_EYES_IDENTIFY = 28.0f, MIN_EYES_ENROLL = 32.0f;
// Enrollment takes a set of poses (face::POSES): straight, then a little to
// one side, then to the other, SAMPLES_PER_POSE embeddings each, averaged into
// one template a pose. A profile keeps its set and one more (face_id_enroll_more:
// glasses, a hat), and matches by its best template.
constexpr int SAMPLES_PER_POSE = 3;
constexpr float ENROLL_COSINE = 0.70f;     // each sample against their mean: one face, cleanly cropped
constexpr float POSE_SAME_COSINE = 0.35f;  // a side's template against the straight one: the same person
// A side: the nose's place across the eyes (NosePose::a) moved this far from
// straight (about 7-40 degrees; past that the detector starts to lose the face).
constexpr float SIDE_MIN = 0.04f, SIDE_MAX = 0.30f, STRAIGHT_TOL = 0.06f;
constexpr float MIN_EYES_SIDE = 24.0f;      // a turned face's eyes look closer together
constexpr int64_t SIDE_WAIT_US = 12000000;  // a side that won't come: the set ends with the poses taken
// Frames without a face before a sign-in's run starts over: turning the head
// (what the liveness check asks for) makes the detector miss a frame or two,
// and restarting on each miss meant the movement was never measured.
constexpr int LOST_RESET_FRAMES = 5;
// Enrollment wants the face roughly frontal: the nose's place in the
// eyes-mouth frame (frontal a = 0.25, b = 0.5; see face_match.h).
constexpr float FRONTAL_A = 0.25f, FRONTAL_B = 0.5f, FRONTAL_A_TOL = 0.12f, FRONTAL_B_TOL = 0.2f;
constexpr uint32_t ENROLL_TIMEOUT_MS = 45000, IDENTIFY_DEFAULT_MS = 10000, IDENTIFY_MAX_MS = 60000;
constexpr int64_t NO_FRAMES_US = 4000000, BUSY_RETRY_US = 1000000, NO_CAMERA_RETRY_US = 5000000,
                  FINAL_STATUS_US = 4000000, IDLE_UNLOAD_US = 60000000;
constexpr size_t MODEL_HEADROOM = 1536 * 1024;  // PSRAM the two models' arenas need, with room to spare
constexpr uint8_t RPC_FACE = 62;  // the sub-command of RPC 54 (iris_ext.h)
constexpr const char *NVS_NAMESPACE = "face_id";
constexpr uint8_t TUNING_VERSION = 2;  // 2: liveness off and 2 frames by default; earlier saved tunings are dropped

enum class Op : uint8_t { None, Enroll, Identify, Look };

// Looks (face_id_look_start): how long, and how long the camera may take to
// send its first frame (it starts again for each look).
constexpr uint32_t LOOK_MIN_MS = 300, LOOK_MAX_MS = 10000, LOOK_START_MS = 6000;
constexpr int LOOK_WARMUP = 3;              // frames the exposure settles over, not compared
constexpr int64_t LOOK_REF_US = 600000000;  // a previous look's view is compared within ten minutes

struct Request {  // LVGL task -> worker
    uint32_t gen = 0;
    Op op = Op::None;
    uint8_t profile = 0;
    uint32_t timeout_ms = 0;
    uint8_t what = 0;  // a look's FACE_ID_LOOK_* bits; an enrollment's 1: another set (face_id_enroll_more)
};

struct Outcome {  // worker -> LVGL task; gen 0: nothing posted
    uint32_t gen = 0;
    face_id_result_t result = FACE_ID_ERROR;
    int profile = -1;
    float similarity = 0, best = -1, spread = 0;
    int frames = 0;  // frames measured (detector run)
    float motion = 0;  // a look's
    int faces = 0;
    bool stranger = false;
    int poses = 0;  // an enrollment's poses taken (the set is padded from the last)
    uint8_t poses_seen = 0;  // a sign-in's: straight (1) and side (2) templates matched best
    int measured = 0, matched = 0;  // a sign-in's frames measured (embedded) and matched
};

struct Last {  // the last finished operation (RPC 54 · 62)
    Op op = Op::None;
    face_id_result_t result = FACE_ID_ERROR;
    int profile = -1;
    float similarity = 0, best = -1, spread = 0;
    uint32_t ms = 0;
    int frames = 0;
};

struct TuningBlob {
    uint8_t version, agree, liveness, reserved;
    float threshold, margin, spread;
};

struct Core {
    // LVGL task
    void (*camera_ready)() = nullptr;
    lv_timer_t *pump = nullptr;
    uint32_t next_gen = 1;
    struct {
        bool active = false, has_pending = false;
        uint32_t gen = 0;
        Op kind = Op::None;
        uint8_t profile = 0;
        void (*enroll_done)(face_id_result_t, void *) = nullptr;
        void (*identify_done)(face_id_match_t, void *) = nullptr;
        void (*look_done)(const face_id_look_t *, void *) = nullptr;
        uint8_t what = 0;  // a look's bits; an enrollment's 1: another set
        void *user = nullptr;
        face_id_result_t pending = FACE_ID_ERROR;
        int64_t started_us = 0;
    } op;
    bool borrowed = false, preview_visible = false;
    int64_t borrow_retry_us = 0, borrowed_at_us = 0, final_until_us = 0;
    Last last;
    face_id_look_t last_look = {};  // RPC 54 · 62
    bool looked = false;

    // Shared, under lock
    std::mutex lock;
    Request request;
    Outcome outcome;
    face::Tuning tuning;
    bool enrolled[face::PROFILES] = {};
    uint16_t lengths[face::PROFILES] = {};
    uint8_t looks[face::PROFILES] = {};  // templates kept (enrolled: 1 or more)
    float templates[face::PROFILES][face::LOOKS][face::MAX_FEAT];  // ~200 KB, PSRAM
    float new_templates[face::POSES][face::MAX_FEAT];  // an enrollment's set, until stored
    face::Template blob;  // NVS staging (LVGL task)

    // The frame handoff and the preview, under frame_lock
    std::mutex frame_lock;
    uint8_t *work = nullptr;  // the worker's frame (BGR888)
    face_core::PreviewFrames *preview = nullptr;

    std::atomic<bool> want_frame{false}, lost{false}, model_failed{false};
    std::atomic<uint8_t> status{uint8_t(Status::Idle)};
    std::atomic<uint32_t> frames{0};  // camera frames since the borrow
    std::atomic<bool> rear{false};
    std::atomic<uint32_t> detect_us{0}, embed_us{0};  // running averages
    std::atomic<int> feat_len{0};
    std::atomic<uint32_t> model_bytes{0};

    // Worker only
    TaskHandle_t worker = nullptr;
    HumanFaceDetect *detect = nullptr;
    HumanFaceFeat *feat = nullptr;
    face::Enrollment enrollment;
    float query[face::MAX_FEAT];
    face::Thumb look_ref;  // the last look's final view
    int64_t look_ref_us = 0;
    bool look_ref_rear = false;
};
Core *C = nullptr;

Status current_status()
{
    return Status(C->status.load());
}

void set_status(Status s)
{
    C->status = uint8_t(s);
}

// From the worker: only while its operation is still the one asked for (a
// cancelled one must not overwrite the final status).
void worker_status(uint32_t gen, Status s)
{
    std::lock_guard<std::mutex> guard(C->lock);
    if (C->request.gen == gen) {
        C->status = uint8_t(s);
    }
}

const char *result_name(face_id_result_t r)
{
    static const char *const NAMES[] = {"ok", "no_camera", "no_face", "many_faces", "no_match",
                                        "busy", "cancelled", "timeout", "error"
                                       };
    return unsigned(r) < sizeof(NAMES) / sizeof(NAMES[0]) ? NAMES[r] : "?";
}

// ---- NVS (LVGL task) -----------------------------------------------------------------------
// Plain NVS: the project enables neither flash nor NVS encryption, so a
// template is readable by anyone who can dump the flash (see README.md).
struct Key {
    char text[8];
};
Key template_key(int profile, int look = 0)  // "p0" ... "p15"; more looks "p3.1" ... "p3.5"
{
    Key k;
    if (look) {
        snprintf(k.text, sizeof(k.text), "p%u.%u", unsigned(profile) % face::PROFILES, unsigned(look) % face::LOOKS);
    } else {
        snprintf(k.text, sizeof(k.text), "p%u", unsigned(profile) % face::PROFILES);
    }
    return k;
}

// Where another set goes: after the first set (3 templates, or 1 from before
// sets), replacing an earlier extra set.
int first_set(int looks)
{
    return looks > face::POSES ? looks - face::POSES : looks;
}

void load_nvs()
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        return;    // nothing saved yet
    }
    TuningBlob tb = {};
    size_t size = sizeof(tb);
    if (nvs_get_blob(h, "tune", &tb, &size) == ESP_OK && size == sizeof(tb) && tb.version == TUNING_VERSION) {
        face::Tuning t;
        t.threshold = tb.threshold, t.margin = tb.margin, t.agree = tb.agree;
        t.liveness = tb.liveness, t.live_spread = tb.spread;
        if (face::tuning_valid(t)) {
            C->tuning = t;
        }
    }
    int count = 0, total = 0;
    for (int p = 0; p < face::PROFILES; ++p) {
        int n_looks = 0;
        for (int k = 0; k < face::LOOKS; ++k) {
            size = sizeof(C->blob);
            if (nvs_get_blob(h, template_key(p, k).text, &C->blob, &size) != ESP_OK) {
                continue;
            }
            const int n = C->blob.length;
            if ((n_looks && n != C->lengths[p]) || !face::dequantize(C->blob, size, C->templates[p][n_looks], n)) {
                ESP_LOGW(TAG, "profile %d: a template from another model or version, ignored (enroll again)", p);
                continue;
            }
            C->lengths[p] = uint16_t(n);
            ++n_looks;
        }
        C->looks[p] = uint8_t(n_looks);
        C->enrolled[p] = n_looks > 0;
        count += n_looks > 0;
        total += n_looks;
    }
    nvs_close(h);
    ESP_LOGI(TAG, "%d profile(s) enrolled, %d templates", count, total);
}

bool save_tuning()
{
    face::Tuning t;
    {
        std::lock_guard<std::mutex> guard(C->lock);
        t = C->tuning;
    }
    TuningBlob tb = {TUNING_VERSION, uint8_t(t.agree), uint8_t(t.liveness), 0, t.threshold, t.margin, t.live_spread};
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    const bool ok = nvs_set_blob(h, "tune", &tb, sizeof(tb)) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

// An enrollment's set: the profile's first set (more false: earlier ones go)
// or another (after the first set, replacing an earlier extra one).
bool store_set(int profile, int count, int n, bool more)
{
    int at;
    {
        std::lock_guard<std::mutex> guard(C->lock);
        at = more && C->enrolled[profile] && C->lengths[profile] == n ? first_set(C->looks[profile]) : 0;
    }
    if (count < 1 || at + count > face::LOOKS) {
        return false;
    }
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    bool ok = true;
    for (int k = 0; k < count && ok; ++k) {
        size_t bytes;
        {
            std::lock_guard<std::mutex> guard(C->lock);
            bytes = face::quantize(C->new_templates[k], n, C->blob);
        }
        ok = bytes && nvs_set_blob(h, template_key(profile, at + k).text, &C->blob, bytes) == ESP_OK;
    }
    for (int k = at + count; k < face::LOOKS && ok; ++k) {
        nvs_erase_key(h, template_key(profile, k).text);  // earlier looks past the new set
    }
    ok = ok && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    if (!ok) {
        return false;
    }
    // What matching uses is exactly what a restart will load (quantising is
    // deterministic: the same bytes as stored).
    std::lock_guard<std::mutex> guard(C->lock);
    for (int k = 0; k < count; ++k) {
        const size_t bytes = face::quantize(C->new_templates[k], n, C->blob);
        face::dequantize(C->blob, bytes, C->templates[profile][at + k], n);
    }
    C->looks[profile] = uint8_t(at + count);
    C->enrolled[profile] = true;
    C->lengths[profile] = uint16_t(n);
    return true;
}

void erase_template(int profile)
{
    {
        std::lock_guard<std::mutex> guard(C->lock);
        C->enrolled[profile] = false;
        C->lengths[profile] = 0;
        C->looks[profile] = 0;
        memset(C->templates[profile], 0, sizeof(C->templates[profile]));
    }
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) == ESP_OK) {
        for (int k = 0; k < face::LOOKS; ++k) {
            nvs_erase_key(h, template_key(profile, k).text);
        }
        nvs_commit(h);
        nvs_close(h);
    }
}

// Every profile's templates, for matching (C->lock held).
void looks_table(int n, const float *table[face::PROFILES][face::LOOKS], int counts[face::PROFILES], int skip = -1)
{
    for (int p = 0; p < face::PROFILES; ++p) {
        counts[p] = p != skip && C->enrolled[p] && C->lengths[p] == n ? C->looks[p] : 0;
        for (int k = 0; k < counts[p]; ++k) {
            table[p][k] = C->templates[p][k];
        }
    }
}

// ---- camera frames (the capture task) ----------------------------------------------------
void on_frame(const uint8_t *bgr, int size, bool rear, void *)
{
    ++C->frames;
    C->rear = rear;
    std::unique_lock<std::mutex> guard(C->frame_lock, std::try_to_lock);
    if (!guard.owns_lock() || size != FRAME) {
        return;    // a preview being detached: skip this frame
    }
    if (C->want_frame && C->work) {
        memcpy(C->work, bgr, FRAME_BYTES);
        C->want_frame = false;
        xTaskNotifyGive(C->worker);
    }
    if (C->preview) {
        C->preview->fill_from_bgr(bgr, size);
    }
}

void on_lost(void *)
{
    C->lost = true;  // the pump ends the operation (LVGL task)
}

// ---- the worker ------------------------------------------------------------------------------
// The worker's frame buffer: all a look for motion needs.
bool ensure_work()
{
    std::lock_guard<std::mutex> guard(C->frame_lock);
    if (!C->work) {
        C->work = static_cast<uint8_t *>(heap_caps_aligned_alloc(16, FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
    return C->work != nullptr;
}

bool load_models()
{
    if (C->detect && C->feat) {
        return ensure_work();
    }
    // The weights stay where the app image already is (PSRAM, XIP); this is
    // the models' working memory.
    if (heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < MODEL_HEADROOM) {
        ESP_LOGE(TAG, "not enough PSRAM for the models (largest block %u)",
                 unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM)));
        return false;
    }
    if (!ensure_work()) {
        return false;
    }
    const size_t before = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    const int64_t t0 = esp_timer_get_time();
    C->detect = new (std::nothrow) HumanFaceDetect(HumanFaceDetect::MSRMNP_S8_V1, false);
    C->feat = new (std::nothrow) HumanFaceFeat(HumanFaceFeat::MFN_S8_V1, false);
    if (!C->detect || !C->feat) {
        delete C->detect;
        delete C->feat;
        C->detect = nullptr;
        C->feat = nullptr;
        return false;
    }
    const int len = C->feat->get_feat_len();
    if (len <= 0 || len > face::MAX_FEAT) {
        ESP_LOGE(TAG, "unexpected embedding length %d", len);
        C->model_failed = true;  // a build problem, not a passing shortage: face ID stays off
        return false;
    }
    C->feat_len = len;
    C->model_bytes = uint32_t(before - heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    ESP_LOGI(TAG, "models ready in %d ms: %u bytes of PSRAM, %d-value embeddings",
             int((esp_timer_get_time() - t0) / 1000), unsigned(C->model_bytes.load()), len);
    return true;
}

void unload_models()
{
    const bool had = C->detect != nullptr;
    delete C->detect;
    delete C->feat;
    C->detect = nullptr;
    C->feat = nullptr;
    std::lock_guard<std::mutex> guard(C->frame_lock);
    C->want_frame = false;
    heap_caps_free(C->work);
    C->work = nullptr;
    ESP_LOGI(TAG, "%s while idle", had ? "models unloaded" : "frame buffer freed");
}

uint32_t average(std::atomic<uint32_t> &avg, int64_t sample)
{
    const uint32_t v = avg ? uint32_t((avg * 7 + uint32_t(sample)) / 8) : uint32_t(sample);
    avg = v;
    return v;
}

// One operation's progress, on the worker's stack (small: the big buffers are in Core).
struct Run {
    uint32_t gen = 0;
    Op op = Op::None;
    uint8_t profile = 0;
    int64_t deadline_us = 0;
    face::Tuning tuning;
    face::Agreement agreement;
    face::Liveness liveness;
    int frames = 0, measured = 0;
    bool saw_face = false, last_many = false;
    float best = -1;
    // An enrollment's: the pose being taken (0 straight, 1 a side, 2 the other), the first side's sign,
    // and when the current side was asked for
    int pose = 0, side = 0;
    int64_t pose_started_us = 0;
    // A sign-in's: frames in a row without a face, the profile the movement is
    // measured for, and whether frames ever agreed on a profile
    int lost = 0, live_profile = -1, matched_frames = 0;  // frames that passed threshold and margin
    bool agreed_once = false;
    // Which of the matched profile's templates came out best: bit 0 a straight
    // one, bit 1 a side one (both: the head turned, as a photo can't)
    uint8_t poses_seen = 0;
    // A look's
    uint8_t what = 0;
    uint32_t duration_ms = 0;
    bool started = false;  // its first frame came (the deadline runs from it)
    float motion = 0;
    int faces = 0, matched = -1;
    float match_similarity = 0;
    bool stranger = false;
    face::Thumb prev;
};

void post(const Run &run, face_id_result_t result, int profile, float similarity)
{
    std::lock_guard<std::mutex> guard(C->lock);
    if (C->request.gen != run.gen) {
        return;    // cancelled meanwhile
    }
    Outcome &o = C->outcome;
    o.gen = run.gen;
    o.result = result;
    o.profile = profile;
    o.similarity = similarity;
    o.best = run.best;
    o.spread = run.liveness.spread();
    o.frames = run.frames;
    o.motion = run.motion;
    o.faces = run.faces;
    o.stranger = run.stranger;
    o.poses = run.op == Op::Enroll ? std::min(run.pose, face::POSES) : 0;
    o.poses_seen = run.poses_seen;
    o.measured = run.measured;
    o.matched = run.matched_frames;
}

// What a run that ran out of time found most.
face_id_result_t timed_out(const Run &run)
{
    if (run.op == Op::Look) {
        return run.frames ? FACE_ID_OK : FACE_ID_TIMEOUT;  // it looked for its time (or the camera never sent)
    }
    if (run.op == Op::Enroll && run.pose > 0) {
        return FACE_ID_OK;  // the straight pose (and maybe a side) is in: kept
    }
    if (run.op == Op::Identify && (run.agreed_once || run.agreement.count() >= run.tuning.agree)) {
        return FACE_ID_TIMEOUT;    // matched, never moved (enough)
    }
    if (run.measured) {
        return run.op == Op::Identify ? FACE_ID_NO_MATCH : FACE_ID_TIMEOUT;
    }
    return run.last_many ? FACE_ID_MANY_FACES : run.saw_face ? FACE_ID_TIMEOUT : FACE_ID_NO_FACE;
}

// One frame of a look; true when it has seen enough (outcome posted).
bool process_look(Run &run)
{
    const int64_t now_us = esp_timer_get_time();
    if (!run.started) {
        run.started = true;  // the camera is up: the look's time starts now
        run.deadline_us = now_us + int64_t(run.duration_ms) * 1000;
    }
    ++run.frames;
    face::Thumb view;
    face::thumb_from_bgr(C->work, FRAME, view);
    const bool settled = run.frames > LOOK_WARMUP;
    if (settled && view.valid) {
        const bool rear = C->rear;
        if (!run.prev.valid && C->look_ref.valid && C->look_ref_rear == rear && now_us - C->look_ref_us < LOOK_REF_US) {
            run.motion = fmaxf(run.motion, face::motion_level(view, C->look_ref));  // since the last look
        }
        if (run.prev.valid) {
            run.motion = fmaxf(run.motion, face::motion_level(view, run.prev));  // during this one
        }
        run.prev = view;
        C->look_ref = view;
        C->look_ref_us = now_us;
        C->look_ref_rear = rear;
    }
    const bool compared = run.frames > LOOK_WARMUP + 1;
    if (!(run.what & FACE_ID_LOOK_FACES)) {
        if ((settled && run.motion >= FACE_ID_MOTION_DEFAULT) || run.frames >= LOOK_WARMUP + 6) {
            post(run, FACE_ID_OK, -1, 0);
            return true;
        }
        return false;
    }
    dl::image::img_t img = {};
    img.data = C->work;
    img.width = FRAME;
    img.height = FRAME;
    img.pix_type = dl::image::DL_IMAGE_PIX_TYPE_BGR888;
    int64_t t0 = esp_timer_get_time();
    std::list<dl::detect::result_t> &found = C->detect->run(img);
    average(C->detect_us, esp_timer_get_time() - t0);
    run.faces = std::max(run.faces, int(found.size()));
    if (found.empty()) {
        run.agreement.reset();
    } else if (run.what & FACE_ID_LOOK_IDENTIFY) {
        // The nearest face (the widest eyes) that is whole and big enough.
        const dl::detect::result_t *pick = nullptr;
        float widest = 0;
        face::Landmarks marks = {};
        for (const dl::detect::result_t &f : found) {
            if (f.keypoint.size() != 10 || f.box[0] <= 1 || f.box[1] <= 1 || f.box[2] >= FRAME - 2 || f.box[3] >= FRAME - 2) {
                continue;
            }
            const face::Landmarks l = face::landmarks_from(f.keypoint.data());
            const float eyes = face::eye_distance(l);
            if (eyes >= MIN_EYES_IDENTIFY && eyes > widest) {
                widest = eyes, pick = &f, marks = l;
            }
        }
        if (pick) {
            t0 = esp_timer_get_time();
            dl::TensorBase *embedding = C->feat->run(img, pick->keypoint);
            average(C->embed_us, esp_timer_get_time() - t0);
            const int n = C->feat_len;
            if (embedding && embedding->get_size() == n) {
                memcpy(C->query, embedding->data, sizeof(float) * size_t(n));
                ++run.measured;
                face::Match m;
                {
                    std::lock_guard<std::mutex> guard(C->lock);
                    const float *table[face::PROFILES][face::LOOKS] = {};
                    int counts[face::PROFILES] = {};
                    looks_table(n, table, counts);
                    m = face::best_match_looks(C->query, n, table, counts, run.tuning);
                }
                run.best = fmaxf(run.best, m.best);
                // Watching asks less than signing in: one frame fewer must agree.
                if (run.agreement.push(m.profile, m.best, std::max(1, run.tuning.agree - 1))) {
                    run.matched = run.agreement.profile();
                    run.match_similarity = run.agreement.mean_similarity();
                    run.stranger = false;
                    post(run, FACE_ID_OK, run.matched, run.match_similarity);
                    return true;
                }
                if (m.profile < 0 && run.measured >= 2 && run.agreement.count() == 0) {
                    run.stranger = true;  // measured twice, nobody it knows (still looking for a match)
                }
            }
        }
    } else if (compared) {
        post(run, FACE_ID_OK, -1, 0);  // faces seen, motion measured: enough
        return true;
    }
    return false;
}

// One frame of an operation; true when it is finished (outcome posted).
bool process(Run &run)
{
    if (run.op == Op::Look) {
        return process_look(run);
    }
    dl::image::img_t img = {};
    img.data = C->work;
    img.width = FRAME;
    img.height = FRAME;
    img.pix_type = dl::image::DL_IMAGE_PIX_TYPE_BGR888;  // the PPA's RGB888 byte order
    ++run.frames;
    int64_t t0 = esp_timer_get_time();
    std::list<dl::detect::result_t> &faces = C->detect->run(img);
    average(C->detect_us, esp_timer_get_time() - t0);
    if (run.op == Op::Enroll && run.pose > 0 && run.pose_started_us &&
            esp_timer_get_time() - run.pose_started_us > SIDE_WAIT_US) {
        // This side won't come (turned too far for the detector, or not at
        // all): the set ends with the poses taken, the straight one at least.
        post(run, FACE_ID_OK, run.profile, 1.0f);
        return true;
    }
    if (faces.empty()) {
        if (++run.lost >= LOST_RESET_FRAMES) {  // gone, not a frame missed while turning
            run.agreement.reset();
            run.liveness.reset();
            run.live_profile = -1;
        }
        run.last_many = false;
        // Turning for a side and the face is gone: turned too far, most likely.
        worker_status(run.gen, run.op == Op::Enroll && run.pose > 0 ? Status::TooFar : C->rear ? Status::Rear : Status::Look);
        return false;
    }
    run.saw_face = true;
    run.lost = 0;
    run.last_many = faces.size() > 1;
    if (run.last_many) {
        run.agreement.reset();
        run.liveness.reset();
        worker_status(run.gen, Status::OneFace);
        return false;
    }
    const dl::detect::result_t &face = faces.front();
    if (face.keypoint.size() != 10) {
        return false;
    }
    const face::Landmarks marks = face::landmarks_from(face.keypoint.data());
    const bool inside = face.box[0] > 1 && face.box[1] > 1 && face.box[2] < FRAME - 2 && face.box[3] < FRAME - 2;
    const float eyes = face::eye_distance(marks);
    if (!inside) {
        worker_status(run.gen, Status::Centre);
        return false;
    }
    if (eyes < (run.op == Op::Enroll ? (run.pose > 0 ? MIN_EYES_SIDE : MIN_EYES_ENROLL) : MIN_EYES_IDENTIFY)) {
        worker_status(run.gen, Status::Closer);
        return false;
    }
    const face::NosePose pose = face::nose_pose(marks);
    if (run.op == Op::Enroll) {
        // The set's poses in turn: straight, a little to one side, then the other.
        const float turn = pose.valid ? pose.a - FRONTAL_A : 0.0f;
        const bool level = pose.valid && fabsf(pose.b - FRONTAL_B) <= FRONTAL_B_TOL;
        const bool side = fabsf(turn) >= SIDE_MIN && fabsf(turn) <= SIDE_MAX;
        const bool fits = level && (run.pose == 0 ? fabsf(turn) <= STRAIGHT_TOL
                                    : run.pose == 1 ? side && (run.side == 0 || (turn > 0) == (run.side > 0))
                                    : side && (turn > 0) != (run.side > 0));
        if (!fits) {
            const bool too_far = run.pose > 0 && fabsf(turn) > SIDE_MAX;
            worker_status(run.gen, run.pose == 0 ? Status::Look : too_far ? Status::TooFar
                          : run.pose == 1 ? Status::TurnSide : Status::TurnOther);
            return false;
        }
        if (run.pose == 1 && C->enrollment.count() == 0) {
            run.side = turn > 0 ? 1 : -1;  // the side chosen: the last pose is the other one
        }
    }
    worker_status(run.gen, Status::Hold);
    t0 = esp_timer_get_time();
    dl::TensorBase *embedding = C->feat->run(img, face.keypoint);
    average(C->embed_us, esp_timer_get_time() - t0);
    const int n = C->feat_len;
    if (!embedding || embedding->get_size() != n) {
        return false;
    }
    memcpy(C->query, embedding->data, sizeof(float) * size_t(n));
    ++run.measured;

    if (run.op == Op::Enroll) {
        C->enrollment.add(C->query);
        if (C->enrollment.count() < SAMPLES_PER_POSE) {
            return false;
        }
        bool done, same = true;
        {
            std::lock_guard<std::mutex> guard(C->lock);
            float *out = C->new_templates[run.pose];
            done = C->enrollment.finish(out, SAMPLES_PER_POSE, ENROLL_COSINE);
            if (done && run.pose > 0) {
                same = face::dot(out, C->new_templates[0], n) >= POSE_SAME_COSINE;  // still the same face
            }
        }
        if (!done) {
            return false;  // outliers dropped: more samples of this pose
        }
        if (!same) {
            C->enrollment.reset(n);  // someone else came into view: this pose again
            return false;
        }
        if (++run.pose < face::POSES) {
            C->enrollment.reset(n);
            run.pose_started_us = esp_timer_get_time();
            worker_status(run.gen, run.pose == 1 ? Status::TurnSide : Status::TurnOther);
            return false;
        }
        {
            // Someone already enrolled under another profile? Allowed, but
            // identify then needs the margin between the two.
            std::lock_guard<std::mutex> guard(C->lock);
            const float *table[face::PROFILES][face::LOOKS] = {};
            int counts[face::PROFILES] = {};
            looks_table(n, table, counts, run.profile);
            const face::Match m = face::best_match_looks(C->new_templates[0], n, table, counts, C->tuning);
            run.best = m.best;
            if (m.best >= C->tuning.threshold) {
                ESP_LOGW(TAG, "profile %d's face is close to profile %d's (%.2f)", run.profile, m.best_profile, double(m.best));
            }
        }
        post(run, FACE_ID_OK, run.profile, 1.0f);
        return true;
    }

    face::Match m;
    {
        std::lock_guard<std::mutex> guard(C->lock);
        const float *table[face::PROFILES][face::LOOKS] = {};
        int counts[face::PROFILES] = {};
        looks_table(n, table, counts);
        m = face::best_match_looks(C->query, n, table, counts, run.tuning);
    }
    run.best = fmaxf(run.best, m.best);
    if (m.profile >= 0) {
        ++run.matched_frames;
    }
    // A strong single frame decides by itself; otherwise frames must agree.
    const bool agreed = run.agreement.push(m.profile, m.best, run.tuning.agree) ||
                        (m.profile >= 0 && m.best >= face::STRONG_MATCH && m.profile == run.agreement.profile());
    run.agreed_once = run.agreed_once || agreed;
    // The movement belongs to the profile matched: it starts over only for
    // another profile (or once the face is gone), not when a frame misses.
    // Every frame of the tracked face counts, matched or not: the far end of a
    // turn matches least well and moves most.
    if (m.profile >= 0 && m.profile != run.live_profile) {
        run.liveness.reset();
        run.live_profile = m.profile;
        run.poses_seen = 0;
    }
    if (run.live_profile >= 0) {
        run.liveness.push(marks);
    }
    if (m.profile >= 0 && m.profile == run.live_profile && m.best_look >= 0) {
        int set_size;
        {
            std::lock_guard<std::mutex> guard(C->lock);
            set_size = C->looks[m.profile];
        }
        if (set_size >= face::POSES) {  // a set of poses (a single old template can't tell)
            run.poses_seen |= (m.best_look % face::POSES) == 0 ? 1 : 2;
        }
    }
    ESP_LOGD(TAG, "best %d %.3f second %.3f, run %d x%d, spread %.3f", m.best_profile, double(m.best),
             double(m.second), run.agreement.profile(), run.agreement.count(), double(run.liveness.spread()));
    if (agreed) {
        const bool turned = run.poses_seen == 3 && run.liveness.passed(face::LIVE_SPREAD_POSES);
        if (!run.tuning.liveness || run.liveness.passed(run.tuning.live_spread) || turned) {
            post(run, FACE_ID_OK, run.agreement.profile(), run.agreement.mean_similarity());
            return true;
        }
        worker_status(run.gen, Status::Turn);
    }
    return false;
}

void worker_task(void *)
{
    Run run;
    bool waiting = false;
    int64_t idle_since = esp_timer_get_time();
    for (;;) {
        const bool loaded = C->detect != nullptr || C->work != nullptr;  // both only change here
        const TickType_t wait = run.op != Op::None ? pdMS_TO_TICKS(100) : loaded ? pdMS_TO_TICKS(5000) : portMAX_DELAY;
        ulTaskNotifyTake(pdTRUE, wait);
        Request r;
        {
            std::lock_guard<std::mutex> guard(C->lock);
            r = C->request;
        }
        const int64_t now = esp_timer_get_time();
        if (r.gen != run.gen) {  // a new operation, or the last one cancelled
            run = Run();
            run.gen = r.gen;
            run.op = r.op;
            run.profile = r.profile;
            run.what = r.what;
            run.duration_ms = r.timeout_ms;
            {
                std::lock_guard<std::mutex> guard(C->lock);
                run.tuning = C->tuning;
            }
            waiting = false;
            if (run.op != Op::None) {
                const bool motion_only = run.op == Op::Look && !(run.what & FACE_ID_LOOK_FACES);
                if (!(motion_only ? ensure_work() : load_models())) {
                    post(run, FACE_ID_ERROR, -1, 0);
                    run.op = Op::None;
                } else {
                    // A look's own time starts at its first frame (process_look).
                    run.deadline_us = now + int64_t(run.op == Op::Look ? LOOK_START_MS : r.timeout_ms) * 1000;
                    C->enrollment.reset(C->feat_len);
                    C->want_frame = true;
                    waiting = true;
                }
            }
            idle_since = now;
        }
        if (run.op == Op::None) {
            C->want_frame = false;
            if (loaded && now - idle_since > IDLE_UNLOAD_US) {
                unload_models();
            }
            continue;
        }
        if (now >= run.deadline_us) {
            post(run, timed_out(run), -1, 0);
            run.op = Op::None;
            idle_since = now;
            continue;
        }
        if (!waiting || C->want_frame) {
            continue;    // no frame yet
        }
        const bool finished = process(run);
        if (finished) {
            run.op = Op::None;
            idle_since = esp_timer_get_time();
            continue;
        }
        // Let the idle task and anything at priority 0-1 breathe between
        // inferences (each is ~180 ms of one core).
        vTaskDelay(pdMS_TO_TICKS(10));
        C->want_frame = true;
    }
}

// ---- the pump (LVGL task) -------------------------------------------------------------------
void pump_tick(lv_timer_t *);

void ensure_pump()
{
    if (!C->pump) {
        C->pump = lv_timer_create(pump_tick, 66, nullptr);
    }
}

Status final_status(Op kind, face_id_result_t r)
{
    switch (r) {
    case FACE_ID_OK: return kind == Op::Enroll ? Status::Saved : Status::Recognised;
    case FACE_ID_BUSY: return Status::Busy;
    case FACE_ID_NO_CAMERA: return Status::NoCamera;
    case FACE_ID_ERROR: return Status::Error;
    case FACE_ID_CANCELLED: return Status::Idle;
    default: return kind == Op::Identify ? Status::NotRecognised : kind == Op::Look ? Status::Idle : Status::Look;
    }
}

// Ends the operation and calls its done (LVGL task). The worker drops it.
void finish(face_id_result_t result, int profile, float similarity, const Outcome *o)
{
    if (!C->op.active) {
        return;
    }
    const Op kind = C->op.kind;
    const uint8_t enroll_profile = C->op.profile;
    const bool enroll_more = C->op.what & 1;
    const int64_t started_us = C->op.started_us;
    auto *enroll_done = C->op.enroll_done;
    auto *identify_done = C->op.identify_done;
    auto *look_done = C->op.look_done;
    void *user = C->op.user;
    C->op = {};
    {
        std::lock_guard<std::mutex> guard(C->lock);
        C->request = Request();
        C->request.gen = C->next_gen++;
        C->outcome.gen = 0;
    }
    xTaskNotifyGive(C->worker);
    if (result == FACE_ID_OK && profile >= 0 && (kind == Op::Identify || kind == Op::Enroll)) {
        camera_app_facing_person();  // a known face at the screen: the camera faces the person
    }
    if (kind == Op::Enroll && result == FACE_ID_OK) {
        // The worker writes the set only during an enrollment, and none runs now.
        // A set that ended early is padded from its last pose, so sets keep
        // their places (another look always follows the first set's three).
        const int poses = o && o->poses > 0 ? o->poses : face::POSES;
        {
            std::lock_guard<std::mutex> guard(C->lock);
            for (int k = poses; k < face::POSES; ++k) {
                memcpy(C->new_templates[k], C->new_templates[poses - 1], sizeof(C->new_templates[k]));
            }
        }
        ESP_LOGI(TAG, "enroll: %d of %d poses taken", poses, face::POSES);
        if (!store_set(enroll_profile, face::POSES, C->feat_len, enroll_more)) {
            ESP_LOGE(TAG, "profile %d: the templates could not be saved", enroll_profile);
            result = FACE_ID_ERROR;
        }
    }
    const int64_t now = esp_timer_get_time();
    if (kind == Op::Look) {
        face_id_look_t l = {};
        l.result = result;
        l.profile = -1;
        if (o && result == FACE_ID_OK) {
            l.motion = o->motion;
            l.faces = uint8_t(std::min(o->faces, 255));
            l.profile = int8_t(profile);
            l.stranger = o->stranger;
            l.similarity = profile >= 0 ? similarity : fmaxf(o->best, 0.0f);
            l.frames = uint16_t(o->frames);
        }
        l.ms = uint16_t(std::min<int64_t>((now - started_us) / 1000, 65535));
        C->last_look = l;
        C->looked = true;
        set_status(Status::Idle);
        ESP_LOGD(TAG, "look: %s, motion %.3f, %d faces, profile %d", result_name(result), double(l.motion), l.faces, l.profile);
        if (look_done) {
            look_done(&l, user);
        }
        return;
    }
    C->last.op = kind;
    C->last.result = result;
    C->last.profile = result == FACE_ID_OK ? (kind == Op::Enroll ? enroll_profile : profile) : -1;
    C->last.similarity = result == FACE_ID_OK ? similarity : 0;
    C->last.best = o ? o->best : -1;
    C->last.spread = o ? o->spread : 0;
    C->last.frames = o ? o->frames : 0;
    C->last.ms = uint32_t((now - started_us) / 1000);
    set_status(final_status(kind, result));
    C->final_until_us = now + FINAL_STATUS_US;
    // Similarities and movement only (never face data): why a sign-in failed shows in the log.
    const uint8_t seen = o ? o->poses_seen : 0;
    ESP_LOGI(TAG, "%s: %s%s (best %.2f, %d of %d measured frames matched, movement %.2f, poses %s, %d frames, %u ms)",
             kind == Op::Enroll ? "enroll" : "identify", result_name(result),
             result == FACE_ID_OK && kind == Op::Identify ? ", a profile matched" : "", double(C->last.best),
             o ? o->matched : 0, o ? o->measured : 0, double(C->last.spread),
             seen == 3 ? "straight+side" : seen == 2 ? "side" : seen == 1 ? "straight" : "-", C->last.frames,
             unsigned(C->last.ms));
    if (kind == Op::Enroll && enroll_done) {
        enroll_done(result, user);
    } else if (kind == Op::Identify && identify_done) {
        face_id_match_t m = {};
        m.result = result;
        m.profile = result == FACE_ID_OK ? uint8_t(profile) : 0xFF;
        m.similarity = result == FACE_ID_OK ? similarity : (o ? fmaxf(o->best, 0.0f) : 0.0f);
        identify_done(m, user);
    }
}

void try_borrow(int64_t now)
{
    camera_borrow_t b = {};
    b.size = FRAME;
    b.frame = on_frame;
    b.lost = on_lost;
    camera_borrow_result_t r = camera_app_borrow(&b);
    if (r == CAMERA_BORROW_NOT_STARTED && C->camera_ready) {
        C->camera_ready();  // builds the Camera's screen and its buffers once
        r = camera_app_borrow(&b);
    }
    if (r == CAMERA_BORROW_OK) {
        C->borrowed = true;
        C->borrowed_at_us = now;
        C->frames = 0;
        C->lost = false;
        if (now >= C->final_until_us || C->op.active) {
            set_status(Status::Starting);
        }
        return;
    }
    C->borrow_retry_us = now + BUSY_RETRY_US;
    const face_id_result_t why = r == CAMERA_BORROW_BUSY ? FACE_ID_BUSY : FACE_ID_ERROR;
    set_status(final_status(Op::None, why));
    if (C->op.active && !C->op.has_pending) {
        C->op.pending = why;
        C->op.has_pending = true;  // done waits for the next tick: never inside the start call
    }
}

void pump_tick(lv_timer_t *)
{
    const int64_t now = esp_timer_get_time();
    if (C->lost.exchange(false) && C->borrowed) {
        C->borrowed = false;
        C->borrow_retry_us = now + BUSY_RETRY_US;
        if (C->op.active) {
            finish(FACE_ID_BUSY, -1, 0, nullptr);
        }
        set_status(Status::Busy);
        C->final_until_us = now + FINAL_STATUS_US;
    }
    if (C->op.active && C->op.has_pending) {
        finish(C->op.pending, -1, 0, nullptr);
    }
    const bool want = C->op.active || (C->preview && C->preview_visible);
    if (want && !C->borrowed && now >= C->borrow_retry_us) {
        try_borrow(now);
    } else if (!want && C->borrowed) {
        camera_app_borrow_end();
        C->borrowed = false;
    }
    if (C->borrowed) {
        const bool silent = C->frames == 0 && now - C->borrowed_at_us > NO_FRAMES_US;
        if (silent && camera_app_present() == 0) {
            // Nothing came and the camera app found no module: let it rest
            // and look again later.
            camera_app_borrow_end();
            C->borrowed = false;
            C->borrow_retry_us = now + NO_CAMERA_RETRY_US;
            if (C->op.active) {
                finish(FACE_ID_NO_CAMERA, -1, 0, nullptr);
            }
            set_status(Status::NoCamera);
            C->final_until_us = now + FINAL_STATUS_US;
        } else if (!C->op.active && C->frames > 0 && now >= C->final_until_us) {
            set_status(Status::Idle);  // the preview alone
        }
    }
    if (C->op.active) {
        Outcome o;
        {
            std::lock_guard<std::mutex> guard(C->lock);
            o = C->outcome;
            if (o.gen == C->op.gen) {
                C->outcome.gen = 0;
            }
        }
        if (o.gen && o.gen == C->op.gen) {
            finish(o.result, o.profile, o.similarity, &o);
        } else if (C->borrowed && C->frames > 0 && current_status() == Status::Starting) {
            set_status(Status::Look);
        }
    }
    if (!C->op.active && !C->preview && !C->borrowed) {
        lv_timer_delete(C->pump);
        C->pump = nullptr;
    }
}

bool start(Op kind, uint8_t profile, uint32_t timeout_ms, uint8_t what = 0)
{
    const int64_t now = esp_timer_get_time();
    C->op.active = true;
    C->op.has_pending = false;
    C->op.kind = kind;
    C->op.profile = profile;
    C->op.started_us = now;
    C->op.what = what;
    C->op.gen = C->next_gen++;
    bool any = false;
    {
        std::lock_guard<std::mutex> guard(C->lock);
        C->request.gen = C->op.gen;
        C->request.op = kind;
        C->request.profile = profile;
        C->request.timeout_ms = timeout_ms;
        C->request.what = what;
        C->outcome.gen = 0;
        for (bool e : C->enrolled) {
            any = any || e;
        }
    }
    C->final_until_us = 0;
    if (kind != Op::Look) {
        set_status(C->borrowed && C->frames > 0 ? Status::Look : Status::Starting);
    }
    ensure_pump();
    if (kind == Op::Identify && !any) {
        C->op.pending = FACE_ID_NO_MATCH;  // nobody to match
        C->op.has_pending = true;
    } else if (!C->borrowed) {
        try_borrow(now);
    }
    xTaskNotifyGive(C->worker);
    return true;
}

bool can_start()
{
    return C && !C->op.active && !C->model_failed;
}

// An enrollment or a sign-in comes first: a look that is watching for a
// shortcut gives way (its done hears FACE_ID_CANCELLED).
void yield_look()
{
    if (C && C->op.active && C->op.kind == Op::Look) {
        finish(FACE_ID_CANCELLED, -1, 0, nullptr);
    }
}

// ---- RPC 54 · 62 (ESP-Iris task) -------------------------------------------------------------
// The payload after iris_ext's sub-command byte: 00 (or nothing) status; 01 p enroll; 02 [u32 ms] identify; 03 cancel;
// 04 p forget; 05 tuning (u16 threshold, u16 margin in thousandths, u8 agree,
// u8 liveness, u16 spread in thousandths); 06 look (u16 ms, u8 FACE_ID_LOOK_* bits). The reply is the status as JSON,
// before the change; only results, similarities and timings, never face data.
size_t status_json(char *out, size_t cap)
{
    face::Tuning t;
    char enrolled[64] = "";
    {
        std::lock_guard<std::mutex> guard(C->lock);
        t = C->tuning;
        size_t n = 0;
        for (int p = 0; p < face::PROFILES; ++p) {
            if (C->enrolled[p]) {
                n += size_t(snprintf(enrolled + n, sizeof(enrolled) - n, "%s%d", n ? "," : "", p));
            }
        }
    }
    const Last &l = C->last;
    static const char *const OPS[] = {"idle", "enroll", "identify", "look"};
    const int len = snprintf(
                        out, cap,
                        "{\"available\":%s,\"camera\":%d,\"borrowed\":%s,\"frames\":%" PRIu32 ",\"model\":%s,\"embedding\":%d,"
                        "\"model_kb\":%" PRIu32 ",\"op\":\"%s\",\"status\":\"%s\",\"enrolled\":[%s],"
                        "\"tuning\":{\"threshold\":%.3f,\"margin\":%.3f,\"agree\":%d,\"liveness\":%s,\"spread\":%.3f},"
                        "\"ms\":{\"detect\":%.1f,\"embed\":%.1f},"
                        "\"last\":{\"op\":\"%s\",\"result\":\"%s\",\"profile\":%d,\"similarity\":%.3f,\"best\":%.3f,"
                        "\"spread\":%.3f,\"frames\":%d,\"ms\":%" PRIu32 "},"
                        "\"look\":{\"result\":\"%s\",\"motion\":%.3f,\"faces\":%d,\"profile\":%d,\"stranger\":%s,"
                        "\"similarity\":%.3f,\"frames\":%d,\"ms\":%d}}",
                        face_id_available() ? "true" : "false", camera_app_present(), C->borrowed ? "true" : "false",
                        C->frames.load(), C->detect ? "true" : "false", C->feat_len.load(), C->model_bytes.load() / 1024,
                        OPS[int(C->op.active ? C->op.kind : Op::None)], face_core::status_text(current_status()), enrolled,
                        double(t.threshold), double(t.margin), t.agree, t.liveness ? "true" : "false", double(t.live_spread),
                        C->detect_us.load() / 1000.0, C->embed_us.load() / 1000.0, OPS[int(l.op)],
                        l.op == Op::None ? "none" : result_name(l.result), l.profile, double(l.similarity), double(l.best),
                        double(l.spread), l.frames, l.ms, C->looked ? result_name(C->last_look.result) : "none",
                        double(C->last_look.motion), C->last_look.faces, C->last_look.profile,
                        C->last_look.stranger ? "true" : "false", double(C->last_look.similarity), C->last_look.frames,
                        C->last_look.ms);
    return len < 0 ? 0 : size_t(len) < cap ? size_t(len) : cap - 1;
}

struct RpcCall {
    uint8_t op;
    uint8_t data[8];
    size_t size;
};

void rpc_identify_done(face_id_match_t, void *) {}
void rpc_look_done(const face_id_look_t *, void *) {}
void rpc_enroll_done(face_id_result_t, void *) {}

void rpc_apply(void *arg)
{
    RpcCall *c = static_cast<RpcCall *>(arg);
    uint32_t ms = 0;
    switch (c->op) {
    case 1:
        face_id_enroll_start(c->data[0], rpc_enroll_done, nullptr);
        break;
    case 2:
        if (c->size >= 4) {
            memcpy(&ms, c->data, 4);
        }
        face_id_identify_start(ms, rpc_identify_done, nullptr);
        break;
    case 3:
        face_id_cancel();
        break;
    case 4:
        face_id_forget(c->data[0]);
        break;
    case 6: {
        uint16_t look_ms = 1500;
        if (c->size >= 2) {
            memcpy(&look_ms, c->data, 2);
        }
        face_id_look_start(look_ms, c->size >= 3 ? c->data[2] : 0, rpc_look_done, nullptr);
        break;
    }
    case 5: {
        uint16_t thr, margin, spread;
        memcpy(&thr, c->data, 2);
        memcpy(&margin, c->data + 2, 2);
        memcpy(&spread, c->data + 6, 2);
        face::Tuning t;
        t.threshold = thr / 1000.0f;
        t.margin = margin / 1000.0f;
        t.agree = c->data[4];
        t.liveness = c->data[5] != 0;
        t.live_spread = spread / 1000.0f;
        if (face::tuning_valid(t)) {
            {
                std::lock_guard<std::mutex> guard(C->lock);
                C->tuning = t;
            }
            save_tuning();
        }
        break;
    }
    default:
        break;
    }
    delete c;
}

esp_err_t rpc(const esp_iris_rpc_request_t *request, uint8_t *out, size_t cap, size_t *size, void *)
{
    *size = 0;
    const uint8_t op = request->payload_size ? request->payload[0] : 0;
    const size_t args = request->payload_size ? request->payload_size - 1 : 0;
    const bool needs_profile = op == 1 || op == 4;
    if (op > 6 || (needs_profile && (args < 1 || request->payload[1] >= face::PROFILES)) || (op == 5 && args < 8)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!bsp_display_lock(1000)) {
        return ESP_ERR_TIMEOUT;
    }
    *size = status_json(reinterpret_cast<char *>(out), cap);
    if (op) {
        auto *c = new (std::nothrow) RpcCall{op, {}, args < 8 ? args : 8};
        if (c) {
            memcpy(c->data, request->payload + 1, c->size);
            lv_async_call(rpc_apply, c);
        }
    }
    bsp_display_unlock();
    return ESP_OK;
}
}  // namespace

// ---- the preview's side (face_id_core.h), LVGL task ----------------------------------------
namespace face_core {
void attach_preview(PreviewFrames *frames)
{
    if (!C) {
        return;
    }
    {
        std::lock_guard<std::mutex> guard(C->frame_lock);
        C->preview = frames;
    }
    C->preview_visible = true;
    ensure_pump();
}

void detach_preview(PreviewFrames *frames)
{
    if (!C) {
        return;
    }
    std::lock_guard<std::mutex> guard(C->frame_lock);  // waits for a frame being written into it
    if (C->preview == frames) {
        C->preview = nullptr;
        C->preview_visible = false;
    }
}

void preview_visible(bool visible)
{
    if (C) {
        C->preview_visible = visible;
    }
}

Status status()
{
    return C ? current_status() : Status::Error;
}
}  // namespace face_core

// ---- the API (LVGL task, or with its lock held) ----------------------------------------------
extern "C" void face_id_init(void (*camera_ready)(void))
{
    if (C) {
        return;
    }
    C = new (std::nothrow) Core;  // ~60 KB: PSRAM (malloc prefers it here)
    if (!C) {
        ESP_LOGE(TAG, "no memory");
        return;
    }
    C->camera_ready = camera_ready;
    load_nvs();
    if (xTaskCreatePinnedToCoreWithCaps(worker_task, "face_id", 16 * 1024, nullptr, 1, &C->worker, 1,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(TAG, "worker: no memory");
        C->model_failed = true;
        return;
    }
    // A sub-command of RPC 54: ESP-Iris's own table (32 handlers) is full.
    const esp_err_t err = iris_ext_register(RPC_FACE, rpc, nullptr);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "RPC 54 · %u not registered: %s", unsigned(RPC_FACE), esp_err_to_name(err));
    }
}

extern "C" bool face_id_available(void)
{
    // Before the camera has ever been opened its presence is unknown: say yes,
    // and an operation ends with FACE_ID_NO_CAMERA if there is none.
    return C && C->worker && !C->model_failed && camera_app_present() != 0;
}

extern "C" bool face_id_enroll_start(uint8_t profile, void (*done)(face_id_result_t, void *user), void *user)
{
    yield_look();
    if (!can_start() || profile >= face::PROFILES || !done) {
        return false;
    }
    C->op.enroll_done = done;
    C->op.identify_done = nullptr;
    C->op.look_done = nullptr;
    C->op.user = user;
    return start(Op::Enroll, profile, ENROLL_TIMEOUT_MS);
}

extern "C" bool face_id_enroll_more(uint8_t profile, void (*done)(face_id_result_t, void *user), void *user)
{
    yield_look();
    if (!can_start() || profile >= face::PROFILES || !done || !face_id_enrolled(profile)) {
        return false;
    }
    C->op.enroll_done = done;
    C->op.identify_done = nullptr;
    C->op.look_done = nullptr;
    C->op.user = user;
    return start(Op::Enroll, profile, ENROLL_TIMEOUT_MS, 1);
}

extern "C" int face_id_looks(uint8_t profile)
{
    if (!C || profile >= face::PROFILES) {
        return 0;
    }
    std::lock_guard<std::mutex> guard(C->lock);
    return C->looks[profile];
}

extern "C" bool face_id_identify_start(uint32_t timeout_ms, void (*done)(face_id_match_t, void *user), void *user)
{
    yield_look();
    if (!can_start() || !done) {
        return false;
    }
    if (!timeout_ms) {
        timeout_ms = IDENTIFY_DEFAULT_MS;
    }
    timeout_ms = timeout_ms < 1000 ? 1000 : timeout_ms > IDENTIFY_MAX_MS ? IDENTIFY_MAX_MS : timeout_ms;
    C->op.enroll_done = nullptr;
    C->op.identify_done = done;
    C->op.look_done = nullptr;
    C->op.user = user;
    return start(Op::Identify, 0, timeout_ms);
}

extern "C" bool face_id_look_start(uint32_t duration_ms, unsigned what, void (*done)(const face_id_look_t *, void *),
                                   void *user)
{
    if (!can_start() || !done) {
        return false;
    }
    if (what & FACE_ID_LOOK_IDENTIFY) {
        what |= FACE_ID_LOOK_FACES;
    }
    duration_ms = std::clamp(duration_ms, LOOK_MIN_MS, LOOK_MAX_MS);
    C->op.enroll_done = nullptr;
    C->op.identify_done = nullptr;
    C->op.look_done = done;
    C->op.user = user;
    return start(Op::Look, 0, duration_ms, uint8_t(what & 3));
}

extern "C" void face_id_look_cancel(void)
{
    yield_look();
}

extern "C" void face_id_cancel(void)
{
    if (C && C->op.active) {
        finish(FACE_ID_CANCELLED, -1, 0, nullptr);
    }
}

extern "C" bool face_id_enrolled(uint8_t profile)
{
    if (!C || profile >= face::PROFILES) {
        return false;
    }
    std::lock_guard<std::mutex> guard(C->lock);
    return C->enrolled[profile];
}

extern "C" void face_id_forget(uint8_t profile)
{
    if (C && profile < face::PROFILES) {
        erase_template(profile);
        ESP_LOGI(TAG, "profile %u forgotten", unsigned(profile));
    }
}

extern "C" void face_id_set_liveness(bool on)
{
    if (!C) {
        return;
    }
    {
        std::lock_guard<std::mutex> guard(C->lock);
        if (C->tuning.liveness == on) {
            return;
        }
        C->tuning.liveness = on;
    }
    save_tuning();
}
