// SPDX-License-Identifier: Apache-2.0
// Ridgeback's truck: an original short-bed 4x4 pickup built from convex parts
// (games_model.h) once, its kit (winch, snorkel, rack, light bar, armour)
// as the garage fits it; each frame its wheels, its load and the mud on it
// are added, and a shader paints it: the livery's own shades, charcoal trims
// that keep their order, mud low down, dust on top, snow on what faces up,
// wet and shining after water.
#include "ridgeback.h"

namespace games {
namespace rb {

namespace {
const Livery LIVERIES[NLIVERIES] = {
    {0x9A5424, 0xEE9A30, 0xFFC26A, "Ember"}, {0x781C1C, 0xD23A2C, 0xF6765A, "Crimson"}, {0x13525A, 0x2A9A98, 0x72CFC6, "Lagoon"},
    {0x3A4222, 0x6E7A3C, 0xA2AE68, "Olive"}, {0x8A7350, 0xC9AC7C, 0xEBD3A6, "Dune"},    {0x2E3A48, 0x4E6478, 0x8098B0, "Slate"},
    {0x24402A, 0x3F7A4A, 0x7CC08A, "Moss"},  {0x8A2C1A, 0xE0602A, 0xFFB060, "Sunburst"}, {0x9CA8B6, 0xE2E8EE, 0xFFFFFF, "Polar"},
    {0x1A1C2E, 0x34385A, 0x6A70A8, "Midnight"},
};

// Marker colours: faces this colour take the livery's (or the lamps') shades.
constexpr uint32_t PAINT = 0xEE9A30, PAINT_HI = 0xEE9A31, PAINT_WET = 0xEE9A32;
constexpr uint32_t TAIL = 0xD03529, BAR_LAMP = 0xF4E8B1, REVERSE = 0xF4F0E9;
constexpr uint32_t ROOF = 0xEEEAE0, TRIM = 0x46443F, BEVEL = 0x6E6B63, RACK = 0x7A7872, DARK = 0x242321, ACCENT = 0xB8332A, GLASS = 0x22303C,
                   GLASS_HI = 0x5A7286, LAMP = 0xFFF4D6, AMBER = 0xF0A030, LINER = 0x34322E, TREAD = 0x45433F, GROOVE = 0x33322F, TYRE = 0x242321;
constexpr float ZF = 1.88f, ZB = -1.92f;
constexpr float TW = 0.4f;

bool is_glass(uint32_t c)
{
    return c == GLASS || c == GLASS_HI;
}
bool is_tyre(uint32_t c)
{
    return c == TREAD || c == GROOVE || c == TYRE;
}
float sq(float x)
{
    return x * x;
}

WheelStyle wheel_style()
{
    WheelStyle w;
    w.tread = TREAD, w.groove = GROOVE, w.tyre = TYRE, w.shoulder = GROOVE;
    w.segments = 14;  // seven lugs
    w.letters_on = false;
    return w;
}

class TruckShader : public ModelShader {
public:
    const Light *L = nullptr;
    const TruckLook *t = nullptr;
    const Livery *liv = nullptr;
    V3 spec_at{0, 0, 0};
    V3 h{0, 1, 0}, view{0, 0, 1};  // the half-way vector and the way to the eye, for the whole truck (prepare())
    mutable V3 last_n_{0, 0, 0};
    mutable C3 last_lc_{0, 0, 0};
    void prepare(const Camera &cam)
    {
        view = norm(cam.pos - spec_at);
        h = norm(L->sun + view);
    }

    // The charcoal trims keep their order (tyres always the darkest).
    bool trim(uint32_t base, float I, C3 *out) const
    {
        switch (base) {
        case TRIM:
            *out = ramp3(I, 0x423C33, 0x575045, 0x7C7263, 0.8f);
            return true;
        case BEVEL:
            *out = ramp3(I, 0x575045, 0x72695B, 0x9A8F7E, 0.8f);
            return true;
        case RACK:
            *out = ramp3(I, 0x56544F, 0x7A7872, 0xA29E96, 0.8f);
            return true;
        case ROOF:
            *out = ramp3(I, 0xCFC9BD, 0xEEEAE0, 0xFFFFFF, 0.8f);
            return true;
        case TREAD:
            *out = ramp3(I, 0x2B2D30, 0x3A3C3F, 0x5A5C60, 0.8f);
            return true;
        case GROOVE:
            *out = ramp3(I, 0x232527, 0x2F3134, 0x4A4C50, 0.8f);
            return true;
        case TYRE:
            *out = ramp3(I, 0x1F2123, 0x292B2D, 0x424447, 0.8f);
            return true;
        default:
            return false;
        }
    }

    C3 shade(const ShadeIn &in, const Camera &) const override
    {
        const Light &l = *L;
        uint32_t base = in.color;
        float gloss = in.gloss, emissive = in.emissive;
        const bool lamps = t->dusk > 0.3f;
        if (base == TAIL) {
            base = t->braking ? 0xFF5A40 : 0xD03528;
            emissive = t->braking || lamps ? 1 : 0.45f;
        } else if (base == BAR_LAMP) {
            base = lamps ? LAMP : 0xF4E8B0;
            emissive = lamps ? 1 : 0.35f;
        } else if (base == REVERSE) {
            base = 0xF4F0E8;
            emissive = t->reversing ? 1 : 0.5f;
        }
        const bool glass = is_glass(base), tyre = is_tyre(base);
        // mud lies below the sills and in the arches, not on the doors
        float dirt = t->dirt * smoothstep(0.36f, 0.04f, in.dy) * 0.95f;
        if (in.decal) {
            dirt = emissive > 0.5f ? 0 : dirt * (glass ? 0.5f : 1);
        }
        const float ao = 0.84f + 0.16f * clampf((in.dy + 0.1f) / 0.7f, 0, 1);
        if (in.n.x != last_n_.x || in.n.y != last_n_.y || in.n.z != last_n_.z) {  // a face's decals come right after it: same light
            last_n_ = in.n;
            last_lc_ = l.light_at(in.n);
        }
        const C3 lc = last_lc_;  // the light on this face, for every colour on it
        const float I = lum(lc);
        C3 c;
        if (base == PAINT || base == PAINT_HI || base == PAINT_WET) {
            c = base == PAINT_HI ? mixc(c3(liv->mid), c3(liv->light), 0.85f) : ramp3(I, liv->shadow, liv->mid, liv->light, 0.55f);
            c = l.tint(c) + l.shine_h(in.n, h, gloss * (1 - dirt));
            if (base == PAINT_WET) {
                c = c * 0.78f;
            }
            if (dirt > 0) {
                c = mixc(c, modulate(t->dirt_col, lc), dirt);
            }
        } else if (trim(base, I, &c)) {
            c = l.tint(c);
            if (dirt > 0) {
                c = mixc(c, modulate(t->dirt_col, lc), dirt);
            }
        } else {
            const C3 b = dirt > 0 ? mixc(c3(base), t->dirt_col, dirt) : c3(base);
            c = modulate(b, lc);
            const float g = gloss * (1 - dirt);
            if (g > 0) {  // a highlight, and a bright rim at grazing angles
                c = c + l.sun_col * (ipow(std::max(0.f, dot(in.n, h)), 30) * g * l.sun_k * 1.6f) + l.amb_col * (ipow(1 - fabsf(dot(in.n, view)), 3) * 0.175f * g);
            }
            if (emissive > 0) {
                c = mixc(c, c3(base), emissive);
            }
        }
        if (emissive <= 0) {
            c = c * ao;
        }
        if (emissive < 0.5f) {  // what the truck wears
            const float up = in.up;
            if (t->wet > 0) {  // wet: darker and richer, the sky in what faces up, a sharp shine
                c = c * (1 - 0.17f * t->wet);
                c = mixc(c, l.amb_col * 0.95f, t->wet * 0.22f * std::max(0.f, up) * (glass ? 0.5f : 1));
                c = c + l.sun_col * ((ipow(std::max(0.f, dot(in.n, h)), 40) * 1.6f + ipow(1 - fabsf(dot(in.n, view)), 4) * 0.25f) * t->wet * l.sun_k);
            }
            if (t->dust > 0) {  // a film of dust, thickest on top
                c = mixc(c, modulate(t->dust_col, lc) * ao, t->dust * (glass ? 0.3f : 0.32f + 0.3f * std::max(0.f, up)));
            }
            if (t->snow > 0) {  // snow on what faces up, in snow's own shades; frost on the glass
                const float k = glass ? std::min(0.85f, t->snow * 0.95f) : std::min(1.f, 1.4f * t->snow * smoothstep(0.42f, 0.8f, up)) * (tyre ? 0.4f : 1);
                if (k > 0) {
                    const C3 snowc = glass ? C3{200, 215, 235} : ramp3(I, 0xB9C6DE, 0xE6ECF6, 0xF0F5FF, 1.f);
                    c = mixc(c, snowc, k > 0.55f && !glass && !tyre ? 1.f : k);
                }
            }
        }
        return c;
    }
};

V3 lerp3(V3 a, V3 b, float k)
{
    return a + (b - a) * k;
}

// The tub's hull colours: under and its chamfers dark, the hood's front edge lit.
uint32_t tub_color(void *, V3 n, float *gloss)
{
    *gloss = 0.55f;
    return n.y < -0.3f ? TRIM : (n.z > 0.3f && n.y > 0.3f) ? PAINT_HI : PAINT;
}
uint32_t paint_color(void *, V3, float *gloss)
{
    *gloss = 0.55f;
    return PAINT;
}
uint32_t roof_color(void *, V3, float *gloss)
{
    *gloss = 0.5f;
    return ROOF;
}

// A side decal in (z, y) on the tub, split between its upright face (above y
// 0.4) and the tucked face under it: fills pts[0..] for one of them.
int side_split(const P2 *zy, int n, bool upper, float sx, V3 *out)
{
    int m = 0;
    for (int i = 0; i < n && m < 15; ++i) {
        const P2 &a = zy[i], &b = zy[(i + 1) % n];
        const bool ia = upper ? a.y >= 0.4f : a.y < 0.4f, ib = upper ? b.y >= 0.4f : b.y < 0.4f;
        P2 q[2];
        int k = 0;
        if (ia) {
            q[k++] = a;
        }
        if (ia != ib) {
            const float t2 = (0.4f - a.y) / (b.y - a.y);
            q[k++] = {a.x + (b.x - a.x) * t2, 0.4f};
        }
        for (int j = 0; j < k && m < 16; ++j) {
            const float x = upper ? 0.76f : 0.67f + 0.09f * (q[j].y - 0.05f) / 0.35f;
            out[m++] = {x * sx, q[j].y, q[j].x};
        }
    }
    return m;
}
}  // namespace

const Livery &livery(int i)
{
    return LIVERIES[std::clamp(i, 0, NLIVERIES - 1)];
}

// ---- building ----------------------------------------------------------------------------------
void TruckModel::build(const Kit &kit)
{
    for (SpotShape &sh : spot_shape_) {  // (their faces are this body's)
        sh.side = 255;
    }
    kit_ = kit;
    Model &M = model;
    M.clear();
    // the Burro is the pickup with its back third pulled in (a short bed, a short wheelbase)
    const float K = kit.body == BURRO ? 0.6f : 1.f, KNEE = -0.6f;
    auto Zr = [&](float z) {
        return z < KNEE ? KNEE + (z - KNEE) * K : z;
    };
    rear_z_ = Zr(-1.3f), back_z_ = Zr(ZB), antenna_z_ = Zr(-1.86f);
    auto Q = [](float x0, float x1, float y0, float y1, float z, V3 * q) {
        q[0] = {x0, y0, z}, q[1] = {x1, y0, z}, q[2] = {x1, y1, z}, q[3] = {x0, y1, z};
    };
    V3 q[16];
    // ---- the tub: a hull, its sides upright above y 0.4 and tucked under below ----
    {
        V3 pts[22];
        int n = 0;
        for (float s : {
                    -1.f, 1.f
                }) {
            const float x = 0.76f * s, xl = 0.67f * s, xn = 0.64f * s;
            for (V3 p : {
                        V3{xl, 0.16f, ZB}, V3{x, 0.4f, ZB}, V3{x, 0.54f, ZB}, V3{xl, 0.05f, -1.8f}, V3{xl, 0.05f, 1.6f}, V3{x, 0.4f, 1.6f}, V3{x, 0.54f, 1.6f},
                        V3{xn * 0.93f, 0.07f, 1.74f}, V3{xn, 0.2f, ZF}, V3{xn, 0.52f, ZF}, V3{xn, 0.54f, 1.83f}
                    }) {
                pts[n++] = p;
            }
        }
        const int tub = M.hull(pts, n, tub_color, nullptr);
        for (int s = 0; s < 2; ++s) {
            const float sx = s == 0 ? -1.f : 1.f;
            side_up_[s] = M.face_by_normal(tub, {sx, 0, 0});
            side_low_[s] = M.face_by_normal(tub, norm(V3{sx, -0.26f, 0}));
            auto side = [&](std::initializer_list<P2> zy, uint32_t col, float gloss) {
                P2 a[16];
                int k = 0;
                for (const P2 &p : zy) {
                    a[k++] = p;
                }
                for (int part = 0; part < 2; ++part) {
                    const int m = side_split(a, k, part == 0, sx, q);
                    if (m >= 3) {
                        M.decal(part == 0 ? side_up_[s] : side_low_[s], q, m, col, gloss);
                    }
                }
            };
            side({{-1.76f, 0.05f}, {1.56f, 0.05f}, {1.56f, 0.2f}, {-1.76f, 0.2f}}, TRIM, 0.15f);              // rocker
            side({{ZB + 0.02f, 0.44f}, {1.58f, 0.44f}, {1.58f, 0.52f}, {ZB + 0.02f, 0.52f}}, 0x2E2C28, 0.3f);  // the band
            side({{-0.645f, 0.2f}, {-0.575f, 0.2f}, {-0.575f, 0.54f}, {-0.645f, 0.54f}}, 0x24221F, 0.1f);      // cab and bed apart
            for (float wz : {
                        1.32f, -1.30f
                    }) {  // the wheel wells
                P2 well[10];
                const float r = 0.66f, yc = -0.08f, y0 = 0.05f;
                const float dz0 = sqrtf(r * r - sq(y0 - yc));
                well[0] = {clampf(wz + dz0, ZB + 0.03f, 1.58f), y0};
                for (int k = 1; k < 8; ++k) {
                    const float an = float(k) * PI / 8;
                    well[k] = {clampf(wz + r * cosf(an), ZB + 0.03f, 1.58f), std::min(0.53f, yc + r * sinf(an))};
                }
                well[8] = {clampf(wz - dz0, ZB + 0.03f, 1.58f), y0};
                for (int part = 0; part < 2; ++part) {
                    const int m = side_split(well, 9, part == 0, sx, q);
                    if (m >= 3) {
                        M.decal(part == 0 ? side_up_[s] : side_low_[s], q, m, 0x2C2924, 0);
                    }
                }
            }
            if (s == 1) {
                side({{-1.5f, 0.42f}, {-1.38f, 0.42f}, {-1.38f, 0.52f}, {-1.5f, 0.52f}}, 0x3E3C38, 0.3f);  // fuel door
            }
        }
        {
            // the front: a grey grille with dark slots, big round lamps
            const int f = M.face_by_normal(tub, {0, 0, 1});
            Q(-0.33f, 0.33f, 0.25f, 0.5f, ZF, q);
            M.decal(f, q, 4, 0x67645C, 0.3f);
            for (int k = -2; k <= 2; ++k) {
                const float x = 0.11f * float(k);
                Q(x - 0.028f, x + 0.028f, 0.28f, 0.47f, ZF, q);
                M.decal(f, q, 4, 0x1A1918);
            }
            for (int s = -1; s <= 1; s += 2) {
                for (int ring = 0; ring < 2; ++ring) {
                    const float r = ring == 0 ? 0.125f : 0.092f;
                    for (int k = 0; k < 10; ++k) {
                        const float a = float(k) * TAU / 10;
                        q[k] = {0.505f * float(s) + r * cosf(a), 0.375f + r * sinf(a), ZF};
                    }
                    M.decal(f, q, 10, ring == 0 ? 0x2A2926 : LAMP, ring == 0 ? 0.4f : 0.9f, ring == 0 ? 0 : 1);
                }
            }
        }
        {
            // the bed's liner
            const int f = M.face_by_normal(tub, {0, 1, 0});
            q[0] = {-0.7f, 0.54f, -1.88f}, q[1] = {0.7f, 0.54f, -1.88f}, q[2] = {0.7f, 0.54f, -0.57f}, q[3] = {-0.7f, 0.54f, -0.57f};
            M.decal(f, q, 4, LINER, 0.1f);
        }
        {
            // the back: lamps (brake, reverse), the plate
            back_face_ = M.face_by_normal(tub, {0, 0, -1});
            for (int s = -1; s <= 1; s += 2) {
                const float a = float(s);
                Q(0.53f * a, 0.73f * a, 0.27f, 0.53f, ZB, q);
                M.decal(back_face_, q, 4, 0x2A2926);
                Q(0.56f * a, 0.70f * a, 0.36f, 0.5f, ZB, q);
                M.decal(back_face_, q, 4, TAIL, 0.8f);
                Q(0.56f * a, 0.70f * a, 0.3f, 0.345f, ZB, q);
                M.decal(back_face_, q, 4, REVERSE, 0.8f);
            }
            Q(-0.18f, 0.18f, 0.19f, 0.33f, ZB, q);
            M.decal(back_face_, q, 4, 0x1E1D1B);
            Q(-0.16f, 0.16f, 0.205f, 0.315f, ZB, q);
            M.decal(back_face_, q, 4, 0xE6E2D6, 0.3f);
        }
    }
    {
        // the hood's raised middle, its sides sloped to catch the light
        const V3 pts[8] = {{-0.3f, 0.54f, 1.1f},     {0.3f, 0.54f, 1.1f},     {0.3f, 0.54f, 1.64f},    {-0.3f, 0.54f, 1.64f},
            {-0.21f, 0.605f, 1.17f}, {0.21f, 0.605f, 1.17f}, {0.21f, 0.605f, 1.57f}, {-0.21f, 0.605f, 1.57f}
        };
        M.hull(pts, 8, paint_color, nullptr);
    }
    // ---- the cab: flush with the body below, its windscreen raked ----
    {
        const V3 A[4] = {{-0.76f, 0.54f, -0.56f}, {0.76f, 0.54f, -0.56f}, {0.76f, 0.54f, 1.04f}, {-0.76f, 0.54f, 1.04f}};
        const V3 T[4] = {{-0.66f, 1.32f, -0.5f}, {0.66f, 1.32f, -0.5f}, {0.66f, 1.32f, 0.48f}, {-0.66f, 1.32f, 0.48f}};
        const int cab = M.loft(A, T, 4, PAINT, 0.55f, PAINT, ROOF);
        // faces: 2 back, 3 right, 4 front, 5 left
        auto glass_quad = [&](int f, V3 p00, V3 p10, V3 p11, V3 p01, bool streak) {
            V3 g[4] = {p00, p10, p11, p01};
            M.decal(f, g, 4, GLASS, 1.0f);
            if (streak) {
                V3 h[4] = {lerp3(p00, p10, 0.16f), lerp3(p00, p10, 0.36f), lerp3(p01, p11, 0.64f), lerp3(p01, p11, 0.44f)};
                M.decal(f, h, 4, GLASS_HI, 1.0f);
            }
        };
        for (int s = 0; s < 2; ++s) {
            const int f = M.face(cab, s == 0 ? 5 : 3);
            const float sx = s == 0 ? -1.f : 1.f;
            const V3 b0{0.76f * sx, 0.54f, -0.56f}, b1{0.76f * sx, 0.54f, 1.04f}, t0{0.66f * sx, 1.32f, -0.5f}, t1{0.66f * sx, 1.32f, 0.48f};
            auto P = [&](float u, float v) {
                return lerp3(lerp3(b0, t0, v), lerp3(b1, t1, v), u);
            };
            glass_quad(f, P(0.05f, 0.42f), P(0.42f, 0.42f), P(0.42f, 0.9f), P(0.07f, 0.9f), true);
            glass_quad(f, P(0.48f, 0.42f), P(0.94f, 0.42f), P(0.9f, 0.9f), P(0.48f, 0.9f), true);
            const float du = 0.69f;  // the driver's shoulders and head
            q[0] = P(du - 0.13f, 0.42f), q[1] = P(du + 0.13f, 0.42f), q[2] = P(du + 0.1f, 0.56f), q[3] = P(du - 0.1f, 0.56f);
            M.decal(f, q, 4, 0x141A20);
            for (int k = 0; k < 6; ++k) {
                const float a = float(k) * TAU / 6;
                q[k] = P(du + 0.06f * cosf(a), 0.68f + 0.1f * sinf(a));
            }
            M.decal(f, q, 6, 0x141A20);
            q[0] = P(0.52f, 0.29f), q[1] = P(0.63f, 0.29f), q[2] = P(0.63f, 0.36f), q[3] = P(0.52f, 0.36f);
            M.decal(f, q, 4, TRIM, 0.4f);  // the door handle
        }
        {
            screen_face_ = M.face(cab, 4);
            const V3 b0{-0.76f, 0.54f, 1.04f}, b1{0.76f, 0.54f, 1.04f}, t0{-0.66f, 1.32f, 0.48f}, t1{0.66f, 1.32f, 0.48f};
            auto P = [&](float u, float v) {
                return lerp3(lerp3(b0, t0, v), lerp3(b1, t1, v), u);
            };
            glass_quad(screen_face_, P(0.08f, 0.25f), P(0.92f, 0.25f), P(0.93f, 0.86f), P(0.07f, 0.86f), true);
            q[0] = P(0.07f, 0.86f), q[1] = P(0.93f, 0.86f), q[2] = P(0.94f, 0.93f), q[3] = P(0.06f, 0.93f);
            M.decal(screen_face_, q, 4, TRIM, 0.3f);  // a dark visor strip
            q[0] = P(0.2f, 0.32f), q[1] = P(0.42f, 0.32f), q[2] = P(0.39f, 0.5f), q[3] = P(0.23f, 0.5f);
            M.decal(screen_face_, q, 4, 0x141A20);
            for (int k = 0; k < 6; ++k) {
                const float a = float(k) * TAU / 6;
                q[k] = P(0.31f + 0.05f * cosf(a), 0.6f + 0.08f * sinf(a));
            }
            M.decal(screen_face_, q, 6, 0x141A20);
        }
        {
            const int f = M.face(cab, 2);
            const V3 b0{-0.76f, 0.54f, -0.56f}, b1{0.76f, 0.54f, -0.56f}, t0{-0.66f, 1.32f, -0.5f}, t1{0.66f, 1.32f, -0.5f};
            auto P = [&](float u, float v) {
                return lerp3(lerp3(b0, t0, v), lerp3(b1, t1, v), u);
            };
            glass_quad(f, P(0.14f, 0.5f), P(0.86f, 0.5f), P(0.86f, 0.88f), P(0.14f, 0.88f), false);
        }
    }
    // ---- the roof: a white slab, corners cut, deep enough to show from the side ----
    {
        V3 pts[16];
        int n = 0;
        const float x = 0.71f, z0 = -0.55f, z1 = 0.57f, c = 0.1f;
        for (float y : {
                    1.32f, 1.4f
                }) {
            for (V3 p : {
                        V3{-x + c, y, z0}, V3{x - c, y, z0}, V3{x, y, z0 + c}, V3{x, y, z1 - c}, V3{x - c, y, z1}, V3{-x + c, y, z1}, V3{-x, y, z1 - c},
                        V3{-x, y, z0 + c}
                    }) {
                pts[n++] = p;
            }
        }
        const int roof = M.hull(pts, n, roof_color, nullptr);
        const int front = M.face_by_normal(roof, {0, 0, 1});
        for (int k = -1; k <= 1; ++k) {  // marker lamps on the visor
            const float xx = 0.15f * float(k);
            Q(xx - 0.045f, xx + 0.045f, 1.335f, 1.385f, 0.57f, q);
            M.decal(front, q, 4, AMBER, 0.6f, 0.8f);
        }
    }
    // ---- mirrors on the doors ----
    for (int sd = -1; sd <= 1; sd += 2) {
        const float sx = float(sd);
        const int m = M.box({sd < 0 ? -0.92f : 0.78f, 0.86f, 0.86f}, {sd < 0 ? -0.78f : 0.92f, 0.98f, 0.95f}, TRIM, 0.3f, BEVEL);
        q[0] = {0.81f * sx, 0.875f, 0.86f}, q[1] = {0.9f * sx, 0.875f, 0.86f}, q[2] = {0.9f * sx, 0.965f, 0.86f}, q[3] = {0.81f * sx, 0.965f, 0.86f};
        M.decal(M.face(m, 4), q, 4, GLASS_HI, 1.0f);
        M.box({sd < 0 ? -0.8f : 0.69f, 0.86f, 0.87f}, {sd < 0 ? -0.69f : 0.8f, 0.93f, 0.94f}, TRIM, 0.3f, BEVEL);  // its base, into the pillar
    }
    // ---- a rack of two wide bars on feet, a bag; the light bar ----
    if (kit.rack) {
        for (float z0 : {
                    -0.3f, 0.1f
                }) {
            for (int s = -1; s <= 1; s += 2) {
                M.box({s < 0 ? -0.58f : 0.54f, 1.4f, z0 + 0.01f}, {s < 0 ? -0.54f : 0.58f, 1.45f, z0 + 0.07f}, TRIM, 0.3f);
            }
            M.box({-0.62f, 1.45f, z0}, {0.62f, 1.5f, z0 + 0.08f}, RACK, 0.4f, BEVEL);
        }
        const int bag = M.box({-0.36f, 1.5f, -0.32f}, {0.36f, 1.64f, 0.18f}, 0x5E6644, 0.05f);
        for (int k = 0; k < 2; ++k) {
            const float x = k == 0 ? -0.2f : 0.14f;
            q[0] = {x, 1.64f, -0.32f}, q[1] = {x + 0.06f, 1.64f, -0.32f}, q[2] = {x + 0.06f, 1.64f, 0.18f}, q[3] = {x, 1.64f, 0.18f};
            M.decal(M.face(bag, 3), q, 4, 0x2E2D2A);
        }
    }
    if (kit.lightbar) {
        for (int s = -1; s <= 1; s += 2) {
            M.box({s < 0 ? -0.44f : 0.4f, 1.4f, 0.42f}, {s < 0 ? -0.4f : 0.44f, 1.46f, 0.48f}, TRIM, 0.3f);
        }
        const int bar = M.box({-0.52f, 1.46f, 0.4f}, {0.52f, 1.54f, 0.5f}, TRIM, 0.3f, BEVEL);
        for (int k = 0; k < 4; ++k) {
            const float x = -0.39f + 0.26f * float(k);
            for (int j = 0; j < 8; ++j) {
                const float a = float(j) * TAU / 8 + PI / 8;
                q[j] = {x + 0.034f * cosf(a), 1.5f + 0.034f * sinf(a), 0.5f};
            }
            M.decal(M.face(bar, 5), q, 8, BAR_LAMP, 0.9f);
        }
    }
    // ---- the bed: walls (dark inside, lit rails), tailgate, a sports bar, cans, a box ----
    for (int s = -1; s <= 1; s += 2) {
        const int w = M.box({s < 0 ? -0.76f : 0.68f, 0.54f, ZB}, {s < 0 ? -0.68f : 0.76f, 0.8f, -0.64f}, PAINT, 0.55f, PAINT_HI);
        M.set_color(M.face(w, s < 0 ? 1 : 0), LINER);
    }
    {
        const int g = M.box({-0.68f, 0.54f, ZB}, {0.68f, 0.8f, ZB + 0.07f}, PAINT, 0.55f, PAINT_HI);
        M.set_color(M.face(g, 5), LINER);
        Q(-0.13f, 0.13f, 0.68f, 0.75f, ZB, q);
        M.decal(M.face(g, 4), q, 4, TRIM, 0.4f);
    }
    if (kit.body != BISON) {
        for (int s = -1; s <= 1; s += 2) {
            M.box({s < 0 ? -0.62f : 0.56f, 0.54f, -0.8f}, {s < 0 ? -0.56f : 0.62f, 1.36f, -0.74f}, RACK, 0.4f);
        }
        M.box({-0.62f, 1.36f, -0.8f}, {0.62f, 1.42f, -0.74f}, RACK, 0.4f, BEVEL);
    }
    for (int k = 0; k < kit.cans; ++k) {  // jerry cans
        const float z0 = k == 0 ? -1.84f : -1.62f;
        const int c = M.box({0.42f, 0.54f, z0}, {0.6f, 0.78f, z0 + 0.18f}, 0xB8392C, 0.4f);
        q[0] = {0.6f, 0.58f, z0 + 0.02f}, q[1] = {0.6f, 0.58f, z0 + 0.06f}, q[2] = {0.6f, 0.74f, z0 + 0.16f}, q[3] = {0.6f, 0.74f, z0 + 0.12f};
        M.decal(M.face(c, 1), q, 4, 0x7E2620);
        q[0] = {0.6f, 0.74f, z0 + 0.02f}, q[1] = {0.6f, 0.74f, z0 + 0.06f}, q[2] = {0.6f, 0.58f, z0 + 0.16f}, q[3] = {0.6f, 0.58f, z0 + 0.12f};
        M.decal(M.face(c, 1), q, 4, 0x7E2620);
        q[0] = {0.46f, 0.78f, z0 + 0.04f}, q[1] = {0.56f, 0.78f, z0 + 0.04f}, q[2] = {0.56f, 0.78f, z0 + 0.14f}, q[3] = {0.46f, 0.78f, z0 + 0.14f};
        M.decal(M.face(c, 3), q, 4, 0x2E2D2A);
    }
    {
        const int c = M.box({-0.62f, 0.54f, -1.84f}, {-0.44f, 0.76f, -1.66f}, 0xC49A62, 0.1f);
        for (int f = 0; f < 2; ++f) {
            const float x = f == 0 ? -0.62f : -0.44f;
            q[0] = {x, 0.64f, -1.82f}, q[1] = {x, 0.64f, -1.68f}, q[2] = {x, 0.665f, -1.68f}, q[3] = {x, 0.665f, -1.82f};
            M.decal(M.face(c, f), q, 4, 0x8A6A40);
        }
    }
    if (kit.body == PICKUP) {  // the spare, lying flat in the bed
        WheelStyle st = wheel_style();
        st.segments = 12;
        const int p = M.begin_poly_part();
        add_wheel(M, st, {0, 0.7f, -1.24f}, {0, 1, 0}, {0, 0, 1}, {1, 0, 0}, 0.4f, 0.4f, 0.3f, 0.9f);
        M.end_poly_part(p);
    }
    // ---- bumpers: lighter top bevels; winch, signals, shackles, hitch ----
    {
        const P2 zy[6] = {{ZF, 0.06f}, {2.0f, 0.06f}, {2.05f, 0.11f}, {2.05f, 0.22f}, {2.0f, 0.26f}, {ZF, 0.26f}};
        const uint32_t edges[6] = {TRIM, TRIM, TRIM, BEVEL, BEVEL, TRIM};
        const int b = M.loft_x(zy, 6, -0.84f, 0.84f, TRIM, edges, 6, 0.25f);
        for (int s = -1; s <= 1; s += 2) {
            const float a = float(s);
            q[0] = {0.62f * a, 0.135f, 2.05f}, q[1] = {0.78f * a, 0.135f, 2.05f}, q[2] = {0.78f * a, 0.2f, 2.05f}, q[3] = {0.62f * a, 0.2f, 2.05f};
            M.decal(M.face(b, 4), q, 4, AMBER, 0.6f, 0.7f);
        }
        if (kit.winch) {
            const int w = M.box({-0.22f, 0.08f, 2.05f}, {0.22f, 0.23f, 2.14f}, 0x5A5852, 0.4f, BEVEL);
            Q(-0.2f, 0.2f, 0.13f, 0.18f, 2.14f, q);
            M.decal(M.face(w, 5), q, 4, 0x8A867C, 0.5f);
            M.box({-0.035f, 0.11f, 2.14f}, {0.035f, 0.2f, 2.18f}, ACCENT, 0.5f);
        }
        for (int s = -1; s <= 1; s += 2) {
            M.box({s < 0 ? -0.68f : 0.6f, 0.0f, 1.94f}, {s < 0 ? -0.6f : 0.68f, 0.06f, 2.02f}, ACCENT, 0.5f);
        }
    }
    {
        const P2 zy[6] = {{ZB, 0.1f}, {ZB, 0.29f}, {-2.04f, 0.29f}, {-2.09f, 0.25f}, {-2.09f, 0.15f}, {-2.05f, 0.1f}};
        const uint32_t edges[6] = {TRIM, BEVEL, BEVEL, TRIM, TRIM, TRIM};
        M.loft_x(zy, 6, -0.8f, 0.8f, TRIM, edges, 6, 0.25f);
        M.box({-0.05f, 0.12f, -2.2f}, {0.05f, 0.19f, -2.09f}, DARK, 0.3f);
    }
    if (kit.armour) {  // a skid plate under the nose, sliders down the sides
        M.box({-0.5f, -0.02f, 0.9f}, {0.5f, 0.05f, 1.86f}, 0x5C5A55, 0.45f, 0x8A8780);
    }
    if (K != 1) {  // pull the back in: everything built so far behind the knee
        for (V3 &v : M.verts) {
            v.z = Zr(v.z);
        }
        for (MPart &p : M.parts) {
            p.lo.z = Zr(p.lo.z), p.hi.z = Zr(p.hi.z);
        }
    }
    if (kit.body == BISON) {  // a canopy over the bed: painted sides with windows, a white top
        const float z0 = ZB + 0.03f, z1 = -0.63f;
        const V3 A[4] = {{-0.75f, 0.8f, z0}, {0.75f, 0.8f, z0}, {0.75f, 0.8f, z1}, {-0.75f, 0.8f, z1}};
        const V3 T[4] = {{-0.69f, 1.31f, z0 + 0.04f}, {0.69f, 1.31f, z0 + 0.04f}, {0.69f, 1.31f, z1}, {-0.69f, 1.31f, z1}};
        const int cp = M.loft(A, T, 4, PAINT, 0.55f, PAINT, ROOF);  // faces: 2 back, 3 right, 4 front, 5 left
        for (int sd = 0; sd < 2; ++sd) {
            const float sx = sd == 0 ? -1.f : 1.f;
            for (int w = 0; w < 2; ++w) {
                const float za = z0 + 0.12f + float(w) * 0.6f, zb = za + 0.5f;
                q[0] = {0.74f * sx, 0.88f, za}, q[1] = {0.74f * sx, 0.88f, zb}, q[2] = {0.7f * sx, 1.22f, zb}, q[3] = {0.7f * sx, 1.22f, za};
                M.decal(M.face(cp, sd == 0 ? 5 : 3), q, 4, GLASS, 1.0f);
            }
        }
        q[0] = {-0.5f, 0.9f, z0}, q[1] = {0.5f, 0.9f, z0}, q[2] = {0.46f, 1.24f, z0 + 0.03f}, q[3] = {-0.46f, 1.24f, z0 + 0.03f};
        M.decal(M.face(cp, 2), q, 4, GLASS, 1.0f);
    }
    if (kit.body != PICKUP) {  // the spare, upright on the back
        WheelStyle st = wheel_style();
        st.segments = 12;
        const int p = M.begin_poly_part();
        add_wheel(M, st, {0, kit.body == BISON ? 0.98f : 0.72f, back_z_ - 0.13f}, {0, 0, -1}, {1, 0, 0}, {0, 1, 0}, 0.3f, 0.38f, 0.22f, 0.7f);
        M.end_poly_part(p);
    }
    // ---- flares: chamfered all round, lighter on top; mud flaps; steps ----
    for (int k = 0; k < 4; ++k) {
        const float side = (k & 1) ? 1.f : -1.f, zc = k < 2 ? 1.32f : rear_z_;
        const float xi = 0.76f * side, xo = 1.04f * side, yc = -0.08f, r0 = 0.66f, r1 = 0.74f;
        const float ang[4] = {15, 55, 125, 165};
        for (int j = 0; j < 3; ++j) {
            const float a0 = ang[j] * PI / 180, a1 = ang[j + 1] * PI / 180;
            const V3 in[4] = {{xi, yc + r0 * sinf(a0), zc + r0 * cosf(a0)}, {xi, yc + r1 * sinf(a0), zc + r1 * cosf(a0)},
                {xi, yc + r1 * sinf(a1), zc + r1 * cosf(a1)}, {xi, yc + r0 * sinf(a1), zc + r0 * cosf(a1)}
            };
            const V3 c = (in[0] + in[1] + in[2] + in[3]) * 0.25f;
            V3 out[4];
            for (int i = 0; i < 4; ++i) {
                out[i] = c + (in[i] - c) * 0.72f;
                out[i].x = xo;
            }
            const int f = M.loft(in, out, 4, TRIM, 0.15f, TRIM, TRIM);
            M.set_color(M.face(f, 3), BEVEL);
        }
        if (k >= 2) {  // mud flaps behind the rear wheels
            M.box({side < 0 ? -1.0f : 0.8f, -0.06f, rear_z_ - 0.74f}, {side < 0 ? -0.8f : 1.0f, 0.11f, rear_z_ - 0.64f}, TRIM, 0.1f, BEVEL);
        }
    }
    for (int s = -1; s <= 1; s += 2) {
        M.box({s < 0 ? -0.86f : 0.77f, 0.1f, -0.58f}, {s < 0 ? -0.77f : 0.86f, 0.18f, 0.56f}, kit.armour ? 0x5C5A55 : TRIM, 0.35f, kit.armour ? 0x8A8780 : BEVEL);
    }
    // ---- the snorkel: slim, an intake facing forward on top ----
    if (kit.snorkel) {
        auto sq4 = [](float y, float z0, float x0, V3 * o) {
            o[0] = {x0, y, z0}, o[1] = {x0 + 0.06f, y, z0}, o[2] = {x0 + 0.06f, y, z0 + 0.06f}, o[3] = {x0, y, z0 + 0.06f};
        };
        auto zat = [](float y) {
            return 0.79f - (y - 0.56f) / 0.68f * 0.22f;
        };
        auto xat = [](float y) {
            return 0.77f - (y - 0.56f) / 0.68f * 0.04f;
        };
        const float ys[4] = {0.56f, 0.8f, 1.0f, 1.24f};
        for (int k = 0; k < 3; ++k) {
            V3 a[4], b[4];
            sq4(ys[k], zat(ys[k]), xat(ys[k]), a);
            sq4(ys[k + 1], zat(ys[k + 1]), xat(ys[k + 1]), b);
            M.loft(a, b, 4, TRIM, 0.3f, TRIM, TRIM);
        }
        const int h = M.box({0.71f, 1.24f, 0.53f}, {0.8f, 1.33f, 0.69f}, TRIM, 0.3f, BEVEL);
        q[0] = {0.72f, 1.25f, 0.69f}, q[1] = {0.79f, 1.25f, 0.69f}, q[2] = {0.79f, 1.32f, 0.69f}, q[3] = {0.72f, 1.32f, 0.69f};
        M.decal(M.face(h, 5), q, 4, 0x1A1918);
    }
    M.special({-0.9f, 0.8f, antenna_z_ - 0.24f}, {-0.55f, 1.85f, antenna_z_ + 0.16f}, 1);  // the antenna
}

// ---- drawing -----------------------------------------------------------------------------------
void TruckModel::side_extra(int s, const P2 *zy, int n, uint32_t col, float gloss)
{
    V3 q[16];
    for (int part = 0; part < 2; ++part) {
        const int m = side_split(zy, n, part == 0, s == 0 ? -1.f : 1.f, q);
        if (m >= 3) {
            frame_.extra(part == 0 ? side_up_[s] : side_low_[s], q, m, col, gloss);
        }
    }
}

void TruckModel::frame_box(const Xf &xf, V3 lo, V3 hi, uint32_t color, uint32_t slats)
{
    V3 c[8];
    for (int k = 0; k < 8; ++k) {
        c[k] = xf.at({(k & 1) ? hi.x : lo.x, (k & 2) ? hi.y : lo.y, (k & 4) ? hi.z : lo.z});
    }
    const V3 mid = xf.at((lo + hi) * 0.5f);
    static const int F[6][4] = {{0, 2, 6, 4}, {1, 3, 7, 5}, {0, 1, 5, 4}, {2, 3, 7, 6}, {0, 1, 3, 2}, {4, 5, 7, 6}};
    frame_.begin_part();
    for (int f = 0; f < 6; ++f) {
        const V3 v[4] = {c[F[f][0]], c[F[f][1]], c[F[f][2]], c[F[f][3]]};
        const int face = frame_.add_face(v, 4, mid, color, 0.1f, (lo.y + hi.y) / 2);
        if (f != 2 && slats) {  // a dark slat round the middle
            const V3 a = (v[0] + v[3]) * 0.5f, b = (v[1] + v[2]) * 0.5f, up = (v[3] - v[0]) * 0.08f;
            const V3 s[4] = {a - up, b - up, b + up, a + up};
            frame_.add_decal(face, s, 4, slats);
        }
    }
    frame_.end_part(xf);
}

void TruckModel::special(void *ctx, int id, uint16_t *fb, const Camera &cam)
{
    const TruckModel &m = *static_cast<TruckModel *>(ctx);
    if (id != 1 || !m.v_) {
        return;
    }
    const Vehicle &v = *m.v_;
    const TruckLook &t = *m.look_;
    const Light &l = *m.light_;
    const V3 base{-0.72f, 0.8f, m.antenna_z_};
    V3 prev = v.at(base);
    const float L = 0.95f;
    for (int k = 1; k <= 6; ++k) {
        const float s = float(k) / 6;
        const V3 p = v.at(base + V3{t.ant_x * s * s, L * s, -0.12f * s + t.ant_z * s * s});
        cam.edge_world(fb, prev, p, to565(mixc(c3(0x8A8780), c3(l.haze), l.fog(length(p - cam.pos)))));
        prev = p;
    }
    const V3 tip = base + V3{t.ant_x, L, -0.12f + t.ant_z};  // a little flag, streaming back
    const float flap = 0.04f * sinf(t.time * 13);
    V3 tri[3] = {v.at(tip), v.at(tip + V3{flap, -0.12f, -0.26f}), v.at(tip + V3{0, -0.2f, 0})};
    cam.poly_world(fb, tri, 3, to565(mixc(c3(0xFF6A2B), c3(l.haze), l.fog(length(tri[0] - cam.pos)))));
}

namespace {
// A bar seen side on: a thin quad turned to the camera.
void bar(uint16_t *fb, const Camera &cam, const Light &l, V3 a, V3 b, float w, uint32_t color)
{
    const V3 side = norm(cross(b - a, cam.pos - a)) * (w / 2);
    const V3 q[4] = {a - side, b - side, b + side, a + side};
    const V3 n = norm(cam.pos - (a + b) * 0.5f);
    cam.poly_world(fb, q, 4, l.px(color, n, (a + b) * 0.5f, cam.pos, 0.3f));
}
}  // namespace

void TruckModel::draw(uint16_t *fb, const Camera &cam, const Light &light, const Vehicle &v, const TruckLook &look, World &world, uint16_t *mask)
{
    const Xf xf{v.at({0, 0, 0}), v.bx, v.by, v.bz};
    int64_t tm = clock_us ? clock_us() : 0;
    auto lap = [&](int k) {
        if (clock_us) {
            const int64_t t = clock_us();
            us[k] += t - tm;
            tm = t;
        }
    };
    const float lift = v.p.y - world.ground(v.p.x, v.p.z);
    // the shadow under it, and a darker one under each tyre
    {
        V3 s[10];
        for (int k = 0; k < 10; ++k) {
            const float a = float(k) * TAU / 10;
            const V3 w = v.p + v.bx * (1.12f * cosf(a)) + v.bz * (2.35f * sinf(a)) - v.bz * 0.1f;
            s[k] = {w.x, world.ground(w.x, w.z) + 0.05f, w.z};
        }
        cam.tint_world(fb, s, 10, 0, std::max(2, int(12 - lift * 4)));
    }
    // the headlamps' pool on the ground ahead, at dusk
    if (false && look.dusk > 0.3f) {  // (the lamps light the land now: Light::lamp; no painted pool over it)
        const V3 f = norm(V3{v.bz.x, 0, v.bz.z}), r = norm(cross(V3{0, 1, 0}, f));
        const float reach_k = kit_.lightbar ? 1.35f : 1;
        for (int layer = 0; layer < 3; ++layer) {  // nested, so the pool fades out
            const float sc = (1.f - 0.27f * float(layer)) * reach_k;
            V3 q[10];
            for (int k = 0; k < 10; ++k) {
                const float u = float(k) / 9, ang = (u - 0.5f) * 1.1f;
                const float reach = (3.f + 12.f * cosf(ang * 1.3f)) * sc;
                const V3 w = v.p + f * (2.3f + reach * cosf(ang)) + r * (reach * sinf(ang));
                q[k] = {w.x, world.ground(w.x, w.z) + 0.05f + 0.01f * float(layer), w.z};
            }
            q[0] = v.p + f * 2.4f - r * 0.7f;
            q[9] = v.p + f * 2.4f + r * 0.7f;
            q[0].y = world.ground(q[0].x, q[0].z) + 0.05f;
            q[9].y = world.ground(q[9].x, q[9].z) + 0.05f;
            cam.tint_world(fb, q, 10, to565(c3(0xFFEFC8)), int(4.5f * look.dusk));
        }
    }
    lap(0);
    // the suspension under it: arms, the drive shaft, the coil-over
    for (int k = 0; k < 4; ++k) {
        V3 ax, fw, up;
        v.wheel_axes(k, &ax, &fw, &up);
        const float side = (k & 1) ? 1.f : -1.f, mz = v.spec.mounts[k].z;
        const V3 c = v.wheel_centre(k), knuckle = c - ax * (TW / 2 + 0.05f);
        bar(fb, cam, light, v.at({0.26f * side, 0.08f, mz + 0.28f}), knuckle - v.by * 0.13f, 0.06f, 0x3C3B37);
        bar(fb, cam, light, v.at({0.26f * side, 0.08f, mz - 0.28f}), knuckle - v.by * 0.13f, 0.06f, 0x3C3B37);
        bar(fb, cam, light, v.at({0.34f * side, 0.36f, mz}), knuckle + v.by * 0.12f, 0.05f, 0x3C3B37);
        bar(fb, cam, light, v.at({0.1f * side, 0.14f, mz}), knuckle, 0.07f, 0x5E5C56);
        const V3 top = v.at({0.52f * side, 0.5f, mz}), bot = knuckle + v.by * 0.04f;
        bar(fb, cam, light, top, bot, 0.05f, 0x6E6C66);
        const V3 axis = bot - top, sd = norm(cross(axis, cam.pos - top)) * 0.065f;
        const uint16_t coil = to565(mixc(light.lit(0xE04A2A, {0, 1, 0}, c, cam.pos, 0.3f), c3(light.haze), light.fog(length(c - cam.pos))));
        V3 prev = top + axis * 0.14f + sd;
        for (int j = 1; j <= 10; ++j) {
            const V3 p = top + axis * (0.14f + 0.66f * float(j) / 10) + sd * ((j & 1) ? -1.f : 1.f);
            cam.edge_world(fb, prev, p, coil);
            prev = p;
        }
    }
    lap(1);
    // this frame's parts: the wheels at their turn, the load; the mud on it
    frame_.clear();
    const WheelStyle ws = wheel_style();
    for (int k = 0; k < 4; ++k) {
        V3 ax, fw, up;
        v.wheel_axes(k, &ax, &fw, &up);
        frame_.begin_part();
        add_wheel(frame_, ws, v.wheel_centre(k), ax, fw, up, v.wheel[k].spin, v.spec.radius, TW, -0.1f);
        frame_.end_part(xf);
    }
    for (int k = 0; k < std::min(look.cargo, kit_.body == BURRO ? 2 : 4) && kit_.body != BISON; ++k) {  // (the Bison's are under its canopy)
        const float x0 = (k & 1) ? 0.03f : -0.37f, z0 = kit_.body == BURRO ? -1.3f : (k & 2) ? -1.2f : -1.62f;
        frame_box(xf, {x0, 0.86f, z0}, {x0 + 0.34f, 1.14f, z0 + 0.36f}, 0xC49A62, 0x8A6A40);
    }
    if (look.tide > 0.1f && look.wet > 0.2f) {  // soaked to the depth it waded
        const float t = std::min(0.53f, look.tide);
        for (int s = 0; s < 2; ++s) {
            const P2 a[4] = {{back_z_ + 0.02f, 0.2f}, {1.58f, 0.2f}, {1.58f, t}, {back_z_ + 0.02f, t}};
            side_extra(s, a, 4, PAINT_WET, 0.6f);
            const float t2 = std::min(0.53f, look.tide + 0.012f), t1 = std::min(0.52f, look.tide);
            const P2 b[4] = {{back_z_ + 0.02f, t1}, {1.58f, t1}, {1.58f, t2}, {back_z_ + 0.02f, t2}};
            side_extra(s, b, 4, 0x3A2A18, 0.2f);
        }
    }
    for (int i = 0; i < look.n_spots; ++i) {  // mud thrown up onto the sides and the back (each one's outline worked out once)
        const Spot &sp = look.spots[i];
        SpotShape &sh = spot_shape_[i];
        if (sh.side != sp.side || sh.key[0] != sp.u || sh.key[1] != sp.y || sh.key[2] != sp.r || sh.key[3] != sp.turn) {
            sh.side = sp.side, sh.key[0] = sp.u, sh.key[1] = sp.y, sh.key[2] = sp.r, sh.key[3] = sp.turn;
            P2 blob[6];
            for (int k = 0; k < 6; ++k) {
                const float a = sp.turn + float(k) * TAU / 6, rr = sp.r * (0.6f + 0.5f * fabsf(sinf(sp.turn * 3 + float(k) * 1.7f)));
                if (sp.side < 2) {
                    blob[k] = {clampf(sp.u + rr * cosf(a) * 1.3f, back_z_ + 0.02f, 1.58f), clampf(sp.y + rr * sinf(a), 0.06f, 0.53f)};
                } else {
                    blob[k] = {clampf(sp.u + rr * cosf(a) * 1.2f, -0.74f, 0.74f), clampf(sp.y + rr * sinf(a), 0.17f, 0.53f)};
                }
            }
            if (sp.side < 2) {
                for (int part = 0; part < 2; ++part) {
                    sh.n[part] = side_split(blob, 6, part == 0, sp.side == 0 ? -1.f : 1.f, sh.q[part]);
                    sh.face[part] = part == 0 ? side_up_[sp.side] : side_low_[sp.side];
                }
            } else {
                for (int k = 0; k < 6; ++k) {
                    sh.q[0][k] = {blob[k].x, blob[k].y, back_z_};
                }
                sh.n[0] = 6, sh.face[0] = back_face_, sh.n[1] = 0;
            }
        }
        for (int part = 0; part < 2; ++part) {
            if (sh.n[part] >= 3) {
                frame_.extra(sh.face[part], sh.q[part], std::min(sh.n[part], 16), sp.col, 0.3f);
            }
        }
    }
    {
        const float film = std::max(look.dirt * 0.6f, look.dust * 0.8f);
        if (film > 0.25f) {  // a film of mud or dust on the screen, two clean arcs where the wipers swept
            const V3 b0{-0.76f, 0.54f, 1.04f}, b1{0.76f, 0.54f, 1.04f}, t0{-0.66f, 1.32f, 0.48f}, t1{0.66f, 1.32f, 0.48f};
            auto P = [&](float u, float w) {
                return lerp3(lerp3(b0, t0, w), lerp3(b1, t1, w), u);
            };
            const uint32_t fc = mixhex(GLASS, hexc(look.dirt * 0.6f > look.dust * 0.8f ? look.dirt_col : look.dust_col), std::min(0.4f, film));
            const V3 q[4] = {P(0.08f, 0.25f), P(0.92f, 0.25f), P(0.93f, 0.86f), P(0.07f, 0.86f)};
            frame_.extra(screen_face_, q, 4, fc, 0.3f);
            for (float cu : {
                        0.3f, 0.72f
                    }) {
                V3 arc[8];
                arc[0] = P(cu, 0.27f);
                for (int k = 0; k <= 6; ++k) {
                    const float an = PI * float(k) / 6;
                    arc[k + 1] = P(cu + 0.2f * cosf(an), 0.27f + 0.5f * sinf(an));
                }
                frame_.extra(screen_face_, arc, 8, GLASS, 1.0f);
            }
        }
    }
    lap(2);
    TruckShader sh;
    sh.L = &light;
    sh.t = &look;
    sh.liv = &livery(kit_.livery);
    sh.spec_at = v.p + V3{0, 1, 0};
    sh.prepare(cam);
    ModelDrawOpts o;
    if (look.cut_y > -1e8f) {
        o.cut_y = look.cut_y;
        o.cut_hide = look.cut_snow;
        o.cut_tint = 0x46788C;
        o.cut_k = 19;
    }
    v_ = &v, look_ = &look, light_ = &light;
    draw_model(fb, cam, light, model, xf, frame_, sh, o, &TruckModel::special, this, mask);
    // lamps glowing at dusk, brake lamps when braking: a lamp glows only to the side it faces
    const bool front_seen = dot(v.bz, cam.pos - v.at({0, 0.4f, 1.9f})) > 0;
    const bool back_seen = dot(v.bz, cam.pos - v.at({0, 0.4f, -1.95f})) < 0;
    if (look.dusk > 0.3f && front_seen) {
        for (int s = -1; s <= 1; s += 2) {
            cam.glow_at(fb, v.at({0.505f * float(s), 0.375f, 1.92f}), 0.34f, rgb(150, 140, 110), 0.25f, 18);
        }
        if (kit_.lightbar) {
            for (int k = 0; k < 4; ++k) {
                cam.glow_at(fb, v.at({-0.39f + 0.26f * float(k), 1.5f, 0.52f}), 0.16f, rgb(110, 105, 85), 0.3f, 10);
            }
        }
    }
    if ((look.braking || look.dusk > 0.3f) && back_seen) {
        const int r = look.braking ? 150 : 70;
        for (int s = -1; s <= 1; s += 2) {
            cam.glow_at(fb, v.at({0.63f * float(s), 0.43f, -1.95f}), 0.2f, rgb(r, r / 6, r / 8), 0.3f, 12);
        }
    }
}

}  // namespace rb
}  // namespace games
