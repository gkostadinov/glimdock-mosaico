// SPDX-License-Identifier: Apache-2.0
// Effects for the games' 3D scenes (games_fx.h).
#include "games_fx.h"

namespace games {

namespace {
void dot_px(uint16_t *fb, float x, float y, uint16_t c, int size)
{
    for (int dy = 0; dy < size; ++dy) {
        for (int dx = 0; dx < size; ++dx) {
            const int px = int(x) + dx, py = int(y) + dy;
            if (px >= 0 && px < W && py >= 0 && py < H) {
                fb[py * W + px] = c;
            }
        }
    }
}
int64_t cell_key(int i, int j)
{
    return (int64_t(j) << 32) ^ uint32_t(i);
}
}  // namespace

P2 light_screen(const Camera &cam, V3 sun)
{
    P2 L{dot(sun, cam.right), -dot(sun, cam.up)};
    const float l = sqrtf(L.x * L.x + L.y * L.y);
    return l < 0.2f ? P2{0.f, -1.f} : P2{L.x / l, L.y / l};
}

void cloud_px(uint16_t *fb, float cx, float cy, float r, C3 lit, C3 shade, float cover, P2 L, float seed, float contrast, C3 rimc, float rim,
              float squash, bool flat_base)
{
    if (cover <= 0.02f || r < 0.4f) {
        return;
    }
    r *= sqrtf(std::min(1.f, cover));
    if (r < 0.5f) {
        return;
    }
    const float a1 = 0.13f * cosf(seed), a2 = 0.11f * sinf(seed * 1.7f), a3 = 0.07f * cosf(seed * 2.3f);
    const float R = r * 1.3f;
    const int x0 = std::max(0, int(cx - R)), x1 = std::min(W - 1, int(cx + R));
    const int y0 = std::max(0, int(cy - R * squash)), y1 = std::min(H - 1, int(cy + R * squash));
    if (x0 > x1 || y0 > y1) {
        return;
    }
    const float inv = 1 / r, invs = 1 / (r * squash);
    const float edge0 = std::max(0.5f, 1 - 1.f / r);  // the outer pixel
    // inside this the outline's lobes and its ragged rim never reach: no test
    const float inner = std::min(1 - fabsf(a1) - fabsf(a2) - fabsf(a3), edge0), inner2 = inner * inner;
    const bool flat = contrast < 0.01f && rim <= 0;
    const uint16_t lit16 = to565(lit);
    // colours by light (16 steps) and how far into the darker base (4 steps), made as needed
    uint16_t ramp[4][16];
    uint16_t made[4] = {};
    auto colour = [&](float t, float under, float dn) -> uint16_t {
        if (flat) {
            return lit16;
        }
        const int ti = std::clamp(int(t * 15.99f), 0, 15), ui = std::clamp(int(under * 3.99f), 0, 3);
        if (rim > 0 && dn > 0.72f)    // the glowing rim: worked out here (only against a low sun)
        {
            C3 c = mixc(shade, lit, float(ti) / 15) * (1 - 0.2f * float(ui) / 3);
            return to565(mixc(c, rimc, rim * (dn - 0.72f) / 0.28f));
        }
        if (!(made[ui] >> ti & 1))
        {
            ramp[ui][ti] = to565(mixc(shade, lit, float(ti) / 15) * (1 - 0.2f * float(ui) / 3));
            made[ui] = uint16_t(made[ui] | 1 << ti);
        }
        return ramp[ui][ti];
    };
    const float tx = contrast * L.x * inv;  // the light's slope across a row
    for (int y = y0; y <= y1; ++y) {
        float dy = (float(y) + 0.5f - cy) * invs;
        const float under = flat_base ? clampf(dy, 0, 1) : 0;
        if (flat_base && dy > 0) {
            dy *= 1.35f;
        }
        const float dy2 = dy * dy;
        if (dy2 >= 1.69f) {
            continue;
        }
        uint16_t *row = fb + y * W;
        float dx = (float(x0) + 0.5f - cx) * inv;
        float t = 0.5f + contrast * (dx * L.x + dy * L.y);
        for (int x = x0; x <= x1; ++x, dx += inv, t += tx) {
            const float d2 = dx * dx + dy2;
            if (d2 >= 1.69f) {
                continue;
            }
            if (d2 < inner2) {
                row[x] = colour(t, under, 0);
                continue;
            }
            const float d = sqrtf(d2);
            const float sn = dy / d, cs = dx / d;
            const float lobe = 1 + a1 * sn * (3 - 4 * sn * sn) + a2 * (cs * cs - sn * sn) + a3 * 4 * sn * cs * (cs * cs - sn * sn);
            const float dn = d / lobe;
            if (dn >= 1 || (dn > edge0 && hash2(x + int(seed * 97), y, 41) < 0.25f)) {  // outside, or a gap in the ragged rim
                continue;
            }
            row[x] = colour(t, under, dn);
        }
    }
}

// ---- the pool ----------------------------------------------------------------------------------
bool Fx::emit(FxKind kind, V3 p, V3 v, float size, float life, uint32_t color, float alpha, float grow)
{
    if (density < 1 && rng.f() > density) {
        return false;  // thinned out
    }
    FxBit b{p, v, life, life, size, grow, alpha, rng.range(0, TAU), 0, color, uint8_t(kind)};
    if (n_ < MAX) {
        b_[n_++] = b;
        return true;
    }
    b_[rng.below(MAX)] = b;  // full: an old one makes way
    return false;
}

void Fx::step(float dt, V3 wind, FxWorld &world)
{
    int k = 0;
    for (int i = 0; i < n_; ++i) {
        FxBit q = b_[i];
        q.life -= dt;
        if (q.life <= 0) {
            continue;
        }
        bool keep = true;
        switch (q.kind) {
        case FX_DUST:
        case FX_SMOKE:
        case FX_POWDER:
        case FX_MIST: {
            // drag towards the wind, and a climb (dust, smoke) or a settle (powder, spray)
            const float rise = q.kind == FX_DUST ? 0.75f : q.kind == FX_SMOKE ? 0.6f : q.kind == FX_POWDER ? -0.25f : -0.4f;
            const float drag = q.kind == FX_POWDER ? 1.4f : 1.9f;
            const V3 target = wind * 0.7f + V3{0, rise, 0};
            q.v = q.v + (target - q.v) * std::min(1.f, drag * dt);
            q.p = q.p + q.v * dt;
            q.size += q.grow * dt;
            const float g0 = world.ground(q.p.x, q.p.z), g = g0 + q.size * 0.4f;
            if (q.p.y < g) {
                q.p.y = g;
            }
            q.above = q.p.y - g0;
            break;
        }
        default: {
            q.v = q.v + V3{0, -9.8f, 0} * dt;
            q.v = q.v * (1 - 0.25f * dt);
            q.p = q.p + q.v * dt;
            float g = world.ground(q.p.x, q.p.z), level;
            const bool wet = world.water(q.p.x, q.p.z, &level) && level > g;
            if (wet) {
                g = level;
            }
            if (q.p.y < g && q.v.y < 0) {
                world.land(q, wet);
                keep = false;
            }
        }
        }
        if (keep) {
            b_[k++] = q;
        }
    }
    n_ = k;
}

void Fx::draw(uint16_t *fb, const Camera &cam, const Light &light, int i, const FxView &view) const
{
    const FxBit &q = b_[i];
    const V3 c = cam.to_cam(q.p);
    if (c.z < 0.35f) {
        return;
    }
    const P2 s = cam.project(c);
    const float age = q.life / q.total, fk = light.fog(c.z);
    float r = q.size * cam.focal / c.z;
    const C3 haze = c3(light.haze);
    switch (q.kind) {
    case FX_DUST:
    case FX_SMOKE:
    case FX_POWDER:
    case FX_MIST: {
        float cover = smoothstep(1.2f, 4.5f, c.z);  // thin near the lens, never a wall in front of it
        if (c.z < view.avoid_depth) {               // between the camera and the player: smaller over them
            const float ex = s.x - view.avoid_x, ey = s.y - view.avoid_y, dd = sqrtf(ex * ex + ey * ey);
            cover *= 0.12f + 0.88f * smoothstep(view.avoid_r * 0.6f, view.avoid_r * 1.4f + r, dd);  // (the truck stays in sight)
        }
        if (q.kind == FX_SMOKE) {
            cover *= q.alpha;
        }
        r *= 0.6f + fmodf(q.seed * 0.371f, 1.f);  // puffs of different sizes
        r = clampf(r, 0.6f, 34.f);
        C3 lit, shade;
        const C3 base = c3(q.color);
        switch (q.kind) {
        case FX_POWDER:
            lit = {250, 252, 255}, shade = {185, 198, 222};
            break;
        case FX_MIST:
            lit = {248, 252, 255}, shade = {200, 220, 232};
            break;
        case FX_SMOKE:
            lit = base * 1.15f, shade = base * 0.8f;
            break;
        default: {  // the ground's colour: lighter in the sun, darker in shade, darker near the ground
            lit = mixc(base * 1.25f, modulate(base * 1.25f, light.sun_col), 0.35f);
            shade = mixc(base * 0.8f, modulate(base * 0.8f, light.amb_col), 0.35f);
            const float base_k = 0.82f + 0.18f * smoothstep(0.2f, 1.6f, q.above);
            lit = lit * base_k, shade = shade * base_k;
        }
        }
        lit = mixc(lit, haze, fk);
        shade = mixc(shade, haze, fk);
        const float back = dot(cam.fwd, light.sun);  // looking into a low sun: the rims glow
        const float rim = light.sun.y < 0.45f && back > 0.3f ? 0.7f * (back - 0.3f) / 0.7f : 0;
        const C3 rimc = mixc(lit, light.sun_col, 0.6f);
        const bool flat_base = q.kind != FX_DUST;  // dust: no underside of its own, the puffs merge
        if (age >= 0.4f) {
            cloud_px(fb, s.x, s.y, r, lit, shade, cover, view.light, q.seed, 0.4f, rimc, rim, 1, flat_base);
        } else {  // dying: smaller solid lobes that shrink away
            const float k = sqrtf(age / 0.4f);
            for (int l = 0; l < 3; ++l) {
                const float a = q.seed * 2.3f + float(l) * 2.1f;
                const float rr = r * (0.42f + 0.12f * float(l)) * k;
                const float off = r * 0.5f * (1.3f - k * 0.3f);
                cloud_px(fb, s.x + off * cosf(a), s.y + off * sinf(a) * 0.6f, rr, lit, shade, cover, view.light, q.seed + float(l), 0.4f, rimc, rim, 1,
                         flat_base);
            }
        }
        break;
    }
    case FX_BLADE: {  // a blade of water thrown up: white, solid
        P2 tail;
        if (!cam.screen(q.p - q.v * 0.14f, &tail)) {
            return;
        }
        const float w = clampf(r, 1.2f, 2.6f);
        float dx = s.x - tail.x, dy = s.y - tail.y;
        const float l = std::max(0.5f, sqrtf(dx * dx + dy * dy));
        dx /= l, dy /= l;
        P2 tri[3] = {{s.x - dy * w, s.y + dx * w}, {s.x + dy * w, s.y - dx * w}, tail};
        fill_poly(fb, tri, 3, to565(mixc(C3{248, 252, 255}, haze, fk * 0.5f)));
        break;
    }
    default: {  // a chunk or a drop
        if (c.z < 1.6f) {  // flying past the lens: not drawn (it would be a blot)
            return;
        }
        r = clampf(r * (q.kind == FX_DROP ? 1.15f : 1.f), q.kind == FX_DROP ? 0.7f : 0.75f, q.kind == FX_MUD ? 4.f : 2.5f);
        const bool snowy = (q.color & 0xE0E0E0) == 0xE0E0E0;
        const C3 own = c3(q.color) * (q.kind == FX_GRIT ? 0.6f : 0.85f);
        const C3 warm = mixc(own, modulate(own, light.sun_col), 0.3f);
        C3 lit = mixc(warm * 1.15f, haze, fk), dark = mixc(warm * 0.75f, haze, fk);
        if (q.kind == FX_DROP) {
            lit = mixc(C3{255, 255, 255}, haze, fk * 0.5f), dark = mixc(c3(0xA8C8DC), haze, fk * 0.5f);
        } else if (snowy) {
            lit = mixc(C3{240, 245, 255}, haze, fk * 0.5f), dark = mixc(C3{185, 198, 222}, haze, fk * 0.5f);
        }
        P2 tail;  // a short streak behind some, when fast: solid, 1 px, at most 4 px
        if ((q.kind != FX_GRIT || fmodf(q.seed, 1.f) < 0.3f) && length(q.v) > 3 && cam.screen(q.p - q.v * 0.025f, &tail)) {
            const float dx = tail.x - s.x, dy = tail.y - s.y, l = sqrtf(dx * dx + dy * dy);
            if (l > 2) {
                const float m = std::min(l, 4.f) / l;
                line(fb, s.x, s.y, s.x + dx * m, s.y + dy * m, to565(q.kind == FX_DROP ? mixc(dark, lit, 0.6f) : dark * 0.85f));
            }
        }
        if (q.kind == FX_DROP || r < 1.1f) {
            dot_px(fb, s.x - r * 0.5f, s.y - r * 0.5f, to565(q.kind == FX_DROP ? lit : mixc(dark, lit, 0.5f)), std::max(1, int(r + 0.5f)));
            break;
        }
        P2 pts[5];  // a matte, uneven chunk
        for (int k = 0; k < 5; ++k) {
            const float a = q.seed + float(k) * TAU / 5;
            const float rr = r * (0.7f + 0.5f * fabsf(sinf(q.seed * 3.1f + float(k) * 1.9f)));
            pts[k] = {s.x + rr * cosf(a), s.y + rr * sinf(a)};
        }
        fill_poly(fb, pts, 5, to565(mixc(dark, lit, 0.3f + 0.4f * fabsf(sinf(q.seed * 5.3f)))));
    }
    }
}

// ---- cells -------------------------------------------------------------------------------------
void CellIndex::add(float x, float z, float cell, int item)
{
    if (n_ >= MAX) {
        return;
    }
    e_[n_++] = uint64_t(cell_key(int(floorf(x / cell)), int(floorf(z / cell)))) << 16 | uint64_t(item & 0xFFFF);
}

void CellIndex::sort()
{
    std::sort(e_, e_ + n_);
}

void CellIndex::range(int i, int j, int *first, int *last) const
{
    if (n_ == 0) {
        *first = *last = 0;
        return;
    }
    const uint64_t k = uint64_t(cell_key(i, j)) << 16;
    *first = int(std::lower_bound(e_, e_ + n_, k) - e_);
    *last = int(std::lower_bound(e_, e_ + n_, k | 0xFFFF) - e_);
    if (*last < n_ && e_[*last] == (k | 0xFFFF)) {
        ++*last;
    }
}

// ---- splats and foam --------------------------------------------------------------------------
void Splats::add(const Splat &s)
{
    s_[head_] = s;
    shape_[head_].ok = false;
    head_ = (head_ + 1) % MAX;
    n_ = std::min(n_ + 1, MAX);
}

void Splats::step(float dt, float now)
{
    for (int i = 0; i < n_; ++i) {
        Splat &q = s_[i];
        if (q.foam && now - q.born < q.fade) {
            q.p = q.p + q.vel * dt;
            q.vel = q.vel * (1 - 0.8f * dt);
        }
    }
}

void Splats::index(float cell)
{
    cells_.clear();
    for (int i = 0; i < n_; ++i) {
        cells_.add(s_[i].p.x, s_[i].p.z, cell, i);
    }
    cells_.sort();
}

void Splats::draw_cell(uint16_t *fb, const Camera &cam, const Light &light, const FxWorld &world, int ci, int cj, float now, P2 L) const
{
    int a, b;
    cells_.range(ci, cj, &a, &b);
    for (int n = a; n < b; ++n) {
        const int idx = cells_.item(n);
        const Splat &q = s_[idx];
        const float age = (now - q.born) / q.fade;
        if (age >= 1 || age < 0) {
            continue;
        }
        if (q.foam) {  // opaque white, flat on the water; old foam breaks into smaller flecks
            P2 fs;
            float fd;
            if (!cam.screen(q.p, &fs, &fd)) {
                continue;
            }
            const float squash = clampf(fabsf(norm(cam.pos - q.p).y), 0.18f, 1.f);
            const C3 white = mixc(light.lit(0xF4FAFF, {0, 1, 0}, q.p, cam.pos, 0, 0.5f), c3(light.haze), light.fog(fd));
            const C3 grey = mixc(white, c3(0x9EB8CC), 0.4f);
            const float rr = q.r * (1 + age * 0.6f) * cam.focal / fd;
            if (age < 0.45f) {
                cloud_px(fb, fs.x, fs.y, rr * 1.4f, white, grey, 1, L, q.turn, 0.2f, white, 0, squash, false);
            } else {
                const float kk = 1 - (age - 0.45f) / 0.55f;
                for (int l = 0; l < 3; ++l) {
                    const float an = q.turn + float(l) * 2.1f;
                    cloud_px(fb, fs.x + rr * cosf(an), fs.y + rr * sinf(an) * squash, rr * 0.6f * kk, white, grey, 1, L, q.turn + float(l), 0.2f, white, 0,
                             squash, false);
                }
            }
            continue;
        }
        Shape &sh = shape_[idx];
        if (!sh.ok) {  // its ragged outline, laid on the ground: once
            for (int e = 0; e < 7; ++e) {
                const float an = q.turn + float(e) * TAU / 7;
                const float jr = q.r * (0.7f + 0.3f * hash2(idx, e, 91));
                const float x = q.p.x + jr * cosf(an), z = q.p.z + jr * sinf(an);
                sh.poly[e] = {x, world.ground(x, z) + 0.03f, z};
            }
            sh.ok = true;
        }
        cam.tint_world(fb, sh.poly, 7, to565(light.lit(q.col, {0, 1, 0}, q.p, cam.pos, 0.4f)), int(float(q.k) * (1 - age) + 0.5f));
    }
}

// ---- tracks ------------------------------------------------------------------------------------
void Tracks::add(const Track &t)
{
    t_[head_] = t;
    head_ = (head_ + 1) % MAX;
    n_ = std::min(n_ + 1, MAX);
}

void Tracks::index(float cell)
{
    cells_.clear();
    for (int i = 0; i < n_; ++i) {
        const V3 c = (t_[i].q[0] + t_[i].q[2]) * 0.5f;
        cells_.add(c.x, c.z, cell, i);
    }
    cells_.sort();
}

void Tracks::draw_cell(uint16_t *fb, const Camera &cam, int ci, int cj, float now) const
{
    int a, b;
    cells_.range(ci, cj, &a, &b);
    for (int n = a; n < b; ++n) {
        const Track &s = t_[cells_.item(n)];
        const float fade = 1 - clampf((now - s.born) / s.fade, 0, 1);
        const int k = int(float(s.k) * fade + 0.5f);
        if (k > 0) {
            cam.tint_world(fb, s.q, 4, to565(c3(s.col)), k);
        }
    }
}

// ---- ripples -----------------------------------------------------------------------------------
void Ripples::add(V3 p, float now)
{
    if (n_ < MAX) {
        r_[n_++] = {p, now};
    }
}

void Ripples::step(float now)
{
    int k = 0;
    for (int i = 0; i < n_; ++i) {
        if (now - r_[i].born < 1.6f) {
            r_[k++] = r_[i];
        }
    }
    n_ = k;
}

void Ripples::index(float cell)
{
    cells_.clear();
    for (int i = 0; i < n_; ++i) {
        cells_.add(r_[i].p.x, r_[i].p.z, cell, i);
    }
    cells_.sort();
}

void Ripples::draw_cell(uint16_t *fb, const Camera &cam, int ci, int cj, float now) const
{
    int a, b;
    cells_.range(ci, cj, &a, &b);
    for (int n = a; n < b; ++n) {
        const R &r = r_[cells_.item(n)];
        const float age = now - r.born, rad = 0.4f + age * 1.1f;
        const int k = int(10 * (1 - age / 1.6f));
        if (k <= 0) {
            continue;
        }
        V3 outer[12], inner[12];
        for (int e = 0; e < 12; ++e) {
            const float an = float(e) * TAU / 12;
            outer[e] = r.p + V3{rad * cosf(an), 0, rad * sinf(an)};
            inner[e] = r.p + V3{rad * 0.85f * cosf(an), 0, rad * 0.85f * sinf(an)};
        }
        for (int e = 0; e < 12; ++e) {
            const int e2 = (e + 1) % 12;
            V3 q[4] = {inner[e], outer[e], outer[e2], inner[e2]};
            cam.tint_world(fb, q, 4, to565(c3(0xE8F4FC)), k);
        }
    }
}

// ---- motes -------------------------------------------------------------------------------------
void Motes::reset(V3 eye, uint32_t seed)
{
    Rng r(seed);
    for (M &m : m_) {
        const float ph = r.range(0, TAU);
        m = {eye + V3{r.range(-14, 14), r.range(-2, 10), r.range(-4, 24)}, ph, sinf(ph), cosf(ph)};
    }
}

void Motes::step(float dt, V3 eye, float fall, V3 wind, float now, int count)
{
    const float s1 = sinf(now * 1.3f), c1 = cosf(now * 1.3f), s2 = sinf(now), c2 = cosf(now);  // the sway's clocks, once a step
    for (int i = 0; i < std::min(count, MAX); ++i) {
        M &m = m_[i];
        // sin(now 1.3 + phase) and cos(now + phase) by the angle sums
        m.p = m.p + (wind + V3{0.4f * (s1 * m.cp + c1 * m.sp), -fall, 0.3f * (c2 * m.cp - s2 * m.sp)}) * dt;
        const V3 d = m.p - eye;  // wrap round the camera
        if (d.x < -14) {
            m.p.x += 28;
        } else if (d.x > 14) {
            m.p.x -= 28;
        }
        if (d.z < -14) {
            m.p.z += 38;
        } else if (d.z > 24) {
            m.p.z -= 38;
        }
        if (d.y < -3) {
            m.p.y += 13;
        } else if (d.y > 10) {
            m.p.y -= 13;
        }
    }
}

void Motes::draw(uint16_t *fb, const Camera &cam, const Light &light, int i, MoteKind kind, float now) const
{
    const M &m = m_[i];
    const V3 c = cam.to_cam(m.p);
    if (c.z < 1.2f) {
        return;
    }
    const P2 s = cam.project(c);
    if (s.x < -4 || s.x > W + 4 || s.y < -4 || s.y > H + 4) {
        return;
    }
    const float fk = light.fog(c.z);
    switch (kind) {
    case MOTE_SNOW: {  // 3 px near, 2 px, then 1 px far; solid
        const int size = c.z < 2.5f ? 3 : c.z < 7 ? 2 : 1;
        dot_px(fb, s.x - float(size) * 0.5f, s.y - float(size) * 0.5f, to565(mixc(C3{255, 255, 255}, c3(light.haze), fk * 0.6f)), size);
        break;
    }
    case MOTE_LEAF: {  // a tumbling leaf, its face turning to and from the light
        const float a = now * 4 + m.phase, r = clampf(0.09f * cam.focal / c.z, 1.2f, 2.2f);
        const uint32_t lc = i % 3 == 0 ? 0xE6A834 : i % 3 == 1 ? 0xD0642A : 0xB8452A;
        P2 q[4] = {{s.x + r * cosf(a), s.y + r * 0.5f * sinf(a)}, {s.x - r * 0.4f * sinf(a), s.y + r * cosf(a) * 0.4f},
            {s.x - r * cosf(a), s.y - r * 0.5f * sinf(a)}, {s.x + r * 0.4f * sinf(a), s.y - r * cosf(a) * 0.4f}
        };
        fill_poly(fb, q, 4, to565(mixc(light.lit(lc, {0, 1, 0}, m.p, cam.pos, 0) * (0.75f + 0.25f * sinf(a * 1.7f)), c3(light.haze), fk)));
        break;
    }
    case MOTE_RAIN: {  // a streak along its fall, paler against the dark
        const V3 tail = cam.to_cam(m.p + V3{-0.05f, 0.42f, -0.03f});
        if (tail.z < 1.2f) {
            break;
        }
        const P2 t = cam.project(tail);
        line(fb, s.x, s.y, t.x, t.y, to565(mixc(mixc(C3{205, 215, 228}, light.amb_col, 0.3f), c3(light.haze), fk * 0.7f)), cam.transposed);
        break;
    }
    case MOTE_DUST:
        cloud_px(fb, s.x, s.y, std::max(0.8f, 0.04f * cam.focal / c.z), C3{255, 230, 192}, C3{216, 184, 144}, 0.5f * (1 - fk), light_screen(cam, light.sun),
                 m.phase, 0.3f, C3{255, 230, 192}, 0);
        break;
    }
}

}  // namespace games
