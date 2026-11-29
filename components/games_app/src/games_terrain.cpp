// SPDX-License-Identifier: Apache-2.0
// Land for the games' 3D scenes (games_terrain.h).
#include "games_terrain.h"

namespace games {

void Heightfield::init(float cell, HeightFn fn, void *ctx)
{
    cell_ = cell, fn_ = fn, ctx_ = ctx;
    forget();
}

void Heightfield::forget()
{
    for (Slot &s : slot_) {
        s.i = INT32_MIN;
    }
}

float Heightfield::vh(int i, int j)
{
    Slot &s = slot_[(uint32_t(j) & (N - 1)) * N + (uint32_t(i) & (N - 1))];
    if (s.i != i || s.j != j) {
        s.i = i, s.j = j;
        s.h = fn_(ctx_, float(i) * cell_, float(j) * cell_);
    }
    return s.h;
}

Ground Heightfield::ground(float x, float z)
{
    const float gx = x / cell_, gz = z / cell_;
    const int i = int(floorf(gx)), j = int(floorf(gz));
    const float fx = gx - float(i), fz = gz - float(j);
    const float h00 = vh(i, j), h10 = vh(i + 1, j), h01 = vh(i, j + 1), h11 = vh(i + 1, j + 1);
    Ground g;
    if (fx >= fz) {
        g.h = h00 + (h10 - h00) * fx + (h11 - h10) * fz;
        g.n = norm({-(h10 - h00) / cell_, 1, -(h11 - h10) / cell_});
    } else {
        g.h = h00 + (h11 - h01) * fx + (h01 - h00) * fz;
        g.n = norm({-(h11 - h01) / cell_, 1, -(h01 - h00) / cell_});
    }
    return g;
}

void Scene::sort()
{
    std::sort(items_, items_ + n_, [](const SceneItem &a, const SceneItem &b) { return a.depth > b.depth; });
}

bool in_view(const Camera &cam, V3 c, float radius, float reach, float *depth)
{
    const V3 v = cam.to_cam(c);
    *depth = v.z;
    if (v.z < -radius || v.z > reach + radius) {
        return false;
    }
    const float tx = (cam.cx + 6) / cam.focal, ty = (cam.cy + 6) / cam.focal;
    return fabsf(v.x) < v.z * tx + radius * 1.5f && fabsf(v.y) < v.z * ty + radius * 1.5f + 8;
}

}  // namespace games
