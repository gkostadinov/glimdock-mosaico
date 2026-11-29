// SPDX-License-Identifier: Apache-2.0
// Ridgeback: an off-road expedition across four regions, an original game
// inspired by the gameplay of slow, careful off-road driving games.
// - Drive a 4x4 pickup (games_vehicle.h) on trails and across country:
//   low range, lockers and aired-down tyres for the hard parts, a winch to a
//   tree or a rock when stuck, a tap to right it when it rolls.
// - Camps have a job board (deliver cargo, scout a place, a timed trial), fuel,
//   repairs, a garage of ten parts in four tiers and paint.
// - Places to find (cairns, lookouts, cabins, wrecks, arches, falls, giant
//   trees, hot springs, overlooks) pay and fill a logbook; the map fills in
//   where the truck has been.
// - Reputation from jobs opens the pass to the next region: Pine Ridge, Birch
//   Hollow, Red Mesa, Frost Pass; each harder, each paying more.
// - Fuel and the truck's condition matter; nothing ends the run (a tow back
//   to camp costs Marks). Day turns to night; rain, dust and snow come and go.
// Progress is saved (save()/load()): Marks, reputation, parts, places found,
// the map, the job in hand.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "ridgeback.h"

namespace games {
namespace rb {

namespace {
const PartInfo PARTS[NPARTS] = {
    {"Engine", 4, {0, 400, 1100, 2600}, {"Stock 2.4", "Ported 2.4", "3.0 six", "3.0 turbo"}},
    {"Tyres", 4, {0, 300, 900, 2200}, {"All-terrain 31", "Mud-terrain 32", "Mud 33", "Competition 35"}},
    {"Suspension", 4, {0, 350, 1000, 2400}, {"Stock", "Lift kit", "Long travel", "Remote reservoir"}},
    {"Lockers", 4, {0, 500, 1200, 2500}, {"Open diffs", "Lockers", "Low gears", "Crawl gears"}},
    {"Winch", 4, {0, 450, 1100, 2300}, {"None", "9 kN, 22 m", "13 kN, 30 m", "18 kN, 40 m"}},
    {"Snorkel", 4, {0, 250, 700, 1600}, {"Wades 0.5 m", "Wades 0.8 m", "Wades 1.0 m", "Wades 1.2 m"}},
    {"Fuel tank", 4, {0, 200, 600, 1400}, {"40 L, 1 can", "55 L, 1 can", "70 L, 2 cans", "90 L, 2 cans"}},
    {"Lights", 4, {0, 200, 550, 1300}, {"Headlamps", "Light bar", "Bright bar", "Spot lamps"}},
    {"Armour", 4, {0, 300, 850, 2000}, {"None", "Skid plate", "Sliders", "Full armour"}},
    {"Rack", 4, {0, 250, 700, 1600}, {"1 crate", "Rack, 2 crates", "3 crates", "4 crates"}},
};
const int REP_GATE[NREGIONS] = {0, 60, 200, 450};  // reputation that opens each region
const float REGION_PAY[NREGIONS] = {1, 1.4f, 1.9f, 2.6f};
const int LIVERY_PRICE = 150;
const char *const SURFACE_NAMES[NMATS][NREGIONS] = {
    {"Grass", "Meadow", "Sand", "Snow"},       {"Trail", "Trail", "Trail", "Snow trail"}, {"Mud", "Mud", "Soft sand", "Deep snow"},
    {"Rock", "Rock", "Slickrock", "Rock"},     {"Bank", "Bank", "Wash", "Bank"},          {"Ice", "Ice", "Ice", "Ice"},
};

constexpr float STEP = 1.f / 120;  // physics
constexpr float DAY = 720;         // seconds a day takes (nights go faster)
constexpr int EXX = 46, EXZ = 72;  // the explored map: 20 m cells
constexpr float EXC = 20;
constexpr int EXPLORED_BYTES = (EXX * EXZ + 7) / 8;
constexpr uint32_t SAVE_MAGIC = 0x52444742;  // "RDGB"
constexpr uint16_t SAVE_VERSION = 1;

// The hull: points of the body that touch the ground.
const V3 HULL[] = {
    {-0.78f, 0.06f, 2.05f}, {0.78f, 0.06f, 2.05f}, {-0.78f, 0.06f, -2.09f}, {0.78f, 0.06f, -2.09f}, {-0.78f, 0.54f, 1.9f},
    {0.78f, 0.54f, 1.9f},   {-0.78f, 0.8f, -1.92f}, {0.78f, 0.8f, -1.92f},  {-0.68f, 1.4f, 0.5f},   {0.68f, 1.4f, 0.5f},
    {-0.68f, 1.42f, -0.78f}, {0.68f, 1.42f, -0.78f}, {0, 0.05f, 0},         {-0.78f, 0.3f, 0},      {0.78f, 0.3f, 0},
};

enum JobKind : uint8_t { J_NONE, J_DELIVER, J_SCOUT, J_TRIAL };
struct Job {
    uint8_t kind = J_NONE, from = 0, to = 0, crates = 0;
    bool fragile = false;
    int pay = 0, rep = 0;
    float par = 0, time = 0, value = 1;  // trial: par and the clock; deliver: what the cargo is still worth
};
enum MenuKind { M_NONE, M_CAMP, M_JOBS, M_GARAGE, M_GARAGE2, M_PAINT, M_LOG, M_FIELD, M_CONFIRM };

float sq(float x)
{
    return x * x;
}
float flat_dist(V3 a, V3 b)
{
    return sqrtf(sq(a.x - b.x) + sq(a.z - b.z));
}

// The saved progress, written field by field.
struct Writer {
    uint8_t *p;
    int cap, n = 0;
    template <class T>
    void put(const T &v)
    {
        if (n + int(sizeof(T)) <= cap) {
            memcpy(p + n, &v, sizeof(T));
        }
        n += int(sizeof(T));
    }
    void bytes(const uint8_t *b, int len)
    {
        if (n + len <= cap) {
            memcpy(p + n, b, size_t(len));
        }
        n += len;
    }
};
struct Reader {
    const uint8_t *p;
    int size, n = 0;
    bool ok = true;
    template <class T>
    T get()
    {
        T v{};
        if (n + int(sizeof(T)) <= size) {
            memcpy(&v, p + n, sizeof(T));
        } else {
            ok = false;
        }
        n += int(sizeof(T));
        return v;
    }
    void bytes(uint8_t *b, int len)
    {
        if (n + len <= size) {
            memcpy(b, p + n, size_t(len));
        } else {
            ok = false;
        }
        n += len;
    }
};
}  // namespace

const PartInfo &part_info(int p)
{
    return PARTS[std::clamp(p, 0, NPARTS - 1)];
}

class Ridgeback : public Game {
public:
    Ridgeback()
    {
        world_.splats = &splats_;
        world_.ripples = &ripples_;
        world_.clock = &time_;
        truck_.spec.hull = HULL;
        truck_.spec.hull_n = int(sizeof(HULL) / sizeof(HULL[0]));
        cam_.focal = 150;
    }

    void reset(uint32_t seed, bool demo) override
    {
        demo_ = demo, over_ = false, events_ = 0;
        (void)seed;
        new_expedition();
        if (demo) {  // the title screen: a kitted truck exploring at a gentle pace
            tiers_[P_WINCH] = tiers_[P_SNORKEL] = tiers_[P_LIGHTS] = tiers_[P_RACK] = 1;
            tiers_[P_TYRES] = tiers_[P_SUSPENSION] = 1;
            livery_ = 0;
            tod_ = 0.36f;
            apply_parts();
        }
    }

    bool load(const uint8_t *d, int size) override
    {
        if (demo_ || !d || size < 12) {
            return false;
        }
        Reader r{d, size};
        if (r.get<uint32_t>() != SAVE_MAGIC || r.get<uint16_t>() != SAVE_VERSION) {
            return false;
        }
        r.get<uint16_t>();
        const uint32_t seed = r.get<uint32_t>();
        const int32_t marks = r.get<int32_t>(), lifetime = r.get<int32_t>(), rep = r.get<int32_t>();
        uint8_t tiers[NPARTS];
        r.bytes(tiers, NPARTS);
        const uint8_t livery = r.get<uint8_t>(), owned = r.get<uint8_t>(), cans = r.get<uint8_t>(), camp = r.get<uint8_t>();
        const uint64_t found = r.get<uint64_t>();
        uint8_t explored[EXPLORED_BYTES];
        r.bytes(explored, EXPLORED_BYTES);
        const float fuel = r.get<float>(), cond = r.get<float>(), tod = r.get<float>(), dist = r.get<float>();
        const uint32_t jobs = r.get<uint32_t>();
        Job j;
        j.kind = r.get<uint8_t>(), j.from = r.get<uint8_t>(), j.to = r.get<uint8_t>(), j.crates = r.get<uint8_t>();
        j.fragile = r.get<uint8_t>() != 0;
        j.pay = r.get<int32_t>(), j.rep = r.get<int32_t>();
        j.par = r.get<float>(), j.time = r.get<float>(), j.value = r.get<float>();
        if (!r.ok) {
            return false;
        }
        if (seed != world_.seed()) {
            world_.build(seed);
            scenery_.build(world_);
        }
        marks_ = marks, lifetime_ = lifetime, rep_ = rep;
        for (int i = 0; i < NPARTS; ++i) {
            tiers_[i] = std::min<uint8_t>(tiers[i], 3);
        }
        livery_ = std::min<int>(livery, NLIVERIES - 1), owned_ = owned | 1, cans_ = cans;
        found_ = found;
        memcpy(explored_, explored, sizeof(explored_));
        jobs_done_ = int(jobs), distance_ = dist;
        job_ = j.kind <= J_TRIAL && j.to < world_.site_count() ? j : Job{};
        camp_ = camp < world_.site_count() && world_.site(camp).kind == CAMP ? camp : 0;
        world_.open_regions = open_regions();
        if (world_.site(camp_).region >= world_.open_regions) {  // never a camp past a closed pass
            camp_ = world_.nearest_camp(world_.site(camp_).p);
        }
        apply_parts();
        fuel_ = clampf(fuel, 0, tank()), condition_ = clampf(cond, 0, 1), tod_ = fmodf(std::max(0.f, tod), 1);
        spawn_at_camp(camp_);
        score_ = marks_;
        toast("Back at %s", site_name(world_.site(camp_).name));
        refresh_hud_line();
        return true;
    }

    int save(uint8_t *out, int cap) const override
    {
        if (demo_) {
            return 0;
        }
        Writer w{out, cap};
        w.put(SAVE_MAGIC);
        w.put(SAVE_VERSION);
        w.put(uint16_t(0));
        w.put(world_.seed());
        w.put(int32_t(marks_));
        w.put(int32_t(lifetime_));
        w.put(int32_t(rep_));
        w.bytes(tiers_, NPARTS);
        w.put(uint8_t(livery_));
        w.put(uint8_t(owned_));
        w.put(uint8_t(cans_));
        w.put(uint8_t(camp_));
        w.put(found_);
        w.bytes(explored_, EXPLORED_BYTES);
        w.put(fuel_);
        w.put(condition_);
        w.put(tod_);
        w.put(distance_);
        w.put(uint32_t(jobs_done_));
        w.put(job_.kind);
        w.put(job_.from);
        w.put(job_.to);
        w.put(job_.crates);
        w.put(uint8_t(job_.fragile));
        w.put(int32_t(job_.pay));
        w.put(int32_t(job_.rep));
        w.put(job_.par);
        w.put(job_.time);
        w.put(job_.value);
        return w.n <= cap ? w.n : 0;
    }

    void step(float dt, const Input &input) override
    {
        dt = std::min(dt, 0.1f);
        // the player's buttons and menu, first
        if (!demo_) {
            if (input.choice != -1 && menu_.open) {
                choose(input.choice);
            }
            if (input.button >= 0) {
                button(input.button);
            }
            if (input.action) {
                action();
            }
        }
        if (menu_.open || map_open_) {  // the world waits while a card or the map is up
            refresh_hud_line();
            return;
        }
        time_ += dt;
        // the clock: nights go faster
        const float night = dusk();
        tod_ = fmodf(tod_ + dt / DAY * (night > 0.5f ? 2.2f : 1.f), 1.f);
        weather_step(dt);
        Input in = input;
        if (demo_ || bot_) {
            in = autopilot(dt);
        }
        prof_step_.start();
        drive(dt, in);
        prof_step_.mark(0);
        // the world round the truck
        const V3 wind = wind_now();
        fx_.step(dt, wind, world_);
        splats_.step(dt, time_);
        ripples_.step(time_);
        prof_step_.mark(1);
        wear_.step(dt, truck_, world_, fx_, tracks_, splats_, time_, weather_.snow > 0.3f && region_ == SNOW);
        if (weather_.rain > 0.2f) {
            wear_.wet = std::max(wear_.wet, weather_.rain * 0.85f);
        }
        for (int k = 0; k < 4; ++k) {
            const VehicleWheel &w = truck_.wheel[k];
            float level;
            if (w.water && fabsf(truck_.speed()) > 0.5f && fx_.rng.f() < dt * 2.5f && world_.water(w.cp.x, w.cp.z, &level)) {
                ripples_.add({w.cp.x, level + 0.02f, w.cp.z}, time_);
            }
        }
        prof_step_.mark(2);
        air_.step(dt, cam_.pos, mote_ == MOTE_RAIN ? 9.f : mote_ == MOTE_SNOW ? 1.1f : 0.5f, wind * (mote_ == MOTE_RAIN ? 0.4f : 1.f), time_, motes_);
        prof_step_.mark(3);
        if (!demo_) {
            progress(dt);
        }
        chase(dt);
        refresh_hud_line();
        prof_step_.mark(4);
    }

    void render(uint16_t *fb) override
    {
        prof_.start();
        View v;
        set_light(&v);
        v.time = time_;
        v.dusk = dusk();
        v.wind = wind_now();
        v.weather = weather_;
        v.mote = mote_;
        v.motes = motes_;
        v.fx = &fx_;
        v.tracks = &tracks_;
        v.splats = &splats_;
        v.ripples = &ripples_;
        v.air = &air_;
        v.truck = &truck_;
        v.truck_model = &model_;
        fill_look();
        v.look = &look_;
        v.found = found_;
        v.beacon = job_.kind != J_NONE ? job_.to : -1;
        v.mask = mask_;
        v.timing = (++frame_ & 7) == 0;  // the scene timed by kind every eighth frame
        scenery_.draw(fb, cam_, world_, v, &stats_);
        if (v.timing) {
            for (int k = 0; k < 11; ++k) {
                detail_[k] += stats_.us[k];
            }
            ++detail_frames_;
        }
        ++sky_frames_;
        if (truck_.winch_on) {  // the cable, taut
            const V3 hook = truck_.at(truck_.winch_mount);
            const uint16_t c = to565(mixc(c3(0x3A3A38), c3(v.light.haze), v.light.fog(length(hook - cam_.pos))));
            cam_.edge_world(fb, hook, truck_.anchor, c);
            cam_.edge_world(fb, hook + V3{0, 0.02f, 0}, truck_.anchor + V3{0, 0.02f, 0}, c);
        }
        prof_.mark(0);
        if (map_open_) {
            draw_map(fb);
        } else {
            draw_minimap(fb);
            draw_compass(fb);
        }
        prof_.mark(1);
    }

    void hud(Hud *out) const override
    {
        out->score = marks_;
        out->meter = clampf(fuel_ / tank(), 0, 1);
        out->meter_color = fuel_ / tank() < 0.2f ? 0xFF6A3A : 0xFFC04A;
        out->meter_name = "Fuel";
        out->meter2 = condition_;
        out->meter2_color = condition_ < 0.3f ? 0xFF5040 : condition_ < 0.6f ? 0xF0C040 : 0x7ED060;
        out->meter2_name = "Truck";
        out->stage = open_regions();
        snprintf(out->line, sizeof(out->line), "%s", line_);
        const char *labels[HUD_BUTTONS] = {"Low", "Lock", "Air", "Winch"};
        const bool on[HUD_BUTTONS] = {low_, lock_, aired_, truck_.winch_on};
        for (int i = 0; i < HUD_BUTTONS; ++i) {
            snprintf(out->button[i].label, sizeof(out->button[i].label), "%s", labels[i]);  // (shown only in play: the preview's runs play themselves)
            out->button[i].on = on[i];
        }
        snprintf(out->toast, sizeof(out->toast), "%s", toast_);
        out->toast_seq = toast_seq_;
    }

    const Menu *menu() const override
    {
        return &menu_;
    }

    const char *ending() const override
    {
        return "Parked for the night";
    }

    void profile(char *out, int capacity) override
    {
        prof_.report(out, capacity);
        int n = int(strlen(out));
        snprintf(out + n, size_t(std::max(0, capacity - n)), "; step: ");
        n = int(strlen(out));
        prof_step_.report(out + n, capacity - n);
        n = int(strlen(out));
        snprintf(out + n, size_t(std::max(0, capacity - n)), "; %d+%d cells, %d items", stats_.cells, stats_.big, stats_.items);
        if (prof_detail) {
            static const char *const K[11] = {"cell", "big", "rock", "tree", "site", "gate", "beam", "fx", "mote", "truck", "sky"};
            for (int k = 0; k < 11; ++k) {
                const int m = int(strlen(out));
                snprintf(out + m, size_t(std::max(0, capacity - m)), " %s %.2f", K[k], double(detail_[k]) / 1000.0 / std::max(1, detail_frames_));
                detail_[k] = 0;
            }
            detail_frames_ = 0;
            const int64_t *sk = scenery_.sky_us(), f = std::max<int64_t>(1, sky_frames_);
            const int m = int(strlen(out));
            snprintf(out + m, size_t(std::max(0, capacity - m)), " | sky grad %.1f clouds %.1f | truck shadow %.1f struts %.1f parts %.1f order %.1f paint %.1f line %.1f",
                     double(sk[0]) / 1000.0 / double(f), double(sk[1]) / 1000.0 / double(f), double(model_.us[0]) / 1000.0 / double(f),
                     double(model_.us[1]) / 1000.0 / double(f), double(model_.us[2]) / 1000.0 / double(f), double(model_us[0]) / 1000.0 / double(f),
                     double(model_us[1]) / 1000.0 / double(f), double(model_us[2]) / 1000.0 / double(f));
            scenery_.clear_sky_us();
            model_.us[0] = model_.us[1] = model_.us[2] = 0;
            model_us[0] = model_us[1] = model_us[2] = 0;
            sky_frames_ = 0;
        }
    }

private:
    World world_;
    Scenery scenery_;
    TruckModel model_;
    Vehicle truck_;
    VehicleFx wear_;
    TruckLook look_;
    Fx fx_;
    Tracks tracks_;
    Splats splats_;
    Ripples ripples_;
    Motes air_;
    Camera cam_;
    V3 eye_{0, 0, 0};
    bool eye_set_ = false;
    uint16_t mask_[W * H];
    Profile prof_{{"scene", "overlay"}};
    Profile prof_step_{{"phys", "fx", "wear", "air", "misc"}};
    DrawStats stats_;
    int64_t detail_[11] = {};
    int detail_frames_ = 0, sky_frames_ = 0;
    uint32_t frame_ = 0;
    static constexpr bool prof_detail = true;
    // progress
    int marks_ = 0, lifetime_ = 0, rep_ = 0, livery_ = 0, owned_ = 1, cans_ = 1, camp_ = 0, jobs_done_ = 0;
    uint8_t tiers_[NPARTS] = {};
    uint64_t found_ = 0;
    uint8_t explored_[EXPLORED_BYTES] = {};
    float distance_ = 0;
    Job job_, offers_[3];
    // the run
    float time_ = 0, tod_ = 0.3f, fuel_ = 40, condition_ = 1;
    bool low_ = false, lock_ = false, aired_ = false, map_open_ = false;
    int region_ = 0, last_region_ = 0;
    float knock_wait_ = 0, flipped_for_ = 0, explore_wait_ = 0, low_fuel_warned_ = 0, gate_wait_ = 0, deep_wait_ = 0, save_wait_ = 0;
    bool rolled_ = false;
    Weather weather_, weather_goal_;
    float weather_wait_ = 60;
    MoteKind mote_ = MOTE_LEAF;
    int motes_ = 0;
    char line_[64] = "";
    char toast_[64] = "";
    uint32_t toast_seq_ = 0;
    Menu menu_;
    MenuKind menu_kind_ = M_NONE;
    // the pilot
    int pilot_i_ = -1, pilot_dir_ = 1;
    float pilot_stuck_ = 0, pilot_back_ = 0;
    int16_t line_of_[MAX_TRAIL] = {};
    Rng rng_{5};

    // ---- set-up ------------------------------------------------------------------------------------
    void new_expedition()
    {
        world_.build(0x2B1D9E5u);
        scenery_.build(world_);
        index_lines();
        marks_ = 150, lifetime_ = 0, rep_ = 0, livery_ = 0, owned_ = 1, cans_ = 1, jobs_done_ = 0;
        memset(tiers_, 0, sizeof(tiers_));
        found_ = 0;
        memset(explored_, 0, sizeof(explored_));
        distance_ = 0;
        job_ = Job{};
        time_ = 0, tod_ = 0.3f, condition_ = 1;
        low_ = lock_ = aired_ = map_open_ = false;
        weather_ = weather_goal_ = Weather{};
        weather_wait_ = 90;
        menu_ = Menu{};
        menu_kind_ = M_NONE;
        toast_[0] = 0;
        apply_parts();
        fuel_ = tank();
        world_.open_regions = 1;
        camp_ = world_.nearest_camp({0, 0, 30}, 0);
        spawn_at_camp(camp_);
        score_ = marks_;
        refresh_hud_line();
    }

    void index_lines()
    {
        int line = 0;
        for (int i = 0; i < world_.trail_count(); ++i) {
            line_of_[i] = int16_t(line);
            if (world_.trail_next(i) < 0) {
                ++line;
            }
        }
    }

    void apply_parts()
    {
        VehicleSpec &s = truck_.spec;
        static const float POWER[4] = {26000, 30000, 35000, 41000}, DRIVE[4] = {2300, 2500, 2750, 3000}, TOP[4] = {20, 22, 24, 26};
        static const float RADIUS[4] = {0.5f, 0.52f, 0.55f, 0.58f}, GRIP[4] = {1, 1.06f, 1.12f, 1.18f};
        static const float EXT[4] = {0.5f, 0.6f, 0.7f, 0.8f}, SPRING[4] = {19000, 17000, 15500, 14500}, ARB[4] = {8000, 7000, 5500, 4500};
        static const float LOW[4] = {1.8f, 1.8f, 2.1f, 2.5f}, LOWV[4] = {0.42f, 0.42f, 0.36f, 0.3f};
        static const float WFORCE[4] = {0, 9000, 13000, 18000};
        s.power = POWER[tiers_[P_ENGINE]], s.drive = DRIVE[tiers_[P_ENGINE]], s.top_speed = TOP[tiers_[P_ENGINE]];
        s.radius = RADIUS[tiers_[P_TYRES]];
        s.ext_max = EXT[tiers_[P_SUSPENSION]], s.free_len = s.ext_max + 0.04f, s.spring = SPRING[tiers_[P_SUSPENSION]], s.arb = ARB[tiers_[P_SUSPENSION]];
        s.low_pull = LOW[tiers_[P_LOCKERS]], s.low_speed = LOWV[tiers_[P_LOCKERS]];
        truck_.winch_force = WFORCE[tiers_[P_WINCH]];
        grip_base_ = GRIP[tiers_[P_TYRES]];
        if (tiers_[P_LOCKERS] == 0) {
            lock_ = false;
        }
        Kit kit;
        kit.livery = livery_;
        kit.winch = tiers_[P_WINCH] > 0;
        kit.snorkel = tiers_[P_SNORKEL] > 0;
        kit.lightbar = tiers_[P_LIGHTS] > 0;
        kit.rack = tiers_[P_RACK] > 0;
        kit.armour = tiers_[P_ARMOUR] > 0;
        kit.cans = std::min(2, cans_max());
        kit.tyre_r = s.radius;
        if (!(kit == model_.kit()) || model_.model.parts.empty()) {
            model_.build(kit);
        }
        wear_.half_w = 0.76f, wear_.back_z = -1.92f, wear_.track_w = 0.4f;
    }
    float grip_base_ = 1;

    float tank() const
    {
        static const float T[4] = {40, 55, 70, 90};
        return T[tiers_[P_TANK]];
    }
    int cans_max() const
    {
        return tiers_[P_TANK] >= 2 ? 2 : 1;
    }
    float wade() const
    {
        static const float D[4] = {0.5f, 0.8f, 1.0f, 1.2f};
        return D[tiers_[P_SNORKEL]];
    }
    float winch_reach() const
    {
        static const float R[4] = {0, 22, 30, 40};
        return R[tiers_[P_WINCH]];
    }
    float armour() const
    {
        static const float A[4] = {1, 0.75f, 0.55f, 0.4f};
        return A[tiers_[P_ARMOUR]];
    }
    int crates_max() const
    {
        return tiers_[P_RACK] + 1;
    }
    int open_regions() const
    {
        int n = 1;
        while (n < NREGIONS && rep_ >= REP_GATE[n]) {
            ++n;
        }
        return n;
    }

    // Where a camp's spot to park is: in front of its workshop, facing out.
    void spawn_at_camp(int c)
    {
        const Site &s = world_.site(c);
        const float yaw = site_yaw(c);
        const V3 x{cosf(yaw), 0, -sinf(yaw)}, z{sinf(yaw), 0, cosf(yaw)};
        const V3 p = s.p + x * -1.5f + z * 9.f;
        truck_.place({p.x, world_.ground(p.x, p.z) + 1.15f, p.z}, yaw);
        for (int k = 0; k < 90; ++k) {  // settle on its springs
            truck_.step(STEP, world_);
        }
        truck_.v = truck_.w = {0, 0, 0};
        wear_.clear();
        fx_.clear();
        tracks_.clear();
        splats_.clear();
        ripples_.clear();
        air_.reset(truck_.p, 17);
        eye_set_ = false;
        region_ = last_region_ = region_at(truck_.p.z);
        pilot_i_ = -1;
        chase(1);
        world_.open_regions = open_regions();
    }

    // ---- light, weather ------------------------------------------------------------------------------
    float sun_elevation() const
    {
        return sinf((tod_ - 0.25f) * TAU);
    }
    float dusk() const
    {
        return smoothstep(0.22f, -0.1f, sun_elevation());
    }
    V3 wind_now() const
    {
        const float k = 1 + weather_.rain * 0.8f + weather_.dust * 1.6f + weather_.snow * 0.6f;
        return V3{1.1f + 0.6f * sinf(time_ * 0.31f), 0, 0.35f + 0.2f * sinf(time_ * 0.17f)} * k;
    }

    void weather_step(float dt)
    {
        weather_wait_ -= dt;
        if (weather_wait_ <= 0) {
            weather_wait_ = rng_.range(120, 240);
            weather_goal_ = Weather{};
            const float r = rng_.f();
            switch (region_) {
            case DESERT:
                weather_goal_.dust = r < 0.3f ? 1.f : 0;
                break;
            case SNOW:
                weather_goal_.cloud = r < 0.7f ? 1.f : 0;
                weather_goal_.snow = r < 0.42f ? 1.f : 0;
                break;
            default:
                weather_goal_.cloud = r < 0.5f ? 1.f : 0;
                weather_goal_.rain = r < 0.25f ? 1.f : 0;
            }
        }
        auto ease = [&](float &v, float goal) {
            v += clampf(goal - v, -dt / 20, dt / 20);
        };
        ease(weather_.rain, region_ == DESERT || region_ == SNOW ? 0 : weather_goal_.rain);
        ease(weather_.snow, region_ == SNOW ? weather_goal_.snow : 0);
        ease(weather_.dust, region_ == DESERT ? weather_goal_.dust : 0);
        ease(weather_.cloud, std::max(weather_goal_.cloud, std::max(weather_.rain, weather_.snow)));
        // what fills the air
        if (weather_.rain > 0.1f) {
            mote_ = MOTE_RAIN, motes_ = int(380 * weather_.rain);
        } else if (weather_.snow > 0.1f || region_ == SNOW) {
            mote_ = MOTE_SNOW, motes_ = int(40 + 300 * weather_.snow);
        } else if (weather_.dust > 0.1f || region_ == DESERT) {
            mote_ = MOTE_DUST, motes_ = int(20 + 140 * weather_.dust);
        } else if (region_ == AUTUMN) {
            mote_ = MOTE_LEAF, motes_ = 50;
        } else {
            mote_ = MOTE_DUST, motes_ = 16;
        }
        world_.grip_k = grip_base_ * (1 - 0.12f * weather_.rain);
    }

    void set_light(View *v) const
    {
        const Blend B = blend_at(truck_.p.z);
        const Palette &a = palette(B.a), &b = palette(B.b);
        auto mixp = [&](uint32_t pa, uint32_t pb) {
            return B.k <= 0 ? pa : mixhex(pa, pb, B.k);
        };
        const float e = sun_elevation(), night = dusk(), golden = smoothstep(0.45f, 0.08f, e) * (1 - night);
        const float overcast = weather_.cloud * 0.65f + weather_.rain * 0.2f;
        const V3 pal_sun = norm(V3{mixf(a.sun.x, b.sun.x, B.k), 0, mixf(a.sun.z, b.sun.z, B.k)});
        const float az = atan2f(pal_sun.x, pal_sun.z) + (tod_ - 0.5f) * 1.4f;
        const float el = std::max(0.12f, fabsf(e) * 0.95f);  // the moon lights the night from about where the sun was
        Light &l = v->light;
        l.sun = norm(V3{sinf(az) * cosf(el), sinf(el), cosf(az) * cosf(el)});
        const uint32_t day_sun = mixp(a.sun_col, b.sun_col), day_amb = mixp(a.amb_col, b.amb_col);
        l.sun_col = mixc(mixc(c3(day_sun), c3(0xFF9A58), golden * 0.8f), c3(0x8090C0), night);
        l.amb_col = mixc(c3(day_amb), c3(0x5A6A9A), night * 0.85f);
        l.sun_k = mixf(a.sun_k, b.sun_k, B.k) * (1 - overcast) * (1 - 0.7f * night);
        l.amb_k = mixf(a.amb_k, b.amb_k, B.k) * (1 + overcast * 0.25f) * (1 - 0.45f * night);
        uint32_t haze = mixp(a.haze, b.haze);
        haze = mixhex(haze, 0xF0A070, golden * 0.45f);
        haze = mixhex(haze, 0xA8B0BA, overcast * 0.6f);
        haze = mixhex(haze, 0xD89A60, weather_.dust * 0.7f);
        haze = mixhex(haze, 0x1C2440, night);
        l.haze = haze;
        const float lights = 0.55f + 0.12f * float(tiers_[P_LIGHTS]);
        // the land is drawn to 38 m: the haze closes in before it
        l.fog0 = mixf(a.fog0, b.fog0, B.k) * 0.8f * (1 - 0.4f * weather_.rain - 0.5f * weather_.dust - 0.35f * weather_.snow) * mixf(1, lights, night);
        l.fog1 = std::min(Scenery::DRAW - 2, mixf(a.fog1, b.fog1, B.k) * 0.82f) * (1 - 0.3f * weather_.rain - 0.45f * weather_.dust - 0.3f * weather_.snow) *
                 mixf(1, lights, night);
        SkyStyle &s = v->sky;
        s.zenith = mixc(mixc(c3(mixp(a.zenith, b.zenith)), c3(0x8C96A2), overcast * 0.7f), c3(0x0A1024), night);
        s.haze = c3(haze);
        s.far_hills = mixc(c3(mixp(a.far_hills, b.far_hills)), c3(0x283252), night * 0.85f);
        s.near_hills = mixc(c3(mixp(a.near_hills, b.near_hills)), c3(0x1E2640), night * 0.85f);
        s.cloud = mixc(mixc(c3(mixp(a.cloud, b.cloud)), c3(0xB8BEC6), overcast * 0.5f), c3(0x3A4462), night);
        const float snow = (B.a == SNOW ? 1 - B.k : 0) + (B.b == SNOW ? B.k : 0);
        const float desert = (B.a == DESERT ? 1 - B.k : 0) + (B.b == DESERT ? B.k : 0);
        s.snow_caps = snow;
        s.face_glow = desert * golden;
        s.birds = (B.a == PINE || B.a == AUTUMN) && night < 0.5f && weather_.rain < 0.3f ? 1.f : 0;
        s.cloud_scale = 1 + snow * 0.6f + overcast;
    }

    // ---- driving -----------------------------------------------------------------------------------
    void drive(float dt, const Input &in)
    {
        VehicleControls &c = truck_.ctl;
        const float v = truck_.speed();
        const bool stalled = fuel_ <= 0 || condition_ <= 0;
        c.steer = clampf(in.x, -1, 1) * (1 - 0.35f * clampf(fabsf(v) / 18, 0, 1));
        float thr = 0, brk = 0;
        const float y = clampf(in.y, -1, 1);
        if (y > 0.05f) {
            if (v < -0.6f) {
                brk = y;
            } else {
                thr = y;
            }
        } else if (y < -0.05f) {
            if (v > 0.6f) {
                brk = -y;
            } else {
                thr = y;  // reverse
            }
        } else if (fabsf(v) < 1.2f) {
            brk = 0.35f;  // holds it on a slope
        }
        if (stalled) {
            thr = 0;
        }
        const float weak = condition_ < 0.35f ? 0.5f + condition_ / 0.7f : 1;
        c.throttle = thr * weak;
        c.brake = brk;
        c.low_range = low_, c.diff_lock = lock_, c.aired = aired_;
        const int n = std::clamp(int(dt / STEP + 0.5f), 1, 8);
        for (int k = 0; k < n; ++k) {
            truck_.step(dt / float(n), world_);
            if (truck_.winch_on && truck_.reeling && truck_.cable <= 2.4f) {
                truck_.reeling = false;
            }
        }
        collide();
        fuel_ = std::max(0.f, fuel_ - dt * (0.012f + 0.07f * fabsf(c.throttle) * (low_ ? 1.15f : 1) * sqrtf(truck_.spec.power / 26000)));
        distance_ += fabsf(v) * dt;
    }

    // Trees, buildings and closed passes are solid: the body (two circles) is pushed out of them.
    void collide()
    {
        const float r = 1.0f;
        const V3 centres[2] = {truck_.at({0, 0.5f, 1.1f}), truck_.at({0, 0.5f, -1.1f})};
        auto push = [&](V3 o, float ro) {
            for (const V3 &c : centres) {
                const float dx = c.x - o.x, dz = c.z - o.z, d = sqrtf(dx * dx + dz * dz), pen = r + ro - d;
                if (pen <= 0 || d < 1e-4f || c.y > o.y + 12) {
                    continue;
                }
                const V3 n{dx / d, 0, dz / d};
                truck_.p = truck_.p + n * pen;
                const float vn = dot(truck_.v, n);
                if (vn < 0) {
                    truck_.v = truck_.v - n * (vn * 1.25f);
                    truck_.w = truck_.w * 0.6f;
                    truck_.impact = std::max(truck_.impact, -vn);
                }
            }
        };
        const int bi = int(floorf(truck_.p.x / (CELL * 3))), bj = int(floorf(truck_.p.z / (CELL * 3)));
        for (int j = bj - 1; j <= bj + 1; ++j) {
            for (int i = bi - 1; i <= bi + 1; ++i) {
                const Tree *t = world_.tree(i, j);
                if (t && t->kind != 3) {
                    push(t->base, t->kind == 2 ? 0.22f : 0.3f);
                }
            }
        }
        for (int s = 0; s < world_.site_count(); ++s) {
            const Site &site = world_.site(s);
            if (flat_dist(site.p, truck_.p) > 14) {
                continue;
            }
            const float yaw = site_yaw(s);
            const V3 x{cosf(yaw), 0, -sinf(yaw)}, z{sinf(yaw), 0, cosf(yaw)};
            auto at = [&](float lx, float lz) {
                return site.p + x * lx + z * lz;
            };
            switch (site.kind) {
            case CAMP:
                push(at(0, 0), 2.6f);
                push(at(3.15f, 1.6f), 0.35f);
                break;
            case CABIN:
                push(at(0, 0), 2.4f);
                break;
            case TOWER:
                for (int k = 0; k < 4; ++k) {
                    push(at((k & 1) ? 1.3f : -1.3f, (k & 2) ? 1.3f : -1.3f), 0.15f);
                }
                break;
            case WRECK:
                push(at(0, 1.0f), 1.0f);
                push(at(0, -1.0f), 1.0f);
                break;
            case ARCH:
                push(at(-3.2f, 0), 1.4f);
                push(at(3.2f, 0), 1.4f);
                break;
            case FALLS:
                push(at(0, -2.0f), 3.0f);
                break;
            case GIANT:
                push(at(0, 0), 1.4f);
                break;
            default:
                break;
            }
        }
        // a closed pass: a barrier across the ridge
        const float zmax = BAND * float(world_.open_regions) - 2.5f;
        if (world_.open_regions < NREGIONS && truck_.p.z > zmax) {
            truck_.p.z = zmax;
            if (truck_.v.z > 0) {
                truck_.v.z *= -0.3f;
            }
            if (gate_wait_ <= 0 && !demo_) {
                toast("The pass to %s opens at %d reputation", region_name(world_.open_regions), REP_GATE[world_.open_regions]);
                gate_wait_ = 6;
            }
        }
    }

    void chase(float dt)
    {
        V3 f{truck_.bz.x, 0, truck_.bz.z};
        f = length(f) > 0.1f ? norm(f) : V3{0, 0, 1};
        if (truck_.speed() < -1.5f) {  // reversing: the camera swings to look the way it goes (a little)
            f = norm(f + norm(V3{truck_.v.x, 0, truck_.v.z}) * 0.3f);
        }
        V3 want = truck_.p - f * 6.4f + V3{0, 2.7f, 0};
        want.y = std::max(want.y, world_.ground(want.x, want.z) + 1.5f);
        if (!eye_set_) {
            eye_ = want, eye_set_ = true;
        }
        eye_ = eye_ + (want - eye_) * std::min(1.f, dt * 5.f);
        eye_.y = std::max(eye_.y, world_.ground(eye_.x, eye_.z) + 1.2f);
        cam_.look_at(eye_, truck_.p + f * 2.4f + V3{0, 0.8f, 0});
    }

    // ---- what happens as it drives -----------------------------------------------------------------
    void progress(float dt)
    {
        knock_wait_ = std::max(0.f, knock_wait_ - dt);
        gate_wait_ = std::max(0.f, gate_wait_ - dt);
        deep_wait_ = std::max(0.f, deep_wait_ - dt);
        save_wait_ = std::max(0.f, save_wait_ - dt);
        // knocks and rolls
        if (truck_.impact > 3.2f && knock_wait_ <= 0) {
            const float dmg = (truck_.impact - 3.2f) * 0.03f * armour();
            condition_ = std::max(0.f, condition_ - dmg);
            knock_wait_ = 0.5f;
            events_ |= EV_HIT;
            if (job_.kind == J_DELIVER && job_.fragile) {
                job_.value = std::max(0.3f, job_.value - 0.08f);
                toast("Cargo knocked: worth %d%% now", int(job_.value * 100 + 0.5f));
            }
        }
        const bool upside = truck_.by.y < 0.25f;
        if (upside && !rolled_) {
            rolled_ = true;
            condition_ = std::max(0.f, condition_ - 0.06f * armour());
            events_ |= EV_HIT;
        }
        flipped_for_ = upside && fabsf(truck_.speed()) < 1.5f ? flipped_for_ + dt : 0;
        if (flipped_for_ > 1.2f && flipped_for_ - dt <= 1.2f) {
            toast("Rolled! Tap to right the truck");
        }
        // too deep for the snorkel
        float level;
        if (world_.water(truck_.p.x, truck_.p.z, &level)) {
            const float depth = level - world_.ground(truck_.p.x, truck_.p.z);
            if (depth > wade()) {
                condition_ = std::max(0.f, condition_ - dt * 0.05f);
                if (deep_wait_ <= 0) {
                    toast("Too deep! Water in the engine");
                    deep_wait_ = 5;
                    events_ |= EV_WARN;
                }
            }
        }
        // fuel
        if (fuel_ < tank() * 0.2f && low_fuel_warned_ <= 0) {
            toast(fuel_ <= 0 ? "Out of fuel: tap for a jerry can or a tow" : "Fuel low");
            low_fuel_warned_ = 30;
            events_ |= EV_WARN;
        }
        low_fuel_warned_ = std::max(0.f, low_fuel_warned_ - dt);
        // regions
        region_ = region_at(truck_.p.z);
        if (region_ != last_region_) {
            toast("%s", region_name(region_));
            last_region_ = region_;
        }
        world_.open_regions = open_regions();
        // the map fills in round the truck
        explore_wait_ -= dt;
        if (explore_wait_ <= 0) {
            explore_wait_ = 0.5f;
            for (int dz = -2; dz <= 2; ++dz) {
                for (int dx = -2; dx <= 2; ++dx) {
                    const float x = truck_.p.x + float(dx) * EXC, z = truck_.p.z + float(dz) * EXC;
                    if (dx * dx + dz * dz <= 5) {
                        mark_explored(x, z);
                    }
                }
            }
        }
        // places found, camps reached
        for (int s = 0; s < world_.site_count(); ++s) {
            const Site &site = world_.site(s);
            const float d = flat_dist(site.p, truck_.p);
            const bool here = d < (site.kind == CAMP ? 16.f : 14.f);
            if (!here) {
                continue;
            }
            if (!(found_ >> s & 1)) {
                found_ |= uint64_t(1) << s;
                if (site.kind == CAMP) {
                    toast("Reached %s", site_name(site.name));
                } else {
                    const int pay = int(50 * REGION_PAY[site.region]);
                    earn(pay);
                    rep_ += 2;
                    toast("Found %s: +%d Marks", site_name(site.name), pay);
                    events_ |= EV_PICKUP;
                    region_complete(site.region);
                }
                events_ |= EV_SAVE;
            }
            if (site.kind == CAMP && camp_ != s) {
                camp_ = s;
                events_ |= EV_SAVE;
            }
        }
        // the job
        if (job_.kind != J_NONE) {
            job_.time += dt;
            const Site &to = world_.site(job_.to);
            if (flat_dist(to.p, truck_.p) < (to.kind == CAMP ? 16.f : 14.f) && fabsf(truck_.speed()) < 4) {
                finish_job();
            }
        }
        if (truck_.winch_on && !truck_.reeling && truck_.tension < 200 && truck_.cable < 3) {
            truck_.winch_on = false;
        }
        if (save_wait_ <= 0 && !demo_) {  // now and then, so a crash loses little
            save_wait_ = 90;
            events_ |= EV_SAVE;
        }
        score_ = marks_;
    }

    void mark_explored(float x, float z)
    {
        const int cx = int((x + HALF_W) / EXC), cz = int(z / EXC);
        if (cx >= 0 && cx < EXX && cz >= 0 && cz < EXZ) {
            const int b = cz * EXX + cx;
            explored_[b >> 3] |= uint8_t(1 << (b & 7));
        }
    }
    bool explored(float x, float z) const
    {
        const int cx = int((x + HALF_W) / EXC), cz = int(z / EXC);
        if (cx < 0 || cx >= EXX || cz < 0 || cz >= EXZ) {
            return false;
        }
        const int b = cz * EXX + cx;
        return explored_[b >> 3] >> (b & 7) & 1;
    }

    void earn(int m)
    {
        marks_ += m;
        lifetime_ += m;
    }

    void region_complete(int reg)
    {
        int have = 0, all = 0;
        for (int s = 0; s < world_.site_count(); ++s) {
            if (world_.site(s).region == reg && world_.site(s).kind != CAMP) {
                ++all;
                have += int(found_ >> s & 1);
            }
        }
        if (have == all) {
            const int bonus = int(400 * REGION_PAY[reg]);
            earn(bonus);
            rep_ += 40;
            toast("%s logbook complete: +%d Marks", region_name(reg), bonus);
            events_ |= EV_LEVEL;
        }
    }

    // ---- jobs --------------------------------------------------------------------------------------
    void make_offers(int camp)
    {
        const int open = open_regions();
        for (int k = 0; k < 3; ++k) {
            Rng r(world_.seed() ^ uint32_t(camp * 7919) ^ uint32_t(jobs_done_ * 104729) ^ uint32_t(k * 31 + 1));
            r.next();
            Job j;
            j.from = uint8_t(camp);
            const int type = k == 0 ? J_DELIVER : k == 1 ? (r.f() < 0.6f ? J_SCOUT : J_DELIVER) : (r.f() < 0.5f ? J_TRIAL : J_DELIVER);
            const Site &from = world_.site(camp);
            // a target in an open region (the same one, mostly)
            int best = -1;
            for (int tries = 0; tries < 40 && best < 0; ++tries) {
                const int t = r.below(world_.site_count());
                const Site &to = world_.site(t);
                if (t == camp || to.region >= open || (r.f() < 0.7f && to.region != from.region && tries < 20)) {
                    continue;
                }
                const float d = flat_dist(to.p, from.p);
                if (type == J_DELIVER && to.kind != CAMP && to.kind != CABIN && to.kind != TOWER) {
                    continue;
                }
                if (type == J_SCOUT && (to.kind == CAMP || ((found_ >> t & 1) && tries < 25))) {
                    continue;
                }
                if (type == J_TRIAL && (d < 60 || d > 220)) {
                    continue;
                }
                bool taken = false;  // one offer a place
                for (int o = 0; o < k; ++o) {
                    taken = taken || (offers_[o].kind != J_NONE && offers_[o].to == t);
                }
                if (taken) {
                    continue;
                }
                best = t;
            }
            if (best < 0) {
                offers_[k] = Job{};
                continue;
            }
            const Site &to = world_.site(best);
            const float d = flat_dist(to.p, from.p) * 1.3f;
            const float mult = REGION_PAY[std::max<int>(to.region, from.region)];
            j.kind = uint8_t(type), j.to = uint8_t(best);
            switch (type) {
            case J_DELIVER:
                j.crates = uint8_t(1 + r.below(std::min(4, crates_max())));
                j.fragile = r.f() < 0.3f;
                j.pay = int((60 + 0.9f * d) * (1 + 0.35f * float(j.crates - 1)) * mult * (j.fragile ? 1.3f : 1));
                j.rep = int(6 + d / 40 + float(j.crates) * 2);
                break;
            case J_SCOUT:
                j.pay = int((40 + 0.6f * d) * mult);
                j.rep = int(5 + d / 50);
                break;
            default:
                j.par = d / (5.5f - 0.6f * float(to.region)) + 10;
                j.pay = int((80 + 0.8f * d) * mult);
                j.rep = 8 + int(d / 60);
            }
            offers_[k] = j;
        }
    }

    void describe(const Job &j, char *out, int cap, char *note, int ncap) const
    {
        const char *to = site_name(world_.site(j.to).name);
        const float d = flat_dist(world_.site(j.to).p, truck_.p);
        switch (j.kind) {
        case J_DELIVER:
            snprintf(out, size_t(cap), "%s %d crate%s to %s", j.fragile ? "Fragile:" : "Deliver", j.crates, j.crates > 1 ? "s" : "", to);
            break;
        case J_SCOUT:
            snprintf(out, size_t(cap), "Scout %s", to);
            break;
        case J_TRIAL:
            snprintf(out, size_t(cap), "Trial to %s, par %d s", to, int(j.par));
            break;
        default:
            snprintf(out, size_t(cap), "No job");
        }
        snprintf(note, size_t(ncap), "+%d  %d m", j.pay, int(d));
    }

    void take_job(const Job &j)
    {
        job_ = j;
        job_.time = 0, job_.value = 1;
        char d[48], n[24];
        describe(job_, d, sizeof(d), n, sizeof(n));
        toast("%s", d);
        events_ |= EV_POWER | EV_SAVE;
    }

    void finish_job()
    {
        int pay = job_.pay;
        if (job_.kind == J_DELIVER) {
            pay = int(float(pay) * job_.value);
        } else if (job_.kind == J_TRIAL) {
            pay = int(float(pay) * clampf(job_.par / std::max(1.f, job_.time), 0.5f, 1.5f));
        }
        earn(pay);
        rep_ += job_.rep;
        ++jobs_done_;
        const int before = world_.open_regions;
        if (job_.kind == J_TRIAL) {
            toast("Trial done in %d s (par %d): +%d Marks", int(job_.time), int(job_.par), pay);
        } else {
            toast("%s: +%d Marks, +%d rep", job_.kind == J_DELIVER ? "Delivered" : "Scouted", pay, job_.rep);
        }
        job_ = Job{};
        world_.open_regions = open_regions();
        if (world_.open_regions > before) {
            toast("The pass to %s is open!", region_name(world_.open_regions - 1));
        }
        events_ |= EV_LEVEL | EV_SAVE;
    }

    // ---- the player's taps -------------------------------------------------------------------------
    void action()
    {
        if (map_open_) {
            map_open_ = false;
            return;
        }
        if (truck_.by.y < 0.4f && fabsf(truck_.speed()) < 2) {  // right it where it lies
            const float yaw = atan2f(truck_.bz.x, truck_.bz.z);
            truck_.place({truck_.p.x, world_.ground(truck_.p.x, truck_.p.z) + 1.4f, truck_.p.z}, yaw);
            condition_ = std::max(0.f, condition_ - 0.05f * armour());
            rolled_ = false;
            toast("Back on its wheels");
            return;
        }
        const int c = world_.nearest_camp(truck_.p);
        if (c >= 0 && flat_dist(world_.site(c).p, truck_.p) < 18 && fabsf(truck_.speed()) < 3) {
            camp_ = c;
            open_menu(M_CAMP);
        } else {
            open_menu(M_FIELD);
        }
    }

    void button(int b)
    {
        switch (b) {
        case 0:
            low_ = !low_;
            toast(low_ ? "Low range: slow and strong" : "High range");
            break;
        case 1:
            if (tiers_[P_LOCKERS] == 0) {
                toast("Fit lockers in a camp's garage");
            } else {
                lock_ = !lock_;
                toast(lock_ ? "Lockers on: every wheel pulls" : "Lockers off");
            }
            break;
        case 2:
            aired_ = !aired_;
            toast(aired_ ? "Tyres aired down: grip on soft ground" : "Tyres pumped up");
            break;
        case 3:
            winch();
            break;
        default:
            break;
        }
    }

    void winch()
    {
        if (truck_.winch_on) {
            truck_.winch_on = truck_.reeling = false;
            toast("Winch released");
            return;
        }
        if (tiers_[P_WINCH] == 0) {
            toast("Fit a winch in a camp's garage");
            return;
        }
        // the best anchor ahead: a tree or a rock within reach
        const V3 hook = truck_.at(truck_.winch_mount);
        const float reach = winch_reach();
        float best = 1e9f;
        V3 anchor{0, 0, 0};
        auto consider = [&](V3 p) {
            const V3 d = p - hook;
            const float l = length(d);
            if (l < 3 || l > reach) {
                return;
            }
            const float ahead = dot(norm(V3{d.x, 0, d.z}), norm(V3{truck_.bz.x, 0, truck_.bz.z}));
            if (ahead < 0.2f) {
                return;
            }
            const float score = l * (2 - ahead);
            if (score < best) {
                best = score, anchor = p;
            }
        };
        const int R = int(reach / (CELL * 3)) + 1;
        const int bi = int(floorf(truck_.p.x / (CELL * 3))), bj = int(floorf(truck_.p.z / (CELL * 3)));
        for (int j = bj - R; j <= bj + R; ++j) {
            for (int i = bi - R; i <= bi + R; ++i) {
                const Tree *t = world_.tree(i, j);
                if (t && t->kind != 3) {
                    consider(t->base + V3{0, 0.8f, 0});
                }
            }
        }
        const int RC = int(reach / CELL) + 1;
        const int ci = int(floorf(truck_.p.x / CELL)), cj = int(floorf(truck_.p.z / CELL));
        for (int j = cj - RC; j <= cj + RC; ++j) {
            for (int i = ci - RC; i <= ci + RC; ++i) {
                const CellInfo &c = world_.cell(i, j);
                if (c.rock && c.rk.r > 0.6f) {
                    consider(c.rk.c + V3{0, c.rk.ry * 0.8f, 0});
                }
            }
        }
        if (best > 1e8f) {
            toast("Nothing to winch to within %d m ahead", int(reach));
            return;
        }
        truck_.anchor = anchor;
        truck_.cable = length(anchor - hook);
        truck_.winch_on = truck_.reeling = true;
        toast("Winching: drive gently with it");
        events_ |= EV_POWER;
    }

    // ---- menus -------------------------------------------------------------------------------------
    void row(int i, bool enabled, const char *note, const char *fmt, ...) __attribute__((format(printf, 5, 6)))
    {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(menu_.row[i], sizeof(menu_.row[i]), fmt, ap);
        va_end(ap);
        snprintf(menu_.note[i], sizeof(menu_.note[i]), "%s", note);
        menu_.enabled[i] = enabled;
        menu_.rows = std::max(menu_.rows, i + 1);
    }

    void open_menu(MenuKind k)
    {
        menu_kind_ = k;
        const uint32_t seq = menu_.seq + 1;
        menu_ = Menu{};
        menu_.seq = seq;
        menu_.open = k != M_NONE;
        if (!menu_.open) {
            return;
        }
        char note[24];
        switch (k) {
        case M_CAMP: {
            const Site &c = world_.site(camp_);
            snprintf(menu_.title, sizeof(menu_.title), "%s", site_name(c.name));
            snprintf(menu_.body, sizeof(menu_.body), "%s  ·  %d Marks  ·  %d rep\nFuel %d of %d L  ·  Truck %d%%", region_name(c.region), marks_, rep_,
                     int(fuel_), int(tank()), int(condition_ * 100 + 0.5f));
            make_offers(camp_);
            row(0, true, job_.kind ? "in hand" : "3 jobs", "Job board");
            const int fuel_cost = int((tank() - fuel_) * 1.5f + 0.5f) + (cans_max() - cans_) * 15;
            const bool fuel_help = marks_ < 15 && fuel_ < 10, fix_help = marks_ < 40 && condition_ < 0.25f;  // broke: the camp helps out
            if (fuel_help) {
                snprintf(note, sizeof(note), "on the camp");
            } else if (fuel_cost) {
                snprintf(note, sizeof(note), "%d Marks", fuel_cost);
            } else {
                snprintf(note, sizeof(note), "full");
            }
            row(1, fuel_help || (fuel_cost > 0 && marks_ > 0), note, "Refuel and fill the cans");
            const int repair = int((1 - condition_) * 400 + 0.5f);
            if (fix_help) {
                snprintf(note, sizeof(note), "on the camp");
            } else if (repair) {
                snprintf(note, sizeof(note), "%d Marks", repair);
            } else {
                snprintf(note, sizeof(note), "fine");
            }
            row(2, fix_help || (repair > 0 && marks_ > 0), note, "Repair the truck");
            row(3, true, "upgrade", "Garage");
            row(4, true, "liveries", "Paint shop");
            int have = 0, all = 0;
            for (int s = 0; s < world_.site_count(); ++s) {
                if (world_.site(s).kind != CAMP) {
                    ++all, have += int(found_ >> s & 1);
                }
            }
            snprintf(note, sizeof(note), "%d of %d", have, all);
            row(5, true, note, "Logbook");
            snprintf(menu_.close, sizeof(menu_.close), "Drive on");
            events_ |= EV_SAVE;  // a camp is a good place to keep things
            break;
        }
        case M_JOBS: {
            snprintf(menu_.title, sizeof(menu_.title), "Job board");
            if (job_.kind != J_NONE) {
                char d[48], n[24];
                describe(job_, d, sizeof(d), n, sizeof(n));
                snprintf(menu_.body, sizeof(menu_.body), "In hand: %s. Finish it, or abandon it from the field menu.", d);
            } else {
                snprintf(menu_.body, sizeof(menu_.body), "Pay grows with the distance and the region. The rack carries %d crate%s.", crates_max(),
                         crates_max() > 1 ? "s" : "");
            }
            for (int i = 0; i < 3; ++i) {
                char d[40], n[20];
                if (offers_[i].kind == J_NONE) {
                    row(i, false, "", "No work here");
                    continue;
                }
                describe(offers_[i], d, sizeof(d), n, sizeof(n));
                row(i, job_.kind == J_NONE, n, "%s", d);
            }
            snprintf(menu_.close, sizeof(menu_.close), "Back");
            break;
        }
        case M_GARAGE:
        case M_GARAGE2: {
            snprintf(menu_.title, sizeof(menu_.title), "Garage  ·  %d Marks", marks_);
            snprintf(menu_.body, sizeof(menu_.body), "Tap a part to fit its next tier.");
            const int first = k == M_GARAGE ? 0 : 5;
            for (int i = 0; i < 5; ++i) {
                const int p = first + i, t = tiers_[p];
                if (t >= 3) {
                    row(i, false, "best", "%s: %s", PARTS[p].name, PARTS[p].what[t]);
                } else {
                    snprintf(note, sizeof(note), "%d", PARTS[p].price[t + 1]);
                    row(i, marks_ >= PARTS[p].price[t + 1], note, "%s: %s", PARTS[p].name, PARTS[p].what[t + 1]);
                }
            }
            row(5, true, "", k == M_GARAGE ? "More parts" : "Back to the first parts");
            snprintf(menu_.close, sizeof(menu_.close), "Back");
            break;
        }
        case M_PAINT:
            snprintf(menu_.title, sizeof(menu_.title), "Paint shop  ·  %d Marks", marks_);
            snprintf(menu_.body, sizeof(menu_.body), "A new colour costs %d Marks; one you own is free to wear.", LIVERY_PRICE);
            for (int i = 0; i < NLIVERIES; ++i) {
                const bool own = owned_ >> i & 1;
                if (i == livery_ || own) {
                    snprintf(note, sizeof(note), "%s", i == livery_ ? "wearing" : "owned");
                } else {
                    snprintf(note, sizeof(note), "%d", LIVERY_PRICE);
                }
                row(i, i != livery_ && (own || marks_ >= LIVERY_PRICE), note, "%s", livery(i).name);
            }
            snprintf(menu_.close, sizeof(menu_.close), "Back");
            break;
        case M_LOG: {
            snprintf(menu_.title, sizeof(menu_.title), "Logbook");
            snprintf(menu_.body, sizeof(menu_.body), "%d jobs done  ·  %.1f km driven  ·  %d Marks earned  ·  %d rep", jobs_done_, double(distance_ / 1000),
                     lifetime_, rep_);
            for (int r = 0; r < NREGIONS; ++r) {
                int have = 0, all = 0;
                for (int s = 0; s < world_.site_count(); ++s) {
                    if (world_.site(s).region == r && world_.site(s).kind != CAMP) {
                        ++all, have += int(found_ >> s & 1);
                    }
                }
                if (r < open_regions()) {
                    snprintf(note, sizeof(note), "%d of %d", have, all);
                } else {
                    snprintf(note, sizeof(note), "%d rep", REP_GATE[r]);
                }
                row(r, false, note, "%s", region_name(r));
            }
            row(5, true, "", "Start a new expedition");
            snprintf(menu_.close, sizeof(menu_.close), "Back");
            break;
        }
        case M_FIELD: {
            snprintf(menu_.title, sizeof(menu_.title), "%s", region_name(region_));
            if (job_.kind != J_NONE) {
                char d[48], n[24];
                describe(job_, d, sizeof(d), n, sizeof(n));
                snprintf(menu_.body, sizeof(menu_.body), "%s (%s)\nFuel %d L  ·  Truck %d%%", d, n, int(fuel_), int(condition_ * 100 + 0.5f));
            } else {
                snprintf(menu_.body, sizeof(menu_.body), "No job in hand: camps have work.\nFuel %d L  ·  Truck %d%%", int(fuel_), int(condition_ * 100 + 0.5f));
            }
            row(0, true, "", "Map");
            snprintf(note, sizeof(note), "%d left", cans_);
            row(1, cans_ > 0 && fuel_ < tank() - 2, note, "Pour a jerry can (+10 L)");
            const int c = world_.nearest_camp(truck_.p, -1);
            const int tow = c >= 0 ? int(80 + 0.2f * flat_dist(world_.site(c).p, truck_.p)) : 0;
            snprintf(note, sizeof(note), "%d Marks", tow);
            row(2, true, note, "Tow to the nearest camp");
            row(3, job_.kind != J_NONE, job_.kind ? "-2 rep" : "", "Abandon the job");
            snprintf(menu_.close, sizeof(menu_.close), "Drive on");
            break;
        }
        case M_CONFIRM:
            snprintf(menu_.title, sizeof(menu_.title), "A new expedition?");
            snprintf(menu_.body, sizeof(menu_.body), "Marks, parts, places found and the map all start over.");
            row(0, true, "", "Yes, start over");
            snprintf(menu_.close, sizeof(menu_.close), "Keep playing");
            break;
        default:
            break;
        }
    }

    void choose(int c)
    {
        const MenuKind k = menu_kind_;
        if (c == -2) {  // closed: back a level
            open_menu(k == M_JOBS || k == M_GARAGE || k == M_GARAGE2 || k == M_PAINT || k == M_LOG ? M_CAMP : k == M_CONFIRM ? M_LOG : M_NONE);
            return;
        }
        switch (k) {
        case M_CAMP:
            switch (c) {
            case 0:
                open_menu(M_JOBS);
                return;
            case 1: {
                if (marks_ < 15 && fuel_ < 10) {  // broke and nearly dry: enough to get going
                    fuel_ = 10;
                    toast("The camp spots you 10 L");
                    break;
                }
                const int cost = std::min(marks_, int((tank() - fuel_) * 1.5f + 0.5f) + (cans_max() - cans_) * 15);
                fuel_ = std::min(tank(), fuel_ + float(cost) / 1.5f);
                if (fuel_ >= tank() - 0.5f) {
                    cans_ = cans_max();
                    fuel_ = tank();
                }
                marks_ -= cost;
                toast("Filled up: -%d Marks", cost);
                events_ |= EV_POWER;
                break;
            }
            case 2: {
                if (marks_ < 40 && condition_ < 0.25f) {  // broke and wrecked: patched up enough to drive
                    condition_ = 0.25f;
                    toast("The camp patches it up");
                    break;
                }
                const int cost = std::min(marks_, int((1 - condition_) * 400 + 0.5f));
                condition_ = std::min(1.f, condition_ + float(cost) / 400);
                marks_ -= cost;
                toast("Repaired: -%d Marks", cost);
                events_ |= EV_POWER;
                break;
            }
            case 3:
                open_menu(M_GARAGE);
                return;
            case 4:
                open_menu(M_PAINT);
                return;
            case 5:
                open_menu(M_LOG);
                return;
            }
            open_menu(M_CAMP);
            return;
        case M_JOBS:
            if (c >= 0 && c < 3 && offers_[c].kind != J_NONE && job_.kind == J_NONE) {
                take_job(offers_[c]);
                open_menu(M_NONE);
                return;
            }
            open_menu(M_JOBS);
            return;
        case M_GARAGE:
        case M_GARAGE2:
            if (c == 5) {
                open_menu(k == M_GARAGE ? M_GARAGE2 : M_GARAGE);
                return;
            }
            if (c >= 0 && c < 5) {
                const int p = (k == M_GARAGE ? 0 : 5) + c, t = tiers_[p];
                if (t < 3 && marks_ >= PARTS[p].price[t + 1]) {
                    marks_ -= PARTS[p].price[t + 1];
                    ++tiers_[p];
                    if (p == P_TANK) {
                        cans_ = cans_max();
                    }
                    apply_parts();
                    toast("Fitted: %s, %s", PARTS[p].name, PARTS[p].what[tiers_[p]]);
                    events_ |= EV_POWER | EV_SAVE;
                }
            }
            open_menu(k);
            return;
        case M_PAINT:
            if (c >= 0 && c < NLIVERIES && c != livery_) {
                if (!(owned_ >> c & 1) && marks_ >= LIVERY_PRICE) {
                    marks_ -= LIVERY_PRICE;
                    owned_ |= 1 << c;
                }
                if (owned_ >> c & 1) {
                    livery_ = c;
                    apply_parts();
                    toast("Painted %s", livery(c).name);
                    events_ |= EV_POWER | EV_SAVE;
                }
            }
            open_menu(M_PAINT);
            return;
        case M_LOG:
            if (c == 5) {
                open_menu(M_CONFIRM);
                return;
            }
            open_menu(M_LOG);
            return;
        case M_CONFIRM:
            if (c == 0) {
                new_expedition();
                toast("A new expedition: Pine Ridge awaits");
                events_ |= EV_SAVE;
            }
            open_menu(M_NONE);
            return;
        case M_FIELD:
            switch (c) {
            case 0:
                open_menu(M_NONE);
                map_open_ = true;
                return;
            case 1:
                if (cans_ > 0) {
                    --cans_;
                    fuel_ = std::min(tank(), fuel_ + 10);
                    toast("Poured a jerry can: %d L", int(fuel_));
                }
                break;
            case 2: {
                const int camp = world_.nearest_camp(truck_.p, -1);
                if (camp >= 0) {
                    const int cost = std::min(marks_, int(80 + 0.2f * flat_dist(world_.site(camp).p, truck_.p)));
                    marks_ -= cost;
                    camp_ = camp;
                    if (fuel_ < 5) {
                        fuel_ = 5;
                    }
                    if (condition_ < 0.1f) {
                        condition_ = 0.1f;
                    }
                    spawn_at_camp(camp);
                    toast("Towed to %s: -%d Marks", site_name(world_.site(camp).name), cost);
                    events_ |= EV_SAVE;
                }
                open_menu(M_NONE);
                return;
            }
            case 3:
                if (job_.kind != J_NONE) {
                    job_ = Job{};
                    rep_ = std::max(0, rep_ - 2);
                    toast("Job abandoned");
                    events_ |= EV_SAVE;
                }
                break;
            }
            open_menu(M_NONE);
            return;
        default:
            open_menu(M_NONE);
            return;
        }
    }

    void toast(const char *fmt, ...) __attribute__((format(printf, 2, 3)))
    {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(toast_, sizeof(toast_), fmt, ap);
        va_end(ap);
        ++toast_seq_;
    }

    void refresh_hud_line()
    {
        if (job_.kind != J_NONE) {
            const Site &to = world_.site(job_.to);
            const int d = int(flat_dist(to.p, truck_.p));
            const char *verb = job_.kind == J_DELIVER ? "Deliver" : job_.kind == J_SCOUT ? "Scout" : "Trial";
            if (job_.kind == J_TRIAL) {
                snprintf(line_, sizeof(line_), "%s to %s · %d m · %d/%d s", verb, site_name(to.name), d, int(job_.time), int(job_.par));
            } else {
                snprintf(line_, sizeof(line_), "%s to %s · %d m", verb, site_name(to.name), d);
            }
            return;
        }
        int m = GROUND;
        bool water = false;
        for (const VehicleWheel &w : truck_.wheel) {
            if (w.contact) {
                m = w.surface % NMATS;
                water = water || w.water;
            }
        }
        snprintf(line_, sizeof(line_), "%s · %s · tap for the menu", region_name(region_), water ? "Water" : SURFACE_NAMES[m][region_]);
    }

    // ---- the truck's look this frame ---------------------------------------------------------------
    void fill_look()
    {
        TruckLook &l = look_;
        l.dirt = wear_.dirt, l.dust = wear_.dust, l.snow = wear_.snow, l.wet = wear_.wet, l.tide = wear_.tide;
        l.dirt_col = wear_.dirt_col, l.dust_col = wear_.dust_col;
        l.dusk = dusk();
        l.braking = truck_.ctl.brake > 0.2f && fabsf(truck_.speed()) > 0.5f;
        l.reversing = truck_.ctl.throttle < -0.05f;
        l.cargo = job_.kind == J_DELIVER ? job_.crates : demo_ ? 2 : 0;
        l.ant_x = wear_.ant_x, l.ant_z = wear_.ant_z;
        l.time = time_;
        l.n_spots = wear_.n_spots;
        for (int i = 0; i < wear_.n_spots; ++i) {
            l.spots[i] = wear_.spots[i];
        }
        l.cut_y = -1e9f, l.cut_snow = false;
        float level;
        bool wading = false;
        for (const VehicleWheel &w : truck_.wheel) {
            wading = wading || w.water;
        }
        if (wading && world_.water(truck_.p.x, truck_.p.z, &level)) {
            l.cut_y = level;
        } else {  // in deep snow the tyres sink: cut at the snow's top
            float lo = 1e9f;
            int n = 0;
            for (const VehicleWheel &w : truck_.wheel) {
                if (w.contact && w.surface % NMATS == SOFT && w.surface / NMATS == SNOW) {
                    lo = std::min(lo, w.cp.y);
                    ++n;
                }
            }
            if (n >= 2) {
                l.cut_y = lo + 0.2f;
                l.cut_snow = true;
            }
        }
    }

    // ---- the pilot (the title screen, tests) ------------------------------------------------------
    int trail_step(int i, int dir) const
    {
        if (dir > 0) {
            return world_.trail_next(i);
        }
        return i > 0 && world_.trail_next(i - 1) == i ? i - 1 : -1;
    }

    // At a trail's end: another trail from about here, not into a closed region.
    void junction()
    {
        const V3 *pts = world_.trail_points();
        const V3 here = pts[pilot_i_];
        int cand[12], cdir[12], n = 0;
        for (int j = 0; j < world_.trail_count() && n < 12; ++j) {
            if (line_of_[j] == line_of_[pilot_i_] || flat_dist(pts[j], here) > 6) {
                continue;
            }
            const bool start = j == 0 || world_.trail_next(j - 1) != j, end = world_.trail_next(j) < 0;
            if (!start && !end) {
                continue;
            }
            const int dir = start ? 1 : -1;
            int k = j;  // its far end
            while (trail_step(k, dir) >= 0) {
                k = trail_step(k, dir);
            }
            if (region_at(pts[k].z + (pts[k].z > pts[j].z ? 3.f : -3.f)) >= world_.open_regions) {
                continue;
            }
            cand[n] = j, cdir[n] = dir, ++n;
        }
        if (n == 0) {
            pilot_dir_ = -pilot_dir_;  // a dead end: back the way it came
            return;
        }
        const int pick = int(rng_.below(n));
        pilot_i_ = cand[pick], pilot_dir_ = cdir[pick];
    }

    Input autopilot(float dt)
    {
        Input in;
        const V3 *pts = world_.trail_points();
        if (pilot_i_ < 0) {
            float best = 1e18f;
            for (int i = 0; i < world_.trail_count(); ++i) {
                const float d = flat_dist(pts[i], truck_.p);
                if (d < best) {
                    best = d, pilot_i_ = i;
                }
            }
            pilot_dir_ = trail_step(pilot_i_, 1) >= 0 ? 1 : -1;
        }
        for (int guard = 0; guard < 8 && flat_dist(pts[pilot_i_], truck_.p) < 7; ++guard) {
            const int n = trail_step(pilot_i_, pilot_dir_);
            if (n < 0) {
                junction();
                break;
            }
            pilot_i_ = n;
        }
        const V3 to = pts[pilot_i_] - truck_.p;
        const float want = atan2f(to.x, to.z), have = atan2f(truck_.bz.x, truck_.bz.z);
        const float err = angle_diff(have, want);
        const float v = truck_.speed();
        if (pilot_back_ > 0) {  // backing off something it is stuck on
            pilot_back_ -= dt;
            in.x = err > 0 ? -1.f : 1.f;
            in.y = -0.8f;
            return in;
        }
        in.x = clampf(err * 2.2f, -1, 1);
        const CellInfo &c = world_.cell(int(floorf(truck_.p.x / CELL)), int(floorf(truck_.p.z / CELL)));
        const float target = fabsf(err) > 0.8f ? 3.f : c.mat[0] == STONE || c.rock ? 3.5f : c.wet ? 3.f : 7.f;
        in.y = clampf((target - v) * 0.6f, -1, 1);
        low_ = target < 4 || pilot_stuck_ > 1;
        lock_ = tiers_[P_LOCKERS] > 0 && pilot_stuck_ > 1;
        pilot_stuck_ = fabsf(v) < 0.5f && in.y > 0.3f ? pilot_stuck_ + dt : std::max(0.f, pilot_stuck_ - dt);
        if (pilot_stuck_ > 3) {
            pilot_stuck_ = 0;
            pilot_back_ = 1.6f;
        }
        if (truck_.by.y < 0.3f) {  // rolled: right it (as a player's tap does)
            flipped_for_ += dt;
            if (flipped_for_ > 1.5f) {
                const float yaw = atan2f(truck_.bz.x, truck_.bz.z);
                truck_.place({truck_.p.x, world_.ground(truck_.p.x, truck_.p.z) + 1.4f, truck_.p.z}, yaw);
                flipped_for_ = 0;
            }
        }
        return in;
    }

    // ---- the minimap, compass and map --------------------------------------------------------------
    static void px(uint16_t *fb, int x, int y, uint16_t c)
    {
        if (x >= 0 && y >= 0 && x < W && y < H) {
            fb[y * W + x] = c;
        }
    }
    static void tint_px(uint16_t *fb, int x, int y, uint16_t c, int k)
    {
        if (x >= 0 && y >= 0 && x < W && y < H) {
            fb[y * W + x] = mix565(fb[y * W + x], c, k);
        }
    }

    // A site's mark: a camp a square, a place a dot (rumoured: dim).
    void mark(uint16_t *fb, float x, float y, int s, bool big) const
    {
        const Site &site = world_.site(s);
        const bool known = found_ >> s & 1;
        if (!known && !explored(site.p.x, site.p.z) && site.kind != CAMP) {
            return;
        }
        const uint16_t col = site.kind == CAMP ? rgb(255, 214, 120) : known ? rgb(140, 230, 255) : rgb(120, 130, 140);
        const int r = big ? 2 : 1;
        for (int dy = -r; dy <= r; ++dy) {
            for (int dx = -r; dx <= r; ++dx) {
                if (site.kind == CAMP || dx * dx + dy * dy <= r * r + 1) {
                    px(fb, int(x) + dx, int(y) + dy, col);
                }
            }
        }
    }

    void draw_minimap(uint16_t *fb) const
    {
        constexpr int R = 27, CX = 4 + R, CY = 206 - R;  // a disc above the buttons, bottom left
        constexpr float SCALE = 4;                        // metres a pixel
        const float yaw = atan2f(cam_.fwd.x, cam_.fwd.z), cy = cosf(yaw), sy = sinf(yaw);
        auto to_px = [&](float wx, float wz, float *sx, float *sz) {  // the view's way is up
            const float dx = (wx - truck_.p.x) / SCALE, dz = (wz - truck_.p.z) / SCALE;
            *sx = float(CX) + dx * cy - dz * sy;
            *sz = float(CY) - (dx * sy + dz * cy);
        };
        for (int y = -R; y <= R; ++y) {  // the disc: dark, lighter where explored
            for (int x = -R; x <= R; ++x) {
                const int d2 = x * x + y * y;
                if (d2 > R * R) {
                    continue;
                }
                const float dx = float(x) * SCALE, dz = float(-y) * SCALE;
                const float wx = truck_.p.x + dx * cy + dz * sy, wz = truck_.p.z - dx * sy + dz * cy;
                const bool seen = explored(wx, wz);
                tint_px(fb, CX + x, CY + y, seen ? rgb(40, 52, 44) : rgb(8, 10, 14), d2 > (R - 1) * (R - 1) ? 30 : 22);
            }
        }
        const V3 *pts = world_.trail_points();
        const uint16_t tc = rgb(210, 180, 120);
        for (int i = 0; i < world_.trail_count(); ++i) {
            const int j = world_.trail_next(i);
            if (j < 0 || flat_dist(pts[i], truck_.p) > R * SCALE + 12 || !explored(pts[i].x, pts[i].z)) {
                continue;
            }
            float ax, az, bx, bz;
            to_px(pts[i].x, pts[i].z, &ax, &az);
            to_px(pts[j].x, pts[j].z, &bx, &bz);
            if (sq(ax - CX) + sq(az - CY) < R * R && sq(bx - CX) + sq(bz - CY) < R * R) {
                line(fb, ax, az, bx, bz, tc);
            }
        }
        for (int s = 0; s < world_.site_count(); ++s) {
            float sx, sz;
            to_px(world_.site(s).p.x, world_.site(s).p.z, &sx, &sz);
            if (sq(sx - CX) + sq(sz - CY) < (R - 2) * (R - 2)) {
                mark(fb, sx, sz, s, false);
            }
        }
        if (job_.kind != J_NONE) {  // the target, or an arrow at the rim towards it
            const V3 t = world_.site(job_.to).p;
            float sx, sz;
            to_px(t.x, t.z, &sx, &sz);
            const float dx = sx - CX, dz = sz - CY, d = sqrtf(dx * dx + dz * dz);
            const float k = d > R - 4 ? (R - 4) / d : 1;
            const float ox = CX + dx * k, oz = CY + dz * k;
            const uint16_t c = (int(time_ * 3) & 1) ? rgb(255, 150, 60) : rgb(255, 220, 140);
            for (int e = -2; e <= 2; ++e) {
                px(fb, int(ox) + e, int(oz), c);
                px(fb, int(ox), int(oz) + e, c);
            }
        }
        // the truck: a white arrow pointing up (the camera's way), turned by its own heading
        const float th = atan2f(truck_.bz.x, truck_.bz.z) - yaw;
        const float c2 = cosf(th), s2 = sinf(th);
        P2 tri[3] = {{0, -4.5f}, {3, 3.5f}, {-3, 3.5f}};
        for (P2 &p : tri) {
            const float x = p.x * c2 - p.y * s2, y = p.x * s2 + p.y * c2;
            p = {float(CX) + x, float(CY) + y};
        }
        fill_poly(fb, tri, 3, rgb(255, 255, 255));
    }

    void draw_compass(uint16_t *fb) const
    {
        if (job_.kind == J_NONE) {
            return;
        }
        const V3 t = world_.site(job_.to).p;
        const float want = atan2f(t.x - truck_.p.x, t.z - truck_.p.z), have = atan2f(cam_.fwd.x, cam_.fwd.z);
        const float a = angle_diff(have, want);
        constexpr float CX = W / 2, CY = 58;
        const float s = sinf(a), c = cosf(a);
        P2 tri[3] = {{0, -8}, {5.5f, 5}, {-5.5f, 5}};
        P2 back[3];
        for (int i = 0; i < 3; ++i) {
            const float x = tri[i].x * c - tri[i].y * s, y = tri[i].x * s + tri[i].y * c;
            tri[i] = {CX + x, CY + y};
            back[i] = {CX + x * 1.35f, CY + y * 1.35f};
        }
        fill_poly(fb, back, 3, rgb(30, 20, 10));
        fill_poly(fb, tri, 3, rgb(255, 170, 70));
    }

    void draw_map(uint16_t *fb) const
    {
        constexpr float SCALE = 6.2f;  // metres a pixel: the whole world on the frame
        const float ox = W / 2.f, oy = H - 4.f;
        auto to_px = [&](float x, float z, float *sx, float *sy) {
            *sx = ox + x / SCALE;
            *sy = oy - z / SCALE;
        };
        for (int i = 0; i < W * H; ++i) {
            fb[i] = mix565(fb[i], rgb(6, 8, 12), 24);
        }
        for (int cz = 0; cz < EXZ; ++cz) {  // where the truck has been
            for (int cx = 0; cx < EXX; ++cx) {
                const int b = cz * EXX + cx;
                const int reg = region_at((float(cz) + 0.5f) * EXC);
                const bool seen = explored_[b >> 3] >> (b & 7) & 1;
                float x0, y0, x1, y1;
                to_px(float(cx) * EXC - HALF_W, float(cz) * EXC, &x0, &y0);
                to_px(float(cx + 1) * EXC - HALF_W, float(cz + 1) * EXC, &x1, &y1);
                const uint32_t base = palette(reg).ground[1];
                const uint16_t col = seen ? to565(c3(base) * 0.55f) : reg < world_.open_regions ? rgb(26, 30, 34) : rgb(14, 14, 18);
                for (int y = int(y1); y < int(y0); ++y) {
                    for (int x = int(x0); x < int(x1); ++x) {
                        px(fb, x, y, col);
                    }
                }
            }
        }
        const V3 *pts = world_.trail_points();
        for (int i = 0; i < world_.trail_count(); ++i) {
            const int j = world_.trail_next(i);
            if (j < 0 || !explored(pts[i].x, pts[i].z)) {
                continue;
            }
            float ax, ay, bx, by;
            to_px(pts[i].x, pts[i].z, &ax, &ay);
            to_px(pts[j].x, pts[j].z, &bx, &by);
            line(fb, ax, ay, bx, by, rgb(220, 190, 130));
        }
        for (int k = 0; k < NREGIONS - 1; ++k) {  // the ridges, and their passes
            float ax, ay, bx, by;
            to_px(-HALF_W, BAND * float(k + 1), &ax, &ay);
            to_px(HALF_W, BAND * float(k + 1), &bx, &by);
            line(fb, ax, ay, bx, by, rgb(70, 64, 60));
            const V3 g = world_.gate(k);
            float gx, gy;
            to_px(g.x, g.z, &gx, &gy);
            const uint16_t gc = k + 1 < world_.open_regions ? rgb(120, 220, 120) : rgb(230, 80, 60);
            for (int e = -2; e <= 2; ++e) {
                px(fb, int(gx) + e, int(gy), gc);
            }
        }
        for (int s = 0; s < world_.site_count(); ++s) {
            float sx, sy;
            to_px(world_.site(s).p.x, world_.site(s).p.z, &sx, &sy);
            mark(fb, sx, sy, s, true);
        }
        if (job_.kind != J_NONE) {
            float sx, sy;
            to_px(world_.site(job_.to).p.x, world_.site(job_.to).p.z, &sx, &sy);
            const uint16_t c = (int(time_ * 4) & 1) ? rgb(255, 150, 60) : rgb(255, 230, 160);
            for (int e = -4; e <= 4; ++e) {
                px(fb, int(sx) + e, int(sy) - 4, c);
                px(fb, int(sx) + e, int(sy) + 4, c);
                px(fb, int(sx) - 4, int(sy) + e, c);
                px(fb, int(sx) + 4, int(sy) + e, c);
            }
        }
        float tx, ty;
        to_px(truck_.p.x, truck_.p.z, &tx, &ty);
        const float th = atan2f(truck_.bz.x, truck_.bz.z), c = cosf(th), s = sinf(th);
        P2 tri[3] = {{0, -5}, {3.5f, 4}, {-3.5f, 4}};
        for (P2 &p : tri) {
            const float x = p.x * c - p.y * s, y = p.x * s + p.y * c;
            p = {tx + x, ty + y};
        }
        fill_poly(fb, tri, 3, rgb(255, 255, 255));
    }
};

}  // namespace rb

std::unique_ptr<Game> make_ridgeback()
{
    return std::make_unique<rb::Ridgeback>();
}

}  // namespace games
