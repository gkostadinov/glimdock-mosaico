// SPDX-License-Identifier: Apache-2.0
// A vehicle for the games (games_vehicle.h).
#include "games_vehicle.h"

namespace games {

namespace {
constexpr int NS = 7;
const float SAMPLE_SIN[NS] = {-0.866f, -0.643f, -0.342f, 0, 0.342f, 0.643f, 0.866f};  // -60 .. 60 degrees
const float SAMPLE_COS[NS] = {0.5f, 0.766f, 0.94f, 1, 0.94f, 0.766f, 0.5f};
}  // namespace

void Vehicle::place(V3 at_point, float yaw, float roll)
{
    bz = {sinf(yaw), 0, cosf(yaw)};
    bx = {cosf(yaw), 0, -sinf(yaw)};
    by = {0, 1, 0};
    if (roll != 0) {
        const V3 x = bx, y = by;
        bx = x * cosf(roll) + y * sinf(roll);
        by = y * cosf(roll) - x * sinf(roll);
    }
    p = at_point;
    v = w = accel = {0, 0, 0};
    steer = 0;
    for (VehicleWheel &wh : wheel) {
        wh = VehicleWheel{};
    }
    winch_on = reeling = false;
}

void Vehicle::wheel_axes(int k, V3 *axle, V3 *fwd, V3 *up) const
{
    const float st = k < 2 ? steer : 0;
    const float side = spec.mounts[k].x < 0 ? -1.f : 1.f;
    *fwd = norm(bz * cosf(st) + bx * sinf(st));
    *axle = norm(bx * cosf(st) - bz * sinf(st)) * side;
    *up = by;
}

void Vehicle::step(float dt, VehicleWorld &world)
{
    const VehicleSpec &s = spec;
    V3 F{0, -9.81f * s.mass, 0}, T{0, 0, 0};
    auto apply = [&](V3 at_point, V3 f) {
        F = F + f;
        T = T + cross(at_point - p, f);
    };
    F = F - v * (1.4f * length(v));
    {
        const float want = ctl.steer * s.steer_max, rate = (fabsf(want) < fabsf(steer) ? s.steer_return : s.steer_rate) * dt;
        steer += clampf(want - steer, -rate, rate);
    }

    // where each rim meets the ground: samples round the lower rim
    for (int k = 0; k < 4; ++k) {
        VehicleWheel &wh = wheel[k];
        V3 ax, fw, up;
        wheel_axes(k, &ax, &fw, &up);
        const V3 down = by * -1, M = at(s.mounts[k]);
        wh.ext_prev = wh.ext;
        wh.contact = wh.water = false;
        wh.slip_prev = wh.slip;
        wh.load = wh.slip = 0;
        if (by.y < 0.25f) {  // on its side or roof: the body takes it
            wh.ext = s.ext_max;
            continue;
        }
        float best = 1e9f, bs = 0, bc = 1;
        Contact hit{};
        for (int i = 0; i < NS; ++i) {
            const V3 rim = down * SAMPLE_COS[i] + fw * SAMPLE_SIN[i];
            const V3 P = M + down * s.ext_max + rim * s.radius;
            const Contact c = world.touch(P.x, P.z);
            const float e = s.ext_max - (c.h - 0.35f * wh.sink - P.y) / by.y;  // (in a rut the body settles with the wheel: the spring keeps most of its load)
            if (e < best) {
                best = e, bs = SAMPLE_SIN[i], bc = SAMPLE_COS[i], hit = c;
            }
        }
        wh.best = best;
        if (best >= s.ext_max) {
            wh.ext = s.ext_max;
            wh.bump_prev = 0;
            continue;
        }
        wh.contact = true;
        wh.ext = std::max(best, s.ext_min);
        const V3 rim = down * bc + fw * bs;
        wh.cp = M + down * wh.ext + rim * s.radius;
        wh.n = rim * -1;
        wh.rock = hit.rock, wh.ice = hit.ice, wh.surface = hit.surface;
        {
            // soft ground: a spinning tyre digs itself in, a rolling one climbs out (aired down, it floats more)
            const float deep = world.sink_at(wh.cp.x, wh.cp.z, wh.surface) * (ctl.aired ? 0.6f : 1.f);
            const float want = deep * clampf(0.3f + 0.7f * (wh.slip_prev - 0.8f), 0.3f, 1.f);
            wh.sink += clampf(want - wh.sink, -0.35f * dt, (want > wh.sink ? 0.22f : 0.f) * dt);
        }
        float level;
        wh.water = world.water(wh.cp.x, wh.cp.z, &level) && wh.cp.y < level - 0.05f;
    }
    // springs, dampers, bump stops, anti-roll bars
    float fs[4];
    for (int k = 0; k < 4; ++k) {
        VehicleWheel &wh = wheel[k];
        fs[k] = 0;
        if (!wh.contact) {
            continue;
        }
        const float bump = std::max(0.f, s.ext_min - wh.best);
        fs[k] = clampf(s.spring * (s.free_len - wh.ext) + s.damper * (wh.ext_prev - wh.ext) / dt, 0, 24000);
        wh.hit = std::max(wh.hit, (wh.ext_prev - wh.ext) / dt);
        if (bump > 0) {
            fs[k] += 150000 * bump + 6000 * std::max(0.f, (bump - wh.bump_prev) / dt);
        }
        wh.bump_prev = bump;
    }
    for (int axle = 0; axle < 2; ++axle) {
        VehicleWheel &l = wheel[axle * 2], &r = wheel[axle * 2 + 1];
        const float arb = s.arb * (r.ext - l.ext);
        if (l.contact) {
            fs[axle * 2] = std::max(0.f, fs[axle * 2] + arb);
        }
        if (r.contact) {
            fs[axle * 2 + 1] = std::max(0.f, fs[axle * 2 + 1] - arb);
        }
    }
    // tyres: what each can take, then the drive the differentials give it
    float cap[4], load[4];
    for (int k = 0; k < 4; ++k) {
        const VehicleWheel &wh = wheel[k];
        load[k] = wh.contact ? fs[k] / std::max(0.45f, dot(wh.n, by)) : 0;
        cap[k] = wh.contact ? world.grip(wh.surface, ctl.aired) * (wh.rock && ctl.aired ? 1.1f : 1) * load[k] : 0;
    }
    const float gear = (ctl.low_range ? s.low_speed : 1) * (ctl.aired ? 0.85f : 1);
    for (int k = 0; k < 4; ++k) {
        VehicleWheel &wh = wheel[k];
        if (!wh.contact) {
            continue;
        }
        V3 ax, fw, up;
        wheel_axes(k, &ax, &fw, &up);
        wh.load = load[k];
        const V3 lon = norm(fw - wh.n * dot(fw, wh.n));
        const V3 lat = norm(cross(wh.n, lon));
        const V3 vc = v + cross(w, wh.cp - p);
        const float vlon = dot(vc, lon), vlat = dot(vc, lat);
        // sideways: stiff at first, giving way as it nears the grip (a slide builds instead of snapping)
        float flat = -vlat * (ctl.aired ? 7500.f : 9000.f), flon = 0;
        if (cap[k] > 0) {
            flat /= 1 + fabsf(flat) / (cap[k] * 1.6f);
        }
        if (ctl.throttle != 0) {
            const float sgn = ctl.throttle > 0 ? 1.f : -1.f, vdir = vlon * sgn;  // the speed the way it drives
            const float vmax = (sgn > 0 ? s.top_speed : s.reverse_speed) * gear;
            float d = fabsf(ctl.throttle) * std::min(s.drive * (ctl.low_range ? s.low_pull : 1), s.power / std::max(fabsf(vlon), 1.f));
            d *= clampf(1 - vdir / vmax, 0, 1) * 0.6f + 0.4f * (vdir < vmax ? 1.f : 0.f);
            wh.free_spin = 0;
            if (!ctl.diff_lock) {  // an open differential: the axle's weaker wheel limits both (and spins)
                const int o = k ^ 1;
                // (a little of the gripping wheel's pull still gets through: s.diff_bias, a worn limited slip)
                const float lo = std::max(0.f, std::min(cap[k], cap[o])), hi = std::max(0.f, std::max(cap[k], cap[o]));
                const float lim = lo * 0.9f + (hi - lo) * (ctl.low_range ? std::max(s.diff_bias, s.low_bias) : s.diff_bias);
                if (d > lim && cap[k] <= cap[o]) {
                    wh.free_spin = clampf((d - lim) / std::max(d, 1.f) * 1.5f, 0, 1);
                }
                d = std::min(d, lim);
            }
            flon += d * sgn;
        }
        if (ctl.brake > 0) {
            flon -= clampf(vlon * 9000, -ctl.brake * s.brake, ctl.brake * s.brake);
        }
        // Standing still, a tyre holds where it stands (static friction): a spring to that spot, sideways always
        // and along it as far as the brake holds; without it the forces above only resist motion, and a parked
        // truck crept down a slope. A slip past the spring (or moving off) lets go.
        if (ctl.throttle == 0 && fabsf(vlon) < 0.3f && fabsf(vlat) < 0.3f) {
            if (!wh.held) {
                wh.anchor = wh.cp, wh.held = true;
            }
            const V3 off = wh.cp - wh.anchor;
            const float olon = dot(off, lon), olat = dot(off, lat);
            if (olon * olon + olat * olat > 0.2f * 0.2f) {
                wh.anchor = wh.cp;  // it slipped: hold from here
            } else {
                flat += -olat * 60000 - vlat * 4000;
                if (ctl.brake > 0) {
                    flon += clampf(-olon * 60000 - vlon * 4000, -ctl.brake * s.brake, ctl.brake * s.brake);
                }
            }
        } else {
            wh.held = false;
        }
        flon -= vlon * (60 + world.drag(wh.surface) + (wh.water ? 600 : 0) + (ctl.aired ? 40 : 0) + 5000 * wh.sink);  // (a rut holds it back)
        // dug in past a fifth of a metre: the bog's suck, however slowly it creeps (a weak drive stays put); the
        // ground's, not the tyre's, so past the grip's limit below
        const float bog_max = 7000 * std::max(0.f, wh.sink - 0.2f), bog = -clampf(vlon * 20000, -bog_max, bog_max);
        const float dem = sqrtf(flat * flat + flon * flon);
        wh.slip = std::max(cap[k] > 0 ? dem / cap[k] : 0, ctl.throttle != 0 && wh.free_spin > 0 ? 1 + wh.free_spin : 0.f);  // (the light wheel spinning: slipping)
        if (dem > cap[k] && dem > 0) {
            const float kinetic = 1 - 0.15f * clampf((dem / cap[k] - 1) * 2, 0, 1);  // sliding grips a little less than rolling: a slide stays loose
            flat *= cap[k] * kinetic / dem;
            flon *= cap[k] * kinetic / dem;
        }
        apply(wh.cp, wh.n * load[k] + lon * (flon + bog) + lat * flat);
    }
    // the hull against the ground
    impact = std::max(0.f, impact - dt * 4);
    for (int i = 0; i < s.hull_n; ++i) {
        const V3 P = at(s.hull[i]);
        const Contact g = world.touch(P.x, P.z);
        if (P.y >= g.h) {
            continue;
        }
        const float depth = (g.h - P.y) * g.n.y;
        const V3 vp = v + cross(w, P - p);
        const float vn = dot(vp, g.n);
        impact = std::max(impact, -vn);
        const float fn = std::max(0.f, 120000 * depth - 4000 * vn);
        V3 ft = (vp - g.n * vn) * -3000;
        const float ftl = length(ft);
        if (ftl > 0.7f * fn) {
            ft = ft * (0.7f * fn / ftl);
        }
        apply(P, g.n * fn + ft);
    }
    // the winch: a cable from the bumper to the anchor, shortening while it reels
    tension = 0;
    if (winch_on) {
        const V3 hook = at(winch_mount);
        const V3 d = anchor - hook;
        const float l = length(d);
        if (reeling) {
            cable = std::max(1.0f, std::min(cable, l) - winch_speed * dt);
        }
        if (l > cable) {
            tension = std::min(winch_force, (l - cable) * 60000);
            apply(hook, d * (tension / std::max(l, 0.01f)));
        }
    }

    accel = F * (1 / s.mass);
    v = v + accel * dt;
    p = p + v * dt;
    const V3 tb{dot(T, bx), dot(T, by), dot(T, bz)};
    w = w + (bx * (tb.x / s.inertia.x) + by * (tb.y / s.inertia.y) + bz * (tb.z / s.inertia.z)) * dt;
    w = w * (1 - 0.5f * dt);
    bx = bx + cross(w, bx) * dt;
    by = by + cross(w, by) * dt;
    bz = bz + cross(w, bz) * dt;
    bz = norm(bz);
    bx = norm(cross(by, bz));
    by = cross(bz, bx);
    for (VehicleWheel &wh : wheel) {  // a wheel turns with the ground, and spins up when it loses its grip under power
        const float roll = dot(v, bz);
        const float spin_up = wh.contact && ctl.throttle != 0 && wh.slip > 1 ? ctl.throttle * std::min(1.f, wh.slip - 1) * (9 + 9 * wh.free_spin) : 0;
        wh.spin += (wh.contact ? roll + spin_up : roll * 0.9f + ctl.throttle * 4) * dt / s.radius;
    }
}

}  // namespace games
