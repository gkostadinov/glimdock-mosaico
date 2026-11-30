// SPDX-License-Identifier: Apache-2.0
// The Games app's retro 3D games, drawn in software into a 240 x 240
// RGB565 frame that the app shows doubled on the 480 x 480 panel. No ESP-IDF
// or LVGL here, so the host preview renders the same frames.
#pragma once

#include <stdint.h>

#include <memory>

namespace games {

constexpr int W = 240, H = 240;  // the game's frame
// 0 Ember Crypt, 1 Starbore, 2 Skyglide, 3 Jellystorm, 4 Lunar Flip, 5 Ridge Rally, 6 Tiltway, 7 Grid Siege, 8 Echo Court,
// 9 Ridgeback
constexpr int GAME_COUNT = 10;

// What happened during a step, for sounds and haptics (take_events()).
enum : uint32_t {
    EV_PICKUP = 1u << 0,  // a shard, an orb, a ring
    EV_HIT = 1u << 1,     // damage
    EV_LEVEL = 1u << 2,   // a level or a lap done
    EV_OVER = 1u << 3,    // the game ended
    EV_POWER = 1u << 4,   // the game's action (a flare), a refill
    EV_WARN = 1u << 5,    // running low (oil, time, height)
    EV_SAVE = 1u << 6,    // progress worth keeping now: the app saves the game's blob (save())
    EV_SPLASH = 1u << 7,  // into water
    EV_CLUNK = 1u << 8,   // metal on metal: a hook on, a winch let go, a stake driven
    EV_THUD = 1u << 9,    // a hard landing
    EV_DISCOVER = 1u << 10,  // a place found (with EV_LEVEL or EV_PICKUP for apps that know only those)
    EV_FANFARE = 1u << 11,   // a big step: a trail run, a cabin open again, a pass open, a truck (with EV_LEVEL)
    EV_SHIMMER = 1u << 12,   // a treasure: a meteorite out (with EV_LEVEL)
};

// Steering in -1..1 (x right, y forward or up the screen) from a finger or a
// tilt (the board's top tilted back towards the player is up, in every game),
// a turn of the board itself (the gyroscope: radians this step, + right) and
// the game's one action (a tap, a shake, a sub-board button) for this step.
// absolute: x and y come from the board's tilt, a position the player holds
// (level is the middle), rather than a drag's push. left, right: held down
// (a finger on that half of the screen, or the Interaction module's button:
// flippers); shake: the board was shaken (a nudge).
// button: one of the game's own HUD buttons was tapped (its index, else -1);
// choice: a row of the game's menu was tapped (its index; -2: closed).
// module: the Interaction module is fitted; module_left, module_right: its
// buttons held (a game that asks for WANT_PEDALS gets no action from them).
// look: a finger is dragged while the tilt steers, look_x, look_y from where
// it went down (-1..1, x right, y up), for a game that asks for
// WANT_DRAG_LOOK (it looks around; x and y stay the tilt's).
struct Input {
    float x = 0, y = 0, turn = 0;
    bool action = false, absolute = false, left = false, right = false, shake = false;
    int button = -1, choice = -1;
    bool module = false, module_left = false, module_right = false;
    bool look = false;
    float look_x = 0, look_y = 0;
    int tap_x = -1, tap_y = -1;  // a quick tap anywhere (even one that isn't the action, with two thumbs): where it was, in the frame's pixels (-1: none)
    bool pad = false;            // a game controller is connected (its R1 is the action: prompts say so)
};

// What a game asks of the controls (Game::wants()).
enum : uint32_t {
    WANT_PEDALS = 1u << 0,     // the module's buttons are its pedals: held, never the action
    WANT_DRAG_LOOK = 1u << 1,  // with the tilt steering, a drag looks around (Input::look)
    WANT_TWO_THUMBS = 1u << 2, // by touch: a thumb on the left half steers (x), one on the right is the pedal (y)
    WANT_NO_SHAKE = 1u << 3,   // a shake is never the action (bumps would be)
};

// A game's own buttons, in a row along the bottom (toggles light up when on).
constexpr int HUD_BUTTONS = 4;
struct HudButton {
    char label[12] = "";  // empty: not shown
    bool on = false;
};

// A card the app shows over the frame while it is open (a camp's garage, a
// job board): a title, a line or two, up to six rows (each its words and a
// note on the right; a row not enabled is shown but can't be tapped) and a
// way out. The game changes seq whenever its words change.
constexpr int MENU_ROWS = 6;
struct Menu {
    uint32_t seq = 0;
    bool open = false;
    char title[32] = "", body[160] = "";
    int rows = 0;
    char row[MENU_ROWS][40] = {}, note[MENU_ROWS][20] = {};
    bool enabled[MENU_ROWS] = {};
    char close[16] = "Close";
};

// What the app shows over the frame.
struct Hud {
    int score = 0;
    int lifetime = 0;              // a game that never ends: all it has earned (its Best, as spending lowers the score); else 0
    float meter = 1;               // 0..1
    uint32_t meter_color = 0xFFFFFF;
    const char *meter_name = "";   // "Oil", "Shield", "Time"
    // A second meter under the first (Ridge Rally's car), shown when named.
    float meter2 = 1;
    uint32_t meter2_color = 0xFFFFFF;
    const char *meter2_name = "";
    int stage = 0;                 // how far into its difficulty a run is (0: the game has no stages)
    char line[64] = "";            // a short status: "Depth 2 · 3 of 6 shards"
    HudButton button[HUD_BUTTONS];  // the game's own buttons (Input::button)
    char toast[96] = "";            // a short message shown for a moment when toast_seq changes (two lines at most)
    uint32_t toast_seq = 0;
    // A running engine (Ridgeback's truck): its revs and load, 0..1, which the
    // app hums on the speaker while the game is played (-1: none); with a
    // winch motor's whine and the grit of spinning tyres, 0..1.
    float engine = -1, engine_load = 0, engine_whine = 0, engine_slip = 0;
    uint8_t engine_kind = 0;  // its voice (games_audio.h's AudioState::engine_kind): which engine the truck has
    // The world's sound bed while the game is played, 0..1 each: wind (with its
    // gusts), rain, birds (day, woods), crickets (night).
    float ambient_wind = 0, ambient_rain = 0, ambient_birds = 0, ambient_crickets = 0;
    // Round the truck, 0..1: its tyres rolling (crunch) and on what (ground: games_audio.h's AudioState),
    // water at the wheels, a winch reeling and its cable's strain; the music's mood (0 none, 1 the open land,
    // 2 a camp, 3 night, 4 a moment: a summit's view, a cabin reopened) and key (whose tunes, 0..3).
    float crunch = 0, wade = 0, reel = 0, strain = 0;
    uint8_t ground = 0, music = 0, key = 0;
    // A view the game wants seen bare (Ridgeback's summits), 0..1: past 0.5 the app hides its words, meters and
    // buttons (a tap anywhere is then the game's tap), and shows title large across the lower frame with
    // subtitle under it, when given.
    float cinematic = 0;
    char title[32] = "", subtitle[48] = "";
    // A full-screen map is up: every finger drags it (Input::look, even with two thumbs), the buttons are its own.
    bool map = false;
};

class Game {
public:
    virtual ~Game() = default;
    // A new run; demo: it plays itself, for the title screen (and never ends).
    virtual void reset(uint32_t seed, bool demo) = 0;
    virtual void step(float dt, const Input &in) = 0;  // dt in seconds
    virtual void render(uint16_t *frame) = 0;          // W x H, RGB565 in native byte order
    virtual void hud(Hud *out) const = 0;
    // Why the game ended, for the game-over card.
    virtual const char *ending() const = 0;
    // A developer's shortcut (an RPC on the board, a key on the desktop): op and arg are the game's own; true
    // when it did something. Ridgeback: op 1 parks the truck by summit arg (of those in open regions), stopped, to
    // see its view; op 2 reports what the view waits on, as a message.
    virtual bool debug(int op, int arg)
    {
        (void)op, (void)arg;
        return false;
    }
    // The frame is drawn column-major (x * H + y): see games_common.h.
    virtual bool transposed() const
    {
        return false;
    }
    // What the game asks of the controls (WANT_*).
    virtual uint32_t wants() const
    {
        return 0;
    }
    // A card to show over the frame (nullptr or not open: none).
    virtual const Menu *menu() const
    {
        return nullptr;
    }
    // Progress kept between runs: the game's blob (at most capacity bytes;
    // returns its size, 0: nothing to keep), and back (after reset(), for a
    // played run; false: not taken, the run starts afresh).
    virtual int save(uint8_t *, int) const
    {
        return 0;
    }
    virtual bool load(const uint8_t *, int)
    {
        return false;
    }
    // Where drawing time went since the last call, when a clock is set (tuning).
    virtual void profile(char *out, int capacity)
    {
        if (capacity > 0) {
            out[0] = 0;
        }
    }
    bool over() const
    {
        return over_;
    }
    int score() const
    {
        return score_;
    }
    uint32_t take_events()
    {
        const uint32_t e = events_;
        events_ = 0;
        return e;
    }
    // Tests and tuning: the title screen's pilot plays a real run, one that
    // ends as a played run does (a demo never ends). Call before reset().
    // Skyglide, Ridge Rally, Tiltway, Grid Siege and Echo Court have one; the
    // other games ignore it.
    void set_bot(bool on)
    {
        bot_ = on;
    }

protected:
    bool over_ = false, demo_ = false, bot_ = false;
    int score_ = 0;
    uint32_t events_ = 0;
};

// A size x size thumbnail: the frame's centre (2 * size square) box-filtered 2:1.
void thumbnail(const uint16_t *frame, bool transposed, uint16_t *out, int size);
// A microsecond clock for profile() (the app sets it; none: no profiling).
extern int64_t (*clock_us)();

}  // namespace games
