// SPDX-License-Identifier: Apache-2.0
// Echo Court: a paddle duel down a glowing tunnel. The ball's depth shows as
// a ring sliding along the walls, every bounce sends an echo rippling over
// the wall it struck, and a paddle moving (or the board twisting) as it hits
// puts curve on the ball. Three points win a stage; the rival gets quicker.
// Drawn with the shared engine (games_3d.h).
#include <stdio.h>
#include <string.h>

#include <vector>

#include "games_3d.h"

namespace games {
namespace {

constexpr float HW = 2.0f, L = 9.0f, BR = 0.2f;  // half the court's width (and height), its length, the ball
constexpr float PW = 0.62f, PH = 0.5f;           // half a paddle
constexpr int POINTS = 3, BALLS = 5;
constexpr uint32_t ME = 0x5AF0FF, RIVAL = 0xFF4A7A, LINES = 0x4A30C0;

enum Serve { NONE, MINE, THEIRS };

struct Ripple {
    V3 at;
    int wall;  // 0 left, 1 right, 2 floor, 3 ceiling, 4 my end, 5 the far end
    float t;
    uint32_t color;
};

class Echo final : public Game {
public:
    void reset(uint32_t seed, bool demo) override
    {
        rng_ = Rng(seed);
        demo_ = demo, over_ = false, score_ = 0, events_ = 0;
        stage_ = 1, balls_ = BALLS, points_ = 0, rally_ = 0, time_ = 0;
        me_x_ = me_y_ = 0, me_vx_ = me_vy_ = 0, them_x_ = them_y_ = 0, twist_ = 0;
        spin_x_ = spin_y_ = 0, smash_ = 0, flash_ = 0, flash_color_ = 0, banner_ = 0, aim_x_ = aim_y_ = 0;
        pilot_x_ = pilot_y_ = pilot_err_x_ = pilot_err_y_ = 0;
        ripples_.clear();
        sparks_.clear();
        serve(MINE);
    }

    void step(float dt, const Input &input) override
    {
        if (over_) {
            return;
        }
        dt = std::min(dt, 0.1f);
        time_ += dt;
        const Input in = demo_ || bot_ ? autopilot() : input;
        // my paddle: a tilt places it, a drag moves it
        const float lim_x = HW - PW, lim_y = HW - PH;
        const float ox = me_x_, oy = me_y_;
        if (in.absolute) {
            const float k = 1 - expf(-dt * 16);
            me_x_ += (clampf(in.x * 1.3f, -1, 1) * lim_x - me_x_) * k;
            me_y_ += (clampf(in.y * 1.3f, -1, 1) * lim_y - me_y_) * k;
        } else {
            me_x_ += in.x * 6.5f * dt, me_y_ += in.y * 6.5f * dt;
        }
        me_x_ = clampf(me_x_, -lim_x, lim_x), me_y_ = clampf(me_y_, -lim_y, lim_y);
        const float k = 1 - expf(-dt * 12);
        me_vx_ += ((me_x_ - ox) / dt - me_vx_) * k, me_vy_ += ((me_y_ - oy) / dt - me_vy_) * k;
        twist_ += (in.turn / dt - twist_) * k;  // the board turning (radians a second)
        smash_ = std::max(0.0f, smash_ - dt), flash_ = std::max(0.0f, flash_ - dt), banner_ = std::max(0.0f, banner_ - dt);
        if (in.action) {
            if (serve_ == MINE) {
                launch_mine();
            } else {
                smash_ = 0.2f;  // a tap just before it arrives hits harder
            }
        }
        rival(dt);
        if (serve_ != NONE) {
            wait_ -= dt;
            if (serve_ == MINE) {
                ball_ = {me_x_, me_y_, BR + 0.05f};
                if (wait_ <= 0) {
                    launch_mine();
                }
            } else {
                ball_ = {them_x_, them_y_, L - BR - 0.05f};
                if (wait_ <= 0) {
                    serve_ = NONE;
                    v_ = {rng_.range(-1.6f, 1.6f), rng_.range(-1.3f, 1.3f), -pace()};
                    spin_x_ = spin_y_ = 0;
                    events_ |= EV_PICKUP;
                }
            }
        } else {
            for (int i = 0; i < 2; ++i) {
                fly(dt / 2);
                if (serve_ != NONE || over_) {
                    break;
                }
            }
        }
        for (Ripple &r : ripples_) {
            r.t += dt;
        }
        ripples_.erase(std::remove_if(ripples_.begin(), ripples_.end(), [](const Ripple & r) {
            return r.t > 0.6f;
        }), ripples_.end());
        sparks_.step(dt);
    }

    void render(uint16_t *fb) override;

    void hud(Hud *h) const override
    {
        h->score = score_;
        h->meter = float(balls_) / BALLS;
        h->meter_color = balls_ <= 1 ? 0xFF5A6A : ME;
        h->meter_name = "Balls";
        h->stage = stage_;
        if (banner_ > 0) {
            snprintf(h->line, sizeof(h->line), "Stage %d won · the rival speeds up", stage_ - 1);
        } else if (serve_ == MINE) {
            snprintf(h->line, sizeof(h->line), "Stage %d · %d of %d points · tap to serve", stage_, points_, POINTS);
        } else {
            snprintf(h->line, sizeof(h->line), "Stage %d · %d of %d points · rally %d", stage_, points_, POINTS, rally_);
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
    float pace() const
    {
        return 5.5f + 0.35f * float(stage_);
    }

    void serve(Serve who)
    {
        serve_ = who;
        wait_ = who == MINE ? 3.0f : 1.2f;
        v_ = {0, 0, 0};
        spin_x_ = spin_y_ = 0;
        rally_ = 0;
    }

    void launch_mine()
    {
        serve_ = NONE;
        v_ = {me_vx_ * 0.3f + rng_.range(-0.8f, 0.8f), me_vy_ * 0.3f + rng_.range(-0.6f, 0.6f), pace()};
        spin_x_ = clampf(-me_vx_ * 1.1f + twist_ * 2.2f, -8, 8), spin_y_ = clampf(-me_vy_ * 1.1f, -8, 8);
        events_ |= EV_PICKUP;
        rally_ = 0;
        plan_rival();
    }

    // Where a ball going this way crosses the far end (walls, no curve: the
    // rival reads the straight line, so curve beats it).
    static void predict(V3 p, V3 v, float z_end, float *x, float *y)
    {
        const float t = v.z != 0 ? (z_end - p.z) / v.z : 0;
        const auto fold = [](float s) {
            const float span = 2 * (HW - BR), w = fmodf(s + (HW - BR), 2 * span);
            const float u = w < 0 ? w + 2 * span : w;
            return (u < span ? u : 2 * span - u) - (HW - BR);
        };
        *x = fold(p.x + v.x * std::max(0.0f, t));
        *y = fold(p.y + v.y * std::max(0.0f, t));
    }

    void plan_rival()
    {
        // how well it reads this shot: worse early on (past a paddle's half: a miss)
        const float miss = std::max(0.3f, 1.15f - 0.075f * float(stage_));
        aim_x_ = rng_.range(-miss, miss), aim_y_ = rng_.range(-miss, miss);
    }

    void rival(float dt)
    {
        float tx = 0, ty = 0, pace_r = std::min(5.0f, 1.3f + 0.25f * float(stage_));
        if (serve_ == NONE && v_.z > 0 && ball_.z > L * std::max(0.2f, 0.55f - 0.03f * float(stage_))) {
            predict(ball_, v_, L - BR, &tx, &ty);
            tx += aim_x_, ty += aim_y_;
        } else if (serve_ == THEIRS) {
            tx = them_x_, ty = them_y_;
        } else {
            pace_r *= 0.4f;  // drifts back to the middle
        }
        const float dx = clampf(tx - them_x_, -pace_r * dt, pace_r * dt), dy = clampf(ty - them_y_, -pace_r * dt, pace_r * dt);
        them_x_ = clampf(them_x_ + dx, -(HW - PW), HW - PW), them_y_ = clampf(them_y_ + dy, -(HW - PH), HW - PH);
    }

    void ripple(V3 at, int wall, uint32_t color)
    {
        if (ripples_.size() < 12) {
            ripples_.push_back({at, wall, 0, color});
        }
    }

    void fly(float h)
    {
        v_.x += spin_x_ * h, v_.y += spin_y_ * h;
        const float decay = expf(-h * 0.8f);
        spin_x_ *= decay, spin_y_ *= decay;
        ball_ = ball_ + v_ * h;
        const float lim = HW - BR;
        if (ball_.x < -lim || ball_.x > lim) {
            ball_.x = ball_.x < 0 ? -2 * lim - ball_.x : 2 * lim - ball_.x;
            v_.x = -v_.x, spin_x_ *= -0.5f;
            ripple({ball_.x < 0 ? -HW : HW, ball_.y, ball_.z}, ball_.x < 0 ? 0 : 1, ME);
        }
        if (ball_.y < -lim || ball_.y > lim) {
            ball_.y = ball_.y < 0 ? -2 * lim - ball_.y : 2 * lim - ball_.y;
            v_.y = -v_.y, spin_y_ *= -0.5f;
            ripple({ball_.x, ball_.y < 0 ? -HW : HW, ball_.z}, ball_.y < 0 ? 2 : 3, ME);
        }
        const float cap = std::min(13.0f, 9 + 0.6f * float(stage_));
        if (v_.z < 0 && ball_.z <= BR) {  // my end
            if (fabsf(ball_.x - me_x_) < PW + BR * 0.6f && fabsf(ball_.y - me_y_) < PH + BR * 0.6f) {
                const float ox = (ball_.x - me_x_) / PW, oy = (ball_.y - me_y_) / PH;
                float sz = std::min(cap, -v_.z * 1.035f + 0.1f);
                if (smash_ > 0) {
                    sz = std::min(cap + 2, sz * 1.3f);
                    smash_ = 0;
                    events_ |= EV_POWER;
                    flash_ = 0.15f, flash_color_ = ME;
                }
                ball_.z = 2 * BR - ball_.z;
                v_ = {v_.x * 0.45f + ox * 2.3f + me_vx_ * 0.25f, v_.y * 0.45f + oy * 2.0f + me_vy_ * 0.25f, sz};
                spin_x_ = clampf(-me_vx_ * 1.1f + twist_ * 2.2f, -8, 8);
                spin_y_ = clampf(-me_vy_ * 1.1f, -8, 8);
                ++rally_;
                score_ += 10 * stage_ * std::min(rally_, 10);
                events_ |= EV_PICKUP;
                ripple({ball_.x, ball_.y, 0}, 4, ME);
                sparks_.burst(ball_, 10, 2.5f, hex(ME), 0.35f, 0.05f, rng_);
                plan_rival();
            } else if (ball_.z < -0.7f) {
                lost();
            }
        } else if (v_.z > 0 && ball_.z >= L - BR) {  // the rival's end
            if (fabsf(ball_.x - them_x_) < PW + BR * 0.6f && fabsf(ball_.y - them_y_) < PH + BR * 0.6f) {
                ball_.z = 2 * (L - BR) - ball_.z;
                const float vz = std::min(cap, v_.z * 1.03f + 0.1f);
                // a loose return, or one aimed at the side I am not on: sharper each stage
                const float skill = std::min(0.85f, 0.2f + 0.07f * float(stage_)), fly = L / vz;
                const float tx = (me_x_ > 0 ? -1.0f : 1.0f) * rng_.range(0.6f, 1.6f), ty = (me_y_ > 0 ? -1.0f : 1.0f) * rng_.range(0.3f, 1.3f);
                const float vx = mixf(v_.x * 0.45f + rng_.range(-1, 1) * 1.6f, (tx - ball_.x) / fly, skill);
                const float vy = mixf(v_.y * 0.45f + rng_.range(-1, 1) * 1.4f, (ty - ball_.y) / fly, skill);
                v_ = {vx, vy, -vz};
                const float curve = stage_ >= 3 ? std::min(5.0f, 1.0f * float(stage_ - 2)) : 0;
                spin_x_ = rng_.range(-curve, curve), spin_y_ = rng_.range(-curve, curve) * 0.6f;
                ripple({ball_.x, ball_.y, L}, 5, RIVAL);
                sparks_.burst(ball_, 8, 2.5f, hex(RIVAL), 0.35f, 0.05f, rng_);
            } else if (ball_.z > L + 0.4f) {
                won();
            }
        }
    }

    void won()
    {
        ++points_;
        score_ += 200 * stage_ + 20 * rally_;
        flash_ = 0.5f, flash_color_ = 0x5AFF9A;
        events_ |= EV_PICKUP;
        sparks_.burst({ball_.x, ball_.y, L - 0.1f}, 30, 4, hex(0x9AFFC0), 0.8f, 0.08f, rng_);
        if (points_ >= POINTS) {
            ++stage_;
            points_ = 0;
            balls_ = std::min(BALLS, balls_ + 1);
            score_ += 500 * (stage_ - 1);
            banner_ = 2.0f;
            events_ |= EV_LEVEL;
        }
        serve(THEIRS);
    }

    void lost()
    {
        flash_ = 0.5f, flash_color_ = 0xFF3A4A;
        events_ |= EV_HIT;
        if (!demo_ && --balls_ <= 0) {
            balls_ = 0;
            over_ = true;
            events_ |= EV_OVER;
            snprintf(ending_, sizeof(ending_), "Out of balls on stage %d", stage_);
            return;
        }
        serve(MINE);
    }

    // For the title screen: meet the ball where it will arrive, a little off
    // centre to angle it, moving to curve it now and then.
    Input autopilot()
    {
        Input in;
        in.absolute = true;
        float tx = 0, ty = 0;
        if (serve_ == NONE && v_.z < 0) {
            predict(ball_, v_, BR, &tx, &ty);
            const float lead = clampf(ball_.z / 3, 0, 1);  // a curving ball: trust the guess less while far
            tx = mixf(tx, ball_.x, lead * 0.3f) + sinf(time_ * 1.3f) * 0.25f + pilot_err_x_;
            ty = mixf(ty, ball_.y, lead * 0.3f) + cosf(time_ * 1.1f) * 0.2f + pilot_err_y_;
        } else if (serve_ == MINE) {
            tx = sinf(time_ * 1.7f) * 0.8f, ty = cosf(time_ * 1.3f) * 0.6f;
            in.action = wait_ < 2.0f;
        } else if (v_.z > 0) {
            // misjudging the next one now and then, more when it is fast
            const float miss = 0.1f + 0.045f * fabsf(v_.z);
            pilot_err_x_ = rng_.range(-miss, miss), pilot_err_y_ = rng_.range(-miss, miss);
        }
        // a hand only moves so fast
        const float reach = 4.2f / 30;
        pilot_x_ += clampf(tx - pilot_x_, -reach, reach), pilot_y_ += clampf(ty - pilot_y_, -reach, reach);
        in.x = clampf(pilot_x_ / ((HW - PW) * 1.3f), -1, 1);
        in.y = clampf(pilot_y_ / ((HW - PH) * 1.3f), -1, 1);
        return in;
    }

    Rng rng_;
    V3 ball_{0, 0, 1}, v_{0, 0, 0};
    float spin_x_ = 0, spin_y_ = 0, me_x_ = 0, me_y_ = 0, me_vx_ = 0, me_vy_ = 0, them_x_ = 0, them_y_ = 0, twist_ = 0;
    float smash_ = 0, flash_ = 0, banner_ = 0, wait_ = 0, time_ = 0, aim_x_ = 0, aim_y_ = 0;
    float pilot_x_ = 0, pilot_y_ = 0, pilot_err_x_ = 0, pilot_err_y_ = 0;  // the title screen's pilot
    uint32_t flash_color_ = 0;
    int stage_ = 1, balls_ = BALLS, points_ = 0, rally_ = 0;
    Serve serve_ = MINE;
    std::vector<Ripple> ripples_;
    Particles sparks_;
    char ending_[48] = "";
    Camera cam_;
    Profile prof_{{"court", "play"}};
};

void Echo::render(uint16_t *fb)
{
    prof_.start();
    cam_.focal = 146;
    // the camera sways a little with my paddle: the tunnel's depth shows
    cam_.look_at({me_x_ * 0.18f, me_y_ * 0.18f, -2.4f}, {me_x_ * 0.05f, me_y_ * 0.05f, L});
    // the walls, a band per metre, darker with depth
    const uint32_t base[4] = {0x1A1050, 0x1A1050, 0x0C1A58, 0x100C3A};  // left, right, floor, ceiling
    const float lit[4] = {0.9f, 0.9f, 1.15f, 0.75f};
    const int glowing = flash_ > 0 ? int(flash_ / 0.5f * 12) : 0;  // a point won or lost lights the court
    for (int k = -3; k < int(L); ++k) {
        const float z0 = float(k), z1 = float(k + 1);
        const float depth = std::max(0.0f, z0 + 0.5f);
        for (int w = 0; w < 4; ++w) {
            V3 q[4];
            if (w < 2) {
                const float x = w == 0 ? -HW : HW;
                q[0] = {x, -HW, z0}, q[1] = {x, HW, z0}, q[2] = {x, HW, z1}, q[3] = {x, -HW, z1};
            } else {
                const float y = w == 2 ? -HW : HW;
                q[0] = {-HW, y, z0}, q[1] = {HW, y, z0}, q[2] = {HW, y, z1}, q[3] = {-HW, y, z1};
            }
            uint16_t c = shade(base[w], lit[w] * (1.35f - depth * 0.085f));
            if (glowing) {
                c = mix565(c, hex(flash_color_), glowing);
            }
            cam_.poly_world(fb, q, 4, c);
        }
    }
    // the far end
    {
        const V3 q[4] = {{-HW, -HW, L}, {HW, -HW, L}, {HW, HW, L}, {-HW, HW, L}};
        cam_.poly_world(fb, q, 4, hex(0x07051A));
        for (int i = -1; i <= 1; ++i) {
            cam_.edge_world(fb, {float(i), -HW, L}, {float(i), HW, L}, hex(0x1A1250));
            cam_.edge_world(fb, {-HW, float(i), L}, {HW, float(i), L}, hex(0x1A1250));
        }
    }
    // neon lines: a ring each metre, and along the walls
    for (int k = 0; k <= int(L); ++k) {
        const float z = float(k);
        const uint16_t c = shade(LINES, 1.2f - z * 0.08f);
        cam_.edge_world(fb, {-HW, -HW, z}, {HW, -HW, z}, c);
        cam_.edge_world(fb, {HW, -HW, z}, {HW, HW, z}, c);
        cam_.edge_world(fb, {HW, HW, z}, {-HW, HW, z}, c);
        cam_.edge_world(fb, {-HW, HW, z}, {-HW, -HW, z}, c);
    }
    for (int i = -1; i <= 1; ++i) {
        const float s = float(i);
        const uint16_t c = hex(0x2A1C80);
        cam_.edge_world(fb, {-HW, s, -3}, {-HW, s, L}, c);
        cam_.edge_world(fb, {HW, s, -3}, {HW, s, L}, c);
        cam_.edge_world(fb, {s, -HW, -3}, {s, -HW, L}, c);
        cam_.edge_world(fb, {s, HW, -3}, {s, HW, L}, c);
    }
    prof_.mark(0);
    // echoes: squares spreading over the wall a bounce struck
    for (const Ripple &r : ripples_) {
        const float s = 0.15f + r.t * 1.8f;
        const uint16_t c = mix565(hex(0x1A1050), hex(r.color), int(32 * (1 - r.t / 0.6f)));  // fading into the wall
        V3 q[4];
        const V3 &a = r.at;
        if (r.wall < 2) {
            q[0] = {a.x, a.y - s, a.z - s}, q[1] = {a.x, a.y + s, a.z - s}, q[2] = {a.x, a.y + s, a.z + s}, q[3] = {a.x, a.y - s, a.z + s};
        } else if (r.wall < 4) {
            q[0] = {a.x - s, a.y, a.z - s}, q[1] = {a.x + s, a.y, a.z - s}, q[2] = {a.x + s, a.y, a.z + s}, q[3] = {a.x - s, a.y, a.z + s};
        } else {
            q[0] = {a.x - s, a.y - s, a.z}, q[1] = {a.x + s, a.y - s, a.z}, q[2] = {a.x + s, a.y + s, a.z}, q[3] = {a.x - s, a.y + s, a.z};
        }
        for (int i = 0; i < 4; ++i) {
            V3 p = q[i], e = q[(i + 1) % 4];
            // kept on the wall
            p.x = clampf(p.x, -HW, HW), p.y = clampf(p.y, -HW, HW), e.x = clampf(e.x, -HW, HW), e.y = clampf(e.y, -HW, HW);
            p.z = clampf(p.z, 0, L), e.z = clampf(e.z, 0, L);
            cam_.edge_world(fb, p, e, c);
        }
    }
    // the rival's paddle at the far end
    {
        const V3 q[4] = {{them_x_ - PW, them_y_ - PH, L - 0.02f}, {them_x_ + PW, them_y_ - PH, L - 0.02f},
            {them_x_ + PW, them_y_ + PH, L - 0.02f}, {them_x_ - PW, them_y_ + PH, L - 0.02f}
        };
        cam_.tint_world(fb, q, 4, hex(RIVAL), 12);
        for (int i = 0; i < 4; ++i) {
            cam_.edge_world(fb, q[i], q[(i + 1) % 4], hex(RIVAL));
        }
    }
    // the ball: its ring on the walls, its shadow on the floor, itself
    const bool show_ball = ball_.z < L + 0.3f;
    if (show_ball) {
        const float z = clampf(ball_.z, 0, L);
        const uint16_t c = hex(0x8AF8FF);
        cam_.edge_world(fb, {-HW, -HW, z}, {HW, -HW, z}, c);
        cam_.edge_world(fb, {HW, -HW, z}, {HW, HW, z}, c);
        cam_.edge_world(fb, {HW, HW, z}, {-HW, HW, z}, c);
        cam_.edge_world(fb, {-HW, HW, z}, {-HW, -HW, z}, c);
        const float s = BR * (1.3f - (ball_.y + HW) * 0.12f);
        V3 ring[8];
        for (int i = 0; i < 8; ++i) {
            const float a = float(i) * TAU / 8;
            ring[i] = {ball_.x + cosf(a) * s * 1.4f, -HW + 0.01f, ball_.z + sinf(a) * s};
        }
        cam_.tint_world(fb, ring, 8, 0, 16);
        if (ball_.z > 0) {
            cam_.glow_at(fb, ball_, BR * 2.6f, hex(0x1A6A80), 0, 30);
            cam_.glow_at(fb, ball_, BR, hex(0xE8FFFF), 0.75f, 24);
        }
    }
    sparks_.draw(fb, cam_);
    // my paddle: glass, its frame, a cross; bright while a smash is ready
    {
        const float z = 0.0f;
        const V3 q[4] = {{me_x_ - PW, me_y_ - PH, z}, {me_x_ + PW, me_y_ - PH, z}, {me_x_ + PW, me_y_ + PH, z}, {me_x_ - PW, me_y_ + PH, z}};
        cam_.tint_world(fb, q, 4, hex(ME), smash_ > 0 ? 12 : 7);
        const uint16_t frame = smash_ > 0 ? hex(0xFFFFFF) : hex(ME);
        for (int i = 0; i < 4; ++i) {
            cam_.edge_world(fb, q[i], q[(i + 1) % 4], frame);
        }
        cam_.edge_world(fb, {me_x_ - 0.12f, me_y_, z}, {me_x_ + 0.12f, me_y_, z}, frame);
        cam_.edge_world(fb, {me_x_, me_y_ - 0.12f, z}, {me_x_, me_y_ + 0.12f, z}, frame);
    }
    if (show_ball && ball_.z <= 0) {  // past me: in front of the glass
        cam_.glow_at(fb, ball_, BR * 2.6f, hex(0x6A1A20), 0, 40);
        cam_.glow_at(fb, ball_, BR, hex(0xFFE0E0), 0.75f, 30);
    }
    prof_.mark(1);
}

}  // namespace

std::unique_ptr<Game> make_echo()
{
    return std::make_unique<Echo>();
}

}  // namespace games
