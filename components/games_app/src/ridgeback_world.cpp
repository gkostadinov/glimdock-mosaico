// SPDX-License-Identifier: Apache-2.0
// Ridgeback's world: four regions in bands along z, ridges between them
// crossed at a gate, mountains at the sides. Each region has camps and
// places worth finding, trails between them, a river (water, a dry wash in
// the desert, ice in the snow), mud, rock fields and forests.
#include <string.h>

#include <vector>

#include "ridgeback.h"

namespace games {
namespace rb {

namespace {
const char *const REGION_NAMES[NREGIONS] = {"Pine Ridge", "Birch Hollow", "Red Mesa", "Frost Pass"};

const Palette PALS[NREGIONS] = {
    // Pine Ridge
    {
        0x5A8FD6, 0xE4DCC6, 0xAFC0D2, 0x8FA6BE, 0xFFFFFF, {0.55f, 0.78f, -0.42f}, 0xFFF1DC, 0xC4D6EE, 0.62f, 0.58f, 16, 46,
        {0x7FA34A, 0x8CAD4F, 0x76994A}, {0xB3AA62, 0xA5A25E}, 0x9CC05A, 0xF6EEF8, {0xB08A5E, 0xA47F55}, {0x725238, 0x7E5C40},
        {0x8D8A80, 0x7F7D75}, 0x8D8A80, {0xC2AE84, 0xB7A27A}, 0x3F86B8, {0x908A7E, 0x7E7A72}, 0x3A2A1C
    },
    // Birch Hollow
    {
        0x6C8FCB, 0xF1D2A6, 0xC9B6A6, 0xA98F80, 0xFFF4E4, {-0.78f, 0.42f, 0.1f}, 0xFFD9A8, 0xD8C8C0, 0.72f, 0.58f, 18, 46,
        {0xB59A45, 0xC4A24A, 0xA88E40}, {0xC9A85A, 0xBE9C50}, 0xD9B250, 0xC8502E, {0x9C7450, 0x8E6A48}, {0x6C4E34, 0x78583A},
        {0x8A857A, 0x7A766C}, 0x8A857A, {0xB59E78, 0xA8916C}, 0x46708E, {0x8C8676, 0x7A7566}, 0x3A2A1C
    },
    // Red Mesa
    {
        0x2D3F7A, 0xF09A62, 0xB0708A, 0x8A4E5E, 0xF6A88A, {0.22f, 0.12f, 0.97f}, 0xFFB070, 0xB8A0C8, 0.8f, 0.62f, 20, 48,
        {0xD49A5E, 0xCC9058, 0xDDA466}, {0xE0AE70, 0xD8A468}, 0xC7B06A, 0xE8D6A0, {0xE2B27A, 0xD8A870}, {0xF0C890, 0xE8BE84},
        {0xB4563A, 0x9E4A34}, 0xCC7048, {0xD0A070, 0xC89466}, 0xC89466, {0xB05A3E, 0x984A34}, 0x8A5A36
    },
    // Frost Pass
    {
        0x7F9AC0, 0xD0DAE6, 0xB4C2D4, 0x96A8C0, 0xE6ECF2, {0.45f, 0.62f, 0.4f}, 0xFFF6EC, 0xB8C8E0, 0.58f, 0.62f, 14, 44,
        {0xEEF2F7, 0xE2E9F2, 0xF6F9FC}, {0xFFFFFF, 0xF4F8FC}, 0x6A6458, 0xFFFFFF, {0xC4CBD4, 0xB8C0CA}, {0xFFFFFF, 0xF2F6FA},
        {0x5C6068, 0x50545C}, 0x666A72, {0xE4EAF0, 0xDCE3EA}, 0xA8D4E8, {0x5E626A, 0x54575E}, 0x8A96A4
    },
};

struct PlaceName {
    const char *name, *lore;
};
// Every camp and place: its name and a line of its story (by region: 2 camps, then 8 places; three sets of 40).
constexpr int NAME_SETS = 3, NAMES_PER_SET = NREGIONS * 10;
const PlaceName NAMES[] = {
    {"Larch Camp", "A ranger's camp under the larches: fuel, a workbench and a board of jobs."},
    {"Fern Hollow Camp", "A camp in a fern-filled hollow. The stove is always warm."},
    {"Hatchet Cairn", "Surveyors stacked it in 1958 to mark the hatchet line. Somebody keeps adding stones."},
    {"Bear Hill Lookout", "The fire watch left in '79. The logbook's last line: quiet season, saw the elk again."},
    {"Trapper Pete's Cabin", "A stove, a cot and a calendar stuck on March. The door still latches."},
    {"The Green Hauler", "A logging truck that missed the bend. Ferns grow through the cab now."},
    {"Whisper Falls", "You hear it long before you see it. The pool below is cold enough to hurt."},
    {"Old Grandfather", "A pine older than the maps. Three people can't reach round it."},
    {"Mossback Cairn", "So mossy it looks grown, not built."},
    {"Ridge Mast", "The rangers' radio mast, its ladder rusted to the third rung."},
    {"Aspen Camp", "A camp among the aspens, leaves always in the coffee."},
    {"Copper Leaf Camp", "An old mill yard turned camp, the best workshop in the valley."},
    {"Hollow Mill", "A saw mill's office. The wheel outside turned until the creek moved away."},
    {"Copper Arch", "A stone bridge the river cut, then left behind."},
    {"The Lantern Birch", "Its leaves turn first every autumn: the valley's clock."},
    {"Kestrel Tower", "Birdwatchers built it. The view is worth the climb."},
    {"The Orchard Tractor", "Left where it last ploughed. Apples still fall on its seat."},
    {"Leafdrop Falls", "Every autumn the pool below fills with gold."},
    {"Shepherd's Cairn", "Built to find the way home in the fog."},
    {"Twin Birches", "Two trunks, one root. Travellers tie ribbons to them."},
    {"Saguaro Camp", "A camp in the shade of giant cactus. Water is worth more than fuel here."},
    {"Cinder Flats Camp", "A camp on black cinder, far out on the flats."},
    {"Sunset Arch", "At dusk the sun sits right in it. People drive for days to see that."},
    {"Eagle Rim", "The mesa ends in a sheer drop. On a clear day you can see the pass."},
    {"The Prospector's Wagon", "Its owner went looking for copper and never came back for it."},
    {"Dry Wash Cairn", "It marks the only safe way down when the flash floods come."},
    {"Old Windpump", "It still turns, pumping water nobody comes for."},
    {"The Needle's Eye", "A hole in the rock you can just fit a truck through. Can you?"},
    {"Painted Steps", "Red, orange, white: the mesa's layers like a stairway."},
    {"Adobe Station", "A mail stop for riders, a century gone."},
    {"Frostbite Camp", "A hut and a fuel drum below the pass. Mind the ice on the step."},
    {"High Col Camp", "The highest camp of all, wind-scoured, the stars close."},
    {"Steam Pool", "Hot water in the snow. Drivers stop here to thaw their hands."},
    {"Summit Cairn", "The highest stones in the pass. Add one and make a wish."},
    {"Avalanche Hut", "A shelter dug into the slope, its door on the downhill side."},
    {"Cloud Ledge", "Above the clouds most mornings. Below, nothing but white."},
    {"Weather Station", "Its instruments still log the wind, for no one."},
    {"Bubbling Spring", "Warm enough that ice never forms round it."},
    {"The Snowcat", "Lost in a whiteout. Its tracks point at the hut it never reached."},
    {"Lost Climber's Cairn", "No name, just stones. Everyone who passes adds one."},
    // ---- a second and third name for every place (another land draws from all three) ----
    {"Spruce Gap Camp", "A camp in the gap between two spruce stands. The kettle never cools."},
    {"Tamarack Camp", "Built round an old fire tower's footings: fuel, tools and the day's work."},
    {"Survey Peg Cairn", "Stacked over a brass survey peg. The date on it is worn to a smudge."},
    {"Owl Point Lookout", "Owls nest under the cab now. The watcher's chair still faces west."},
    {"Widow Hale's Cabin", "Swept and tidy, as if she just stepped out. Her tea tin is still full."},
    {"The Rusty Skidder", "A log skidder that slid off the ridge. Moss has its tyres now."},
    {"Ribbon Falls", "A thin white thread down a black cliff. It freezes solid in winter."},
    {"The Lightning Pine", "Split by a strike and still growing, both halves green."},
    {"Fog Line Cairn", "It stands where the morning fog stops. Above it, always sun."},
    {"Pine Mast Relay", "A relay mast for the logging radios. It still hums in the wind."},
    {"Hazel Camp", "A camp among the hazels, nuts underfoot all autumn."},
    {"Millpond Camp", "Built by the old millpond. The ducks have opinions about trucks."},
    {"Cider Press House", "Barrels stacked to the rafters, all empty. It still smells sweet."},
    {"Fox Gate", "A rock arch just wide enough for a fox, or a careful truck."},
    {"The Council Oak", "The valley's elders met under it. The bench round it is carved with names."},
    {"Bell Tower Ruin", "The chapel is gone, the tower stayed. The bell rings in a gale."},
    {"The Milk Lorry", "Its last round ended in the ditch. The churns still stand in a row behind."},
    {"Amber Steps", "A staircase of little falls, brown as tea from the peat."},
    {"Harvest Cairn", "One stone added every harvest. It is taller than you now."},
    {"The Weeping Beech", "Its branches reach the ground all round: a room made of leaves."},
    {"Mesquite Camp", "A camp in a mesquite thicket: shade, fuel, and a radio for the weather."},
    {"Rimrock Camp", "Up on the rimrock, where the wind keeps the dust off."},
    {"Keyhole Arch", "Shaped like a keyhole. They say the right truck unlocks the mesa."},
    {"Long View Point", "Three canyons meet below. Count the hawks."},
    {"The Ore Hopper", "An ore car that rolled off the old rails, still half full of copper rock."},
    {"Coyote Cairn", "Coyotes mark it every night. Drivers mark it every day."},
    {"Signal Butte Mast", "A heliograph post from the survey days, its mirrors long gone."},
    {"The Twin Spans", "Two arches side by side, like spectacles on the rock's nose."},
    {"Vulture's Perch", "A ledge over a drop so deep the river below looks like string."},
    {"Stage Stop Ruin", "Coaches changed horses here. The trough still catches rain."},
    {"Icefall Camp", "A hut and a heater under the icefall. Listen to it creak at night."},
    {"Ptarmigan Camp", "The last camp before the col, named for the white birds round it."},
    {"Kettle Spring", "It bubbles like a kettle about to boil. Drivers warm their soup in it."},
    {"Windward Cairn", "Built on the windward side, so it never drifts under."},
    {"Ranger's Bothy", "Four walls, a bunk and a logbook full of thank-yous."},
    {"Glacier Window", "A gap in the ridge with the whole glacier framed in it."},
    {"Avalanche Mast", "Its sensors warn the valley. Its light blinks green: all quiet."},
    {"Mist Pool", "Steam hangs over it day and night, glowing at dusk."},
    {"The Plough Truck", "A snowplough that met a bigger drift. Its blade points at the sky."},
    {"Pennant Cairn", "A pole of faded pennants on top, snapping in the wind."},
    {"Cold Creek Camp", "A camp where the creek runs clear and cold. Fill your bottles."},
    {"Hemlock Camp", "Deep in the hemlocks: dark at noon, warm inside."},
    {"Elk Horn Cairn", "Topped with an antler someone found nearby. It points north."},
    {"Smoke Ridge Lookout", "The tallest tower on the ridge. The map on its table still shows the old burn."},
    {"Snowshoe Cabin", "Snowshoes hang by the door, ready for a winter that comes early up here."},
    {"The Lost Bus", "A school bus, painted over twice. Nobody knows how it got up here."},
    {"Thunder Chute", "Not tall, but loud: the whole river squeezed through one crack."},
    {"The Twisted Fir", "Grown in a spiral, as if it turned to watch the sun go round."},
    {"Lookout Path Cairn", "It marks where the old path to the lookout leaves the road."},
    {"Weather Vane Mast", "A copper fox on top, turning to face whatever weather comes."},
    {"Rowan Camp", "Red rowan berries over the gate. The birds eat well here."},
    {"Goose Meadow Camp", "Geese stop on the meadow every autumn. So do drivers."},
    {"The Beekeeper's Hut", "Hives behind, honey jars inside, labelled in neat old handwriting."},
    {"Ivy Bridge", "A stone arch swallowed by ivy. You can just make out the date carved on it."},
    {"The Old Walnut", "Its nuts are the size of fists. The squirrels guard it fiercely."},
    {"Pigeon Loft Tower", "Racing pigeons were raised here. A few still come home."},
    {"The Hay Wain", "A hay cart left mid-field, its wheels sunk to the hubs."},
    {"Mill Race Falls", "Where the mill's channel spills back into the river, foaming."},
    {"Boundary Cairn", "Two farms argued over it for fifty years. It hasn't moved."},
    {"The Hollow Elm", "Hollow enough to stand inside. Children carved it a door."},
    {"Yucca Camp", "Yuccas round a water tank. Fuel is cheap out here, water is not."},
    {"Dust Devil Camp", "Out where the dust devils dance. Shut the door behind you."},
    {"Window Rock", "A square hole high in the cliff, blue sky through it."},
    {"Canyon Lip", "Step to the edge and look down: the canyon goes on for ever."},
    {"The Tin Lizzie", "A very old car, sand-blasted down to bare metal and pride."},
    {"Lizard Cairn", "Lizards sun on it all day. Drive slowly."},
    {"Fire Tank Tower", "A water tank on legs. The ladder is warm to the touch at noon."},
    {"Hourglass Arch", "Wide at the top and bottom, thin in the middle. It won't stand for ever."},
    {"Sundown Shelf", "Flat rock facing west: the best seat for the sunset."},
    {"Assay Office", "Where miners weighed their luck. The scales still balance."},
    {"Crampon Camp", "Spikes, ropes and fuel: everything for the climb."},
    {"Starfield Camp", "So high and clear the stars come down to the snow."},
    {"Blue Pool", "Hot water, bright blue, in a ring of ice."},
    {"Whiteout Cairn", "Tall and painted red, so you can find it in a whiteout."},
    {"Signal Hut", "The old relay hut. The radio still crackles if you switch it on."},
    {"Eagle's Saddle", "A notch in the ridge, a valley on each side."},
    {"Ice Watch Tower", "It watched the glacier for a hundred years. The glacier won."},
    {"Smoking Rock", "Steam rises from a crack in the stone. Snow never settles on it."},
    {"The Lost Snowmobile", "Half buried, its headlight staring out of the drift."},
    {"Last Step Cairn", "The last cairn before the top. Most turn back here."},
};
const char *const KIND_NAMES[NKINDS] = {"Camp", "Cairn", "Lookout", "Cabin", "Wreck", "Arch", "Falls", "Giant tree", "Hot spring", "Overlook"};

float vnoise(float x, float z, uint32_t seed)
{
    const float x0 = floorf(x), z0 = floorf(z);
    const int ix = int(x0), iz = int(z0);
    float fx = x - x0, fz = z - z0;
    fx = fx * fx * (3 - 2 * fx);
    fz = fz * fz * (3 - 2 * fz);
    const float a = hash2(ix, iz, seed), b = hash2(ix + 1, iz, seed), c = hash2(ix, iz + 1, seed), d = hash2(ix + 1, iz + 1, seed);
    return mixf(mixf(a, b, fx), mixf(c, d, fx), fz);
}
float sq(float x)
{
    return x * x;
}
float hills_for(int b, float x, float z, bool fine, uint32_t salt)
{
    switch (b) {
    case AUTUMN:
        return 8 * vnoise(x / 40, z / 40, 21 + salt) + 3 * vnoise(x / 14, z / 14, 22 + salt) + (fine ? 0.5f * vnoise(x / 4.2f, z / 4.2f, 23 + salt) : 0);
    case DESERT:
        return 5 * vnoise(x / 48, z / 48, 31 + salt) + 1.6f * vnoise(x / 16, z / 16, 32 + salt) + (fine ? 0.35f * vnoise(x / 4.2f, z / 4.2f, 33 + salt) : 0);
    case SNOW: {
        const float ridge = 1 - fabsf(2 * vnoise(x / 30, z / 30, 43 + salt) - 1);
        return 11 * vnoise(x / 34, z / 34, 41 + salt) + 4 * ridge + 3 * vnoise(x / 11, z / 11, 42 + salt) + (fine ? 0.6f * vnoise(x / 4.2f, z / 4.2f, 44 + salt) : 0);
    }
    default:
        return 10 * vnoise(x / 36, z / 36, 11 + salt) + 3.6f * vnoise(x / 12, z / 12, 12 + salt) + (fine ? 0.6f * vnoise(x / 4.2f, z / 4.2f, 13 + salt) : 0);
    }
}
float hills(float x, float z, bool fine, uint32_t salt)
{
    const Blend B = blend_at(z);
    const float a = hills_for(B.a, x, z, fine, salt);
    return B.k <= 0 ? a : mixf(a, hills_for(B.b, x, z, fine, salt), B.k);
}
}  // namespace

const char *region_name(int r)
{
    return REGION_NAMES[std::clamp(r, 0, NREGIONS - 1)];
}
const Palette &palette(int r)
{
    return PALS[std::clamp(r, 0, NREGIONS - 1)];
}
const char *species_name(int k)
{
    static const char *const N[NSPECIES] = {"a red deer", "a fox", "a wild boar", "a jackrabbit", "a coyote", "a mountain goat", "a snow hare"};
    return N[std::clamp(k, 0, NSPECIES - 1)];
}

const char *site_kind_name(int k)
{
    return KIND_NAMES[std::clamp(k, 0, NKINDS - 1)];
}
const char *challenge_name(int i)
{
    static const char *const N[MAX_CHALLENGES] = {"Boulder Run", "Fern Gully", "Lookout Climb", "Copper Creek", "Leaf Ledge", "Hollow Climb",
                                                  "Red Steps",   "Wash Out",   "Slickrock Stair", "Ice Ledge", "White Wall", "Cornice Crawl"
                                                 };
    return N[std::clamp(i, 0, MAX_CHALLENGES - 1)];
}

const char *site_name(int i)
{
    return NAMES[std::clamp(i, 0, int(sizeof(NAMES) / sizeof(NAMES[0])) - 1)].name;
}
const char *site_lore(int i)
{
    return NAMES[std::clamp(i, 0, int(sizeof(NAMES) / sizeof(NAMES[0])) - 1)].lore;
}

float site_yaw(int s)
{
    return hash2(s, 7, 3) * TAU;
}

int region_at(float z)
{
    return std::clamp(int(floorf(z / BAND)), 0, NREGIONS - 1);
}
Blend blend_at(float z)
{
    constexpr float W2 = 16;  // blend over the ridge between regions
    const int r = region_at(z);
    const float local = z - float(r) * BAND;
    if (local > BAND - W2 && r < NREGIONS - 1) {
        return {r, r + 1, smoothstep(0, 1, (local - (BAND - W2)) / (2 * W2))};
    }
    if (local < W2 && r > 0) {
        return {r - 1, r, smoothstep(0, 1, 0.5f + local / (2 * W2))};
    }
    return {r, r, 0};
}

// ---- building ----------------------------------------------------------------------------------
float World::river_z(int r, float x) const
{
    return float(r) * BAND + 200 + 40 * sinf(x * 0.011f + float(r) * 1.7f + float(seed_ % 7)) + 15 * sinf(x * 0.031f + float(r));
}

void World::add_trail(V3 a, V3 b, uint32_t seed, bool wiggle)
{
    const float len = length(V3{b.x - a.x, 0, b.z - a.z});
    const int n = std::max(2, int(len / 10));
    const V3 d = norm(V3{b.x - a.x, 0, b.z - a.z}), side{d.z, 0, -d.x};
    const float wig = wiggle ? std::min(16.f, len * 0.08f) : 0, ph = hash2(int(seed), 3, 9) * TAU, waves = 1 + float(int(len / 90));
    for (int k = 0; k <= n && n_trail_ < MAX_TRAIL; ++k) {
        const float t = float(k) / float(n);
        const float off = wig * sinf(t * PI * waves + ph) * sinf(t * PI);
        trail_[n_trail_] = a + (b - a) * t + side * off;
        trail_[n_trail_].y = 0;
        trail_link_[n_trail_] = k < n ? int16_t(n_trail_ + 1) : int16_t(-1);
        ++n_trail_;
    }
}

void World::add_path(const V3 *pts, int n)
{
    for (int k = 0; k < n && n_trail_ < MAX_TRAIL; ++k) {
        trail_[n_trail_] = {pts[k].x, 0, pts[k].z};
        trail_link_[n_trail_] = k + 1 < n ? int16_t(n_trail_ + 1) : int16_t(-1);
        ++n_trail_;
    }
}

void World::index_trails()
{
    std::vector<uint16_t> counts(size_t(BX * BZ), 0);
    auto each = [&](int i, auto &&fn) {
        const int j = trail_link_[i];
        if (j < 0) {
            return;
        }
        const float x0 = std::min(trail_[i].x, trail_[j].x) - 14, x1 = std::max(trail_[i].x, trail_[j].x) + 14;
        const float z0 = std::min(trail_[i].z, trail_[j].z) - 14, z1 = std::max(trail_[i].z, trail_[j].z) + 14;
        for (int bz = std::max(0, int((z0) / BUCKET)); bz <= std::min(BZ - 1, int(z1 / BUCKET)); ++bz) {
            for (int bx = std::max(0, int((x0 + HALF_W) / BUCKET)); bx <= std::min(BX - 1, int((x1 + HALF_W) / BUCKET)); ++bx) {
                fn(bz * BX + bx);
            }
        }
    };
    for (int i = 0; i < n_trail_; ++i) {
        each(i, [&](int b) {
            ++counts[size_t(b)];
        });
    }
    int sum = 0;
    for (int b = 0; b < BX * BZ; ++b) {
        bucket_first_[b] = uint16_t(sum);
        sum += counts[size_t(b)];
    }
    bucket_first_[BX * BZ] = uint16_t(sum);
    bucket_items_.assign(size_t(sum), 0);
    std::vector<uint16_t> fill(bucket_first_, bucket_first_ + BX * BZ);
    for (int i = 0; i < n_trail_; ++i) {
        each(i, [&](int b) {
            if (fill[size_t(b)] < bucket_first_[b + 1]) {
                bucket_items_[fill[size_t(b)]++] = uint16_t(i);
            }
        });
    }
}

void World::build(uint32_t seed)
{
    seed_ = seed;
    salt_ = seed == FIRST_LAND ? 0 : (seed * 2654435761u) >> 4 | 1;
    far_h_.assign(size_t((FAR_NX + 1) * (FAR_NZ + 1)), 0);
    far_col_.assign(size_t(FAR_NX * FAR_NZ), 0);
    far_done_.assign(size_t(FAR_BX * FAR_BZ), 0);
    Rng r(seed), nr(seed ^ 0x5EEDu);  // (the names and the places' order from their own stream: the layout's stays as it was)
    n_sites_ = n_trail_ = 0;
    memset(trail_graded_, 0, sizeof(trail_graded_));
    for (int k = 0; k < NREGIONS; ++k) {
        n_knolls_[k] = 0;
    }
    for (int k = 0; k < NREGIONS; ++k) {
        gate_x_[k] = r.range(-110, 110);
    }
    static const uint8_t KINDS[NREGIONS][8] = {
        {CAIRN, TOWER, CABIN, WRECK, FALLS, GIANT, CAIRN, TOWER},
        {CABIN, ARCH, GIANT, TOWER, WRECK, FALLS, CAIRN, GIANT},
        {ARCH, OVERLOOK, WRECK, CAIRN, TOWER, ARCH, OVERLOOK, CABIN},
        {SPRING, CAIRN, CABIN, OVERLOOK, TOWER, SPRING, WRECK, CAIRN},
    };
    for (int reg = 0; reg < NREGIONS; ++reg) {
        const float z0 = float(reg) * BAND;
        const int first = n_sites_;
        // camps: one by the way in, one far in
        const float in_x = reg == 0 ? 0 : gate_x_[reg - 1];
        // each place's name from one of the three sets (the first land: the first set), and the places shuffled
        auto name_of = [&](int slot) {
            const int set = salt_ == 0 ? 0 : int(nr.f() * NAME_SETS) % NAME_SETS;
            return uint8_t(set * NAMES_PER_SET + reg * 10 + slot);
        };
        int order[8] = {0, 1, 2, 3, 4, 5, 6, 7};
        if (salt_ != 0) {
            for (int k = 7; k > 0; --k) {
                std::swap(order[k], order[int(nr.f() * float(k + 1)) % (k + 1)]);
            }
        }
        sites_[n_sites_++] = {{in_x + r.range(-20, 20), 0, z0 + 34}, CAMP, uint8_t(reg), name_of(0)};
        sites_[n_sites_++] = {{r.range(-220, 220), 0, z0 + 300 + r.range(-12, 12)}, CAMP, uint8_t(reg), name_of(1)};
        // places worth finding: a jittered 4 x 2 grid, away from the river and the camps
        for (int k = 0; k < 8 && n_sites_ < MAX_SITES; ++k) {
            const float gx = -330 + 220 * float(k % 4) + r.range(-60, 60);
            float gz = z0 + (k < 4 ? 95 : 250) + r.range(-30, 30);
            const int slot = order[k];  // which of the region's places stands in this spot
            const uint8_t kind = KINDS[reg][slot];
            if (kind == FALLS || kind == SPRING) {
                gz = river_z(reg, gx) + (r.f() < 0.5f ? -16.f : 16.f);  // by the water
            } else if (fabsf(gz - river_z(reg, gx)) < 22) {
                gz += gz < river_z(reg, gx) ? -24.f : 24.f;
            }
            if ((kind == OVERLOOK || kind == TOWER) && n_knolls_[reg] < MAX_KNOLLS) {  // a lookout: on a knoll of its own, to look out from
                // (an overlook's higher: it is there for the view; a tower has its own height)
                knoll_x_[reg][n_knolls_[reg]] = gx, knoll_z_[reg][n_knolls_[reg]] = gz, knoll_h_[reg][n_knolls_[reg]] = kind == OVERLOOK ? 14.f : 8.f;
                ++n_knolls_[reg];
            }
            sites_[n_sites_++] = {{gx, 0, gz}, kind, uint8_t(reg), name_of(2 + slot)};
        }
        // trails: a tree joining the region's places and gates (Prim), and two loops
        std::vector<V3> nodes;
        for (int s = first; s < n_sites_; ++s) {  // (each place's trail ends in front of it, where a truck parks, not through its buildings)
            const float yaw = site_yaw(s);
            nodes.push_back(sites_[s].p + V3{sinf(yaw), 0, cosf(yaw)} * 13.f);
        }
        if (reg > 0) {
            nodes.push_back({gate_x_[reg - 1], 0, z0 + 2});
        }
        if (reg < NREGIONS - 1) {
            nodes.push_back({gate_x_[reg], 0, z0 + BAND - 2});
        }
        const int n = int(nodes.size());
        std::vector<bool> in(size_t(n), false);
        std::vector<std::pair<int, int>> edges;
        in[0] = true;
        for (int added = 1; added < n; ++added) {
            float best = 1e18f;
            int bi = -1, bj = -1;
            for (int i = 0; i < n; ++i) {
                for (int j = 0; j < n; ++j) {
                    if (in[size_t(i)] && !in[size_t(j)]) {
                        const float d = sq(nodes[size_t(i)].x - nodes[size_t(j)].x) + sq(nodes[size_t(i)].z - nodes[size_t(j)].z);
                        if (d < best) {
                            best = d, bi = i, bj = j;
                        }
                    }
                }
            }
            in[size_t(bj)] = true;
            edges.push_back({bi, bj});
        }
        for (int loop = 0; loop < 2; ++loop) {  // the shortest joins not yet made
            float best = 1e18f;
            int bi = -1, bj = -1;
            for (int i = 0; i < n; ++i) {
                for (int j = i + 1; j < n; ++j) {
                    bool have = false;
                    for (auto &e : edges) {
                        have = have || (e.first == i && e.second == j) || (e.first == j && e.second == i);
                    }
                    const float d = sq(nodes[size_t(i)].x - nodes[size_t(j)].x) + sq(nodes[size_t(i)].z - nodes[size_t(j)].z);
                    if (!have && d < best && d > 60 * 60) {
                        best = d, bi = i, bj = j;
                    }
                }
            }
            if (bi >= 0) {
                edges.push_back({bi, bj});
            }
        }
        for (auto &e : edges) {
            add_trail(nodes[size_t(e.first)], nodes[size_t(e.second)], seed + uint32_t(n_trail_));
        }
    }
    index_trails();
    make_landforms();
    hf.init(CELL, [](void *ctx, float x, float z) {
        return static_cast<const World *>(ctx)->height_fn(x, z);
    }, this);
    cells_.forget();
    trees_.forget();
    for (int reg = 0; reg < NREGIONS; ++reg) {
        water_[reg] = 0;
    }
    for (int s = 0; s < n_sites_; ++s) {
        sites_[s].p.y = height_fn(sites_[s].p.x, sites_[s].p.z);
    }
    for (int i = 0; i < n_landforms_; ++i) {
        landforms_[i].top = height_fn(landforms_[i].x, landforms_[i].z);
    }
    coarse_.assign(size_t(COARSE_NX * COARSE_NZ), 0);
    for (int j = 0; j < COARSE_NZ; ++j) {
        for (int i = 0; i < COARSE_NX; ++i) {
            coarse_[size_t(j * COARSE_NX + i)] = int16_t(clampf(height_fn(float(i) * COARSE - HALF_W, float(j) * COARSE) * 10, -32000, 32000));
        }
    }
    // The rivers' levels: 2.25 m below the hills at the bed, but always a
    // little below the ground on either bank (to 26 m out, where the water
    // ends), so it stays in its channel instead of flooding low ground beside
    // it or hanging over a dip (a stretch whose banks fall away runs low).
    for (int reg = 0; reg < NREGIONS; ++reg) {
        for (int k = 0; k < RIVER_N; ++k) {
            const float x = float(k) * 2 - HALF_W, zr = river_z(reg, x);
            float lv = hills(x, zr, false, salt_) - 2.25f;
            for (float off : {
                        -26.f, -21.f, -16.f, -11.f, 11.f, 16.f, 21.f, 26.f
                    }) {
                lv = std::min(lv, height_fn(x, zr + off) - 0.25f);
            }
            river_lv_[reg][k] = lv;
        }
    }
    make_challenges(r);
    Rng cr(seed ^ 0xC2A7Eu);  // (the second two of each region's crates from their own stream: the first land's first eight stay put)
    for (int i = 0; i < CRATES; ++i) {  // crates: off the trails, by rocks or in the woods, away from camps and places
        const int reg = i < 2 * NREGIONS ? i / 2 : (i - 2 * NREGIONS) / 2;
        Rng &rr = i < 2 * NREGIONS ? r : cr;
        V3 best{0, 0, float(reg) * BAND + 180};
        float score = -1e9f;
        for (int tries = 0; tries < 40; ++tries) {
            const V3 p{rr.range(-HALF_W + 90, HALF_W - 90), 0, float(reg) * BAND + rr.range(40, BAND - 50)};
            float near_site = 1e9f;
            for (int s = 0; s < n_sites_; ++s) {
                near_site = std::min(near_site, length(V3{sites_[s].p.x - p.x, 0, sites_[s].p.z - p.z}));
            }
            float level;
            bool crowded = false;  // apart from the region's other crates
            for (int k = 0; k < i; ++k) {
                crowded = crowded || (region_at(crates_[k].z) == reg && length(V3{crates_[k].x - p.x, 0, crates_[k].z - p.z}) < (i < 2 * NREGIONS ? 150.f : 110.f));
            }
            if (near_site < 45 || trail_distance(p.x, p.z) < 18 || water(p.x, p.z, &level) || crowded) {
                continue;
            }
            const float sc = rockiness(p.x, p.z) + vnoise(p.x / 40, p.z / 40, 31 + salt_) + rr.f() * 0.3f;  // a rock field or a wood
            if (sc > score) {
                score = sc, best = p;
            }
        }
        for (int pass = 0; pass < 3; ++pass) {  // out of any rock it landed in (it would hide inside)
            const int ci = int(floorf(best.x / CELL)), cj = int(floorf(best.z / CELL));
            for (int j = cj - 2; j <= cj + 2; ++j) {
                for (int k = ci - 2; k <= ci + 2; ++k) {
                    const CellInfo &c = cell(k, j);
                    V3 d{best.x - c.rk.c.x, 0, best.z - c.rk.c.z};
                    const float l = length(d), need = c.rk.r + 0.9f;
                    if (c.rock && l < need) {
                        d = l > 0.01f ? d * (1 / l) : V3{1, 0, 0};
                        best = V3{c.rk.c.x, 0, c.rk.c.z} + d * need;
                    }
                }
            }
        }
        crates_[i] = {best.x, height_fn(best.x, best.z), best.z};
    }
}

float World::rockiness(float x, float z) const
{
    return vnoise(x / 40, z / 40, 77 + salt_);
}

float World::softness(float x, float z) const
{
    return vnoise(x / 26, z / 26, 40 + salt_);
}

// Each region's three challenge trails: from a trailhead near a camp or a
// place, a route of flags picked step by step through the hardest ground that
// is still drivable (no slope past about 32 degrees, no water past the
// stock wading depth), towards another place.
void World::make_challenges(Rng &r)
{
    // Each trail leaves a place for another in its region by way of the
    // roughest ground near (two detours for the brutal ones): about 300, 450
    // and 600 m by level; the longest of three tries is kept.
    n_challenges_ = 0;
    for (int reg = 0; reg < NREGIONS; ++reg) {
        const float z0 = float(reg) * BAND;
        int region_sites[16], ns = 0;
        for (int s = 0; s < n_sites_ && ns < 16; ++s) {
            if (sites_[s].region == reg) {
                region_sites[ns++] = s;
            }
        }
        for (int k = 0; k < 3 && n_challenges_ < MAX_CHALLENGES && ns >= 2; ++k) {
            const int from = region_sites[(k * 3 + 1) % ns];
            int to = region_sites[(k * 3 + 5) % ns];
            if (to == from) {
                to = region_sites[(k * 3 + 6) % ns];
            }
            const int level = 1 + std::min(2, (reg + k) / 2);
            const float want = 150 + 150 * float(level);
            Challenge &best = challenges_[n_challenges_];
            best.n = 0;
            float best_len = 0;
            for (int attempt = 0; attempt < 3 && best_len < want; ++attempt) {
                Challenge &c = scratch_;
                V3 way[3];
                int nw = 0;
                V3 at = sites_[from].p;
                for (int d = 0; d < (level == 3 ? 2 : 1); ++d) {  // a detour through rock, mud or ice
                    V3 pick = at;
                    float ps = -1e9f;
                    for (int t = 0; t < 24; ++t) {
                        const V3 q{r.range(-HALF_W + 90, HALF_W - 90), 0, z0 + r.range(40, BAND - 40)};
                        const float dist = length(V3{q.x - at.x, 0, q.z - at.z});
                        float lv;
                        if (dist < 110 || dist > 240 || water(q.x, q.z, &lv)) {
                            continue;
                        }
                        const float sc = rockiness(q.x, q.z) + softness(q.x, q.z) + (reg == SNOW && fabsf(q.z - river_z(reg, q.x)) < 12 ? 0.8f : 0) + r.range(0, 0.4f);
                        if (sc > ps) {
                            ps = sc, pick = q;
                        }
                    }
                    way[nw++] = pick;
                    at = pick;
                }
                way[nw++] = sites_[to].p;
                int wi = 0;
                V3 p = sites_[from].p + norm(V3{way[0].x - sites_[from].p.x, 0, way[0].z - sites_[from].p.z}) * 18.f;  // the trailhead, out of the place
                c.n = 0, c.region = uint8_t(reg), c.level = uint8_t(level);
                c.flag[c.n++] = {p.x, height_fn(p.x, p.z), p.z};
                const float L = 22;
                // (the steepest a leg may climb, by level: an easy trail stays drivable on the truck as it comes)
                static const float MAX_SLOPE[4] = {0, 0.36f, 0.47f, 0.58f};
                bool arrived = false;
                for (int step = 0; step < 48 && c.n < MAX_FLAGS; ++step) {
                    V3 goal = way[wi];
                    float gd = length(V3{goal.x - p.x, 0, goal.z - p.z});
                    if (gd < 28 && wi + 1 < nw) {  // on to the next leg
                        goal = way[++wi];
                        gd = length(V3{goal.x - p.x, 0, goal.z - p.z});
                    }
                    if (gd < 28 && c.n >= 6) {
                        arrived = wi + 1 >= nw;
                        break;
                    }
                    // (the flags running out: straight for the end, so it finishes at its place)
                    float left = gd;
                    for (int w2 = wi + 1; w2 < nw; ++w2) {
                        left += length(V3{way[w2].x - way[w2 - 1].x, 0, way[w2].z - way[w2 - 1].z});
                    }
                    const bool hurry = c.n + int(left / L) + 3 >= MAX_FLAGS;
                    const float head = atan2f(goal.x - p.x, goal.z - p.z);
                    float score_best = -1e9f;
                    V3 pick = p;
                    for (int a = -6; a <= 6; ++a) {
                        const float ang = head + float(a) * 0.22f;
                        const V3 q{p.x + sinf(ang) * L, 0, p.z + cosf(ang) * L};
                        if (q.z < z0 + 22 || q.z > z0 + BAND - 26 || fabsf(q.x) > HALF_W - 70) {
                            continue;
                        }
                        // drivable? the steepest stretch and the deepest water on the way
                        float slope = 0, h0 = height_fn(p.x, p.z), water_hit = 0;
                        bool ok = true;
                        for (int t = 1; t <= 8 && ok; ++t) {
                            const float u = float(t) / 8;
                            const float x = p.x + (q.x - p.x) * u, z = p.z + (q.z - p.z) * u, h = height_fn(x, z);
                            slope = std::max(slope, fabsf(h - h0) / (L / 8));
                            h0 = h;
                            float lv;
                            if (water(x, z, &lv) && lv - h > 0.45f) {
                                ok = false;
                            } else if (water(x, z, &lv) && lv > h) {
                                water_hit = 1;
                            }
                        }
                        // (no trunk on the line between flags)
                        for (int t = 1; t <= 6 && ok; ++t) {
                            const float u = float(t) / 7, x = p.x + (q.x - p.x) * u, z = p.z + (q.z - p.z) * u;
                            Tree tr;
                            const int bi = int(floorf(x / (CELL * 3))), bj = int(floorf(z / (CELL * 3)));
                            ok = !(tree_in(bi, bj, &tr) && tr.kind != 3 && sq(tr.base.x - x) + sq(tr.base.z - z) < 2.2f * 2.2f);
                        }
                        if (!ok || slope > MAX_SLOPE[level]) {
                            continue;
                        }
                        const float mx = (p.x + q.x) / 2, mz = (p.z + q.z) / 2;
                        const float hard = 0.4f + 0.3f * float(level);  // (the hard parts count for more the harder the trail)
                        float cross = 0;  // (an easy trail keeps off bogs and off rock tilted across its way)
                        if (level == 1) {  // (looked at every metre: never through a bog, nor over rock tilted across its way)
                            const float sx = -(q.z - p.z) / L, sz = (q.x - p.x) / L;
                            cross = fabsf(height_fn(mx + sx * 1.5f, mz + sz * 1.5f) - height_fn(mx - sx * 1.5f, mz - sz * 1.5f)) / 3;
                            bool bad = false;
                            for (int t2 = 0; t2 <= int(L) && !bad; ++t2) {
                                const float u = float(t2) / L, ux = p.x + (q.x - p.x) * u, uz = p.z + (q.z - p.z) * u;
                                bad = softness(ux, uz) > 0.8f || (rockiness(ux, uz) > 0.6f && fabsf(height_fn(ux + sx * 1.5f, uz + sz * 1.5f) - height_fn(ux - sx * 1.5f, uz - sz * 1.5f)) / 3 > 0.4f);
                            }
                            if (bad) {
                                continue;
                            }
                        }
                        float score = (hurry ? 8.f : 1.6f) * (gd - length(V3{goal.x - q.x, 0, goal.z - q.z})) / L;  // getting there
                        score += (rockiness(mx, mz) > 0.68f ? (level == 1 && cross > 0.2f ? -2.f : 2.f) : 0) * hard;
                        score += (softness(mx, mz) > 0.7f ? (level == 1 ? -2.f : 1.5f) : 0) * hard;
                        score += water_hit * 2 * hard;
                        score += (reg == SNOW && fabsf(mz - river_z(reg, mx)) < 10 ? 1.5f : 0) * hard;  // the frozen river
                        score += level > 1 && slope > 0.25f ? (slope - 0.25f) * 6 : 0;
                        score += trail_distance(mx, mz) > 7 ? 0.6f : -1.f;  // off the beaten track
                        for (int f = 0; f + 1 < c.n; ++f) {                // never doubling back on itself
                            if (length(V3{c.flag[f].x - q.x, 0, c.flag[f].z - q.z}) < L * 0.8f) {
                                score -= 3;
                            }
                        }
                        score += r.range(-0.5f, 0.5f);
                        if (score > score_best) {
                            score_best = score, pick = q;
                        }
                    }
                    if (score_best < -1e8f) {
                        break;  // boxed in: end it here
                    }
                    p = pick;
                    c.flag[c.n++] = {p.x, height_fn(p.x, p.z), p.z};
                }
                float len = 0;
                for (int f = 1; f < c.n; ++f) {
                    len += length(V3{c.flag[f].x - c.flag[f - 1].x, 0, c.flag[f].z - c.flag[f - 1].z});
                }
                if (!arrived && c.n >= 6 && c.n < MAX_FLAGS) {  // near its place but not at it: a last flag where a truck parks there
                    const float yaw = site_yaw(to);
                    const V3 park = sites_[to].p + V3{sinf(yaw), 0, cosf(yaw)} * 13.f;
                    if (length(V3{c.flag[c.n - 1].x - park.x, 0, c.flag[c.n - 1].z - park.z}) < 80) {
                        c.flag[c.n++] = {park.x, height_fn(park.x, park.z), park.z};
                        len += length(V3{c.flag[c.n - 1].x - c.flag[c.n - 2].x, 0, c.flag[c.n - 1].z - c.flag[c.n - 2].z});
                        arrived = true;
                    }
                }
                if (c.n >= 6 && (arrived ? len + 10000 : len) > best_len) {  // (one that finishes at its place beats a longer one that doesn't)
                    best = c, best_len = arrived ? len + 10000 : len;
                }
            }
            if (best_len >= 10000) {
                best_len -= 10000;
            }
            if (best.n >= 6) {
                if (best_len < want * 0.6f) {  // it came out short (boxed in): graded by what it is, not what was asked
                    best.level = uint8_t(std::max(1, level - (best_len < want * 0.4f ? 2 : 1)));
                }
                float steep = 0;  // (and never easier than its steepest leg)
                for (int f = 1; f < best.n; ++f) {
                    const V3 a = best.flag[f - 1], b = best.flag[f];
                    for (int t = 1; t <= 8; ++t) {
                        const float u0 = float(t - 1) / 8, u1 = float(t) / 8;
                        const float h0 = height_fn(a.x + (b.x - a.x) * u0, a.z + (b.z - a.z) * u0), h1 = height_fn(a.x + (b.x - a.x) * u1, a.z + (b.z - a.z) * u1);
                        steep = std::max(steep, fabsf(h1 - h0) / std::max(0.5f, length(V3{b.x - a.x, 0, b.z - a.z}) / 8));
                    }
                }
                best.level = uint8_t(std::max<int>(best.level, steep > 0.47f ? 3 : steep > 0.36f ? 2 : 1));
                for (int f = 1; f < best.n && best.level == 1; ++f) {  // (an easy one has no bog and no tilted rock, its last leg and a cut-short one included)
                    const V3 a = best.flag[f - 1], b = best.flag[f];
                    const float lg = std::max(0.5f, length(V3{b.x - a.x, 0, b.z - a.z})), sx = -(b.z - a.z) / lg, sz = (b.x - a.x) / lg;
                    for (float u = 0; u <= lg; u += 1) {
                        const float x = a.x + (b.x - a.x) * u / lg, z = a.z + (b.z - a.z) * u / lg;
                        if (softness(x, z) > 0.8f || (rockiness(x, z) > 0.6f && fabsf(height_fn(x + sx * 1.5f, z + sz * 1.5f) - height_fn(x - sx * 1.5f, z - sz * 1.5f)) / 3 > 0.4f)) {
                            best.level = 2;
                            break;
                        }
                    }
                }
                ++n_challenges_;
            }
        }
    }
}

// ---- the big landforms ---------------------------------------------------------------------------
// Three a region, from their own random stream: placed clear of the camps and places (they stand on level
// ground), the river and the ridges between regions; mesas and peaks clear of the trails too (a ridge or
// a hill may carry one over it).
void World::make_landforms()
{
    Rng lr(seed_ ^ 0x1A4DF0u);
    n_landforms_ = 0;
    static const uint8_t KIND[NREGIONS][3] = {{0, 0, 0}, {0, 0, 0}, {1, 1, 1}, {2, 2, 0}};
    for (int reg = 0; reg < NREGIONS; ++reg) {
        const float z0 = float(reg) * BAND;
        for (int k = 0; k < 3; ++k) {
            const uint8_t kind = KIND[reg][k];
            Landform best{};
            bool ok = false;
            for (int tries = 0; tries < 160 && !ok; ++tries) {
                Landform f{};
                f.kind = kind, f.region = uint8_t(reg);
                const float ang = lr.range(0, TAU);
                f.ca = cosf(ang), f.sa = sinf(ang);
                if (kind == 0) {  // a long forested ridge in the pines, rounder hills among the birches
                    f.h = lr.range(24, 34), f.r = std::max(lr.range(46, 60), (reg == SNOW ? 2.6f : 1.9f) * f.h), f.len = reg == PINE ? lr.range(85, 120) : std::max(f.r, lr.range(55, 72));
                } else if (kind == 1) {  // a mesa: cliffs all round but its ramp
                    f.h = lr.range(24, 32), f.r = lr.range(38, 52), f.len = lr.range(50, 70);
                } else {  // a broad snowy peak
                    f.h = lr.range(24, 29), f.r = lr.range(104, 116), f.len = f.r;
                }
                if (k == 0) {  // the region's landmark: half as high again and more, seen from all over (a mesa's ramp would run too long)
                    f.landmark = true;
                    f.h *= kind == 1 ? 1.35f : 1.8f;
                    if (kind == 0) {
                        f.r = std::max(f.r, 1.9f * f.h), f.len = reg == PINE ? std::max(f.len, 1.12f * f.r) : std::max(f.len, f.r);
                    }  // (a peak keeps its breadth: taller is steeper, and it finds room)
                }
                const float shrink = tries < (k == 0 ? 110 : 60) ? 1.f : tries < (k == 0 ? 140 : 110) ? 0.82f : 0.68f;  // no room: a smaller one (a landmark tries longer)
                // (a hill or a peak keeps its slope; a landmark peak keeps most of its height, steeper: the land's crown
                // whatever room it finds, its track a spiral at a steady grade all the same)
                f.r *= shrink, f.len *= shrink, f.h *= kind == 1 ? 0.5f + 0.5f * shrink : k == 0 && kind == 2 ? std::max(shrink, 0.92f) : shrink;
                f.x = lr.range(-HALF_W + 120, HALF_W - 120), f.z = z0 + lr.range(75, BAND - 75);
                if (k == 0) {  // (a landmark well inside its region: clear of the ridges and gates between)
                    const float reach = (kind == 2 ? 0.85f : 0.7f) * std::max(f.r, f.len) + 20;
                    f.z = std::clamp(f.z, z0 + std::min(reach, BAND / 2), z0 + BAND - std::min(reach, BAND / 2));
                    f.x = std::clamp(f.x, -HALF_W + std::min(reach + 60, HALF_W), HALF_W - std::min(reach + 60, HALF_W));
                }
                // how far it rises off the plain: a place stands beyond that (on its own level ground)
                const float extent = kind == 0 ? 0.95f * std::max(f.r, f.len) : kind == 1 ? 1.15f * std::max(f.r, f.len) : 0.85f * f.r;
                bool clear = fabsf(f.z - river_z(reg, f.x)) > 0.55f * std::max(f.r, f.len) + 26;
                for (int s = 0; s < n_sites_ && clear; ++s) {  // (a camp with room to park and set off)
                    clear = sq(sites_[s].p.x - f.x) + sq(sites_[s].p.z - f.z) > sq(extent + (sites_[s].kind == CAMP ? 34.f : 16.f));
                }
                for (int o = 0; o < n_landforms_ && clear; ++o) {
                    const Landform &g = landforms_[o];
                    clear = sq(g.x - f.x) + sq(g.z - f.z) > sq(std::max(g.r, g.len) + std::max(f.r, f.len) + 20) && !(g.kind == 1 && ramp_blocked(g, f));
                }
                if (clear && kind != 0) {  // no trail under a cliff or up a peak
                    for (int a = 0; a < 8 && clear; ++a) {
                        const float u = float(a) * TAU / 8;
                        clear = trail_distance(f.x + cosf(u) * f.r * 0.8f, f.z + sinf(u) * f.r * 0.8f) > 14 && trail_distance(f.x, f.z) > f.r;
                    }
                }
                if (clear && kind == 1) {  // a mesa's ramp: the way up over the gentlest ground (none steeper than ~20 degrees)
                    float best_steep = 1e9f, best_ang = 0;
                    for (int a = 0; a < 8; ++a) {
                        const float ang2 = float(a) * TAU / 8, ca = cosf(ang2), sa = sinf(ang2);
                        const float ramp = std::max(2.6f * f.len, 5.2f * f.h) + 8;
                        float steep = 0, prev = height_fn(f.x + ca * ramp, f.z + sa * ramp);
                        for (float u = ramp - 8; u > f.len * 0.8f; u -= 8) {
                            const float h = height_fn(f.x + ca * u, f.z + sa * u);
                            steep = std::max(steep, fabsf(h - prev) / 8);
                            prev = h;
                        }
                        float lv;
                        if (water(f.x + ca * f.len * 1.6f, f.z + sa * f.len * 1.6f, &lv)) {
                            steep += 1;
                        }
                        if (steep < best_steep) {
                            best_steep = steep, best_ang = ang2;
                        }
                    }
                    f.ca = cosf(best_ang), f.sa = sinf(best_ang);
                    clear = best_steep < 0.14f;  // (the ramp's own climb goes on top of the ground's: it must be gentle)
                    for (int o = 0; o < n_landforms_ && clear; ++o) {  // (and nothing standing on its ramp)
                        clear = !ramp_blocked(f, landforms_[o]);
                    }
                }
                if (clear) {
                    best = f, ok = true;
                }
            }
            if (ok && n_landforms_ < MAX_LANDFORMS) {
                landforms_[n_landforms_++] = best;
            }
        }
    }
    for (int reg = 0; reg < NREGIONS; ++reg) {  // two a region at least: a smaller one where there was no room
        int have = 0;
        for (int i = 0; i < n_landforms_; ++i) {
            have += landforms_[i].region == reg;
        }
        for (int tries = 0; tries < 400 && have < 2 && n_landforms_ < MAX_LANDFORMS; ++tries) {
            Landform f{};
            f.kind = 0, f.region = uint8_t(reg);
            const float ang = lr.range(0, TAU);
            f.ca = cosf(ang), f.sa = sinf(ang);
            f.h = lr.range(20, 26), f.r = std::max(lr.range(36, 46), (reg == SNOW ? 2.6f : 1.9f) * f.h), f.len = std::max(f.r, lr.range(40, 55));
            f.x = lr.range(-HALF_W + 110, HALF_W - 110), f.z = float(reg) * BAND + lr.range(70, BAND - 70);
            const float extent = 0.95f * std::max(f.r, f.len);
            bool clear = fabsf(f.z - river_z(reg, f.x)) > 0.5f * std::max(f.r, f.len) + 22;
            for (int s = 0; s < n_sites_ && clear; ++s) {
                clear = sq(sites_[s].p.x - f.x) + sq(sites_[s].p.z - f.z) > sq(extent + (sites_[s].kind == CAMP ? 26.f : 10.f));
            }
            for (int o = 0; o < n_landforms_ && clear; ++o) {
                const Landform &g = landforms_[o];
                clear = sq(g.x - f.x) + sq(g.z - f.z) > sq(std::max(g.r, g.len) + std::max(f.r, f.len) + 10) && !(g.kind == 1 && ramp_blocked(g, f));
            }
            if (clear) {
                landforms_[n_landforms_++] = f;
                ++have;
            }
        }
    }
    // the trails off the big landforms: one that runs over a hill or a ridge is eased round its shoulder (a few
    // relaxing passes: each inner point steps across its way to lower ground, kept in line with its neighbours)
    const int network = n_trail_;
    for (int pass = 0; pass < 8; ++pass) {
        for (int i = 1; i < network; ++i) {
            const int nx = trail_link_[i];
            if (nx < 0 || trail_link_[i - 1] != i) {
                continue;  // (the ends stay: they join places and gates)
            }
            const V3 pv = trail_[i - 1], nv = trail_[nx], here = trail_[i];
            if (landform_h(here.x, here.z) < 1.5f && pass > 0) {
                continue;
            }
            const V3 d = norm(V3{nv.x - pv.x, 0, nv.z - pv.z}), side{d.z, 0, -d.x}, mid = (pv + nv) * 0.5f;
            const int reg = region_at(here.z);
            float best = 1e9f;
            V3 pick = here;
            for (int o = -2; o <= 2; ++o) {
                const V3 q = here + side * (float(o) * 5);
                if (q.z < float(reg) * BAND + 20 || q.z > float(reg + 1) * BAND - 20 || fabsf(q.x) > HALF_W - 60) {
                    continue;
                }
                const float c = landform_h(q.x, q.z) + 0.004f * (sq(q.x - mid.x) + sq(q.z - mid.z)) + (fabsf(q.z - river_z(reg, q.x)) < 12 ? 3.f : 0.f);
                if (c < best) {
                    best = c, pick = q;
                }
            }
            trail_[i] = pick;
        }
    }
    index_trails();
    // a track up to each summit from the nearest trail (up a mesa's ramp, a hill's gentlest side)
    for (int i = 0; i < n_landforms_; ++i) {
        const Landform &f = landforms_[i];
        const V3 top{f.x, 0, f.z}, axis{f.ca, 0, f.sa};
        V3 start = top;
        if (f.kind == 1) {
            const float L = std::max(2.6f * f.len, 5.2f * f.h);
            start = top + axis * (L + 8);
            landforms_[i].track = int16_t(n_trail_);
            add_trail(start, top + axis * (0.2f * f.len), seed_ + 900 + uint32_t(i), false);
            memset(trail_graded_ + landforms_[i].track, 1, size_t(n_trail_ - landforms_[i].track));
            landforms_[i].way[0] = landforms_[i].way[1] = landforms_[i].way[2] = start, landforms_[i].way[3] = top + axis * (0.2f * f.len);
        } else {  // a hill or a peak: from its gentlest side, a track that winds up at a steady grade (as a mountain road does)
            const float R = std::max(f.r, f.len) * 1.1f + 6;
            float best = 1e9f;
            V3 dir{1, 0, 0};
            for (int a = 0; a < 12; ++a) {
                const V3 d{sinf(float(a) * TAU / 12), 0, cosf(float(a) * TAU / 12)};
                const float fx = f.x + d.x * R, fz = f.z + d.z * R;
                if (fabsf(fx) > HALF_W - 75 || fz < float(f.region) * BAND + 30 || fz > float(f.region + 1) * BAND - 30) {
                    continue;  // (its foot in its own region)
                }
                float steep = 0, prev = height_fn(fx, fz);
                for (float u = R - 8; u > 4; u -= 8) {
                    const float h = height_fn(f.x + d.x * u, f.z + d.z * u);
                    steep = std::max(steep, fabsf(h - prev) / 8);
                    prev = h;
                }
                float lv;
                steep += water(f.x + d.x * R, f.z + d.z * R, &lv) ? 1.f : 0.f;
                if (steep < best) {
                    best = steep, dir = d;
                }
            }
            start = top + dir * R;
            // the bed's height as the track will have it (the smooth land and the landform, at the middle)
            auto bed = [&](float x, float z) {
                const float b = landform_h(x, z);
                return hills(x, z, false, salt_) * (1 - 0.8f * smoothstep(2, 12, b)) + b;
            };
            const float z0 = float(f.region) * BAND + 26, z1 = float(f.region + 1) * BAND - 26;
            auto flat_dist = [](V3 a, V3 b) {
                return sqrtf(sq(a.x - b.x) + sq(a.z - b.z));
            };
            // a spiral up: round the top one way, each 10 m step inward just enough for the grade it wants
            // (about 12 degrees), so it climbs steadily with no hairpins; both ways round are laid, the better kept
            V3 *path = path_;
            int n = 0;
            V3 way_path[2][64];
            int way_n[2] = {};
            float way_cost[2] = {1e9f, 1e9f};
            for (int w = 0; w < 2; ++w) {
                const float sgn = w == 0 ? 1.f : -1.f;
                V3 *pp = way_path[w];
                int m = 0;
                pp[m++] = start;
                V3 p = start;
                float worst = 0, swept = 0;
                bool ok = true;
                while (m < 60 && flat_dist(p, top) > 12 && swept < TAU * 1.6f) {
                    const float rho = flat_dist(p, top), th = atan2f(p.x - top.x, p.z - top.z), h0 = bed(p.x, p.z);
                    float best_score = 1e9f, best_grade = 0, best_dth = 0;
                    V3 pick = p;
                    for (int k = -2; k <= 7; ++k) {  // how far in (metres) this step goes
                        const float dr = float(k), arc = sqrtf(std::max(0.f, 100 - dr * dr)), dth = sgn * arc / std::max(rho, 8.f);
                        const float r2 = rho - dr;
                        const V3 q{top.x + sinf(th + dth) * r2, 0, top.z + cosf(th + dth) * r2};
                        float lv;
                        if (fabsf(q.x) > HALF_W - 70 || q.z < z0 || q.z > z1 || water(q.x, q.z, &lv)) {
                            continue;
                        }
                        bool by_place = false;  // (round a place, not through its buildings)
                        for (int s2 = 0; s2 < n_sites_ && !by_place; ++s2) {
                            by_place = sq(sites_[s2].p.x - q.x) + sq(sites_[s2].p.z - q.z) < 11 * 11;
                        }
                        if (by_place) {
                            continue;
                        }
                        const float grade = (bed(q.x, q.z) - h0) / 10;
                        const float score = fabsf(grade - 0.21f) + (grade > 0.3f ? 4.f : 0.f) + (dr < 0 ? 0.08f : 0.f);
                        if (score < best_score) {
                            best_score = score, best_grade = grade, best_dth = dth, pick = q;
                        }
                    }
                    if (best_score >= 1e8f) {
                        ok = false;  // (walled in: water or the edge)
                        break;
                    }
                    worst = std::max(worst, best_grade), swept += fabsf(best_dth);
                    p = pick;
                    pp[m++] = p;
                }
                for (int k = 0; k < 2 && m < 62 && flat_dist(p, top) > 4; ++k) {  // the last of it: up to the top
                    const float d = flat_dist(p, top), l = std::min(10.f, d - 3);
                    p = p + norm(V3{top.x - p.x, 0, top.z - p.z}) * l;
                    pp[m++] = p;
                }
                way_n[w] = m;
                way_cost[w] = (ok ? 0.f : 10.f) + std::max(0.f, worst - 0.25f) * 20 + float(m) * 0.01f;
            }
            const int w = way_cost[1] < way_cost[0] ? 1 : 0;
            for (int k = 0; k < way_n[w]; ++k) {
                path[n++] = way_path[w][k];
            }
            const V3 p = path[n - 1];
            path[n++] = top + norm(V3{p.x - top.x, 0, p.z - top.z} + V3{1e-3f, 0, 0}) * 3.f;
            landforms_[i].track = int16_t(n_trail_);
            add_path(path, n);
            memset(trail_graded_ + landforms_[i].track, 1, size_t(n_trail_ - landforms_[i].track));
            landforms_[i].way[0] = path[0], landforms_[i].way[1] = path[n / 3], landforms_[i].way[2] = path[2 * n / 3], landforms_[i].way[3] = path[n - 1];
        }
        int near = -1;
        float nd = 1e18f;
        for (int k = 0; k < network; ++k) {
            const float d = sq(trail_[k].x - start.x) + sq(trail_[k].z - start.z);
            if (d < nd && region_at(trail_[k].z) == f.region) {
                bool clear = true;  // (the way from it must not pass through a place's buildings)
                for (int s = 0; s < n_sites_ && clear; ++s) {
                    const V3 a = trail_[k], b = start, sp = sites_[s].p;
                    const float dx = b.x - a.x, dz = b.z - a.z, t = clampf(((sp.x - a.x) * dx + (sp.z - a.z) * dz) / (dx * dx + dz * dz + 1e-6f), 0, 1);
                    clear = sq(a.x + dx * t - sp.x) + sq(a.z + dz * t - sp.z) > 22 * 22;  // (its wiggle too; nor from a place's own front)
                }
                if (clear && d < nd) {  // (and no wall on the way: none of its line steeper than ~31 degrees, a mesa's cliff)
                    const V3 a = trail_[k];
                    const float len = sqrtf(d);
                    float prev = height_fn(a.x, a.z);
                    for (float u = 4; u <= len && clear; u += 4) {
                        const float h = height_fn(a.x + (start.x - a.x) * u / len, a.z + (start.z - a.z) * u / len);
                        clear = fabsf(h - prev) < 0.6f * 4, prev = h;
                    }
                }
                if (clear) {
                    nd = d, near = k;
                }
            }
        }
        if (near < 0 || nd > 320.f * 320.f) {  // none clear: of the nearest dozen, the first whose way (round a place in it) has no wall
            auto steepest = [&](V3 a, V3 b) {
                const float len = std::max(1.f, sqrtf(sq(a.x - b.x) + sq(a.z - b.z)));
                float prev = height_fn(a.x, a.z), worst = 0;
                for (float u = 4; u <= len; u += 4) {
                    const float h = height_fn(a.x + (b.x - a.x) * u / len, a.z + (b.z - a.z) * u / len);
                    worst = std::max(worst, fabsf(h - prev) / 4), prev = h;
                }
                return worst;
            };
            int cand[12], nc = 0;
            float cd[12];
            for (int k = 0; k < network; ++k) {
                const float d = sq(trail_[k].x - start.x) + sq(trail_[k].z - start.z);
                if (region_at(trail_[k].z) != f.region || d > 320.f * 320.f) {
                    continue;
                }
                if (nc == 12 && cd[11] <= d) {
                    continue;  // (full, and nearer ones held)
                }
                int at = nc < 12 ? nc++ : 11;
                for (; at > 0 && cd[at - 1] > d; --at) {
                    cand[at] = cand[at - 1], cd[at] = cd[at - 1];
                }
                cand[at] = k, cd[at] = d;
            }
            float best_worst = 1e9f;
            V3 best_a{}, best_mid{};
            bool best_detour = false, found = false;
            for (int c = 0; c < nc && !found; ++c) {
                const V3 a = trail_[cand[c]], b = start;
                int blocking = -1;
                float bd = 22 * 22;
                V3 close = a;
                for (int s2 = 0; s2 < n_sites_; ++s2) {
                    const V3 sp = sites_[s2].p;
                    const float dx = b.x - a.x, dz = b.z - a.z, t = clampf(((sp.x - a.x) * dx + (sp.z - a.z) * dz) / (dx * dx + dz * dz + 1e-6f), 0, 1);
                    const V3 q{a.x + dx * t, 0, a.z + dz * t};
                    const float d = sq(q.x - sp.x) + sq(q.z - sp.z);
                    if (d < bd) {
                        bd = d, blocking = s2, close = q;
                    }
                }
                V3 mid = a;
                float worst;
                if (blocking >= 0) {
                    const V3 away = norm(V3{close.x - sites_[blocking].p.x, 0, close.z - sites_[blocking].p.z} + V3{1e-3f, 0, 0});
                    mid = sites_[blocking].p + away * 30.f;
                    worst = std::max(steepest(a, mid), steepest(mid, b));
                } else {
                    worst = steepest(a, b);
                }
                if (worst < best_worst) {
                    best_worst = worst, best_a = a, best_mid = mid, best_detour = blocking >= 0;
                }
                found = worst < 0.6f;
            }
            if (best_worst < 1e8f) {
                if (best_detour) {
                    add_trail(best_a, best_mid, seed_ + 960 + uint32_t(i), false);
                    add_trail(best_mid, start, seed_ + 970 + uint32_t(i), false);
                } else {
                    add_trail(best_a, start, seed_ + 950 + uint32_t(i), false);
                }
            }
        } else {
            add_trail(trail_[near], start, seed_ + 950 + uint32_t(i), false);  // (straight: as its slope was checked)
        }
    }
    index_trails();
    for (int reg = 0; reg < NREGIONS; ++reg) {  // each region's mark on the skyline: its landmark, else its tallest
        int best = -1;
        for (int i = 0; i < n_landforms_; ++i) {
            Landform &f = landforms_[i];
            if (f.region != reg) {
                continue;
            }
            if (f.landmark) {
                best = -2, f.marked = true;
                break;
            }
            best = best < 0 || f.h > landforms_[best].h ? i : best;
        }
        if (best >= 0) {
            landforms_[best].marked = true;
        }
    }
}

// A mesa's ramp runs out along its +long axis to max(2.6 len, 5.2 h), as landform_h lays it, and a truck comes up it
// from beyond: another landform within reach of that line (or of the ground past its foot) would break the way up.
uint32_t World::outer_colour(float x, float z, float h, uint32_t hash) const
{
    const int reg = region_at(z);
    const Palette &p = palette(reg);
    uint32_t c = mixhex(p.ground[0], p.ground[1], float(hash & 255) / 255 * 0.8f);
    c = mixhex(c, p.high[0], smoothstep(14, 40, h) * 0.7f);
    if (reg != DESERT) {  // the woods, as the far land raises them: darker
        const float wood = smoothstep(0.55f, 0.68f, vnoise(x / 40, z / 40, 31 + salt_));
        c = mixhex(c, reg == SNOW ? 0x3E5A4C : reg == AUTUMN ? 0x9A6A2E : 0x2F5A2A, wood * 0.75f);
    }
    if (reg == SNOW) {  // snow on the heights
        c = mixhex(c, 0xEEF2F6, smoothstep(8, 22, h) * 0.8f);
    }
    float level;
    if (water(x, z, &level) && level > h - 0.6f) {
        c = reg == SNOW ? 0xD8ECF6 : p.water;
    }
    return c;
}

bool World::ramp_blocked(const Landform &m, const Landform &o) const
{
    const float L = std::max(2.6f * m.len, 5.2f * m.h) + 30, reach = (o.kind == 1 ? 1.15f : o.kind == 2 ? 0.85f : 0.95f) * std::max(o.r, o.len) + 14;
    for (float u = 0.8f * m.len; u <= L; u += 8) {
        if (sq(m.x + m.ca * u - o.x) + sq(m.z + m.sa * u - o.z) < reach * reach) {
            return true;
        }
    }
    return false;
}

float World::landform_h(float x, float z) const
{
    float add = 0;
    for (int i = 0; i < n_landforms_; ++i) {
        const Landform &f = landforms_[i];
        const float dx = x - f.x, dz = z - f.z, far = f.kind == 1 ? std::max(2.6f * f.len, 5.2f * f.h) + 4 : std::max(f.r, f.len) * 2.4f;
        if (dx * dx + dz * dz > far * far) {
            continue;
        }
        const float u = dx * f.ca + dz * f.sa, v = -dx * f.sa + dz * f.ca;  // along and across
        if (f.kind == 0) {  // a smooth ridge or hill
            const float q = (u / f.len) * (u / f.len) + (v / f.r) * (v / f.r);
            add += f.h * expf(-1.6f * q);
        } else if (f.kind == 1) {  // a mesa: a flat top, steep sides, and a ramp up its +u end
            const float q = sqrtf((u / f.len) * (u / f.len) + (v / f.r) * (v / f.r));
            float m = smoothstep(1.f, 0.82f, q);
            const float wide = f.r * 0.5f;
            if (u > 0 && fabsf(v) < wide + 22) {
                const float L = std::max(2.6f * f.len, 5.2f * f.h);  // long enough for ~24 degrees at its steepest
                m = std::max(m, smoothstep(L, 0.36f * L, u) * smoothstep(wide + 22, wide, fabsf(v)));
            }
            add += f.h * m + (m > 0.98f ? 0.6f * vnoise(x / 9, z / 9, 37 + salt_) : 0);
            if (f.landmark) {  // (a butte at the back of the top: its outline known from across the desert)
                const float su = u + 0.55f * f.len, d2 = su * su + v * v;
                if (d2 < 17 * 17) {
                    add += 0.5f * f.h * smoothstep(17, 8.5f, sqrtf(d2));
                }
            }
        } else {  // a peak: a broad bell, a rounded top
            const float q2 = (u * u + v * v) / (f.r * f.r);
            if (q2 < 1) {
                const float t = 1 - q2;
                add += f.h * t * t + 2.f * t * vnoise(x / 14, z / 14, 47 + salt_);
            }
        }
    }
    return add;
}

V3 World::summit(int i) const
{
    const Landform &f = landforms_[std::clamp(i, 0, std::max(0, n_landforms_ - 1))];
    return {f.x, f.top, f.z};
}

const char *World::summit_name(int i) const
{
    static const char *const NAMES[NREGIONS][6] = {
        {"Bald Knob", "Lookout Ridge", "Eagle Crest", "Spruce Top", "Blue Ridge", "Raven Hill"},
        {"Harvest Hill", "Copper Knoll", "Fiddler's Hill", "Windmill Rise", "Rook Hill", "Lantern Hill"},
        {"Table Mesa", "Anvil Butte", "Red Altar", "Sunset Table", "Coyote Mesa", "The Pulpit"},
        {"Whitecap", "Frost Dome", "Cloud Shoulder", "The Snow Bell", "Icy Crown", "Old Grey"},
    };
    const Landform &f = landforms_[std::clamp(i, 0, std::max(0, n_landforms_ - 1))];
    int nth = 0;  // which of its region's
    for (int k = 0; k < i; ++k) {
        nth += landforms_[k].region == f.region;
    }
    return NAMES[f.region][(nth + (salt_ % 4)) % 6];
}

// ---- land --------------------------------------------------------------------------------------
float World::trail_distance(float x, float z, V3 *way, float *off, int *seg) const
{
    const int bx = int((x + HALF_W) / BUCKET), bz = int(z / BUCKET);
    if (bx < 0 || bx >= BX || bz < 0 || bz >= BZ) {
        return 1e9f;
    }
    float best = 1e9f;
    int bi = -1;
    const int b = bz * BX + bx;
    for (int k = bucket_first_[b]; k < bucket_first_[b + 1]; ++k) {
        const int i = bucket_items_[k], j = trail_link_[i];
        if (j < 0) {
            continue;
        }
        const float ax = trail_[i].x, az = trail_[i].z, dx = trail_[j].x - ax, dz = trail_[j].z - az;
        const float t = clampf(((x - ax) * dx + (z - az) * dz) / (dx * dx + dz * dz + 1e-6f), 0, 1);
        const float d = sq(x - ax - dx * t) + sq(z - az - dz * t);
        if (d < best) {
            best = d, bi = i;
        }
    }
    if (seg) {
        *seg = bi;
    }
    if (bi >= 0 && (way || off)) {
        const V3 a = trail_[bi], d = norm(V3{trail_[trail_link_[bi]].x - a.x, 0, trail_[trail_link_[bi]].z - a.z});
        if (way) {
            *way = d;
        }
        if (off) {
            *off = (x - a.x) * d.z - (z - a.z) * d.x;  // + to the right of the way
        }
    }
    return sqrtf(best);
}

const Tree *World::tree(int bi, int bj)
{
    const TreeSlot &s = trees_.get(bi, bj, [this](int i, int j, TreeSlot * t) {
        t->has = tree_in(i, j, &t->t);
    });
    return s.has ? &s.t : nullptr;
}

// A lookout's knoll: 8 m up (an overlook's 14 m), flat on top for 16 m round the place, a gentle climb (~13 degrees)
// out to 6 m of run a metre; eased down by a river, which keeps its banks.
float World::knoll_h(float x, float z) const
{
    const int reg = region_at(z);
    float h = 0;
    for (int k = 0; k < n_knolls_[reg]; ++k) {
        const float dx = x - knoll_x_[reg][k], dz = z - knoll_z_[reg][k], d2 = dx * dx + dz * dz, kh = knoll_h_[reg][k], r = 16 + 5.5f * kh;
        if (d2 < r * r) {
            h = std::max(h, kh * smoothstep(r, 16, sqrtf(d2)));
        }
    }
    return h > 0 ? h * smoothstep(12, 34, fabsf(z - river_z(reg, x))) : 0;
}

float World::height_fn(float x, float z) const
{
    const float big = landform_h(x, z) + knoll_h(x, z);
    const float calm = 1 - 0.8f * smoothstep(2, 12, big);  // (on a big one the small hills ease off: a climb, not a scramble)
    float h = hills(x, z, true, salt_) * calm + big;
    V3 way{0, 0, 1};
    float off = 0;
    int seg = -1;
    const float d = trail_distance(x, z, &way, &off, &seg);
    const float bench = 1 - smoothstep(2.4f, 8.5f, d);
    if (bench > 0) {  // a trail: its roughness eased, level across (its bed at its middle's height: a cut into a slope)
        // (its bed smoothed along its way, ±8 m: a short steep pitch eased into the ground either side, a long climb kept;
        // not a summit's track, graded already, whose hairpins the smoothing would reach past)
        const float cx = x - way.z * off, cz = z + way.x * off;
        const bool graded = seg >= 0 && trail_graded_[seg];
        float bed = 0;
        for (int k = graded ? 0 : -2; k <= (graded ? 0 : 2); ++k) {
            const float mx = cx + way.x * float(k) * 4, mz = cz + way.z * float(k) * 4, mbig = landform_h(mx, mz) + knoll_h(mx, mz);
            bed += (hills(mx, mz, false, salt_) * (1 - 0.8f * smoothstep(2, 12, mbig)) + mbig) * (graded ? 1.f : k == 0 ? 0.28f : (k == 1 || k == -1) ? 0.22f : 0.14f);
        }
        h = mixf(h, bed + 0.3f * vnoise(x / 4.2f, z / 4.2f, 13 + salt_), bench * 0.85f);
    }
    const Blend B = blend_at(z);
    const float desert = (B.a == DESERT ? 1 - B.k : 0) + (B.b == DESERT ? B.k : 0);
    if (desert > 0) {  // flat-topped mesas, away from trails
        h += desert * 7.5f * smoothstep(0.55f, 0.6f, vnoise(x / 52, z / 52, 35 + salt_)) * smoothstep(16, 30, d) * (1 - smoothstep(0.5f, 3, big));  // (not on a big one)
    }
    const int reg = region_at(z);
    // the river's valley: a ford where a trail crosses, deeper away from them
    const float zr = river_z(reg, x), across = (z - zr) / (7.5f + 6 * bench);  // (a trail's ford: the banks eased)
    if (fabsf(across) < 3.5f) {
        h -= (2.8f + 0.8f * smoothstep(8, 24, d)) * expf(-across * across);
    }
    // the ridges between regions, crossed at a gate; mountains at the sides and ends
    for (int k = 0; k < NREGIONS - 1; ++k) {
        const float zb = BAND * float(k + 1), dzb = (z - zb) / 16;
        if (fabsf(dzb) < 3) {
            h += 15 * expf(-dzb * dzb) * smoothstep(7, 24, fabsf(x - gate_x_[k]));
        }
    }
    const float side = fabsf(x) - (HALF_W - 50);
    if (side > 0) {
        h += side * side * 0.04f;
    }
    if (z < 18) {
        h += sq(18 - z) * 0.06f;
    } else if (z > WORLD_Z - 18) {
        h += sq(z - (WORLD_Z - 18)) * 0.06f;
    }
    return h;
}

float World::ground(float x, float z) const
{
    return hf.ground(x, z).h;
}

Ground World::terrain(float x, float z)
{
    return hf.ground(x, z);
}

float World::river_level(int reg, float x) const
{
    const float u = clampf((x + HALF_W) / 2, 0, float(RIVER_N - 2));
    const int k = int(u);
    return mixf(river_lv_[reg][k], river_lv_[reg][k + 1], u - float(k));
}

bool World::water(float x, float z, float *level) const
{
    const int reg = region_at(z);
    if (reg == DESERT || reg == SNOW) {
        return false;
    }
    const float zr = river_z(reg, x);
    if (fabsf(z - zr) > 26) {
        return false;
    }
    *level = river_level(reg, x);
    return true;
}

Mat World::material(float x, float z, float ny, float h) const
{
    const int reg = region_at(z);
    const float zr = river_z(reg, x);
    if (fabsf(z - zr) < 24 && h < river_level(reg, x) + 0.45f) {
        return BANK;
    }
    const float d = trail_distance(x, z);
    float soft = vnoise(x / 26, z / 26, 40 + salt_);
    for (int s = 0; s < n_sites_ && soft > 0.6f; ++s) {  // firm ground round camps and places
        if (sq(sites_[s].p.x - x) + sq(sites_[s].p.z - z) < 26 * 26) {
            soft = 0;
        }
    }
    // (mud lies where water stands: on the flats and in the hollows, not on a slope; a trail's puddles on less than ~12 degrees)
    if (d < 2.3f) {  // (on a big landform, a summit's track: firm)
        return soft > 0.66f && ny > 0.978f && vnoise(x / 2.5f, z / 2.5f, 45 + salt_) > 0.3f && landform_h(x, z) < 2 ? SOFT : TRAIL;
    }
    if (ny < 0.8f) {
        return STONE;
    }
    if (soft > 0.7f && ny > 0.96f) {
        return SOFT;
    }
    return GROUND;
}

uint32_t World::soil(Mat m, int reg) const
{
    const Palette &p = palette(reg);
    switch (m) {
    case SOFT:
        return p.soft[0];
    case BANK:
        return p.bank[1];
    case GROUND:
        return reg == SNOW ? 0xF4F8FC : reg == DESERT ? p.ground[1] : p.trail[1];
    default:
        return p.trail[1];
    }
}

bool World::rock_in(int i, int j, Rock *out) const
{
    const float x = (float(i) + 0.2f + 0.6f * hash2(i, j, 78u + salt_)) * CELL, z = (float(j) + 0.2f + 0.6f * hash2(i, j, 79u + salt_)) * CELL;
    const float d = trail_distance(x, z);
    const int reg = region_at(z);
    const bool field = vnoise(x / 40, z / 40, 77 + salt_) > 0.68f;
    float chance, r0, r1;
    if (field && d < 3.2f && landform_h(x, z) < 2) {
        chance = 0.42f, r0 = 0.42f, r1 = 0.75f;  // a rock garden across the trail (not on a summit's climb: its grade is the challenge)
    } else if (d > 4.5f) {
        chance = field ? 0.18f : reg == DESERT ? 0.045f : 0.025f, r0 = 0.45f, r1 = reg == DESERT ? 1.8f : 1.4f;
    } else {
        return false;
    }
    if (hash2(i, j, 77u + salt_) > chance) {
        return false;
    }
    for (int s = 0; s < n_sites_; ++s) {
        if (sq(sites_[s].p.x - x) + sq(sites_[s].p.z - z) < 14 * 14) {
            return false;
        }
    }
    for (int k = 0; k < n_landforms_; ++k) {  // (a summit's top kept clear for its cairn and a truck)
        if (sq(landforms_[k].x - x) + sq(landforms_[k].z - z) < 12 * 12) {
            return false;
        }
    }
    if (fabsf(z - river_z(reg, x)) < 12) {
        return false;
    }
    const float r = mixf(r0, r1, hash2(i, j, 80u + salt_));
    out->r = r;
    out->ry = r * (reg == DESERT ? 0.85f : 0.7f);
    out->c = {x, hf.ground(x, z).h - out->ry * 0.2f, z};
    out->seed = uint32_t(i * 7919 + j * 104729);
    out->region = uint8_t(reg);
    return true;
}

bool World::tree_in(int bi, int bj, Tree *out) const
{
    const float x = (float(bi) + 0.15f + 0.7f * hash2(bi, bj, 51u + salt_)) * CELL * 3, z = (float(bj) + 0.15f + 0.7f * hash2(bi, bj, 52u + salt_)) * CELL * 3;
    if (trail_distance(x, z) < 6.5f) {
        return false;
    }
    const Blend B = blend_at(z);
    const int reg = hash2(bi, bj, 56u + salt_) < B.k ? B.b : B.a;
    const float forest = vnoise(x / 40, z / 40, 31 + salt_);
    float chance = forest > 0.55f ? 0.72f : 0.07f;
    if (reg == DESERT) {
        chance = forest > 0.5f ? 0.2f : 0.07f;
    }
    if (hash2(bi, bj, 53u + salt_) > chance) {
        return false;
    }
    if (fabsf(z - river_z(region_at(z), x)) < 14) {
        return false;
    }
    for (int s = 0; s < n_sites_; ++s) {
        if (sq(sites_[s].p.x - x) + sq(sites_[s].p.z - z) < 13 * 13) {
            return false;
        }
    }
    const float hv = hash2(bi, bj, 54u + salt_), tone = hash2(bi, bj, 55u + salt_);
    out->base = {x, hf.ground(x, z).h - 0.1f, z};
    out->seed = uint32_t(bi * 92821 + bj * 68917);
    switch (reg) {
    case AUTUMN:
        out->kind = tone < 0.72f ? 1 : 0;
        out->h = out->kind == 1 ? 4.5f + 2.5f * hv : 4.2f + 3.2f * hv;
        out->tone = out->kind == 1 ? (tone < 0.3f ? 0xF4B634 : tone < 0.55f ? 0xEA7430 : 0xF6CE48) : 0x3A5A34;
        break;
    case DESERT:
        out->kind = tone < 0.55f ? 2 : 3;
        out->h = out->kind == 2 ? 2.4f + 2.2f * hv : 0.7f + 0.6f * hv;
        out->tone = out->kind == 2 ? 0x5E8A4A : 0x76703E;
        break;
    case SNOW:
        out->kind = 4;
        out->h = 4.0f + 3.6f * hv;
        out->tone = tone > 0.5f ? 0x2A4A3A : 0x34543E;
        break;
    default:
        out->kind = 0;
        out->h = 4.2f + 3.2f * hv;
        out->tone = tone > 0.5f ? 0x2F5C3A : 0x3E6B3A;
    }
    return true;
}

const CellInfo &World::cell(int i, int j)
{
    return cells_.get(i, j, [this](int ci, int cj, CellInfo * c) {
        const float x0 = float(ci) * CELL, z0 = float(cj) * CELL;
        const V3 p00 = hf.vertex(ci, cj), p10 = hf.vertex(ci + 1, cj), p01 = hf.vertex(ci, cj + 1), p11 = hf.vertex(ci + 1, cj + 1);
        V3 way{0, 0, 1};
        c->toff = 0;
        c->trail = trail_distance(x0 + CELL / 2, z0 + CELL / 2, &way, &c->toff);
        c->tdx = way.x, c->tdz = way.z;
        const int reg = region_at(z0 + CELL / 2);
        float level;
        c->water = water(x0 + CELL / 2, z0 + CELL / 2, &level) ? level : -1e9f;
        const float lo = std::min(std::min(p00.y, p10.y), std::min(p01.y, p11.y));
        c->wet = c->water > -1e8f && lo < c->water;
        if (reg == SNOW && fabsf(z0 - river_z(reg, x0)) < 26) {  // the frozen river
            const float ice = river_level(reg, x0) - 0.1f;
            if (lo < ice) {
                c->wet = true;
                c->water = ice;
            }
        }
        const V3 tris[2][3] = {{p00, p10, p11}, {p00, p11, p01}};
        for (int k = 0; k < 2; ++k) {
            const V3 *v = tris[k];
            const V3 ctr = (v[0] + v[1] + v[2]) * (1.f / 3);
            V3 n = norm(cross(v[2] - v[0], v[1] - v[0]));
            if (n.y < 0) {
                n = n * -1;
            }
            const Mat m = material(ctr.x, ctr.z, n.y, ctr.y);
            c->mat[k] = m;
            c->n[k] = n;
            const float hv = hash2(ci * 2 + k, cj, 61);
            const uint32_t col = ground_colour(ctr.x, ctr.z, n, ctr.y, hv, m);
            c->col[k] = col;
        }
        c->rock = rock_in(ci, cj, &c->rk);
        c->lit_for = 0;
    });
}

uint32_t World::ground_colour(float x, float z, V3 n, float y, float hv, Mat m) const
{
    const Blend B = blend_at(z);
    const V3 ctr{x, y, z};
    auto pick = [&](const uint32_t *a, const uint32_t *b) {  // a region's colour, blended
        const uint32_t ca = a[hv > 0.5f ? 0 : 1];
        return B.k <= 0 ? ca : mixhex(ca, b[hv > 0.5f ? 0 : 1], B.k);
    };
    const Palette &pa = palette(B.a), &pb = palette(B.b);
    uint32_t col;
    switch (m) {
    case TRAIL:
        col = pick(pa.trail, pb.trail);
        break;
    case SOFT:
        col = pick(pa.soft, pb.soft);
        {
            // the deepest of it (a bog to the axles) darker and wetter, puddles in it; deep snow drifts bluer
            const float deep = smoothstep(0.78f, 0.9f, softness(x, z));
            const float snow = (B.a == SNOW ? 1 - B.k : 0) + (B.b == SNOW ? B.k : 0);
            if (deep > 0) {
                col = snow > 0.5f ? mixhex(col, 0xB4C4DA, 0.45f * deep) : mixhex(col, hv > 0.72f ? 0x4A5A62 : 0x2C2219, (hv > 0.72f ? 0.55f : 0.42f) * deep);
            }
        }
        break;
    case BANK:
        col = pick(pa.bank, pb.bank);
        break;
    case STONE: {
        col = pick(pa.stone, pb.stone);
        const bool band = (int(floorf(ctr.y * 1.3f)) & 1) != 0;  // strata
        const float desert = (B.a == DESERT ? 1 - B.k : 0) + (B.b == DESERT ? B.k : 0);
        const float snow = (B.a == SNOW ? 1 - B.k : 0) + (B.b == SNOW ? B.k : 0);
        if (desert > 0 && band) {
            col = mixhex(col, B.k <= 0 ? pa.strata : mixhex(pa.strata, pb.strata, B.k), desert);
        }
        if (snow > 0 && n.y > 0.62f) {
            col = mixhex(col, 0xF2F6FA, snow);
        }
        break;
    }
    default: {
        const int g = hv > 0.66f ? 0 : hv > 0.33f ? 1 : 2;
        const float high = smoothstep(9, 15, ctr.y);
        col = high > 0.5f ? pick(pa.high, pb.high) : (B.k <= 0 ? pa.ground[g] : mixhex(pa.ground[g], pb.ground[g], B.k));
    }
    }
    return col;
}

// The far land, a 64 m block of it: corner heights (canopy over the woods, the surface over water) and cell colours.
void World::far_block(int bi, int bj) const
{
    far_done_[size_t(bj * FAR_BX + bi)] = 1;
    const int i0 = bi * FAR_B, j0 = bj * FAR_B, i1 = std::min(FAR_NX, i0 + FAR_B), j1 = std::min(FAR_NZ, j0 + FAR_B);
    for (int j = j0; j <= j1; ++j) {
        for (int i = i0; i <= i1; ++i) {
            const float x = float(i) * FAR_CELL - HALF_W, z = float(j) * FAR_CELL;
            float h = height_fn(x, z), level;
            far_raw_[(j - j0) * (FAR_B + 1) + (i - i0)] = h;

            if (water(x, z, &level) && level > h) {
                h = level;
            } else if (region_at(z) != DESERT) {  // the woods: their canopy, so a far forest stands up off the land
                h += 4.5f * smoothstep(0.55f, 0.68f, vnoise(x / 40, z / 40, 31 + salt_));
            }
            far_h_[size_t(j * (FAR_NX + 1) + i)] = int16_t(clampf(h * 10, -32000, 32000));
        }
    }
    for (int j = j0; j < j1; ++j) {
        for (int i = i0; i < i1; ++i) {
            const float x = (float(i) + 0.5f) * FAR_CELL - HALF_W, z = (float(j) + 0.5f) * FAR_CELL;
            const float *r = far_raw_ + (j - j0) * (FAR_B + 1) + (i - i0);
            const float h00 = r[0], h10 = r[1], h01 = r[FAR_B + 1], h11 = r[FAR_B + 2];
            const V3 n = norm(V3{(h00 + h01 - h10 - h11) * 0.5f, FAR_CELL, (h00 + h10 - h01 - h11) * 0.5f});
            const float y = (h00 + h10 + h01 + h11) * 0.25f;
            const int reg = region_at(z);
            uint32_t col = ground_colour(x, z, n, y, hash2(i, j, 61), material(x, z, n.y, y));
            float level;
            if (water(x, z, &level) && level > y - 0.3f) {
                col = reg == SNOW ? 0xD8ECF6 : palette(reg).water;
            } else {
                const float forest = reg == DESERT ? 0 : smoothstep(0.55f, 0.68f, vnoise(x / 40, z / 40, 31 + salt_));
                static const uint32_t CANOPY[NREGIONS] = {0x34603A, 0xD08A36, 0x5E8A4A, 0x2E4E3C};
                col = mixhex(col, CANOPY[reg], forest * 0.8f);
                col = mixhex(col, palette(reg).stone[0], 0.35f * smoothstep(0.66f, 0.74f, rockiness(x, z)));
            }
            if (fabsf(x) > HALF_W - 48 || z < 16 || z > WORLD_Z - 16) {
                col = 0;  // the world's rim: not drawn from afar (the sky's far ridges stand there)
            }
            far_col_[size_t(j * FAR_NX + i)] = col;
        }
    }
}

// ---- touching ------------------------------------------------------------------------------------
Contact World::touch(float x, float z) const
{
    const Ground g = hf.ground(x, z);
    Contact c{g.h, g.n, 0, false, false};
    const int reg = region_at(z);
    const int ci = int(floorf(x / CELL)), cj = int(floorf(z / CELL));
    const CellInfo &info = const_cast<World *>(this)->cell(ci, cj);
    c.surface = uint8_t(info.mat[0] + NMATS * reg);
    if (reg == SNOW && info.wet && info.water > c.h) {  // the frozen river: a flat, slippery top
        c.h = info.water;
        c.n = {0, 1, 0};
        c.ice = true;
        c.surface = uint8_t(ICE + NMATS * reg);
    }
    for (int j = cj - 1; j <= cj + 1; ++j) {
        for (int i = ci - 1; i <= ci + 1; ++i) {
            const CellInfo &ri = const_cast<World *>(this)->cell(i, j);
            if (!ri.rock) {
                continue;
            }
            const Rock &r = ri.rk;
            const float dx = x - r.c.x, dz = z - r.c.z, d2 = (dx * dx + dz * dz) / (r.r * r.r);
            if (d2 >= 1) {
                continue;
            }
            const float yy = r.ry * sqrtf(1 - d2), h = r.c.y + yy;
            if (h > c.h) {
                c.h = h;
                c.n = norm({dx / (r.r * r.r), yy / (r.ry * r.ry), dz / (r.r * r.r)});
                c.rock = true;
                c.surface = uint8_t(STONE + NMATS * reg);
            }
        }
    }
    return c;
}

float World::grip(uint8_t surface, bool aired) const
{
    static const float G[NMATS][NREGIONS] = {
        {0.8f, 0.78f, 0.82f, 0.5f},   // ground
        {0.92f, 0.9f, 0.8f, 0.58f},   // trail
        {0.5f, 0.5f, 0.6f, 0.42f},    // soft: mud, soft sand, deep snow
        {1.0f, 0.95f, 0.95f, 0.7f},   // stone
        {0.7f, 0.7f, 0.75f, 0.5f},    // bank
        {0.15f, 0.15f, 0.15f, 0.15f}, // ice
    };
    const int m = surface % NMATS, reg = surface / NMATS;
    float g = G[m][std::min(reg, NREGIONS - 1)] * (m == ICE ? 1.f : grip_k);
    if (aired) {
        g *= (m == SOFT || m == BANK || reg == SNOW) ? 1.18f : m == STONE ? 1.1f : 1.03f;
    }
    return g;
}

SurfaceLook World::surface_look(uint8_t surface) const
{
    const int m = surface % NMATS, reg = std::min(surface / NMATS, NREGIONS - 1);
    SurfaceLook s;
    s.soil = soil(Mat(m), reg);
    s.track = palette(reg).track;
    const bool snow = reg == SNOW, desert = reg == DESERT;
    switch (m) {
    case STONE:
        s.kind = SURF_HARD, s.track_k = 0, s.dirt = 0, s.dust = 0;
        break;
    case ICE:
        s.kind = SURF_ICE, s.track_k = 0, s.dirt = 0, s.dust = 0;
        break;
    case SOFT:
        s.kind = snow ? SURF_POWDER : desert ? SURF_SAND : SURF_MUD;
        s.track_k = snow ? 14 : 20, s.dirt = snow ? 0.0004f : 0.02f, s.dust = snow ? 0 : desert ? 0.006f : 0;
        break;
    case BANK:
        s.kind = snow ? SURF_POWDER : desert ? SURF_SAND : SURF_MUD;
        s.track_k = 13, s.dirt = 0.008f, s.dust = snow ? 0 : 0.003f;
        break;
    case TRAIL:
        s.kind = snow ? SURF_POWDER : desert ? SURF_SAND : SURF_DUST;
        s.track_k = snow ? 10 : 8, s.dirt = 0.0012f, s.dust = snow ? 0 : desert ? 0.006f : 0.003f;
        break;
    default:
        s.kind = snow ? SURF_POWDER : desert ? SURF_SAND : SURF_TURF;
        s.track_k = snow ? 12 : desert ? 9 : 6, s.dirt = 0.0004f, s.dust = desert ? 0.006f : 0;
        if (!snow && !desert) {
            s.soil = mixhex(palette(reg).ground[1], palette(reg).trail[1], 0.5f);
        }
    }
    return s;
}

float World::sink(uint8_t surface) const
{
    static const float S[NREGIONS] = {0.26f, 0.24f, 0.16f, 0.2f};  // mud, mud, soft sand, deep snow
    return surface % NMATS == SOFT ? S[surface / NMATS % NREGIONS] : 0;
}

float World::sink_at(float x, float z, uint8_t surface) const
{
    const float base = sink(surface);
    if (base <= 0) {
        return 0;
    }
    const float soft = softness(x, z);
    const float packed = soft < 0.85f && trail_distance(x, z) < 2.6f ? 0.4f : 1.f;  // (a trail's puddles packed by use; a real bog stays a bog)
    return std::min(0.6f, packed * base * (1 + 2.2f * smoothstep(0.78f, 0.92f, soft)));
}

float World::drag(uint8_t surface) const
{
    const int m = surface % NMATS;
    return m == SOFT ? 300 : m == BANK ? 140 : 0;
}

void World::land(const FxBit &b, bool wet)
{
    const float now = clock ? *clock : 0;
    if (b.kind == FX_MUD && !wet && splats) {
        splats->add({{b.p.x, b.p.y + 0.03f, b.p.z}, {0, 0, 0}, b.size * 2.6f, now, 45, b.seed, b.color, 22, false});
    }
    if (wet && (b.kind == FX_DROP || b.kind == FX_BLADE) && ripples && hash2(int(b.seed * 1000), 1, 2) < 0.35f) {
        ripples->add({b.p.x, b.p.y + 0.02f, b.p.z}, now);
    }
}

int World::nearest_camp(V3 p, int reg) const
{
    int best = -1;
    float bd = 1e18f;
    for (int s = 0; s < n_sites_; ++s) {
        if (sites_[s].kind != CAMP || (reg >= 0 && sites_[s].region != reg) || (reg < 0 && sites_[s].region >= open_regions)) {
            continue;
        }
        const float d = sq(sites_[s].p.x - p.x) + sq(sites_[s].p.z - p.z);
        if (d < bd) {
            bd = d, best = s;
        }
    }
    return best;
}

}  // namespace rb
}  // namespace games
