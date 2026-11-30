// SPDX-License-Identifier: Apache-2.0
// The games' shared 3D engine (games_3d.h).
#include "games_3d.h"

namespace games {

void Camera::look_at(V3 eye, V3 target, float roll)
{
    pos = eye;
    fwd = norm(target - eye);
    V3 r = cross({0, 1, 0}, fwd);
    if (length(r) < 1e-4f) {
        r = {1, 0, 0};  // looking straight up or down
    }
    r = norm(r);
    const V3 u = cross(fwd, r);
    const float c = cosf(roll), s = sinf(roll);
    right = r * c + u * s;
    up = u * c - r * s;
}

bool Camera::screen(V3 world, P2 *out, float *depth) const
{
    const V3 c = to_cam(world);
    if (c.z < near) {
        return false;
    }
    *out = project(c);
    if (depth) {
        *depth = c.z;
    }
    return true;
}

int Camera::clip(const V3 *v, int n, P2 *out) const
{
    int m = 0;
    for (int i = 0; i < n; ++i) {  // at most 16 corners out (a 16-gon whole)
        const V3 &a = v[i], &b = v[(i + 1) % n];
        const bool ia = a.z >= near, ib = b.z >= near;
        if (ia) {
            if (m >= 16) {
                break;
            }
            out[m++] = project(a);
        }
        if (ia != ib) {
            if (m >= 16) {
                break;
            }
            const float t = (near - a.z) / (b.z - a.z);
            out[m++] = project({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, near});
        }
    }
    return m;
}

void Camera::poly(uint16_t *fb, const V3 *v, int n, uint16_t color) const
{
    P2 out[16];
    fill_poly(fb, out, clip(v, n, out), color, transposed);
}

void Camera::tint_world(uint16_t *fb, const V3 *world, int n, uint16_t color, int k) const
{
    V3 c[16];
    n = std::min(n, 16);
    for (int i = 0; i < n; ++i) {
        c[i] = to_cam(world[i]);
    }
    P2 out[16];
    tint_poly(fb, out, clip(c, n, out), color, k, transposed);
}

void Camera::poly_world(uint16_t *fb, const V3 *world, int n, uint16_t color) const
{
    V3 c[16];
    n = std::min(n, 16);
    for (int i = 0; i < n; ++i) {
        c[i] = to_cam(world[i]);
    }
    poly(fb, c, n, color);
}

void Camera::poly_world_mask(uint16_t *fb, uint16_t *mask, const V3 *world, int n, uint16_t color) const
{
    V3 c[16];
    n = std::min(n, 16);
    for (int i = 0; i < n; ++i) {
        c[i] = to_cam(world[i]);
    }
    P2 out[16];
    fill_poly_mask(fb, mask, out, clip(c, n, out), color, transposed);
}

void Camera::edge(uint16_t *fb, V3 a, V3 b, uint16_t color) const
{
    if (a.z < near && b.z < near) {
        return;
    }
    if (a.z < near) {
        const float t = (near - a.z) / (b.z - a.z);
        a = {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, near};
    } else if (b.z < near) {
        const float t = (near - b.z) / (a.z - b.z);
        b = {b.x + (a.x - b.x) * t, b.y + (a.y - b.y) * t, near};
    }
    const P2 p = project(a), q = project(b);
    line(fb, p.x, p.y, q.x, q.y, color, transposed);
}

void Camera::glow_at(uint16_t *fb, V3 world, float radius, uint16_t color, float core, float max_px) const
{
    P2 p;
    float z;
    if (!screen(world, &p, &z)) {
        return;
    }
    glow(fb, p.x, p.y, std::min(max_px, focal * radius / z), color, core, transposed);
}

V3 pose_point(const Pose &pose, V3 m)
{
    const float cr = cosf(pose.roll), sr = sinf(pose.roll);
    m = {m.x * cr - m.y * sr, m.x * sr + m.y * cr, m.z};
    const float cp = cosf(pose.pitch), sp = sinf(pose.pitch);
    m = {m.x, m.y * cp + m.z * sp, -m.y * sp + m.z * cp};
    const float cy = cosf(pose.yaw), sy = sinf(pose.yaw);
    m = {m.x * cy + m.z * sy, m.y, -m.x * sy + m.z * cy};
    return pose.pos + m * pose.scale;
}

void draw_mesh(uint16_t *fb, const Camera &cam, const Mesh &mesh, const Pose &pose, const MeshStyle &style)
{
    V3 c[32];
    const int nv = std::min(mesh.nverts, 32);
    V3 middle{0, 0, 0};
    for (int i = 0; i < nv; ++i) {
        c[i] = cam.to_cam(pose_point(pose, mesh.verts[i]));
        middle = middle + c[i] * (1.0f / float(nv));
    }
    struct Face {
        float z;
        int i;
    } order[48];
    const int nt = std::min(mesh.ntris, 48);
    for (int i = 0; i < nt; ++i) {
        order[i] = {c[mesh.tris[i][0]].z + c[mesh.tris[i][1]].z + c[mesh.tris[i][2]].z, i};
    }
    std::sort(order, order + nt, [](const Face & a, const Face & b) {
        return a.z > b.z;
    });
    const V3 light = norm(style.light);
    for (int k = 0; k < nt; ++k) {
        const int f = order[k].i;
        const V3 &a = c[mesh.tris[f][0]], &b = c[mesh.tris[f][1]], &d = c[mesh.tris[f][2]];
        if (a.z < cam.near || b.z < cam.near || d.z < cam.near) {
            continue;
        }
        // the outward normal (away from the mesh's middle); faces turned away are skipped
        V3 n = norm(cross(b - a, d - a));
        const V3 g = (a + b + d) * (1.0f / 3);
        if (dot(n, g - middle) < 0) {
            n = n * -1;
        }
        if (dot(n, g) >= 0 && !style.two_sided) {
            continue;
        }
        const float lit = style.ambient + (1 - style.ambient) * fabsf(dot(n, light));
        const V3 t[3] = {a, b, d};
        cam.poly(fb, t, 3, shade(mesh.colors[f], lit));
        if (style.outline) {
            const uint16_t trim = f < style.split ? style.trim : style.trim2;
            cam.edge(fb, a, b, trim);
            cam.edge(fb, b, d, trim);
            cam.edge(fb, d, a, trim);
        }
    }
}

void draw_faces(uint16_t *fb, const Camera &cam, const FaceMesh &mesh, const Pose &pose, const FaceStyle &style)
{
    V3 c[32];
    const int nv = std::min(mesh.nverts, 32);
    V3 middle{0, 0, 0};
    for (int i = 0; i < nv; ++i) {
        c[i] = cam.to_cam(pose_point(pose, mesh.verts[i]));
        middle = middle + c[i] * (1.0f / float(nv));
    }
    struct Face {
        float z;
        int i;
    } order[32];
    const int nf = std::min(mesh.nfaces, 32);
    for (int i = 0; i < nf; ++i) {
        const uint8_t *f = mesh.faces[i];
        order[i] = {c[f[0]].z + c[f[1]].z + c[f[2]].z + c[f[3]].z, i};
    }
    std::sort(order, order + nf, [](const Face & a, const Face & b) {
        return a.z > b.z;
    });
    const V3 light = norm(style.light);
    const uint16_t flat = hex(style.fill);
    for (int k = 0; k < nf; ++k) {
        const uint8_t *f = mesh.faces[order[k].i];
        const int n = f[3] == f[2] ? 3 : 4;
        V3 v[4];
        bool any = false;
        for (int i = 0; i < n; ++i) {
            v[i] = c[f[i]];
            any = any || v[i].z >= cam.near;
        }
        if (!any) {
            continue;
        }
        V3 nrm = norm(cross(v[1] - v[0], v[2] - v[0]));
        V3 g = v[0] + v[1] + v[2];
        if (n == 4) {
            g = g + v[3];
        }
        g = g * (1.0f / float(n));
        if (dot(nrm, g - middle) < 0) {
            nrm = nrm * -1;
        }
        if (dot(nrm, g) >= 0) {
            continue;  // turned away
        }
        const uint16_t color = style.ambient >= 1 ? flat : shade(style.fill, style.ambient + (1 - style.ambient) * fabsf(dot(nrm, light)));
        cam.poly(fb, v, n, color);
        if (style.edges) {
            for (int i = 0; i < n; ++i) {
                cam.edge(fb, v[i], v[(i + 1) % n], style.edge);
            }
        }
    }
}

void draw_box(uint16_t *fb, const Camera &cam, V3 lo, V3 hi, uint32_t color, float ambient, uint32_t fog, float f, V3 light)
{
    light = norm(light);
    const auto face = [&](V3 a, V3 b, V3 c, V3 d, V3 n) {
        const V3 nc{dot(n, cam.right), dot(n, cam.up), dot(n, cam.fwd)};
        const V3 w[4] = {a, b, c, d};
        cam.poly_world(fb, w, 4, shade(color, ambient + (1 - ambient) * fabsf(dot(nc, light)), fog, f));
    };
    const V3 &p = cam.pos;
    if (p.z < lo.z) {
        face({lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {hi.x, hi.y, lo.z}, {lo.x, hi.y, lo.z}, {0, 0, -1});
    } else if (p.z > hi.z) {
        face({lo.x, lo.y, hi.z}, {hi.x, lo.y, hi.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z}, {0, 0, 1});
    }
    if (p.x < lo.x) {
        face({lo.x, lo.y, lo.z}, {lo.x, lo.y, hi.z}, {lo.x, hi.y, hi.z}, {lo.x, hi.y, lo.z}, {-1, 0, 0});
    } else if (p.x > hi.x) {
        face({hi.x, lo.y, lo.z}, {hi.x, lo.y, hi.z}, {hi.x, hi.y, hi.z}, {hi.x, hi.y, lo.z}, {1, 0, 0});
    }
    if (p.y > hi.y) {
        face({lo.x, hi.y, lo.z}, {hi.x, hi.y, lo.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z}, {0, 1, 0});
    } else if (p.y < lo.y) {
        face({lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {hi.x, lo.y, hi.z}, {lo.x, lo.y, hi.z}, {0, -1, 0});
    }
}

void Particles::burst(V3 at, int count, float speed, uint16_t color, float life, float size, Rng &rng, V3 drift)
{
    for (int i = 0; i < count; ++i) {
        // a random direction, roughly even over the sphere
        const float z = rng.range(-1, 1), a = rng.range(0, TAU), r = sqrtf(std::max(0.0f, 1 - z * z));
        const V3 dir{r * cosf(a), z, r * sinf(a)};
        P part{at, dir * (speed * rng.range(0.4f, 1.0f)) + drift, 0, life * rng.range(0.6f, 1.0f), size, color};
        if (n_ < MAX) {
            p_[n_++] = part;
        } else {
            p_[rng.below(MAX)] = part;  // full: an old one makes way
        }
    }
}

void Particles::step(float dt, V3 gravity)
{
    int k = 0;
    for (int i = 0; i < n_; ++i) {
        P &q = p_[i];
        q.life += dt;
        if (q.life >= q.total) {
            continue;
        }
        q.v = q.v + gravity * dt;
        q.p = q.p + q.v * dt;
        p_[k++] = q;
    }
    n_ = k;
}

void Particles::draw(uint16_t *fb, const Camera &cam) const
{
    for (int i = 0; i < n_; ++i) {
        const P &q = p_[i];
        const float left = 1 - q.life / q.total;
        cam.glow_at(fb, q.p, q.size, scale565(q.color, int(left * 32)), 0.4f, 6);
    }
}

}  // namespace games
