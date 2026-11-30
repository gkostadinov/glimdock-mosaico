// SPDX-License-Identifier: Apache-2.0
// A game's sound, made sample by sample (48 kHz mono, 16-bit): its effects
// (short tunes of gliding notes and noise, two at once), a running engine
// (revs, load, a winch's whine, the tyres' slip), what is under the tyres (a
// crunch by surface, a slosh in water), a winch's ratchet and creak, the
// world's bed (wind, rain, birds, crickets) and a sparse music of plucked
// notes, all summed and softly limited. Integer maths in the sample loop.
//
// Plain C++17 (no RTOS calls): the app's audio task owns a Mixer, gives it the
// state a few times a second or more (set), cues effects (play) and calls
// mix() for each block it feeds the speaker. Not thread-safe by itself: the
// app passes the game's state across (atomics) to the task that mixes.
#pragma once

#include <stdint.h>

namespace games {

enum Sound : uint8_t {
    SND_PICKUP, SND_HIT, SND_LEVEL, SND_OVER, SND_POWER, SND_WARN, SND_START, SND_SPLASH,  // (games::EV_* order)
    SND_CLUNK,  // metal on metal: a hook on, a winch let go, a stake driven
    SND_THUD,   // a hard landing
    SND_DISCOVER,  // a place found: three soft rising notes
    SND_FANFARE,   // a trail run, a cabin open again, a pass open: a bright arpeggio
    SND_SHIMMER,   // a meteorite out: a quick sparkle
    SND_COUNT
};

// What sounds now, 0..1 unless said.
struct AudioState {
    bool engine = false;
    float revs = 0, load = 0, whine = 0, slip = 0;
    uint8_t engine_kind = 0;  // its voice: 0 a straight six, 1 a four, 2 a V8, 3 a turbo four, 4 a diesel
    bool bed = false;
    float wind = 0, rain = 0, birds = 0, crickets = 0;
    float crunch = 0;    // the tyres rolling (by speed)
    uint8_t ground = 0;  // on what: 0 nothing, 1 rock, 2 dirt, 3 mud, 4 sand, 5 snow, 6 ice, 7 grass
    float wade = 0;      // water at the wheels while moving
    float reel = 0;      // a winch reeling in (its pace)
    float strain = 0;    // the cable's tension (of the winch's pull)
    uint8_t music = 0;   // the mood: 0 none, 1 the open land, 2 at a camp, 3 night, 4 a moment (a summit's view, a cabin reopened)
    uint8_t key = 0;     // whose tunes: 0..3 (a region's scale)
};

class Mixer {
public:
    // amp: the effects' peak (0 silent .. 20000); the rest sits under it.
    void init(int amp);
    // The level (as init()'s amp, 0..20000) changed while it plays: the next block on is at it.
    void set_level(int amp)
    {
        amp_ = amp < 0 ? 0 : amp > 20000 ? 20000 : amp;
    }
    void play(Sound s);  // an effect: two at once, a third waits its turn
    void set(const AudioState &s);
    // Anything still sounding or fading out (the app may close the speaker when not).
    bool busy() const;
    void mix(int16_t *out, int n);  // n samples

    // (public for the effect tables)
    struct Note {
        uint16_t f0, f1, ms;  // a glide from f0 to f1 Hz over ms (both 0 with noise: plain noise)
        uint8_t level;        // % of the effects' level (0: a rest)
        uint8_t kind;         // 0 tone, 1 noise, 2 low noise (a thump's body)
    };
    struct Effect {
        const Note *notes;
        int count;
    };

private:
    static const Effect EFFECTS[SND_COUNT];
    struct Gains {  // each layer's gains for this chunk (worked out in control(), used per sample)
        uint32_t e_step, w_step, e_res_step, t_step;
        int32_t e_amp, grit, wind, rain, birds, crickets, crunch, wade, click, creak, music;
        int32_t e_decay, e_pulse, e_breath, e_clatter, e_turbo;  // the engine's voice this chunk
    };
    Gains g_{};
    struct Voice {
        const Effect *fx = nullptr;
        int note = 0;
        uint32_t done = 0, frames = 0, phase = 0, step = 0;
        int32_t lp = 0;
    };
    struct Pluck {  // a music note ringing out
        uint32_t phase = 0, step = 0;
        int32_t env = 0, decay = 0;  // env 0..1<<20; decay: multiplier << 16 every 32 samples
        int32_t attack = 0;
        uint8_t bar = 0;  // its tone: 0 a soft string, 1 a struck bar (a marimba's: the fundamental and its 4th partial)
    };
    int amp_ = 0;
    AudioState st_;
    int16_t sine_[256];
    uint32_t rnd_ = 0x9E3779B9u;
    Voice voice_[2];
    int queued_ = -1;
    // the engine: firing pulses (each rings the exhaust's resonance), breath, a diesel's clatter, a turbo's whistle
    uint32_t e_phase_ = 0, w_phase_ = 0, e_res_phase_ = 0, t_phase_ = 0;
    int32_t e_low_ = 0, revs_ = 0, whine_ = 0, e_gain_ = 0, e_env_ = 0, e_clat_ = 0, e_breath_lp_ = 0, e_hp_ = 0, boost_ = 0;
    uint32_t e_fires_ = 0;
    // the bed
    int32_t b_lp1_ = 0, b_lp2_ = 0, b_gain_ = 0, wind_ = 0, rain_ = 0, birds_ = 0, crickets_ = 0, gust_ = 128, gust_to_ = 128, gust_wait_ = 0;
    int chirps_ = 0, note_len_ = 0, note_t_ = 0, gap_ = 0;
    uint32_t chirp_phase_ = 0, f0_ = 0, f1_ = 0, cricket_t_ = 0, cricket_phase_ = 0;
    // the tyres, the water, the winch
    int32_t crunch_ = 0, wade_ = 0, reel_ = 0, strain_ = 0;
    int32_t g_lp1_ = 0, g_lp2_ = 0, grain_env_ = 0, slosh_ = 0, slosh_to_ = 0, slosh_wait_ = 0;
    int32_t suck_env_ = 0;
    uint32_t suck_phase_ = 0, suck_step_ = 0;
    int32_t click_wait_ = 0, click_env_ = 0, creak_env_ = 0, creak_wait_ = 0;
    uint32_t click_phase_ = 0, creak_phase_ = 0, creak_step_ = 0;
    // the music
    uint32_t drone_phase_[2] = {0, 0}, swell_ = 0;
    int32_t drone_gain_ = 0;
    static constexpr int PLUCKS = 4;
    Pluck pluck_[PLUCKS];
    int music_wait_ = 48000 * 6, phrase_left_ = 0, phrase_gap_ = 0, degree_ = 0, motif_ = -1, tune_ = -1, tune_i_ = 0, moment_tune_ = 0;
    int32_t duck_ = 0;  // the engine sitting back while a phrase plays (0..255)
    int chunk_ = 0;  // samples into the current 512-sample control chunk

    uint32_t next()
    {
        rnd_ ^= rnd_ << 13, rnd_ ^= rnd_ >> 17, rnd_ ^= rnd_ << 5;
        return rnd_;
    }
    void control();  // every 512 samples: levels eased, gusts, birds, music phrases
    void start_voice(Voice &v, int sound);
    void pluck(float hz, int level, float ring_s, bool bar = false);
    int32_t sample();
};

}  // namespace games
