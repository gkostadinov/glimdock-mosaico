// SPDX-License-Identifier: Apache-2.0
// Glimdock notification chimes on the Mosaico ES8311 speaker. Same cues,
// envelope and volume curve as the firmware's audio.cpp; 48 kHz to match the
// BSP's I2S clock. Also the shell's reminder chime (glimdock_app_play_reminder).
#include "audio.h"

#include <algorithm>
#include <atomic>
#include <cmath>

#include "bsp/esp_mosaico.h"
#include "esp_codec_dev.h"
#include "glimdock_app.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

namespace {
const char *TAG = "glim_audio";
constexpr int RATE = 48000;
QueueHandle_t queue = nullptr;
esp_codec_dev_handle_t speaker = nullptr;
std::atomic<bool> enabled{true};
std::atomic<uint8_t> volume{DEFAULT_SOUND_VOLUME};
bool ready = false;
// Not one of Glimdock's cues: the reminder chime, through the same queue.
constexpr uint8_t REMINDER = 0x40;
// The Games app's effects: GAME + games_sound_t.
constexpr uint8_t GAME = 0x50, GAME_SOUNDS = 8;
bool is_game(AudioCue cue)
{
    return uint8_t(cue) >= GAME && uint8_t(cue) < GAME + GAME_SOUNDS;
}
// A game's engine (glimdock_app_game_engine): its revs, load, winch whine and
// tyre slip (0..255 each, packed), until when it runs (esp_timer us), and
// whether the worker is humming it or has been asked to.
constexpr uint8_t ENGINE = 0x60;
std::atomic<uint32_t> engine_state{0};
std::atomic<int64_t> engine_until{0};
std::atomic<bool> engine_live{false}, engine_asked{false};
bool engine_running()
{
    return esp_timer_get_time() < engine_until.load();
}

// ---- the Games app's sounds: a game's engine and its effects, mixed ------------------------------
// One mixer, 512 frames (about 10 ms) at a time while the speaker is open:
// the engine's hum (a firing pulse with grit, a winch's whine over it) under
// the effects (short tunes of gliding notes), summed and softly limited so
// nothing wraps; every voice fades in and out, so nothing clicks, and the
// speaker stays open (silent) a moment between sounds rather than popping
// open and shut for each. Integer maths and a sine table: cheap per sample.
struct Note {
    uint16_t f0, f1, ms;  // a glide from f0 to f1 Hz over ms
    uint8_t level;        // % of the effects' level (0: a rest)
    bool noise;
};
constexpr Note FX_PICKUP[] = {{880, 1320, 55, 100, false}, {1760, 1760, 45, 100, false}};  // two bright blips up
constexpr Note FX_HIT[] = {{0, 0, 90, 100, true}, {300, 90, 140, 100, false}};             // a crunch over a falling thud
constexpr Note FX_LEVEL[] = {{523, 523, 70, 100, false}, {659, 659, 70, 100, false}, {784, 784, 70, 100, false}, {1047, 1047, 160, 100, false}};
constexpr Note FX_OVER[] = {{660, 640, 150, 100, false}, {494, 480, 150, 100, false}, {392, 380, 150, 100, false}, {262, 200, 320, 100, false}};
constexpr Note FX_POWER[] = {{260, 1300, 200, 100, false}};  // a rising whoosh
constexpr Note FX_WARN[] = {{440, 440, 80, 50, false}, {440, 440, 50, 0, false}, {440, 440, 80, 50, false}};
constexpr Note FX_START[] = {{523, 523, 60, 100, false}, {784, 784, 60, 100, false}, {1047, 1047, 110, 100, false}};
struct Effect {
    const Note *notes;
    int count;
};
constexpr Note FX_SPLASH[] = {{0, 0, 50, 100, true}, {0, 0, 90, 55, true}, {0, 0, 140, 25, true}};  // a burst of spray, dying away
constexpr Effect EFFECTS[GAME_SOUNDS] = {{FX_PICKUP, 2}, {FX_HIT, 2}, {FX_LEVEL, 4}, {FX_OVER, 4}, {FX_POWER, 1}, {FX_WARN, 3}, {FX_START, 3}, {FX_SPLASH, 3}};

int16_t sine[256];  // one turn (filled at start-up)
struct GameMix {
    const Effect *fx = nullptr;  // the effect playing, its note, how far in, how long
    int note = 0, pending = -1;
    uint32_t done = 0, frames = 0, phase = 0, step = 0, lfsr = 0xACE1u;
    uint32_t e_phase = 0, w_phase = 0, e_lfsr = 0xBEEFu;  // the engine
    int32_t low = 0, revs = 0, whine = 0, gain = 0;       // revs, whine 0..255; gain 0..4096
};
GameMix mix;
// The world's sound bed under a game (wind with its gusts, rain, birds,
// crickets), from noise and the sine table: integer maths, a few operations a
// sample. q packs the levels (wind, rain, birds, crickets: 0..255 each);
// chunk() eases toward them every 512 samples, sample() gives one sample at
// the effects' peak amp (the bed sits well under it).
struct Bed {
    uint32_t rnd = 0x9E3779B9u;
    int32_t lp1 = 0, lp2 = 0, gain = 0;  // gain 0..4096 (fades in and out)
    int32_t wind = 0, rain = 0, birds = 0, crickets = 0, gust = 128, gust_to = 128, gust_wait = 0;
    int chirps = 0, note_len = 0, note_t = 0, gap = 0;
    uint32_t chirp_phase = 0, f0 = 0, f1 = 0, cricket_t = 0, cricket_phase = 0;
    const int16_t *sine = nullptr;  // the mixer's table (one turn, 256 steps)
    uint32_t next()
    {
        rnd ^= rnd << 13, rnd ^= rnd >> 17, rnd ^= rnd << 5;
        return rnd;
    }
    void chunk(uint32_t q, bool on)
    {
        wind += (int32_t(q >> 24) - wind) / 4, rain += (int32_t(q >> 16 & 0xFF) - rain) / 4;
        birds += (int32_t(q >> 8 & 0xFF) - birds) / 4, crickets += (int32_t(q & 0xFF) - crickets) / 4;
        if (--gust_wait <= 0) {  // a gust now and then: the wind rises and falls
            gust_to = 70 + int32_t(next() % 186), gust_wait = 80 + int32_t(next() % 220);
        }
        gust += (gust_to - gust) / 20;
        if (on && !chirps && birds && int32_t(next() % 1000) < birds / 5) {  // a bird: a phrase of 2-5 notes
            chirps = 2 + int(next() % 4), note_t = 0, gap = 0;
            note_len = 1700 + int(next() % 1200);
            f0 = 2600 + next() % 1500, f1 = 2400 + next() % 1900;
        }
        (void)on;
    }
    int32_t sample(int amp, bool on)
    {
        gain += gain < (on ? 4096 : 0) ? 1 : gain > (on ? 4096 : 0) ? -1 : 0;  // about 85 ms in or out
        if (!gain) {
            return 0;
        }
        const int32_t n = int32_t(next() >> 16) - 32768;
        lp1 += (n - lp1) >> 3;    // about 1 kHz
        lp2 += (lp1 - lp2) >> 5;  // about 240 Hz
        int32_t s = 0;
        if (wind) {  // a band of noise, 240 Hz-1 kHz: a whoosh
            s += ((lp1 - lp2) * (amp * wind / 255 * gust / 255) >> 15) * 3 / 8;
        }
        if (rain) {  // what's above 1 kHz: a hiss
            s += ((n - lp1) * (amp * rain / 255) >> 15) / 5;
        }
        if (chirps) {
            if (gap > 0) {
                --gap;
            } else {
                const uint32_t f = f0 + uint32_t((int32_t(f1) - int32_t(f0)) * note_t / note_len);
                chirp_phase += f * 89478u;
                const int32_t edge = std::min(note_t, note_len - note_t), env = std::min<int32_t>(256, edge / 2);
                s += (int32_t(sine[chirp_phase >> 24]) * (amp * birds / 255) >> 15) * env / 256 / 8;
                if (++note_t >= note_len) {
                    note_t = 0, gap = 1200 + int(next() % 2400), --chirps;
                    f0 = f1, f1 = 2400 + next() % 1900;
                }
            }
        }
        if (crickets) {  // trills: three 12 ms pulses of 4.3 kHz every 0.9 s
            cricket_phase += 4300u * 89478u;
            const uint32_t t = cricket_t++ % 43200;
            if (t < 3456 && (t / 576) % 2 == 0) {
                s += (int32_t(sine[cricket_phase >> 24]) * (amp * crickets / 255) >> 15) / 14;
            }
        }
        return s * gain >> 12;
    }
};
Bed bed;
std::atomic<uint32_t> ambient_state{0};  // wind, rain, birds, crickets (0..255 each)
std::atomic<int64_t> ambient_until{0};
bool ambient_running()
{
    return esp_timer_get_time() < ambient_until.load();
}
int16_t mix_pcm[256];  // (static: off the worker's stack)

void start_note()
{
    const Note &n = mix.fx->notes[mix.note];
    mix.done = 0, mix.frames = std::max<uint32_t>(1, RATE * n.ms / 1000);
}
void start_effect(int sound)
{
    if (mix.fx) {  // one at a time: the newest waits for the one playing
        mix.pending = sound;
        return;
    }
    mix.fx = &EFFECTS[sound], mix.note = 0, mix.pending = -1;
    start_note();
}

bool mix_chunk(int amp, bool engine_on, bool bed_on)
{
    bed.chunk(ambient_state.load(), bed_on);
    const uint32_t q = engine_state.load();
    mix.revs += (int32_t(q >> 24) - mix.revs) / 4;  // eased: a jump in revs slides
    mix.whine += (int32_t(q >> 8 & 0xFF) - mix.whine) / 3;
    const int32_t load = int32_t(q >> 16 & 0xFF), slip = int32_t(q & 0xFF);
    // the hum: firing 70-220 Hz, its buzz up to about 2 kHz (what a small speaker carries)
    const uint32_t e_step = uint32_t(70 * 16 + 150 * 16 * mix.revs / 255) * 5592u;  // Hz x16 -> phase per sample (2^32 / 48000 / 16)
    const uint32_t w_step = uint32_t(330 * 16 + 300 * 16 * mix.whine / 255) * 5592u;
    const int32_t e_amp = amp * (450 + 300 * load / 255) / 1000, grit = 1500 + 3500 * load / 255 + 9000 * slip / 255;
    const int32_t target = engine_on ? 4096 : 0;
    for (int chunk = 0; chunk < 4; ++chunk) {
        for (int i = 0; i < 128; ++i) {
            int32_t out = 0;
            if (mix.gain > 0 || target > 0) {
                mix.e_phase += e_step;
                mix.w_phase += w_step;
                int32_t x = mix.e_phase < 0x50000000u ? 26000 : -11800;  // the firing pulse (no DC)
                mix.e_lfsr = (mix.e_lfsr >> 1) ^ (-(mix.e_lfsr & 1u) & 0xB400u);
                x += (mix.e_lfsr & 1) ? grit : -grit;
                mix.low += (x - mix.low) >> 2;
                const int32_t saw = int32_t(mix.w_phase >> 16) - 32768, tri = 2 * (saw < 0 ? -saw : saw) - 32768;
                const int32_t e = ((mix.low * e_amp) >> 15) + ((tri * mix.whine) >> 8) / 2 * e_amp / 32768;
                mix.gain += mix.gain < target ? 2 : mix.gain > target ? -2 : 0;  // about 40 ms in or out
                out = e * mix.gain >> 12;
            }
            if (mix.fx) {
                const Note &n = mix.fx->notes[mix.note];
                if ((mix.done & 31) == 0) {
                    const uint32_t hz = n.f0 + uint32_t((int32_t(n.f1) - int32_t(n.f0)) * int32_t(mix.done) / int32_t(mix.frames));
                    mix.step = hz * 89478u;  // 2^32 / 48000
                }
                mix.phase += mix.step;
                int32_t v;
                if (n.noise) {
                    mix.lfsr = (mix.lfsr >> 1) ^ (-(mix.lfsr & 1u) & 0xB400u);
                    v = (mix.lfsr & 1) ? 22000 : -22000;
                } else {  // a soft square: the fundamental and a third of its third
                    v = sine[mix.phase >> 24] + sine[(mix.phase * 3) >> 24] / 3;
                }
                const uint32_t fade = RATE * 4 / 1000, edge = std::min(mix.done, mix.frames - 1 - mix.done);
                const int32_t env = int32_t(std::min<uint32_t>(4096, edge * 4096 / fade)) * int32_t(2 * mix.frames - mix.done) / int32_t(2 * mix.frames);
                out += ((v * (amp * n.level / 100)) >> 15) * env >> 12;
                if (++mix.done >= mix.frames) {
                    if (++mix.note >= mix.fx->count) {
                        mix.fx = nullptr;
                        if (mix.pending >= 0) {
                            const int next = mix.pending;
                            mix.pending = -1;
                            start_effect(next);
                        }
                    } else {
                        start_note();
                    }
                }
            }
            out += bed.sample(amp, bed_on);
            const int32_t a = out < 0 ? -out : out;  // a soft limit: never wraps, never squares off hard
            if (a > 20000) {
                const int32_t c = std::min<int32_t>(32000, 20000 + (a - 20000) / 3);
                out = out < 0 ? -c : c;
            }
            mix_pcm[2 * i] = mix_pcm[2 * i + 1] = int16_t(out);
        }
        if (esp_codec_dev_write(speaker, mix_pcm, int(sizeof(mix_pcm))) != ESP_CODEC_DEV_OK) {
            return false;
        }
    }
    return true;
}

bool tone(float hz, unsigned duration_ms, int amplitude_override = -1)
{
    int16_t pcm[256];
    const unsigned frames = RATE * duration_ms / 1000, fade = RATE * 8 / 1000;
    for (unsigned offset = 0; offset < frames; offset += 128) {
        const unsigned count = std::min(128u, frames - offset);
        const int amplitude = amplitude_override >= 0 ? amplitude_override : soundAmplitude(volume.load());
        for (unsigned i = 0; i < count; i++) {
            const unsigned at = offset + i;
            const float envelope = std::min(1.0f, float(std::min(at, frames - 1 - at)) / fade);
            const int16_t sample = int16_t(amplitude * envelope * std::sin(6.28318530718f * hz * at / RATE));
            pcm[2 * i] = pcm[2 * i + 1] = sample;
        }
        if (esp_codec_dev_write(speaker, pcm, int(count * 2 * sizeof(int16_t))) != ESP_CODEC_DEV_OK) {
            return false;
        }
    }
    return true;
}

void worker(void *)
{
    AudioCue cue;
    bool have = false;  // a cue already taken from the queue
    for (;;) {
        if (!have && xQueueReceive(queue, &cue, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        have = false;
        if (is_game(cue) || uint8_t(cue) == ENGINE) {
            // Games: louder than the chimes, still by the volume; the speaker
            // stays open while sounds follow each other closely, and while a
            // game's engine hums under its effects.
            if (uint8_t(cue) == ENGINE) {
                engine_asked.store(false);
            }
            if (!volume.load()) {
                continue;
            }
            esp_codec_dev_sample_info_t format = {};
            format.bits_per_sample = 16;
            format.channel = 2;
            format.sample_rate = RATE;
            if (esp_codec_dev_open(speaker, &format) != ESP_CODEC_DEV_OK) {
                ESP_LOGW(TAG, "speaker open failed");
                continue;
            }
            esp_codec_dev_set_out_vol(speaker, 80);
            const int amp = std::min(20000, 6 * soundAmplitude(volume.load()));
            mix.fx = nullptr, mix.pending = -1, mix.gain = 0;
            if (is_game(cue)) {
                start_effect(uint8_t(cue) - GAME);
            }
            engine_live.store(true);
            bool ok = true, hummed = false;
            int idle = 0;  // chunks with nothing to play
            while (ok) {
                AudioCue next;
                while (xQueueReceive(queue, &next, 0) == pdTRUE) {
                    if (uint8_t(next) == ENGINE) {
                        engine_asked.store(false);
                    } else if (is_game(next)) {
                        start_effect(uint8_t(next) - GAME);
                    } else {
                        cue = next, have = true;  // a chime: after the speaker closes
                        break;
                    }
                }
                const bool engine = engine_running();
                if (engine != hummed) {
                    ESP_LOGI(TAG, "a game's engine: %s", engine ? "humming" : "quiet");
                    hummed = engine;
                }
                const bool bed_on = ambient_running();
                idle = engine || bed_on || mix.fx || mix.gain > 0 || bed.gain > 0 ? 0 : idle + 1;
                if (have || idle > 60) {  // a chime waiting, or about 0.6 s of quiet: close
                    break;
                }
                ok = mix_chunk(amp, engine, bed_on);  // paced by the speaker's DMA: about 10 ms a call
            }
            engine_live.store(false);
            mix.fx = nullptr;
            while (ok && (mix.gain > 0 || bed.gain > 0)) {  // the hum and the bed faded out
                ok = mix_chunk(amp, false, false);
            }
            ok = ok && tone(0, 60, 0);  // the DMA tail drains as silence
            esp_codec_dev_close(speaker);
            if (!ok) {
                ESP_LOGW(TAG, "speaker write failed; game sound stopped");
            }
            continue;
        }
        const bool reminder = uint8_t(cue) == REMINDER;
        if (!reminder && (!volume.load() || (!enabled.load() && cue != AudioCue::Test))) {
            continue;
        }
        esp_codec_dev_sample_info_t format = {};
        format.bits_per_sample = 16;
        format.channel = 2;
        format.sample_rate = RATE;
        if (esp_codec_dev_open(speaker, &format) != ESP_CODEC_DEV_OK) {
            ESP_LOGW(TAG, "speaker open failed");
            continue;
        }
        esp_codec_dev_set_out_vol(speaker, 80);
        if (reminder) {
            // G5 C6 E6, twice: louder than Glimdock's quiet chimes (meant to
            // be noticed across a room), whatever Glimdock's sound setting.
            const int amp = soundAmplitude(std::max<unsigned>(volume.load(), 60));
            bool ok = true;
            for (int round = 0; round < 2 && ok; ++round) {
                ok = tone(784, 130, amp) && tone(0, 30, 0) && tone(1047, 130, amp) && tone(0, 30, 0) && tone(1319, 260, amp) &&
                     tone(0, round ? 80 : 320, 0);
            }
            esp_codec_dev_close(speaker);
            if (!ok) {
                ESP_LOGW(TAG, "speaker write failed; reminder chime stopped");
            }
            continue;
        }
        const float first = cue == AudioCue::Alert ? 660 : 880, second = cue == AudioCue::Alert ? 440 : 1175;
        const bool ok = tone(first, 90) && tone(0, 45) && tone(second, cue == AudioCue::PrintComplete ? 150 : 110) &&
                        tone(0, 80);  // let the DMA tail drain as silence
        esp_codec_dev_close(speaker);
        if (!ok) {
            ESP_LOGW(TAG, "speaker write failed; chime stopped");
        }
    }
}
}  // namespace

bool boardAudioInit(bool sound_enabled)
{
    enabled.store(sound_enabled);
    if (ready) {
        return true;
    }
    for (int i = 0; i < 256; ++i) {
        sine[i] = int16_t(lroundf(32767 * sinf(float(i) * 6.28318530718f / 256)));
    }
    bed.sine = sine;
    speaker = bsp_audio_codec_speaker_init();
    queue = speaker ? xQueueCreate(4, sizeof(AudioCue)) : nullptr;
    if (!queue || xTaskCreate(worker, "glim-audio", 4096, nullptr, 2, nullptr) != pdPASS) {
        if (queue) {
            vQueueDelete(queue);
        }
        queue = nullptr;
        ESP_LOGW(TAG, "speaker unavailable");
        return false;
    }
    ready = true;
    ESP_LOGI(TAG, "ES8311 speaker ready; quiet notification chimes");
    return true;
}

bool boardAudioReady()
{
    return ready;
}
void boardAudioEnable(bool value)
{
    enabled.store(value);
}
void boardAudioVolume(unsigned value)
{
    volume.store(clampSoundVolume(value));
}
uint8_t boardAudioVolume()
{
    return volume.load();
}

extern "C" bool glimdock_app_play_reminder(void)
{
    if (!ready) {
        boardAudioInit(enabled.load());
    }
    const AudioCue cue = static_cast<AudioCue>(REMINDER);
    return ready && xQueueSend(queue, &cue, 0) == pdTRUE;
}

extern "C" void glimdock_app_game_engine(float revs, float load, float whine, float slip)
{
    static bool told = false;  // once a boot: that a game asked, and whether it can be heard
    if (!told) {
        told = true;
        ESP_LOGI(TAG, "a game's engine asks for its hum (speaker %s, volume %u)", ready ? "ready" : "missing", unsigned(volume.load()));
    }
    if (!ready || !volume.load()) {
        return;
    }
    auto byte = [](float v) {
        return uint32_t(std::clamp(v, 0.f, 1.f) * 255);
    };
    engine_state.store(byte(revs) << 24 | byte(load) << 16 | byte(whine) << 8 | byte(slip));
    engine_until.store(esp_timer_get_time() + 300000);
    if (!engine_live.load() && !engine_asked.exchange(true)) {  // wake the worker (once)
        const AudioCue cue = static_cast<AudioCue>(ENGINE);
        if (xQueueSend(queue, &cue, 0) != pdTRUE) {
            engine_asked.store(false);
        }
    }
}

extern "C" void glimdock_app_game_ambient(float wind, float rain, float birds, float crickets)
{
    if (!ready || !volume.load()) {
        return;
    }
    auto byte = [](float v) {
        return uint32_t(std::clamp(v, 0.f, 1.f) * 255);
    };
    ambient_state.store(byte(wind) << 24 | byte(rain) << 16 | byte(birds) << 8 | byte(crickets));
    ambient_until.store(esp_timer_get_time() + 300000);
    if (!engine_live.load() && !engine_asked.exchange(true)) {  // wake the worker (once)
        const AudioCue cue = static_cast<AudioCue>(ENGINE);
        if (xQueueSend(queue, &cue, 0) != pdTRUE) {
            engine_asked.store(false);
        }
    }
}

extern "C" bool glimdock_app_play_game_sound(int sound)
{
    if (sound < 0 || sound >= GAME_SOUNDS) {
        return false;
    }
    if (!ready) {
        boardAudioInit(enabled.load());
    }
    const AudioCue cue = static_cast<AudioCue>(GAME + sound);
    return ready && volume.load() && xQueueSend(queue, &cue, 0) == pdTRUE;
}

bool boardAudioPlay(AudioCue cue)
{
    return ready && volume.load() && (enabled.load() || cue == AudioCue::Test) && xQueueSend(queue, &cue, 0) == pdTRUE;
}
