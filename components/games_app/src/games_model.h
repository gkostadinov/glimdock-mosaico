// SPDX-License-Identifier: Apache-2.0
// Models for the games' 3D scenes, made of convex parts (boxes, prisms,
// lofts between two outlines, hulls of points) built once in the model's own
// space, with decals (windows, lamps, stripes) lying on their faces.
//
// Drawn without a depth buffer: a convex part's faces turned to the camera
// never overlap, so only the parts need ordering. For each pair, every axis
// on which their boxes are apart says which can hide the other (the one on
// the camera's side); if those disagree, neither can, and no rule is needed.
// Overlapping boxes give a soft rule (the axis they overlap least on), kept
// unless it fights a firm one. A game's shader colours each face (a paint
// that keeps its hue in any light, mud low down, snow on top); a cut plane
// hides or tints what is under water or deep snow; a dark line goes round
// the silhouette so the model reads against busy ground.
//
// Nothing is allocated while drawing: the per-frame parts (wheels that turn)
// and decals (mud that builds up) go in a ModelFrame the game keeps.
#pragma once

#include <vector>

#include "games_light.h"

namespace games {

struct MFace {
    int first, count;  // corners in Model::verts
    V3 n;               // outward, model space
    float dy;           // the face's height in the model (its corners' mean y)
    uint32_t color;
    float gloss, emissive;
    int decal_first, decal_count;
};
struct MDecal {
    int first, count;
    uint32_t color;
    float gloss, emissive;
};
struct MPart {
    V3 lo, hi;  // its box, model space
    int face_first, face_count;
    int special;  // >= 0: drawn by the game (lines), its id
};

// Somewhere faces go: a model (model space, built once) or a frame (world
// space, this frame only). Shapes built against a sink (a wheel) serve both.
class ModelSink {
public:
    virtual ~ModelSink() = default;
    // A polygon facing away from inside; dy: its height in the model (dirt).
    virtual int poly(const V3 *pts, int n, V3 inside, uint32_t color, float gloss, float dy) = 0;
    virtual void poly_decal(int face, const V3 *pts, int n, uint32_t color, float gloss = 0, float emissive = 0) = 0;
};

class Model : public ModelSink {
public:
    // faces: 0 -x, 1 +x, 2 -y, 3 +y, 4 -z, 5 +z
    int box(V3 lo, V3 hi, uint32_t color, float gloss = 0.15f, uint32_t top = 0);
    // A prism: a convex outline in (z, y) from x0 to x1. Faces: 0 the x0 cap,
    // 1 the x1 cap, then one per outline edge (colours by edge, the last
    // repeated).
    int loft_x(const P2 *zy, int n, float x0, float x1, uint32_t cap, const uint32_t *edges, int n_edges, float gloss);
    // Between two convex outlines with as many corners. Faces: 0 A, 1 B, then
    // one per edge (A[i] A[i+1] B[i+1] B[i]).
    int loft(const V3 *A, const V3 *B, int n, uint32_t side, float gloss, uint32_t cap_a, uint32_t cap_b);
    // The convex hull of points (a few dozen at most), coloured by color_of
    // from each face's outward normal.
    using ColorOf = uint32_t (*)(void *ctx, V3 n, float *gloss);
    int hull(const V3 *pts, int n, ColorOf color_of, void *ctx);
    // A part the game draws itself (an antenna's lines): its box, for the order.
    int special(V3 lo, V3 hi, int id);

    int face(int part, int k) const
    {
        return parts[size_t(part)].face_first + k;
    }
    int face_by_normal(int part, V3 n) const;
    void decal(int face, const V3 *pts, int n, uint32_t color, float gloss = 0, float emissive = 0);
    void set_color(int face, uint32_t color)
    {
        faces[size_t(face)].color = color;
    }
    // A part of any polygons (convex, or with its faces added back to front):
    // begin_part, poly / poly_decal, end_part (its box from its corners).
    int begin_poly_part();
    void end_poly_part(int part);
    int poly(const V3 *pts, int n, V3 inside, uint32_t color, float gloss, float dy) override;
    void poly_decal(int face, const V3 *pts, int n, uint32_t color, float gloss = 0, float emissive = 0) override
    {
        decal(face, pts, n, color, gloss, emissive);
    }
    void clear()
    {
        verts.clear(), faces.clear(), decals.clear(), parts.clear();
    }

    std::vector<V3> verts;
    std::vector<MFace> faces;
    std::vector<MDecal> decals;
    std::vector<MPart> parts;

private:
    int add_face(const V3 *pts, int n, V3 inside, uint32_t color, float gloss);
    int begin_part();
    void end_part(int part, V3 lo, V3 hi);
};

// Where a model stands: model space to world (o + x*mx + y*my + z*mz).
struct Xf {
    V3 o, x, y, z;
    V3 at(V3 d) const
    {
        return o + x * d.x + y * d.y + z * d.z;
    }
    V3 dir(V3 d) const
    {
        return x * d.x + y * d.y + z * d.z;
    }
    V3 local(V3 w) const
    {
        const V3 d = w - o;
        return {dot(d, x), dot(d, y), dot(d, z)};
    }
};

// A face (or a decal on it) to colour.
struct ShadeIn {
    V3 n, c;       // world normal and centre
    float dy, up;  // its height in the model; how much it faces the model's up
    uint32_t color;
    float gloss, emissive;
    bool decal;
};
class ModelShader {
public:
    virtual ~ModelShader() = default;
    // The colour before fog (the drawer fogs it).
    virtual C3 shade(const ShadeIn &in, const Camera &cam) const = 0;
};

// Per-frame parts and decals, kept by the game and reused.
class ModelFrame : public ModelSink {
public:
    static constexpr int MAX_VERTS = 2200, MAX_FACES = 380, MAX_DECALS = 420, MAX_PARTS = 12;
    void clear();
    // A part in world space (a wheel at its turn): faces added until end_part.
    void begin_part();
    int add_face(const V3 *world, int n, V3 inside, uint32_t color, float gloss, float dy);
    void add_decal(int face, const V3 *world, int n, uint32_t color, float gloss = 0, float emissive = 0);
    void end_part(const Xf &xf);  // its box from its corners
    // A decal on one of the model's faces (model space), for this frame only.
    void extra(int model_face, const V3 *pts, int n, uint32_t color, float gloss = 0, float emissive = 0);
    int poly(const V3 *pts, int n, V3 inside, uint32_t color, float gloss, float dy) override
    {
        return add_face(pts, n, inside, color, gloss, dy);
    }
    void poly_decal(int face, const V3 *pts, int n, uint32_t color, float gloss = 0, float emissive = 0) override
    {
        add_decal(face, pts, n, color, gloss, emissive);
    }

private:
    friend void draw_model(uint16_t *, const Camera &, const Light &, const Model &, const Xf &, const ModelFrame &, const ModelShader &,
                           const struct ModelDrawOpts &, void (*)(void *, int, uint16_t *, const Camera &), void *, uint16_t *);
    struct F {
        int first, count;
        V3 n;
        float dy;
        uint32_t color;
        float gloss;
        int decal_first, decal_count;
    };
    struct D {
        int first, count;
        uint32_t color;
        float gloss, emissive;
        int face;  // model face (extras) or frame face
    };
    struct P {
        int face_first, face_count;
        V3 lo, hi;
    };
    V3 v_[MAX_VERTS];
    F f_[MAX_FACES];
    D d_[MAX_DECALS];     // decals on frame faces (by face)
    D extra_[MAX_DECALS]; // decals on model faces
    P p_[MAX_PARTS];
    int nv_ = 0, nf_ = 0, nd_ = 0, ne_ = 0, np_ = 0, part_face0_ = 0;

public:
    // The drawer's scratch for ordering parts (here, not static: it is big,
    // and a game keeps its frame in PSRAM).
    static constexpr int MAX_ORDER = 128;
    struct Order {
        uint8_t rule[MAX_ORDER][MAX_ORDER];  // 0 none, 1 firm, 2 soft: row before column
        int firm[MAX_ORDER], soft[MAX_ORDER], out[MAX_ORDER];
        float depth[MAX_ORDER];
        V3 lo[MAX_ORDER], hi[MAX_ORDER];
        bool done[MAX_ORDER];
        // the last order and where the eye was (model space): kept while the eye stays near
        V3 eye{1e9f, 0, 0};
        int n = 0;
    };
    mutable Order order;
};

// A wheel: a tyre (lugs notching its outline, darker sidewalls, a lighter
// shoulder ring, raised letters) on a rim with windows, its faces added back
// to front (lugs are not convex), its outer side dressed (and the inner one
// if dress_inside). axle points out of the outer side; spin turns it.
struct WheelStyle {
    uint32_t tread = 0x45433F, groove = 0x33322F, tyre = 0x242321, shoulder = 0x33322F, letters = 0x5A5852;
    uint32_t lip = 0x9C7442, rim = 0xDCAA5E, windows = 0x1C1B1A, cap = 0x3C3A36;
    int segments = 16;  // even
    bool lugs = true, letters_on = true;
};
void add_wheel(ModelSink &out, const WheelStyle &style, V3 centre, V3 axle, V3 fwd, V3 up, float spin, float radius, float width, float dy,
               bool dress_inside = false);

struct ModelDrawOpts {
    // A cut: below cut_y (world), faces are hidden (cut_hide: a white lip
    // drawn on the cut, deep snow) or tinted towards cut_tint by cut_k (0..32)
    // with a line of cut_line on the cut (water and its foam).
    float cut_y = -1e9f;
    bool cut_hide = false;
    uint32_t cut_tint = 0, cut_line = 0xCFEFF8;
    int cut_k = 0;
    int outline = 14;  // how dark the silhouette line is (0..32; 0 none)
};

// Draws the model (its parts in order, the frame's parts with them). mask: a
// W x H scratch for the silhouette (the game's; nullptr: no outline).
// special(ctx, id, fb, cam) draws the game's own parts where they come up.
void draw_model(uint16_t *fb, const Camera &cam, const Light &light, const Model &m, const Xf &xf, const ModelFrame &frame, const ModelShader &shader,
                const ModelDrawOpts &opts, void (*special)(void *, int, uint16_t *, const Camera &), void *ctx, uint16_t *mask);
// With a clock: time draw_model spent ordering, painting and outlining (added up).
extern int64_t model_us[3];

}  // namespace games
