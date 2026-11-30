// SPDX-License-Identifier: Apache-2.0
// A sky for the games' 3D scenes (games_sky.h).
#include "games_sky.h"

namespace games {

// The night sky's stars, worked out once: all over the sky, and a band of faint ones close together along a
// great circle tilted across it.
void Sky::make_stars()
{
    for (int k = 0; k < 220; ++k) {
        V3 d;
        if (k < 150) {
            const float az = hash2(k, 1, 501) * TAU, el = asinf(0.08f + 0.92f * hash2(k, 2, 502));
            d = {cosf(el) * sinf(az), sinf(el), cosf(el) * cosf(az)};
        } else {
            const float t = hash2(k, 3, 503) * TAU, off = (hash2(k, 4, 504) - 0.5f) * 0.18f;
            d = norm(V3{cosf(t), 0.55f * sinf(t) + off, 0.83f * sinf(t) - off});
        }
        const float b = k < 150 ? 0.35f + 0.65f * hash2(k, 5, 505) * hash2(k, 6, 506) : 0.22f + 0.2f * hash2(k, 7, 507);
        const float h = hash2(k, 9, 509);
        stars_[k] = {int8_t(d.x * 127), int8_t(d.y * 127), int8_t(d.z * 127), uint8_t(b * 255), uint8_t(h < 0.2f ? 1 : h > 0.85f ? 2 : 0),
                     uint8_t(20 + 60 * hash2(k, 8, 508))
                    };
    }
    stars_made_ = true;
}

// The night sky over the gradient (the land is drawn over it later): the stars by their own light, twinkling;
// the moon, a disc with darker seas and a halo.
void Sky::draw_night(uint16_t *fb, const Camera &cam, const SkyStyle &st, float time) const
{
    if (st.stars > 0.02f) {
        static const uint16_t COL[3] = {to565(C3{245, 245, 255}), to565(C3{255, 226, 190}), to565(C3{200, 215, 255})};
        const int k32 = int(st.stars * 32 * 256);
        for (int k = 0; k < 220; ++k) {
            const Star &s = stars_[k];
            if (s.y < 10) {  // (under the horizon's haze)
                continue;
            }
            P2 p;
            if (!cam.screen(cam.pos + V3{float(s.x), float(s.y), float(s.z)} * 8, &p)) {
                continue;
            }
            const int x = int(p.x), y = int(p.y);
            if (x < 0 || y < 0 || x >= W || y >= H || float(s.y) * (1 / 127.f) < std::max(std::max(pf_[x >> 1], pn_[x >> 1]), pl_[x >> 1]) + 0.004f) {
                continue;  // (off the frame, or behind the ridges)
            }
            // (a twinkle: a triangle wave, 0.75..1)
            const uint32_t ph = (uint32_t(time * float(s.rate) * 2.6f) + uint32_t(k) * 37u) & 255u;
            const int tw = 192 + int(ph < 128 ? ph : 255 - ph) / 2;
            const int a = (k32 >> 8) * s.b * tw >> 16;
            uint16_t &px = fb[y * W + x];
            px = mix565(px, COL[s.col], std::min(a, 32));
        }
    }
    if (st.moon > 0.02f && st.moon_dir.y > -0.02f) {
        P2 c;
        if (cam.screen(cam.pos + st.moon_dir * 1000, &c) &&
                !(c.x >= 0 && c.x < W && st.moon_dir.y < std::max(std::max(pf_[int(c.x) >> 1], pn_[int(c.x) >> 1]), pl_[int(c.x) >> 1]))) {  // (not behind the ridges)
            const float r = 0.032f * cam.focal;
            cam.glow_at(fb, cam.pos + st.moon_dir * 1000, 1000 * 0.11f, to565(C3{120, 130, 165} * st.moon), 0.2f, 26);
            for (int y = int(c.y - r) - 1; y <= int(c.y + r) + 1; ++y) {
                for (int x = int(c.x - r) - 1; x <= int(c.x + r) + 1; ++x) {
                    if (x < 0 || y < 0 || x >= W || y >= H) {
                        continue;
                    }
                    const float dx = (float(x) + 0.5f - c.x) / r, dy = (float(y) + 0.5f - c.y) / r, q = dx * dx + dy * dy;
                    if (q > 1) {
                        continue;
                    }
                    const bool sea = hash2(int((dx + 2) * 3), int((dy + 2) * 3), 77) > 0.62f;  // (its darker seas)
                    const C3 col = sea ? C3{190, 192, 188} : C3{240, 240, 228};
                    uint16_t &p = fb[y * W + x];
                    p = mix565(p, to565(col), std::clamp(int(st.moon * (q > 0.8f ? 22 : 32)), 0, 32));
                }
            }
        }
    }
}

void Sky::make_clouds(uint32_t seed, int count)
{
    Rng r(seed);
    n_clouds_ = std::min(count, 16);
    for (int k = 0; k < n_clouds_; ++k) {
        clouds_[k] = {r.range(-PI, PI), r.range(0.08f, 0.4f), r.range(0.05f, 0.11f)};
    }
}

void Sky::draw(uint16_t *fb, const Camera &cam, const Light &light, const SkyStyle &st, float time)
{
    const int64_t t0 = clock_us ? clock_us() : 0;
    // per block column: the ridge lines (no roll: a column is one azimuth)
    constexpr int BW = W / 2, BH = H / 2;
    for (int bx = 0; bx < BW; ++bx) {
        const float a = (float(bx * 2) + 1 - cam.cx) / cam.focal;
        const V3 d = cam.right * a + cam.fwd;
        const float az = atan2f(d.x, d.z);
        pf_[bx] = profile_ ? profile_(ctx_, az, 0) : 0.05f;
        pn_[bx] = profile_ ? profile_(ctx_, az, 1) : 0.02f;
        pl_[bx] = st.landmarks && profile_ ? profile_(ctx_, az, 2) : -1.f;
        psl_[bx] = pl_[bx] > -0.5f ? profile_(ctx_, az, 3) : 9.f;
        if (st.dusk_k > 0.01f) {  // (toward the sun: warm; away: the sky's own blue)
            const float sl = sqrtf(light.sun.x * light.sun.x + light.sun.z * light.sun.z) + 1e-4f;
            const float dl = sqrtf(d.x * d.x + d.z * d.z) + 1e-4f, c = (d.x * light.sun.x + d.z * light.sun.z) / (sl * dl);
            warm_[bx] = st.dusk_k * (0.25f + 0.75f * smoothstep(-0.2f, 1.f, c));
        } else {
            warm_[bx] = 0;
        }
    }
    P2 sun_px;
    const bool sun_on = cam.screen(cam.pos + light.sun * 1000, &sun_px);
    const C3 sunc = light.sun_col;
    // colour tables for this frame: the sky by elevation, the ridges by depth under their line
    constexpr int SKY_N = 128, RIDGE_N = 32;
    constexpr float E0 = -0.25f, E1 = 0.75f, NEAR_D = 0.08f, FAR_D = 0.1f;
    uint16_t *sky = lut_, *nearc = lut_ + SKY_N, *farc = lut_ + SKY_N + RIDGE_N, *sky_up = lut_ + SKY_N + 2 * RIDGE_N;
    uint16_t *sky_warm = lut_ + 2 * SKY_N + 2 * RIDGE_N;  // (the glow's levels, SKY_N apart)
    uint16_t *landc = sky_warm + WARM_LV * SKY_N;           // (the far landmarks, by depth under their line)
    uint16_t *lands = landc + RIDGE_N;                      // (and a snowy one's)
    bool warm = false;
    for (int bx = 0; bx < BW && !warm; ++bx) {
        warm = warm_[bx] > 0.02f;
    }
    // (the rose above the glow as bright as the glow itself: dim in the last of the dusk)
    const float glow_l = std::max(st.dusk_glow.r, std::max(st.dusk_glow.g, st.dusk_glow.b)) / 255.f;
    const C3 pink = C3{232, 128, 150} * glow_l;
    for (int i = 0; i < SKY_N; ++i) {  // (and each half a 565 step up: a 2x2-block ordered dither between them, no bands)
        const float e = E0 + (E1 - E0) * float(i) / float(SKY_N - 1);
        const C3 c = mixc(st.haze, st.zenith, smoothstep(0.0f, 0.55f, e));
        sky[i] = rgb(int(c.r), int(c.g), int(c.b));
        sky_up[i] = rgb(std::min(255, int(c.r) + 4), std::min(255, int(c.g) + 2), std::min(255, int(c.b) + 4));
        if (warm) {  // the sky in a low sun's glow: orange at the horizon, rose above it, into the blue
            const float g = 1 - smoothstep(-0.04f, 0.42f, e);
            const C3 rose = mixc(st.dusk_glow, pink, smoothstep(0.02f, 0.25f, e));
            for (int lv = 0; lv < WARM_LV; ++lv) {
                sky_warm[lv * SKY_N + i] = to565(mixc(c, rose, 0.85f * g * float(lv + 1) / WARM_LV));
            }
        }
    }
    for (int i = 0; i < RIDGE_N; ++i) {
        const float dn = NEAR_D * float(i) / float(RIDGE_N - 1), df = FAR_D * float(i) / float(RIDGE_N - 1);  // how far under the line
        C3 c = mixc(st.near_hills, st.haze, 0.22f + 0.45f * smoothstep(0, 0.07f, dn));
        if (st.face_glow > 0) {
            c = mixc(c, st.glow, st.face_glow * 0.25f * smoothstep(0.03f, 0, dn));
        }
        nearc[i] = to565(c);
        c = mixc(st.far_hills, st.haze, 0.18f + 0.42f * smoothstep(0, 0.09f, df));
        if (st.snow_caps > 0) {
            const float lum = (st.haze.r + st.haze.g + st.haze.b) / 765;  // (snow in the dark: grey-blue, not lit white)
            const C3 snow = mixc(st.far_hills * 1.5f, C3{244, 247, 250}, clampf(lum * 1.5f, 0.2f, 1));
            c = mixc(c, snow, st.snow_caps * smoothstep(0.05f, 0.02f, df));
        }
        farc[i] = to565(c);
        if (st.landmarks) {  // (darker than the far hills, hazed less: a shape against them; lit along the top)
            const float rim = 1 + 0.14f * smoothstep(0.012f, 0, dn);
            const C3 land = mixc(st.landmark, st.haze, 0.18f + 0.3f * smoothstep(0, 0.07f, dn));
            landc[i] = to565(land * rim);
            // a snowy peak's cap (grey-blue in the dark, as the far ridge's caps), hazed a little more down it
            const float lum = (st.haze.r + st.haze.g + st.haze.b) / 765;
            C3 snow = mixc(mixc(st.landmark * 1.4f, C3{240, 244, 250}, clampf(lum * 1.5f, 0.2f, 1)), st.haze, 0.15f + 0.15f * smoothstep(0, 0.05f, dn));
            snow = mixc(snow, st.dusk_glow, 0.4f * st.dusk_k);  // (a low sun warms it, as it does the land's snow)
            lands[i] = to565(snow * (1 + 0.05f * (rim - 1) / 0.14f));
        }
    }
    const float sky_k = float(SKY_N - 1) / (E1 - E0), near_k = float(RIDGE_N - 1) / NEAR_D, far_k = float(RIDGE_N - 1) / FAR_D;
    constexpr int SPAN = 4;  // the elevation is worked out every 4 blocks and drawn straight between
    const float inv_f = 1 / cam.focal;
    for (int by = 0; by < BH; ++by) {
        const float b = (cam.cy - float(by * 2) - 1) * inv_f;
        const float yb = cam.up.y * b + cam.fwd.y, b2 = 1 + b * b;
        const bool sun_row = sun_on && fabsf(float(by * 2) - sun_px.y) < 120;
        uint32_t *row0 = reinterpret_cast<uint32_t *>(fb + by * 2 * W), *row1 = reinterpret_cast<uint32_t *>(fb + (by * 2 + 1) * W);
        auto elev = [&](int bx) {
            const float a = (float(bx * 2) + 1 - cam.cx) * inv_f;
            return (cam.right.y * a + yb) / sqrtf(b2 + a * a);
        };
        float e_lo = elev(0), e_hi = elev(SPAN);
        for (int bx = 0; bx < BW; ++bx) {
            if (bx % SPAN == 0 && bx) {
                e_lo = e_hi;
                e_hi = elev(std::min(bx + SPAN, BW));
            }
            const float e = e_lo + (e_hi - e_lo) * float(bx % SPAN) * (1.f / SPAN);
            if (cover_ && e < cover_[bx]) {  // the land will be drawn over this
                continue;
            }
            const float a = (float(bx * 2) + 1 - cam.cx) * inv_f;
            const float pn = pn_[bx], pf = pf_[bx], pl = pl_[bx];
            uint16_t px;
            if (e < pn) {
                px = nearc[std::min(RIDGE_N - 1, int((pn - e) * near_k))];
            } else if (e < pl) {
                px = (e > psl_[bx] ? lands : landc)[std::min(RIDGE_N - 1, int((pl - e) * near_k))];
            } else if (e < pf) {
                px = farc[std::min(RIDGE_N - 1, int((pf - e) * far_k))];
            } else {
                const int si = std::clamp(int((e - E0) * sky_k), 0, SKY_N - 1);
                px = ((bx ^ by) & 1) ? sky_up[si] : sky[si];  // (a checker of the two: the level between them)
                if (warm_[bx] > 0.02f) {  // (the low sun's glow: the nearest of its levels, dithered only to the next)
                    const float wl = warm_[bx] * WARM_LV;
                    const int lv = std::min(WARM_LV, int(wl + bayer(bx, by)));  // 0..WARM_LV: none .. all
                    if (lv > 0) {
                        px = sky_warm[(lv - 1) * SKY_N + si];
                    }
                }
                if (sun_row) {  // the sun's glow, only near it
                    const float dx = float(bx * 2) - sun_px.x, dy = float(by * 2) - sun_px.y;
                    if (dx * dx + dy * dy < 120 * 120) {
                        const float s = std::max(0.f, dot(cam.right * a + cam.up * b + cam.fwd, light.sun) / sqrtf(b2 + a * a));
                        const float s4 = ipow(s, 4), s12 = s4 * s4 * s4, s90 = ipow(s12, 7) * ipow(s, 6);
                        C3 c = mixc(st.haze, st.zenith, smoothstep(0.0f, 0.55f, e)) + sunc * (0.55f * s90 + 0.22f * s12 * (0.4f + st.face_glow));
                        if (s > 0.9993f - 0.0006f * st.dusk_k) {  // (a low sun: a bigger disc)
                            c = mixc(c, C3{255, 248, 232}, 0.9f);
                        }
                        px = to565(c);
                    }
                }
            }
            const uint32_t two = uint32_t(px) * 0x10001u;
            row0[bx] = two;
            row1[bx] = two;
        }
    }
    if (st.stars > 0.02f || st.moon > 0.02f) {
        if (!stars_made_) {
            make_stars();
        }
        draw_night(fb, cam, st, time);
    }
    const int64_t t1 = clock_us ? clock_us() : 0;
    us[0] += t1 - t0;
    // clouds: a flat, shaded base and a few billows, the biggest in the middle
    const P2 L = light_screen(cam, light.sun);
    const C3 lit = mixc(st.cloud, st.cloud + sunc * 0.25f, 0.6f), shadow = mixc(st.cloud * 0.74f, st.zenith, 0.28f + 0.2f * st.snow_caps);
    for (int ci = 0; ci < n_clouds_; ++ci) {
        const Cloud &k = clouds_[ci];
        const float az = k.az + time * 0.006f, sz = k.size * st.cloud_scale;
        auto at = [&](float da, float de, P2 * sp) {
            const float el = k.el + de;
            const V3 d{cosf(el) * sinf(az + da), sinf(el), cosf(el) * cosf(az + da)};
            return cam.screen(cam.pos + d * 1000, sp);
        };
        P2 sp;
        if (at(0, 0, &sp)) {
            cloud_px(fb, sp.x, sp.y, sz * cam.focal * 1.5f, mixc(lit, shadow, 0.55f), shadow, 0.9f, L, float(ci), 0.25f, lit, 0, 0.26f);
        }
        const int n = 3 + int(hash2(ci, 1, 7) * 2);
        for (int b = 0; b < n; ++b) {
            const int o = b < n / 2 ? b * 2 : (n - 1 - b) * 2 + 1;  // the low, outer ones first
            const float u = (float(std::min(o, n - 1)) / float(n - 1) - 0.5f) * 1.6f;
            const float rad = sz * (0.42f + 0.38f * (1 - u * u)) * (0.85f + 0.3f * hash2(ci, b, 9));
            if (at(u * sz * 1.1f, rad * 0.55f, &sp)) {
                cloud_px(fb, sp.x, sp.y, rad * cam.focal, lit, shadow, 0.94f, L, float(ci * 7 + b), 0.55f, lit, 0);
            }
        }
    }
    // birds: a loose flock, wings beating
    if (st.birds > 0.3f) {
        const uint16_t bc = to565(mixc(C3{42, 42, 48}, st.haze, 0.35f));
        for (int b = 0; b < 7; ++b) {
            const float az = -0.4f + time * 0.02f + float(b) * 0.025f + 0.01f * sinf(float(b) * 3.1f);
            const float el = 0.22f + 0.02f * sinf(float(b) * 1.7f) + 0.006f * sinf(time * 0.7f + float(b));
            const V3 d{cosf(el) * sinf(az), sinf(el), cosf(el) * cosf(az)};
            P2 s;
            if (cam.screen(cam.pos + d * 1000, &s)) {
                const float flap = sinf(time * 9 + float(b) * 1.3f) * 1.6f;
                line(fb, s.x - 3, s.y - flap, s.x, s.y, bc);
                line(fb, s.x, s.y, s.x + 3, s.y - flap, bc);
            }
        }
    }
    if (clock_us) {
        us[1] += clock_us() - t1;
    }
}

}  // namespace games
