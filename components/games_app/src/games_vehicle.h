// SPDX-License-Identifier: Apache-2.0
// A vehicle for the games: a rigid body on four wheel discs.
// - Each wheel finds the ground at points round its lower rim (so it climbs
//   a ledge's face instead of popping onto it) and pushes along the line from
//   that point to its centre.
// - Each wheel has a spring, a damper and bump stops; anti-roll bars tie the
//   wheels of an axle.
// - Tyres grip by the load on them and the surface, forward and sideways
//   within one limit. An open differential sends an axle only as much drive
//   as its weaker wheel can take; a locker sends each wheel its own.
// - Low range pulls harder and slower; aired-down tyres grip soft ground and
//   rock better, and roll slower.
// - Points of the body's hull hit the ground; a winch pulls towards an anchor.
// Fixed steps (stable with stiff springs); the world answers ground queries.
// The model space: x right, y up, z ahead; COM is the centre of mass there.
#pragma once

#include "games_fx.h"

namespace games {

// What a wheel or the hull touches.
struct Contact {
    float h;              // the surface's height
    V3 n;                 // its normal
    uint8_t surface;      // the world's own id (a grip table)
    bool rock, ice;       // a rock (no tracks), ice
};

class VehicleWorld {
public:
    virtual ~VehicleWorld() = default;
    virtual Contact touch(float x, float z) const = 0;
    // Grip (about 0.15 ice .. 1 rock) and rolling drag (N per m/s) on a surface;
    // aired: the tyres are aired down.
    virtual float grip(uint8_t surface, bool aired) const = 0;
    virtual float drag(uint8_t surface) const = 0;
    // How deep a spinning tyre can dig into a surface, m (mud, soft sand, deep snow; 0: firm).
    virtual float sink(uint8_t) const
    {
        return 0;
    }
    // The same at a point (a world may have deeper bogs in its softest spots); by default as sink().
    virtual float sink_at(float, float, uint8_t surface) const
    {
        return sink(surface);
    }
    // The water's level at a point, if there is water.
    virtual bool water(float, float, float *) const
    {
        return false;
    }
};

struct VehicleSpec {
    float mass = 1650, radius = 0.52f, width = 0.4f;
    float ext_min = 0.12f, ext_max = 0.6f, free_len = 0.64f, spring = 17000, damper = 2100, arb = 7000;
    V3 inertia{2780, 2970, 760};  // about x (pitch), y (yaw), z (roll)
    V3 com{0, 0.32f, -0.05f};
    V3 mounts[4] = {{-0.95f, 0.3f, 1.32f}, {0.95f, 0.3f, 1.32f}, {-0.95f, 0.3f, -1.3f}, {0.95f, 0.3f, -1.3f}};  // FL FR RL RR
    float drive = 2300, power = 26000, brake = 3800, steer_max = 0.6f;  // per wheel: N; W; N; rad
    float steer_rate = 2.5f, steer_return = 2.5f;                       // how fast the wheels turn, and turn back (rad/s)
    float diff_bias = 0;  // an open axle: the share of the gripping wheel's spare grip that still drives (0 open, 1 locked)
    float low_bias = 0;   // in low range, at least this much (brakes on a spinning wheel: traction control)
    float top_speed = 22, reverse_speed = 6;                             // m/s, in high range
    float low_pull = 1.8f, low_speed = 0.42f;                            // low range: drive times, top speed times
    const V3 *hull = nullptr;                                            // points of the body that hit the ground
    int hull_n = 0;
};

struct VehicleControls {
    float steer = 0, throttle = 0, brake = 0;  // -1..1 (+ right), -1..1 (- reverse), 0..1
    bool diff_lock = false, low_range = false, aired = false;
};

struct VehicleWheel {
    float ext = 0.4f, ext_prev = 0.4f, bump_prev = 0, spin = 0, best = 1;
    bool contact = false, rock = false, water = false, ice = false;
    V3 cp{0, 0, 0}, n{0, 1, 0};
    float load = 0, slip = 0;
    float sink = 0, slip_prev = 0;  // how deep it has dug in, m (soft ground: deeper while it spins, out as it rolls); last step's slip
    float free_spin = 0;            // 0..1: the light wheel of an open axle, spinning away the drive the other can't use
    V3 anchor{0, 0, 0};             // where it stands while held still (static friction), and whether it is
    bool held = false;
    uint8_t surface = 0;
    float hit = 0;  // the fastest its travel has closed (m/s, in contact) since a game last read it and set it to 0
};

class Vehicle {
public:
    VehicleSpec spec;
    VehicleControls ctl;
    V3 p{0, 0, 0}, v{0, 0, 0}, w{0, 0, 0}, accel{0, 0, 0};
    V3 bx{1, 0, 0}, by{0, 1, 0}, bz{0, 0, 1};
    VehicleWheel wheel[4];
    float steer = 0;  // the wheels' angle now (rad), eased towards ctl.steer
    // the winch: anchored to a point, pulling while reeling (the cable shortens)
    bool winch_on = false, reeling = false;
    V3 anchor{0, 0, 0};
    float cable = 0, winch_force = 12000, winch_speed = 0.9f;
    V3 winch_mount{0, 0.2f, 2.15f};
    // this step's worst knock (m/s into the ground at the hull) and the
    // tension in the cable (N)
    float impact = 0, tension = 0;

    void place(V3 at, float yaw, float roll = 0);
    void step(float dt, VehicleWorld &world);
    V3 at(V3 model) const
    {
        const V3 l = model - spec.com;
        return p + bx * l.x + by * l.y + bz * l.z;
    }
    V3 local(V3 world) const
    {
        const V3 d = world - p;
        return spec.com + V3{dot(d, bx), dot(d, by), dot(d, bz)};
    }
    float speed() const
    {
        return dot(v, bz);
    }
    void wheel_axes(int k, V3 *axle, V3 *fwd, V3 *up) const;
    V3 wheel_centre(int k) const
    {
        return at(spec.mounts[k]) - by * wheel[k].ext;
    }
    bool airborne() const
    {
        return !wheel[0].contact && !wheel[1].contact && !wheel[2].contact && !wheel[3].contact;
    }
    // How twisted the axles are (a rock crawl's articulation), metres.
    float articulation() const
    {
        return fabsf((wheel[0].ext + wheel[3].ext) - (wheel[1].ext + wheel[2].ext));
    }
};

// ---- what a vehicle throws up, leaves behind and wears ------------------------------------------
// How a surface behaves under a tyre (the world's own surfaces mapped onto these).
enum SurfaceKind : uint8_t {
    SURF_HARD,    // rock: nothing
    SURF_DUST,    // dry dirt: dust and grit
    SURF_MUD,     // clods, splats, mud on the body
    SURF_SAND,    // a big plume that climbs and lingers
    SURF_POWDER,  // snow: powder and clumps
    SURF_ICE,     // shards when spinning
    SURF_TURF,    // grass: turf torn up when spinning
};
struct SurfaceLook {
    uint8_t kind = SURF_DUST;
    uint32_t soil = 0x9A7A56;  // its colour (clods, dust)
    int track_k = 8;           // how dark the tracks it keeps (0: none)
    uint32_t track = 0x5C4631;
    float dirt = 0.0012f, dust = 0.003f;  // how fast it dirties the body / settles dust on it, per m/s
};
class WheelFxWorld : public FxWorld {
public:
    virtual SurfaceLook surface_look(uint8_t surface) const = 0;
};

// Mud stuck to the body: on a side (0 left, 1 right) or the back (2), at u
// (along the side: model z; across the back: model x) and y.
struct BodySpot {
    uint8_t side;
    float u, y, r, turn;
    uint32_t col;
};

// The vehicle's wear and its effects: once a frame, each wheel throws what
// its surface throws (water: a plunge, sheets, drops, a bow wave and wake),
// leaves tracks; the body takes mud, dust, snow and wet, and dries; the
// exhaust puffs under load; an antenna whips on a spring.
class VehicleFx {
public:
    static constexpr int MAX_SPOTS = 24;
    float dirt = 0, dust = 0, snow = 0, wet = 0, tide = 0;  // tide: how high it waded (model y)
    C3 dirt_col{90, 70, 50}, dust_col{200, 170, 120};
    BodySpot spots[MAX_SPOTS];
    int n_spots = 0;
    float ant_x = 0, ant_z = 0;  // the antenna tip's whip
    // the body: its half width and where its back is (model), the exhaust
    float half_w = 0.76f, back_z = -1.92f, track_w = 0.4f;
    V3 exhaust{0.55f, 0.08f, -2.12f};

    void clear();
    // snowing: snow settles on the body; water_y: the water's level where it
    // wades (when a wheel is in water).
    void step(float dt, const Vehicle &v, WheelFxWorld &world, Fx &fx, Tracks &tracks, Splats &splats, float now, bool snowing);

private:
    struct WheelMark {
        V3 l{0, 0, 0}, r{0, 0, 0};
        bool ok = false, was_water = false;
    } marks_[4];
    float ant_vx_ = 0, ant_vz_ = 0;
    void wheel_fx(int k, float dt, const Vehicle &v, WheelFxWorld &world, Fx &fx, Splats &splats, float now);
};

}  // namespace games
