// SPDX-License-Identifier: Apache-2.0
// Models for the games' 3D scenes (games_model.h).
#include "games_model.h"

namespace games {

namespace {
V3 newell(const V3 *v, int n)
{
    V3 r{0, 0, 0};
    for (int i = 0; i < n; ++i) {
        const V3 &a = v[i], &b = v[(i + 1) % n];
        r.x += (a.y - b.y) * (a.z + b.z);
        r.y += (a.z - b.z) * (a.x + b.x);
        r.z += (a.x - b.x) * (a.y + b.y);
    }
    return norm(r);
}
float comp(V3 v, int k)
{
    return k == 0 ? v.x : k == 1 ? v.y : v.z;
}
}  // namespace

// ---- building ----------------------------------------------------------------------------------
int Model::begin_part()
{
    parts.push_back({{0, 0, 0}, {0, 0, 0}, int(faces.size()), 0, -1});
    return int(parts.size()) - 1;
}

void Model::end_part(int part, V3 lo, V3 hi)
{
    MPart &p = parts[size_t(part)];
    p.lo = lo, p.hi = hi;
    p.face_count = int(faces.size()) - p.face_first;
}

int Model::add_face(const V3 *pts, int n, V3 inside, uint32_t color, float gloss)
{
    MFace f;
    f.first = int(verts.size());
    f.count = n;
    V3 c{0, 0, 0};
    for (int i = 0; i < n; ++i) {
        verts.push_back(pts[i]);
        c = c + pts[i];
    }
    c = c * (1.f / float(n));
    f.n = newell(pts, n);
    if (dot(f.n, c - inside) < 0) {
        f.n = f.n * -1;
    }
    f.dy = c.y;
    f.color = color;
    f.gloss = gloss;
    f.emissive = 0;
    f.decal_first = 0, f.decal_count = 0;
    faces.push_back(f);
    return int(faces.size()) - 1;
}

int Model::box(V3 lo, V3 hi, uint32_t color, float gloss, uint32_t top)
{
    const int part = begin_part();
    V3 c[8];
    for (int k = 0; k < 8; ++k) {
        c[k] = {(k & 1) ? hi.x : lo.x, (k & 2) ? hi.y : lo.y, (k & 4) ? hi.z : lo.z};
    }
    const V3 mid = (lo + hi) * 0.5f;
    static const int q[6][4] = {{0, 2, 6, 4}, {1, 3, 7, 5}, {0, 1, 5, 4}, {2, 3, 7, 6}, {0, 1, 3, 2}, {4, 5, 7, 6}};
    for (int f = 0; f < 6; ++f) {
        const V3 v[4] = {c[q[f][0]], c[q[f][1]], c[q[f][2]], c[q[f][3]]};
        add_face(v, 4, mid, (f == 3 && top) ? top : color, gloss);
    }
    end_part(part, lo, hi);
    return part;
}

int Model::loft_x(const P2 *zy, int n, float x0, float x1, uint32_t cap, const uint32_t *edges, int n_edges, float gloss)
{
    const int part = begin_part();
    V3 lo{x0, 1e9f, 1e9f}, hi{x1, -1e9f, -1e9f}, mid{(x0 + x1) / 2, 0, 0};
    V3 a[16] = {}, b[16] = {};
    n = std::min(n, 16);
    for (int i = 0; i < n; ++i) {
        lo.y = std::min(lo.y, zy[i].y), hi.y = std::max(hi.y, zy[i].y);
        lo.z = std::min(lo.z, zy[i].x), hi.z = std::max(hi.z, zy[i].x);
        mid.y += zy[i].y / float(n);
        mid.z += zy[i].x / float(n);
        a[i] = {x0, zy[i].y, zy[i].x};
        b[i] = {x1, zy[i].y, zy[i].x};
    }
    add_face(a, n, mid, cap, gloss);
    add_face(b, n, mid, cap, gloss);
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;
        const V3 q[4] = {a[i], b[i], b[j], a[j]};
        add_face(q, 4, mid, edges[std::min(i, n_edges - 1)], gloss);
    }
    end_part(part, lo, hi);
    return part;
}

int Model::loft(const V3 *A, const V3 *B, int n, uint32_t side, float gloss, uint32_t cap_a, uint32_t cap_b)
{
    const int part = begin_part();
    V3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f}, mid{0, 0, 0};
    for (int i = 0; i < n; ++i) {
        for (const V3 &q : {
                    A[i], B[i]
                }) {
            lo = {std::min(lo.x, q.x), std::min(lo.y, q.y), std::min(lo.z, q.z)};
            hi = {std::max(hi.x, q.x), std::max(hi.y, q.y), std::max(hi.z, q.z)};
            mid = mid + q * (1.f / float(2 * n));
        }
    }
    add_face(A, n, mid, cap_a, gloss);
    add_face(B, n, mid, cap_b, gloss);
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;
        const V3 q[4] = {A[i], A[j], B[j], B[i]};
        add_face(q, 4, mid, side, gloss);
    }
    end_part(part, lo, hi);
    return part;
}

int Model::hull(const V3 *p, int n, ColorOf color_of, void *ctx)
{
    const int part = begin_part();
    V3 ctr{0, 0, 0}, lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (int i = 0; i < n; ++i) {
        ctr = ctr + p[i] * (1.f / float(n));
        lo = {std::min(lo.x, p[i].x), std::min(lo.y, p[i].y), std::min(lo.z, p[i].z)};
        hi = {std::max(hi.x, p[i].x), std::max(hi.y, p[i].y), std::max(hi.z, p[i].z)};
    }
    std::vector<V3> planes;  // (normal) of faces found, with their offsets
    std::vector<float> offs;
    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            for (int k = j + 1; k < n; ++k) {
                V3 nn = cross(p[j] - p[i], p[k] - p[i]);
                if (length(nn) < 1e-6f) {
                    continue;
                }
                nn = norm(nn);
                if (dot(nn, p[i] - ctr) < 0) {
                    nn = nn * -1;
                }
                const float d = dot(nn, p[i]);
                bool ok = true;
                for (int m = 0; m < n && ok; ++m) {
                    ok = dot(nn, p[m]) <= d + 1e-4f;
                }
                bool dup = false;
                for (size_t f = 0; ok && !dup && f < planes.size(); ++f) {
                    dup = dot(planes[f], nn) > 0.9999f && fabsf(offs[f] - d) < 1e-4f;
                }
                if (!ok || dup) {
                    continue;
                }
                planes.push_back(nn);
                offs.push_back(d);
                std::vector<int> on;
                V3 c{0, 0, 0};
                for (int m = 0; m < n; ++m) {
                    if (fabsf(dot(nn, p[m]) - d) < 1e-4f) {
                        on.push_back(m);
                        c = c + p[m];
                    }
                }
                c = c * (1.f / float(on.size()));
                const V3 u = norm(p[on[0]] - c), v = cross(nn, u);
                std::sort(on.begin(), on.end(), [&](int a, int b) {
                    const V3 da = p[a] - c, db = p[b] - c;
                    return atan2f(dot(da, v), dot(da, u)) < atan2f(dot(db, v), dot(db, u));
                });
                V3 poly[16];
                const int m = std::min(int(on.size()), 16);
                for (int q = 0; q < m; ++q) {
                    poly[q] = p[on[size_t(q)]];
                }
                float gloss = 0;
                const uint32_t col = color_of(ctx, nn, &gloss);
                add_face(poly, m, ctr, col, gloss);
                faces.back().n = nn;  // exact, not from the outline
            }
        }
    }
    end_part(part, lo, hi);
    return part;
}

int Model::begin_poly_part()
{
    return begin_part();
}

void Model::end_poly_part(int part)
{
    V3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (size_t f = size_t(parts[size_t(part)].face_first); f < faces.size(); ++f) {
        for (int i = faces[f].first; i < faces[f].first + faces[f].count; ++i) {
            const V3 &q = verts[size_t(i)];
            lo = {std::min(lo.x, q.x), std::min(lo.y, q.y), std::min(lo.z, q.z)};
            hi = {std::max(hi.x, q.x), std::max(hi.y, q.y), std::max(hi.z, q.z)};
        }
    }
    end_part(part, lo, hi);
}

int Model::poly(const V3 *pts, int n, V3 inside, uint32_t color, float gloss, float dy)
{
    const int f = add_face(pts, n, inside, color, gloss);
    faces[size_t(f)].dy = dy;
    return f;
}

int Model::special(V3 lo, V3 hi, int id)
{
    const int part = begin_part();
    end_part(part, lo, hi);
    parts[size_t(part)].special = id;
    return part;
}

int Model::face_by_normal(int part, V3 n) const
{
    const MPart &p = parts[size_t(part)];
    int best = p.face_first;
    float bd = -2;
    for (int f = p.face_first; f < p.face_first + p.face_count; ++f) {
        const float d = dot(faces[size_t(f)].n, n);
        if (d > bd) {
            bd = d, best = f;
        }
    }
    return best;
}

void Model::decal(int face, const V3 *pts, int n, uint32_t color, float gloss, float emissive)
{
    MFace &f = faces[size_t(face)];
    MDecal d{int(verts.size()), n, color, gloss, emissive};
    for (int i = 0; i < n; ++i) {
        verts.push_back(pts[i] + f.n * 0.008f);
    }
    // a face's decals are contiguous: move this one after the face's others
    if (f.decal_count == 0) {
        f.decal_first = int(decals.size());
        decals.push_back(d);
    } else {
        decals.insert(decals.begin() + f.decal_first + f.decal_count, d);
        for (MFace &g : faces) {  // faces whose decals come after shift on
            if (&g != &f && g.decal_count && g.decal_first >= f.decal_first + f.decal_count) {
                ++g.decal_first;
            }
        }
    }
    ++f.decal_count;
}

// ---- a wheel -----------------------------------------------------------------------------------
namespace {
// A turn as its cosine and sine; turns add by rotating (no trigonometry per corner).
struct Turn {
    float c, s;
};
Turn turn_of(float a)
{
    return {cosf(a), sinf(a)};
}
Turn operator*(Turn a, Turn b)
{
    return {a.c * b.c - a.s * b.s, a.s * b.c + a.c * b.s};
}
}  // namespace

void add_wheel(ModelSink &out, const WheelStyle &st, V3 centre, V3 axle, V3 fwd, V3 up, float spin, float radius, float width, float dy, bool dress_inside)
{
    const int N = std::clamp(st.segments & ~1, 6, 24);
    const float rg = st.lugs ? radius * 0.93f : radius;  // the grooves
    const Turn sp = turn_of(spin);
    Turn t[25];
    {
        const Turn step = turn_of(TAU / float(N));
        t[0] = sp;
        for (int k = 1; k <= N; ++k) {
            t[k] = t[k - 1] * step;
        }
    }
    auto rimp = [&](float r, int k, float side) {
        return centre + axle * (width / 2 * side) + (up * t[k].c + fwd * t[k].s) * r;
    };
    // back to front: the grooves, the lugs' ends, their tops, then the sides
    for (int k = 0; k < N; ++k) {
        if (st.lugs && (k & 1) == 0) {
            continue;
        }
        const V3 q[4] = {rimp(rg, k, -1), rimp(rg, k, 1), rimp(rg, k + 1, 1), rimp(rg, k + 1, -1)};
        out.poly(q, 4, centre, st.lugs ? st.groove : st.tread, 0.05f, dy);
    }
    if (st.lugs) {
        for (int k = 0; k < N; k += 2) {
            for (int e = 0; e < 2; ++e) {
                const int kk = k + e;
                const V3 tan = (up * -t[kk].s + fwd * t[kk].c) * (e == 0 ? -1.f : 1.f);  // along the tread, out of the lug's end
                const V3 q[4] = {rimp(rg, kk, -1), rimp(rg, kk, 1), rimp(radius, kk, 1), rimp(radius, kk, -1)};
                out.poly(q, 4, rimp(rg, kk, 0) - tan, st.groove, 0.05f, dy);
            }
        }
        for (int k = 0; k < N; k += 2) {
            const V3 q[4] = {rimp(radius, k, -1), rimp(radius, k, 1), rimp(radius, k + 1, 1), rimp(radius, k + 1, -1)};
            out.poly(q, 4, centre, st.tread, 0.05f, dy);
        }
        for (int k = 0; k < N; k += 2) {
            for (int sd = -1; sd <= 1; sd += 2) {
                const V3 q[4] = {rimp(rg, k, float(sd)), rimp(radius, k, float(sd)), rimp(radius, k + 1, float(sd)), rimp(rg, k + 1, float(sd))};
                out.poly(q, 4, centre, st.tyre, 0.05f, dy);
            }
        }
    }
    auto dress = [&](int face, V3 rc, float dir) {
        auto at = [&](float r, Turn a) {
            return rc + up * (r * radius * a.c) + fwd * (dir * r * radius * a.s);
        };
        // n points round a ring of radius r, from the wheel's turn plus an offset
        auto ring = [&](float r, int n, Turn from, V3 * pts) {
            const Turn step = turn_of(TAU / float(n));
            Turn a = from;
            for (int k = 0; k < n; ++k, a = a * step) {
                pts[k] = at(r, a);
            }
        };
        V3 pts[16];
        ring(0.86f, 14, sp, pts);  // the sidewall inside the shoulder
        out.poly_decal(face, pts, 14, st.tyre, 0.08f);
        if (st.letters_on) {
            static const Turn L0 = turn_of(-0.3f), L1 = turn_of(0.3f);
            const Turn step = turn_of(TAU / 3);
            Turn a = sp;
            for (int k = 0; k < 3; ++k, a = a * step) {  // raised letters
                const V3 q[4] = {at(0.72f, a * L0), at(0.72f, a * L1), at(0.8f, a * L1), at(0.8f, a * L0)};
                out.poly_decal(face, q, 4, st.letters, 0.1f);
            }
        }
        ring(0.62f, 12, sp, pts);
        out.poly_decal(face, pts, 12, st.lip, 0.5f);
        ring(0.53f, 12, sp, pts);
        out.poly_decal(face, pts, 12, st.rim, 0.75f);
        static const Turn W0 = turn_of(-0.2f), W1 = turn_of(-0.28f), W2 = turn_of(0.28f), W3 = turn_of(0.2f);
        const Turn step6 = turn_of(TAU / 6);
        Turn a = sp;
        for (int k = 0; k < 6; ++k, a = a * step6) {  // the rim's windows
            const V3 q[4] = {at(0.2f, a * W0), at(0.44f, a * W1), at(0.44f, a * W2), at(0.2f, a * W3)};
            out.poly_decal(face, q, 4, st.windows);
        }
        ring(0.15f, 6, sp, pts);
        out.poly_decal(face, pts, 6, st.cap, 0.4f);
    };
    V3 side[24];
    for (int k = 0; k < N; ++k) {
        side[k] = rimp(rg, k, 1);
    }
    const int outer = out.poly(side, N, centre, st.shoulder, 0.1f, dy);
    dress(outer, centre + axle * (width / 2), 1);
    for (int k = 0; k < N; ++k) {
        side[k] = rimp(rg, N - 1 - k, -1);
    }
    const int inner = out.poly(side, N, centre, st.tyre, 0.05f, dy);
    if (dress_inside) {
        dress(inner, centre - axle * (width / 2), -1);
    }
}

// ---- the frame's parts ---------------------------------------------------------------------------
void ModelFrame::clear()
{
    nv_ = nf_ = nd_ = ne_ = np_ = 0;
}

void ModelFrame::begin_part()
{
    part_face0_ = nf_;
}

int ModelFrame::add_face(const V3 *w, int n, V3 inside, uint32_t color, float gloss, float dy)
{
    if (nf_ >= MAX_FACES || nv_ + n > MAX_VERTS) {
        return -1;
    }
    F f;
    f.first = nv_;
    f.count = n;
    V3 c{0, 0, 0};
    for (int i = 0; i < n; ++i) {
        v_[nv_++] = w[i];
        c = c + w[i];
    }
    c = c * (1.f / float(n));
    f.n = newell(w, n);
    if (dot(f.n, c - inside) < 0) {
        f.n = f.n * -1;
    }
    f.dy = dy;
    f.color = color;
    f.gloss = gloss;
    f.decal_first = nd_, f.decal_count = 0;
    f_[nf_] = f;
    return nf_++;
}

void ModelFrame::add_decal(int face, const V3 *w, int n, uint32_t color, float gloss, float emissive)
{
    if (face < 0 || nd_ >= MAX_DECALS || nv_ + n > MAX_VERTS) {
        return;
    }
    F &f = f_[face];
    if (f.decal_count && f.decal_first + f.decal_count != nd_) {
        return;  // a face's decals go in one run
    }
    if (!f.decal_count) {
        f.decal_first = nd_;
    }
    d_[nd_++] = {nv_, n, color, gloss, emissive, face};
    for (int i = 0; i < n; ++i) {
        v_[nv_++] = w[i] + f.n * 0.008f;
    }
    ++f.decal_count;
}

void ModelFrame::end_part(const Xf &xf)
{
    if (np_ >= MAX_PARTS || nf_ == part_face0_) {
        return;
    }
    P p{part_face0_, nf_ - part_face0_, {1e9f, 1e9f, 1e9f}, {-1e9f, -1e9f, -1e9f}};
    for (int f = p.face_first; f < nf_; ++f) {
        for (int i = f_[f].first; i < f_[f].first + f_[f].count; ++i) {
            const V3 d = xf.local(v_[i]);
            p.lo = {std::min(p.lo.x, d.x), std::min(p.lo.y, d.y), std::min(p.lo.z, d.z)};
            p.hi = {std::max(p.hi.x, d.x), std::max(p.hi.y, d.y), std::max(p.hi.z, d.z)};
        }
    }
    p_[np_++] = p;
}

void ModelFrame::extra(int model_face, const V3 *pts, int n, uint32_t color, float gloss, float emissive)
{
    if (ne_ >= MAX_DECALS || nv_ + n > MAX_VERTS) {
        return;
    }
    extra_[ne_++] = {nv_, n, color, gloss, emissive, model_face};
    for (int i = 0; i < n; ++i) {
        v_[nv_++] = pts[i];  // model space: offset when drawn
    }
}

// ---- drawing -----------------------------------------------------------------------------------
namespace {
constexpr int MAXP = ModelFrame::MAX_ORDER;
using Order = ModelFrame::Order;

int order_parts(Order &o, int n, V3 eye)
{
    for (int i = 0; i < n; ++i) {
        o.firm[i] = o.soft[i] = 0;
        o.done[i] = false;
        for (int j = 0; j < n; ++j) {
            o.rule[i][j] = 0;
        }
    }
    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            int i_first = 0, j_first = 0, axis = 0;
            float best = 1e9f;
            for (int k = 0; k < 3; ++k) {
                const float alo = comp(o.lo[i], k), ahi = comp(o.hi[i], k), blo = comp(o.lo[j], k), bhi = comp(o.hi[j], k);
                const float ov = std::min(ahi, bhi) - std::max(alo, blo);
                const float mid = (std::max(alo, blo) + std::min(ahi, bhi)) / 2;
                const bool a_low = alo + ahi < blo + bhi, eye_low = comp(eye, k) < mid;
                if (ov <= 0.002f) {
                    ++(a_low == eye_low ? j_first : i_first);
                }
                const float size = std::min(ahi - alo, bhi - blo);
                if (ov / std::max(size, 1e-3f) < best) {
                    best = ov / std::max(size, 1e-3f), axis = k;
                }
            }
            int first, last, kind;
            if (i_first + j_first > 0) {
                if (i_first && j_first) {
                    continue;  // neither can hide the other
                }
                first = j_first ? j : i, last = j_first ? i : j, kind = 1;
            } else {
                const float alo = comp(o.lo[i], axis), ahi = comp(o.hi[i], axis), blo = comp(o.lo[j], axis), bhi = comp(o.hi[j], axis);
                const float mid = (std::max(alo, blo) + std::min(ahi, bhi)) / 2;
                const bool a_low = alo + ahi < blo + bhi, eye_low = comp(eye, axis) < mid;
                first = a_low == eye_low ? j : i, last = a_low == eye_low ? i : j, kind = 2;
            }
            o.rule[first][last] = uint8_t(kind);
            ++(kind == 1 ? o.firm : o.soft)[last];
        }
    }
    for (int step = 0; step < n; ++step) {
        int pick = -1, pick_soft = -1;
        for (int i = 0; i < n; ++i) {
            if (o.done[i] || o.firm[i] > 0) {
                continue;
            }
            if (o.soft[i] == 0 && (pick_soft < 0 || o.depth[i] > o.depth[pick_soft])) {
                pick_soft = i;
            }
            if (pick < 0 || o.depth[i] > o.depth[pick]) {
                pick = i;
            }
        }
        if (pick_soft >= 0) {
            pick = pick_soft;
        }
        if (pick < 0) {  // firm rules in a loop: the farthest left
            for (int i = 0; i < n; ++i) {
                if (!o.done[i] && (pick < 0 || o.depth[i] > o.depth[pick])) {
                    pick = i;
                }
            }
        }
        o.done[pick] = true;
        o.out[step] = pick;
        for (int k = 0; k < n; ++k) {
            if (o.rule[pick][k]) {
                --(o.rule[pick][k] == 1 ? o.firm : o.soft)[k];
            }
        }
    }
    return n;
}

int clip_y(const V3 *in, int n, V3 *out, float y, bool above)
{
    int m = 0;
    for (int i = 0; i < n && m < 30; ++i) {
        const V3 &a = in[i], &b = in[(i + 1) % n];
        const bool ia = above ? a.y >= y : a.y < y, ib = above ? b.y >= y : b.y < y;
        if (ia) {
            out[m++] = a;
        }
        if (ia != ib) {
            out[m++] = a + (b - a) * ((y - a.y) / (b.y - a.y));
        }
    }
    return m;
}

// A polygon, cut where the options say.
// mask: also set the face's pixels there (the outline's mask), or null.
void poly_cut(uint16_t *fb, const Camera &cam, const Light &light, const V3 *v, int n, uint16_t dry, const ModelDrawOpts &o, uint16_t *mask)
{
    float lo = 1e9f;
    for (int i = 0; i < n; ++i) {
        lo = std::min(lo, v[i].y);
    }
    if (lo >= o.cut_y) {
        if (mask) {
            cam.poly_world_mask(fb, mask, v, n, dry);
        } else {
            cam.poly_world(fb, v, n, dry);
        }
        return;
    }
    if (mask) {
        cam.poly_world(mask, v, n, 0xFFFF);
    }
    V3 part[32];
    int m = clip_y(v, n, part, o.cut_y, true);
    if (m >= 3) {
        cam.poly_world(fb, part, std::min(m, 16), dry);
    }
    m = clip_y(v, n, part, o.cut_y, false);
    if (m < 3) {
        return;
    }
    if (o.cut_hide) {  // buried: nothing under the surface, a white lip and its blue shadow above
        const uint16_t white = to565(light.lit(0xF6F9FC, {0, 1, 0}, v[0], cam.pos)), shadow = to565(light.lit(0x9AAAC0, {0, 1, 0}, v[0], cam.pos));
        for (int i = 0; i < m; ++i) {
            const V3 &a = part[i], &b = part[(i + 1) % m];
            if (fabsf(a.y - o.cut_y) < 1e-3f && fabsf(b.y - o.cut_y) < 1e-3f) {
                const float jag = 0.02f + 0.03f * hash2(int(a.x * 50), int(a.z * 50), 3);
                cam.edge_world(fb, a + V3{0, jag + 0.035f, 0}, b + V3{0, jag + 0.035f, 0}, shadow);
                cam.edge_world(fb, a, b, white);
                cam.edge_world(fb, a + V3{0, jag, 0}, b + V3{0, jag, 0}, white);
            }
        }
        return;
    }
    cam.poly_world(fb, part, std::min(m, 16), mix565(dry, to565(light.lit(o.cut_tint, {0, 1, 0}, v[0], cam.pos)), o.cut_k));
    const uint16_t foam = to565(light.lit(o.cut_line, {0, 1, 0}, v[0], cam.pos));
    for (int i = 0; i < m; ++i) {
        const V3 &a = part[i], &b = part[(i + 1) % m];
        if (fabsf(a.y - o.cut_y) < 1e-3f && fabsf(b.y - o.cut_y) < 1e-3f) {
            cam.edge_world(fb, a, b, foam);
            cam.edge_world(fb, a + V3{0, 0.03f, 0}, b + V3{0, 0.03f, 0}, foam);
        }
    }
}
}  // namespace

int64_t model_us[3] = {};

void draw_model(uint16_t *fb, const Camera &cam, const Light &light, const Model &m, const Xf &xf, const ModelFrame &fr, const ModelShader &shader,
                const ModelDrawOpts &opts, void (*special)(void *, int, uint16_t *, const Camera &), void *ctx, uint16_t *mask)
{
    int64_t tm = clock_us ? clock_us() : 0;
    auto lap = [&](int k) {
        if (clock_us) {
            const int64_t t = clock_us();
            model_us[k] += t - tm;
            tm = t;
        }
    };
    Order &order = fr.order;
    const int ns = std::min(int(m.parts.size()), MAXP - ModelFrame::MAX_PARTS), n = ns + fr.np_;
    for (int i = 0; i < n; ++i) {
        const V3 lo = i < ns ? m.parts[size_t(i)].lo : fr.p_[i - ns].lo, hi = i < ns ? m.parts[size_t(i)].hi : fr.p_[i - ns].hi;
        order.lo[i] = lo, order.hi[i] = hi;
        order.depth[i] = length(xf.at((lo + hi) * 0.5f) - cam.pos);
    }
    {
        const V3 eye = xf.local(cam.pos), d = eye - order.eye;
        if (n != order.n || dot(d, d) > 0.15f * 0.15f) {  // the eye moved on (or the parts changed): order again
            order_parts(order, n, eye);
            order.eye = eye, order.n = n;
        }
    }
    lap(0);

    // the silhouette's box on the screen, its mask cleared
    int bx0 = W, by0 = H, bx1 = -1, by1 = -1;
    if (mask && opts.outline > 0) {
        for (int i = 0; i < n; ++i) {
            for (int k = 0; k < 8; ++k) {
                const V3 c{(k & 1) ? order.hi[i].x : order.lo[i].x, (k & 2) ? order.hi[i].y : order.lo[i].y, (k & 4) ? order.hi[i].z : order.lo[i].z};
                P2 s;
                if (cam.screen(xf.at(c), &s)) {
                    bx0 = std::min(bx0, int(s.x) - 2), by0 = std::min(by0, int(s.y) - 2);
                    bx1 = std::max(bx1, int(s.x) + 2), by1 = std::max(by1, int(s.y) + 2);
                }
            }
        }
        bx0 = std::max(0, bx0), by0 = std::max(0, by0), bx1 = std::min(W - 1, bx1), by1 = std::min(H - 1, by1);
        for (int y = by0; y <= by1; ++y) {
            std::fill_n(mask + y * W + bx0, std::max(0, bx1 - bx0 + 1), uint16_t(0));
        }
    }
    const uint16_t haze = to565(c3(light.haze));
    const int fog = int(light.fog(length(xf.o - cam.pos)) * 32 + 0.5f);  // a model is small: fogged as one
    V3 wv[16];
    auto paint = [&](const V3 * v, int cnt, V3 nw, V3 c, float dy, uint32_t color, float gloss, float emissive, bool decal, uint16_t *in_mask = nullptr) {
        ShadeIn in{nw, c, dy, dot(nw, xf.y), color, gloss, emissive, decal};
        const uint16_t col = to565(shader.shade(in, cam));
        poly_cut(fb, cam, light, v, cnt, fog > 0 ? mix565(col, haze, fog) : col, opts, in_mask);
    };
    for (int oi = 0; oi < n; ++oi) {
        const int pi = order.out[oi];
        if (pi < ns) {
            const MPart &p = m.parts[size_t(pi)];
            const V3 ext = p.hi - p.lo;  // small parts (feet, hooks) don't shape the outline
            const bool outlined = ext.x + ext.y + ext.z > 0.5f;
            if (p.special >= 0) {
                if (special) {
                    special(ctx, p.special, fb, cam);
                }
                continue;
            }
            for (int fi = p.face_first; fi < p.face_first + p.face_count; ++fi) {
                const MFace &f = m.faces[size_t(fi)];
                const V3 nw = xf.dir(f.n);
                const int cnt = std::min(f.count, 16);
                V3 c{0, 0, 0};
                for (int k = 0; k < cnt; ++k) {
                    wv[k] = xf.at(m.verts[size_t(f.first + k)]);
                    c = c + wv[k];
                }
                c = c * (1.f / float(cnt));
                if (dot(nw, cam.pos - c) <= 0) {
                    continue;
                }
                paint(wv, cnt, nw, c, f.dy, f.color, f.gloss, f.emissive, false, mask && opts.outline > 0 && outlined ? mask : nullptr);
                for (int di = f.decal_first; di < f.decal_first + f.decal_count; ++di) {
                    const MDecal &d = m.decals[size_t(di)];
                    const int dc = std::min(d.count, 16);
                    for (int k = 0; k < dc; ++k) {
                        wv[k] = xf.at(m.verts[size_t(d.first + k)]);
                    }
                    paint(wv, dc, nw, c, f.dy, d.color, d.gloss, d.emissive, true);
                }
                for (int ei = 0; ei < fr.ne_; ++ei) {  // this frame's decals on the face
                    const ModelFrame::D &d = fr.extra_[ei];
                    if (d.face != fi) {
                        continue;
                    }
                    const int dc = std::min(d.count, 16);
                    for (int k = 0; k < dc; ++k) {
                        wv[k] = xf.at(fr.v_[d.first + k] + f.n * 0.01f);
                    }
                    paint(wv, dc, nw, c, f.dy, d.color, d.gloss, d.emissive, true);
                }
            }
        } else {
            const ModelFrame::P &p = fr.p_[pi - ns];
            for (int fi = p.face_first; fi < p.face_first + p.face_count; ++fi) {
                const ModelFrame::F &f = fr.f_[fi];
                const V3 *v = fr.v_ + f.first;
                V3 c{0, 0, 0};
                for (int k = 0; k < f.count; ++k) {
                    c = c + v[k];
                }
                c = c * (1.f / float(f.count));
                if (dot(f.n, cam.pos - c) <= 0) {
                    continue;
                }
                paint(v, std::min(f.count, 16), f.n, c, f.dy, f.color, f.gloss, 0, false, mask && opts.outline > 0 ? mask : nullptr);
                for (int di = f.decal_first; di < f.decal_first + f.decal_count; ++di) {
                    const ModelFrame::D &d = fr.d_[di];
                    paint(fr.v_ + d.first, std::min(d.count, 16), f.n, c, f.dy, d.color, d.gloss, d.emissive, true);
                }
            }
        }
    }
    lap(1);
    // a dark line round the silhouette
    if (mask && opts.outline > 0 && bx1 > bx0) {
        const int k = int(float(opts.outline) * (1 - light.fog(length(xf.o - cam.pos))));
        for (int y = std::max(1, by0); y <= std::min(H - 2, by1); ++y) {
            for (int x = std::max(1, bx0); x <= std::min(W - 2, bx1); ++x) {
                const int i = y * W + x;
                if (!mask[i] && (mask[i - 1] | mask[i + 1] | mask[i - W] | mask[i + W])) {
                    fb[i] = mix565(fb[i], 0, k);
                }
            }
        }
    }
    lap(2);
}

}  // namespace games
