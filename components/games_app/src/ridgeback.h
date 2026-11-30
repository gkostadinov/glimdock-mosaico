// SPDX-License-Identifier: Apache-2.0
// Ridgeback: an off-road expedition across four regions. Private to the
// Games app: the world (ridgeback_world.cpp), the truck's model and its
// paint, mud, snow and wet (ridgeback_truck.cpp), the drawing
// (ridgeback_draw.cpp) and the game (game_ridgeback.cpp).
#pragma once

#include "games_engine.h"
#include "games_fx.h"
#include "games_model.h"
#include "games_sky.h"
#include "games_terrain.h"
#include "games_vehicle.h"

#include <vector>

namespace games {
namespace rb {

// ---- the world ----------------------------------------------------------------------------------
enum Region { PINE, AUTUMN, DESERT, SNOW, NREGIONS };
constexpr float BAND = 360, CELL = 2.0f, HALF_W = 460;  // regions are bands along z, 360 m deep
constexpr float WORLD_Z = BAND * float(NREGIONS);
const char *region_name(int r);

struct Palette {
    uint32_t zenith, haze, far_hills, near_hills, cloud;
    V3 sun;
    uint32_t sun_col, amb_col;
    float sun_k, amb_k, fog0, fog1;
    uint32_t ground[3], high[2], tuft, flower, trail[2], soft[2], stone[2], strata, bank[2], water, rock[2], track;
};
const Palette &palette(int region);

enum Mat : uint8_t { GROUND, TRAIL, SOFT, STONE, BANK, ICE, NMATS };
enum SiteKind : uint8_t { CAMP, CAIRN, TOWER, CABIN, WRECK, ARCH, FALLS, GIANT, SPRING, OVERLOOK, NKINDS };
struct Site {
    V3 p;
    uint8_t kind, region;
    uint8_t name;  // index into the name list
};
constexpr int MAX_SITES = 48, MAX_TRAIL = 2400;
constexpr uint32_t FIRST_LAND = 0x2B1D9E5u;  // the first expedition's land (the title screen's too): its ground, places and names never change
// Challenge trails: routes through hard ground marked by flag posts, from a
// trailhead (flag 0) to a finish (the last flag); three a region.
constexpr int MAX_CHALLENGES = 12, MAX_FLAGS = 32;
struct Challenge {
    V3 flag[MAX_FLAGS];
    int n;
    uint8_t region, level;  // level 1..3: how hard
};
const char *challenge_name(int i);

// Where a region blends into the next (near the ridge between them): a, b, k.
struct Blend {
    int a, b;
    float k;
};
Blend blend_at(float z);
int region_at(float z);

struct Tree {
    V3 base;
    float h;
    uint8_t kind;  // 0 pine, 1 birch, 2 cactus, 3 bush, 4 snowy pine
    uint32_t tone, seed;
};
struct Rock {
    V3 c;
    float r, ry;
    uint32_t seed;
    uint8_t region;
};

// What a cell holds, worked out once (CellCache).
struct CellInfo {
    float trail;      // distance to the nearest trail, m
    float water;      // the water's level here (-1e9: none)
    uint32_t col[2];  // each triangle's colour (unlit)
    V3 n[2];          // and its normal
    uint8_t mat[2];   // each triangle's material
    bool wet;         // a corner under the water (or the ice)
    bool rock;        // a rock in it
    float tdx, tdz, toff;  // the nearest trail's way (unit) and the centre's offset across it (ruts)
    Rock rk;
    mutable uint16_t lit[2];   // each triangle lit (before fog), for the light of
    mutable uint16_t lit_for;  // this light version (Scenery's; 0: none yet)
};
struct TreeSlot {
    bool has;
    Tree t;
};

class World : public VehicleWorld, public WheelFxWorld {
public:
    void build(uint32_t seed);
    uint32_t seed() const
    {
        return seed_;
    }
    // land
    float height_fn(float x, float z) const;  // the costly one (the cache's source)
    float ground(float x, float z) const override;
    Ground terrain(float x, float z);
    Contact touch(float x, float z) const override;
    float grip(uint8_t surface, bool aired) const override;
    float drag(uint8_t surface) const override;
    float sink(uint8_t surface) const override;
    float sink_at(float x, float z, uint8_t surface) const override;  // the softest spots: a bog, axle deep
    bool water(float x, float z, float *level) const override;
    void land(const FxBit &b, bool wet) override;
    SurfaceLook surface_look(uint8_t surface) const override;
    float grip_k = 1;  // the tyres' own grip (the garage), times the rain's
    float river_z(int region, float x) const;  // the river's line
    float river_level(int region, float x) const;  // its water (or ice), kept below the land on its banks
    float water_level(int region) const
    {
        return water_[region];
    }
    // The distance to the nearest trail; its way there (unit) and which
    // side of it the point lies (signed offset) if asked.
    float trail_distance(float x, float z, V3 *way = nullptr, float *off = nullptr, int *seg = nullptr) const;  // seg: the nearest piece's first point
    const CellInfo &cell(int i, int j);
    const Tree *tree(int bi, int bj);  // the tree in a 6 m block, if any (cached)
    bool rock_in(int i, int j, Rock *out) const;
    bool tree_in(int bi, int bj, Tree *out) const;
    Mat material(float x, float z, float ny, float h) const;
    uint32_t soil(Mat m, int region) const;
    // sites
    int site_count() const
    {
        return n_sites_;
    }
    const Site &site(int i) const
    {
        return sites_[i];
    }
    // The nearest camp (in a region, or in any region open: below open_regions).
    int nearest_camp(V3 p, int region = -1) const;
    int challenge_count() const
    {
        return n_challenges_;
    }
    const Challenge &challenge(int i) const
    {
        return challenges_[i];
    }
    // Big landforms, three a region from the seed: forested ridges, rolling hills, mesas with a ramp up, broad
    // peaks; each one's top is a summit to reach (and the view from it).
    struct Landform {
        float x, z, h, r, len, ca, sa;  // centre, height, half width and half length (m), its long axis (cos, sin)
        float top;                      // the ground at its top (m)
        V3 way[4];                      // its track, roughly: the foot, a third and two thirds of the way, the top
        int16_t track = -1;             // its track's first point (World::trail_points, on to the top by trail_next)
        uint8_t kind, region;           // 0 a ridge or hill, 1 a mesa (a ramp up its +long end), 2 a peak
        bool landmark = false;          // its region's landmark (a mesa's has a butte at its far end)
        bool marked = false;            // known from afar on the skyline: the landmark, or (none found room) the region's tallest
    };
    static constexpr int MAX_LANDFORMS = 3 * NREGIONS;
    int landform_count() const
    {
        return n_landforms_;
    }
    const Landform &landform(int i) const
    {
        return landforms_[i];
    }
    V3 summit(int i) const;              // its top
    const char *summit_name(int i) const;
    float landform_h(float x, float z) const;  // what the landforms add to the ground there
    float knoll_h(float x, float z) const;     // what a lookout's knoll adds there (a rise of its own to look out from)
    bool ramp_blocked(const Landform &mesa, const Landform &o) const;  // another landform on a mesa's ramp (or its foot)
    // The land's colour seen from far off (the outer ring): its ground, the woods darker, the river, snow on the heights.
    uint32_t outer_colour(float x, float z, float h, uint32_t hash) const;
    // Crates hidden off the trails, four a region (paint, spares, Marks inside).
    static constexpr int CRATES = 4 * NREGIONS;
    V3 crate(int i) const
    {
        return crates_[i];
    }
    float rockiness(float x, float z) const;  // > 0.68: a rock field
    float softness(float x, float z) const;   // > 0.7: mud, soft sand, deep snow
    V3 gate(int k) const  // the pass from region k to k + 1
    {
        return {gate_x_[k], 0, BAND * float(k + 1)};
    }
    const V3 *trail_points() const
    {
        return trail_;
    }
    int trail_count() const
    {
        return n_trail_;
    }
    int trail_next(int i) const  // the next point on the same trail, or -1
    {
        return trail_link_[i];
    }
    // set by the game: where mud lands, what the gates let through
    Splats *splats = nullptr;
    Ripples *ripples = nullptr;
    float *clock = nullptr;
    int open_regions = 1;  // regions 0 .. open_regions-1 are open

    mutable Heightfield hf;

    // The far land (the vistas past the near land): an 8 m grid over the whole world, worked out a 64 m block
    // at a time as it first comes into view: each corner's height (the woods' canopy on top, the water's
    // surface over a river) and each cell's colour.
    static constexpr float FAR_CELL = 8;
    static constexpr int FAR_NX = int(2 * HALF_W / FAR_CELL), FAR_NZ = int(WORLD_Z / FAR_CELL), FAR_B = 8;
    // Whether the block holding cell (i, j) is worked out (working it out if this frame's budget allows: one a
    // frame, so new land coming into view never stalls a frame).
    bool far_ready(int i, int j) const
    {
        const int b = (j / FAR_B) * FAR_BX + i / FAR_B;
        if (!far_done_[size_t(b)]) {
            if (far_budget <= 0) {
                return false;
            }
            --far_budget;
            far_block(i / FAR_B, j / FAR_B);
        }
        return true;
    }
    mutable int far_budget = 0;  // blocks that may still be worked out this frame (the draw sets it)
    bool far_known(int i, int j) const  // (whether it is worked out: no work)
    {
        return far_done_[size_t((j / FAR_B) * FAR_BX + i / FAR_B)] != 0;
    }
    // The land's height every 16 m (worked out with the world), for the skyline's far ridges: bilinear.
    static constexpr float COARSE = 16;
    static constexpr int COARSE_NX = int(2 * HALF_W / COARSE) + 1, COARSE_NZ = int(WORLD_Z / COARSE) + 1;
    float coarse_h(float x, float z) const
    {
        const float u = clampf((x + HALF_W) / COARSE, 0, float(COARSE_NX - 1) - 0.001f), v = clampf(z / COARSE, 0, float(COARSE_NZ - 1) - 0.001f);
        const int i = int(u), j = int(v);
        const float fu = u - float(i), fv = v - float(j);
        const int16_t *r0 = coarse_.data() + j * COARSE_NX + i, *r1 = r0 + COARSE_NX;
        return 0.1f * mixf(mixf(float(r0[0]), float(r0[1]), fu), mixf(float(r1[0]), float(r1[1]), fu), fv);
    }
    float far_h(int i, int j) const  // corner (i, j): 0..FAR_NX, 0..FAR_NZ
    {
        return float(far_h_[size_t(j * (FAR_NX + 1) + i)]) * 0.1f;
    }
    uint32_t far_col(int i, int j) const  // cell (i, j)
    {
        return far_col_[size_t(j * FAR_NX + i)];
    }

private:
    static constexpr int FAR_BX = (FAR_NX + FAR_B - 1) / FAR_B, FAR_BZ = (FAR_NZ + FAR_B - 1) / FAR_B;
    mutable std::vector<int16_t> far_h_;    // decimetres
    mutable std::vector<uint32_t> far_col_;
    mutable std::vector<uint8_t> far_done_;
    std::vector<int16_t> coarse_;  // decimetres
    mutable float far_raw_[(FAR_B + 1) * (FAR_B + 1)];  // a block's bare corner heights (far_block's scratch)
    void far_block(int bi, int bj) const;
    uint32_t ground_colour(float x, float z, V3 n, float y, float hv, Mat m) const;  // the land's own colour there (as a cell has it)
    uint32_t seed_ = 1;
    uint32_t salt_ = 0;
    Landform landforms_[MAX_LANDFORMS];
    V3 path_[64];  // a summit track being laid (make_landforms' scratch)
    int n_landforms_ = 0;
    void make_landforms();  // the land's own noise (its ground, mud, rock fields and woods); the first land's is 0
    Site sites_[MAX_SITES];
    int n_sites_ = 0;
    static constexpr int MAX_KNOLLS = 4;  // a region's lookouts and overlooks, on knolls
    float knoll_x_[NREGIONS][MAX_KNOLLS] = {}, knoll_z_[NREGIONS][MAX_KNOLLS] = {}, knoll_h_[NREGIONS][MAX_KNOLLS] = {};
    int n_knolls_[NREGIONS] = {};
    V3 trail_[MAX_TRAIL];
    int16_t trail_link_[MAX_TRAIL];
    uint8_t trail_graded_[MAX_TRAIL] = {};  // 1: a summit's track (laid at its grade: its bed is not smoothed)
    int n_trail_ = 0;
    float gate_x_[NREGIONS] = {};
    float water_[NREGIONS] = {};
    // trail points by coarse cell (32 m), for distance queries
    static constexpr float BUCKET = 32;
    static constexpr int BX = int(2 * HALF_W / BUCKET) + 2, BZ = int(WORLD_Z / BUCKET) + 2;
    uint16_t bucket_first_[BX * BZ + 1];
    std::vector<uint16_t> bucket_items_;  // (as many as the trails need: a segment lies in several buckets)
    CellCache<CellInfo> cells_;
    CellCache<TreeSlot, 32> trees_;
    void add_trail(V3 a, V3 b, uint32_t seed, bool wiggle = true);
    void add_path(const V3 *pts, int n);  // a trail through these points, as they are
    Challenge challenges_[MAX_CHALLENGES];
    Challenge scratch_;  // a trail being tried (World::make_challenges)
    static constexpr int RIVER_N = int(2 * HALF_W / 2) + 2;
    float river_lv_[NREGIONS][RIVER_N];  // each region's river level every 2 m across
    V3 crates_[CRATES] = {};
    int n_challenges_ = 0;
    void make_challenges(Rng &r);
    void index_trails();
};

// ---- the truck ----------------------------------------------------------------------------------
struct Livery {
    uint32_t shadow, mid, light;
    const char *name;
};
const Livery &livery(int i);
constexpr int NLIVERIES = 10, SHOP_LIVERIES = 6;  // the last four come only from crates

// What the truck is fitted with (the garage's parts that show).
// The trucks: the pickup, a short-wheelbase crawler, a canopied wagon.
enum Body { PICKUP, BURRO, BISON, NBODIES };
struct Kit {
    int livery = 0;
    int body = PICKUP;
    bool winch = false, snorkel = false, lightbar = false, rack = false, armour = false;
    int cans = 1;           // jerry cans in the bed (0..2)
    float tyre_r = 0.52f;  // the tyres' radius
    bool operator==(const Kit &o) const
    {
        return livery == o.livery && body == o.body && winch == o.winch && snorkel == o.snorkel && lightbar == o.lightbar && rack == o.rack && armour == o.armour &&
               cans == o.cans && tyre_r == o.tyre_r;
    }
};

using Spot = BodySpot;

// How the truck looks this frame: what it wears, its lamps, its load.
struct TruckLook {
    static constexpr int MAX_SPOTS = VehicleFx::MAX_SPOTS;
    float dirt = 0, dust = 0, snow = 0, wet = 0, tide = 0;  // tide: how high it waded (model y)
    C3 dirt_col{90, 70, 50}, dust_col{200, 170, 120};
    float dusk = 0;  // lamps on above 0.3
    bool braking = false, reversing = false;
    int cargo = 0;               // crates in the bed (0..4)
    float ant_x = 0, ant_z = 0;  // the antenna tip's whip, model space
    float time = 0;
    Spot spots[MAX_SPOTS];
    int n_spots = 0;
    float cut_y = -1e9f;  // wading (or sunk in snow): the surface's height, world
    bool cut_snow = false;
};

class TruckModel {
public:
    void build(const Kit &kit);
    const Kit &kit() const
    {
        return kit_;
    }
    // Where this body's rear axle and its back end are (model z): the Burro is shorter.
    float rear_axle() const
    {
        return rear_z_;
    }
    float back() const
    {
        return back_z_;
    }
    // The truck: its shadow, lamp pool, suspension, body and wheels, glows.
    void draw(uint16_t *fb, const Camera &cam, const Light &light, const Vehicle &v, const TruckLook &look, World &world, uint16_t *mask);
    Model model;
    int64_t us[3] = {};  // with a clock: shadow and pool, suspension, this frame's parts (added up)

private:
    ModelFrame frame_;
    Kit kit_;
    int side_up_[2] = {-1, -1}, side_low_[2] = {-1, -1}, back_face_ = -1, screen_face_ = -1;
    float rear_z_ = -1.3f, back_z_ = -1.92f, antenna_z_ = -1.86f;
    // set while drawing, for the antenna
    const Vehicle *v_ = nullptr;
    const TruckLook *look_ = nullptr;
    const Light *light_ = nullptr;
    static void special(void *ctx, int id, uint16_t *fb, const Camera &cam);
    void side_extra(int s, const P2 *zy, int n, uint32_t col, float gloss);
    // Each mud spot's outline on the body, worked out once (model space; a spot never moves): its key, and
    // up to two pieces (the side's upper and lower faces, or the back) with their faces.
    struct SpotShape {
        float key[4] = {-1, -1, -1, -1};
        uint8_t side = 255;
        int face[2] = {-1, -1}, n[2] = {0, 0};
        V3 q[2][16];
    };
    SpotShape spot_shape_[TruckLook::MAX_SPOTS];
    void frame_box(const Xf &xf, V3 lo, V3 hi, uint32_t color, uint32_t slats);
};

// ---- drawing the world --------------------------------------------------------------------------
struct Weather {
    float rain = 0, snow = 0, dust = 0, cloud = 0;  // 0..1 each
};
// What a frame shows, set by the game.
// A meteorite: a fallen star, glowing, to be winched out of the ground.
struct Meteorite {
    V3 p;
    float size;  // 1..3: how heavy (the winch it needs), how much it pays
    float pull;  // 0..1 out of the ground
    bool on;
};
constexpr int MAX_METEORS = 3;
// Wildlife: a few animals about the truck, grazing and wandering, bolting when it comes close (the game
// moves them; the drawing shows them).
enum Species : uint8_t { DEER, FOX, BOAR, JACKRABBIT, COYOTE, GOAT, HARE, NSPECIES };
struct Animal {
    V3 p{0, 0, 0};
    float yaw = 0, speed = 0, phase = 0, flee = 0, turn_wait = 0;
    uint8_t kind = 0;
    bool on = false, hinted = false;  // (hinted: the player told it can be photographed)
};
constexpr int MAX_ANIMALS = 6;
const char *species_name(int k);  // "a red deer"

struct View {
    Light light;
    SkyStyle sky;
    float time = 0, dusk = 0;
    V3 wind{1, 0, 0.3f};
    Weather weather;
    MoteKind mote = MOTE_LEAF;
    int motes = 0;  // how many motes are in the air
    Fx *fx = nullptr;
    Tracks *tracks = nullptr;
    Splats *splats = nullptr;
    Ripples *ripples = nullptr;
    Motes *air = nullptr;
    const Vehicle *truck = nullptr;
    TruckModel *truck_model = nullptr;
    const TruckLook *look = nullptr;
    bool timing = false;  // time each kind of item (DrawStats::us; a clock call per item, so now and then)
    uint64_t found = 0;   // the places found (by site)
    uint64_t restored = 0;  // the cabins put back in use (by site): lit, smoking
    bool beacon_on = false;  // where the job leads: a beam of light over it
    V3 beacon_at{0, 0, 0};
    bool stranded_on = false;  // a truck stuck in the mud (a recovery job)
    V3 stranded{0, 0, 0};
    float stranded_yaw = 0;
    int trail = -1, trail_next = 0;  // the challenge trail under way and its next flag
    float far = 0;  // how far the far land goes (the vistas, m; 0: none, the haze hides the near land's edge)
    uint16_t summits_done = 0;  // the summits reached (by landform)
    const Animal *animals = nullptr;  // MAX_ANIMALS of them
    const Meteorite *meteors = nullptr;  // MAX_METEORS of them
    uint32_t crates_found = 0;           // (by crate: World::CRATES)
    float streak = -1;                   // a falling star: 0..1 across the sky (-1: none)
    V3 streak_from{0, 0, 0}, streak_to{0, 0, 0};
    uint32_t trails_done = 0;        // (by challenge)
    uint16_t *mask = nullptr;
};
struct DrawStats {
    int cells = 0, big = 0, items = 0;
    int64_t us[11] = {};  // with a clock: time by item kind (0..9), then the sky (10)
};

class Scenery {
public:
    void build(World &world);
    void draw(uint16_t *fb, const Camera &cam, World &world, const View &v, DrawStats *st = nullptr);
    const int64_t *sky_us() const
    {
        return sky_.us;
    }
    void clear_sky_us()
    {
        sky_.us[0] = sky_.us[1] = 0;
    }
    static constexpr float DRAW = 38, NEAR = 17;  // how far the land goes; full detail within NEAR
    static constexpr float OUTER_EXTRA = 200, OUTER_MAX = 330;  // the outer ring's reach past the far land, and at most

private:
    Sky sky_;
    Scene scene_;
    float cover_[W / 2];  // where the land will cover the sky (Sky::set_cover)
    // The ridge lines by azimuth: the regions' own outline (worked out when they change) under the real land's
    // skyline from the camera (112-330 m near, 330-680 m far; worked out a slice a frame as the camera moves)
    static constexpr int RIDGE_N = 512, MAX_SKY_LANDFORMS = 20;
    // the skyline by azimuth: [0] far, [1] near, [2] far landmarks (below 0: none there), [3] that landmark's snowline (9: none)
    float ridge_[4][RIDGE_N + 1], ridge_noise_[2][RIDGE_N + 1], sky_real_[4][RIDGE_N + 1], sky_work_[4][RIDGE_N + 1];
    struct SkyLandform {  // a landform past the land drawn, as the skyline sees it: its azimuth and half width, its top and foot
        float az, half, top, base;  // (rad; elevations as the sky measures them)
        uint8_t kind;               // 0 a ridge, 1 a mesa, 2 a peak, 3 a mesa's butte
        bool snow;                  // its top white
        bool mark;                  // a region's mark (kept clear of the far outline and of a nearer mark in front)
        float d;                    // how far off (m)
    } sky_lf_[MAX_SKY_LANDFORMS];
    int sky_next_ = -1;
    bool sky_have_ = false, ridge_dirty_ = true;
    V3 sky_at_{1e9f, 0, 1e9f};
    int ridge_a_ = -1, ridge_b_ = -1, ridge_k_ = -1;
    static float ridge_profile(void *ctx, float az, int layer);
    static constexpr int BIG_R = 12;                       // big cells either side of the camera's
    uint8_t small_[(2 * BIG_R + 1) * (2 * BIG_R + 1)];     // which big cells are drawn as their four cells
    // rocks by 16 m block (8 x 8 cells): which cells hold one
    struct RockBlock {
        uint8_t n;
        uint8_t cell[14];  // x + 8 * z within the block
    };
    CellCache<RockBlock, 16> rock_blocks_;
    // the light version: cells keep their triangles lit until the light changes enough
    uint16_t light_v_ = 1;
    V3 lit_sun_{0, 0, 0};
    C3 lit_sun_col_{0, 0, 0}, lit_amb_col_{0, 0, 0};
    float lit_k_ = 0, lit_wet_ = -1;
    Model props_[NKINDS];
    Model gate_open_, gate_shut_;
    ModelFrame frame_;  // the props' scratch
    struct F3 {
        V3 v[4];
        int n;
        V3 nrm, c;
        uint32_t col;
        float d;
    };
    static constexpr int MAX_F3 = 72;
    F3 f3_[MAX_F3];
    int nf3_ = 0;
    void f3(std::initializer_list<V3> pts, V3 inside, uint32_t col);
    // Draws the faces made since the last call (far first), fogged as one thing dist away.
    void solid(uint16_t *fb, const Camera &cam, const Light &l, float gloss = 0, float glow = 0, float dist = -1);
    void prism(V3 base, float r, float h, int n, uint32_t col, float r_top = -1, V3 lean = {0, 0, 0});
    void ball(V3 c, float rx, float ry, uint32_t col, uint32_t seed, bool coarse = false);
    void blob(V3 c, float rx, float ry, uint32_t col, uint32_t seed, V3 sway);
    void draw_cell(uint16_t *fb, const Camera &cam, World &w, const View &v, int i, int j, float dist);
    // fan: which sides (bit 0 -z, 1 +x, 2 +z, 3 -x) face full-detail cells: those get their middle corner (no cracks)
    void draw_big(uint16_t *fb, const Camera &cam, World &w, const View &v, int bi, int bj, float dist, int fan);
    const uint16_t *lit_cell(World &w, const View &v, const Camera &cam, int i, int j);  // its two triangles lit (cached)
    void draw_rock(uint16_t *fb, const Camera &cam, const Light &l, const Rock &r, float dist);
    void draw_tree(uint16_t *fb, const Camera &cam, World &w, const View &v, const Tree &t, float dist);
    void draw_site(uint16_t *fb, const Camera &cam, World &w, const View &v, int s);
    void draw_gate(uint16_t *fb, const Camera &cam, World &w, const View &v, int k);
    void draw_beacon(uint16_t *fb, const Camera &cam, World &w, const View &v, V3 at);
    void draw_stranded(uint16_t *fb, const Camera &cam, World &w, const View &v);
    void draw_flag(uint16_t *fb, const Camera &cam, World &w, const View &v, int trail, int flag, float dist);
    void draw_meteor(uint16_t *fb, const Camera &cam, World &w, const View &v, int i, float dist);
    void draw_crate(uint16_t *fb, const Camera &cam, World &w, const View &v, int i, float dist);
    void draw_summit(uint16_t *fb, const Camera &cam, World &w, const View &v, int i, float dist);  // its cairn and flag
    void draw_animal(uint16_t *fb, const Camera &cam, const View &v, const Animal &a, float dist);
    // The far land from r0 to r1 (m), far first, over the sky and under the near land.
    void draw_far(uint16_t *fb, const Camera &cam, World &w, const View &v, float r0, float r1);
    // Past the far land, out to r1: 32 m blocks from the coarse heights, coloured by the region's ground (the
    // land the haze would otherwise hide in one flat band). Far first, drawn before the far land.
    void draw_outer(uint16_t *fb, const Camera &cam, const World &w, const View &v, float r0, float r1);
    struct FarItem {
        float d;
        int16_t i, j;
    };
    static constexpr int MAX_FAR = 900;
    FarItem far_[MAX_FAR];
    Model trailhead_;
    Model cabin_open_;  // a cabin put back in use
    Model stranded_;    // an old work truck stuck in the mud
};

// ---- the game's facts, shared by the files ------------------------------------------------------
enum Part { P_ENGINE, P_TYRES, P_SUSPENSION, P_LOCKERS, P_WINCH, P_SNORKEL, P_TANK, P_LIGHTS, P_ARMOUR, P_RACK, NPARTS };
struct PartInfo {
    const char *name;
    int tiers;
    int price[4];
    const char *what[4];
};
const PartInfo &part_info(int p);
const char *site_kind_name(int k);
const char *site_name(int i);  // by Site::name
const char *site_lore(int i);  // a line of its story
float site_yaw(int s);  // how a site's buildings stand (the draw and the game agree)

}  // namespace rb
}  // namespace games
