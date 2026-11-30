// SPDX-License-Identifier: Apache-2.0
// Effects for the games' 3D scenes, each a small physical thing:
// - clouds (dust, smoke, snow powder, spray mist) billow, climb or settle
//   and drift on the wind; they are drawn solid (a ragged rim, never
//   see-through), lighter on the light's side, and break into smaller lobes
//   as they die;
// - chunks (mud, grit), drops and blades of water fly ballistic and end
//   where they land (the game hears of it: a splat, a ripple);
// - splats and foam lie on the ground or the water (foam drifts and breaks);
// - tracks are quads pressed into the ground, fading;
// - ripples spread on water;
// - motes (snowflakes, leaves, dust) fill the air round the camera.
// Everything lives in fixed pools: nothing is allocated per frame. Each
// effect is drawn on its own, so a scene can sort them with everything else
// (an effect behind a truck is hidden by it).
#pragma once

#include "games_light.h"

namespace games {

enum FxKind : uint8_t { FX_DUST, FX_SMOKE, FX_POWDER, FX_MIST, FX_MUD, FX_GRIT, FX_DROP, FX_BLADE };

struct FxBit {
    V3 p, v;
    float life, total, size, grow, alpha, seed, above;  // above: height over the ground (clouds)
    uint32_t color;
    uint8_t kind;
};

// What effects need of the world. land: a ballistic bit hit the ground
// (or the water, wet): make a splat, a ripple.
class FxWorld {
public:
    virtual ~FxWorld() = default;
    virtual float ground(float x, float z) const = 0;
    virtual bool water(float, float, float *) const
    {
        return false;
    }
    virtual void land(const FxBit &, bool) {}
};

// How effects are drawn this frame. light: the light's direction on the
// screen; avoid: where the player's vehicle is on the screen (x, y, radius in
// pixels) and how deep: clouds between it and the camera are drawn smaller
// over it, so a chase camera still sees what it chases.
struct FxView {
    P2 light{0, -1};
    float avoid_x = -1e9f, avoid_y = 0, avoid_r = 0, avoid_depth = 0;
};
P2 light_screen(const Camera &cam, V3 sun);

// A solid cloud blob at (cx, cy), radius r pixels: cover (0..1) shrinks it
// (thinner means smaller, never see-through); seed shapes its lobes; squash
// flattens it (foam lying on water); flat_base: a flatter, darker underside;
// rim: how much the rim glows in rimc (against a low sun).
void cloud_px(uint16_t *fb, float cx, float cy, float r, C3 lit, C3 shade, float cover, P2 light, float seed, float contrast, C3 rimc, float rim,
              float squash = 1, bool flat_base = true);

class Fx {
public:
    static constexpr int MAX = 240;
    void clear()
    {
        n_ = 0;
    }
    bool emit(FxKind kind, V3 p, V3 v, float size, float life, uint32_t color, float alpha = 1, float grow = 0);
    void step(float dt, V3 wind, FxWorld &world);
    int count() const
    {
        return n_;
    }
    const FxBit &bit(int i) const
    {
        return b_[i];
    }
    void draw(uint16_t *fb, const Camera &cam, const Light &light, int i, const FxView &view) const;
    Rng rng{11};
    // How much of what is emitted is kept (0..1): a game thins its effects where frames run long.
    float density = 1;

private:
    FxBit b_[MAX];
    int n_ = 0;
};

// Which cell (of a square grid) each of a set of items lies in, sorted, so a
// scene drawing cell by cell finds its items without a search per item.
class CellIndex {
public:
    static constexpr int MAX = 1024;
    void clear()
    {
        n_ = 0;
    }
    void add(float x, float z, float cell, int item);  // item < 65536
    void sort();
    // The items in cell (i, j): item(k) for k in [*first, *last).
    void range(int i, int j, int *first, int *last) const;
    int item(int k) const
    {
        return int(e_[k] & 0xFFFF);
    }
    bool empty() const
    {
        return n_ == 0;
    }

private:
    uint64_t e_[MAX];  // the cell (high bits) and the item (low 16): sorted together
    int n_ = 0;
};

// Splats (mud on the ground, its own colour) and foam (white, on water: it
// drifts with vel, grows and breaks up as it fades).
struct Splat {
    V3 p, vel;
    float r, born, fade, turn;
    uint32_t col;
    uint8_t k;
    bool foam;
};
class Splats {
public:
    static constexpr int MAX = 320;
    void clear()
    {
        n_ = head_ = 0;
    }
    void add(const Splat &s);
    void step(float dt, float now);
    void index(float cell);
    void draw_cell(uint16_t *fb, const Camera &cam, const Light &light, const FxWorld &world, int i, int j, float now, P2 light_dir) const;

private:
    Splat s_[MAX];
    struct Shape {  // a splat's outline on the ground, worked out when first drawn (not every frame)
        V3 poly[7];
        bool ok;
    };
    mutable Shape shape_[MAX] = {};
    int n_ = 0, head_ = 0;
    CellIndex cells_;
};

// Tracks: quads (four corners, on the ground) of a colour pressed in by k
// (0..32), fading over fade seconds.
struct Track {
    V3 q[4];
    float born, fade;
    uint32_t col;
    uint8_t k;
};
class Tracks {
public:
    static constexpr int MAX = 640;
    void clear()
    {
        n_ = head_ = 0;
    }
    void add(const Track &t);
    void index(float cell);
    void draw_cell(uint16_t *fb, const Camera &cam, int i, int j, float now) const;

private:
    Track t_[MAX];
    int n_ = 0, head_ = 0;
    CellIndex cells_;
};

// Ripples: rings spreading on water, fading in 1.6 s.
class Ripples {
public:
    static constexpr int MAX = 48;
    void clear()
    {
        n_ = 0;
    }
    void add(V3 p, float now);
    void step(float now);
    void index(float cell);
    void draw_cell(uint16_t *fb, const Camera &cam, int i, int j, float now) const;

private:
    struct R {
        V3 p;
        float born;
    } r_[MAX];
    int n_ = 0;
    CellIndex cells_;
};

// Motes in the air round the camera: snowflakes, leaves, dust, rain.
enum MoteKind : uint8_t { MOTE_SNOW, MOTE_LEAF, MOTE_DUST, MOTE_RAIN };
class Motes {
public:
    static constexpr int MAX = 600;
    void reset(V3 eye, uint32_t seed);
    // fall: m/s down; wind: the air's drift; count: how many are in use.
    void step(float dt, V3 eye, float fall, V3 wind, float now, int count = MAX);
    int count() const
    {
        return MAX;
    }
    V3 pos(int i) const
    {
        return m_[i].p;
    }
    void draw(uint16_t *fb, const Camera &cam, const Light &light, int i, MoteKind kind, float now) const;

private:
    struct M {
        V3 p;
        float phase, sp, cp;  // its phase, and the phase's sine and cosine (the sway without trig per mote)
    } m_[MAX];
};

}  // namespace games
