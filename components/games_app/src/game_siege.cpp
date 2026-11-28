// SPDX-License-Identifier: Apache-2.0
// Grid Siege: a tank battle on a dark plain, drawn in glowing vector lines
// with hidden lines (black faces, bright edges). Rival tanks hunt the player
// from every side and a radar shows where; skimmers and darts join in later
// stages, and blocks give cover. Turn the board to turn the tank (the
// gyroscope), tilt to drive, tap to fire. Drawn with the shared engine
// (games_3d.h): every solid is a FaceMesh.
#include <stdio.h>
#include <string.h>

#include <vector>

#include "games_3d.h"

namespace games {
namespace {

constexpr float CELL = 14, VIEW = 62, EYE = 0.9f;  // the blocks' grid, how far one sees, the eye's height
constexpr uint32_t GREEN = 0x5CFF7A, DIM = 0x1E7A3A, FOE = 0xFF6A3A, SKIM = 0xFFC040, SHOT = 0xFFE890;

const V3 CUBE_V[8] = {{-1, 0, -1}, {1, 0, -1}, {1, 0, 1}, {-1, 0, 1}, {-1, 2, -1}, {1, 2, -1}, {1, 2, 1}, {-1, 2, 1}};
const uint8_t BOX_F[6][4] = {{0, 1, 2, 3}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
const V3 PYR_V[5] = {{-1.3f, 0, -1.3f}, {1.3f, 0, -1.3f}, {1.3f, 0, 1.3f}, {-1.3f, 0, 1.3f}, {0, 2.4f, 0}};
const uint8_t PYR_F[5][4] = {{0, 1, 2, 3}, {0, 1, 4, 4}, {1, 2, 4, 4}, {2, 3, 4, 4}, {3, 0, 4, 4}};
const V3 TOWER_V[8] = {{-0.7f, 0, -0.7f}, {0.7f, 0, -0.7f}, {0.7f, 0, 0.7f}, {-0.7f, 0, 0.7f},
    {-0.45f, 4.2f, -0.45f}, {0.45f, 4.2f, -0.45f}, {0.45f, 4.2f, 0.45f}, {-0.45f, 4.2f, 0.45f}
};
// a rival tank: a hull and a turret (each convex), the barrel as lines
const V3 HULL_V[8] = {{-0.95f, 0.1f, -1.35f}, {0.95f, 0.1f, -1.35f}, {0.95f, 0.1f, 1.45f}, {-0.95f, 0.1f, 1.45f},
    {-0.75f, 0.62f, -1.1f}, {0.75f, 0.62f, -1.1f}, {0.75f, 0.62f, 1.05f}, {-0.75f, 0.62f, 1.05f}
};
const V3 TURRET_V[8] = {{-0.5f, 0.62f, -0.65f}, {0.5f, 0.62f, -0.65f}, {0.5f, 0.62f, 0.45f}, {-0.5f, 0.62f, 0.45f},
    {-0.36f, 1.0f, -0.5f}, {0.36f, 1.0f, -0.5f}, {0.36f, 1.0f, 0.3f}, {-0.36f, 1.0f, 0.3f}
};
// a dart: a long four-sided spike
const V3 DART_V[5] = {{0, 0.5f, 1.3f}, {-0.35f, 0.25f, -0.7f}, {0.35f, 0.25f, -0.7f}, {0.35f, 0.75f, -0.7f}, {-0.35f, 0.75f, -0.7f}};
const uint8_t DART_F[5][4] = {{1, 2, 3, 4}, {0, 1, 2, 2}, {0, 2, 3, 3}, {0, 3, 4, 4}, {0, 4, 1, 1}};

enum FoeKind { TANK, SKIMMER, DART };

struct Block {
    V3 p;
    float yaw, radius;
    int kind;  // 0 cube, 1 pyramid, 2 tower
};
struct Foe {
    int kind;
    V3 p;
    float a, reload, t, life, side;  // heading; time to the next shot; its clock; a skimmer's stay; which way it swerves
    int mode;                         // a tank: 0 closing in and aiming, 1 moving off after a shot, 2 going round a block
    bool alive;
    float goal = 0;                   // a tank going round a block: its heading
};
struct Shell {
    V3 p, v;
    float life;
};
struct Bit {  // a piece of a wreck: a spinning line
    V3 p, v, d;
    float spin, life;
    uint32_t color;
};
struct Crack {
    float x0, y0, x1, y1;
};

class Siege final : public Game {
public:
    Siege()
    {
        // the skimmer: two shallow eight-sided cones
        for (int i = 0; i < 8; ++i) {
            const float a = float(i) * TAU / 8;
            saucer_v_[i] = {cosf(a) * 1.25f, 0, sinf(a) * 1.25f};
            const uint8_t next = uint8_t((i + 1) % 8);
            const uint8_t top[4] = {8, uint8_t(i), next, next}, bottom[4] = {9, uint8_t(i), next, next};
            memcpy(saucer_f_[i], top, 4);
            memcpy(saucer_f_[8 + i], bottom, 4);
        }
        saucer_v_[8] = {0, 0.45f, 0}, saucer_v_[9] = {0, -0.28f, 0};
        // far mountains all round, and the stars
        Rng r(4242);
        for (int i = 0; i < 64; ++i) {
            ridge_[i] = 14 + 26 * value_noise(float(i) * 0.35f, 0, 23, 9) + r.range(0, 10);
        }
        ridge_[20] += 30, ridge_[21] += 48, ridge_[22] += 26;  // one big peak
        for (auto &s : stars_) {
            s = {r.range(0, TAU), r.range(0.03f, 0.55f), r.range(0.3f, 1)};
        }
    }

    void reset(uint32_t seed, bool demo) override
    {
        rng_ = Rng(seed);
        seed_ = seed | 1;
        demo_ = demo, over_ = false, score_ = 0, events_ = 0;
        x_ = z_ = 0, a_ = 0, speed_ = 0, time_ = 0;
        armor_ = 3, stage_ = 1, reload_ = 0, hurt_ = 0, recoil_ = 0, shake_ = 0, banner_ = 0, crack_t_ = 0;
        to_spawn_ = left_ = 4, spawn_wait_ = 1.5f, skim_wait_ = 20, dart_wait_ = 14;
        foes_.clear(), shots_.clear(), fire_.clear(), bits_.clear(), cracks_.clear();
        sparks_.clear();
    }

    void step(float dt, const Input &input) override
    {
        if (over_) {
            return;
        }
        dt = std::min(dt, 0.1f);
        time_ += dt;
        const Input in = demo_ || bot_ ? autopilot() : input;
        // the board's own turn (the gyroscope), plus the stick's
        a_ += in.turn + in.x * (in.absolute ? 1.5f : 2.0f) * dt;
        const float want = in.y > 0 ? in.y * 7 : in.y * 4;
        speed_ += (want - speed_) * (1 - expf(-dt * 3));
        V3 p{x_ + sinf(a_) * speed_ * dt, 0, z_ + cosf(a_) * speed_ * dt};
        if (push_out(p, 1.2f)) {
            speed_ *= 0.5f;
        }
        x_ = p.x, z_ = p.z;
        reload_ -= dt, hurt_ = std::max(0.0f, hurt_ - dt), recoil_ = std::max(0.0f, recoil_ - dt);
        shake_ = std::max(0.0f, shake_ - dt), banner_ = std::max(0.0f, banner_ - dt), crack_t_ = std::max(0.0f, crack_t_ - dt);
        if (in.action && reload_ <= 0) {
            reload_ = 0.5f, recoil_ = 0.25f;
            const V3 f{sinf(a_), 0, cosf(a_)};
            shots_.push_back({{x_ + f.x * 1.2f, 0.75f, z_ + f.z * 1.2f}, f * 42, 1.5f});
            events_ |= EV_POWER;
        }
        spawn(dt);
        for (Foe &f : foes_) {
            if (f.alive) {
                think(f, dt);
            }
        }
        fly(dt);
        foes_.erase(std::remove_if(foes_.begin(), foes_.end(), [](const Foe & f) {
            return !f.alive;
        }), foes_.end());
        for (Bit &b : bits_) {
            b.life -= dt;
            b.v.y -= 9 * dt;
            b.p = b.p + b.v * dt;
            if (b.p.y < 0.05f) {
                b.p.y = 0.05f, b.v = b.v * 0.4f, b.v.y = fabsf(b.v.y);
            }
            const float c = cosf(b.spin * dt), s = sinf(b.spin * dt);
            b.d = {b.d.x * c + b.d.z * s, b.d.y * c + b.d.x * s * 0.5f, -b.d.x * s + b.d.z * c};
        }
        bits_.erase(std::remove_if(bits_.begin(), bits_.end(), [](const Bit & b) {
            return b.life <= 0;
        }), bits_.end());
        sparks_.step(dt, {0, -6, 0});
        if (left_ <= 0) {  // the stage is won
            ++stage_;
            armor_ = std::min(3, armor_ + 1);
            to_spawn_ = left_ = 3 + stage_;
            spawn_wait_ = 3;
            banner_ = 2.2f;
            score_ += 500 * (stage_ - 1);
            events_ |= EV_LEVEL;
        }
        if (armor_ <= 0) {
            over_ = true;
            events_ |= EV_OVER;
            snprintf(ending_, sizeof(ending_), "Knocked out on stage %d", stage_);
        }
    }

    void render(uint16_t *fb) override;

    void hud(Hud *h) const override
    {
        h->score = score_;
        h->meter = float(armor_) / 3;
        h->meter_color = armor_ <= 1 ? 0xFF5A4A : GREEN;
        h->meter_name = "Armor";
        h->stage = stage_;
        if (banner_ > 0) {
            snprintf(h->line, sizeof(h->line), "Stage %d cleared · armor up", stage_ - 1);
            return;
        }
        // where the nearest rival is, when it is out of sight
        const char *where = "";
        float best = 1e9f;
        for (const Foe &f : foes_) {
            const float dx = f.p.x - x_, dz = f.p.z - z_, d = dx * dx + dz * dz;
            if (d < best) {
                best = d;
                const float rel = angle_diff(a_, atan2f(dx, dz));
                where = fabsf(rel) < 0.45f ? "" : fabsf(rel) > 2.3f ? " · one behind" : rel > 0 ? " · one to the right" : " · one to the left";
            }
        }
        snprintf(h->line, sizeof(h->line), "Stage %d · %d to go%s", stage_, left_, where);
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
    // ---- the plain: a block or none in each cell ----------------------------------------------
    bool block_in(int i, int j, Block *b) const
    {
        if (abs(i) <= 1 && abs(j) <= 1) {
            return false;  // clear round the start
        }
        if (hash2(i, j, seed_) > 0.36f) {
            return false;
        }
        const float h1 = hash2(i, j, seed_ + 1), h2 = hash2(i, j, seed_ + 2), h3 = hash2(i, j, seed_ + 3);
        b->p = {(float(i) + 0.25f + 0.5f * h1) * CELL, 0, (float(j) + 0.25f + 0.5f * h2) * CELL};
        b->kind = std::min(2, int(h3 * 3));
        b->yaw = h3 * 9;
        b->radius = b->kind == 2 ? 1.1f : 1.7f;
        return true;
    }

    // Out of any block it is in; true if it was in one.
    bool push_out(V3 &p, float r) const
    {
        bool hit = false;
        const int i0 = int(floorf(p.x / CELL)), j0 = int(floorf(p.z / CELL));
        for (int i = i0 - 1; i <= i0 + 1; ++i) {
            for (int j = j0 - 1; j <= j0 + 1; ++j) {
                Block b;
                if (!block_in(i, j, &b)) {
                    continue;
                }
                const float dx = p.x - b.p.x, dz = p.z - b.p.z, d2 = dx * dx + dz * dz, reach = b.radius + r;
                if (d2 < reach * reach) {
                    const float d = sqrtf(std::max(d2, 1e-4f));
                    p.x = b.p.x + dx / d * reach, p.z = b.p.z + dz / d * reach;
                    hit = true;
                }
            }
        }
        return hit;
    }

    bool in_block(V3 p) const
    {
        V3 q = p;
        return p.y < 2.2f && push_out(q, 0);
    }

    // ---- rivals -------------------------------------------------------------------------------
    V3 spot(float dmin, float dmax)
    {
        for (int tries = 0; tries < 12; ++tries) {
            const float a = rng_.range(0, TAU), d = rng_.range(dmin, dmax);
            V3 p{x_ + sinf(a) * d, 0, z_ + cosf(a) * d};
            if (!push_out(p, 2.0f)) {
                return p;
            }
        }
        return {x_ + dmax, 0, z_};
    }

    void spawn(float dt)
    {
        int tanks = 0;
        bool skimmer = false;
        for (const Foe &f : foes_) {
            tanks += f.kind == TANK;
            skimmer = skimmer || f.kind == SKIMMER;
        }
        spawn_wait_ -= dt, skim_wait_ -= dt, dart_wait_ -= dt;
        const int quota = std::min(4, 1 + stage_ / 2);
        if (tanks < quota && to_spawn_ > 0 && spawn_wait_ <= 0) {
            const V3 p = spot(34, 50);
            foes_.push_back({TANK, p, atan2f(x_ - p.x, z_ - p.z), rng_.range(3, 4.5f), 0, 0, 1, 0, true});
            --to_spawn_;
            spawn_wait_ = 2.5f;
        }
        if (stage_ >= 2 && !skimmer && skim_wait_ <= 0) {
            foes_.push_back({SKIMMER, spot(40, 46) + V3{0, 1.2f, 0}, rng_.range(0, TAU), 0, 0, 15, rng_.f() < 0.5f ? 1.0f : -1.0f, 0, true});
            skim_wait_ = rng_.range(18, 28);
        }
        if (stage_ >= 3 && dart_wait_ <= 0) {
            const V3 p = spot(44, 52);
            foes_.push_back({DART, p, atan2f(x_ - p.x, z_ - p.z), 0, 0, 0, 1, 0, true});
            dart_wait_ = rng_.range(9, 15) - std::min(5.0f, float(stage_ - 3));
        }
    }

    void think(Foe &f, float dt)
    {
        f.t += dt;
        const float dx = x_ - f.p.x, dz = z_ - f.p.z, dist = sqrtf(dx * dx + dz * dz);
        const float toward = atan2f(dx, dz);
        if (f.kind == SKIMMER) {  // circles the player, weaving, then leaves
            f.life -= dt;
            const float r = f.life > 0 ? 22 + 6 * sinf(f.t * 0.7f) : dist + 12 * dt * 10;
            const float around = atan2f(f.p.x - x_, f.p.z - z_) + f.side * 0.55f * dt + 0.3f * sinf(f.t * 2.3f) * dt;
            const V3 goal{x_ + sinf(around) * r, 1.2f + 0.4f * sinf(f.t * 3), z_ + cosf(around) * r};
            f.p = f.p + (goal - f.p) * std::min(1.0f, dt * 2.5f);
            f.a += dt * 2.5f;
            if (f.life < 0 && dist > VIEW + 6) {
                f.alive = false;
            }
            return;
        }
        if (f.kind == DART) {  // straight in, weaving
            const float pace = 11 + 0.5f * float(stage_);
            f.a = toward + 0.45f * sinf(f.t * 3.2f);
            f.p = f.p + V3{sinf(f.a), 0, cosf(f.a)} * (pace * dt);
            if (dist < 1.4f) {
                f.alive = false;
                hit_me(f.p);
            }
            return;
        }
        // a tank: close in and aim, fire, then move off a little
        const float turn = std::min(1.6f, 0.7f + 0.1f * float(stage_)) * dt;
        float heading = toward, pace = 0;
        if (f.mode == 2) {
            heading = f.goal, pace = 3.2f;
            if (f.t > 1.4f) {
                f.mode = 0, f.t = 0;
            }
        } else if (f.mode == 1) {
            heading = toward + f.side * 1.5f;
            pace = 3.6f;
            if (f.t > 2.2f) {
                f.mode = 0, f.t = 0;
            }
        } else {
            pace = dist > 22 ? 2.6f + 0.3f * float(stage_) : dist < 10 ? -2.0f : 0;
        }
        // a block in the way: round it, committed for a moment
        if (f.mode != 2 && pace != 0 && in_block(f.p + V3{sinf(f.a), 0, cosf(f.a)} * (pace > 0 ? 3.5f : -3.0f))) {
            f.mode = 2, f.t = 0, f.goal = f.a + f.side * 1.4f;
            heading = f.goal, pace = 3.2f;
        }
        const float err = angle_diff(f.a, heading);
        f.a += clampf(err, -turn, turn);
        if (fabsf(angle_diff(f.a, heading)) < (f.mode == 2 ? 1.6f : 0.6f)) {
            V3 p = f.p + V3{sinf(f.a), 0, cosf(f.a)} * (pace * dt);
            push_out(p, 1.5f);
            f.p = p;
        }
        f.reload -= dt;
        if (f.mode == 0 && f.reload <= 0 && dist < 48 && fabsf(angle_diff(f.a, toward)) < 0.06f) {
            const float pace_shell = 11 + 1.6f * float(std::min(stage_, 8));
            const float lead = dist / pace_shell * 0.6f;
            const V3 aim{x_ + sinf(a_) * speed_ * lead - f.p.x, 0, z_ + cosf(a_) * speed_ * lead - f.p.z};
            const V3 dir = norm(aim);
            fire_.push_back({f.p + V3{sinf(f.a) * 1.8f, 0.82f, cosf(f.a) * 1.8f}, dir * pace_shell, 4});
            f.reload = std::max(1.2f, rng_.range(2.8f, 4.2f) - 0.3f * float(stage_));
            f.mode = 1, f.t = 0, f.side = rng_.f() < 0.5f ? 1.0f : -1.0f;
        }
    }

    void fly(float dt)
    {
        for (Shell &s : shots_) {
            s.life -= dt;
            s.p = s.p + s.v * dt;
            if (in_block(s.p)) {
                s.life = 0;
                sparks_.burst(s.p, 8, 3, hex(GREEN), 0.4f, 0.1f, rng_);
                continue;
            }
            for (Foe &f : foes_) {
                const float rr = f.kind == TANK ? 1.6f : f.kind == SKIMMER ? 1.5f : 1.1f;
                const float dx = s.p.x - f.p.x, dz = s.p.z - f.p.z;
                if (f.alive && dx * dx + dz * dz < rr * rr && fabsf(s.p.y - f.p.y - 0.4f) < 1.5f) {
                    s.life = 0;
                    kill(f);
                    break;
                }
            }
        }
        shots_.erase(std::remove_if(shots_.begin(), shots_.end(), [](const Shell & s) {
            return s.life <= 0;
        }), shots_.end());
        for (Shell &s : fire_) {
            s.life -= dt;
            s.p = s.p + s.v * dt;
            if (in_block(s.p)) {
                s.life = 0;
                sparks_.burst(s.p, 8, 3, hex(FOE), 0.4f, 0.1f, rng_);
                continue;
            }
            const float dx = s.p.x - x_, dz = s.p.z - z_;
            if (dx * dx + dz * dz < 1.0f) {
                s.life = 0;
                hit_me(s.p);
            }
        }
        fire_.erase(std::remove_if(fire_.begin(), fire_.end(), [](const Shell & s) {
            return s.life <= 0;
        }), fire_.end());
    }

    void kill(Foe &f)
    {
        f.alive = false;
        const uint32_t color = f.kind == TANK ? FOE : f.kind == SKIMMER ? SKIM : 0xFF4A6A;
        score_ += (f.kind == TANK ? 100 : f.kind == SKIMMER ? 500 : 200) * stage_;
        if (f.kind == TANK) {
            --left_;
        }
        events_ |= EV_PICKUP;
        sparks_.burst(f.p + V3{0, 0.6f, 0}, 30, 6, hex(color), 0.9f, 0.14f, rng_);
        for (int i = 0; i < 9; ++i) {
            const V3 d{rng_.range(-0.6f, 0.6f), rng_.range(-0.3f, 0.3f), rng_.range(-0.6f, 0.6f)};
            bits_.push_back({f.p + V3{0, 0.6f, 0}, V3{rng_.range(-4, 4), rng_.range(3, 8), rng_.range(-4, 4)}, d, rng_.range(-8, 8),
                             rng_.range(1.2f, 2.0f), color});
        }
    }

    void hit_me(V3 from)
    {
        sparks_.burst(from, 14, 4, hex(0xFFD0A0), 0.5f, 0.1f, rng_);
        if (hurt_ > 0) {
            return;
        }
        hurt_ = 1.2f, shake_ = 0.45f;
        events_ |= EV_HIT;
        if (!demo_) {
            --armor_;
        }
        // the glass cracks, from where it struck
        const float rel = angle_diff(a_, atan2f(from.x - x_, from.z - z_));
        const float cx = clampf(float(W) / 2 + rel * 90, 30, W - 30), cy = rng_.range(90, 150);
        cracks_.clear();
        for (int i = 0; i < 7; ++i) {
            const float a = float(i) * TAU / 7 + rng_.range(-0.3f, 0.3f), l = rng_.range(30, 90);
            const float mx = cx + cosf(a) * l * 0.5f + rng_.range(-8, 8), my = cy + sinf(a) * l * 0.5f + rng_.range(-8, 8);
            cracks_.push_back({cx, cy, mx, my});
            cracks_.push_back({mx, my, cx + cosf(a) * l, cy + sinf(a) * l});
        }
        crack_t_ = 2.0f;
    }

    // For the title screen: turn on the nearest rival, fire when lined up,
    // keep a fighting distance, swerve round blocks.
    Input autopilot()
    {
        Input in;
        in.absolute = true;
        const Foe *t = nullptr;
        float best = 1e9f;
        for (const Foe &f : foes_) {
            const float d = (f.p.x - x_) * (f.p.x - x_) + (f.p.z - z_) * (f.p.z - z_);
            if (d < best) {
                best = d, t = &f;
            }
        }
        if (t) {
            const float dist = sqrtf(best), err = angle_diff(a_, atan2f(t->p.x - x_, t->p.z - z_));
            in.x = clampf(err * 3, -1, 1);
            in.y = dist > 26 ? 0.7f : dist < 12 ? -0.4f : 0.1f;
            in.action = fabsf(err) < 0.04f && dist < 55;
        } else {
            in.x = 0.25f, in.y = 0.4f;
        }
        if (in_block({x_ + sinf(a_) * 5, 0.5f, z_ + cosf(a_) * 5})) {
            in.x = 0.9f, in.y = 0.3f;
        }
        // a shell on its way: drive out of its line
        for (const Shell &s : fire_) {
            const V3 to{x_ - s.p.x, 0, z_ - s.p.z}, dir = norm(V3{s.v.x, 0, s.v.z});
            const float along = dot(to, dir);
            if (along < 0 || along > 16) {
                continue;
            }
            const V3 off = to - dir * along;  // from its line to me
            if (length(off) < 2.2f) {
                const float side = dot(V3{sinf(a_), 0, cosf(a_)}, off);
                in.y = side >= 0 ? 1.0f : -1.0f;
                break;
            }
        }
        return in;
    }

    void draw_radar(uint16_t *fb) const;

    struct Item {  // something to draw, by its depth
        float z;
        int kind, i;  // 0 block, 1 rival, 2 my shell, 3 its shell
        Block b;
    };
    std::vector<Item> items_;

    Rng rng_;
    uint32_t seed_ = 1;
    float x_ = 0, z_ = 0, a_ = 0, speed_ = 0, time_ = 0, reload_ = 0, hurt_ = 0, recoil_ = 0, shake_ = 0, banner_ = 0, crack_t_ = 0;
    float spawn_wait_ = 1, skim_wait_ = 20, dart_wait_ = 14;
    int armor_ = 3, stage_ = 1, to_spawn_ = 4, left_ = 4;
    std::vector<Foe> foes_;
    std::vector<Shell> shots_, fire_;
    std::vector<Bit> bits_;
    std::vector<Crack> cracks_;
    Particles sparks_;
    V3 saucer_v_[10];
    uint8_t saucer_f_[16][4];
    float ridge_[64];
    struct Star {
        float a, e, b;
    } stars_[50];
    char ending_[48] = "";
    Camera cam_;
    Profile prof_{{"sky", "solids", "overlay"}};
};

void Siege::draw_radar(uint16_t *fb) const
{
    constexpr float CX = W / 2, CY = H - 26, RR = 21, RANGE = 60;
    const uint16_t ring = hex(DIM), bright = hex(GREEN);
    for (int i = 0; i < 24; ++i) {
        const float a0 = float(i) * TAU / 24, a1 = float(i + 1) * TAU / 24;
        line(fb, CX + cosf(a0) * RR, CY + sinf(a0) * RR, CX + cosf(a1) * RR, CY + sinf(a1) * RR, ring);
    }
    line(fb, CX - 3, CY, CX + 3, CY, ring);
    line(fb, CX, CY - 3, CX, CY + 3, ring);
    // the field of view, and the sweep
    line(fb, CX, CY, CX - RR * 0.54f, CY - RR * 0.84f, scale565(ring, 20));  // half the view: atan(120 / 185)
    line(fb, CX, CY, CX + RR * 0.54f, CY - RR * 0.84f, scale565(ring, 20));
    const float sweep = fmodf(time_ * 2.4f, TAU);
    line(fb, CX, CY, CX + sinf(sweep) * RR, CY - cosf(sweep) * RR, scale565(bright, 20));
    for (const Foe &f : foes_) {
        const float dx = f.p.x - x_, dz = f.p.z - z_;
        const float rx = dx * cosf(a_) - dz * sinf(a_), rz = dx * sinf(a_) + dz * cosf(a_);
        float d = sqrtf(rx * rx + rz * rz) / RANGE;
        if (d > 1) {
            d = 1;  // far off: on the rim
        }
        const float ang = atan2f(rx, rz);
        // brightest just after the sweep passes
        const float since = fmodf(sweep - ang + TAU * 2, TAU) / TAU;
        const uint16_t c = scale565(hex(f.kind == TANK ? FOE : SKIM), int(12 + 20 * (1 - since)));
        glow(fb, CX + sinf(ang) * d * RR, CY - cosf(ang) * d * RR, 2.2f, c, 0.6f);
    }
}

void Siege::render(uint16_t *fb)
{
    prof_.start();
    float sx = 0, sz = 0;
    if (shake_ > 0) {
        sx = rng_.range(-1, 1) * shake_ * 0.4f, sz = rng_.range(-1, 1) * shake_ * 0.4f;
    }
    const float bob = sinf(time_ * 9) * 0.025f * fabsf(speed_) / 7;
    cam_.focal = 185;  // narrow: the tanks read on a small screen
    cam_.look_at({x_ + sx, EYE + bob, z_ + sz}, {x_ + sinf(a_) * 10 + sx, EYE + bob - 0.25f, z_ + cosf(a_) * 10 + sz});
    // black, with a faint green haze along the horizon
    const int hy = int(cam_.cy + cam_.focal * cam_.fwd.y);  // the horizon
    for (int y = 0; y < H; ++y) {
        const int d = abs(y - hy);
        const uint16_t c = d < 24 ? rgb(0, (24 - d) * (y < hy ? 1 : 2) / 2, (24 - d) / 4) : 0;
        std::fill_n(fb + y * W, W, c);
    }
    const auto far_point = [&](float az, float el, P2 * out) {
        return cam_.screen(cam_.pos + V3{sinf(az) * cosf(el), sinf(el), cosf(az) * cosf(el)} * 500, out);
    };
    for (const auto &s : stars_) {
        P2 p;
        if (far_point(s.a, s.e, &p) && p.x >= 0 && p.x < W && p.y >= 0 && p.y < H) {
            fb[int(p.y) * W + int(p.x)] = scale565(hex(0xC8FFD8), int(10 + 18 * s.b));
        }
    }
    // a ringed planet low in the sky
    {
        P2 c;
        if (far_point(0.7f, 0.2f, &c)) {
            constexpr float PR = 13;
            const uint16_t pc = hex(DIM);
            for (int i = 0; i < 20; ++i) {
                const float a0 = float(i) * TAU / 20, a1 = float(i + 1) * TAU / 20;
                line(fb, c.x + cosf(a0) * PR, c.y + sinf(a0) * PR, c.x + cosf(a1) * PR, c.y + sinf(a1) * PR, pc);
            }
            for (int i = 0; i < 28; ++i) {
                const float a0 = float(i) * TAU / 28, a1 = float(i + 1) * TAU / 28;
                const float x0 = cosf(a0) * PR * 2.1f, y0 = sinf(a0) * PR * 0.5f, x1 = cosf(a1) * PR * 2.1f, y1 = sinf(a1) * PR * 0.5f;
                if (y0 < 0 && fabsf(x0) < PR && y1 < 0 && fabsf(x1) < PR) {
                    continue;  // behind the planet
                }
                line(fb, c.x + x0 + y0 * 0.4f, c.y + y0 - x0 * 0.2f, c.x + x1 + y1 * 0.4f, c.y + y1 - x1 * 0.2f, pc);
            }
        }
    }
    // the mountains all round
    {
        const uint16_t mc = hex(0x2A9A4A);
        P2 prev;
        bool had = false;
        for (int i = 0; i <= 64; ++i) {
            const float az = float(i) * TAU / 64;
            P2 p;
            const bool ok = far_point(az, ridge_[i % 64] / 500, &p);
            if (ok && had && fabsf(p.x - prev.x) < W) {
                line(fb, prev.x, prev.y, p.x, p.y, mc);
            }
            prev = p, had = ok;
        }
    }
    // marks on the ground going by
    {
        constexpr float GS = 5;
        const int i0 = int(floorf(x_ / GS)), j0 = int(floorf(z_ / GS));
        for (int i = i0 - 6; i <= i0 + 6; ++i) {
            for (int j = j0 - 6; j <= j0 + 6; ++j) {
                if (hash2(i, j, 77) > 0.3f) {
                    continue;
                }
                const V3 g{(float(i) + hash2(i, j, 78)) * GS, 0, (float(j) + hash2(i, j, 79)) * GS};
                P2 p;
                float z;
                if (cam_.screen(g, &p, &z) && z < 30 && p.x >= 0 && p.x < W - 1 && p.y >= 0 && p.y < H) {
                    const uint16_t c = scale565(hex(DIM), int(clampf(36 - z, 6, 32)));
                    fb[int(p.y) * W + int(p.x)] = c;
                    fb[int(p.y) * W + int(p.x) + 1] = c;
                }
            }
        }
    }
    prof_.mark(0);
    // solids and shells, far ones first: hidden lines
    std::vector<Item> &items = items_;
    items.clear();
    const int i0 = int(floorf(x_ / CELL)), j0 = int(floorf(z_ / CELL)), span = int(VIEW / CELL) + 1;
    for (int i = i0 - span; i <= i0 + span; ++i) {
        for (int j = j0 - span; j <= j0 + span; ++j) {
            Block b;
            if (!block_in(i, j, &b)) {
                continue;
            }
            const V3 c = cam_.to_cam(b.p);
            if (c.z > -3 && c.z < VIEW && fabsf(c.x) < c.z * 0.7f + 4) {
                items.push_back({c.z, 0, 0, b});
            }
        }
    }
    const auto add = [&](V3 p, int kind, int i) {
        const V3 c = cam_.to_cam(p);
        if (c.z > -2 && c.z < VIEW + 10 && fabsf(c.x) < c.z * 0.7f + 4) {
            items.push_back({c.z, kind, i, {}});
        }
    };
    for (int i = 0; i < int(foes_.size()); ++i) {
        add(foes_[i].p, 1, i);
    }
    for (int i = 0; i < int(shots_.size()); ++i) {
        add(shots_[i].p, 2, i);
    }
    for (int i = 0; i < int(fire_.size()); ++i) {
        add(fire_[i].p, 3, i);
    }
    std::sort(items.begin(), items.end(), [](const Item & a, const Item & b) {
        return a.z > b.z;
    });
    const auto fade = [](uint32_t c, float z) {
        return scale565(hex(c), int(clampf(34 - z * 0.42f, 9, 32)));
    };
    const Foe *locked = nullptr;
    for (const Item &it : items) {
        if (it.kind == 0) {
            const Block &b = it.b;
            Pose pose;
            pose.pos = b.p, pose.yaw = b.yaw;
            FaceStyle style;
            style.edge = fade(GREEN, it.z);
            if (b.kind == 0) {
                pose.scale = 1.2f;
                draw_faces(fb, cam_, {CUBE_V, 8, BOX_F, 6}, pose, style);
            } else if (b.kind == 1) {
                draw_faces(fb, cam_, {PYR_V, 5, PYR_F, 5}, pose, style);
            } else {
                draw_faces(fb, cam_, {TOWER_V, 8, BOX_F, 6}, pose, style);
            }
        } else if (it.kind == 1) {
            const Foe &f = foes_[it.i];
            Pose pose;
            pose.pos = f.p, pose.yaw = f.a;
            FaceStyle style;
            if (f.kind == TANK) {
                style.edge = fade(FOE, it.z);
                draw_faces(fb, cam_, {HULL_V, 8, BOX_F, 6}, pose, style);
                draw_faces(fb, cam_, {TURRET_V, 8, BOX_F, 6}, pose, style);
                for (int s = -1; s <= 1; s += 2) {
                    cam_.edge_world(fb, pose_point(pose, {0.07f * float(s), 0.84f, 0.3f}), pose_point(pose, {0.07f * float(s), 0.84f, 1.85f}),
                                    style.edge);
                }
            } else if (f.kind == SKIMMER) {
                style.edge = fade(SKIM, it.z);
                draw_faces(fb, cam_, {saucer_v_, 10, saucer_f_, 16}, pose, style);
                for (int k = 0; k < 4; ++k) {
                    const float a = float(k) * TAU / 4 + time_ * 4;
                    cam_.glow_at(fb, f.p + V3{cosf(a) * 1.2f, 0, sinf(a) * 1.2f}, 0.18f, hex(SKIM), 0.4f, 6);
                }
            } else {
                style.edge = fade(0xFF4A6A, it.z);
                draw_faces(fb, cam_, {DART_V, 5, DART_F, 5}, pose, style);
            }
            // in the sights?
            const float dx = f.p.x - x_, dz = f.p.z - z_;
            if (!locked && fabsf(angle_diff(a_, atan2f(dx, dz))) < 0.035f + 0.8f / std::max(4.0f, it.z) && it.z < 58) {
                locked = &f;
            }
        } else if (it.kind == 2) {
            const Shell &s = shots_[it.i];
            cam_.edge_world(fb, s.p, s.p - s.v * 0.03f, hex(SHOT));
            cam_.glow_at(fb, s.p, 0.3f, hex(SHOT), 0.5f, 10);
        } else {
            const Shell &s = fire_[it.i];
            cam_.glow_at(fb, s.p, 0.45f, hex(0xFF7A3A), 0.3f, 14);
            cam_.glow_at(fb, s.p, 0.15f, hex(0xFFF0C0), 0.7f, 5);
        }
    }
    for (const Bit &b : bits_) {
        if (cam_.to_cam(b.p).z > 1.2f) {  // (a piece flying past the glass: not a line across the view)
            cam_.edge_world(fb, b.p - b.d, b.p + b.d, scale565(hex(b.color), int(32 * std::min(1.0f, b.life))));
        }
    }
    sparks_.draw(fb, cam_);
    prof_.mark(1);
    // the sights: brighter, and amber, with a rival lined up
    {
        // where a shell flies: level, at the barrel's height
        P2 aim{float(W) / 2, cam_.cy};
        cam_.screen({x_ + sinf(a_) * 30, 0.75f, z_ + cosf(a_) * 30}, &aim);
        const float cx = aim.x, cy = aim.y;
        const uint16_t c = locked ? hex(SKIM) : hex(GREEN);
        line(fb, cx - 16, cy, cx - 6, cy, c), line(fb, cx + 6, cy, cx + 16, cy, c);
        line(fb, cx, cy - 12, cx, cy - 5, c), line(fb, cx, cy + 5, cx, cy + 9, c);
        line(fb, cx - 16, cy, cx - 16, cy + 4, c), line(fb, cx + 16, cy, cx + 16, cy + 4, c);
        if (locked) {
            P2 p;
            float z;
            if (cam_.screen(locked->p + V3{0, 0.6f, 0}, &p, &z)) {
                const float s = std::max(6.0f, cam_.focal * 1.6f / z);
                const float corner = s * 0.4f;
                for (int sxn = -1; sxn <= 1; sxn += 2) {
                    for (int syn = -1; syn <= 1; syn += 2) {
                        const float ex = p.x + float(sxn) * s, ey = p.y + float(syn) * s * 0.7f;
                        line(fb, ex, ey, ex - float(sxn) * corner, ey, c);
                        line(fb, ex, ey, ex, ey - float(syn) * corner, c);
                    }
                }
            }
        }
        if (recoil_ > 0.15f) {
            glow(fb, cx, cy + 22, 16, hex(0x6A5010), 0.2f);
        }
    }
    draw_radar(fb);
    // cracks in the glass after a hit, fading
    if (crack_t_ > 0) {
        const uint16_t c = scale565(hex(0xD8FFE0), int(32 * std::min(1.0f, crack_t_)));
        for (const Crack &k : cracks_) {
            line(fb, k.x0, k.y0, k.x1, k.y1, c);
        }
    }
    if (hurt_ > 0.9f) {  // a red flash as it strikes
        const int k = int((hurt_ - 0.9f) / 0.3f * 14);
        for (int i = 0; i < W * H; ++i) {
            fb[i] = mix565(fb[i], hex(0x500808), k);
        }
    }
    prof_.mark(2);
}

}  // namespace

std::unique_ptr<Game> make_siege()
{
    return std::make_unique<Siege>();
}

}  // namespace games
