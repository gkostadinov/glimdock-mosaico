// SPDX-License-Identifier: Apache-2.0
// Tiltway: roll a glass marble along a course of floating stone tiles at
// dusk, against the clock. Ramps, narrow bridges, gaps to hop, tiles that
// crumble, ice, boost pads, bumper posts and moving platforms come in as the
// stages go by; each gate adds time. The world leans with the board. Drawn
// with the shared engine (games_3d.h): the tiles are boxes far rows first,
// and the marble is shaded per pixel, with a swirl that rolls with it.
#include <stdio.h>
#include <string.h>

#include "games_3d.h"

namespace games {
namespace {

constexpr int COLS = 9, RING = 64, AHEAD = 20, GATE_EVERY = 40;
constexpr float R = 0.3f;        // the marble
constexpr float G = 16;          // gravity
constexpr float ACC = 8;         // a full tilt's push
constexpr float HOP = 5.4f;      // a hop's lift
constexpr float THICK = 0.7f;    // a tile's slab
constexpr float MOVE_W = 1.25f;  // moving rows' pace
constexpr uint32_t FOG = 0xE89A86;

enum Kind : uint8_t { NONE, FLOOR, CRUMBLE, ICE, BOOST, MOVER, GATE };

struct Tile {
    uint8_t kind = NONE;
    int8_t h0 = 0, h1 = 0;  // heights at the near and far edge, in quarters
    bool gem = false, post = false;
    float crumble = -1;     // seconds since the marble rolled onto it (-1: not yet)
};
struct Row {
    Tile t[COLS];
    float amp = 0, phase = 0;  // a moving row: sideways by amp * sin(time * MOVE_W + phase)
    int center = COLS / 2;     // the path's middle column (respawns, the pilot)
    int index = -1;            // the row's number along the course
    bool gate = false;
};

// sections of course, made row by row
enum Section { STRAIGHT, WIND, RAMP_UP, RAMP_DOWN, DROP, BRIDGE, GAP, CRUMBLES, BUMPERS, ICY, MOVERS, BOOSTS, SECTIONS };

// a gem: an octahedron that spins
const V3 GEM_V[6] = {{0, 0.22f, 0}, {0.14f, 0, 0}, {0, 0, 0.14f}, {-0.14f, 0, 0}, {0, 0, -0.14f}, {0, -0.22f, 0}};
const uint8_t GEM_T[8][3] = {{0, 1, 2}, {0, 2, 3}, {0, 3, 4}, {0, 4, 1}, {5, 2, 1}, {5, 3, 2}, {5, 4, 3}, {5, 1, 4}};
const uint32_t GEM_C[8] = {0x9AF8FF, 0x5AD8FF, 0x9AF8FF, 0x5AD8FF, 0x2A90D8, 0x3AA8E8, 0x2A90D8, 0x3AA8E8};

// islands far off in the dusk, for depth (x, y, z ahead, half width, depth below)
const float ISLES[5][5] = {{-38, 3, 70, 7, 6}, {-14, 9, 95, 4, 4}, {22, 1, 80, 9, 7}, {46, 7, 110, 5, 5}, {6, -6, 60, 3, 3}};

class Tiltway final : public Game {
public:
    Tiltway()
    {
        // the sky by height: deep violet overhead, peach at the horizon, the
        // abyss under the course
        for (int i = 0; i < 64; ++i) {
            const float t = float(i) / 63;  // 0 low .. 1 high
            uint32_t c;
            if (t < 0.5f) {
                const float k = t / 0.5f;
                c = lerp(0x120A24, 0x6A3A62, k * k);
                c = lerp(c, FOG, smoothstep(0.75f, 1.0f, k));
            } else {
                const float k = (t - 0.5f) / 0.5f;
                c = lerp(lerp(FOG, 0xB45A8A, smoothstep(0, 0.35f, k)), 0x1C1446, smoothstep(0.2f, 1, k));
            }
            sky_[i] = hex(c);
        }
    }

    void reset(uint32_t seed, bool demo) override
    {
        rng_ = Rng(seed);
        demo_ = demo, over_ = false, score_ = 0, events_ = 0;
        for (Row &r : ring_) {
            r = Row{};
        }
        gen_ = Gen{};
        made_ = 0;
        time_ = 0, left_ = 35, warn_ = 0, lost_ = 0, flash_ = 0, banner_ = 0;
        marbles_ = 3, stage_ = 1, gems_ = 0, best_row_ = 2, gate_row_ = 0, fell_at_ = -99, fails_ = 0;
        p_ = {0, R, 2.5f}, v_ = {0, 0, 0};
        ground_ = true, last_slope_ = 0, floor_y_ = 0;
        lean_x_ = lean_y_ = 0;
        for (int i = 0; i < 9; ++i) {
            m_[i] = i % 4 == 0 ? 1.0f : 0.0f;
        }
        cam_x_ = 0, cam_y_ = 0, cam_z_ = p_.z;
        sparks_.clear();
        make_rows();
    }

    void step(float dt, const Input &input) override
    {
        if (over_) {
            return;
        }
        dt = std::min(dt, 0.1f);
        const Input in = demo_ || bot_ ? autopilot() : input;
        // the world leans with the stick (the camera rolls a little)
        const float k = 1 - expf(-dt * 6);
        lean_x_ += (in.x - lean_x_) * k, lean_y_ += (in.y - lean_y_) * k;
        flash_ = std::max(0.0f, flash_ - dt), banner_ = std::max(0.0f, banner_ - dt);
        if (lost_ > 0) {  // falling away; then back on the course
            lost_ -= dt;
            time_ += dt;
            v_.y -= G * dt;
            p_ = p_ + v_ * dt;
            if (lost_ <= 0) {
                respawn();
            }
        } else {
            const bool hop = in.action && ground_;
            if (hop) {
                v_.y = HOP;
                ground_ = false;
                p_.y += 0.02f;
            }
            constexpr int SUB = 4;
            for (int i = 0; i < SUB; ++i) {
                physics(dt / SUB, in);
            }
            if (p_.y < floor_y_ - 5) {
                lose();
            }
        }
        roll(dt);
        // crumbling tiles go on crumbling
        for (Row &r : ring_) {
            for (Tile &t : r.t) {
                if (t.crumble >= 0 && t.crumble < 3) {
                    t.crumble += dt;
                }
            }
        }
        // progress, gates, gems
        const int row = int(floorf(p_.z));
        if (row > best_row_ && lost_ <= 0) {
            score_ += 10 * stage_ * (row - best_row_);
            best_row_ = row;
        }
        if (Row *r = row_at(row); r && r->gate && row > gate_row_ && lost_ <= 0) {
            gate_row_ = row;
            ++stage_;
            const float bonus = std::max(14.0f, 26.0f - 2.0f * float(stage_));
            left_ = std::min(60.0f, left_ + bonus);
            score_ += 250 * stage_;
            banner_ = 1.6f;
            events_ |= EV_LEVEL;
            sparks_.burst({p_.x, p_.y + 1.2f, float(row) + 0.5f}, 40, 4, hex(0xFFD27A), 1.0f, 0.12f, rng_);
        }
        collect();
        make_rows();
        sparks_.step(dt, {0, -6, 0});
        // the clock
        if (!demo_) {
            left_ -= dt;
            warn_ -= dt;
            if (left_ < 6 && warn_ <= 0) {
                warn_ = 1;
                events_ |= EV_WARN;
            }
            if (left_ <= 0) {
                left_ = 0;
                end("Out of time");
            }
        }
    }

    void render(uint16_t *fb) override;

    void hud(Hud *h) const override
    {
        h->score = score_;
        h->meter = clampf(left_ / 40, 0, 1);
        h->meter_color = left_ < 6 ? 0xFF5A6A : 0xFFC46A;
        h->meter_name = "Time";
        h->meter2 = float(marbles_) / 3;
        h->meter2_color = 0x7ADCFF;
        h->meter2_name = "Marbles";
        h->stage = stage_;
        if (banner_ > 0) {
            snprintf(h->line, sizeof(h->line), "Gate! Stage %d · +time", stage_);
        } else {
            snprintf(h->line, sizeof(h->line), "Stage %d · %d %s", stage_, gems_, gems_ == 1 ? "gem" : "gems");
        }
    }
    const char *ending() const override
    {
        return ending_;
    }
    void profile(char *out, int capacity) override
    {
        prof_.report(out, capacity);
    }

private:
    struct Gen {
        int row = 0;         // the next row to make
        int center = COLS / 2, width = 5, height = 0;  // the path, height in quarters
        int section = STRAIGHT, left = 8, gates = 0;
        int shift = 0;       // a winding section's next step
        int gap = 0;         // a gap section's empty rows (after a run-up)
        bool landing = false;  // after a gap: a plain straight to land on
    };

    static uint32_t lerp(uint32_t a, uint32_t b, float k)
    {
        const auto ch = [&](int s) {
            return uint32_t(mixf(float((a >> s) & 255), float((b >> s) & 255), clampf(k, 0, 1))) << s;
        };
        return ch(16) | ch(8) | ch(0);
    }

    Row *row_at(int ri)
    {
        Row &r = ring_[((ri % RING) + RING) % RING];
        return r.index == ri ? &r : nullptr;
    }
    const Row *row_at(int ri) const
    {
        return const_cast<Tiltway *>(this)->row_at(ri);
    }
    float offset(const Row &r) const
    {
        return r.amp != 0 ? r.amp * sinf(time_ * MOVE_W + r.phase) : 0;
    }
    static float col_x(int c)
    {
        return float(c) - float(COLS) * 0.5f;  // the tile's left edge
    }
    static bool solid(const Tile &t)
    {
        return t.kind != NONE && t.crumble < 0.7f;
    }
    // The tile under a world point (null: none, or crumbled away).
    Tile *tile_at(float x, float z, Row **row = nullptr)
    {
        Row *r = row_at(int(floorf(z)));
        if (!r) {
            return nullptr;
        }
        const int c = int(floorf(x - offset(*r) + float(COLS) * 0.5f));
        if (c < 0 || c >= COLS || !solid(r->t[c])) {
            return nullptr;
        }
        if (row) {
            *row = r;
        }
        return &r->t[c];
    }
    static float top(const Tile &t, float z)
    {
        const float f = z - floorf(z);
        return (float(t.h0) + float(t.h1 - t.h0) * f) * 0.25f;
    }

    // ---- the course ------------------------------------------------------------------------
    void make_rows()
    {
        const int want = int(floorf(p_.z)) + AHEAD + 2;
        while (gen_.row <= want) {
            make_row(gen_.row++);
        }
    }

    void next_section()
    {
        const int st = gen_.gates;  // gates made so far: how hard
        Gen &g = gen_;
        if (g.landing) {
            g.landing = false;
            g.section = STRAIGHT, g.width = std::max(3, g.width), g.left = 3;
            return;
        }
        for (int tries = 0; tries < 20; ++tries) {
            const int s = rng_.below(SECTIONS);
            const int need[SECTIONS] = {0, 0, 0, 0, 0, 1, 1, 1, 0, 2, 2, 0};
            if (st < need[s] || s == g.section) {
                continue;
            }
            g.section = s;
            break;
        }
        const int narrow = std::min(3, st / 2);
        switch (g.section) {
        case STRAIGHT:
            g.width = std::max(2, 5 - narrow + rng_.below(2)), g.left = 5 + rng_.below(5);
            break;
        case WIND:
            g.width = std::max(2, 3 - narrow / 2), g.left = 8 + rng_.below(4);
            break;
        case RAMP_UP:
        case RAMP_DOWN:
            g.width = std::max(2, 4 - narrow), g.left = 4;
            if (g.section == RAMP_DOWN && g.height < -6) {
                g.section = RAMP_UP;
            } else if (g.section == RAMP_UP && g.height > 10) {
                g.section = RAMP_DOWN;
            }
            break;
        case DROP:
            g.left = 1;
            if (g.height < -8) {
                g.section = RAMP_UP, g.left = 4;
            }
            break;
        case BRIDGE:
            g.width = 1, g.left = 5 + rng_.below(3) + std::min(3, st);
            break;
        case GAP:
            g.width = std::max(g.width, 3), g.gap = st >= 4 ? 2 : 1, g.left = 3 + g.gap;
            g.landing = true;
            break;
        case CRUMBLES:
            g.width = std::max(2, 3 - narrow / 2), g.left = 5 + rng_.below(3);
            break;
        case BUMPERS:
            g.width = 5, g.center = std::clamp(g.center, 2, COLS - 3), g.left = 6 + rng_.below(3);
            break;
        case ICY:
            g.width = std::max(3, 4 - narrow / 2), g.left = 6 + rng_.below(3);
            break;
        case MOVERS:
            g.center = COLS / 2, g.left = 4 + rng_.below(3);
            break;
        default:  // BOOSTS
            g.width = std::max(3, g.width), g.left = 1;
            break;
        }
        g.shift = 0;
    }

    void lay(Row &r, int kind, int h0, int h1)
    {
        const int c0 = gen_.center - (gen_.width - 1) / 2;
        for (int c = c0; c < c0 + gen_.width; ++c) {
            if (c >= 0 && c < COLS) {
                r.t[c].kind = uint8_t(kind);
                r.t[c].h0 = int8_t(h0), r.t[c].h1 = int8_t(h1);
            }
        }
        r.center = std::clamp(gen_.center, 0, COLS - 1);
    }

    void make_row(int ri)
    {
        Row &r = ring_[((ri % RING) + RING) % RING];
        r = Row{};
        r.index = ri;
        Gen &g = gen_;
        if (ri < 8) {  // the start: wide and flat
            g.width = 5;
            lay(r, FLOOR, g.height, g.height);
            return;
        }
        if (ri % GATE_EVERY == 0) {  // a gate, and a rest after it
            ++g.gates;
            const int w = g.width;
            g.width = 7, g.center = COLS / 2;
            lay(r, GATE, g.height, g.height);
            r.gate = true;
            g.width = std::max(w, 4);
            g.section = STRAIGHT, g.left = 3;
            return;
        }
        if (g.left <= 0) {
            next_section();
        }
        --g.left;
        const int half = (g.width - 1) / 2;
        g.center = std::clamp(g.center, half, COLS - 1 - g.width / 2);
        switch (g.section) {
        case STRAIGHT:
        case BRIDGE:
            lay(r, FLOOR, g.height, g.height);
            if (rng_.f() < (g.section == BRIDGE ? 0.5f : 0.22f)) {
                const int c = g.section == BRIDGE ? g.center : g.center - half + rng_.below(g.width);
                r.t[std::clamp(c, 0, COLS - 1)].gem = true;
            }
            break;
        case WIND:
        case ICY:
            if (++g.shift % 2 == 0) {
                const int d = rng_.below(2) ? 1 : -1;
                g.center = std::clamp(g.center + d, half, COLS - 1 - g.width / 2);
            }
            lay(r, g.section == ICY ? ICE : FLOOR, g.height, g.height);
            if (rng_.f() < 0.18f) {
                r.t[g.center].gem = true;
            }
            break;
        case RAMP_UP:
            lay(r, FLOOR, g.height, g.height + 1);
            ++g.height;
            break;
        case RAMP_DOWN:
            lay(r, FLOOR, g.height, g.height - 1);
            --g.height;
            break;
        case DROP:
            g.height -= 2 + rng_.below(3);
            lay(r, FLOOR, g.height, g.height);
            break;
        case GAP:
            if (g.left >= g.gap) {  // the run-up; then nothing: hop it
                lay(r, FLOOR, g.height, g.height);
            }
            break;
        case CRUMBLES:
            lay(r, CRUMBLE, g.height, g.height);
            if (rng_.f() < 0.3f) {
                r.t[g.center].gem = true;
            }
            break;
        case BUMPERS: {
            lay(r, FLOOR, g.height, g.height);
            // at most two posts a row, never side by side: a way through stays open
            int placed = 0;
            for (int c = g.center - 2; c <= g.center + 2 && placed < 2; ++c) {
                if (rng_.f() < 0.22f && (c == g.center - 2 || !r.t[c - 1].post)) {
                    r.t[c].post = true;
                    ++placed;
                }
            }
            if (rng_.f() < 0.3f) {
                const int c = g.center - 2 + rng_.below(5);
                if (!r.t[c].post) {
                    r.t[c].gem = true;
                }
            }
            break;
        }
        case MOVERS: {
            // one platform three wide for the whole section, sliding as one
            const int w = g.width;
            g.width = 3;
            lay(r, MOVER, g.height, g.height);
            g.width = w;
            r.amp = 2.0f;
            r.phase = float(g.gates) * 1.7f;
            if (rng_.f() < 0.25f) {
                r.t[g.center].gem = true;
            }
            break;
        }
        default:  // BOOSTS
            lay(r, BOOST, g.height, g.height);
            break;
        }
        ++made_;
    }

    // ---- the marble ------------------------------------------------------------------------
    void physics(float h, const Input &in)
    {
        Row *row = nullptr;
        Tile *under = tile_at(p_.x, p_.z, &row);
        float ground = under ? top(*under, p_.z) : -1e9f;
        const float bottom = p_.y - R;
        if (ground_ && (!under || ground < bottom - 0.15f)) {  // over an edge or a step
            ground_ = false;
            v_.y = last_slope_ * v_.z;
        }
        float ax = in.x * ACC, az = in.y * ACC;
        if (ground_) {
            const float slope = float(under->h1 - under->h0) * 0.25f;
            const bool ice = under->kind == ICE;
            const float grip = ice ? 0.4f : 1.0f, drag = ice ? 0.1f : 0.9f;
            ax *= grip, az *= grip;
            az -= G * slope / (1 + slope * slope);
            v_.x -= v_.x * drag * h, v_.z -= v_.z * drag * h;
            if (under->kind == BOOST) {
                v_.z += 16 * h;
            }
            if (under->kind == CRUMBLE && under->crumble < 0) {
                under->crumble = 0;
            }
            last_slope_ = slope;
            floor_y_ = ground;
            // a moving row carries the marble
            if (row && row->amp != 0) {
                p_.x += row->amp * (sinf((time_ + h) * MOVE_W + row->phase) - sinf(time_ * MOVE_W + row->phase));
            }
        } else {
            ax *= 0.35f, az *= 0.35f;
            v_.y -= G * h;
        }
        v_.x += ax * h, v_.z += az * h;
        const float speed = sqrtf(v_.x * v_.x + v_.z * v_.z), cap = under && under->kind == BOOST ? 11.0f : 8.0f;
        if (speed > cap) {
            v_.x *= cap / speed, v_.z *= cap / speed;
        }
        time_ += h;
        // sideways, then along: a tile's side above the marble stops it
        const float dx = v_.x * h, dz = v_.z * h;
        if (dx != 0) {
            if (wall(p_.x + dx + (dx > 0 ? R : -R) * 0.8f, p_.z)) {
                v_.x *= -0.4f;
            } else {
                p_.x += dx;
            }
        }
        if (dz != 0) {
            if (wall(p_.x, p_.z + dz + (dz > 0 ? R : -R) * 0.8f)) {
                v_.z *= -0.4f;
            } else {
                p_.z += dz;
            }
        }
        posts();
        // up and down
        under = tile_at(p_.x, p_.z, &row);
        ground = under ? top(*under, p_.z) : -1e9f;
        if (ground_) {
            if (under && ground <= p_.y - R + 0.32f) {
                p_.y = ground + R;
            }
        } else {
            p_.y += v_.y * h;
            const float b = p_.y - R;
            if (under && v_.y <= 0 && b <= ground && b > ground - 0.4f) {
                p_.y = ground + R;
                if (v_.y < -6) {
                    v_.y *= -0.3f;  // a little bounce off a hard landing
                } else {
                    v_.y = 0;
                    ground_ = true;
                }
            }
        }
    }

    bool wall(float x, float z)
    {
        const Tile *t = tile_at(x, z);
        if (!t) {
            return false;
        }
        const float tp = top(*t, z);
        return p_.y - R < tp - 0.3f && p_.y + R > tp - THICK - 0.1f;
    }

    void posts()
    {
        const int r0 = int(floorf(p_.z));
        for (int ri = r0 - 1; ri <= r0 + 1; ++ri) {
            Row *r = row_at(ri);
            if (!r) {
                continue;
            }
            for (int c = 0; c < COLS; ++c) {
                const Tile &t = r->t[c];
                if (!t.post || !solid(t)) {
                    continue;
                }
                const float px = col_x(c) + 0.5f + offset(*r), pz = float(ri) + 0.5f;
                const float dx = p_.x - px, dz = p_.z - pz, d2 = dx * dx + dz * dz, reach = R + 0.24f;
                if (d2 >= reach * reach || p_.y - R > top(t, pz) + 0.9f) {
                    continue;
                }
                const float d = sqrtf(std::max(d2, 1e-6f)), nx = dx / d, nz = dz / d;
                p_.x = px + nx * reach, p_.z = pz + nz * reach;
                const float vn = v_.x * nx + v_.z * nz;
                if (vn < 0) {  // a bumper: back out faster than it came
                    v_.x -= 2.3f * vn * nx, v_.z -= 2.3f * vn * nz;
                    const float out = v_.x * nx + v_.z * nz;
                    if (out < 3) {
                        v_.x += (3 - out) * nx, v_.z += (3 - out) * nz;
                    }
                    events_ |= EV_POWER;
                    bumped_ = {px, top(t, pz) + 0.9f, pz};
                    bump_t_ = 0.3f;
                    sparks_.burst(bumped_, 10, 3, hex(0xFF6AB0), 0.4f, 0.08f, rng_);
                }
            }
        }
    }

    // The swirl turns with the roll: rolling without slipping on the ground.
    void roll(float dt)
    {
        bump_t_ = std::max(0.0f, bump_t_ - dt);
        const float wx = v_.z / R, wz = -v_.x / R;  // angular velocity (up x velocity) / radius
        const float ax = wx * dt, az = wz * dt;
        // each axis (a row of m) turned by the spin, small angles: a + (w x a) dt
        float n[9];
        for (int i = 0; i < 3; ++i) {
            const float x = m_[3 * i], y = m_[3 * i + 1], z = m_[3 * i + 2];
            n[3 * i] = x - az * y;
            n[3 * i + 1] = y + az * x - ax * z;
            n[3 * i + 2] = z + ax * y;
        }
        // keep it a rotation: Gram-Schmidt on the rows
        V3 a{n[0], n[1], n[2]}, b{n[3], n[4], n[5]};
        a = norm(a);
        b = norm(b - a * dot(a, b));
        const V3 c = cross(a, b);
        const float out[9] = {a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z};
        memcpy(m_, out, sizeof(m_));
    }

    void collect()
    {
        const int r0 = int(floorf(p_.z));
        for (int ri = r0 - 1; ri <= r0 + 1; ++ri) {
            Row *r = row_at(ri);
            if (!r) {
                continue;
            }
            for (int c = 0; c < COLS; ++c) {
                Tile &t = r->t[c];
                if (!t.gem || !solid(t)) {
                    continue;
                }
                const V3 g{col_x(c) + 0.5f + offset(*r), top(t, float(ri) + 0.5f) + 0.45f, float(ri) + 0.5f};
                const V3 d = g - p_;
                if (dot(d, d) < 0.55f * 0.55f) {
                    t.gem = false;
                    ++gems_;
                    score_ += 100 * stage_;
                    events_ |= EV_PICKUP;
                    sparks_.burst(g, 16, 2.5f, hex(0x9AF8FF), 0.6f, 0.08f, rng_);
                }
            }
        }
    }

    void lose()
    {
        lost_ = 1.0f;
        flash_ = 0.4f;
        events_ |= EV_HIT;
    }

    void respawn()
    {
        if (!demo_ && --marbles_ <= 0) {
            marbles_ = 0;
            end("Out of marbles");
            return;
        }
        // crumbled tiles come back; back along the course to firm ground
        for (Row &r : ring_) {
            for (Tile &t : r.t) {
                t.crumble = -1;
            }
        }
        const int fell = int(floorf(p_.z));
        fails_ = abs(fell - fell_at_) < 4 ? fails_ + 1 : 0;
        fell_at_ = fell;
        const auto firm = [&](int at) {
            const Row *r = row_at(at);
            if (!r || r->amp != 0) {
                return false;
            }
            const Tile &t = r->t[r->center];
            return (t.kind == FLOOR || t.kind == GATE || t.kind == BOOST) && t.h0 == t.h1 && !t.post;
        };
        int ri = std::max(fell - 3, gen_.row - RING + 2);  // a run-up's worth back
        if (demo_ && fails_ >= 2) {
            // the title screen's pilot: on past a spot it keeps falling at
            for (ri = fell + 2; ri < gen_.row - 1 && !firm(ri); ++ri) {
            }
            fails_ = 0;
        } else {
            for (; ri > gen_.row - RING + 1 && !firm(ri); --ri) {
            }
        }
        const Row *r = row_at(ri);
        const int c = r ? r->center : COLS / 2;
        const float y = r ? float(r->t[c].h0) * 0.25f : 0;
        p_ = {col_x(c) + 0.5f, y + R, float(ri) + 0.5f};
        v_ = {0, 0, 0};
        ground_ = true, floor_y_ = y, last_slope_ = 0;
    }

    void end(const char *why)
    {
        over_ = true;
        events_ |= EV_OVER;
        snprintf(ending_, sizeof(ending_), "%s on stage %d", why, stage_);
    }

    // Is there firm ground near x in the row at z? Where (the nearest tile's middle).
    bool floor_near(float z, float x, float *at) const
    {
        const Row *r = row_at(int(floorf(z)));
        if (!r) {
            return false;
        }
        float best = 1e9f;
        for (int c = 0; c < COLS; ++c) {
            if (solid(r->t[c]) && !r->t[c].post) {
                const float cx = col_x(c) + 0.5f + offset(*r);
                if (fabsf(cx - x) < fabsf(best - x)) {
                    best = cx;
                }
            }
        }
        if (best > 1e8f) {
            return false;
        }
        *at = best;
        return true;
    }

    // For the title screen: down the middle of the path, waiting for
    // platforms, hopping the gaps.
    Input autopilot()
    {
        Input in;
        in.absolute = true;
        if (lost_ > 0) {
            return in;
        }
        const Row *here = row_at(int(floorf(p_.z)));
        const Row *next = row_at(int(floorf(p_.z + 1.0f)));
        float tx = p_.x, want = 3.0f;
        // a gap coming: an empty row just ahead (not a platform's), floor past it
        float gap = -1;
        for (float d = 0.5f; d <= 2.5f; d += 0.5f) {
            const Row *r = row_at(int(floorf(p_.z + d)));
            float at;
            if (!r || r->amp != 0) {
                break;
            }
            if (!floor_near(p_.z + d, p_.x, &at)) {
                gap = d;
                break;
            }
        }
        if (gap > 0 && floor_near(p_.z + gap + 1.5f, p_.x, &tx)) {
            want = 5.2f;  // run at it and hop at the edge
            if (ground_ && !tile_at(p_.x, p_.z + 0.45f)) {
                in.action = true;
            }
        } else if (floor_near(p_.z + 0.9f + std::max(0.0f, v_.z) * 0.15f, p_.x, &tx)) {
            if (here && here->amp != 0 && next && next->amp == 0 && fabsf(tx - p_.x) > 0.6f) {
                // riding a platform: wait until the way off lines up
                tx = col_x(here->center) + 0.5f + offset(*here), want = 0;
            }
        } else if (next && next->amp != 0) {
            want = -0.5f;  // a platform not here yet
        }
        const Tile *t = tile_at(p_.x, p_.z);
        const bool ice = t && t->kind == ICE;
        if (ice) {
            want = std::min(want, 1.5f);  // ice: crawl, it barely grips
        } else if (t && t->kind == CRUMBLE) {
            want = std::min(want, 2.4f);
        }
        if (here && here->t[here->center].post) {
            want = std::min(want, 2.6f);
        }
        // steer round posts just ahead
        if (const Row *r = row_at(int(floorf(p_.z + 0.9f)))) {
            for (int c = 0; c < COLS; ++c) {
                if (r->t[c].post && fabsf(col_x(c) + 0.5f - tx) < 0.6f) {
                    tx += (p_.x > col_x(c) + 0.5f ? 0.75f : -0.75f);
                }
            }
        }
        in.x = clampf((tx - p_.x) * 1.8f - v_.x * (ice ? 2.2f : 0.8f), -1, 1);
        in.y = clampf((want - v_.z) * 0.6f, -1, 1);
        return in;
    }

    void draw_tile(uint16_t *fb, const Row &r, int c, float ox, float fog);
    void draw_marble(uint16_t *fb);

    Rng rng_;
    Row ring_[RING];
    Gen gen_;
    int made_ = 0;
    float time_ = 0, left_ = 35, warn_ = 0, lost_ = 0, flash_ = 0, banner_ = 0, bump_t_ = 0;
    int marbles_ = 3, stage_ = 1, gems_ = 0, best_row_ = 0, gate_row_ = 0, fell_at_ = -99, fails_ = 0;
    V3 p_{0, R, 2.5f}, v_{0, 0, 0}, bumped_{0, 0, 0};
    bool ground_ = true;
    float last_slope_ = 0, floor_y_ = 0, lean_x_ = 0, lean_y_ = 0, cam_x_ = 0, cam_y_ = 0, cam_z_ = 0;
    float m_[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};  // the marble's turn (rows: its axes in the world)
    char ending_[48] = "";
    uint16_t sky_[64];
    Particles sparks_;
    Camera cam_;
    Profile prof_{{"sky", "course"}};
};

void Tiltway::draw_tile(uint16_t *fb, const Row &r, int c, float ox, float fog)
{
    const Tile &t = r.t[c];
    float sink = 0, jx = 0;
    if (t.crumble >= 0) {  // a shiver, then it drops
        jx = sinf(t.crumble * 60) * 0.03f;
        sink = t.crumble > 0.45f ? (t.crumble - 0.45f) * (t.crumble - 0.45f) * 14 : 0;
        if (sink > 12) {
            return;
        }
    }
    const float x0 = col_x(c) + ox + jx, x1 = x0 + 1, z0 = float(r.index), z1 = z0 + 1;
    const float y0 = float(t.h0) * 0.25f - sink, y1 = float(t.h1) * 0.25f - sink, yb = std::min(y0, y1) - THICK;
    uint32_t top_c, side_c;
    const bool odd = ((r.index + c) & 1) != 0;
    switch (t.kind) {
    case CRUMBLE:
        top_c = odd ? 0xC89060 : 0xB47C4C, side_c = 0x6A4428;
        break;
    case ICE:
        top_c = odd ? 0xD8F6FF : 0xBCE8FA, side_c = 0x5A8AB0;
        break;
    case MOVER:
        top_c = odd ? 0x4AD0BE : 0x3AB8A8, side_c = 0x1E6A64;
        break;
    case GATE:
        top_c = odd ? 0xFFDC8A : 0xF0C46A, side_c = 0x8A6A3A;
        break;
    case BOOST:
        top_c = 0x4A5478, side_c = 0x2A3050;
        break;
    default:
        top_c = odd ? 0x9AA6C4 : 0x8894B6, side_c = 0x404868;
        break;
    }
    // sides first: towards the camera, where no neighbour covers them
    const Row *near_row = row_at(r.index - 1);
    const Tile *front = near_row && near_row->amp == 0 && r.amp == 0 ? &near_row->t[c] : nullptr;
    float fbot = yb;
    if (front && solid(*front) && front->crumble < 0 && t.crumble < 0) {
        fbot = std::max(yb, float(front->h1) * 0.25f);
    }
    if (fbot < y0 - 0.01f && cam_.pos.z < z0) {
        const V3 q[4] = {{x0, y0, z0}, {x1, y0, z0}, {x1, fbot, z0}, {x0, fbot, z0}};
        cam_.poly_world(fb, q, 4, shade(side_c, 1.25f, FOG, fog));
    }
    const auto side = [&](int nc, float x) {
        float b0 = yb, b1 = yb;
        if (nc >= 0 && nc < COLS && solid(r.t[nc]) && r.t[nc].crumble < 0 && t.crumble < 0) {
            b0 = std::max(yb, float(r.t[nc].h0) * 0.25f), b1 = std::max(yb, float(r.t[nc].h1) * 0.25f);
        }
        if (b0 < y0 - 0.01f || b1 < y1 - 0.01f) {
            const V3 q[4] = {{x, y0, z0}, {x, y1, z1}, {x, std::min(b1, y1), z1}, {x, std::min(b0, y0), z0}};
            cam_.poly_world(fb, q, 4, shade(side_c, 0.9f, FOG, fog));
        }
    };
    if (cam_.pos.x < x0) {
        side(c - 1, x0);
    } else if (cam_.pos.x > x1) {
        side(c + 1, x1);
    }
    // the top, lit by its slope, and a light edge along the front
    const float lit = t.h1 > t.h0 ? 1.08f : t.h1 < t.h0 ? 0.86f : 1.0f;
    const V3 q[4] = {{x0, y0, z0}, {x1, y0, z0}, {x1, y1, z1}, {x0, y1, z1}};
    cam_.poly_world(fb, q, 4, shade(top_c, lit, FOG, fog));
    cam_.edge_world(fb, q[0], q[1], shade(top_c, 1.3f, FOG, fog));
    if (t.kind == BOOST) {  // a glowing chevron, pulsing
        const float k = 0.7f + 0.3f * sinf(time_ * 10 - z0);
        const float cx = x0 + 0.5f, y = y0 + 0.01f;
        const V3 a[4] = {{cx - 0.35f, y, z0 + 0.25f}, {cx, y, z0 + 0.6f}, {cx, y, z0 + 0.85f}, {cx - 0.35f, y, z0 + 0.5f}};
        const V3 b[4] = {{cx, y, z0 + 0.6f}, {cx + 0.35f, y, z0 + 0.25f}, {cx + 0.35f, y, z0 + 0.5f}, {cx, y, z0 + 0.85f}};
        cam_.poly_world(fb, a, 4, shade(0xFFD040, k, FOG, fog));
        cam_.poly_world(fb, b, 4, shade(0xFFD040, k, FOG, fog));
    } else if (t.kind == ICE) {
        cam_.edge_world(fb, {x0 + 0.2f, y0 + 0.01f, z0 + 0.7f}, {x0 + 0.6f, y1 + 0.01f, z0 + 0.25f}, shade(0xFFFFFF, 1, FOG, fog));
    } else if (t.kind == CRUMBLE) {
        cam_.edge_world(fb, {x0 + 0.15f, y0 + 0.01f, z0 + 0.3f}, {x0 + 0.5f, y0 + 0.01f, z0 + 0.55f}, shade(0x5A3418, 1, FOG, fog));
        cam_.edge_world(fb, {x0 + 0.5f, y0 + 0.01f, z0 + 0.55f}, {x0 + 0.8f, y0 + 0.01f, z0 + 0.4f}, shade(0x5A3418, 1, FOG, fog));
    }
}

void Tiltway::draw_marble(uint16_t *fb)
{
    // its shadow on the tile below
    if (const Tile *t = tile_at(p_.x, p_.z)) {
        const float gy = top(*t, p_.z) + 0.01f;
        if (gy < p_.y) {
            const float s = R * clampf(1.1f - (p_.y - R - gy) * 0.3f, 0.4f, 1.1f);
            V3 ring[8];
            for (int i = 0; i < 8; ++i) {
                const float a = float(i) * TAU / 8;
                ring[i] = {p_.x + cosf(a) * s, gy, p_.z + sinf(a) * s};
            }
            cam_.tint_world(fb, ring, 8, 0, 14);
        }
    }
    P2 c;
    float z;
    if (!cam_.screen(p_, &c, &z)) {
        return;
    }
    const float r = cam_.focal * R / z;
    if (r < 0.8f) {
        return;
    }
    const int x1 = std::max(0, int(c.x - r)), x2 = std::min(W - 1, int(c.x + r));
    const int y1 = std::max(0, int(c.y - r)), y2 = std::min(H - 1, int(c.y + r));
    const V3 light = norm(V3{0.45f, 0.8f, -0.4f});
    const V3 half = norm(light - cam_.fwd);
    const float inv = 1 / r;
    const uint16_t glass = hex(0x2A6AE8), swirl = hex(0xFF7A3A), band = hex(0xFFE8B0);
    for (int y = y1; y <= y2; ++y) {
        const float ny = -(float(y) + 0.5f - c.y) * inv;
        for (int x = x1; x <= x2; ++x) {
            const float nx = (float(x) + 0.5f - c.x) * inv, d2 = nx * nx + ny * ny;
            if (d2 >= 1) {
                continue;
            }
            const float nz = -sqrtf(1 - d2);
            const V3 n = cam_.right * nx + cam_.up * ny + cam_.fwd * nz;  // the surface's normal, in the world
            // in the marble's own frame: the swirl's bands roll with it
            const float lx = m_[0] * n.x + m_[1] * n.y + m_[2] * n.z;
            const float ly = m_[3] * n.x + m_[4] * n.y + m_[5] * n.z;
            const float lz = m_[6] * n.x + m_[7] * n.y + m_[8] * n.z;
            const float diff = std::max(0.0f, dot(n, light));
            float s = std::max(0.0f, dot(n, half));
            s *= s, s *= s, s *= s, s *= s;  // ^16
            const float rim = (1 - fabsf(nz)) * (1 - fabsf(nz));
            uint16_t &px = fb[y * W + x];
            uint16_t col;
            if (fabsf(ly + 0.35f * lx * lz) < 0.2f) {
                col = scale565(swirl, int(8 + 24 * diff));
            } else if (fabsf(lx) < 0.08f) {
                col = scale565(band, int(10 + 22 * diff));
            } else {
                // glass: what is behind shows through, tinted, brighter at the rim
                col = mix565(px, scale565(glass, int(10 + 22 * diff)), 18);
                col = add565(col, scale565(hex(0xFFC0A0), int(rim * 18)));
            }
            px = add565(col, scale565(0xFFFF, int(s * 30)));
        }
    }
}

void Tiltway::render(uint16_t *fb)
{
    prof_.start();
    // the camera: behind and above, following smoothly, leaning with the stick
    if (lost_ <= 0) {
        cam_x_ += (p_.x - cam_x_) * 0.18f;
        cam_y_ += (floor_y_ - cam_y_) * 0.12f;
    }
    const float cz = (lost_ > 0 ? cam_z_ : p_.z);
    cam_z_ = cz;
    cam_.focal = 150;
    cam_.look_at({cam_x_ * 0.85f + p_.x * 0.15f, cam_y_ + 3.1f - lean_y_ * 0.3f, cz - 4.4f}, {cam_x_, cam_y_ + 0.2f, cz + 3.6f},
                 lean_x_ * 0.13f);
    // the sky, by height along the camera's own tilt (the horizon rolls)
    {
        const float inv = 1 / cam_.focal;
        const float ax = cam_.right.y * inv, ay = -cam_.up.y * inv;
        const float c0 = cam_.fwd.y - ax * cam_.cx - ay * cam_.cy;
        constexpr float LO = -0.5f, SPAN = 1.0f;  // the horizon mid-way
        const float k = 63 / SPAN * 65536;
        const int step = int(ax * k);
        for (int y = 0; y < H; ++y) {
            int v = int((c0 + ay * (float(y) + 0.5f) + ax * 0.5f - LO) * k);
            uint16_t *row = fb + y * W;
            for (int x = 0; x < W; ++x, v += step) {
                const int i = v >> 16;
                row[x] = sky_[i < 0 ? 0 : i > 63 ? 63 : i];
            }
        }
        P2 s;
        if (cam_.screen(cam_.pos + V3{30, 22, 300}, &s)) {
            glow(fb, s.x, s.y, 34, hex(0x5A2A10), 0.1f);
            glow(fb, s.x, s.y, 13, hex(0xFFE0B0), 0.75f);
        }
        // islands far off, moving with us (a backdrop)
        for (const auto &is : ISLES) {
            const V3 o{is[0] + cam_x_ * 0.2f, is[1] + cam_y_, cz + is[2]};
            const V3 top4[4] = {{o.x - is[3], o.y, o.z - 2}, {o.x + is[3], o.y, o.z - 2}, {o.x + is[3] * 0.4f, o.y - is[4], o.z},
                {o.x - is[3] * 0.5f, o.y - is[4] * 0.8f, o.z}
            };
            cam_.poly_world(fb, top4, 4, shade(0x5A3A5A, 1, FOG, 0.55f));
            const V3 lid[4] = {{o.x - is[3], o.y, o.z - 2}, {o.x + is[3], o.y, o.z - 2}, {o.x + is[3], o.y + 0.5f, o.z + 2},
                {o.x - is[3], o.y + 0.5f, o.z + 2}
            };
            cam_.poly_world(fb, lid, 4, shade(0x8A6A8A, 1, FOG, 0.5f));
        }
    }
    if (flash_ > 0) {
        const int k = int(flash_ / 0.4f * 12);
        for (int i = 0; i < W * H; ++i) {
            fb[i] = mix565(fb[i], hex(0x200010), k);
        }
    }
    prof_.mark(0);
    // the course, far rows first; in a row, the outer tiles first
    const int far = int(floorf(cz)) + AHEAD, close = int(floorf(cam_.pos.z + 0.2f));
    int marble_row = int(floorf(p_.z));
    if (lost_ <= 0) {
        const Tile *t = tile_at(p_.x, p_.z - 1);
        if (t && top(*t, p_.z - 1) <= p_.y - R + 0.05f) {
            marble_row -= 1;  // the row in front is no higher: draw it first, the marble over it
        }
    }
    marble_row = std::clamp(marble_row, close, far);
    for (int ri = far; ri >= close; --ri) {
        const Row *r = row_at(ri);
        if (r) {
            const float fog = clampf((float(ri) - cz - 7) / 13, 0, 1);
            const float ox = offset(*r);
            int lo = 0, hi = COLS - 1;
            while (lo <= hi) {  // outside in, towards the camera's column
                const float dl = fabsf(col_x(lo) + 0.5f + ox - cam_.pos.x), dh = fabsf(col_x(hi) + 0.5f + ox - cam_.pos.x);
                const int c = dl > dh ? lo++ : hi--;
                if (r->t[c].kind != NONE) {
                    draw_tile(fb, *r, c, ox, fog);
                }
            }
            // what stands on the row: posts, gems, a gate
            for (int c = 0; c < COLS; ++c) {
                const Tile &t = r->t[c];
                if (t.kind == NONE || t.crumble > 1.2f) {
                    continue;
                }
                const float cx = col_x(c) + 0.5f + ox, cz2 = float(ri) + 0.5f, y = top(t, cz2);
                if (t.post) {
                    draw_box(fb, cam_, {cx - 0.17f, y, cz2 - 0.17f}, {cx + 0.17f, y + 0.9f, cz2 + 0.17f}, 0xC03A7A, 0.5f, FOG, fog);
                    const bool lit = bump_t_ > 0 && fabsf(bumped_.x - cx) < 0.1f && fabsf(bumped_.z - cz2) < 0.1f;
                    cam_.glow_at(fb, {cx, y + 0.95f, cz2}, lit ? 0.5f : 0.25f, hex(lit ? 0xFFFFFF : 0xFF6AB0), 0.3f, 14);
                }
                if (t.gem) {
                    Pose pose;
                    pose.pos = {cx, y + 0.45f + 0.06f * sinf(time_ * 3 + float(c)), cz2};
                    pose.yaw = time_ * 2.2f + float(c);
                    MeshStyle style;
                    style.ambient = 0.55f;
                    draw_mesh(fb, cam_, {GEM_V, 6, GEM_T, GEM_C, 8}, pose, style);
                    cam_.glow_at(fb, pose.pos, 0.35f, scale565(hex(0x5AD8FF), 10), 0, 14);
                }
            }
            if (r->gate) {
                int a = 0, b = COLS - 1;
                while (a < COLS && r->t[a].kind == NONE) {
                    ++a;
                }
                while (b > 0 && r->t[b].kind == NONE) {
                    --b;
                }
                const float z = float(ri) + 0.5f, y = float(r->t[a].h0) * 0.25f;
                const float xa = col_x(a) + 0.1f, xb = col_x(b) + 0.9f;
                draw_box(fb, cam_, {xa, y, z - 0.12f}, {xa + 0.24f, y + 2.0f, z + 0.12f}, 0xE8B85A, 0.5f, FOG, fog);
                draw_box(fb, cam_, {xb - 0.24f, y, z - 0.12f}, {xb, y + 2.0f, z + 0.12f}, 0xE8B85A, 0.5f, FOG, fog);
                draw_box(fb, cam_, {xa, y + 2.0f, z - 0.14f}, {xb, y + 2.3f, z + 0.14f}, 0xFFD27A, 0.5f, FOG, fog);
                const float pulse = 0.7f + 0.3f * sinf(time_ * 5);
                for (int i = 0; i < 5; ++i) {
                    cam_.glow_at(fb, {mixf(xa, xb, (float(i) + 0.5f) / 5), y + 2.15f, z - 0.16f}, 0.22f,
                                 scale565(hex(0xFFE0A0), int(26 * pulse)), 0.3f, 10);
                }
            }
        }
        if (ri == marble_row) {
            draw_marble(fb);
        }
    }
    sparks_.draw(fb, cam_);
    prof_.mark(1);
}

}  // namespace

std::unique_ptr<Game> make_tiltway()
{
    return std::make_unique<Tiltway>();
}

}  // namespace games
