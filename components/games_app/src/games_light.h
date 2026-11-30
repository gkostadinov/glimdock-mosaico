// SPDX-License-Identifier: Apache-2.0
// Light for the games' 3D scenes: a colour in floats, a light model (sky
// light from above, the sun, a fill from the other side, gloss and a bright
// rim for shiny surfaces), distance fog, and three-shade ramps: a material
// that keeps its hue in any light picks between hand-chosen shadow, middle
// and highlight colours by how much light it gets.
#pragma once

#include "games_3d.h"

namespace games {

// A colour, 0..255 a channel, in floats for light maths.
struct C3 {
    float r, g, b;
};
inline C3 c3(uint32_t c)
{
    return {float((c >> 16) & 255), float((c >> 8) & 255), float(c & 255)};
}
inline C3 operator*(C3 a, float k)
{
    return {a.r * k, a.g * k, a.b * k};
}
inline C3 operator+(C3 a, C3 b)
{
    return {a.r + b.r, a.g + b.g, a.b + b.b};
}
inline C3 modulate(C3 a, C3 b)
{
    return {a.r * b.r / 255, a.g * b.g / 255, a.b * b.b / 255};
}
inline C3 mixc(C3 a, C3 b, float k)
{
    return {a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k, a.b + (b.b - a.b) * k};
}
inline float lum(C3 c)
{
    return (0.3f * c.r + 0.59f * c.g + 0.11f * c.b) / 255;
}
inline uint32_t hexc(C3 c)
{
    const int r = std::clamp(int(c.r + 0.5f), 0, 255), g = std::clamp(int(c.g + 0.5f), 0, 255), b = std::clamp(int(c.b + 0.5f), 0, 255);
    return uint32_t(r << 16 | g << 8 | b);
}
inline uint16_t to565(C3 c)
{
    return rgb(int(c.r + 0.5f), int(c.g + 0.5f), int(c.b + 0.5f));
}
inline uint32_t mixhex(uint32_t a, uint32_t b, float k)
{
    return hexc(mixc(c3(a), c3(b), k));
}

struct Light {
    V3 sun{0.5f, 0.8f, -0.3f};  // towards the sun, unit
    C3 sun_col{255, 245, 230}, amb_col{200, 215, 235};
    float sun_k = 0.6f, amb_k = 0.55f;
    uint32_t haze = 0xE6DAC2;  // the fog's colour
    float fog0 = 16, fog1 = 54;
    // A lamp (a truck's headlights at night): a cone from lamp_p along lamp_d (unit), lamp_reach metres, strength
    // lamp_k (0: off). Faces in it are lit by it as by a light of their own: lit() adds it.
    V3 lamp_p{}, lamp_d{0, 0, 1};
    float lamp_k = 0, lamp_reach = 30;
    C3 lamp_col{255, 238, 205};
    // How much of the lamp reaches a point (0..1): in its cone, falling off with distance.
    float lamp_at(V3 at) const
    {
        if (lamp_k <= 0) {
            return 0;
        }
        const V3 d = at - lamp_p;
        const float dist2 = d.x * d.x + d.y * d.y + d.z * d.z;
        if (dist2 > lamp_reach * lamp_reach || dist2 < 0.25f) {
            return 0;
        }
        const float dist = sqrtf(dist2), c = (d.x * lamp_d.x + d.y * lamp_d.y + d.z * lamp_d.z) / dist;
        if (c < 0.74f) {
            return 0;
        }
        const float r = dist / lamp_reach;
        return lamp_k * smoothstep(0.74f, 0.92f, c) * (1 - r * r) / (1 + 6 * r * r);
    }
    // A colour already lit (565) with the lamp's light on it: brighter, warmer (the ground, whose own light is kept).
    uint16_t lamp565(uint16_t c, V3 at) const
    {
        const float k = lamp_at(at);
        if (k <= 0.01f) {
            return c;
        }
        const C3 x{float((c >> 11) << 3), float(((c >> 5) & 63) << 2), float((c & 31) << 3)};
        return to565(x * (1 + 2.6f * k) + lamp_col * (0.22f * k));
    }

    float fog(float distance) const
    {
        return smoothstep(fog0, fog1, distance) * 0.97f;
    }
    // How much light a face facing n gets (about 0.3 in shade to 1.4 in sun).
    float intensity(V3 n) const;
    // The light's colour on a face facing n (0..255 a channel, more in sun):
    // a matte colour lit is modulate(colour, light_at(n)).
    C3 light_at(V3 n) const;
    // The fill's way (from the side away from the sun), kept while the sun stays.
    V3 fill_dir() const
    {
        if (sun.x != fill_sun_.x || sun.y != fill_sun_.y || sun.z != fill_sun_.z) {
            fill_ = norm(V3{-sun.x, 0.35f, -sun.z});
            fill_sun_ = sun;
        }
        return fill_;
    }
    // A face of colour base facing n, at a point, seen from eye: lit (gloss
    // adds a highlight and a bright rim; emissive keeps the colour as is).
    C3 lit(uint32_t base, V3 n, V3 at, V3 eye, float gloss = 0, float emissive = 0) const;
    // The same, fogged, as a pixel.
    uint16_t px(uint32_t base, V3 n, V3 at, V3 eye, float gloss = 0, float emissive = 0) const
    {
        return to565(mixc(lit(base, n, at, eye, gloss, emissive), c3(haze), fog(length(at - eye))));
    }
    // A little of the light's colour on a colour (dusk warms it).
    C3 tint(C3 c) const;
    // A sun highlight for a surface facing n, from one point (spec_at) for a
    // whole object, so faces facing alike shine alike.
    C3 shine(V3 n, V3 spec_at, V3 eye, float gloss, float sharp = 40) const;
    // The same with the half-way vector worked out once (norm(sun + to the eye)).
    C3 shine_h(V3 n, V3 h, float gloss, int sharp = 40) const
    {
        return sun_col * (ipow(std::max(0.f, dot(n, h)), sharp) * gloss * sun_k * 0.9f);
    }

private:
    mutable V3 fill_{0, 0, 0}, fill_sun_{0, 0, 0};
};

// Between hand-picked shadow, middle and highlight colours by intensity:
// top limits how far towards the highlight it goes (0..1).
C3 ramp3(float intensity, uint32_t shadow, uint32_t mid, uint32_t light, float top);

}  // namespace games
