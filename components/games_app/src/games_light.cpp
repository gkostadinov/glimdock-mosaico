// SPDX-License-Identifier: Apache-2.0
// Light for the games' 3D scenes (games_light.h).
#include "games_light.h"

namespace games {

float Light::intensity(V3 n) const
{
    const float diff = std::max(0.f, dot(n, sun)) * sun_k;
    const float hemi = amb_k * (0.72f + 0.28f * n.y);
    const float fill = std::max(0.f, dot(n, fill_dir())) * amb_k * 0.32f;
    return (hemi + fill) * lum(amb_col) + diff * lum(sun_col);
}

C3 Light::light_at(V3 n) const
{
    const float diff = std::max(0.f, dot(n, sun)) * sun_k;
    const float hemi = amb_k * (0.72f + 0.28f * n.y);
    const float fill = std::max(0.f, dot(n, fill_dir())) * amb_k * 0.32f;
    return amb_col * (hemi + fill) + sun_col * diff;
}

C3 Light::lit(uint32_t base, V3 n, V3 at, V3 eye, float gloss, float emissive) const
{
    const C3 b = c3(base);
    C3 col = modulate(b, light_at(n));
    if (gloss > 0) {
        const V3 v = norm(eye - at);
        const V3 h = norm(sun + v);
        const float s = ipow(std::max(0.f, dot(n, h)), 30) * gloss * sun_k * 1.6f;
        const float rim = ipow(1 - fabsf(dot(n, v)), 3) * 0.35f * gloss;
        col = col + sun_col * s + amb_col * (rim * 0.5f);
    }
    if (lamp_k > 0) {  // the lamp: lit by it as by a light of its own, facing it more
        const float k = lamp_at(at);
        if (k > 0.01f) {
            const V3 to = norm(lamp_p - at);
            col = col + modulate(b, lamp_col) * (1.5f * k * (0.25f + 0.75f * std::max(0.f, dot(n, to))));
        }
    }
    if (emissive > 0) {
        col = mixc(col, b, emissive);
    }
    return col;
}

C3 Light::tint(C3 c) const
{
    const C3 t = mixc(sun_col, amb_col, 0.45f);
    return mixc(c, modulate(c, t) * (255 / std::max(1.f, lum(t) * 255)), 0.3f);
}

C3 Light::shine(V3 n, V3 spec_at, V3 eye, float gloss, float sharp) const
{
    const V3 v = norm(eye - spec_at), h = norm(sun + v);
    return sun_col * (ipow(std::max(0.f, dot(n, h)), int(sharp)) * gloss * sun_k * 0.9f);
}

C3 ramp3(float I, uint32_t s, uint32_t m, uint32_t l, float top)
{
    return I < 0.78f ? mixc(c3(s), c3(m), smoothstep(0.28f, 0.78f, I)) : mixc(c3(m), c3(l), top * smoothstep(0.8f, 1.4f, I));
}

}  // namespace games
