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
constexpr uint8_t GAME = 0x50, GAME_SOUNDS = 7;
bool is_game(AudioCue cue)
{
    return uint8_t(cue) >= GAME && uint8_t(cue) < GAME + GAME_SOUNDS;
}
// A game's engine (glimdock_app_game_engine): its revs and load (0..1000
// each, packed), until when it runs (esp_timer us), and whether the worker is
// humming it or has been asked to.
constexpr uint8_t ENGINE = 0x60;
std::atomic<uint32_t> engine_state{0};
std::atomic<int64_t> engine_until{0};
std::atomic<bool> engine_live{false}, engine_asked{false};
bool engine_running()
{
    return esp_timer_get_time() < engine_until.load();
}

// About 10 ms of the engine: a pulse for each cylinder's firing, from about
// 30 Hz at idle to 110 Hz flat out, through a soft low-pass, with some grit
// under load; faded in and out (on) so it never clicks. Integer maths.
bool engine_hum(int amplitude, bool on)
{
    static int16_t pcm[256];  // (static: off the worker's stack)
    static uint32_t phase = 0, lfsr = 0xBEEFu;
    static int32_t low = 0, revs = 0, gain = 0;  // gain 0..4096
    const uint32_t q = engine_state.load();
    revs += (int32_t(q >> 16) - revs) / 4;  // eased: a jump in revs slides
    const int32_t load = int32_t(q & 0xFFFF);
    const uint32_t step = uint32_t(30 * 16 + 80 * 16 * revs / 1000) * 5592u;  // Hz x16 -> phase per sample (2^32 / 48000 / 16)
    const int32_t amp = amplitude * (300 + 500 * load / 1000) / 1000, grit = 1500 + 4000 * load / 1000;
    const int32_t target = on ? 4096 : 0;
    for (int chunk = 0; chunk < 4; ++chunk) {
        for (int i = 0; i < 128; ++i) {
            phase += step;
            int32_t x = phase < 0x50000000u ? 26000 : -11800;  // the firing pulse (no DC)
            lfsr = (lfsr >> 1) ^ (-(lfsr & 1u) & 0xB400u);
            x += (lfsr & 1) ? grit : -grit;
            low += (x - low) >> 4;  // about 480 Hz
            gain += gain < target ? 2 : gain > target ? -2 : 0;  // about 40 ms to full
            const int16_t sample = int16_t(((low * amp) >> 15) * gain >> 12);
            pcm[2 * i] = pcm[2 * i + 1] = sample;
        }
        if (esp_codec_dev_write(speaker, pcm, int(sizeof(pcm))) != ESP_CODEC_DEV_OK) {
            return false;
        }
    }
    return true;
}

// A retro voice: a soft square (or noise) gliding from f0 to f1 over ms, with
// a short attack and release so it doesn't click.
bool voice(float f0, float f1, unsigned ms, int amplitude, bool noise = false)
{
    int16_t pcm[256];
    const unsigned frames = RATE * ms / 1000, fade = RATE * 4 / 1000;
    static float phase = 0;
    static uint32_t lfsr = 0xACE1u;
    for (unsigned offset = 0; offset < frames; offset += 128) {
        const unsigned count = std::min(128u, frames - offset);
        for (unsigned i = 0; i < count; i++) {
            const unsigned at = offset + i;
            const float t = float(at) / float(frames);
            const float hz = f0 + (f1 - f0) * t;
            phase += hz / RATE;
            phase -= floorf(phase);
            float v;
            if (noise) {
                lfsr = (lfsr >> 1) ^ (-(lfsr & 1u) & 0xB400u);
                v = (lfsr & 1) ? 0.7f : -0.7f;
            } else {
                // square with its edges rounded: the fundamental and a third
                v = std::sin(6.28318530718f * phase) + 0.33f * std::sin(3 * 6.28318530718f * phase);
            }
            const float envelope = std::min(1.0f, float(std::min(at, frames - 1 - at)) / fade) * (1 - 0.5f * t);
            const int16_t sample = int16_t(amplitude * envelope * v);
            pcm[2 * i] = pcm[2 * i + 1] = sample;
        }
        if (esp_codec_dev_write(speaker, pcm, int(count * 2 * sizeof(int16_t))) != ESP_CODEC_DEV_OK) {
            return false;
        }
    }
    return true;
}

bool game_sound(uint8_t sound, int a)
{
    switch (sound) {
    case 0:  // a pickup: two bright blips up
        return voice(880, 1320, 55, a) && voice(1760, 1760, 45, a);
    case 1:  // a hit: a crunch over a falling thud
        return voice(0, 0, 90, a, true) && voice(300, 90, 140, a);
    case 2:  // a level: up the major chord
        return voice(523, 523, 70, a) && voice(659, 659, 70, a) && voice(784, 784, 70, a) && voice(1047, 1047, 160, a);
    case 3:  // game over: down and down
        return voice(660, 640, 150, a) && voice(494, 480, 150, a) && voice(392, 380, 150, a) && voice(262, 200, 320, a);
    case 4:  // the action: a rising whoosh
        return voice(260, 1300, 200, a);
    case 5:  // running low: two low beeps
        return voice(440, 440, 80, a / 2) && voice(0, 0, 50, 0) && voice(440, 440, 80, a / 2);
    case 6:  // start
        return voice(523, 523, 60, a) && voice(784, 784, 60, a) && voice(1047, 1047, 110, a);
    default:
        return true;
    }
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
            // stays open while effects follow each other closely, and while a
            // game's engine hums (between its effects).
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
            const int amp = std::min(32767, 2 * soundAmplitude(volume.load()));
            bool ok = !is_game(cue) || game_sound(uint8_t(cue) - GAME, amp), hummed = false;
            engine_live.store(true);
            while (ok) {
                const bool engine = engine_running();
                if (xQueueReceive(queue, &cue, engine ? 0 : pdMS_TO_TICKS(250)) == pdTRUE) {
                    if (uint8_t(cue) == ENGINE) {
                        engine_asked.store(false);
                    } else if (is_game(cue)) {
                        ok = game_sound(uint8_t(cue) - GAME, amp);
                    } else {
                        have = true;  // a chime: after the speaker closes
                        break;
                    }
                    continue;
                }
                if (!engine) {
                    break;
                }
                if (!hummed) {
                    ESP_LOGI(TAG, "a game's engine: humming");
                }
                ok = engine_hum(amp / 4, true);  // paced by the speaker's DMA: about 10 ms a call
                hummed = true;
            }
            engine_live.store(false);
            ok = ok && (!hummed || engine_hum(amp / 4, false));  // faded out
            if (hummed) {
                ESP_LOGI(TAG, "a game's engine: quiet");
            }
            ok = ok && tone(0, 60, 0);  // let the DMA tail drain as silence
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

extern "C" void glimdock_app_game_engine(float revs, float load)
{
    if (!ready || !volume.load()) {
        return;
    }
    const uint32_t r = uint32_t(std::clamp(revs, 0.f, 1.f) * 1000), l = uint32_t(std::clamp(load, 0.f, 1.f) * 1000);
    engine_state.store(r << 16 | l);
    engine_until.store(esp_timer_get_time() + 300000);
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
