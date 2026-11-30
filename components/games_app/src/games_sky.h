// SPDX-License-Identifier: Apache-2.0
// A sky for the games' 3D scenes: a gradient from the haze at the horizon to
// the zenith, two layers of ridges (the game's own outline, say mesas or
// jagged peaks), the sun's glow, clouds (lit billows on a flat, shaded base,
// drifting) and a far flock of birds. The gradient and ridges are worked out
// in 2 x 2 pixel blocks: smooth enough at this size, a quarter of the work.
#pragma once

#include "games_fx.h"

namespace games {

struct SkyStyle {
    C3 zenith{90, 143, 214}, haze{228, 220, 198}, far_hills{175, 192, 210}, near_hills{143, 166, 190}, cloud{255, 255, 255};
    float snow_caps = 0;   // the far ridge's tops white (0..1)
    float face_glow = 0;   // the near ridge's faces catch a low sun (0..1), in glow
    C3 glow{200, 106, 72};
    float birds = 0;       // a flock (0..1: shown above 0.3)
    float cloud_scale = 1;
};

class Sky {
public:
    // The ridge line's elevation (about 0..0.3) at an azimuth (radians), for
    // layer 0 (far) and 1 (near).
    using Profile = float (*)(void *ctx, float azimuth, int layer);
    void set_profile(Profile p, void *ctx)
    {
        profile_ = p, ctx_ = ctx;
    }
    void make_clouds(uint32_t seed, int count);
    // Where the land will surely cover the sky: per 2-pixel column (W / 2), the
    // elevation (as the sky measures it) below which nothing need be drawn.
    // nullptr: draw it all. Kept until changed.
    void set_cover(const float *cover)
    {
        cover_ = cover;
    }
    void draw(uint16_t *fb, const Camera &cam, const Light &light, const SkyStyle &style, float time);
    int64_t us[2] = {};  // with a clock: time in the gradient and ridges, and in the clouds (added up)

private:
    Profile profile_ = nullptr;
    const float *cover_ = nullptr;
    void *ctx_ = nullptr;
    struct Cloud {
        float az, el, size;
    } clouds_[16];
    int n_clouds_ = 0;
    float pf_[W / 2 + 1], pn_[W / 2 + 1];
    uint16_t lut_[128 + 32 + 32 + 128];  // this frame's colours: the sky, the near and far ridges, the sky half a step up (dither)
};

}  // namespace games
