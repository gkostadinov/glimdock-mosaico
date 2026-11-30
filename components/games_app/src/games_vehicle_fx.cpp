// SPDX-License-Identifier: Apache-2.0
// What a vehicle throws up, leaves behind and wears (games_vehicle.h).
#include "games_vehicle.h"

namespace games {

namespace {
uint32_t vary(Rng &r, uint32_t c, float k)
{
    return mixhex(c, r.f() < 0.5f ? 0x000000 : 0xFFFFFF, r.f() * k);
}
// Emits about rate a second over dt: whole ones, then the rest by chance.
template <class F>
void emit(Rng &r, float rate, float dt, F make)
{
    for (float n = rate * dt; n > 0; n -= 1) {
        if (r.f() < n) {
            make();
        }
    }
}
}  // namespace

void VehicleFx::clear()
{
    dirt = dust = snow = wet = tide = 0;
    n_spots = 0;
    ant_x = ant_z = ant_vx_ = ant_vz_ = 0;
    for (WheelMark &m : marks_) {
        m = WheelMark{};
    }
}

void VehicleFx::wheel_fx(int k, float dt, const Vehicle &v, WheelFxWorld &world, Fx &fx, Splats &splats, float now)
{
    Rng &rng = fx.rng;
    const VehicleWheel &w = v.wheel[k];
    V3 ax, fw, up;
    v.wheel_axes(k, &ax, &fw, &up);
    const float spd = v.speed(), sp = fabsf(spd), dir = spd >= 0 ? 1.f : -1.f;
    const float spin = std::min(1.f, sp / 12) + std::max(0.f, w.slip - 0.7f) * 1.5f;  // how hard the tyre throws
    const V3 patch = w.cp - fw * (0.12f * dir) + w.n * 0.04f;                         // the back of the contact patch
    const float dry = 1 - wet;                                                        // wet tyres raise no dust
    auto thrown = [&](float lo, float hi, float a0 = 0.52f, float a1 = 1.05f) {      // off the tread: back and up
        const float a = rng.range(a0, a1), s = rng.range(lo, hi);
        return v.v * 0.35f + (fw * (-dir * cosf(a)) + w.n * sinf(a)) * s + ax * rng.range(-0.6f, 0.6f);
    };
    auto billow = [&](float spread) {  // a cloud spreading across the track, drifting out and up
        return v.v * 0.25f + ax * rng.range(-spread, spread) - fw * (dir * rng.range(0.2f, 1.f)) + V3{0, rng.range(0.3f, 0.8f), 0};
    };
    const SurfaceLook s = world.surface_look(w.surface);
    if (w.water) {
        float level = w.cp.y;
        world.water(w.cp.x, w.cp.z, &level);
        if (!marks_[k].was_water && sp > 2) {  // the plunge: a crown of sheets, drops, spray
            for (int i = 0; i < 12; ++i) {
                const float a = rng.range(0, TAU);
                fx.emit(FX_BLADE, w.cp + V3{0, 0.05f, 0}, v.v * 0.25f + V3{cosf(a) * rng.range(1.2f, 2.6f), rng.range(3.f, 5.f), sinf(a) * rng.range(1.2f, 2.6f)},
                        rng.range(0.08f, 0.14f), rng.range(0.45f, 0.65f), 0xF8FCFF);
            }
            for (int i = 0; i < 20; ++i) {
                const float a = rng.range(0, TAU);
                fx.emit(FX_DROP, w.cp + V3{0, 0.1f, 0}, v.v * 0.3f + V3{cosf(a) * rng.range(1, 3.5f), rng.range(2.5f, 5.f), sinf(a) * rng.range(1, 3.5f)},
                        rng.range(0.025f, 0.05f), 1.2f, 0xEAF4FA);
            }
            for (int i = 0; i < 5; ++i) {
                fx.emit(FX_MIST, w.cp + V3{rng.range(-0.4f, 0.4f), rng.range(0.2f, 0.6f), rng.range(-0.4f, 0.4f)}, v.v * 0.3f + V3{0, rng.range(0.5f, 1.5f), 0},
                        rng.range(0.25f, 0.4f), rng.range(0.5f, 0.8f), 0xF2F8FC, 1, 1.0f);
            }
        }
        emit(rng, sp * 1.4f, dt, [&] {
            fx.emit(FX_BLADE, patch + V3{0, 0.05f, 0}, thrown(2.f + sp * 0.15f, 3.f + sp * 0.25f), rng.range(0.06f, 0.11f), rng.range(0.35f, 0.5f), 0xF8FCFF);
        });
        emit(rng, sp * 4, dt, [&] {
            fx.emit(FX_DROP, patch + V3{0, 0.1f, 0}, thrown(2.5f + sp * 0.2f, 3.5f + sp * 0.3f), rng.range(0.02f, 0.045f), 1.2f, 0xEAF4FA);
        });
        emit(rng, sp * 0.6f, dt, [&] {
            fx.emit(FX_MIST, patch + V3{0, 0.25f, 0}, billow(0.6f), rng.range(0.18f, 0.3f), rng.range(0.4f, 0.7f), 0xF2F8FC, 1, 0.8f);
        });
        if (sp > 0.8f) {  // churned water round the tyre
            emit(rng, 8, dt, [&] {
                splats.add({{w.cp.x + rng.range(-0.25f, 0.25f), level + 0.025f, w.cp.z + rng.range(-0.25f, 0.25f)}, {0, 0, 0}, rng.range(0.12f, 0.24f), now, 2.f,
                                                                                                                                      rng.range(0, TAU), 0xF4FAFF, 22, true});
            });
        }
        return;
    }
    switch (s.kind) {
    case SURF_MUD: {  // a rooster tail of wet clods, and some sticks to the body
        const uint32_t wetmud = mixhex(s.soil, 0x3C2819, 0.55f);
        emit(rng, (fx.count() > Fx::MAX / 2 ? 50.f : 110.f) * spin, dt, [&] {  // (fewer once the air is full of them: each costs a polygon)
            const bool small = rng.f() < 0.7f;
            fx.emit(FX_MUD, patch, thrown(3.f + spin, 5.f + 1.5f * spin, 0.95f, 1.35f), small ? rng.range(0.02f, 0.04f) : rng.range(0.05f, 0.1f), 2.f,
                    vary(rng, wetmud, 0.2f));
        });
        emit(rng, 30 * spin, dt, [&] {
            const bool front = v.spec.mounts[k].z > 0, back = !front && rng.f() < 0.3f;
            const float h = rng.f() * rng.f();   // most low, fewer higher up
            const float fan = h * 0.9f + 0.25f;  // a fan behind the wheel, wider as it climbs
            BodySpot b{
                uint8_t(back ? 2 : (v.spec.mounts[k].x < 0 ? 0 : 1)),
                back ? rng.range(-half_w * 0.95f, half_w * 0.95f) : v.spec.mounts[k].z - dir * rng.range(0.25f, 0.25f + fan), 0.07f + 0.45f * h,
                          (0.03f + 0.05f * rng.f()) * (1.15f - h), rng.range(0, TAU), vary(rng, wetmud, 0.15f)};
            if (n_spots < MAX_SPOTS)
            {
                spots[n_spots++] = b;
            } else
            {
                spots[rng.below(MAX_SPOTS)] = b;
            }
        });
        break;
    }
    case SURF_POWDER:  // deep snow: powder and clumps
        emit(rng, 22 * spin, dt, [&] {
            fx.emit(FX_POWDER, patch + V3{0, 0.15f, 0}, billow(1.2f) + thrown(0.5f, 1.5f) * 0.4f, rng.range(0.16f, 0.26f), rng.range(1.3f, 2.f), 0xF6F9FC, 1,
                                                                                             0.35f);
        });
        emit(rng, 12 * spin, dt, [&] {
            fx.emit(FX_GRIT, patch, thrown(2.5f + 2 * spin, 4.f + 2 * spin), rng.range(0.03f, 0.07f), 1.5f, 0xF8FBFE);
        });
        break;
    case SURF_SAND:  // a big plume that climbs and lingers
        emit(rng, (v.spec.mounts[k].z < 0 ? 10.f : 4.f) * spin * dry, dt, [&] {
            fx.emit(FX_DUST, patch + V3{rng.range(-0.3f, 0.3f), 0.2f, 0}, billow(1.1f), rng.range(0.26f, 0.36f), rng.range(3.f, 4.2f), vary(rng, s.soil, 0.04f), 1,
                                                                                           0.42f);
        });
        emit(rng, 8 * spin, dt, [&] {
            fx.emit(FX_GRIT, patch, thrown(2.f + 2 * spin, 3.5f + 2 * spin), rng.range(0.012f, 0.025f), 1.f, vary(rng, s.soil, 0.2f));
        });
        break;
    case SURF_DUST:  // the rear tyres raise it (the front ones drive into theirs), as much as the ground is dry
        emit(rng, (v.spec.mounts[k].z < 0 ? 900 : 200) * s.dust * dry * spin, dt, [&] {
            fx.emit(FX_DUST, patch + V3{rng.range(-0.3f, 0.3f), 0.15f, 0}, billow(1.f), rng.range(0.16f, 0.24f), rng.range(1.6f, 2.4f), vary(rng, s.soil, 0.05f), 1,
                                                                                           0.25f);
        });
        emit(rng, 4 * std::min(spin, 1.2f), dt, [&] {
            fx.emit(FX_GRIT, patch, thrown(2.f + 2 * spin, 3.5f + spin), rng.range(0.012f, 0.025f), 1.f, vary(rng, mixhex(s.soil, 0xFFFFFF, 0.1f), 0.2f));
        });
        break;
    case SURF_ICE:  // spinning on ice: shards
        emit(rng, std::max(0.f, w.slip - 0.6f) * 16, dt, [&] {
            fx.emit(FX_GRIT, patch, thrown(2.f, 3.f), rng.range(0.015f, 0.03f), 0.8f, 0xEEF8FF);
        });
        break;
    case SURF_TURF:  // turf torn up when spinning
        if (w.slip > 0.9f && sp > 1) {
            emit(rng, (w.slip - 0.9f) * 14, dt, [&] {
                fx.emit(FX_GRIT, patch, thrown(2.5f, 4.f), rng.range(0.02f, 0.04f), 1.f, vary(rng, s.soil, 0.2f));
            });
        }
        break;
    default:
        break;
    }
}

void VehicleFx::step(float dt, const Vehicle &v, WheelFxWorld &world, Fx &fx, Tracks &tracks, Splats &splats, float now, bool snowing)
{
    Rng &rng = fx.rng;
    const float sp = fabsf(v.speed());
    bool wading = false;
    float level = -1e9f;
    for (int k = 0; k < 4; ++k) {
        const VehicleWheel &w = v.wheel[k];
        WheelMark &m = marks_[k];
        if (!w.contact) {
            m.ok = false;
            continue;
        }
        V3 ax, fw, up;
        v.wheel_axes(k, &ax, &fw, &up);
        const SurfaceLook s = world.surface_look(w.surface);
        const bool leave = !w.rock && !w.water && s.track_k > 0;
        const V3 side = norm(ax - w.n * dot(ax, w.n)) * (track_w * 0.45f);
        const V3 c = w.cp + w.n * 0.03f, l = c - side, r = c + side;
        const bool far = length(c - (m.l + m.r) * 0.5f) > 0.3f;
        if (leave && m.ok && far) {
            tracks.add({{m.l, m.r, r, l}, now, 60, s.track, uint8_t(s.track_k)});
        }
        if (!m.ok || far) {
            m.l = l, m.r = r, m.ok = leave;
        }
        // mud on the body (washed off in water), dust settling on it
        if (w.water) {
            dirt = std::max(0.f, dirt - dt * 0.05f * sp);
            wading = true;
            world.water(w.cp.x, w.cp.z, &level);
        } else {
            const float rate = s.dirt * sp;
            dirt = std::min(1.f, dirt + dt * rate);
            dirt_col = mixc(dirt_col, c3(s.soil), std::min(1.f, dt * rate * 4));
            if (s.dust > 0 && !snowing) {
                const float dr = s.dust * sp;
                dust = std::min(1.f, dust + dt * dr);
                dust_col = mixc(dust_col, c3(mixhex(s.soil, 0xFFFFFF, 0.25f)), std::min(1.f, dt * dr * 3));
            }
        }
        wheel_fx(k, dt, v, world, fx, splats, now);
        m.was_water = w.water;
    }
    if (wading && sp > 0.8f && level > -1e8f) {  // a bow wave ahead, a wake spreading in a V behind
        const V3 f = norm(V3{v.bz.x, 0, v.bz.z}), r = norm(cross(V3{0, 1, 0}, f));
        emit(rng, 4 + sp * 1.2f, dt, [&] {
            const V3 p = v.p + f * rng.range(2.1f, 2.4f) + r * rng.range(-0.9f, 0.9f);
            splats.add({{p.x, level + 0.03f, p.z}, f * (sp * 0.3f), rng.range(0.14f, 0.26f), now, 1.2f, rng.range(0, TAU), 0xF4FAFF, 24, true});
        });
        for (int s = -1; s <= 1; s += 2) {
            emit(rng, 3 + sp, dt, [&] {
                const V3 p = v.p + f * rng.range(-1.2f, 1.9f) + r * (1.05f * float(s));
                splats.add({{p.x, level + 0.03f, p.z}, r * (float(s) * sp * 0.4f), rng.range(0.1f, 0.2f), now, 3.f, rng.range(0, TAU), 0xF4FAFF, 22, true});
            });
        }
    }
    // what it wears
    if (wading) {  // wet through, mud and dust washing off
        wet = 1;
        tide = std::max(tide, clampf(v.spec.com.y + (level - v.p.y) / std::max(0.3f, v.by.y), 0.f, 0.5f));
        dust = std::max(0.f, dust - dt * 0.5f);
        snow = std::max(0.f, snow - dt * 0.4f);
        if (n_spots > 0 && rng.f() < dt * 20) {
            spots[rng.below(n_spots)] = spots[n_spots - 1];
            --n_spots;
        }
    } else {
        wet = std::max(0.f, wet - dt * (snowing ? 0.02f : 0.06f));  // dries (slowly in the cold)
        if (wet < 0.15f) {
            tide = 0;
        }
    }
    if (snowing) {  // snow settles on top, and blows off at speed
        snow = std::min(1.f, snow + dt * 0.035f);
        if (snow > 0.15f && sp > 9) {
            snow = std::max(0.f, snow - dt * 0.004f * sp);
            emit(rng, sp * 1.2f * snow, dt, [&] {
                fx.emit(FX_POWDER, v.at({rng.range(-0.6f, 0.6f), 1.42f, rng.range(-0.5f, 0.5f)}), v.v * 0.6f + V3{rng.range(-0.5f, 0.5f), 0.4f, 0} - v.bz * 2.f,
                rng.range(0.1f, 0.18f), rng.range(0.8f, 1.2f), 0xF6F9FC, 1, 0.3f);
            });
        }
    } else if (snow > 0) {  // it melts, and wets the body
        snow = std::max(0.f, snow - dt * 0.08f);
        wet = std::max(wet, std::min(1.f, snow * 2));
    }
    if (wet > 0.25f && !wading) {  // dripping from the sills and bumpers
        emit(rng, wet * 24, dt, [&] {
            const float side = rng.f() < 0.5f ? -1.f : 1.f;
            const V3 p = rng.f() < 0.75f ? v.at({half_w * 0.92f * side, 0.06f, rng.range(back_z + 0.2f, -back_z - 0.4f)})
                : v.at({rng.range(-0.7f, 0.7f), 0.08f, rng.f() < 0.5f ? -back_z + 0.1f : back_z - 0.1f});
            fx.emit(FX_DROP, p, v.v * 0.9f + V3{0, -0.4f, 0}, rng.range(0.02f, 0.035f), 1.f, 0xEAF4FA);
        });
    }
    if (v.ctl.throttle > 0.7f) {  // exhaust: a faint, small, pale puff when it labours
        emit(rng, 6 * (v.ctl.throttle - 0.7f), dt, [&] {
            fx.emit(FX_SMOKE, v.at(exhaust), v.v * 0.6f - v.bz * 0.9f + V3{rng.range(-0.2f, 0.2f), 0.25f, 0}, 0.04f, rng.range(0.4f, 0.6f), 0xB4B4B0, 0.5f, 0.25f);
        });
    }
    // the antenna's whip: a spring pushed by how the body accelerates and turns
    const float ax = dot(v.accel, v.bx), az = dot(v.accel, v.bz);
    const V3 turn = cross(v.w, v.by);
    ant_vx_ += (ant_x * -55.f - ant_vx_ * 3.5f - ax * 0.06f - dot(turn, v.bx) * 0.6f) * dt;
    ant_vz_ += (ant_z * -55.f - ant_vz_ * 3.5f - az * 0.06f - dot(turn, v.bz) * 0.6f) * dt;
    ant_x = clampf(ant_x + ant_vx_ * dt, -0.6f, 0.6f);
    ant_z = clampf(ant_z + ant_vz_ * dt, -0.6f, 0.6f);
}

}  // namespace games
