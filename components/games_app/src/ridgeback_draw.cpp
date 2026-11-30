// SPDX-License-Identifier: Apache-2.0
// Drawing Ridgeback's world far to near (games_terrain.h's Scene): the sky,
// the land in cells (full detail near, 4 m cells further out), water and
// ice, ruts, tracks, mud and ripples, tufts and flowers, rocks, trees, the
// places to find and the camps, the gates between regions, a beam over where
// a job leads, effects and weather, and the truck among them.
#include <string.h>

#include <algorithm>

#include "ridgeback.h"

namespace games {
namespace rb {

namespace {
enum { K_CELL, K_BIG, K_ROCK, K_TREE, K_SITE, K_GATE, K_BEACON, K_FX, K_MOTE, K_TRUCK, K_FAN, K_FLAG, K_METEOR, K_CRATE, K_STRANDED, K_SUMMIT, K_ANIMAL };
int stat_slot(int kind)  // DrawStats::us: fans count as big cells, flags, meteorites and crates as sites
{
    return kind == K_FAN ? K_BIG : kind >= K_FLAG ? K_SITE : kind;
}

constexpr uint32_t WOOD = 0x8A6A48, WOOD_DARK = 0x5E4632, ROOF_RED = 0x8A3A2A, STONE_GREY = 0x8D8A80, RUST = 0x8A4A2A, RUST_DARK = 0x5E3220,
                   ORANGE = 0xFF6A2B, CREAM = 0xF2EEE4;
float vn(float x, float z, uint32_t seed)  // value noise for the ridge lines
{
    const float x0 = floorf(x), z0 = floorf(z);
    const int ix = int(x0), iz = int(z0);
    float fx = x - x0, fz = z - z0;
    fx = fx * fx * (3 - 2 * fx);
    fz = fz * fz * (3 - 2 * fz);
    return mixf(mixf(hash2(ix, iz, seed), hash2(ix + 1, iz, seed), fx), mixf(hash2(ix, iz + 1, seed), hash2(ix + 1, iz + 1, seed), fx), fz);
}
float ridge_n(float a, uint32_t seed)
{
    return 1 - fabsf(2 * vn(a, 0.5f, seed) - 1);
}
// How high a region's ridge line stands at an azimuth: layer 0 far, 1 near.
float profile_of(int r, float az, int layer)
{
    const float a = az + 10;
    switch (r) {
    case AUTUMN:
        return layer == 0 ? 0.045f + 0.045f * vn(a * 3.0f, 0.5f, 191) + 0.012f * vn(a * 12, 0.5f, 192)
               : 0.016f + 0.035f * vn(a * 4.6f, 0.5f, 193) + 0.01f * vn(a * 15, 0.5f, 194);
    case DESERT:
        return layer == 0 ? 0.025f + 0.075f * smoothstep(0.46f, 0.5f, vn(a * 2.4f, 0.5f, 291)) + 0.006f * vn(a * 30, 0.5f, 292)
               : 0.012f + 0.05f * smoothstep(0.52f, 0.56f, vn(a * 4.2f, 0.5f, 293)) + 0.004f * vn(a * 40, 0.5f, 294);
    case SNOW:
        return layer == 0 ? 0.07f + 0.12f * ridge_n(a * 2.8f, 391) + 0.03f * ridge_n(a * 9, 392)
               : 0.03f + 0.06f * ridge_n(a * 5.5f, 393) + 0.015f * ridge_n(a * 17, 394);
    default:
        return layer == 0 ? 0.055f + 0.06f * vn(a * 3.2f, 0.5f, 91) + 0.02f * vn(a * 11, 0.5f, 92)
               : 0.02f + 0.05f * vn(a * 5.1f, 0.5f, 93) + 0.012f * vn(a * 17, 0.5f, 94);
    }
}
Blend g_sky_blend{0, 0, 0};
float sky_profile(void *, float az, int layer)
{
    const Blend &B = g_sky_blend;
    const float a = profile_of(B.a, az, layer);
    return B.k <= 0 ? a : mixf(a, profile_of(B.b, az, layer), B.k);
}

void dot_px(uint16_t *fb, float x, float y, uint16_t c, int size)
{
    const int x0 = int(x), y0 = int(y);
    for (int dy = 0; dy < size; ++dy) {
        for (int dx = 0; dx < size; ++dx) {
            const int px = x0 + dx, py = y0 + dy;
            if (px >= 0 && py >= 0 && px < W && py < H) {
                fb[py * W + px] = c;
            }
        }
    }
}

float gust(float t, float x, float z)
{
    return sinf(t * 1.7f + x * 0.35f + z * 0.21f) * 0.6f + sinf(t * 2.9f + x * 0.8f) * 0.25f;
}

// Props: lit, snowed on top in the snow, lamps on at dusk.
constexpr uint32_t PROP_LAMP = 0xFFE6A1;
class PropShader : public ModelShader {
public:
    const Light *L = nullptr;
    float snow = 0, dusk = 0;
    C3 shade(const ShadeIn &in, const Camera &cam) const override
    {
        if (in.color == PROP_LAMP) {
            return dusk > 0.3f ? C3{255, 236, 170} : L->lit(0xB8A878, in.n, in.c, cam.pos, 0.4f);
        }
        C3 c = L->lit(in.color, in.n, in.c, cam.pos, in.gloss, in.emissive);
        if (snow > 0 && in.up > 0.6f) {
            c = mixc(c, ramp3(L->intensity(in.n), 0xB9C6DE, 0xE6ECF6, 0xF6F9FF, 1.f), std::min(1.f, snow * 1.2f));
        }
        return c;
    }
};

uint32_t rock_color(void *ctx, V3 n, float *gloss)
{
    *gloss = 0.05f;
    const uint32_t base = *static_cast<const uint32_t *>(ctx);
    return n.y > 0.5f ? mixhex(base, 0xFFFFFF, 0.08f) : n.y < -0.2f ? mixhex(base, 0, 0.2f) : base;
}
// A rough stone: the hull of a jittered ring of points.
int stone(Model &m, V3 c, float rx, float ry, uint32_t seed, uint32_t col)
{
    static uint32_t colour;
    colour = col;
    V3 p[14];
    int n = 0;
    for (int k = 0; k < 6; ++k) {
        const float a = float(k) * TAU / 6 + hash2(int(seed), k, 1);
        const float j = 0.8f + 0.35f * hash2(int(seed), k, 2);
        p[n++] = c + V3{rx * j * cosf(a), (hash2(int(seed), k, 3) - 0.5f) * ry * 0.4f, rx * j * sinf(a)};
    }
    for (int k = 0; k < 4; ++k) {
        const float a = float(k) * TAU / 4 + 0.4f + hash2(int(seed), k, 4);
        p[n++] = c + V3{rx * 0.55f * cosf(a), ry * (0.8f + 0.2f * hash2(int(seed), k, 5)), rx * 0.55f * sinf(a)};
    }
    p[n++] = c + V3{0, -ry * 0.6f, 0};
    return m.hull(p, n, rock_color, &colour);
}
uint32_t roof_of(void *ctx, V3 n, float *gloss)
{
    *gloss = 0.1f;
    const uint32_t *c = static_cast<const uint32_t *>(ctx);
    return n.y > 0.2f ? c[0] : c[1];
}
// A house: walls, a pitched roof (ridge along z), a door and windows on the
// +z end and the sides.
void house(Model &m, float w, float h, float d, uint32_t wall, uint32_t roof, bool lamp)
{
    const int b = m.box({-w / 2, 0, -d / 2}, {w / 2, h, d / 2}, wall, 0.05f);
    static uint32_t rc[2];
    rc[0] = roof, rc[1] = wall;
    const float o = 0.3f;
    const V3 pts[6] = {{-w / 2 - o, h - 0.05f, -d / 2 - o}, {w / 2 + o, h - 0.05f, -d / 2 - o}, {0, h + w * 0.42f, -d / 2 - o},
        {-w / 2 - o, h - 0.05f, d / 2 + o},  {w / 2 + o, h - 0.05f, d / 2 + o},  {0, h + w * 0.42f, d / 2 + o}
    };
    m.hull(pts, 6, roof_of, rc);
    V3 q[4];
    const int front = m.face(b, 5);
    q[0] = {-0.4f, 0, d / 2}, q[1] = {0.4f, 0, d / 2}, q[2] = {0.4f, 1.9f, d / 2}, q[3] = {-0.4f, 1.9f, d / 2};
    m.decal(front, q, 4, 0x2A2420);
    for (int s = -1; s <= 1; s += 2) {
        const float x = float(s) * w * 0.3f;
        q[0] = {x - 0.3f, 1.1f, d / 2}, q[1] = {x + 0.3f, 1.1f, d / 2}, q[2] = {x + 0.3f, 1.7f, d / 2}, q[3] = {x - 0.3f, 1.7f, d / 2};
        m.decal(front, q, 4, 0x3A4A58, 0.8f);
        const int side = m.face(b, s < 0 ? 0 : 1);
        const float sx = float(s) * w / 2;
        q[0] = {sx, 1.1f, -0.4f}, q[1] = {sx, 1.1f, 0.4f}, q[2] = {sx, 1.7f, 0.4f}, q[3] = {sx, 1.7f, -0.4f};
        m.decal(side, q, 4, 0x3A4A58, 0.8f);
    }
    if (lamp) {
        q[0] = {-0.12f, 2.1f, d / 2}, q[1] = {0.12f, 2.1f, d / 2}, q[2] = {0.12f, 2.3f, d / 2}, q[3] = {-0.12f, 2.3f, d / 2};
        m.decal(front, q, 4, PROP_LAMP, 0.5f);
    }
}
void post(Model &m, V3 base, float r, float h, uint32_t col)
{
    m.box(base - V3{r, 0, r}, base + V3{r, h, r}, col, 0.1f);
}

void build_prop(Model &m, int kind)
{
    m.clear();
    switch (kind) {
    case CAMP: {  // a workshop, a fuel pump, a flag, a fire ring
        house(m, 4.4f, 2.8f, 3.6f, 0x9A7A56, ROOF_RED, true);
        const int pump = m.box({2.9f, 0, 1.4f}, {3.4f, 1.3f, 1.8f}, 0xC8382C, 0.4f, 0xE8E2D6);
        V3 q[4] = {{2.95f, 0.75f, 1.8f}, {3.35f, 0.75f, 1.8f}, {3.35f, 1.15f, 1.8f}, {2.95f, 1.15f, 1.8f}};
        m.decal(m.face(pump, 5), q, 4, 0xF2EEE4, 0.6f);
        post(m, {-3.2f, 0, 2.2f}, 0.05f, 5.2f, 0xD8D4CC);
        m.box({-3.15f, 4.4f, 2.17f}, {-2.0f, 5.1f, 2.23f}, ORANGE, 0.2f);
        for (int k = 0; k < 7; ++k) {  // stones round the fire
            const float a = float(k) * TAU / 7;
            stone(m, {1.0f + 0.7f * cosf(a), 0.08f, 4.6f + 0.7f * sinf(a)}, 0.2f, 0.16f, uint32_t(k + 3), STONE_GREY);
        }
        m.box({0.85f, 0, 4.45f}, {1.15f, 0.3f, 4.75f}, 0x3A2A1C, 0.05f);
        break;
    }
    case CAIRN:
        for (int k = 0; k < 5; ++k) {
            const float s = 1 - 0.17f * float(k);
            stone(m, {0.1f * sinf(float(k) * 2.1f), 0.25f + 0.62f * float(k) * (1 - 0.06f * float(k)), 0.1f * cosf(float(k) * 1.3f)}, 0.75f * s, 0.34f * s,
                  uint32_t(17 + k), k & 1 ? 0x8F8C84 : 0x7F7D75);
        }
        break;
    case TOWER: {  // a fire lookout on four legs
        for (int k = 0; k < 4; ++k) {
            const float x = (k & 1) ? 1.3f : -1.3f, z = (k & 2) ? 1.3f : -1.3f;
            post(m, {x, 0, z}, 0.1f, 7.0f, WOOD_DARK);
        }
        m.box({-1.5f, 7.0f, -1.5f}, {1.5f, 7.2f, 1.5f}, WOOD, 0.05f);
        const int cab = m.box({-1.2f, 7.2f, -1.2f}, {1.2f, 9.0f, 1.2f}, 0xB8A888, 0.05f);
        for (int f : {
                    0, 1, 4, 5
                }) {
            const MFace &mf = m.faces[size_t(m.face(cab, f))];
            const V3 n = mf.n, u = fabsf(n.x) > 0.5f ? V3{0, 0, 1} : V3{1, 0, 0};
            const V3 c = V3{n.x * 1.2f, 8.3f, n.z * 1.2f};
            V3 q[4] = {c - u * 0.9f - V3{0, 0.45f, 0}, c + u * 0.9f - V3{0, 0.45f, 0}, c + u * 0.9f + V3{0, 0.45f, 0}, c - u * 0.9f + V3{0, 0.45f, 0}};
            m.decal(m.face(cab, f), q, 4, 0x2C3A48, 0.9f);
        }
        const V3 roof[5] = {{-1.5f, 9.0f, -1.5f}, {1.5f, 9.0f, -1.5f}, {1.5f, 9.0f, 1.5f}, {-1.5f, 9.0f, 1.5f}, {0, 10.0f, 0}};
        static uint32_t rc[2] = {0x4A4A48, 0x4A4A48};
        m.hull(roof, 5, roof_of, rc);
        break;
    }
    case CABIN:
        house(m, 4.0f, 2.4f, 3.4f, 0x7A5638, 0x4E5A3A, false);
        m.box({1.0f, 2.4f, -1.0f}, {1.5f, 4.0f, -0.5f}, 0x6E6A62, 0.05f);  // the chimney
        break;
    case WRECK: {  // an old truck left to rust, its paint faded, a wheel gone
        const uint32_t paint = 0x6E9A90;
        const int body = m.box({-0.95f, 0.25f, -2.4f}, {0.95f, 1.05f, 2.4f}, paint, 0.15f, 0x86AEA4);
        const V3 A[4] = {{-0.9f, 1.05f, -0.5f}, {0.9f, 1.05f, -0.5f}, {0.9f, 1.05f, 1.0f}, {-0.9f, 1.05f, 1.0f}};
        const V3 B[4] = {{-0.8f, 1.85f, -0.45f}, {0.8f, 1.85f, -0.45f}, {0.8f, 1.85f, 0.5f}, {-0.8f, 1.85f, 0.5f}};
        const int cab = m.loft(A, B, 4, paint, 0.15f, paint, 0x86AEA4);
        V3 q[6];
        q[0] = {-0.7f, 1.2f, 0.98f}, q[1] = {0.7f, 1.2f, 0.98f}, q[2] = {0.62f, 1.75f, 0.55f}, q[3] = {-0.62f, 1.75f, 0.55f};
        m.decal(m.face(cab, 4), q, 4, 0x1E2226, 0.3f);
        for (int s = 0; s < 2; ++s) {  // rust blooming through the sides
            const int f = m.face(body, s);
            const float x = s == 0 ? -0.95f : 0.95f;
            for (int k = 0; k < 3; ++k) {
                const float z = -1.8f + 1.5f * float(k) + 0.3f * float(s), y = 0.3f + 0.15f * float(k & 1);
                q[0] = {x, y, z}, q[1] = {x, y, z + 0.7f}, q[2] = {x, y + 0.38f, z + 0.55f}, q[3] = {x, y + 0.45f, z + 0.1f};
                m.decal(f, q, 4, k == 1 ? RUST_DARK : RUST, 0.1f);
            }
        }
        for (int s = -1; s <= 1; s += 2) {  // three tyres, flat; one hub on a stone
            m.box({float(s) * 1.0f - 0.14f, 0.0f, 1.2f}, {float(s) * 1.0f + 0.14f, 0.55f, 1.9f}, 0x2A2826, 0.05f);
            if (s > 0) {
                m.box({float(s) * 1.0f - 0.14f, 0.0f, -1.9f}, {float(s) * 1.0f + 0.14f, 0.55f, -1.2f}, 0x2A2826, 0.05f);
            }
        }
        stone(m, {-0.9f, 0.1f, -1.5f}, 0.35f, 0.3f, 5, 0x7A766C);
        break;
    }
    case ARCH: {  // two stone legs and a span
        static uint32_t red = 0xB4563A;
        for (int s = -1; s <= 1; s += 2) {
            V3 p[8];
            for (int k = 0; k < 8; ++k) {
                const float a = float(k & 3) * TAU / 4 + 0.3f, y = (k < 4) ? 0 : 5.5f, r = k < 4 ? 1.5f : 1.1f;
                p[k] = {float(s) * 3.2f + r * cosf(a), y, r * sinf(a)};
            }
            m.hull(p, 8, rock_color, &red);
        }
        V3 p[8];
        for (int k = 0; k < 8; ++k) {
            const float x = (k & 1) ? 4.4f : -4.4f, y = (k & 2) ? 7.6f : 5.4f, z = (k & 4) ? 1.0f : -1.0f;
            p[k] = {x * ((k & 2) ? 0.9f : 1.f), y + ((k & 1) ? 0.2f : 0), z};
        }
        m.hull(p, 8, rock_color, &red);
        break;
    }
    case FALLS: {  // a ledge of rock, water pouring over it in white sheets
        static uint32_t grey = 0x76726A;
        for (int s = -1; s <= 1; s += 2) {  // two shoulders of rock either side of the cascade
            V3 p[8];
            for (int k = 0; k < 8; ++k) {
                const float x = float(s) * ((k & 1) ? 4.6f : 1.4f) * ((k & 4) ? 0.85f : 1.f), y = (k & 4) ? 4.2f + 0.6f * float(k & 1) : 0;
                p[k] = {x, y, (k & 2) ? -0.2f : -3.4f};
            }
            m.hull(p, 8, rock_color, &grey);
        }
        const int back = m.box({-1.5f, 0, -3.6f}, {1.5f, 3.9f, -1.0f}, 0x6A665E, 0.1f);
        V3 q[4];
        for (int k = 0; k < 5; ++k) {  // the cascade down the ledge's face
            const float x = -1.3f + 0.52f * float(k);
            q[0] = {x, 0.1f, -1.0f}, q[1] = {x + 0.46f, 0.1f, -1.0f}, q[2] = {x + 0.46f, 3.85f, -1.0f}, q[3] = {x, 3.85f, -1.0f};
            m.decal(m.face(back, 5), q, 4, (k & 1) ? 0xEAF6FC : 0xC4E2F2, 0.9f, 0.5f);
        }
        q[0] = {-1.5f, 3.9f, -3.6f}, q[1] = {1.5f, 3.9f, -3.6f}, q[2] = {1.5f, 3.9f, -1.0f}, q[3] = {-1.5f, 3.9f, -1.0f};
        m.decal(m.face(back, 3), q, 4, 0x6AA8C8, 0.9f);  // the stream above it
        break;
    }
    case GIANT:  // drawn as a tree (Scenery::draw_site), its roots here
        for (int k = 0; k < 5; ++k) {
            const float a = float(k) * TAU / 5 + 0.3f;
            stone(m, {1.6f * cosf(a), 0.1f, 1.6f * sinf(a)}, 0.7f, 0.35f, uint32_t(40 + k), 0x5E4632);
        }
        break;
    case SPRING:  // stones round a steaming pool (the pool and steam: the game)
        for (int k = 0; k < 9; ++k) {
            const float a = float(k) * TAU / 9;
            stone(m, {2.3f * cosf(a), 0.1f, 2.3f * sinf(a)}, 0.45f, 0.3f, uint32_t(60 + k), 0x6E6A62);
        }
        break;
    case OVERLOOK: {  // a low wall, a bench, a post with a sign
        for (int k = -2; k <= 2; ++k) {
            stone(m, {float(k) * 0.9f, 0.25f, 2.2f}, 0.5f, 0.35f, uint32_t(80 + k), 0x8A857A);
        }
        m.box({-1.0f, 0.42f, 0.6f}, {1.0f, 0.5f, 1.0f}, WOOD, 0.1f);
        post(m, {-0.85f, 0, 0.8f}, 0.06f, 0.42f, WOOD_DARK);
        post(m, {0.85f, 0, 0.8f}, 0.06f, 0.42f, WOOD_DARK);
        post(m, {2.0f, 0, 1.2f}, 0.06f, 1.6f, WOOD_DARK);
        const int sign = m.box({1.5f, 1.3f, 1.14f}, {2.5f, 1.8f, 1.2f}, 0x2E5A3A, 0.2f);
        V3 q[4] = {{1.6f, 1.4f, 1.2f}, {2.4f, 1.4f, 1.2f}, {2.4f, 1.7f, 1.2f}, {1.6f, 1.7f, 1.2f}};
        m.decal(m.face(sign, 5), q, 4, 0xE8E2D0);
        break;
    }
    default:
        break;
    }
}

void build_gate(Model &m, bool open)
{
    m.clear();
    for (int s = -1; s <= 1; s += 2) {  // stone pillars at each side of the road
        m.box({float(s) * 4.2f - 0.4f, 0, -0.4f}, {float(s) * 4.2f + 0.4f, 2.2f, 0.4f}, 0x8A857A, 0.05f, 0xA29E94);
    }
    if (open) {  // the bar raised, striped
        for (int k = 0; k < 6; ++k) {
            m.box({-3.95f, 2.2f + 0.7f * float(k), -0.08f}, {-3.79f, 2.9f + 0.7f * float(k), 0.08f}, (k & 1) ? ORANGE : CREAM, 0.3f);
        }
    } else {  // the bar down across the road, a sign hanging from it
        for (int k = 0; k < 8; ++k) {
            const float x0 = -3.8f + 0.95f * float(k);
            m.box({x0, 1.45f, -0.08f}, {x0 + 0.95f, 1.65f, 0.08f}, (k & 1) ? 0xD03528 : CREAM, 0.3f);
        }
        const int sign = m.box({-0.7f, 0.8f, -0.1f}, {0.7f, 1.4f, -0.04f}, 0xD03528, 0.2f);
        V3 q[4] = {{-0.55f, 1.0f, -0.1f}, {0.55f, 1.0f, -0.1f}, {0.55f, 1.2f, -0.1f}, {-0.55f, 1.2f, -0.1f}};
        m.decal(m.face(sign, 4), q, 4, 0xF4F0E8);
    }
}
}  // namespace

// ---- small solids drawn on the fly (trees) -------------------------------------------------------
void Scenery::f3(std::initializer_list<V3> pts, V3 inside, uint32_t col)
{
    if (nf3_ >= MAX_F3) {
        return;
    }
    F3 &f = f3_[nf3_++];
    f.n = 0;
    V3 c{0, 0, 0}, n{0, 0, 0};
    for (const V3 &p : pts) {
        f.v[f.n++] = p;
        c = c + p;
    }
    f.c = c * (1.f / float(f.n));
    for (int i = 0; i < f.n; ++i) {
        const V3 &a = f.v[i], &b = f.v[(i + 1) % f.n];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    f.nrm = norm(n);
    if (dot(f.nrm, f.c - inside) < 0) {
        f.nrm = f.nrm * -1;
    }
    f.col = col;
}

void Scenery::solid(uint16_t *fb, const Camera &cam, const Light &l, float gloss, float glow, float dist)
{
    int n = 0;
    for (int i = 0; i < nf3_; ++i) {  // only the faces turned to the camera
        const V3 to = cam.pos - f3_[i].c;
        if (dot(f3_[i].nrm, to) > 0) {
            f3_[i].d = dot(to, to);
            f3_[n++] = f3_[i];
        }
    }
    for (int i = 1; i < n; ++i) {  // far first (insertion: a few dozen faces)
        const F3 f = f3_[i];
        int j = i - 1;
        while (j >= 0 && f3_[j].d < f.d) {
            f3_[j + 1] = f3_[j];
            --j;
        }
        f3_[j + 1] = f;
    }
    if (n > 0) {
        const float d = dist >= 0 ? dist : sqrtf(f3_[0].d);
        const int fog = int(l.fog(d) * 32 + 0.5f);
        const uint16_t haze = to565(c3(l.haze));
        for (int i = 0; i < n; ++i) {
            const F3 &f = f3_[i];
            const uint16_t c = to565(l.lit(f.col, f.nrm, f.c, cam.pos, gloss, glow));  // (the headlamps on rocks, trunks and walls too)
            cam.poly_world(fb, f.v, f.n, fog > 0 ? mix565(c, haze, fog) : c);
        }
    }
    nf3_ = 0;
}

void Scenery::prism(V3 base, float r, float h, int n, uint32_t col, float r_top, V3 lean)
{
    const V3 mid = base + V3{0, h / 2, 0};
    V3 lo[8], hi[8];
    n = std::min(n, 8);
    const float rt = r_top < 0 ? r : r_top;
    for (int k = 0; k < n; ++k) {
        const float a = float(k) * TAU / float(n);
        lo[k] = base + V3{r * cosf(a), 0, r * sinf(a)};
        hi[k] = base + lean + V3{rt * cosf(a), h, rt * sinf(a)};
    }
    for (int k = 0; k < n; ++k) {
        const int j = (k + 1) % n;
        f3({lo[k], lo[j], hi[j], hi[k]}, mid, col);
    }
}

void Scenery::ball(V3 c, float rx, float ry, uint32_t col, uint32_t seed, bool coarse)
{
    if (coarse) {  // far: a jittered octahedron
        static const V3 OV[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        static const uint8_t OF[8][3] = {{0, 2, 4}, {4, 2, 1}, {1, 2, 5}, {5, 2, 0}, {0, 4, 3}, {4, 1, 3}, {1, 5, 3}, {5, 0, 3}};
        V3 v[6];
        for (int k = 0; k < 6; ++k) {
            const float j = 0.9f + 0.2f * hash2(int(seed), k, 16);
            v[k] = c + V3{OV[k].x * rx * j, OV[k].y * ry * j, OV[k].z * rx * j};
        }
        for (int k = 0; k < 8; ++k) {
            const int first = nf3_;
            f3({v[OF[k][0]], v[OF[k][1]], v[OF[k][2]]}, c, col);
            if (first < nf3_) {
                F3 &f = f3_[first];
                f.col = mixhex(col, f.nrm.y > 0.3f ? 0xFFF0B0 : 0x000000, f.nrm.y > 0.3f ? 0.14f : 0.06f);
            }
        }
        return;
    }
    static const float P = 1.618034f;
    static const V3 IV[12] = {{-1, P, 0}, {1, P, 0}, {-1, -P, 0}, {1, -P, 0}, {0, -1, P}, {0, 1, P}, {0, -1, -P}, {0, 1, -P}, {P, 0, -1}, {P, 0, 1}, {-P, 0, -1}, {-P, 0, 1}};
    static const uint8_t FI[20][3] = {{0, 11, 5}, {0, 5, 1},  {0, 1, 7},  {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
        {3, 9, 4},  {3, 4, 2},  {3, 2, 6},  {3, 6, 8},  {3, 8, 9},   {4, 9, 5}, {2, 4, 11}, {6, 2, 10},  {8, 6, 7},  {9, 8, 1}
    };
    V3 v[12];
    for (int k = 0; k < 12; ++k) {
        const V3 u = norm(IV[k]);
        const float j = 0.84f + 0.3f * hash2(int(seed), k, 16);
        v[k] = c + V3{u.x * rx * j, u.y * ry * j, u.z * rx * j};
    }
    for (int k = 0; k < 20; ++k) {
        const int first = nf3_;
        f3({v[FI[k][0]], v[FI[k][1]], v[FI[k][2]]}, c, col);
        if (first < nf3_) {
            F3 &f = f3_[first];
            f.col = mixhex(col, f.nrm.y > 0.3f ? 0xFFF0B0 : 0x000000, f.nrm.y > 0.3f ? 0.14f : 0.08f * hash2(int(seed), k, 17));
        }
    }
}

void Scenery::blob(V3 c, float rx, float ry, uint32_t col, uint32_t seed, V3 sway)
{
    V3 ring[8];
    for (int k = 0; k < 8; ++k) {
        const float a = float(k) * TAU / 8 + hash2(int(seed), 1, 3);
        const float j = 0.85f + 0.3f * hash2(int(seed), k, 4);
        ring[k] = c + V3{rx * j * cosf(a), ry * 0.15f * (hash2(int(seed), k, 5) - 0.5f), rx * j * sinf(a)} + sway * 0.6f;
    }
    const V3 top = c + V3{0, ry, 0} + sway, bot = c - V3{0, ry * 0.7f, 0};
    for (int k = 0; k < 8; ++k) {
        const int j = (k + 1) % 8;
        f3({ring[k], ring[j], top}, c, (k & 1) ? col : mixhex(col, 0xFFFFFF, 0.08f));
        f3({ring[j], ring[k], bot}, c, mixhex(col, 0, 0.15f));
    }
}

// ---- building ----------------------------------------------------------------------------------
float Scenery::ridge_profile(void *ctx, float az, int layer)
{
    const Scenery &s = *static_cast<const Scenery *>(ctx);
    float u = (az + PI) * (float(RIDGE_N) / TAU);
    u = u - floorf(u / float(RIDGE_N)) * float(RIDGE_N);
    const int i = std::min(int(u), RIDGE_N - 1);
    return mixf(s.ridge_[layer][i], s.ridge_[layer][i + 1], u - float(i));
}

void Scenery::build(World &world)
{
    sky_at_ = {1e9f, 0, 1e9f}, sky_next_ = -1, sky_have_ = false, ridge_dirty_ = true;  // (a new land: its own skyline)
    rock_blocks_.forget();
    ridge_a_ = ridge_b_ = ridge_k_ = -1;
    sky_.set_profile(ridge_profile, this);
    sky_.set_cover(cover_);
    sky_.make_clouds(world.seed() + 99, 7);
    for (int k = 0; k < NKINDS; ++k) {
        build_prop(props_[k], k);
    }
    build_gate(gate_open_, true);
    build_gate(gate_shut_, false);
    {
        // an old work truck stuck in the mud (a recovery job): faded yellow, its wheels sunk
        Model &m = stranded_;
        m.clear();
        const uint32_t paint = 0xC89A3C;
        m.box({-0.95f, 0.5f, -2.3f}, {0.95f, 1.15f, 2.3f}, paint, 0.2f, 0xD8B25A);
        const V3 A[4] = {{-0.9f, 1.15f, -0.2f}, {0.9f, 1.15f, -0.2f}, {0.9f, 1.15f, 1.2f}, {-0.9f, 1.15f, 1.2f}};
        const V3 B[4] = {{-0.8f, 1.95f, -0.15f}, {0.8f, 1.95f, -0.15f}, {0.8f, 1.95f, 0.75f}, {-0.8f, 1.95f, 0.75f}};
        const int cab = m.loft(A, B, 4, paint, 0.2f, paint, 0xD8B25A);
        V3 q[4] = {{-0.7f, 1.3f, 1.18f}, {0.7f, 1.3f, 1.18f}, {0.62f, 1.85f, 0.78f}, {-0.62f, 1.85f, 0.78f}};
        m.decal(m.face(cab, 4), q, 4, 0x1E2226, 0.3f);
        for (int k = 0; k < 4; ++k) {  // its wheels
            const float x = (k & 1) ? 0.98f : -0.98f, z = (k & 2) ? 1.45f : -1.45f;
            m.box({x - 0.17f, 0.05f, z - 0.42f}, {x + 0.17f, 0.9f, z + 0.42f}, 0x2A2C2E, 0.3f);
        }
        m.box({-0.85f, 0.95f, 2.3f}, {0.85f, 1.1f, 2.4f}, 0x6E6A62, 0.4f);  // a bumper to hook on
    }
    {
        // a cabin put back in use: fresh boards, a mended roof, a lamp, fuel drums and a pennant
        Model &m = cabin_open_;
        m.clear();
        house(m, 4.0f, 2.4f, 3.4f, 0x94683E, 0x3E6A4A, true);
        m.box({1.0f, 2.4f, -1.0f}, {1.5f, 4.0f, -0.5f}, 0x7A746A, 0.05f);  // the chimney
        m.box({2.4f, 0, 0.6f}, {3.0f, 0.9f, 1.2f}, 0xB8402E, 0.3f);         // fuel drums
        m.box({2.5f, 0, 1.35f}, {3.1f, 0.9f, 1.95f}, 0x3C6E8C, 0.3f);
        post(m, {-2.6f, 0, 1.6f}, 0.05f, 3.4f, WOOD_DARK);
        m.box({-2.55f, 2.85f, 1.57f}, {-1.75f, 3.35f, 1.63f}, 0xF0A030, 0.2f);
    }
    {
        // a trailhead: a board on two posts, an orange arrow on it, a flag above
        Model &m = trailhead_;
        m.clear();
        post(m, {-0.7f, 0, 0}, 0.07f, 2.1f, WOOD_DARK);
        post(m, {0.7f, 0, 0}, 0.07f, 2.6f, WOOD_DARK);
        const int board = m.box({-0.85f, 1.15f, -0.05f}, {0.85f, 1.95f, 0.05f}, 0x8A6A48, 0.1f);
        for (int f : {
                    4, 5
                }) {
            const float z = f == 4 ? -0.05f : 0.05f;
            V3 q[4] = {{-0.6f, 1.45f, z}, {0.3f, 1.45f, z}, {0.3f, 1.65f, z}, {-0.6f, 1.65f, z}};
            m.decal(m.face(board, f), q, 4, ORANGE, 0.3f);
            V3 tip[3] = {{0.3f, 1.3f, z}, {0.65f, 1.55f, z}, {0.3f, 1.8f, z}};
            m.decal(m.face(board, f), tip, 3, ORANGE, 0.3f);
        }
        m.box({0.74f, 2.05f, -0.02f}, {1.35f, 2.5f, 0.02f}, ORANGE, 0.2f);
    }
}

// A meteorite: a dark, glassy stone half in the ground, glowing violet-blue,
// sparks rising off it; it rises as the winch pulls it out.
void Scenery::draw_meteor(uint16_t *fb, const Camera &cam, World &w, const View &v, int i, float dist)
{
    const Meteorite &m = v.meteors[i];
    const float r = 0.35f + 0.22f * m.size;
    const V3 c{m.p.x, w.hf.ground(m.p.x, m.p.z).h - r * (0.45f - 0.5f * m.pull), m.p.z};
    const float pulse = 0.7f + 0.3f * sinf(v.time * 3 + float(i));
    cam.glow_at(fb, c + V3{0, r * 0.4f, 0}, r * (2.2f + v.dusk), rgb(int(70 * pulse), int(60 * pulse), int(150 * pulse)), 0.25f, 30);
    ball(c, r, r * 0.8f, 0x2A2440, uint32_t(i * 977 + 13), dist > 8);
    for (int k = 0; k < nf3_; ++k) {  // its cracks glow
        if (hash2(i, k, 5) > 0.6f) {
            f3_[k].col = 0x9A8CFF;
        }
    }
    solid(fb, cam, v.light, 0.6f, 0.3f, dist);
    for (int k = 0; k < 4; ++k) {  // sparks rising off it
        const float t = fmodf(v.time * 0.7f + float(k) * 0.25f, 1.f), a = float(k) * 2.3f + float(i);
        const V3 sp = c + V3{0.3f * cosf(a) * (1 - t), r + t * 1.6f, 0.3f * sinf(a) * (1 - t)};
        P2 s;
        if (cam.screen(sp, &s)) {
            dot_px(fb, s.x, s.y, mix565(rgb(200, 190, 255), rgb(120, 100, 220), int(t * 32)), 1);
        }
    }
}

// A crate someone left: weathered planks, a rope round it, now and then a glint.
void Scenery::draw_crate(uint16_t *fb, const Camera &cam, World &w, const View &v, int i, float dist)
{
    const V3 c = w.crate(i);
    const V3 base{c.x, w.hf.ground(c.x, c.z).h - 0.05f, c.z};
    prism(base, 0.55f, 0.8f, 4, 0xC8985A, 0.4f);
    solid(fb, cam, v.light, 0, 0, dist);
    prism(base + V3{0, 0.34f, 0}, 0.57f, 0.13f, 4, 0xF07A2A);  // an orange strap round it: easy to spot
    solid(fb, cam, v.light, 0, 0.2f, dist);
    if (v.dusk > 0.3f) {
        cam.glow_at(fb, base + V3{0, 0.5f, 0}, 0.6f, rgb(150, 90, 30), 0.3f, 12);
    }
    const float t = fmodf(v.time * 0.6f + float(i) * 0.37f, 1.f);
    if (t < 0.12f) {  // a glint off a buckle
        P2 s;
        if (cam.screen(base + V3{0.25f, 0.8f, 0.25f}, &s)) {
            const int k = int(32 * (1 - fabsf(t - 0.06f) / 0.06f));
            const uint16_t g = mix565(rgb(200, 180, 120), rgb(255, 255, 240), std::clamp(k, 0, 32));
            line(fb, s.x - 3, s.y, s.x + 3, s.y, g);
            line(fb, s.x, s.y - 3, s.x, s.y + 3, g);
        }
    }
}

// A trail's flag: a post with a pennant (the next one bright, with a glow); flag 0, the trailhead's sign.
void Scenery::draw_flag(uint16_t *fb, const Camera &cam, World &w, const View &v, int trail, int flag, float dist)
{
    const Challenge &ch = w.challenge(trail);
    const V3 base{ch.flag[flag].x, w.hf.ground(ch.flag[flag].x, ch.flag[flag].z).h, ch.flag[flag].z};
    const bool done = v.trails_done >> trail & 1, next = v.trail == trail && flag == v.trail_next;
    if (flag == 0) {
        const V3 to = ch.flag[1] - ch.flag[0];
        const float yaw = atan2f(to.x, to.z) + PI / 2;  // the board faces along the way in
        const Xf xf{base, {cosf(yaw), 0, -sinf(yaw)}, {0, 1, 0}, {sinf(yaw), 0, cosf(yaw)}};
        PropShader sh;
        sh.L = &v.light;
        sh.snow = ch.region == SNOW ? 1.f : 0;
        frame_.clear();
        ModelDrawOpts o;
        o.outline = 0;
        draw_model(fb, cam, v.light, trailhead_, xf, frame_, sh, o, nullptr, nullptr, nullptr);
        if (!done && v.trail != trail && dist < 60) {
            cam.glow_at(fb, base + V3{0, 2.3f, 0}, 0.5f, rgb(160, 90, 30), 0.3f, 14);
        }
        return;
    }
    const float wave = sinf(v.time * 5 + float(flag)) * 0.08f;
    const uint32_t col = next ? (int(v.time * 3) & 1 ? 0xFFB050 : 0xFF6A2B) : flag == ch.n - 1 ? 0x58C060 : 0xE0602A;
    prism(base, 0.045f, 2.2f, 4, 0xD8D0C0);
    solid(fb, cam, v.light, 0, 0, dist);
    const V3 top = base + V3{0, 2.2f, 0}, side = norm(cross(V3{0, 1, 0}, cam.fwd));
    const V3 tri[3] = {top, top + side * 0.7f + V3{0, -0.22f + wave, 0}, top + V3{0, -0.5f, 0}};
    cam.poly_world(fb, tri, 3, v.light.px(col, norm(cam.pos - top), top, cam.pos, 0, next ? 0.6f : 0.2f));
    if (next) {
        cam.glow_at(fb, top + V3{0, -0.2f, 0}, 0.6f, rgb(200, 110, 40), 0.3f, 18);
    }
}

// A summit: a cairn of three stones and a pole with a pennant (blue till reached, then green).
void Scenery::draw_summit(uint16_t *fb, const Camera &cam, World &w, const View &v, int i, float dist)
{
    const V3 b = w.summit(i);
    const uint32_t stone = w.landform(i).region == DESERT ? 0xB06A48 : 0x8C887E;
    ball(b + V3{0, 0.25f, 0}, 0.95f, 0.55f, stone, uint32_t(i * 31 + 1), true);
    ball(b + V3{0.1f, 0.85f, 0.05f}, 0.62f, 0.42f, mixhex(stone, 0xFFFFFF, 0.08f), uint32_t(i * 31 + 2), true);
    ball(b + V3{-0.05f, 1.3f, 0}, 0.38f, 0.3f, stone, uint32_t(i * 31 + 3), true);
    prism(b + V3{0, 1.4f, 0}, 0.05f, 3.4f, 4, 0xD8D0C0);
    solid(fb, cam, v.light, 0, 0, dist);
    const float wave = sinf(v.time * 4 + float(i)) * 0.1f;
    const V3 top = b + V3{0, 4.8f, 0}, side = norm(cross(V3{0, 1, 0}, cam.fwd));
    const V3 tri[3] = {top, top + side * 1.1f + V3{0, -0.3f + wave, 0}, top + V3{0, -0.75f, 0}};
    const uint32_t col = (v.summits_done >> i & 1) ? 0x58C060 : 0x4A8CFF;
    cam.poly_world(fb, tri, 3, v.light.px(col, norm(cam.pos - top), top, cam.pos, 0, 0.3f));
}

// An animal: a box of a body, a head, legs that swing as it runs (lines), ears, a tail, antlers or horns.
void Scenery::draw_animal(uint16_t *fb, const Camera &cam, const View &v, const Animal &a, float dist)
{
    struct Shape {
        float len, tall, wide, hip, head;  // body half sizes, the body's middle above the ground, the head's half size
        uint32_t col, belly;
        uint8_t ears, tail, horns;  // 0 none; ears: 1 short, 2 long; tail: 1 short, 2 bushy; horns: 1 antlers, 2 curled
    };
    static const Shape SHAPES[NSPECIES] = {
        {0.62f, 0.26f, 0.19f, 0.98f, 0.15f, 0x8C5A34, 0xD8C0A0, 1, 1, 1},   // deer
        {0.34f, 0.12f, 0.10f, 0.36f, 0.10f, 0xD2692A, 0xF2E8DC, 1, 2, 0},   // fox
        {0.48f, 0.24f, 0.21f, 0.48f, 0.15f, 0x4C3C32, 0x5E4A3E, 1, 1, 0},   // boar
        {0.19f, 0.11f, 0.09f, 0.19f, 0.08f, 0x9C8A6C, 0xE6DCCC, 2, 1, 0},   // jackrabbit
        {0.44f, 0.15f, 0.12f, 0.50f, 0.11f, 0xA48A68, 0xE0D4C0, 1, 2, 0},   // coyote
        {0.48f, 0.24f, 0.19f, 0.76f, 0.13f, 0xEAE6DC, 0xF6F4EE, 1, 1, 2},   // mountain goat
        {0.17f, 0.10f, 0.08f, 0.16f, 0.07f, 0xF2F4F6, 0xFFFFFF, 2, 1, 0},   // snow hare
    };
    const Shape &sh = SHAPES[a.kind % NSPECIES];
    const V3 f{sinf(a.yaw), 0, cosf(a.yaw)}, r{f.z, 0, -f.x}, up{0, 1, 0};
    const float hop = (a.kind == JACKRABBIT || a.kind == HARE) && a.speed > 1 ? fabsf(sinf(a.phase)) * 0.25f : 0;
    const V3 c = a.p + up * (sh.hip + hop);
    auto box = [&](V3 m, float hl, float hh, float hw, uint32_t col) {
        V3 p[8];
        for (int k = 0; k < 8; ++k) {
            p[k] = m + f * ((k & 1) ? hl : -hl) + up * ((k & 2) ? hh : -hh) + r * ((k & 4) ? hw : -hw);
        }
        f3({p[0], p[1], p[3], p[2]}, m, col), f3({p[4], p[6], p[7], p[5]}, m, col);  // the sides
        f3({p[2], p[3], p[7], p[6]}, m, col), f3({p[0], p[4], p[5], p[1]}, m, col);  // top, bottom
        f3({p[1], p[5], p[7], p[3]}, m, col), f3({p[0], p[2], p[6], p[4]}, m, col);  // front, back
    };
    box(c, sh.len, sh.tall, sh.wide, sh.col);
    const V3 neck = c + f * (sh.len + sh.head * 0.6f) + up * (sh.tall * (a.kind == BOAR ? 0.1f : 0.9f) - (a.speed < 0.2f && a.kind != BOAR ? 0.35f * sh.tall : 0));
    box(neck, sh.head * 1.2f, sh.head, sh.head * 0.85f, sh.col);
    solid(fb, cam, v.light, 0, 0, dist);
    const uint16_t dark = v.light.px(mixhex(sh.col, 0x201810, 0.5f), up, c, cam.pos);
    const float swing = a.speed > 0.2f ? sinf(a.phase) * std::min(0.5f, a.speed * 0.08f) : 0;
    for (int k = 0; k < 4; ++k) {  // legs: front pair and back pair swing opposite
        const float along = (k < 2 ? 0.8f : -0.8f) * sh.len, side = (k & 1 ? 0.7f : -0.7f) * sh.wide;
        const float sw = (k < 2 ? swing : -swing) * ((k & 1) ? 1.f : -1.f);
        const V3 top = c + f * along + r * side - up * sh.tall;
        cam.edge_world(fb, top, a.p + up * hop + f * (along + sw * sh.hip) + r * side, dark);
    }
    const V3 head_top = neck + up * sh.head;
    if (sh.ears) {
        const float el = sh.ears == 2 ? sh.head * 2.6f : sh.head * 0.9f;
        cam.edge_world(fb, head_top + r * sh.head * 0.5f, head_top + r * sh.head * 0.7f + up * el - f * el * 0.3f, dark);
        cam.edge_world(fb, head_top - r * sh.head * 0.5f, head_top - r * sh.head * 0.7f + up * el - f * el * 0.3f, dark);
    }
    if (sh.horns == 1 && (a.p.x > 0) == (a.p.z > 0)) {  // (some of the deer: a stag's antlers)
        for (int s = -1; s <= 1; s += 2) {
            const V3 b = head_top + r * (sh.head * 0.4f * float(s)), t = b + up * 0.45f + r * (0.18f * float(s)) - f * 0.1f;
            cam.edge_world(fb, b, t, dark);
            cam.edge_world(fb, b + (t - b) * 0.5f, b + (t - b) * 0.5f + f * 0.16f + up * 0.08f, dark);
        }
    } else if (sh.horns == 2) {
        for (int s = -1; s <= 1; s += 2) {
            cam.edge_world(fb, head_top + r * (sh.head * 0.4f * float(s)), head_top + r * (sh.head * 0.5f * float(s)) + up * 0.12f - f * 0.22f, dark);
        }
    }
    const V3 rump = c - f * sh.len + up * sh.tall * 0.5f;
    const uint16_t tail = v.light.px(sh.tail == 2 ? mixhex(sh.col, 0xFFFFFF, 0.15f) : sh.belly, up, c, cam.pos);
    cam.edge_world(fb, rump, rump - f * (sh.tail == 2 ? sh.len * 1.1f : sh.len * 0.25f) - up * (sh.tail == 2 ? sh.tall * 0.8f : 0), tail);
    if (sh.tail == 2) {
        cam.edge_world(fb, rump + up * 0.03f, rump - f * sh.len * 1.05f - up * sh.tall * 0.7f + up * 0.03f, tail);
    }
}

// ---- the land ------------------------------------------------------------------------------------
const uint16_t *Scenery::lit_cell(World &w, const View &v, const Camera &cam, int i, int j)
{
    const CellInfo &c = w.cell(i, j);
    if (c.lit_for != light_v_) {  // lit again only when the light has changed
        const Light &l = v.light;
        const int reg = region_at((float(j) + 0.5f) * CELL);
        const float gloss = reg == SNOW ? 0.12f : 0, wet_ground = reg == SNOW ? 0 : v.weather.rain * 0.25f;
        const V3 p00 = w.hf.vertex(i, j), p11 = w.hf.vertex(i + 1, j + 1);
        const V3 mids[2] = {(p00 + w.hf.vertex(i + 1, j) + p11) * (1.f / 3), (p00 + p11 + w.hf.vertex(i, j + 1)) * (1.f / 3)};
        for (int k = 0; k < 2; ++k) {
            const uint32_t col = wet_ground > 0 ? mixhex(c.col[k], 0x2A2420, wet_ground) : c.col[k];
            c.lit[k] = to565(l.lit(col, c.n[k], mids[k], cam.pos, gloss + wet_ground * 0.5f));
        }
        c.lit_for = light_v_;
    }
    return c.lit;
}

void Scenery::draw_cell(uint16_t *fb, const Camera &cam, World &w, const View &v, int i, int j, float dist)
{
    const Light &l = v.light;
    const CellInfo &c = w.cell(i, j);
    const V3 p00 = w.hf.vertex(i, j), p10 = w.hf.vertex(i + 1, j), p01 = w.hf.vertex(i, j + 1), p11 = w.hf.vertex(i + 1, j + 1);
    const V3 tris[2][3] = {{p00, p10, p11}, {p00, p11, p01}};
    const float x0 = float(i) * CELL, z0 = float(j) * CELL;
    const int reg = region_at(z0 + CELL / 2);
    lit_cell(w, v, cam, i, j);
    const uint16_t haze = to565(c3(l.haze));
    const int fog = int(l.fog(dist) * 32 + 0.5f);
    auto tri = [&](int k) {  // (the truck's lamps on it, then the haze)
        const uint16_t lc = l.lamp_k > 0 ? l.lamp565(c.lit[k], (tris[k][0] + tris[k][1] + tris[k][2]) * (1.f / 3)) : c.lit[k];
        cam.poly_world(fb, tris[k], 3, fog > 0 ? mix565(lc, haze, fog) : lc);
    };
    if (!c.wet) {
        tri(0);
        tri(1);
    } else {
        const float wl = c.water;
        for (int pass = 0; pass < 2; ++pass) {
            for (int k = 0; k < 2; ++k) {
                const float cy = (tris[k][0].y + tris[k][1].y + tris[k][2].y) * (1.f / 3);
                if ((pass == 0) == (cy < wl)) {
                    tri(k);
                }
            }
            if (pass == 1) {
                break;
            }
            if (reg != SNOW) {  // water over what is under it, glints running downstream
                V3 q[4] = {{x0, wl, z0}, {x0 + CELL, wl, z0}, {x0 + CELL, wl, z0 + CELL}, {x0, wl, z0 + CELL}};
                for (V3 &p : q) {
                    p.y += 0.035f * sinf(v.time * 1.6f + p.x * 0.9f + p.z * 0.5f);
                }
                const C3 wc = l.lit(palette(reg).water, {0, 1, 0}, q[0], cam.pos, 1.2f);
                cam.tint_world(fb, q, 4, to565(mixc(wc, c3(l.haze), l.fog(dist) * 0.7f)), 21);
                const float u = fmodf(hash2(i, j, 71) + v.time * 0.35f, 1.f);
                if (sinf(v.time * 2.3f + hash2(i, j, 76) * 20) > 0.2f) {
                    const V3 gp{x0 + CELL * u, wl + 0.03f, z0 + CELL * hash2(i, j, 72)};
                    cam.edge_world(fb, gp, gp + V3{0.22f, 0, 0}, to565(mixc(c3(0xF4FAFF), c3(l.haze), l.fog(dist))));
                }
            } else {  // ice: pale, cracked
                const V3 q[4] = {{x0, wl, z0}, {x0 + CELL, wl, z0}, {x0 + CELL, wl, z0 + CELL}, {x0, wl, z0 + CELL}};
                cam.tint_world(fb, q, 4, l.px(palette(SNOW).water, {0, 1, 0}, q[0], cam.pos, 0.8f), 27);
                if (hash2(i, j, 73) > 0.55f) {
                    const V3 a{x0 + CELL * hash2(i, j, 74), wl + 0.01f, z0 + CELL * hash2(i, j, 75)};
                    const uint16_t cc = to565(mixc(c3(0xFFFFFF), c3(l.haze), l.fog(dist)));
                    cam.edge_world(fb, a, a + V3{0.7f, 0, 0.4f}, cc);
                    cam.edge_world(fb, a, a + V3{-0.3f, 0, 0.6f}, cc);
                }
            }
        }
    }
    // ruts worn into the trail
    if (c.trail < 2.6f && !c.wet && dist < 24) {
        const V3 way{c.tdx, 0, c.tdz}, across{c.tdz, 0, -c.tdx};
        const V3 mid{x0 + CELL / 2, 0, z0 + CELL / 2};
        const uint16_t tc = to565(c3(palette(reg).track));
        for (int s = -1; s <= 1; s += 2) {
            const V3 o = mid + across * (float(s) * 0.97f - c.toff);  // on the rut's line, level with the centre
            V3 r4[4];
            const V3 a = o - way * 1.05f, b = o + way * 1.05f;
            const V3 h = across * 0.17f;
            const V3 corners[4] = {a - h, a + h, b + h, b - h};
            bool inside = true;
            for (int k = 0; k < 4; ++k) {
                const V3 q = corners[k];
                inside = inside && q.x > x0 - 0.6f && q.x < x0 + CELL + 0.6f && q.z > z0 - 0.6f && q.z < z0 + CELL + 0.6f;
                r4[k] = {q.x, w.hf.ground(q.x, q.z).h + 0.025f, q.z};
            }
            if (inside) {
                cam.tint_world(fb, r4, 4, tc, 6);
            }
        }
    }
    if (dist < 32) {
        if (v.tracks) {
            v.tracks->draw_cell(fb, cam, i, j, v.time);
        }
        if (v.ripples) {
            v.ripples->draw_cell(fb, cam, i, j, v.time);
        }
        if (v.splats) {
            v.splats->draw_cell(fb, cam, l, w, i, j, v.time, light_screen(cam, l.sun));
        }
    }
    // tufts, flowers and leaves on the ground nearby
    if (dist < 9 && !c.wet && c.trail > 2.4f) {
        const int nb = 1;
        const Palette &pal = palette(reg);
        for (int k = 0; k < nb; ++k) {
            if (c.mat[k] != GROUND) {
                continue;
            }
            const float x = x0 + CELL * hash2(i, j * 3 + k, 81), z = z0 + CELL * hash2(i, j * 3 + k, 82);
            const float gh = w.hf.ground(x, z).h;
            if (reg == AUTUMN && k == 1) {  // fallen leaves
                for (int e = 0; e < 3; ++e) {
                    const V3 p{x + 0.3f * float(e) - 0.3f, gh + 0.02f, z + 0.2f * float(e % 2)};
                    const V3 q[4] = {p, p + V3{0.12f, 0, 0.03f}, p + V3{0.1f, 0, 0.12f}, p + V3{-0.02f, 0, 0.09f}};
                    cam.poly_world(fb, q, 4, l.px(e == 1 ? 0xD0642A : 0xE6A834, {0, 1, 0}, p, cam.pos));
                }
                continue;
            }
            const float hgt = reg == SNOW ? 0.35f : reg == DESERT ? 0.3f : 0.32f;
            const float bend = gust(v.time, x, z) * 0.12f + 0.05f;
            const uint16_t tc = l.px(pal.tuft, {0, 1, 0}, V3{x, gh, z}, cam.pos), tc2 = mix565(tc, 0xFFFF, 4);
            const V3 side = norm(cross(V3{0, 1, 0}, cam.fwd)) * 0.04f;
            for (int bl = 0; bl < 2; ++bl) {
                const float a = float(bl) * 2.6f + hash2(i, j, 84 + k) * 3;
                const V3 base{x + 0.06f * cosf(a), gh - 0.02f, z + 0.06f * sinf(a)};
                const V3 tip = base + V3{0.12f * cosf(a) + v.wind.x * bend, hgt * (0.85f + 0.25f * float(bl)), 0.12f * sinf(a) + v.wind.z * bend};
                const V3 t3[3] = {base - side, base + side, tip};
                cam.poly_world(fb, t3, 3, bl ? tc2 : tc);
            }
            if (reg != SNOW && hash2(i, j + k, 85) > 0.72f) {  // a flower
                const V3 f{x + v.wind.x * bend, gh + hgt + 0.02f, z + v.wind.z * bend};
                P2 s;
                if (cam.screen(f, &s)) {
                    const uint32_t fc = reg == PINE ? (hash2(i, j, 86) > 0.5f ? pal.flower : 0xF2D04A) : pal.flower;
                    dot_px(fb, s.x - 0.5f, s.y - 0.5f, l.px(fc, {0, 1, 0}, f, cam.pos, 0, 0.4f), dist < 7 ? 2 : 1);
                }
            }
        }
    }
}

void Scenery::draw_big(uint16_t *fb, const Camera &cam, World &w, const View &v, int bi, int bj, float dist, int fan)
{
    const Light &l = v.light;
    const int i = bi * 2, j = bj * 2;
    const uint16_t haze = to565(c3(l.haze));
    const int fog = int(l.fog(dist) * 32 + 0.5f);
    auto shade = [&](uint16_t c) {
        return fog > 0 ? mix565(c, haze, fog) : c;
    };
    if (fan) {  // beside full-detail cells: triangles round its middle, with the middle corner of each side that faces them
        static const uint8_t RIM[8] = {0, 1, 2, 5, 8, 7, 6, 3};  // corners and middles round the edge (lattice 3 x 3)
        int rim[8], n = 0;
        for (int k = 0; k < 8; ++k) {
            if ((k & 1) == 0 || (fan >> (k / 2) & 1)) {  // a corner, or the middle of a side that needs it
                rim[n++] = RIM[k];
            }
        }
        const V3 mid = w.hf.vertex(i + 1, j + 1);
        for (int k = 0; k < n; ++k) {
            const int a = rim[k], b = rim[(k + 1) % n];
            const V3 t[3] = {mid, w.hf.vertex(i + a % 3, j + a / 3), w.hf.vertex(i + b % 3, j + b / 3)};
            const float cx = float(a % 3 + b % 3 + 1) / 3, cz = float(a / 3 + b / 3 + 1) / 3;  // where it lies, in lattice steps
            const int ci = std::min(1, int(cx)), cj = std::min(1, int(cz));
            const uint16_t *lit = lit_cell(w, v, cam, i + ci, j + cj);
            const uint16_t lc = lit[(cx - float(ci)) > (cz - float(cj)) ? 0 : 1];
            cam.poly_world(fb, t, 3, shade(l.lamp_k > 0 ? l.lamp565(lc, (t[0] + t[1] + t[2]) * (1.f / 3)) : lc));
        }
    } else {
        const V3 p00 = w.hf.vertex(i, j), p10 = w.hf.vertex(i + 2, j), p01 = w.hf.vertex(i, j + 2), p11 = w.hf.vertex(i + 2, j + 2);
        const V3 ta[3] = {p00, p10, p11}, tb[3] = {p00, p11, p01};
        // each half the average of the small cells' halves it covers: when it splits into them, near the camera,
        // its colour does not jump (one small cell's colour for the whole block made the land change as it drove)
        const uint16_t *c00 = lit_cell(w, v, cam, i, j), *c10 = lit_cell(w, v, cam, i + 1, j), *c01 = lit_cell(w, v, cam, i, j + 1),
                        *c11 = lit_cell(w, v, cam, i + 1, j + 1);
        auto avg4 = [](uint16_t a, uint16_t b, uint16_t c, uint16_t d) {
            const int r = ((a >> 11) + (b >> 11) + (c >> 11) + (d >> 11) + 2) >> 2, g = (((a >> 5) & 63) + ((b >> 5) & 63) + ((c >> 5) & 63) + ((d >> 5) & 63) + 2) >> 2;
            const int bl = ((a & 31) + (b & 31) + (c & 31) + (d & 31) + 2) >> 2;
            return uint16_t(r << 11 | g << 5 | bl);
        };
        uint16_t ca = avg4(c00[0], c10[0], c10[1], c11[0]), cb = avg4(c00[1], c01[0], c01[1], c11[1]);
        if (l.lamp_k > 0) {  // (the truck's lamps on it)
            ca = l.lamp565(ca, (p00 + p10 + p11) * (1.f / 3)), cb = l.lamp565(cb, (p00 + p11 + p01) * (1.f / 3));
        }
        cam.poly_world(fb, ta, 3, shade(ca));
        cam.poly_world(fb, tb, 3, shade(cb));
    }
    if (dist < 32) {  // tracks, mud and ripples in the four cells it holds
        for (int k = 0; k < 4; ++k) {
            const int ci = i + (k & 1), cj = j + (k >> 1);
            if (v.tracks) {
                v.tracks->draw_cell(fb, cam, ci, cj, v.time);
            }
            if (v.ripples) {
                v.ripples->draw_cell(fb, cam, ci, cj, v.time);
            }
            if (v.splats) {
                v.splats->draw_cell(fb, cam, l, w, ci, cj, v.time, light_screen(cam, l.sun));
            }
        }
    }
}

void Scenery::draw_rock(uint16_t *fb, const Camera &cam, const Light &l, const Rock &r, float dist)
{
    if (dist > 10) {  // past a few metres: a jittered octahedron
        const Palette &pal = palette(r.region);
        const uint32_t base = hash2(int(r.seed), 1, 9) > 0.5f ? pal.rock[0] : pal.rock[1];
        ball(r.c, r.r, r.ry, r.region == SNOW ? mixhex(base, 0xF0F4F8, 0.5f) : base, r.seed, true);
        solid(fb, cam, l, 0, 0, dist);
        return;
    }
    static const float P = 1.618034f;
    static const V3 IV[12] = {{-1, P, 0}, {1, P, 0}, {-1, -P, 0}, {1, -P, 0}, {0, -1, P}, {0, 1, P}, {0, -1, -P}, {0, 1, -P}, {P, 0, -1}, {P, 0, 1}, {-P, 0, -1}, {-P, 0, 1}};
    static const uint8_t FI[20][3] = {{0, 11, 5}, {0, 5, 1},  {0, 1, 7},  {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
        {3, 9, 4},  {3, 4, 2},  {3, 2, 6},  {3, 6, 8},  {3, 8, 9},   {4, 9, 5}, {2, 4, 11}, {6, 2, 10},  {8, 6, 7},  {9, 8, 1}
    };
    V3 vv[12];
    const float turn = hash2(int(r.seed), 3, 5) * TAU, ct = cosf(turn), st = sinf(turn);
    for (int k = 0; k < 12; ++k) {
        const V3 u = norm(IV[k]);
        const float j = 0.86f + 0.24f * hash2(int(r.seed), k, 6);
        const float x = u.x * ct - u.z * st, z = u.x * st + u.z * ct;
        vv[k] = r.c + V3{x * r.r * j, u.y * r.ry * j, z * r.r * j};
    }
    const Palette &pal = palette(r.region);
    const uint32_t base = hash2(int(r.seed), 1, 9) > 0.5f ? pal.rock[0] : pal.rock[1];
    for (int k = 0; k < 20; ++k) {
        const V3 a = vv[FI[k][0]], b = vv[FI[k][1]], c = vv[FI[k][2]];
        const V3 ctr = (a + b + c) * (1.f / 3);
        V3 n = norm(cross(b - a, c - a));
        if (dot(n, ctr - r.c) < 0) {
            n = n * -1;
        }
        if (dot(n, cam.pos - ctr) <= 0) {
            continue;
        }
        uint32_t col = base;
        if (r.region == SNOW && n.y > 0.45f) {
            col = 0xF0F4F8;
        } else if (r.region == DESERT && (int(floorf((ctr.y - r.c.y) * 6)) & 1)) {
            col = mixhex(base, pal.strata, 0.6f);
        } else if ((r.region == AUTUMN || r.region == PINE) && n.y > 0.6f) {
            col = mixhex(base, 0x6E7A3A, 0.5f);  // moss
        }
        const V3 t[3] = {a, b, c};
        cam.poly_world(fb, t, 3, l.px(col, n, ctr, cam.pos, r.region == SNOW ? 0.1f : 0));
    }
}

void Scenery::draw_tree(uint16_t *fb, const Camera &cam, World &w, const View &v, const Tree &t, float dist)
{
    const Light &l = v.light;
    const float g = gust(v.time, t.base.x, t.base.z);
    auto sway = [&](float frac) {  // how far the wind leans a height
        return V3{v.wind.x, 0, v.wind.z} * (0.05f * frac * frac * t.h * (0.6f + 0.4f * g));
    };
    if (dist < 16) {  // its shadow, cast away from the sun
        const V3 sf = norm(V3{l.sun.x, 0, l.sun.z});
        const float len = std::min(3.f, t.h * 0.35f / std::max(0.25f, l.sun.y));
        const float rr = t.kind == 3 ? t.h * 0.6f : t.kind == 2 ? 0.35f : t.h * 0.22f;
        V3 q[8];
        static constexpr float C8[8] = {1, 0.7071f, 0, -0.7071f, -1, -0.7071f, 0, 0.7071f}, S8[8] = {0, 0.7071f, 1, 0.7071f, 0, -0.7071f, -1, -0.7071f};
        for (int k = 0; k < 8; ++k) {
            const V3 p = t.base - sf * len + V3{rr * C8[k] * 1.2f, 0, rr * S8[k] * 1.2f};
            q[k] = {p.x, w.hf.ground(p.x, p.z).h + 0.05f, p.z};
        }
        cam.tint_world(fb, q, 8, 0, int(9 * l.sun_k + 2));
    }
    const bool far = dist > 15, med = dist > 8;
    switch (t.kind) {
    case 2: {  // a cactus: a column, arms out then up
        prism(t.base, 0.2f, t.h, 6, t.tone, 0.17f, sway(1));
        solid(fb, cam, l, 0, 0, dist);
        for (int arm = 0; arm < 2 && !far; ++arm) {
            if (hash2(int(t.seed), arm, 7) < 0.25f) {
                continue;
            }
            const float s = arm == 0 ? -1.f : 1.f, y = t.h * (0.35f + 0.2f * hash2(int(t.seed), arm, 8));
            const V3 out = t.base + V3{s * 0.55f, y, 0};
            prism(out, 0.13f, t.h * 0.35f, 6, mixhex(t.tone, 0xFFFFFF, 0.05f), 0.11f, sway(0.9f));
            const V3 h0 = t.base + V3{s * 0.15f, y - 0.05f, 0}, h1 = out + V3{0, 0.15f, 0};
            f3({h0 + V3{0, 0, -0.11f}, h1 + V3{0, 0, -0.11f}, h1 + V3{0, 0, 0.11f}, h0 + V3{0, 0, 0.11f}}, h0 + V3{0, -1, 0}, t.tone);
            f3({h0 + V3{0, -0.2f, 0}, h1 + V3{0, -0.2f, 0}, h1 + V3{0, 0, -0.11f}, h0 + V3{0, 0, -0.11f}}, h0 + V3{0, 0, 1}, t.tone);
            solid(fb, cam, l, 0, 0, dist);
        }
        return;
    }
    case 3:  // a bush
        blob(t.base + V3{0, t.h * 0.4f, 0}, t.h * 0.7f, t.h * 0.5f, t.tone, t.seed, sway(0.6f));
        solid(fb, cam, l, 0, 0, dist);
        return;
    case 1: {  // a birch: a white trunk with dark marks, three rounded crowns
        const float tr = 0.09f * std::max(1.f, t.h / 6.5f);
        prism(t.base, tr, t.h * 0.75f, 5, 0xE8E2D6, tr * 0.66f, sway(0.75f));
        solid(fb, cam, l, 0, 0, dist);
        if (!far) {
            for (int k = 0; k < 4; ++k) {
                const float y = t.h * (0.12f + 0.15f * float(k));
                const V3 p = t.base + sway(y / t.h) + V3{0, y, 0};
                const V3 side = norm(cross(V3{0, 1, 0}, cam.fwd)) * 0.07f;
                const V3 q[4] = {p - side, p + side * 0.4f, p + side * 0.4f + V3{0, 0.05f, 0}, p - side + V3{0, 0.05f, 0}};
                cam.poly_world(fb, q, 4, l.px(0x2A2622, {0, 0, -1}, p, cam.pos));
            }
        }
        for (int k = far ? 1 : 0; k < (far ? 2 : 3); ++k) {
            const float fr = 0.55f + 0.17f * float(k);
            const V3 off{(hash2(int(t.seed), k, 11) - 0.5f) * 0.9f, 0, (hash2(int(t.seed), k, 12) - 0.5f) * 0.9f};
            const uint32_t col = k == 1 ? mixhex(t.tone, 0xFFE080, 0.25f) : t.tone;
            const float sc = far ? 1.25f : 1;
            ball(t.base + off + V3{0, t.h * fr, 0} + sway(fr), t.h * (0.25f - 0.035f * float(k)) * sc, t.h * 0.19f * sc, col, t.seed + uint32_t(k), med);
            solid(fb, cam, l, 0, 0.35f, dist);
        }
        return;
    }
    default: {  // pines (snowy in the pass)
        const float tr = 0.13f * std::max(1.f, t.h / 6.f);
        if (dist < 30) {
            prism(t.base, tr, t.h * 0.32f, 5, 0x5C4631, tr * 0.8f);
            solid(fb, cam, l, 0, 0, dist);
        }
        // the crowns' rings, worked out once: N 5 or 6 points, turned a radian more each layer
        static float ring_c[2][3][7], ring_s[2][3][7];
        static bool rings = false;
        if (!rings) {
            for (int n = 0; n < 2; ++n) {
                for (int ly = 0; ly < 3; ++ly) {
                    for (int k = 0; k <= 6; ++k) {
                        const float a = float(k) * TAU / float(5 + n) + float(ly);
                        ring_c[n][ly][k] = cosf(a), ring_s[n][ly][k] = sinf(a);
                    }
                }
            }
            rings = true;
        }
        const int layers = far ? 1 : med ? 2 : 3;
        for (int layer = 0; layer < layers; ++layer) {
            const float y0 = t.h * (0.18f + (med ? 0.34f : 0.24f) * float(layer)), y1 = far ? t.h : y0 + t.h * (med ? 0.56f : 0.46f);
            const float rr = t.h * (0.3f - (med ? 0.1f : 0.07f) * float(layer));
            const V3 sw0 = sway(y0 / t.h), sw1 = sway(y1 / t.h);
            const V3 apex = t.base + V3{0, y1, 0} + sw1, mid = t.base + V3{0, (y0 + y1) / 2, 0} + (sw0 + sw1) * 0.5f;
            const int N = med ? 5 : 6;
            const float *rc = ring_c[N - 5][layer], *rs = ring_s[N - 5][layer];
            for (int k = 0; k < N; ++k) {
                const V3 p0 = t.base + sw0 + V3{rr * rc[k], y0, rr * rs[k]}, p1 = t.base + sw0 + V3{rr * rc[k + 1], y0, rr * rs[k + 1]};
                const int fi = nf3_;
                f3({p0, p1, apex}, mid, t.tone);
                if (t.kind == 4 && fi < nf3_) {  // snow on the tips and on top of each tier
                    const F3 face = f3_[fi];
                    const V3 q0 = p0 + (apex - p0) * 0.16f, q1 = p1 + (apex - p1) * 0.16f;
                    f3({p0, p1, q1, q0}, mid, 0xF2F6FA);
                    if (nf3_ > fi + 1) {
                        f3_[nf3_ - 1].c = face.c - (face.c - cam.pos) * 0.001f;
                        f3_[nf3_ - 1].nrm = face.nrm;
                    }
                    const V3 c0 = p0 + (apex - p0) * 0.62f, c1 = p1 + (apex - p1) * 0.62f;
                    f3({c0, c1, apex}, mid, 0xF4F7FA);
                    if (nf3_ > fi + 2) {
                        f3_[nf3_ - 1].c = face.c - (face.c - cam.pos) * 0.002f;
                        f3_[nf3_ - 1].nrm = face.nrm;
                    }
                }
            }
            solid(fb, cam, l, 0, 0, dist);
        }
    }
    }
}

// ---- places, gates, the beam ---------------------------------------------------------------------
void Scenery::draw_site(uint16_t *fb, const Camera &cam, World &w, const View &v, int s)
{
    const Site &site = w.site(s);
    const float yaw = site_yaw(s);
    const V3 p{site.p.x, w.hf.ground(site.p.x, site.p.z).h - 0.05f, site.p.z};
    PropShader sh;
    sh.L = &v.light;
    sh.snow = site.region == SNOW ? 1.f : 0;
    sh.dusk = v.dusk;
    if (site.kind == GIANT) {  // the old giant: a tree three times the others
        Tree t{p, 17.f, uint8_t(site.region == AUTUMN ? 1 : site.region == SNOW ? 4 : 0), site.region == AUTUMN ? 0xEA7430u : 0x2F5C3Au, uint32_t(s * 31)};
        draw_tree(fb, cam, w, v, t, length(p - cam.pos));
    }
    if (site.kind == SPRING) {  // the pool: steaming, pale blue-green
        V3 q[12];
        for (int k = 0; k < 12; ++k) {
            const float a = float(k) * TAU / 12;
            q[k] = {p.x + 2.0f * cosf(a), w.hf.ground(p.x + 2.0f * cosf(a), p.z + 2.0f * sinf(a)).h + 0.06f, p.z + 2.0f * sinf(a)};
        }
        cam.poly_world(fb, q, 12, v.light.px(0x7FC8C0, {0, 1, 0}, p, cam.pos, 1.0f));
    }
    Xf xf{p, {cosf(yaw), 0, -sinf(yaw)}, {0, 1, 0}, {sinf(yaw), 0, cosf(yaw)}};
    if (site.kind == WRECK) {  // down on the corner that lost its wheel
        const float roll = -0.1f;
        xf.x = xf.x * cosf(roll) + xf.y * sinf(roll);
        xf.y = norm(cross(xf.z, xf.x));
    }
    if (site.kind == FALLS) {  // the pool at its foot
        V3 q[12];
        for (int k = 0; k < 12; ++k) {
            const float a = float(k) * TAU / 12;
            const V3 c = xf.at({2.6f * cosf(a), 0, 0.9f + 1.7f * sinf(a)});
            q[k] = {c.x, w.hf.ground(c.x, c.z).h + 0.07f, c.z};
        }
        cam.poly_world(fb, q, 12, v.light.px(0x5A9CC0, {0, 1, 0}, p, cam.pos, 1.0f));
    }
    frame_.clear();
    ModelDrawOpts o;
    o.outline = 0;
    const bool open = site.kind == CABIN && (v.restored >> s & 1);
    draw_model(fb, cam, v.light, open ? cabin_open_ : props_[site.kind], xf, frame_, sh, o, nullptr, nullptr, nullptr);
    if (open) {  // smoke from the chimney, drifting with the wind; the windows lit at dusk
        const V3 side = norm(cross(V3{0, 1, 0}, cam.fwd)), up{0, 1, 0};
        for (int k = 0; k < 4; ++k) {
            const float t = fmodf(v.time * 0.3f + float(k) * 0.25f, 1.f), r = 0.3f + 0.7f * t;
            const V3 c = xf.at({1.25f, 4.2f + 3.2f * t, -0.75f}) + v.wind * (2.2f * t);
            V3 q[6];
            for (int i = 0; i < 6; ++i) {
                const float a = float(i) * TAU / 6;
                q[i] = c + side * (r * cosf(a)) + up * (r * 0.8f * sinf(a));
            }
            cam.tint_world(fb, q, 6, rgb(150, 152, 158), int(20 * (1 - t)));
        }
        if (v.dusk > 0.3f) {
            cam.glow_at(fb, xf.at({-1.2f, 1.4f, 1.75f}), 0.5f, rgb(170, 120, 50), 0.35f, 18);
            cam.glow_at(fb, xf.at({1.2f, 1.4f, 1.75f}), 0.5f, rgb(170, 120, 50), 0.35f, 18);
            cam.glow_at(fb, xf.at({0, 2.2f, 1.8f}), 0.7f, rgb(170, 130, 60), 0.3f, 24);
        }
    }
    if (site.kind == CAMP && v.dusk > 0.3f) {
        cam.glow_at(fb, xf.at({0, 2.2f, 1.9f}), 0.6f, rgb(150, 120, 60), 0.3f, 22);
        cam.glow_at(fb, xf.at({1.0f, 0.4f, 4.6f}), 0.9f, rgb(190, 90, 30), 0.35f, 26);  // the fire
    }
}

void Scenery::draw_gate(uint16_t *fb, const Camera &cam, World &w, const View &v, int k)
{
    const V3 g = w.gate(k);
    const V3 p{g.x, w.hf.ground(g.x, g.z).h, g.z};
    const Xf xf{p, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    PropShader sh;
    sh.L = &v.light;
    sh.snow = k + 1 == SNOW ? 1.f : 0;
    sh.dusk = v.dusk;
    frame_.clear();
    ModelDrawOpts o;
    o.outline = 0;
    draw_model(fb, cam, v.light, k + 1 < w.open_regions ? gate_open_ : gate_shut_, xf, frame_, sh, o, nullptr, nullptr, nullptr);
}

void Scenery::draw_beacon(uint16_t *fb, const Camera &cam, World &w, const View &, V3 at)
{
    const V3 base{at.x, w.hf.ground(at.x, at.z).h, at.z};
    const V3 side = norm(cross(V3{0, 1, 0}, cam.fwd)) * 0.6f;
    for (int k = 0; k < 8; ++k) {  // a column of light, fading upward
        const float y0 = float(k) * 5, y1 = y0 + 5;
        const V3 q[4] = {base - side + V3{0, y0, 0}, base + side + V3{0, y0, 0}, base + side * 0.7f + V3{0, y1, 0}, base - side * 0.7f + V3{0, y1, 0}};
        cam.tint_world(fb, q, 4, rgb(255, 170, 70), std::max(2, 18 - 2 * k));
    }
    cam.glow_at(fb, base + V3{0, 1, 0}, 1.4f, rgb(170, 110, 40), 0.3f, 30);
}

// A truck stuck in the mud, down by the nose and leaning, in a wallow of mud.
void Scenery::draw_stranded(uint16_t *fb, const Camera &cam, World &w, const View &v)
{
    const V3 c = v.stranded;
    const float gy = w.hf.ground(c.x, c.z).h;
    V3 q[10];
    for (int k = 0; k < 10; ++k) {
        const float a = float(k) * TAU / 10;
        const float x = c.x + 2.0f * cosf(a + v.stranded_yaw), z = c.z + 3.1f * sinf(a + v.stranded_yaw);
        q[k] = {x, w.hf.ground(x, z).h + 0.04f, z};
    }
    cam.poly_world(fb, q, 10, v.light.px(0x3E2C1E, {0, 1, 0}, c, cam.pos, 0.3f));
    const float yaw = v.stranded_yaw, pitch = 0.1f, roll = 0.09f;
    Xf xf{{c.x, gy - 0.35f, c.z}, {cosf(yaw), 0, -sinf(yaw)}, {0, 1, 0}, {sinf(yaw), 0, cosf(yaw)}};
    xf.x = norm(xf.x * cosf(roll) + xf.y * sinf(roll));
    xf.z = norm(xf.z * cosf(pitch) - xf.y * sinf(pitch));
    xf.y = norm(cross(xf.z, xf.x));
    PropShader sh;
    sh.L = &v.light;
    sh.dusk = v.dusk;
    frame_.clear();
    ModelDrawOpts o;
    o.outline = 0;
    draw_model(fb, cam, v.light, stranded_, xf, frame_, sh, o, nullptr, nullptr, nullptr);
}

// ---- the frame -----------------------------------------------------------------------------------
// The far land: the 8 m grid's cells between r0 and r1 in view, far first, each a quad lit by its slope and
// fogged by its distance (the near land draws over its inner edge). Costs a quad a cell: about 150 in view.
void Scenery::draw_far(uint16_t *fb, const Camera &cam, World &w, const View &v, float r0, float r1)
{
    // 16 m blocks (four of the 8 m cells): one quad past COARSE, their four cells nearer in (a seam at the
    // change is thin, in the haze). Far first.
    const Light &l = v.light;
    constexpr float F = World::FAR_CELL, COARSE = 120;  // (past the driving reach: no cells turning to blocks as it drives)
    const C3 haze = c3(l.haze);
    const int bi0 = std::max(0, int((cam.pos.x - r1 + HALF_W) / (2 * F))), bi1 = std::min((World::FAR_NX - 1) / 2, int((cam.pos.x + r1 + HALF_W) / (2 * F)));
    const int bj0 = std::max(0, int((cam.pos.z - r1) / (2 * F))), bj1 = std::min((World::FAR_NZ - 1) / 2, int((cam.pos.z + r1) / (2 * F)));
    // the blocks not yet worked out, nearest first, as many as ~2.5 ms of this frame allows (one at least): new land
    // close by is never a hole that fills in later; the rest drawn from the coarse heights meanwhile
    {
        int todo[24], nt = 0;
        float td[24];
        const int B = World::FAR_B;
        for (int bj = int((cam.pos.z - r1) / (B * F)); bj <= int((cam.pos.z + r1) / (B * F)); ++bj) {
            for (int bi = int((cam.pos.x - r1 + HALF_W) / (B * F)); bi <= int((cam.pos.x + r1 + HALF_W) / (B * F)); ++bi) {
                const int i = bi * B, j = bj * B;
                if (bi < 0 || bj < 0 || i >= World::FAR_NX || j >= World::FAR_NZ || w.far_known(i, j)) {
                    continue;
                }
                const float cx = (float(i) + B * 0.5f) * F - HALF_W, cz = (float(j) + B * 0.5f) * F;
                const float d = sqrtf((cx - cam.pos.x) * (cx - cam.pos.x) + (cz - cam.pos.z) * (cz - cam.pos.z));
                if (d > r1 + B * F * 0.71f) {
                    continue;
                }
                if (nt == 24 && td[23] <= d) {
                    continue;  // (full, and nearer ones held)
                }
                int k = nt < 24 ? nt++ : 23;
                for (; k > 0 && td[k - 1] > d; --k) {
                    todo[k] = todo[k - 1], td[k] = td[k - 1];
                }
                todo[k] = bj * 10000 + bi, td[k] = d;
            }
        }
        const int64_t t0 = clock_us ? clock_us() : 0;
        for (int k = 0; k < nt; ++k) {
            if (k > 0 && (!clock_us || clock_us() - t0 > 2500)) {
                break;
            }
            w.far_budget = 1;
            w.far_ready((todo[k] % 10000) * B, (todo[k] / 10000) * B);
        }
        w.far_budget = 0;
    }
    int n = 0;
    auto take = [&](int i, int j, int kind) {  // a cell (1), a block (2) or a block not worked out yet (3) at cell (i, j), if in view
        const int size = kind == 3 ? 2 : kind;
        const float cx = (float(i) + 0.5f * float(size)) * F - HALF_W, cz = (float(j) + 0.5f * float(size)) * F;
        const float dd = sqrtf((cx - cam.pos.x) * (cx - cam.pos.x) + (cz - cam.pos.z) * (cz - cam.pos.z));
        if (dd > r1 + F * 0.7f * float(size) || dd < r0 - F * 0.7f * float(size) || n >= MAX_FAR) {
            return;
        }
        const float hy = kind == 3 ? w.coarse_h((float(i) + 1) * F - HALF_W, (float(j) + 1) * F) : (w.far_h(i, j) + w.far_h(i + size, j + size)) * 0.5f;
        float d;
        if (in_view(cam, {cx, hy, cz}, F * 0.8f * float(size) + 3, r1 + F * float(size), &d)) {
            far_[n++] = {d, int16_t(i), int16_t(j | (kind == 2 ? 0x4000 : kind == 3 ? 0x2000 : 0))};
        }
    };
    for (int bj = bj0; bj <= bj1; ++bj) {
        for (int bi = bi0; bi <= bi1; ++bi) {
            const int i = bi * 2, j = bj * 2;
            if (i + 1 >= World::FAR_NX || j + 1 >= World::FAR_NZ) {
                continue;
            }
            if (!w.far_known(i, j)) {  // (not worked out yet: the coarse heights, this once)
                take(i, j, 3);
                continue;
            }
            const float cx = (float(i) + 1) * F - HALF_W, cz = (float(j) + 1) * F;
            if (sqrtf((cx - cam.pos.x) * (cx - cam.pos.x) + (cz - cam.pos.z) * (cz - cam.pos.z)) > COARSE + 2 * F) {
                take(i, j, 2);
            } else {
                take(i, j, 1), take(i + 1, j, 1), take(i, j + 1, 1), take(i + 1, j + 1, 1);
            }
        }
    }
    std::sort(far_, far_ + n, [](const FarItem & a, const FarItem & b) {
        return a.d > b.d;
    });
    for (int k = 0; k < n; ++k) {
        if (far_[k].j & 0x2000) {  // a block not worked out yet: from the coarse heights, coloured as the land past it is
            const int i = far_[k].i, j = far_[k].j & 0x1FFF;
            const float x0 = float(i) * F - HALF_W, z0 = float(j) * F, S = 2 * F;
            const float h00 = w.coarse_h(x0, z0), h10 = w.coarse_h(x0 + S, z0), h01 = w.coarse_h(x0, z0 + S), h11 = w.coarse_h(x0 + S, z0 + S);
            const V3 q[4] = {{x0, h00, z0}, {x0 + S, h10, z0}, {x0 + S, h11, z0 + S}, {x0, h01, z0 + S}};
            const V3 nrm = norm(V3{(h00 + h01 - h10 - h11) * 0.5f, S, (h00 + h10 - h01 - h11) * 0.5f});
            const uint32_t base = w.outer_colour(x0 + S / 2, z0 + S / 2, (h00 + h10 + h01 + h11) * 0.25f, uint32_t(hash2(i, j, 91) * 255));
            cam.poly_world(fb, q, 4, to565(mixc(modulate(c3(base), l.light_at(nrm)), haze, l.fog(far_[k].d))));
            continue;
        }
        const int size = far_[k].j & 0x4000 ? 2 : 1, i = far_[k].i, j = far_[k].j & 0x3FFF;
        const float x0 = float(i) * F - HALF_W, z0 = float(j) * F, S = F * float(size);
        const float h00 = w.far_h(i, j), h10 = w.far_h(i + size, j), h01 = w.far_h(i, j + size), h11 = w.far_h(i + size, j + size);
        const V3 q[4] = {{x0, h00, z0}, {x0 + S, h10, z0}, {x0 + S, h11, z0 + S}, {x0, h01, z0 + S}};
        const V3 nrm = norm(V3{(h00 + h01 - h10 - h11) * 0.5f, S, (h00 + h10 - h01 - h11) * 0.5f});
        uint32_t base = w.far_col(i, j);
        if (base == 0 || (size == 2 && (w.far_col(i + 1, j) == 0 || w.far_col(i, j + 1) == 0 || w.far_col(i + 1, j + 1) == 0))) {
            continue;  // (the world's rim)
        }
        if (size == 2) {  // the block's four colours, mixed
            base = mixhex(mixhex(base, w.far_col(i + 1, j), 0.5f), mixhex(w.far_col(i, j + 1), w.far_col(i + 1, j + 1), 0.5f), 0.5f);
        }
        const C3 lit = modulate(c3(base), l.light_at(nrm));
        cam.poly_world(fb, q, 4, to565(mixc(lit, haze, l.fog(far_[k].d))));
    }
}

void Scenery::draw_outer(uint16_t *fb, const Camera &cam, const World &w, const View &v, float r0, float r1)
{
    const Light &l = v.light;
    constexpr float S = 2 * World::COARSE;  // a block: 2 x 2 coarse cells, 32 m
    const C3 haze = c3(l.haze);
    const int i0 = std::max(0, int((cam.pos.x - r1 + HALF_W) / S)), i1 = std::min(int(2 * HALF_W / S) - 1, int((cam.pos.x + r1 + HALF_W) / S));
    const int j0 = std::max(0, int((cam.pos.z - r1) / S)), j1 = std::min(int(WORLD_Z / S) - 1, int((cam.pos.z + r1) / S));
    int n = 0;
    for (int j = j0; j <= j1; ++j) {
        for (int i = i0; i <= i1; ++i) {
            const float cx = (float(i) + 0.5f) * S - HALF_W, cz = (float(j) + 0.5f) * S;
            const float dd = sqrtf((cx - cam.pos.x) * (cx - cam.pos.x) + (cz - cam.pos.z) * (cz - cam.pos.z));
            if (dd < r0 - S * 0.7f || dd > r1 + S * 0.7f || n >= MAX_FAR) {
                continue;
            }
            float d;
            if (in_view(cam, {cx, w.coarse_h(cx, cz), cz}, S * 0.8f + 4, r1 + S, &d)) {
                far_[n++] = {d, int16_t(i), int16_t(j)};
            }
        }
    }
    std::sort(far_, far_ + n, [](const FarItem & a, const FarItem & b) {
        return a.d > b.d;
    });
    for (int k = 0; k < n; ++k) {
        const int i = far_[k].i, j = far_[k].j;
        const float x0 = float(i) * S - HALF_W, z0 = float(j) * S;
        const float h00 = w.coarse_h(x0, z0), h10 = w.coarse_h(x0 + S, z0), h01 = w.coarse_h(x0, z0 + S), h11 = w.coarse_h(x0 + S, z0 + S);
        if (fabsf(x0) > HALF_W - S || fabsf(x0 + S) > HALF_W - S) {
            continue;  // (the world's rim)
        }
        const V3 q[4] = {{x0, h00, z0}, {x0 + S, h10, z0}, {x0 + S, h11, z0 + S}, {x0, h01, z0 + S}};
        const V3 nrm = norm(V3{(h00 + h01 - h10 - h11) * 0.5f, S, (h00 + h10 - h01 - h11) * 0.5f});
        const float hm = (h00 + h10 + h01 + h11) * 0.25f;
        const uint32_t base = w.outer_colour(x0 + S / 2, z0 + S / 2, hm, uint32_t(hash2(i, j, 91) * 255));  // (woods, water, snow)
        const C3 lit = modulate(c3(base), l.light_at(nrm));
        cam.poly_world(fb, q, 4, to565(mixc(lit, haze, l.fog(far_[k].d))));
    }
}

void Scenery::draw(uint16_t *fb, const Camera &cam, World &w, const View &v, DrawStats *st)
{
    const Light &l = v.light;
    g_sky_blend = blend_at(cam.pos.z);
    {
        // the ridge lines: the regions' outline (when the regions round the camera change) ...
        const Blend &B = g_sky_blend;
        const int k = int(B.k * 50 + 0.5f);
        if (B.a != ridge_a_ || B.b != ridge_b_ || k != ridge_k_) {
            ridge_a_ = B.a, ridge_b_ = B.b, ridge_k_ = k;
            for (int i = 0; i <= RIDGE_N; ++i) {
                const float az = float(i) * TAU / float(RIDGE_N) - PI;
                ridge_noise_[0][i] = 0.8f * sky_profile(nullptr, az, 0);
                ridge_noise_[1][i] = 0.5f * sky_profile(nullptr, az, 1);
            }
            ridge_dirty_ = true;
        }
        // ... and the real land's skyline: highest of the land 112-330 m (near) and 330-680 m (far) out along
        // each azimuth, as seen from the camera; worked out again, 64 azimuths a frame, once it has moved on
        if (sky_next_ < 0 && ((cam.pos.x - sky_at_.x) * (cam.pos.x - sky_at_.x) + (cam.pos.z - sky_at_.z) * (cam.pos.z - sky_at_.z) > 25 * 25 || fabsf(cam.pos.y - sky_at_.y) > 5)) {
            sky_next_ = 0, sky_at_ = cam.pos;
        }
        if (sky_next_ >= 0) {
            static const float NEAR_D[8] = {112, 128, 150, 175, 205, 240, 282, 330}, FAR_D[5] = {385, 445, 515, 595, 680};
            const int end = std::min(RIDGE_N + 1, sky_next_ + 64);
            // the big landforms past the land drawn (beyond 330 m, to the far side of the world): their outlines on
            // the skyline's nearer layer, each by its shape (a peak's bell, a mesa's block and butte, a ridge's long back)
            SkyLandform *lf = sky_lf_;  // (the object's, not the stack's)
            int nlf = 0;
            auto elev = [&](float h, float d) {
                const float t = h + 3 - sky_at_.y;
                return t / sqrtf(d * d + t * t);
            };
            for (int f = 0; f < w.landform_count() && nlf < MAX_SKY_LANDFORMS - 1; ++f) {
                const World::Landform &L = w.landform(f);
                const float dx = L.x - sky_at_.x, dz = L.z - sky_at_.z, d = sqrtf(dx * dx + dz * dz);
                if (d < 330) {
                    continue;  // (drawn as land)
                }
                // how wide it stands across the view: a long one end-on is narrow (its axis ca, sa against the way to it)
                const float along = fabsf(dx * L.ca + dz * L.sa) / d, across = sqrtf(std::max(0.f, 1 - along * along));
                const float ext = L.kind == 2 ? 0.75f * L.r : sqrtf(L.len * across * L.len * across + L.r * along * L.r * along) * (L.kind == 1 ? 0.9f : 0.8f);
                // (a painter's distance: the further off, the bigger it stands over the haze, in height and breadth alike,
                // from its true size at the land's edge to 1.65 times at 900 m: known from anywhere, still looming as you
                // come, no jump where it is drawn as land)
                const float big = sqrtf(d / 330), az = atan2f(dx, dz);
                const bool snow = L.region == SNOW && L.kind == 2;
                // (a region's landmark stands clear of the far outline behind it, known from anywhere: that outline worked
                // out here and now along its bearing, not the last pass's (which may be from another place); the lift fading
                // in from 330 to 520 m, so there is no jump where it is drawn as land)
                float clear = -1;
                if (L.marked) {
                    float u = (az + PI) * (float(RIDGE_N) / TAU);
                    const int ci = std::clamp(int(u - floorf(u / float(RIDGE_N)) * float(RIDGE_N)), 0, RIDGE_N);
                    float far = ridge_noise_[0][ci];
                    const float ux = dx / d, uz = dz / d;
                    for (const float fd : FAR_D) {
                        const float x = sky_at_.x + ux * fd, z = sky_at_.z + uz * fd;
                        if (fabsf(x) > HALF_W - 52 || z < 20 || z > WORLD_Z - 20) {
                            break;
                        }
                        const float dh = w.coarse_h(x, z) + 3 - sky_at_.y;
                        far = std::max(far, dh / sqrtf(fd * fd + dh * dh));
                    }
                    clear = far + 0.012f * (1 + smoothstep(520, 1000, d));  // (a wider margin far off: still a shape, not a sliver)
                }
                const float own = elev(L.top - L.h + L.h * big, d), foot = elev(L.top - L.h, d);
                const float top = own + std::max(0.f, clear - own) * smoothstep(330, 520, d);
                lf[nlf++] = {az, atanf(ext * big / d), top, foot, L.kind, snow, L.marked, d};
                if (L.landmark && L.kind == 1) {  // (and its butte, where it stands at the top's far end: half its own height again)
                    const float bx = L.x - L.ca * 0.55f * L.len - sky_at_.x, bz = L.z - L.sa * 0.55f * L.len - sky_at_.z, bd = sqrtf(bx * bx + bz * bz);
                    lf[nlf++] = {atan2f(bx, bz), atanf(14 * big / bd), top + 0.5f * (own - foot), top, 3, false, true, bd};
                }
            }
            // (a mark behind a nearer one, in line with it from here: its top peeks over, the far snow cap seen from the start)
            for (int a = 0; a < nlf; ++a) {
                for (int b = 0; b < nlf; ++b) {
                    float da = lf[a].az - lf[b].az;
                    da -= TAU * floorf((da + PI) / TAU);
                    if (a != b && lf[a].mark && lf[b].mark && lf[a].d > lf[b].d + 60 && fabsf(da) < lf[b].half && lf[a].top < lf[b].top + 0.02f) {
                        lf[a].top = lf[b].top + 0.02f;
                    }
                }
            }
            for (int i = sky_next_; i < end; ++i) {
                const float az = float(i) * TAU / float(RIDGE_N) - PI, dx = sinf(az), dz = cosf(az);
                float best[3] = {-1, -1, -1}, snowline = 9;  // (9: no snow)
                for (int layer = 0; layer < 2; ++layer) {
                    const float *D = layer ? NEAR_D : FAR_D;
                    const int nd = layer ? 8 : 5;
                    for (int q = 0; q < nd; ++q) {
                        const float x = sky_at_.x + dx * D[q], z = sky_at_.z + dz * D[q];
                        if (fabsf(x) > HALF_W - 52 || z < 20 || z > WORLD_Z - 20) {
                            break;  // (the world's rim and past it: the regions' own outline stands for it)
                        }
                        const float dh = w.coarse_h(x, z) + 3 - sky_at_.y;  // (+3: the woods on it)
                        best[layer] = std::max(best[layer], dh / sqrtf(D[q] * D[q] + dh * dh));
                    }
                }
                for (int f = 0; f < nlf; ++f) {
                    float da = az - lf[f].az;
                    da -= TAU * floorf((da + PI) / TAU);
                    const float q = fabsf(da) / lf[f].half;
                    if (q < 1) {
                        const uint8_t k = lf[f].kind;
                        // (a peak: a mountain's pointed top, not a mound)
                        const float shape = k == 1 ? smoothstep(1.f, 0.75f, q) : k == 3 ? smoothstep(1.f, 0.55f, q) : k == 2 ? (1 - q) * (1 - 0.35f * q) / (1 + 0.6f * q) : expf(-2.4f * q * q);
                        const float e = lf[f].base + (lf[f].top - lf[f].base) * shape;  // (their own layer: a shape against the far hills)
                        if (e > best[2]) {  // (a snowy peak: white above two thirds of its height, a cap, not its outline)
                            best[2] = e, snowline = lf[f].snow ? lf[f].base + 0.65f * (lf[f].top - lf[f].base) : 9.f;
                        }
                    }
                }
                sky_work_[0][i] = std::max(best[0], best[1] * 0.98f), sky_work_[1][i] = best[1], sky_work_[2][i] = best[2], sky_work_[3][i] = snowline;
            }
            sky_next_ = end;
            if (sky_next_ > RIDGE_N) {
                memcpy(sky_real_, sky_work_, sizeof(sky_real_));
                sky_next_ = -1, sky_have_ = true, ridge_dirty_ = true;
            }
        }
        if (ridge_dirty_) {
            ridge_dirty_ = false;
            for (int l = 0; l < 2; ++l) {
                for (int i = 0; i <= RIDGE_N; ++i) {
                    ridge_[l][i] = sky_have_ ? std::max(ridge_noise_[l][i], sky_real_[l][i]) : ridge_noise_[l][i] * (l ? 2.f : 1.25f);
                }
            }
            for (int i = 0; i <= RIDGE_N; ++i) {
                ridge_[2][i] = sky_have_ ? sky_real_[2][i] : -1.f;
                ridge_[3][i] = sky_have_ ? sky_real_[3][i] : 9.f;
            }
        }
    }
    {
        // a new light version when the light has moved on enough to show
        const float dc = fabsf(l.sun_col.r - lit_sun_col_.r) + fabsf(l.sun_col.g - lit_sun_col_.g) + fabsf(l.amb_col.r - lit_amb_col_.r) +
                         fabsf(l.amb_col.b - lit_amb_col_.b);
        if (dot(l.sun, lit_sun_) < 0.9995f || dc > 4 || fabsf(l.sun_k + l.amb_k - lit_k_) > 0.01f || fabsf(v.weather.rain - lit_wet_) > 0.05f) {
            lit_sun_ = l.sun, lit_sun_col_ = l.sun_col, lit_amb_col_ = l.amb_col, lit_k_ = l.sun_k + l.amb_k, lit_wet_ = v.weather.rain;
            light_v_ = uint16_t(light_v_ % 65535 + 1);
        }
    }
    DrawStats stats;
    const bool timing = clock_us && v.timing;
    int64_t t_mark = timing ? clock_us() : 0;
    {
        // the land's outline, sampled every 4th column: the sky need not be drawn under it
        constexpr int STEP = 4, NS = 8;
        static const float DIST[NS] = {3, 6, 10, 15, 21, 28, 34, 40};
        const float reach0 = std::min(DRAW, l.fog1 + 4);
        float lo[W / 2 / STEP + 2];
        for (int k = 0; k <= W / 2 / STEP; ++k) {
            const float a = (float(std::min(k * STEP, W / 2 - 1) * 2) + 1 - cam.cx) / cam.focal;
            const V3 d = cam.right * a + cam.fwd;
            const V3 dh = norm(V3{d.x, 0, d.z});
            float best = -1;
            for (int s = 0; s < NS && DIST[s] < reach0 - 2; ++s) {
                const V3 p = cam.pos + dh * DIST[s];
                const float dy = w.hf.ground(p.x, p.z).h - cam.pos.y;
                best = std::max(best, dy / sqrtf(DIST[s] * DIST[s] + dy * dy));
            }
            lo[k] = best - 0.012f;
        }
        for (int bx = 0; bx < W / 2; ++bx) {  // between samples: the lower of the two (the land may dip between)
            const int k = bx / STEP;
            cover_[bx] = std::min(lo[k], lo[std::min(k + 1, W / 2 / STEP)]);
        }
    }
    sky_.draw(fb, cam, l, v.sky, v.time);
    if (timing) {
        const int64_t t = clock_us();
        stats.us[10] += t - t_mark;
        t_mark = t;
    }
    scene_.clear();
    const float reach = std::min(DRAW, l.fog1 + 4);
    // Things beyond the near land, drawn over the sky: tall places as silhouettes in the haze, trailheads not yet
    // run (a marker pole with a pennant), meteorites (a faint pillar of light), the job's beam. Those past the far
    // land go first; then the far land; then those on it, unless a far hill stands between.
    const float far = v.far > reach + World::FAR_CELL ? v.far : 0;
    auto hidden = [&](V3 top, float dxz) {  // behind the far land's own rise on the way there
        if (far <= 0 || dxz <= reach) {
            return false;
        }
        const float ux = (top.x - cam.pos.x) / dxz, uz = (top.z - cam.pos.z) / dxz, slope = (top.y - cam.pos.y) / dxz;
        for (float s = reach + 4; s < std::min(dxz, far) - 6; s += 10) {
            const int i = int((cam.pos.x + ux * s + HALF_W) / World::FAR_CELL), j = int((cam.pos.z + uz * s) / World::FAR_CELL);
            if (i >= 0 && j >= 0 && i < World::FAR_NX && j < World::FAR_NZ && w.far_ready(i, j)) {
                if ((w.far_h(i, j) - cam.pos.y) / s > slope) {
                    return true;
                }
            }
        }
        return false;
    };
    auto beyond = [&](float lo, float hi) {  // those between lo and hi (m, across the ground)
        auto band = [&](float dxz) {
            return dxz > lo && dxz <= hi;
        };
        if (v.beacon_on) {
            const V3 bp = v.beacon_at;
            if (band(length(V3{bp.x - cam.pos.x, 0, bp.z - cam.pos.z}))) {
                draw_beacon(fb, cam, w, v, bp);
            }
        }
        View hazy = v;
        hazy.light.fog0 = reach - 6, hazy.light.fog1 = std::max(210.f, far * 1.6f);
        for (int s = 0; s < w.site_count(); ++s) {
            const Site &site = w.site(s);
            if (site.kind != TOWER && site.kind != GIANT && site.kind != ARCH && site.kind != FALLS) {
                continue;
            }
            const float dxz = length(V3{site.p.x - cam.pos.x, 0, site.p.z - cam.pos.z});
            float d;
            if (band(dxz) && dxz < 170 && in_view(cam, site.p + V3{0, 5, 0}, 10, 180, &d) && !hidden(site.p + V3{0, 7, 0}, dxz)) {
                draw_site(fb, cam, w, hazy, s);
            }
        }
        for (int t = 0; t < w.challenge_count(); ++t) {
            const Challenge &ch = w.challenge(t);
            const V3 b = ch.flag[0];
            const float dxz = length(V3{b.x - cam.pos.x, 0, b.z - cam.pos.z});
            float d;
            if (ch.region >= w.open_regions || (v.trails_done >> t & 1) || v.trail == t || !band(dxz) || dxz > 150 ||
                    !in_view(cam, b + V3{0, 3, 0}, 4, 160, &d) || hidden(b + V3{0, 6, 0}, dxz)) {
                continue;
            }
            const int k = int(20 * (1 - (dxz - reach) / (150 - reach))) + 4;
            const V3 top = b + V3{0, 6, 0}, side = norm(cross(V3{0, 1, 0}, cam.fwd));
            const V3 pole[4] = {b - side * 0.25f, b + side * 0.25f, top + side * 0.25f, top - side * 0.25f};
            cam.tint_world(fb, pole, 4, rgb(235, 225, 205), k);
            const V3 pennant[3] = {top, top + side * 2.2f + V3{0, -0.6f, 0}, top + V3{0, -1.3f, 0}};
            cam.tint_world(fb, pennant, 3, rgb(255, 120, 40), k + 4);
        }
        for (int i = 0; i < w.landform_count(); ++i) {  // summits: a pole on the top, to head for
            const V3 b = w.summit(i);
            const float dxz = length(V3{b.x - cam.pos.x, 0, b.z - cam.pos.z});
            float d;
            if (w.landform(i).region >= w.open_regions || !band(dxz) || dxz > 400 || !in_view(cam, b + V3{0, 4, 0}, 6, 410, &d) ||
                    hidden(b + V3{0, 7, 0}, dxz)) {
                continue;
            }
            const int k = int(18 * (1 - (dxz - reach) / (400 - reach))) + 5;
            const float wd = std::max(0.25f, 0.004f * dxz);
            const V3 top = b + V3{0, 7.5f, 0}, side = norm(cross(V3{0, 1, 0}, cam.fwd));
            const V3 pole[4] = {b - side * wd, b + side * wd, top + side * wd, top - side * wd};
            cam.tint_world(fb, pole, 4, rgb(240, 236, 228), k);
            const V3 pennant[3] = {top, top + side * (2.6f + 0.01f * dxz) + V3{0, -0.7f, 0}, top + V3{0, -1.5f - 0.004f * dxz, 0}};
            cam.tint_world(fb, pennant, 3, (v.summits_done >> i & 1) ? rgb(90, 200, 100) : rgb(80, 150, 255), k + 6);
        }
        for (int i = 0; v.meteors && i < MAX_METEORS; ++i) {  // a column a few pixels wide, a brighter core, a glow where it stands
            const Meteorite &m = v.meteors[i];
            const float dxz = m.on ? length(V3{m.p.x - cam.pos.x, 0, m.p.z - cam.pos.z}) : 0;
            if (!m.on || !band(dxz) || dxz >= 420 || hidden(m.p + V3{0, 20, 0}, dxz)) {
                continue;
            }
            const V3 across = norm(cross(V3{0, 1, 0}, cam.fwd));
            const V3 side = across * std::max(0.9f, 0.012f * dxz), core = across * std::max(0.3f, 0.004f * dxz);
            const int k = int((10 + 14 * v.dusk) * (1 - dxz / 420));
            for (int sg = 0; sg < 8 && k > 0; ++sg) {
                const float y0 = float(sg) * 8, y1 = y0 + 8;
                const V3 q[4] = {m.p - side + V3{0, y0, 0}, m.p + side + V3{0, y0, 0}, m.p + side * 0.8f + V3{0, y1, 0}, m.p - side * 0.8f + V3{0, y1, 0}};
                cam.tint_world(fb, q, 4, rgb(150, 130, 255), std::max(1, k - 2 * sg));
                const V3 c[4] = {m.p - core + V3{0, y0, 0}, m.p + core + V3{0, y0, 0}, m.p + core + V3{0, y1, 0}, m.p - core + V3{0, y1, 0}};
                cam.tint_world(fb, c, 4, rgb(225, 215, 255), std::max(1, k - 3 * sg));
            }
            if (v.dusk > 0.3f) {
                cam.glow_at(fb, m.p + V3{0, 1, 0}, std::max(1.5f, 0.02f * dxz), rgb(90, 75, 170), 0.3f, 16);
            }
        }
    };
    if (far > 0) {
        w.far_budget = 1;
        draw_outer(fb, cam, w, v, far - 8, std::min(OUTER_MAX, far + OUTER_EXTRA));
        beyond(far, 1e9f);
        draw_far(fb, cam, w, v, reach - 2, far);
        beyond(reach, far);
    } else {
        beyond(reach, 1e9f);
    }
    if (timing) {
        const int64_t t = clock_us();
        stats.us[10] += t - t_mark;  // (with the sky)
        t_mark = t;
    }
    // the land: 4 m cells far out, the four 2 m cells they hold near the camera
    const int ci = int(floorf(cam.pos.x / (2 * CELL))), cj = int(floorf(cam.pos.z / (2 * CELL)));
    const int R = std::min(BIG_R, int(reach / (2 * CELL)) + 1), G = 2 * BIG_R + 1;
    for (int bj = cj - R; bj <= cj + R; ++bj) {  // which are drawn as their four cells: near ones, and water
        for (int bi = ci - R; bi <= ci + R; ++bi) {
            const float dxz = length(V3{(float(bi) + 0.5f) * 2 * CELL - cam.pos.x, 0, (float(bj) + 0.5f) * 2 * CELL - cam.pos.z});
            bool small = dxz <= NEAR + 2;
            for (int k = 0; k < 4 && !small && dxz <= reach + 6; ++k) {
                small = w.cell(bi * 2 + (k & 1), bj * 2 + (k >> 1)).wet;
            }
            small_[(bj - cj + BIG_R) * G + (bi - ci + BIG_R)] = small;
        }
    }
    auto is_small = [&](int bi, int bj) {
        return std::abs(bi - ci) <= R && std::abs(bj - cj) <= R && small_[(bj - cj + BIG_R) * G + (bi - ci + BIG_R)];
    };
    for (int bj = cj - R; bj <= cj + R; ++bj) {
        for (int bi = ci - R; bi <= ci + R; ++bi) {
            const V3 c{(float(bi) + 0.5f) * 2 * CELL, w.hf.vh(bi * 2 + 1, bj * 2 + 1), (float(bj) + 0.5f) * 2 * CELL};
            const float dxz = length(V3{c.x - cam.pos.x, 0, c.z - cam.pos.z});
            if (dxz > reach + 3) {
                continue;
            }
            float d;
            if (!in_view(cam, c, 2 * CELL * 1.5f, reach, &d)) {
                continue;
            }
            if (!is_small(bi, bj)) {
                const int fan = int(is_small(bi, bj - 1)) | int(is_small(bi + 1, bj)) << 1 | int(is_small(bi, bj + 1)) << 2 | int(is_small(bi - 1, bj)) << 3;
                if (fan) {
                    scene_.add(d, K_FAN, bi, bj * 16 + fan);
                } else {
                    scene_.add(d, K_BIG, bi, bj);
                }
            } else {
                for (int k = 0; k < 4; ++k) {
                    const int i = bi * 2 + (k & 1), j = bj * 2 + (k >> 1);
                    const V3 cc{(float(i) + 0.5f) * CELL, w.hf.vh(i, j), (float(j) + 0.5f) * CELL};
                    float dd;
                    if (in_view(cam, cc, CELL * 1.5f, reach, &dd)) {
                        scene_.add(dd, K_CELL, i, j);
                    }
                }
            }
        }
    }
    // rocks (a cell's own), trees (a 6 m block's own)
    {
        const float rr = std::min(reach, 30.f);
        const int b0x = int(floorf((cam.pos.x - rr) / (CELL * 8))), b1x = int(floorf((cam.pos.x + rr) / (CELL * 8)));
        const int b0z = int(floorf((cam.pos.z - rr) / (CELL * 8))), b1z = int(floorf((cam.pos.z + rr) / (CELL * 8)));
        for (int bj = b0z; bj <= b1z; ++bj) {
            for (int bi = b0x; bi <= b1x; ++bi) {
                const RockBlock &rb = rock_blocks_.get(bi, bj, [&w](int x, int z, RockBlock * b) {
                    b->n = 0;
                    for (int k = 0; k < 64 && b->n < 14; ++k) {
                        if (w.cell(x * 8 + (k & 7), z * 8 + (k >> 3)).rock) {
                            b->cell[b->n++] = uint8_t(k);
                        }
                    }
                });
                for (int k = 0; k < rb.n; ++k) {
                    const int i = bi * 8 + (rb.cell[k] & 7), j = bj * 8 + (rb.cell[k] >> 3);
                    const CellInfo &c = w.cell(i, j);
                    float d;
                    if (c.rock && in_view(cam, c.rk.c, c.rk.r, rr, &d) && (d < 24 || c.rk.r > 0.6f)) {
                        scene_.add(d - c.rk.r * 0.8f, K_ROCK, i, j);
                    }
                }
            }
        }
    }
    // a tree standing between the camera and the truck is left out, so the truck never hides behind one
    P2 truck_px{0, 0};
    float truck_r = 0, truck_z = -1;
    if (v.truck) {
        const V3 tc = cam.to_cam(v.truck->p);
        if (tc.z > 0.5f) {
            truck_px = cam.project(tc), truck_r = 1.9f * cam.focal / tc.z, truck_z = tc.z;
        }
    }
    const int ti = int(floorf(cam.pos.x / (CELL * 3))), tj = int(floorf(cam.pos.z / (CELL * 3))), RB = int(reach / (CELL * 3)) + 1;
    for (int j = tj - RB; j <= tj + RB; ++j) {
        for (int i = ti - RB; i <= ti + RB; ++i) {
            const Tree *t = w.tree(i, j);
            float d;
            if (t && in_view(cam, t->base + V3{0, t->h / 2, 0}, t->h, reach, &d)) {
                const V3 bc = cam.to_cam(t->base);
                if (truck_z > 0 && bc.z > 0.3f && bc.z < truck_z - 1.2f) {
                    const P2 bp = cam.project(bc);
                    const float half = 0.3f * t->h * cam.focal / bc.z;  // about the crown's half width
                    if (fabsf(bp.x - truck_px.x) < half + truck_r && bp.y > truck_px.y - truck_r) {
                        continue;
                    }
                }
                scene_.add(d, K_TREE, i, j);
            }
        }
    }
    for (int s = 0; s < w.site_count(); ++s) {
        const Site &site = w.site(s);
        float d;
        if (in_view(cam, site.p + V3{0, 2, 0}, site.kind == GIANT ? 10.f : 6.f, reach, &d)) {
            scene_.add(d, K_SITE, s);
        }
    }
    for (int k = 0; k < NREGIONS - 1; ++k) {
        const V3 g = w.gate(k);
        float d;
        if (in_view(cam, {g.x, w.hf.ground(g.x, g.z).h + 1.5f, g.z}, 5, reach, &d)) {
            scene_.add(d, K_GATE, k);
        }
    }
    if (v.beacon_on) {
        const V3 bp = v.beacon_at;
        float d;
        if (length(V3{bp.x - cam.pos.x, 0, bp.z - cam.pos.z}) <= reach && in_view(cam, bp + V3{0, 10, 0}, 20, reach, &d)) {
            scene_.add(d, K_BEACON, 0);
        }
    }
    if (v.stranded_on) {
        float d;
        if (in_view(cam, v.stranded + V3{0, 1, 0}, 3, reach, &d)) {
            scene_.add(d, K_STRANDED, 0);
        }
    }
    if (v.meteors) {  // meteorites: near ones in the scene (far ones: their pillars, above)
        for (int i = 0; i < MAX_METEORS; ++i) {
            const Meteorite &m = v.meteors[i];
            if (!m.on) {
                continue;
            }
            const float dxz = length(V3{m.p.x - cam.pos.x, 0, m.p.z - cam.pos.z});
            float d;
            if (dxz <= reach && in_view(cam, m.p, 1.5f, reach, &d)) {
                scene_.add(d, K_METEOR, i);
            }
        }
    }
    if (v.streak >= 0 && v.streak <= 1) {  // a falling star: a bright head and a fading tail across the sky
        const V3 a = cam.pos + v.streak_from * 900, b = cam.pos + v.streak_to * 900;
        const float t = v.streak;
        const V3 head = a + (b - a) * t, tail = a + (b - a) * std::max(0.f, t - 0.25f);
        P2 sh, st;
        if (cam.screen(head, &sh) && cam.screen(tail, &st)) {
            line(fb, st.x, st.y, sh.x, sh.y, rgb(200, 200, 255));
            line(fb, st.x, st.y + 1, sh.x, sh.y + 1, rgb(140, 140, 220));
            dot_px(fb, sh.x - 1, sh.y - 1, rgb(255, 255, 255), 3);
        }
    }
    for (int i = 0; i < World::CRATES; ++i) {  // crates not yet found
        float d;
        if (v.crates_found >> i & 1) {
            continue;
        }
        if (in_view(cam, w.crate(i) + V3{0, 0.3f, 0}, 0.6f, std::min(reach, 26.f), &d)) {
            scene_.add(d, K_CRATE, i);
        } else if (in_view(cam, w.crate(i) + V3{0, 0.5f, 0}, 0.6f, 70, &d) && d > 26) {  // farther: now and then a glint off it
            scene_.add(d, K_CRATE, i, 1);
        }
    }
    for (int i = 0; v.animals && i < MAX_ANIMALS; ++i) {  // wildlife
        float d;
        if (v.animals[i].on && in_view(cam, v.animals[i].p + V3{0, 0.5f, 0}, 1.2f, reach, &d)) {
            scene_.add(d, K_ANIMAL, i);
        }
    }
    for (int i = 0; i < w.landform_count(); ++i) {  // the summits' cairns
        float d;
        if (w.landform(i).region < w.open_regions && in_view(cam, w.summit(i) + V3{0, 2, 0}, 3, reach, &d)) {
            scene_.add(d, K_SUMMIT, i);
        }
    }
    for (int t = 0; t < w.challenge_count(); ++t) {  // trailheads, and the next flags of the trail under way
        const Challenge &ch = w.challenge(t);
        const int first = v.trail == t ? std::max(1, v.trail_next) : 0, last = v.trail == t ? std::min(ch.n - 1, v.trail_next + 3) : 0;
        for (int f = first; f <= last; ++f) {
            float d;
            if (in_view(cam, ch.flag[f] + V3{0, 1.2f, 0}, 2.5f, reach, &d)) {
                scene_.add(d, K_FLAG, t, f);
            }
        }
    }
    // the truck, and effects and weather at their own depth: those nearer than
    // the truck's middle go after it (in front), the rest before it
    float truck_d = -1e9f, truck_key = -1e9f;
    FxView fv;
    fv.light = light_screen(cam, l.sun);
    if (v.truck) {
        truck_d = cam.to_cam(v.truck->p).z;
        truck_key = truck_d - 2.6f;
        if (truck_d > 0.5f) {
            const P2 ts = cam.project(cam.to_cam(v.truck->p + v.truck->by * 0.5f));
            fv.avoid_x = ts.x, fv.avoid_y = ts.y, fv.avoid_r = 2.2f * cam.focal / truck_d, fv.avoid_depth = truck_d;
        }
        scene_.add(truck_key, K_TRUCK, 0);
    }
    auto fx_key = [&](float d) {
        return v.truck && d < truck_d ? std::min(d, truck_key - 0.001f) : d;
    };
    const float tx = (cam.cx + 6) / cam.focal;
    if (v.fx) {
        for (int k = 0; k < v.fx->count(); ++k) {
            const V3 c = cam.to_cam(v.fx->bit(k).p);
            if (c.z > 0.35f && c.z < reach && fabsf(c.x) < c.z * tx + 3 && fabsf(c.y) < c.z * tx + 3) {
                scene_.add(fx_key(c.z), K_FX, k);
            }
        }
    }
    if (v.air) {
        for (int k = 0; k < std::min(v.motes, v.air->count()); ++k) {
            const V3 c = cam.to_cam(v.air->pos(k));
            if (c.z > 1.2f && fabsf(c.x) < c.z * tx + 1 && fabsf(c.y) < c.z * tx + 1) {
                scene_.add(fx_key(c.z), K_MOTE, k);
            }
        }
    }
    scene_.sort();
    if (v.tracks) {
        v.tracks->index(CELL);
    }
    if (v.splats) {
        v.splats->index(CELL);
    }
    if (v.ripples) {
        v.ripples->index(CELL);
    }
    stats.items = scene_.size();
    if (timing) {
        t_mark = clock_us();
    }
    for (int n = 0; n < scene_.size(); ++n) {
        const SceneItem &it = scene_[n];
        if (timing && n > 0) {
            const int64_t t = clock_us();
            stats.us[stat_slot(scene_[n - 1].kind)] += t - t_mark;
            t_mark = t;
        }
        switch (it.kind) {
        case K_CELL: {
            const float dist = length(V3{(float(it.a) + 0.5f) * CELL - cam.pos.x, 0, (float(it.b) + 0.5f) * CELL - cam.pos.z});
            draw_cell(fb, cam, w, v, it.a, it.b, dist);
            ++stats.cells;
            break;
        }
        case K_FAN:
        case K_BIG: {
            const int bj = it.kind == K_FAN ? (it.b >> 4) : it.b;  // (a fan carries its sides in the low bits)
            draw_big(fb, cam, w, v, it.a, bj, length(V3{(float(it.a) + 0.5f) * 2 * CELL - cam.pos.x, 0, (float(bj) + 0.5f) * 2 * CELL - cam.pos.z}),
                     it.kind == K_FAN ? (it.b & 15) : 0);
        }
        ++stats.big;
        break;
        case K_ROCK:
            draw_rock(fb, cam, l, w.cell(it.a, it.b).rk, it.depth);
            break;
        case K_TREE: {
            const Tree *t = w.tree(it.a, it.b);
            if (t) {
                draw_tree(fb, cam, w, v, *t, it.depth);
            }
            break;
        }
        case K_SITE:
            draw_site(fb, cam, w, v, it.a);
            break;
        case K_GATE:
            draw_gate(fb, cam, w, v, it.a);
            break;
        case K_BEACON:
            draw_beacon(fb, cam, w, v, v.beacon_at);
            break;
        case K_STRANDED:
            draw_stranded(fb, cam, w, v);
            break;
        case K_FLAG:
            draw_flag(fb, cam, w, v, it.a, it.b, it.depth);
            break;
        case K_SUMMIT:
            draw_summit(fb, cam, w, v, it.a, it.depth);
            break;
        case K_ANIMAL:
            draw_animal(fb, cam, v, v.animals[it.a], it.depth);
            break;
        case K_METEOR:
            draw_meteor(fb, cam, w, v, it.a, it.depth);
            break;
        case K_CRATE:
            if (it.b) {  // a far one: only its glint, every few seconds by day
                const float t = fmodf(v.time * 0.35f + float(it.a) * 0.37f, 1.f);
                P2 s;
                if (t < 0.07f && v.dusk < 0.5f && cam.screen(w.crate(it.a) + V3{0, 0.8f, 0}, &s)) {
                    const int r = t < 0.035f ? 3 : 2;
                    const uint16_t g = rgb(255, 250, 225);
                    line(fb, s.x - r, s.y, s.x + r, s.y, g);
                    line(fb, s.x, s.y - r, s.x, s.y + r, g);
                }
            } else {
                draw_crate(fb, cam, w, v, it.a, it.depth);
            }
            break;
        case K_FX:
            v.fx->draw(fb, cam, l, it.a, fv);
            break;
        case K_MOTE:
            v.air->draw(fb, cam, l, it.a, v.mote, v.time);
            break;
        case K_TRUCK:
            if (v.truck_model && v.look) {
                v.truck_model->draw(fb, cam, l, *v.truck, *v.look, w, v.mask);
            }
            break;
        default:
            break;
        }
    }
    if (timing && scene_.size() > 0) {
        stats.us[stat_slot(scene_[scene_.size() - 1].kind)] += clock_us() - t_mark;
    }
    if (st) {
        *st = stats;
    }
}

}  // namespace rb
}  // namespace games
