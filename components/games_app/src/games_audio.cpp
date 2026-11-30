// SPDX-License-Identifier: Apache-2.0
// See games_audio.h. Every layer fades in and out on its own; the control
// pass every 512 samples (about 11 ms) eases the levels toward the state and
// works out each layer's gains, so the sample loop is shifts, adds and a few
// multiplies. Phase steps: Hz x 2^32 / 48000 = Hz x 89478.
#include "games_audio.h"

#include <math.h>

#include <algorithm>

namespace games {

namespace {
constexpr int RATE = 48000, CHUNK = 512, TUNE_LEN = 16, NTUNES = 4;
constexpr uint32_t HZ = 89478u;  // phase a sample for 1 Hz
inline int32_t lvl(float v)      // 0..1 as 0..255
{
    return int32_t(std::clamp(v, 0.f, 1.f) * 255.f);
}
}  // namespace

// The effects: notes (f0, f1 Hz, ms, level %, kind: 0 tone, 1 noise, 2 low noise).
#define NOTES static const Mixer::Note
NOTES FX_PICKUP[] = {{880, 1320, 55, 100, 0}, {1760, 1760, 45, 100, 0}};
NOTES FX_HIT[] = {{0, 0, 90, 100, 1}, {300, 90, 140, 100, 0}};
NOTES FX_LEVEL[] = {{523, 523, 70, 100, 0}, {659, 659, 70, 100, 0}, {784, 784, 70, 100, 0}, {1047, 1047, 160, 100, 0}};
NOTES FX_OVER[] = {{660, 640, 150, 100, 0}, {494, 480, 150, 100, 0}, {392, 380, 150, 100, 0}, {262, 200, 320, 100, 0}};
NOTES FX_POWER[] = {{260, 1300, 200, 100, 0}};
NOTES FX_WARN[] = {{440, 440, 80, 50, 0}, {440, 440, 50, 0, 0}, {440, 440, 80, 50, 0}};
NOTES FX_START[] = {{523, 523, 60, 100, 0}, {784, 784, 60, 100, 0}, {1047, 1047, 110, 100, 0}};
NOTES FX_SPLASH[] = {{0, 0, 50, 100, 1}, {0, 0, 90, 55, 1}, {0, 0, 140, 25, 1}};
NOTES FX_CLUNK[] = {{0, 0, 22, 90, 1}, {1250, 1180, 70, 55, 0}, {610, 600, 90, 28, 0}};
NOTES FX_THUD[] = {{0, 0, 40, 100, 2}, {95, 42, 170, 100, 0}};
NOTES FX_DISCOVER[] = {{587, 587, 120, 70, 0}, {740, 740, 120, 75, 0}, {880, 880, 260, 80, 0}};
NOTES FX_FANFARE[] = {{392, 392, 90, 90, 0}, {523, 523, 90, 90, 0}, {659, 659, 90, 95, 0}, {784, 784, 110, 100, 0}, {1047, 1047, 300, 100, 0}};
NOTES FX_SHIMMER[] = {{1760, 2640, 90, 70, 0}, {2093, 3136, 90, 60, 0}, {2637, 3520, 140, 50, 0}, {1319, 1319, 220, 45, 0}};
#undef NOTES
const Mixer::Effect Mixer::EFFECTS[SND_COUNT] = {{FX_PICKUP, 2}, {FX_HIT, 2},   {FX_LEVEL, 4},  {FX_OVER, 4},  {FX_POWER, 1},
    {FX_WARN, 3},   {FX_START, 3}, {FX_SPLASH, 3}, {FX_CLUNK, 3}, {FX_THUD, 2},
    {FX_DISCOVER, 3}, {FX_FANFARE, 5}, {FX_SHIMMER, 4}
};

void Mixer::init(int amp)
{
    for (int i = 0; i < 256; ++i) {
        sine_[i] = int16_t(lroundf(32767 * sinf(float(i) * 6.28318530718f / 256)));
    }
    amp_ = std::clamp(amp, 0, 20000);
    chunk_ = 0;
    control();
}

void Mixer::play(Sound s)
{
    if (s >= SND_COUNT || !amp_) {
        return;
    }
    for (Voice &v : voice_) {
        if (!v.fx) {
            start_voice(v, s);
            return;
        }
    }
    queued_ = s;  // both busy: the newest waits for the first free one
}

void Mixer::set(const AudioState &s)
{
    if (s.music != st_.music) {  // a new mood: a camp's motif on arriving, a rising phrase at dawn, a moment's tune at once
        if (s.music == 2 || s.music == 4 || (st_.music == 3 && s.music == 1)) {
            music_wait_ = s.music == 4 ? RATE / 3 : RATE * 3 / 4, phrase_left_ = 0, tune_ = -1;
        }
    }
    st_ = s;
}

bool Mixer::busy() const
{
    if (voice_[0].fx || voice_[1].fx || e_gain_ > 0 || b_gain_ > 0 || crunch_ > 0 || wade_ > 0 || reel_ > 0 || strain_ > 0 || click_env_ > 0 ||
            creak_env_ > 0 || suck_env_ > 0 || drone_gain_ > 0) {
        return true;
    }
    for (const Pluck &p : pluck_) {
        if (p.env > 256) {
            return true;
        }
    }
    return st_.engine || st_.bed || st_.music;  // (the music's quiet between phrases is part of it)
}

void Mixer::start_voice(Voice &v, int sound)
{
    v.fx = &EFFECTS[sound], v.note = 0, v.done = 0, v.lp = 0;
    v.frames = std::max<uint32_t>(1, RATE * v.fx->notes[0].ms / 1000);
}

void Mixer::pluck(float hz, int level, float ring_s, bool bar)
{
    Pluck *best = &pluck_[0];
    for (Pluck &p : pluck_) {  // a free one, else the quietest (one still rising counts as loud)
        if (std::max(p.env, p.attack) < std::max(best->env, best->attack)) {
            best = &p;
        }
    }
    best->phase = 0, best->step = uint32_t(hz * float(HZ));
    best->env = 0, best->attack = level, best->bar = bar;  // rises to level (of 1 << 20) over ~3 ms, then rings out
    best->decay = int32_t(65536.f * expf(-32.f / (ring_s * float(RATE))));
}

// Every 512 samples: the levels eased toward the state, gusts and birds, the music's next note.
void Mixer::control()
{
    const AudioState &s = st_;
    revs_ += (lvl(s.revs) - revs_) / 4;
    whine_ += (lvl(s.whine) - whine_) / 3;
    const int32_t load = lvl(s.load), slip = lvl(s.slip);
    // the engine's voice: its revs (idle to redline), the firing rate (revs x cylinders / 2), the exhaust's ring
    static const struct {
        float idle, red, cyl, res, decay;
        int32_t breath, clatter, turbo;
    } KIND[5] = {
        // (the exhaust's ring sits where a small speaker gives it back: 200-400 Hz and its harmonics, not the bass under it)
        {750, 5200, 6, 300, 0.55f, 2600, 0, 0},     // a straight six: smooth, even
        {900, 6200, 4, 380, 0.5f, 3400, 0, 0},      // a four: buzzier, higher
        {650, 4800, 8, 220, 0.62f, 2400, 0, 0},     // a V8: low, its uneven burble
        {850, 6000, 4, 360, 0.5f, 3600, 0, 3200},   // a turbo four: and its whistle
        {600, 3600, 6, 200, 0.45f, 2000, 9000, 0},  // a diesel: slow, its clatter
    };
    const auto &K = KIND[std::min<int>(s.engine_kind, 4)];
    const float rpm = K.idle + (K.red - K.idle) * float(revs_) / 255, fire = rpm / 60 * K.cyl / 2;
    g_.e_step = uint32_t(fire * float(HZ));
    g_.e_res_step = uint32_t(K.res * (1 + 0.35f * float(revs_) / 255) * float(HZ));
    // each pulse rings for about half a firing interval (it overlaps the next at high revs)
    g_.e_decay = int32_t(65536.f * expf(-1.f / (K.decay / fire * float(RATE) * 0.45f)));
    g_.e_pulse = 19000 + 13000 * load / 255;  // (idling it is still heard: under a card or the map it must not seem cut)
    g_.e_breath = K.breath * (60 + 195 * load / 255) / 255;
    g_.e_clatter = K.clatter * (90 + 165 * load / 255) / 255;
    boost_ += ((K.turbo ? load * revs_ / 255 : 0) - boost_) / 12;  // (the turbo spools up and down slowly)
    g_.e_turbo = K.turbo * boost_ / 255;
    g_.t_step = uint32_t((2600 + 4200 * float(boost_) / 255) * float(HZ));
    g_.w_step = uint32_t(330 * 16 + 300 * 16 * whine_ / 255) * (HZ / 16);
    // (idling it sits back: the land's sounds come through; cruising under a phrase of music, or in a moment, it sits back further)
    const bool phrase = s.music && (phrase_left_ > 0 || s.music == 4);
    duck_ += ((phrase ? (s.music == 4 ? 140 : 90) * (255 - std::min<int32_t>(255, load * 3 / 2)) / 255 : 0) - duck_) / 8;
    g_.e_amp = amp_ * (290 + 250 * load / 255) / 1000 * (140 + 115 * revs_ / 255) / 255 * (255 - duck_) / 255;
    g_.e_amp = g_.e_amp * (1075 - 742 * revs_ / 255) / 256;  // (the pulses' energy is low at low revs: as loud as the old hum at each)
    g_.grit = 1500 + 3500 * load / 255 + 9000 * slip / 255;
    // the bed
    wind_ += (lvl(s.bed ? s.wind : 0) - wind_) / 4, rain_ += (lvl(s.bed ? s.rain : 0) - rain_) / 4;
    birds_ += (lvl(s.bed ? s.birds : 0) - birds_) / 4, crickets_ += (lvl(s.bed ? s.crickets : 0) - crickets_) / 4;
    if (--gust_wait_ <= 0) {  // a gust now and then: the wind rises and falls
        gust_to_ = 70 + int32_t(next() % 186), gust_wait_ = 80 + int32_t(next() % 220);
    }
    gust_ += (gust_to_ - gust_) / 20;
    if (s.bed && !chirps_ && birds_ && int32_t(next() % 1000) < birds_ / 5) {  // a bird: a phrase of 2-5 notes
        chirps_ = 2 + int(next() % 4), note_t_ = 0, gap_ = 0;
        note_len_ = 1700 + int(next() % 1200);
        f0_ = 2600 + next() % 1500, f1_ = 2400 + next() % 1900;
    }
    g_.wind = amp_ * wind_ / 255 * gust_ / 255;
    g_.rain = amp_ * rain_ / 255;
    g_.birds = amp_ * birds_ / 255;
    g_.crickets = amp_ * crickets_ / 255;
    // under the tyres, the water, the winch (each eased: no clicks when they start or stop)
    crunch_ += (lvl(s.crunch) - crunch_) / 3;
    wade_ += (lvl(s.wade) - wade_) / 4;
    reel_ += (lvl(s.reel) - reel_) / 2;
    strain_ += (lvl(s.strain) - strain_) / 3;
    g_.crunch = amp_ * crunch_ / 255;
    g_.wade = amp_ * wade_ / 255;
    g_.click = amp_ * std::min<int32_t>(255, 120 + reel_) / 255 * (reel_ > 4 ? 1 : 0);
    g_.creak = amp_ * std::max<int32_t>(0, strain_ - 140) / 115;
    if (--slosh_wait_ <= 0) {  // water and mud wobble: a new swell every 50-200 ms
        slosh_to_ = 60 + int32_t(next() % 196), slosh_wait_ = 5 + int32_t(next() % 15);
    }
    slosh_ += (slosh_to_ - slosh_) / 4;
    // the music: phrases of plucked notes on the region's pentatonic scale, sparse (a camp's more often, night's lower and slower)
    g_.music = amp_ * 2 / 7;
    if (s.music && amp_) {
        static const float ROOT[4] = {196.0f, 146.83f, 164.81f, 220.0f};  // G, D (major); E, A (minor)
        static const int MAJ[5] = {0, 2, 4, 7, 9}, MIN[5] = {0, 3, 5, 7, 10};
        const int key = s.key & 3;
        const int *scale = key < 2 ? MAJ : MIN;
        const bool night = s.music == 3, camp = s.music == 2, moment = s.music == 4;
        auto hz_of = [&](int degree, int octave) {
            const int d = std::clamp(degree, 0, 9);
            return ROOT[key] * powf(2.f, float(scale[d % 5] + 12 * (d / 5 + octave)) / 12.f);
        };
        music_wait_ -= CHUNK;
        if (phrase_left_ > 0) {
            if ((phrase_gap_ -= CHUNK) <= 0) {
                static const int STEP[6] = {-2, -1, -1, 1, 1, 2};
                static const int MOTIF[4][4] = {{2, 4, 5, 4}, {5, 4, 2, 0}, {0, 1, 3, 2}, {7, 5, 4, 2}};  // (each region's: a phrase it comes back to)
                // each region's four tunes: sixteen notes in four bars of eight steps (degrees of its scale, -1 a
                // rest; a step 240 ms, 330 at night, 380 in a moment), a bass note on each bar's first beat (an
                // octave below); the odd ones on a struck bar's tone
                struct Tune {
                    int8_t deg[TUNE_LEN];
                    uint8_t len[TUNE_LEN];
                    int8_t bass[TUNE_LEN / 4];
                };
                static const Tune TUNES[4][NTUNES] = {
                    {
                        // pine: walking songs
                        {{4, 2, 0, 2, 4, 4, 4, -1, 5, 4, 2, 4, 2, 1, 0, -1}, {2, 2, 2, 2, 2, 2, 3, 1, 2, 2, 2, 2, 2, 2, 3, 1}, {0, 3, 4, 0}},
                        {{0, 2, 4, 5, 4, 2, 1, 0, 2, 4, 5, 7, 5, 4, 2, 0}, {1, 1, 2, 4, 1, 1, 2, 4, 1, 1, 2, 4, 2, 2, 2, 2}, {0, 4, 3, 0}},
                        {{7, 5, 4, 5, 7, -1, 5, 4, 2, 4, 5, 4, 2, 0, -1, 0}, {2, 1, 1, 4, 3, 1, 2, 2, 2, 1, 1, 4, 3, 1, 2, 2}, {0, 3, 4, 0}},
                        {{2, 2, 4, 2, 1, 0, 1, 2, 4, 4, 5, 7, 5, 4, 2, -1}, {1, 1, 2, 4, 2, 2, 2, 2, 1, 1, 2, 4, 2, 2, 3, 1}, {0, 4, 3, 0}},
                    },
                    {
                        // birches: lilts, three and three and two
                        {{5, 4, 2, 4, 5, 7, 5, -1, 4, 2, 0, 2, 4, 2, 1, 0}, {3, 3, 1, 1, 3, 3, 1, 1, 3, 3, 1, 1, 3, 1, 1, 3}, {0, 3, 4, 0}},
                        {{2, 4, 5, 4, 2, 0, -1, 0, 1, 2, 4, 2, 1, 0, -1, 0}, {3, 3, 1, 1, 3, 3, 1, 1, 3, 3, 1, 1, 3, 3, 1, 1}, {0, 4, 3, 0}},
                        {{4, 5, 7, 5, 4, 2, 4, -1, 2, 4, 5, 4, 2, 1, 0, -1}, {3, 1, 2, 2, 3, 3, 1, 1, 3, 1, 2, 2, 3, 3, 1, 1}, {0, 3, 4, 0}},
                        {{7, 7, 5, 4, 5, 4, 2, -1, 4, 4, 2, 1, 2, 0, -1, 0}, {3, 3, 1, 1, 3, 3, 1, 1, 3, 3, 1, 1, 3, 3, 1, 1}, {4, 3, 0, 0}},
                    },
                    {
                        // mesas: slow calls
                        {{0, 1, 2, 1, 0, 4, 3, -1, 3, 4, 5, 4, 3, 2, 1, 0}, {3, 1, 2, 2, 2, 2, 3, 1, 2, 1, 1, 4, 2, 1, 1, 4}, {0, 3, 1, 0}},
                        {{3, 2, 1, 0, 1, 0, -1, 0, 4, 3, 2, 1, 2, 1, -1, 0}, {2, 1, 1, 4, 2, 4, 1, 1, 2, 1, 1, 4, 2, 4, 1, 1}, {0, 4, 3, 0}},
                        {{5, 4, 3, 4, 5, -1, 4, 3, 2, 3, 4, 3, 2, 1, 0, -1}, {4, 1, 1, 2, 4, 1, 1, 2, 4, 1, 1, 2, 2, 2, 3, 1}, {0, 3, 4, 0}},
                        {{0, 0, 3, 2, 1, 2, 0, -1, 4, 4, 3, 2, 1, 2, 0, -1}, {2, 2, 3, 1, 2, 2, 3, 1, 2, 2, 3, 1, 2, 2, 3, 1}, {0, 1, 3, 0}},
                    },
                    {
                        // snow: laments
                        {{7, 5, 4, 2, 4, 2, 0, -1, 2, 4, 5, 4, 2, 1, 0, -1}, {2, 2, 2, 2, 2, 1, 4, 1, 2, 1, 1, 4, 2, 1, 4, 1}, {0, 2, 3, 0}},
                        {{0, 2, 1, 0, 4, 2, -1, 0, 5, 4, 2, 4, 1, 2, -1, 0}, {2, 1, 1, 4, 2, 1, 1, 4, 2, 1, 1, 4, 2, 1, 1, 4}, {0, 4, 3, 0}},
                        {{5, 7, 5, 4, 2, 4, 2, -1, 1, 2, 4, 2, 1, 0, -1, 0}, {3, 1, 2, 2, 3, 1, 3, 1, 3, 1, 2, 2, 3, 1, 1, 3}, {0, 3, 2, 0}},
                        {{4, 4, 2, 1, 0, 1, 2, -1, 3, 3, 2, 1, 0, -1, -1, 0}, {2, 2, 2, 2, 2, 2, 3, 1, 2, 2, 2, 2, 4, 1, 1, 2}, {0, 2, 3, 0}},
                    },
                };
                int len = 0;
                if (tune_ >= 0) {  // a tune: its next note (or rest), and at each bar's start its bass
                    const Tune &t = TUNES[s.key & 3][tune_];
                    if (tune_i_ % 4 == 0) {
                        pluck(hz_of(t.bass[tune_i_ / 4], night ? -1 : 0), (58 << 20) / 100, moment ? 3.f : 2.2f);
                    }
                    degree_ = t.deg[tune_i_], len = t.len[tune_i_], ++tune_i_;
                } else if (motif_ >= 0 && motif_ < 4) {
                    degree_ = MOTIF[s.key & 3][motif_++];
                } else {
                    degree_ = std::clamp(degree_ + STEP[next() % 6], 0, 9);
                }
                if (degree_ >= 0) {
                    const bool bar = tune_ >= 0 && (tune_ & 1);
                    pluck(hz_of(degree_, night ? 0 : 1), ((tune_ >= 0 ? (bar ? 84 : 78) : 60 + int(next() % 41)) << 20) / 100,
                          night ? 2.6f : moment ? 2.4f : bar ? 1.1f : 1.4f + float(next() % 8) * 0.1f, bar);
                } else {
                    degree_ = 2;  // (a rest; the walk goes on from the middle)
                }
                phrase_gap_ = tune_ >= 0 ? RATE * len * (night ? 330 : moment ? 380 : 240) / 1000 : RATE * (night ? 600 + int(next() % 300) : 280 + int(next() % 240)) / 1000;
                if (--phrase_left_ == 0) {
                    tune_ = -1;
                    music_wait_ = RATE * (moment ? 3 : camp ? 4 + int(next() % 6) : night ? 10 + int(next() % 11) : 6 + int(next() % 9));
                }
            }
        } else if (music_wait_ <= 0) {
            phrase_left_ = 3 + int(next() % 4);
            degree_ = int(next() % 3) * 2;  // from the root, the third or the fifth
            motif_ = next() % 2 == 0 ? 0 : -1;  // half the phrases open with the region's own motif
            tune_ = next() % 5 < 2 ? int(next() % NTUNES) : -1, tune_i_ = 0;  // two in five: one of the region's tunes, whole
            if (moment) {  // a moment: the region's tunes in turn, slower, ringing longer
                tune_ = moment_tune_, moment_tune_ = (moment_tune_ + 1) % NTUNES;
            }
            if (tune_ >= 0) {
                phrase_left_ = TUNE_LEN, motif_ = -1;
            }
            phrase_gap_ = 0;
            if (camp || night || moment) {  // a low root under it, ringing long
                pluck(hz_of(0, -1), ((night ? 55 : 70) << 20) / 100, 3.2f);
                phrase_gap_ = RATE * 2 / 5;
            }
        }
    }
    for (Pluck &p : pluck_) {
        if (p.attack == 0 && p.env > 0) {
            p.env = int32_t((int64_t(p.env) * p.decay) >> 16);  // (once a chunk: 512 samples is 16 of its 32-sample steps)
            for (int k = 0; k < 15; ++k) {
                p.env = int32_t((int64_t(p.env) * p.decay) >> 16);
            }
        }
    }
}

int32_t Mixer::sample()
{
    int32_t out = 0;
    const int32_t n = int32_t(next() >> 16) - 32768;  // white noise
    // the engine: a firing pulse with grit, the winch's whine over it
    const int32_t e_target = st_.engine ? 4096 : 0;
    if (e_gain_ > 0 || e_target > 0) {
        const uint32_t was = e_phase_;
        e_phase_ += g_.e_step;
        w_phase_ += g_.w_step;
        if (e_phase_ < was) {  // a firing: a pulse (a V8's uneven, the rest nearly even), a diesel's knock with it
            static const uint8_t PATTERN[5][8] = {
                {255, 250, 255, 248, 255, 252, 255, 249}, {255, 236, 252, 232, 255, 238, 250, 234},
                {255, 182, 240, 170, 250, 192, 232, 176}, {255, 238, 252, 236, 255, 240, 250, 236},
                {255, 232, 250, 240, 255, 228, 248, 238},
            };
            e_env_ = g_.e_pulse * PATTERN[std::min<int>(st_.engine_kind, 4)][e_fires_++ & 7] / 255;
            e_res_phase_ = 0x40000000u;  // (from its peak)
            e_clat_ = g_.e_clatter;
        }
        e_env_ = int32_t((int64_t(e_env_) * g_.e_decay) >> 16);
        e_res_phase_ += g_.e_res_step;
        // the pulse rings the exhaust (its second harmonic brightens it), the firing's own beat under it
        int32_t x = (int32_t(sine_[e_res_phase_ >> 24]) * e_env_ >> 15) + (int32_t(sine_[(e_res_phase_ * 2) >> 24]) * e_env_ >> 16) +
                    (int32_t(sine_[(e_res_phase_ * 3) >> 24]) * e_env_ >> 18);
        x += e_phase_ < 0x60000000u ? e_env_ / 3 : -e_env_ / 8;
        // breath (intake and exhaust hiss, low-passed noise), grit when the tyres spin, a diesel's clatter (bright noise, short)
        e_breath_lp_ += ((n * g_.e_breath >> 15) - e_breath_lp_) >> 3;
        x += e_breath_lp_ + ((n & 1) ? g_.grit : -g_.grit) / 3;
        if (e_clat_ > 8) {
            e_hp_ = n - e_hp_ / 2;
            x += (e_hp_ * e_clat_) >> 16;
            e_clat_ -= e_clat_ >> 7;
        }
        if (g_.e_turbo > 0) {  // a turbo's whistle, faint
            t_phase_ += g_.t_step;
            x += int32_t(sine_[t_phase_ >> 24]) * g_.e_turbo >> 16;
        }
        e_low_ += (x - e_low_) >> 1;
        const int32_t saw = int32_t(w_phase_ >> 16) - 32768, tri = 2 * (saw < 0 ? -saw : saw) - 32768;
        const int32_t e = ((e_low_ * g_.e_amp) >> 15) + ((tri * whine_) >> 8) / 2 * g_.e_amp / 32768;
        e_gain_ += e_gain_ < e_target ? 2 : e_gain_ > e_target ? -2 : 0;
        out += e * e_gain_ >> 12;
    }
    // the effects: two voices
    for (Voice &v : voice_) {
        if (!v.fx) {
            continue;
        }
        const Note &nt = v.fx->notes[v.note];
        if ((v.done & 31) == 0) {
            const uint32_t hz = nt.f0 + uint32_t((int32_t(nt.f1) - int32_t(nt.f0)) * int32_t(v.done) / int32_t(v.frames));
            v.step = hz * HZ;
        }
        v.phase += v.step;
        int32_t x;
        if (nt.kind == 1) {
            x = (n & 1) ? 22000 : -22000;
        } else if (nt.kind == 2) {
            v.lp += (n - v.lp) >> 5;  // low noise: a thump's body
            x = v.lp * 3;
        } else {
            x = sine_[v.phase >> 24] + sine_[(v.phase * 3) >> 24] / 3;
        }
        const uint32_t fade = RATE * 4 / 1000, edge = std::min(v.done, v.frames - 1 - v.done);
        const int32_t env = int32_t(std::min<uint32_t>(4096, edge * 4096 / fade)) * int32_t(2 * v.frames - v.done) / int32_t(2 * v.frames);
        out += ((x * (amp_ * nt.level / 100)) >> 15) * env >> 12;
        if (++v.done >= v.frames) {
            v.done = 0;
            if (++v.note >= v.fx->count) {
                v.fx = nullptr;
                if (queued_ >= 0) {
                    const int q = queued_;
                    queued_ = -1;
                    start_voice(v, q);
                }
            } else {
                v.frames = std::max<uint32_t>(1, RATE * v.fx->notes[v.note].ms / 1000);
            }
        }
    }
    // the bed: wind (a band of noise, gusting), rain (a hiss), birds (gliding chirps), crickets (trills)
    const int32_t b_target = st_.bed ? 4096 : 0;
    b_gain_ += b_gain_ < b_target ? 1 : b_gain_ > b_target ? -1 : 0;  // about 85 ms in or out
    b_lp1_ += (n - b_lp1_) >> 3;    // about 1 kHz
    b_lp2_ += (b_lp1_ - b_lp2_) >> 5;  // about 240 Hz
    if (b_gain_) {
        int32_t b = 0;
        if (g_.wind) {
            b += ((b_lp1_ - b_lp2_) * g_.wind >> 15) * 3 / 2;
        }
        if (g_.rain) {
            b += ((n - b_lp1_) * g_.rain >> 15) / 5;
        }
        if (chirps_) {
            if (gap_ > 0) {
                --gap_;
            } else {
                const uint32_t f = f0_ + uint32_t((int32_t(f1_) - int32_t(f0_)) * note_t_ / note_len_);
                chirp_phase_ += f * HZ;
                const int32_t edge = std::min(note_t_, note_len_ - note_t_), env = std::min<int32_t>(256, edge / 2);
                b += (int32_t(sine_[chirp_phase_ >> 24]) * g_.birds >> 15) * env / 256 / 4;
                if (++note_t_ >= note_len_) {
                    note_t_ = 0, gap_ = 1200 + int(next() % 2400), --chirps_;
                    f0_ = f1_, f1_ = 2400 + next() % 1900;
                }
            }
        }
        if (g_.crickets) {  // three 12 ms pulses of 4.3 kHz every 0.9 s
            cricket_phase_ += 4300u * HZ;
            const uint32_t t = cricket_t_++ % 43200;
            if (t < 3456 && (t / 576) % 2 == 0) {
                b += (int32_t(sine_[cricket_phase_ >> 24]) * g_.crickets >> 15) * 2 / 7;
            }
        }
        out += b * b_gain_ >> 12;
    }
    // under the tyres: by the ground, as loud as they roll
    g_lp1_ += (n - g_lp1_) >> 2;      // about 2 kHz
    g_lp2_ += (g_lp1_ - g_lp2_) >> 4;  // about 480 Hz
    const int32_t hi = n - g_lp1_, band = g_lp1_ - g_lp2_;
    if (g_.crunch) {
        int32_t g = 0;
        // grains: little bursts (stones, the crust of snow), as many as the speed brings
        static const uint8_t RATE_K[8] = {0, 3, 1, 0, 0, 7, 2, 1};
        if (grain_env_ < 64 && int32_t(next() & 0xFFFF) < crunch_ * RATE_K[st_.ground & 7] / 2) {
            grain_env_ = 2048 + int32_t(next() & 2047);
        }
        grain_env_ -= grain_env_ >> 6;
        switch (st_.ground) {
        case 1:  // rock: a crackle of stones
            g = (hi * grain_env_ >> 12) / 2 + band / 16;
            break;
        case 2:  // dirt: a low rumble, a stone now and then
            g = g_lp2_ * 5 / 6 + (hi * grain_env_ >> 12) * 5 / 8;
            break;
        case 3:  // mud: a wet wobble, a suck as a tyre pulls free
            g = (g_lp2_ * slosh_ >> 8) / 4;
            if (suck_env_ < 64 && int32_t(next() & 0x3FFFF) < crunch_) {
                suck_env_ = 4096, suck_step_ = (100 + next() % 50) * HZ;
            }
            break;
        case 4:  // sand: a soft hiss
            g = hi / 7 + band / 10;
            break;
        case 5:  // snow: a dense crunch
            g = (band * grain_env_ >> 12) * 3 / 4 + hi / 14;
            break;
        case 6:  // ice: a glassy hiss, the odd tick
            g = hi / 9 + (hi * grain_env_ >> 12) / 3;
            break;
        case 7:  // grass: a swish
            g = (band * (128 + slosh_ / 2) >> 8) * 5 / 8;
            break;
        default:
            break;
        }
        out += g * g_.crunch >> 15;
    }
    if (suck_env_ > 0) {
        suck_phase_ += suck_step_;
        suck_step_ -= suck_step_ >> 13;  // falling
        out += (int32_t(sine_[suck_phase_ >> 24]) * (g_.crunch / 2) >> 15) * suck_env_ >> 12;
        suck_env_ -= (suck_env_ >> 12) + 1;
    }
    if (g_.wade) {  // water at the wheels: a slosh
        out += ((band * slosh_ >> 8) * g_.wade >> 15) / 2 + (hi * g_.wade >> 15) / 16;
    }
    // the winch: a ratchet's clicks while it reels, a creak as the cable strains
    if (g_.click) {
        if (--click_wait_ <= 0) {
            click_env_ = 4096, click_wait_ = RATE / (9 + 22 * reel_ / 255);
        }
    }
    if (click_env_ > 0) {
        click_phase_ += 2700u * HZ;
        out += ((int32_t(sine_[click_phase_ >> 24]) / 2 + hi / 2) * (g_.click / 4) >> 15) * click_env_ >> 12;
        click_env_ -= (click_env_ >> 5) + 1;
    }
    if (g_.creak && creak_env_ <= 0 && --creak_wait_ <= 0) {  // stick and slip
        creak_env_ = 4096, creak_step_ = (110 + next() % 90) * HZ, creak_wait_ = 2500 + int32_t(next() % 9000);
    }
    if (creak_env_ > 0) {
        creak_phase_ += creak_step_ + (next() & 0x7FFFF);
        const int32_t saw = int32_t(creak_phase_ >> 16) - 32768;
        out += ((saw * (g_.creak / 6)) >> 15) * creak_env_ >> 12;
        creak_env_ -= (creak_env_ >> 11) + 1;
    }
    // the music: a soft drone under it (the key's root and fifth, swelling slowly), up to four plucks ringing
    // over it (a soft tone with a little second and third harmonic)
    // (a moment: the drone swells; between phrases it sinks to a breath, so the music rests)
    const int32_t d_target = st_.music == 4 ? 9000 : st_.music ? (phrase_left_ > 0 ? 4096 : 700) : 0;
    drone_gain_ += drone_gain_ < d_target ? 1 : drone_gain_ > d_target ? -1 : 0;  // about 85 ms in or out
    if (drone_gain_ > 0) {
        static const uint32_t ROOT_HZ[4] = {196, 147, 165, 220};
        const uint32_t root = ROOT_HZ[st_.key & 3];
        drone_phase_[0] += root * HZ, drone_phase_[1] += root * 3 / 2 * HZ, swell_ += 1;
        const int32_t sw = 3072 + (sine_[(swell_ >> 14) & 255] >> 5);  // a swell every ~87 s, from half to full
        const int32_t d = (int32_t(sine_[drone_phase_[0] >> 24]) + int32_t(sine_[drone_phase_[1] >> 24]) / 2) * sw >> 12;
        out += (d * (g_.music / 9) >> 15) * drone_gain_ >> 12;
    }
    for (Pluck &p : pluck_) {
        if (p.attack > 0) {  // rising
            p.env += p.attack / 144;
            if (p.env >= p.attack) {
                p.env = p.attack, p.attack = 0;
            }
        }
        if (p.env > 256) {
            p.phase += p.step;
            const int32_t v = p.bar ? sine_[p.phase >> 24] * 9 / 10 + sine_[(p.phase * 4) >> 24] * (p.env >> 12) / 1024  // (the partial dies first)
                              : sine_[p.phase >> 24] + sine_[(p.phase * 2) >> 24] * 3 / 10 + sine_[(p.phase * 3) >> 24] / 10;
            out += int32_t((int64_t(v) * (p.env >> 8) >> 12) * g_.music >> 15);
        }
    }
    // softly limited
    const int32_t a = out < 0 ? -out : out;
    if (a > 20000) {
        const int32_t c = std::min<int32_t>(32000, 20000 + (a - 20000) / 3);
        out = out < 0 ? -c : c;
    }
    return out;
}

void Mixer::mix(int16_t *out, int n)
{
    for (int i = 0; i < n; ++i) {
        if (chunk_ == 0) {
            control();
        }
        chunk_ = (chunk_ + 1) % CHUNK;
        out[i] = int16_t(amp_ ? sample() : 0);
    }
}

}  // namespace games
