// SPDX-License-Identifier: Apache-2.0
// Land for the games' 3D scenes, and a scene to draw it with everything on it:
// - Heightfield: a grid of heights (a game's own function, often noise,
//   costly) worked out once a lattice point and kept in a direct-mapped
//   cache, so drawing and physics near the camera reuse them. Each cell is
//   two triangles split corner (0,0) to (1,1); ground() is exact to them.
// - CellCache<T>: the same cache for anything a game works out per cell
//   (colours, what grows there).
// - Scene: items (cells, objects, effects) with a depth, sorted far to near,
//   drawn by the game in that order (the painter's algorithm).
#pragma once

#include "games_3d.h"

namespace games {

struct Ground {
    float h;
    V3 n;  // up, unit
};

class Heightfield {
public:
    using HeightFn = float (*)(void *ctx, float x, float z);
    void init(float cell, HeightFn fn, void *ctx);
    void forget();  // the land changed: work everything out again
    float cell() const
    {
        return cell_;
    }
    float vh(int i, int j);  // the height at lattice point (i, j)
    V3 vertex(int i, int j)
    {
        return {float(i) * cell_, vh(i, j), float(j) * cell_};
    }
    Ground ground(float x, float z);

private:
    static constexpr int N = 64;  // a power of two: 64 x 64 points round the camera
    float cell_ = 1;
    HeightFn fn_ = nullptr;
    void *ctx_ = nullptr;
    struct Slot {
        int32_t i, j;
        float h;
    } slot_[N * N];
};

template <class T, int N = 64>
class CellCache {
public:
    void forget()
    {
        for (Slot &s : slot_) {
            s.valid = false;
        }
    }
    // The value for cell (i, j), made by make(i, j, &value) the first time.
    template <class Make>
    const T &get(int i, int j, Make make)
    {
        Slot &s = slot_[(uint32_t(j) & (N - 1)) * N + (uint32_t(i) & (N - 1))];
        if (!s.valid || s.i != i || s.j != j) {
            make(i, j, &s.v);
            s.i = i, s.j = j, s.valid = true;
        }
        return s.v;
    }

private:
    struct Slot {
        int32_t i = 0, j = 0;
        bool valid = false;
        T v;
    } slot_[N * N];
};

struct SceneItem {
    float depth;
    uint16_t kind;
    int32_t a, b;
};
class Scene {
public:
    static constexpr int MAX = 2400;
    void clear()
    {
        n_ = 0;
    }
    bool add(float depth, int kind, int a, int b = 0)
    {
        if (n_ >= MAX) {
            return false;
        }
        items_[n_++] = {depth, uint16_t(kind), a, b};
        return true;
    }
    void sort();  // far first
    int size() const
    {
        return n_;
    }
    const SceneItem &operator[](int i) const
    {
        return items_[i];
    }

private:
    SceneItem items_[MAX];
    int n_ = 0;
};

// Whether a point (with a radius) is worth drawing: in front, within reach,
// inside the view (with margin). depth: its camera-space depth.
bool in_view(const Camera &cam, V3 c, float radius, float reach, float *depth);

}  // namespace games
