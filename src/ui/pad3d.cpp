#include "ui/pad3d.h"

#include <QPolygonF>
#include <QSemaphore>
#include <QThreadPool>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <thread>

namespace P3 {
M3 M3::operator*(const M3 &o) const {
    const V3 x{o.a.x, o.b.x, o.c.x}, y{o.a.y, o.b.y, o.c.y}, z{o.a.z, o.b.z, o.c.z};
    M3 r;
    r.a = {dot(a, x), dot(a, y), dot(a, z)};
    r.b = {dot(b, x), dot(b, y), dot(b, z)};
    r.c = {dot(c, x), dot(c, y), dot(c, z)};
    return r;
}
M3 M3::x(float t) { return {{1, 0, 0}, {0, std::cos(t), -std::sin(t)}, {0, std::sin(t), std::cos(t)}}; }
M3 M3::y(float t) { return {{std::cos(t), 0, std::sin(t)}, {0, 1, 0}, {-std::sin(t), 0, std::cos(t)}}; }
M3 M3::z(float t) { return {{std::cos(t), -std::sin(t), 0}, {std::sin(t), std::cos(t), 0}, {0, 0, 1}}; }

float roundBox(const V3 &p, const V3 &h, float r) {
    const V3 q{std::fabs(p.x) - h.x + r, std::fabs(p.y) - h.y + r, std::fabs(p.z) - h.z + r};
    const V3 o{std::fmax(q.x, 0.0f), std::fmax(q.y, 0.0f), std::fmax(q.z, 0.0f)};
    return length(o) + std::fmin(std::fmax(q.x, std::fmax(q.y, q.z)), 0.0f) - r;
}

float box2(float x, float y, float hx, float hy, float r) {
    const float qx = std::fabs(x) - hx + r, qy = std::fabs(y) - hy + r;
    const float ox = std::fmax(qx, 0.0f), oy = std::fmax(qy, 0.0f);
    return std::sqrt(ox * ox + oy * oy) + std::fmin(std::fmax(qx, qy), 0.0f) - r;
}

float capsule(const V3 &p, const V3 &a, const V3 &b, float ra, float rb) {
    const V3 pa = p - a, ba = b - a;
    const float h = clamp(dot(pa, ba) / dot(ba, ba), 0, 1);
    return length(pa - ba * h) - (ra * (1 - h) + rb * h);
}

float segment2(float x, float y, V2 a, V2 b) {
    const float px = x - a.x, py = y - a.y, bx = b.x - a.x, by = b.y - a.y;
    const float h = clamp((px * bx + py * by) / (bx * bx + by * by + 1e-9f), 0, 1);
    return std::sqrt((px - bx * h) * (px - bx * h) + (py - by * h) * (py - by * h));
}

V3 rgb(quint32 hex) {
    const auto f = [](quint32 v) { return std::pow(float(v) / 255, 2.2f); };
    return {f(hex >> 16 & 255), f(hex >> 8 & 255), f(hex & 255)};
}

// -------------------------------------------------------------------------------------------------- outline
static std::vector<V2> smooth(const std::vector<V2> &p) {  // a curve through the points (centripetal Catmull-Rom)
    std::vector<V2> out;
    const int n = int(p.size());
    for (int i = 0; i < n; ++i) {
        const V2 p0 = p[size_t((i + n - 1) % n)], p1 = p[size_t(i)], p2 = p[size_t((i + 1) % n)], p3 = p[size_t((i + 2) % n)];
        const auto step = [](V2 a, V2 b) { return std::fmax(0.01f, std::sqrt(std::hypot(b.x - a.x, b.y - a.y))); };
        const float t1 = step(p0, p1), t2 = t1 + step(p1, p2), t3 = t2 + step(p2, p3);
        const auto lerp = [](V2 a, V2 b, float ta, float tb, float t) {
            const float k = (t - ta) / (tb - ta);
            return V2{a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k};
        };
        for (int k = 0; k < 8; ++k) {
            const float t = t1 + (t2 - t1) * float(k) / 8;
            const V2 a1 = lerp(p0, p1, 0, t1, t), a2 = lerp(p1, p2, t1, t2, t), a3 = lerp(p2, p3, t2, t3, t);
            const V2 b1 = lerp(a1, a2, 0, t2, t), b2 = lerp(a2, a3, t1, t3, t);
            out.push_back(lerp(b1, b2, t1, t2, t));
        }
    }
    return out;
}

Outline Outline::mirrored(const std::vector<V2> &half) {
    std::vector<V2> all = half;
    for (int i = int(half.size()) - 1; i >= 0; --i)
        if (half[size_t(i)].x > 0.01f) all.push_back({-half[size_t(i)].x, half[size_t(i)].y});
    return closed(all);
}

Outline Outline::closed(const std::vector<V2> &pts) {
    Outline o;
    o.fill(smooth(pts));
    return o;
}

void Outline::fill(const std::vector<V2> &p) {
    lo = hi = p[0];
    for (const V2 &v : p) lo = {std::fmin(lo.x, v.x), std::fmin(lo.y, v.y)}, hi = {std::fmax(hi.x, v.x), std::fmax(hi.y, v.y)};
    m_w = int((hi.x - lo.x + 2 * Edge) / Step) + 2;
    m_h = int((hi.y - lo.y + 2 * Edge) / Step) + 2;
    m_d.resize(size_t(m_w) * size_t(m_h));
    std::vector<std::thread> ts;
    const int n = qBound(1, int(std::thread::hardware_concurrency()), 12);
    for (int t = 0; t < n; ++t)
        ts.emplace_back([&, t] {
            for (int j = t; j < m_h; j += n)
                for (int i = 0; i < m_w; ++i) {
                    const float x = lo.x - Edge + float(i) * Step, y = lo.y - Edge + float(j) * Step;
                    float d = 1e9f;
                    bool in = false;
                    for (size_t k = 0, l = p.size() - 1; k < p.size(); l = k++) {
                        const V2 a = p[l], b = p[k];
                        d = std::fmin(d, segment2(x, y, a, b));
                        if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x) in = !in;
                    }
                    m_d[size_t(j) * size_t(m_w) + size_t(i)] = in ? -d : d;
                }
        });
    for (auto &t : ts) t.join();
}

float Outline::at(float x, float y) const {
    const float fx = (x - lo.x + Edge) / Step, fy = (y - lo.y + Edge) / Step;
    const float cx = clamp(fx, 0, float(m_w) - 1.001f), cy = clamp(fy, 0, float(m_h) - 1.001f);
    const int i = int(cx), j = int(cy);
    const float u = cx - float(i), v = cy - float(j);
    const float *q = m_d.data() + size_t(j) * size_t(m_w) + size_t(i);
    const float d = (q[0] * (1 - u) + q[1] * u) * (1 - v) + (q[m_w] * (1 - u) + q[m_w + 1] * u) * v;
    return d + std::hypot(fx - cx, fy - cy) * Step;
}

// ------------------------------------------------------------------------------------------------- triangles
// Surface nets: one corner in every cell the surface goes through, drawn onto the surface afterwards.
std::shared_ptr<Mesh> mesh(const Field &f, const V3 &lo, const V3 &hi, float cell, const Field *shade, const V3 &at, const M3 &turn) {
    auto m = std::make_shared<Mesh>();
    const int nx = int((hi.x - lo.x) / cell) + 2, ny = int((hi.y - lo.y) / cell) + 2, nz = int((hi.z - lo.z) / cell) + 2;
    const size_t sx = size_t(nx), sxy = sx * size_t(ny);
    std::vector<float> d(sxy * size_t(nz));
    const auto pos = [&](int i, int j, int k) { return V3{lo.x + float(i) * cell, lo.y + float(j) * cell, lo.z + float(k) * cell}; };
    const int threads = qBound(1, int(std::thread::hardware_concurrency()), 16);
    constexpr int B = 6;  // far away from the surface a whole block is as far
    const auto spread = [&](int n, const std::function<void(int)> &work) {
        if (n < 4 || d.size() < 60000) {
            for (int i = 0; i < n; ++i) work(i);
            return;
        }
        std::vector<std::thread> ts;
        for (int t = 0; t < threads; ++t)
            ts.emplace_back([&, t] {
                for (int i = t; i < n; i += threads) work(i);
            });
        for (auto &t : ts) t.join();
    };
    spread((nz + B - 1) / B, [&](int bk) {
        for (int j0 = 0; j0 < ny; j0 += B)
            for (int i0 = 0; i0 < nx; i0 += B) {
                const int k0 = bk * B, i1 = qMin(i0 + B, nx), j1 = qMin(j0 + B, ny), k1 = qMin(k0 + B, nz);
                const V3 c = (pos(i0, j0, k0) + pos(i1 - 1, j1 - 1, k1 - 1)) * 0.5f;
                const float far = f(c), need = float(B) * cell * 0.5f * 1.75f * 1.8f + 1;
                for (int k = k0; k < k1; ++k)
                    for (int j = j0; j < j1; ++j)
                        for (int i = i0; i < i1; ++i) d[size_t(k) * sxy + size_t(j) * sx + size_t(i)] = std::fabs(far) > need ? far : f(pos(i, j, k));
            }
    });
    std::vector<int> index(d.size(), -1);
    const auto val = [&](int i, int j, int k) { return d[size_t(k) * sxy + size_t(j) * sx + size_t(i)]; };
    for (int k = 0; k + 1 < nz; ++k)
        for (int j = 0; j + 1 < ny; ++j)
            for (int i = 0; i + 1 < nx; ++i) {
                float c[8];
                int mask = 0;
                for (int q = 0; q < 8; ++q) {
                    c[q] = val(i + (q & 1), j + (q >> 1 & 1), k + (q >> 2));
                    if (c[q] < 0) mask |= 1 << q;
                }
                if (!mask || mask == 255) continue;
                V3 sum;
                int n = 0;
                for (int a = 0; a < 8; ++a)
                    for (const int bit : {1, 2, 4}) {
                        const int b = a | bit;
                        if (b == a || (c[a] < 0) == (c[b] < 0)) continue;
                        const float t = c[a] / (c[a] - c[b]);
                        const V3 pa{float(a & 1), float(a >> 1 & 1), float(a >> 2)}, pb{float(b & 1), float(b >> 1 & 1), float(b >> 2)};
                        sum = sum + pa * (1 - t) + pb * t;
                        ++n;
                    }
                index[size_t(k) * sxy + size_t(j) * sx + size_t(i)] = int(m->v.size());
                Vertex v;
                v.p = pos(i, j, k) + sum * (cell / float(n));
                m->v.push_back(v);
            }
    const auto quad = [&](int a, int b, int c, int e, bool flip) {
        if (a < 0 || b < 0 || c < 0 || e < 0) return;
        const quint32 q[4] = {quint32(a), quint32(b), quint32(c), quint32(e)};
        for (const int t : {0, 1, 2, 0, 2, 3}) m->i.push_back(q[flip ? (t ? 4 - t : 0) : t]);
    };
    const auto cellAt = [&](int i, int j, int k) { return i < 0 || j < 0 || k < 0 ? -1 : index[size_t(k) * sxy + size_t(j) * sx + size_t(i)]; };
    for (int k = 0; k + 1 < nz; ++k)
        for (int j = 0; j + 1 < ny; ++j)
            for (int i = 0; i + 1 < nx; ++i) {
                const bool in = val(i, j, k) < 0;
                if (in != (val(i + 1, j, k) < 0)) quad(cellAt(i, j - 1, k - 1), cellAt(i, j, k - 1), cellAt(i, j, k), cellAt(i, j - 1, k), !in);
                if (in != (val(i, j + 1, k) < 0)) quad(cellAt(i - 1, j, k - 1), cellAt(i, j, k - 1), cellAt(i, j, k), cellAt(i - 1, j, k), in);
                if (in != (val(i, j, k + 1) < 0)) quad(cellAt(i - 1, j - 1, k), cellAt(i, j - 1, k), cellAt(i, j, k), cellAt(i - 1, j, k), !in);
            }
    const int parts = int((m->v.size() + 511) / 512);
    spread(parts, [&](int s) {
        for (size_t q = size_t(s) * 512; q < qMin(m->v.size(), size_t(s + 1) * 512); ++q) {
            Vertex &v = m->v[q];
            const auto grad = [&](const V3 &p, float e) {
                return unit({f({p.x + e, p.y, p.z}) - f({p.x - e, p.y, p.z}), f({p.x, p.y + e, p.z}) - f({p.x, p.y - e, p.z}), f({p.x, p.y, p.z + e}) - f({p.x, p.y, p.z - e})});
            };
            for (int r = 0; r < 2; ++r) {
                const V3 g = grad(v.p, cell * 0.25f);
                v.p = v.p - g * clamp(f(v.p), -cell, cell);
            }
            v.n = grad(v.p, cell * 0.45f);
            if (!shade) continue;
            const V3 wp = turn * v.p + at, wn = turn * v.n;
            float dark = 0, weight = 1;
            for (const float h : {1.2f, 3.0f, 6.0f, 11.0f}) {
                dark += weight * clamp((h - (*shade)(wp + wn * h)) / h, 0, 1);
                weight *= 0.72f;
            }
            v.ao = clamp(1 - 0.34f * dark, 0.12f, 1);
        }
    });
    if (!m->v.empty()) {
        m->lo = m->hi = m->v[0].p;
        for (const Vertex &v : m->v) {
            m->lo = {std::fmin(m->lo.x, v.p.x), std::fmin(m->lo.y, v.p.y), std::fmin(m->lo.z, v.p.z)};
            m->hi = {std::fmax(m->hi.x, v.p.x), std::fmax(m->hi.y, v.p.y), std::fmax(m->hi.z, v.p.z)};
        }
    }
    return m;
}

Surface lit(Surface s, float on, bool seen, float rim, const Colours &c) {
    if (on > 0) {
        s.colour = mix(s.colour, c.accent * 0.74f, 0.4f + 0.6f * on);
        s.glow = 0.16f * on;
        s.shine *= 0.5f;
    }
    if (seen && rim > 0.88f) s.colour = mix(s.colour, c.seen, 0.85f), s.glow = 0.12f;
    return s;
}

M3 frame(const V3 &n) {
    const V3 u = unit(cross({0, 1, 0}, n)), v = cross(n, u);
    return {{u.x, v.x, n.x}, {u.y, v.y, n.y}, {u.z, v.z, n.z}};
}

// ----------------------------------------------------------------------------------------------------- scene
void Scene::setModel(const std::shared_ptr<const Model> &m) {
    if (m == m_model) return;
    m_model = m;
    m_stale = true;
}

void Scene::setColours(const Colours &c) {
    m_colours = c;
    m_stale = true;
}

void Scene::setLook(Look l) {
    if (l == m_look) return;
    m_look = l;
    m_stale = true;
}

void Scene::setView(const M3 &turn, const QSize &px, float zoom, int fine, float line) {
    m_turn = turn;
    m_line = clamp(line, 0.5f, 6);
    m_px = px;
    m_fine = qBound(1, fine, 3);
    m_w = px.width() * m_fine;
    m_h = px.height() * m_fine;
    const float size = m_model ? m_model->size : 100;
    // so that it fits, whichever way it's turned
    m_focal = std::fmin(float(m_w) / (2.06f * size), float(m_h) / (1.42f * size)) * m_dist * zoom;
    m_stale = true;
}

V3 Scene::project(const V3 &p) const {
    const V3 q = m_turn * (p - m_model->middle);
    const float k = m_focal / (m_dist - q.z);
    return {float(m_w) * 0.5f + q.x * k, float(m_h) * 0.5f - q.y * k, q.z};
}

Scene::Moved Scene::moved(const Part &p, const Now &now) const {
    Moved m{p.turn, p.at};
    const bool on = p.bit >= 0 && (now.pressed & Pads::bit(p.bit));
    const Pads::State &s = now.s;
    switch (p.kind) {
    case Part::Button:
        if (on) m.at = p.at + p.axis * p.travel;
        break;
    case Part::Stick: {
        const bool left = p.bit == Pads::LS;
        const float x = float(left ? s.lx : s.rx), y = float(left ? s.ly : s.ry);
        m.turn = p.turn * M3::x(-y * p.travel) * M3::y(x * p.travel);
        if (on) m.at = p.at + p.turn * V3{0, 0, -1.1f};
        break;
    }
    case Part::Trigger: m.turn = p.turn * M3::x(-float(p.bit == Pads::LT ? s.lt : s.rt) * p.travel); break;
    case Part::Cross: {
        const quint32 b = now.pressed;
        const float x = float(bool(b & Pads::bit(Pads::Right))) - float(bool(b & Pads::bit(Pads::Left))), y = float(bool(b & Pads::bit(Pads::Up))) - float(bool(b & Pads::bit(Pads::Down)));
        m.turn = p.turn * M3::x(-y * p.travel) * M3::y(x * p.travel);
        break;
    }
    default: break;
    }
    return m;
}

static V3 light(const V3 &n, const V3 &view, const Surface &s, float ao) {
    static const V3 L1 = unit({-0.42f, 0.78f, 0.62f}), L2 = unit({0.85f, 0.15f, 0.45f}), L3 = unit({0.1f, -0.7f, 0.5f});
    const float up = n.y * 0.5f + 0.5f;
    const V3 sky{0.50f, 0.53f, 0.60f}, ground{0.16f, 0.15f, 0.145f};
    V3 sum = mix(ground, sky, up) * (0.74f * ao);
    const auto wrap = [&](const V3 &l, float w) { return std::fmax(0.0f, (dot(n, l) + w) / (1 + w)); };
    const float shade = 0.35f + 0.65f * ao;
    sum = sum + V3{1.45f, 1.40f, 1.32f} * (wrap(L1, 0.12f) * shade);
    sum = sum + V3{0.34f, 0.38f, 0.46f} * (wrap(L2, 0.3f) * shade);
    sum = sum + V3{0.12f, 0.12f, 0.13f} * (wrap(L3, 0.3f) * shade);
    V3 out = s.colour * sum;
    const auto spec = [&](const V3 &l) {
        const float h = std::fmax(0.0f, dot(n, unit(l + view)));
        return std::pow(h, s.gloss) * (s.gloss * 0.04f + 0.4f);
    };
    const float sp = s.shine * ao * (1.1f * spec(L1) + 0.35f * spec(L2));
    const float f = 1 - std::fmax(0.0f, dot(n, view)), f2 = f * f, rim = f2 * f2 * (0.25f + 0.75f * up) * (0.28f + 0.9f * s.shine) * ao;
    out = out + V3{sp, sp, sp} + V3{0.50f, 0.54f, 0.62f} * rim;
    return out + s.colour * s.glow;
}

static quint32 pixel(const V3 &c) {
    static const std::vector<quint8> curve = [] {
        std::vector<quint8> t(4097);
        for (int i = 0; i <= 4096; ++i) t[size_t(i)] = quint8(qBound(0, qRound(255 * std::pow(float(i) / 4096, 1 / 2.2f)), 255));
        return t;
    }();
    const auto f = [&](float v) {
        const float x = std::fmax(0.0f, v);
        const float y = x * (2.51f * x + 0.03f) / (x * (2.43f * x + 0.59f) + 0.14f);  // bright things don't just turn white
        return quint32(curve[size_t(clamp(y, 0, 1) * 4096)]);
    };
    return 0xff000000u | f(c.x * 0.8f) << 16 | f(c.y * 0.8f) << 8 | f(c.z * 0.8f);
}

// ----------------------------------------------------------------------------------------------- the grid look
void finish(Model &m) {
    for (Part &p : m.parts)
        if (p.mesh) p.lo = p.mesh->lo, p.hi = p.mesh->hi;
    for (Part &p : m.parts) {
        if (p.kind == Part::Fixed || !p.mesh) continue;
        for (const Part &q : m.parts) {
            if (q.kind != p.kind || q.bit != p.bit || !q.mesh || length(q.at - p.at) > 0.01f) continue;
            p.lo = {std::fmin(p.lo.x, q.mesh->lo.x), std::fmin(p.lo.y, q.mesh->lo.y), std::fmin(p.lo.z, q.mesh->lo.z)};
            p.hi = {std::fmax(p.hi.x, q.mesh->hi.x), std::fmax(p.hi.y, q.mesh->hi.y), std::fmax(p.hi.z, q.mesh->hi.z)};
        }
    }
    for (Part &p : m.parts) {
        if (p.grid >= 0 || !p.mesh) continue;
        const V3 s = p.hi - p.lo;
        const float a = std::fmax(s.x, std::fmax(s.y, s.z)), b = std::fmax(std::fmin(s.x, s.y), std::fmin(std::fmax(s.x, s.y), s.z));  // the longest and the middle one
        p.grid = p.kind == Part::Stick ? 2.4f : p.kind == Part::Button && a < 14 ? 0 : b < 9 ? 0 : a < 60 ? 3 : 5;
    }
}

float pressed(const Part &p, const V3 &at, const Now &now) {
    const bool on = p.bit >= 0 && (now.pressed & Pads::bit(p.bit));
    switch (p.kind) {
    case Part::Button: return on ? 1 : 0;
    case Part::Stick: {
        if (at.z < p.hi.z - 7) return 0;
        const bool left = p.bit == Pads::LS;
        const float by = clamp(std::hypot(float(left ? now.s.lx : now.s.rx), float(left ? now.s.ly : now.s.ry)), 0, 1);
        return on ? 1 : by > 0.06f ? 0.12f + 0.6f * by : 0;
    }
    case Part::Trigger: {
        const float v = float(p.bit == Pads::LT ? now.s.lt : now.s.rt);
        return v > 0.01f ? 0.15f + 0.85f * v : 0;
    }
    case Part::Cross: {
        const bool side = std::fabs(at.x) > std::fabs(at.y);
        const int b = side ? (at.x > 0 ? Pads::Right : Pads::Left) : (at.y > 0 ? Pads::Up : Pads::Down);
        return (now.pressed & Pads::bit(b)) && std::hypot(at.x, at.y) > std::fmax(p.hi.x, p.hi.y) * 0.22f ? 1 : 0;
    }
    default: return 0;
    }
}

static float smooth(float a, float b, float v) {
    const float t = clamp((v - a) / (b - a), 0, 1);
    return t * t * (3 - 2 * t);
}

// How much of a sample is on a line of the grid. The lines are where planes cut the shape; on a stick they're rings and spokes.
float Scene::lines(const Part &p, float step, const V3 &at, const V3 &n, const V3 &seen, const M3 &turn, float mm) const {
    if (step <= 0) return 0;
    const float nz = std::fmax(0.14f, std::fabs(seen.z)) * (seen.z < 0 ? -1.f : 1.f);
    const V3 tx{mm, 0, -mm * seen.x / nz}, ty{0, mm, -mm * seen.y / nz};
    const float half = 0.5f * m_line * float(m_fine);
    // v: where it is; d: which way that grows
    const auto line = [&](float v, float gap, const V3 &d) {
        const V3 e = turn * d;
        const float ex = dot(e, tx), ey = dot(e, ty), g = std::sqrt(ex * ex + ey * ey);  // of v, from one sample to the next
        if (g < 1e-6f) return 0.0f;
        const float q = v / gap, off = std::fabs(q - std::round(q)) * gap / g, room = gap / g;
        return clamp(half + 0.5f - off, 0, 1) * smooth(3.2f * half, 7 * half, room);
    };
    const V3 a{std::fabs(n.x), std::fabs(n.y), std::fabs(n.z)};
    float c = 0;
    if (p.kind == Part::Stick) {
        const float r = std::sqrt(at.x * at.x + at.y * at.y);
        if (r > 0.6f) {
            const V3 out{at.x / r, at.y / r, 0}, round{-at.y / (r * r), at.x / (r * r), 0};
            c = line(r, step, out) * smooth(0.25f, 0.5f, a.z);
            if (r > step * 0.9f) c = std::fmax(c, line(std::atan2(at.y, at.x), float(M_PI) / 8, round));
        }
        return std::fmax(c, line(at.z - p.hi.z, step, {0, 0, 1}) * (1 - smooth(0.35f, 0.6f, a.z)));
    }
    c = line(at.x, step, {1, 0, 0}) * (1 - smooth(0.78f, 0.94f, a.x));
    c = std::fmax(c, line(at.y, step, {0, 1, 0}) * (1 - smooth(0.78f, 0.94f, a.y)));
    return std::fmax(c, line(at.z, step, {0, 0, 1}) * (1 - smooth(0.3f, 0.55f, a.z)));
}

static quint32 packed(const V3 &n) {
    const auto q = [](float v) { return quint32(qBound(0, int(v * 511 + 512), 1023)); };
    return q(n.x) << 20 | q(n.y) << 10 | q(n.z);
}
static V3 unpacked(quint32 v) {
    const auto f = [](quint32 x) { return (float(x & 1023) - 512) / 511; };
    return {f(v >> 20), f(v >> 10), f(v)};
}

// What's nearer, on top; both with their colour times how solid they are.
static quint32 over(quint32 a, quint32 b) {
    const quint32 k = 255 - (a >> 24);
    const auto part = [&](int s) { return qMin(255u, (a >> s & 255) + ((b >> s & 255) * k + 127) / 255) << s; };
    return part(24) | part(16) | part(8) | part(0);
}

static quint32 tinted(const V3 &c, float alpha) {
    static const std::vector<quint8> curve = [] {
        std::vector<quint8> t(4097);
        for (int i = 0; i <= 4096; ++i) t[size_t(i)] = quint8(qBound(0, qRound(255 * std::pow(float(i) / 4096, 1 / 2.2f)), 255));
        return t;
    }();
    const float al = clamp(alpha, 0, 1);
    const auto f = [&](float v) { return quint32(float(curve[size_t(clamp(v, 0, 1) * 4096)]) * al + 0.5f); };
    return quint32(al * 255 + 0.5f) << 24 | f(c.x) << 16 | f(c.y) << 8 | f(c.z);
}

void Scene::edges(const Now &now) {
    m_edge.assign(m_model->parts.size(), m_colours.ink);
    m_edgeOn.assign(m_model->parts.size(), 0.62f);
    for (size_t i = 0; i < m_model->parts.size(); ++i) {
        const Part &p = m_model->parts[i];
        if (p.kind == Part::Fixed) continue;
        m_edgeOn[i] = 0.9f;
        bool seen = p.bit >= 0 && (now.seen & Pads::bit(p.bit));
        if (p.kind == Part::Cross) seen = (now.seen & 15) == 15;
        if (seen) m_edge[i] = m_colours.seen;
        const float on = p.kind == Part::Cross ? 0 : pressed(p, {0, 0, p.hi.z}, now);
        if (on > 0) m_edge[i] = mix(m_edge[i], m_colours.accent, std::fmin(1.0f, 0.4f + on)), m_edgeOn[i] = 1;
    }
}

quint32 Scene::sample(int x, int y) const {
    const size_t k = size_t(y) * size_t(m_w) + size_t(x);
    const quint8 id = m_front.id[k];
    if (!id) return 0;
    const quint32 under = over(m_front.col[k], m_inside[k]);
    const float z = m_front.z[k];
    const V3 n = unpacked(m_front.normal[k]);
    const int r = std::max(1, int(m_line * float(m_fine) + 0.5f));
    const Part &mine = m_model->parts[id - 1u];
    const bool still = mine.kind == Part::Fixed, rough = mine.kind == Part::Stick;
    float e = 0;
    for (int s = 1; s <= r && e < 1; s += std::max(1, r - 1)) {  // right beside it, and as far as a line is wide
        for (const auto &d : {std::pair{s, 0}, {0, s}}) {
            float zz[2];
            for (int side = 0; side < 2; ++side) {
                const int u = x + (side ? -d.first : d.first), v = y + (side ? -d.second : d.second);
                if (u < 0 || v < 0 || u >= m_w || v >= m_h) {
                    zz[side] = z;
                    continue;
                }
                const size_t q = size_t(v) * size_t(m_w) + size_t(u);
                const quint8 other = m_front.id[q];
                zz[side] = other ? m_front.z[q] : -1e4f;
                if (!other) e = 1;
                else if (other != id && zz[side] <= z) e = std::fmax(e, still && m_edgeOn[other - 1u] == m_edgeOn[id - 1u] && z - zz[side] < 0.8f && dot(n, unpacked(m_front.normal[q])) > 0.9f ? 0.4f : 1.0f);  // two that lie side by side
                else if (other == id && !rough && dot(n, unpacked(m_front.normal[q])) < 0.76f) e = std::fmax(e, 0.6f);
            }
            if (zz[0] + zz[1] - 2 * z < -1.1f) e = std::fmax(e, 0.9f);  // nearer than what's on its sides
        }
    }
    if (e <= 0) return under;
    return over(tinted(m_edge[id - 1u], e * m_edgeOn[id - 1u]), under);
}

// The far side: the lines on it shine through a little.
void Scene::drawInside(int part, const QRect &clip) {
    const Part &p = m_model->parts[size_t(part)];
    const Placed &pl = m_placed[size_t(part)];
    if (!p.mesh || p.mesh->empty() || p.grid <= 0 || pl.x1 < clip.left() || pl.x0 > clip.right() || pl.y1 < clip.top() || pl.y0 > clip.bottom()) return;
    const Mesh &m = *p.mesh;
    const std::vector<Corner> &s = pl.c;
    const M3 &turn = pl.turn;
    for (size_t t = 0; t + 2 < m.i.size(); t += 3) {
        const quint32 ia = m.i[t], ib = m.i[t + 1], ic = m.i[t + 2];
        const Corner &a = s[ia], &b = s[ib], &c = s[ic];
        const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
        if (area <= 0) continue;
        const int x0 = std::max(clip.left(), int(std::ceil(std::fmin(a.x, std::fmin(b.x, c.x)) - 0.5f))), x1 = std::min(clip.right(), int(std::floor(std::fmax(a.x, std::fmax(b.x, c.x)) - 0.5f)));
        const int y0 = std::max(clip.top(), int(std::ceil(std::fmin(a.y, std::fmin(b.y, c.y)) - 0.5f))), y1 = std::min(clip.bottom(), int(std::floor(std::fmax(a.y, std::fmax(b.y, c.y)) - 0.5f)));
        if (x0 > x1 || y0 > y1) continue;
        const float inv = 1 / area;
        for (int y = y0; y <= y1; ++y) {
            const float py = float(y) + 0.5f;
            for (int x = x0; x <= x1; ++x) {
                const float px = float(x) + 0.5f;
                const float wa = ((b.x - px) * (c.y - py) - (c.x - px) * (b.y - py)) * inv, wb = ((c.x - px) * (a.y - py) - (a.x - px) * (c.y - py)) * inv, wc = 1 - wa - wb;
                if (wa < -1e-5f || wb < -1e-5f || wc < -1e-5f) continue;
                const size_t k = size_t(y) * size_t(m_w) + size_t(x);
                const float z = a.z * wa + b.z * wb + c.z * wc;
                if (z >= m_insideZ[k]) continue;
                m_insideZ[k] = z;
                const V3 lp = m.v[ia].p * wa + m.v[ib].p * wb + m.v[ic].p * wc, ln = unit(m.v[ia].n * wa + m.v[ib].n * wb + m.v[ic].n * wc);
                m_inside[k] = tinted(m_colours.line, 0.10f * lines(p, p.grid, lp, ln, unit(a.n * wa + b.n * wb + c.n * wc), turn, (m_dist - z) / m_focal));
            }
        }
    }
}

// ------------------------------------------------------------------------------------------------------ drawing
void Scene::place(int part, const Moved &mv) {
    Placed &pl = m_placed[size_t(part)];
    const Mesh &m = *m_model->parts[size_t(part)].mesh;
    pl.c.resize(m.v.size());
    pl.turn = m_turn * mv.turn;
    const V3 at = m_turn * (mv.at - m_model->middle);
    const float cx = float(m_w) * 0.5f, cy = float(m_h) * 0.5f;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (size_t i = 0; i < m.v.size(); ++i) {
        const V3 q = pl.turn * m.v[i].p + at;
        const float k = m_focal / (m_dist - q.z);
        const float x = cx + q.x * k, y = cy - q.y * k;
        pl.c[i] = {x, y, q.z, pl.turn * m.v[i].n};
        x0 = std::fmin(x0, x), x1 = std::fmax(x1, x), y0 = std::fmin(y0, y), y1 = std::fmax(y1, y);
    }
    const auto whole = [](float v) { return int(clamp(v, -1e6f, 1e6f)); };
    pl.x0 = whole(x0) - 1, pl.y0 = whole(y0) - 1, pl.x1 = whole(x1) + 1, pl.y1 = whole(y1) + 1;
}

void Scene::draw(int part, const QRect &clip, const Now &now, Layer &to) const {
    const Part &p = m_model->parts[size_t(part)];
    const Placed &pl = m_placed[size_t(part)];
    if (!p.mesh || p.mesh->empty() || pl.x1 < clip.left() || pl.x0 > clip.right() || pl.y1 < clip.top() || pl.y0 > clip.bottom()) return;
    const Mesh &m = *p.mesh;
    const std::vector<Corner> &s = pl.c;
    const M3 &turn = pl.turn;
    std::vector<float> &zb = to.z;
    const bool grid = m_look == Grid;
    const float size = m_model->size, cx = float(m_w) * 0.5f, cy = float(m_h) * 0.5f;
    const int L = clip.left(), R = clip.right(), T = clip.top(), B = clip.bottom();
    for (size_t t = 0; t + 2 < m.i.size(); t += 3) {
        const quint32 ia = m.i[t], ib = m.i[t + 1], ic = m.i[t + 2];
        const Corner &a = s[ia], &b = s[ib], &c = s[ic];
        const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
        if (area >= 0) continue;  // away from us (y goes down here)
        const float minx = std::fmin(a.x, std::fmin(b.x, c.x)), maxx = std::fmax(a.x, std::fmax(b.x, c.x)), miny = std::fmin(a.y, std::fmin(b.y, c.y)), maxy = std::fmax(a.y, std::fmax(b.y, c.y));
        const int x0 = std::max(L, int(std::ceil(minx - 0.5f))), x1 = std::min(R, int(std::floor(maxx - 0.5f))), y0 = std::max(T, int(std::ceil(miny - 0.5f))), y1 = std::min(B, int(std::floor(maxy - 0.5f)));
        if (x0 > x1 || y0 > y1) continue;
        const float inv = 1 / area;
        for (int y = y0; y <= y1; ++y) {
            const float py = float(y) + 0.5f;
            for (int x = x0; x <= x1; ++x) {
                const float px = float(x) + 0.5f;
                const float wa = ((b.x - px) * (c.y - py) - (c.x - px) * (b.y - py)) * inv, wb = ((c.x - px) * (a.y - py) - (a.x - px) * (c.y - py)) * inv, wc = 1 - wa - wb;
                if (wa < -1e-5f || wb < -1e-5f || wc < -1e-5f) continue;
                const size_t k = size_t(y) * size_t(m_w) + size_t(x);
                const float z = a.z * wa + b.z * wb + c.z * wc;
                if (z <= zb[k]) continue;
                zb[k] = z;
                const Vertex &va = m.v[ia], &vb = m.v[ib], &vc = m.v[ic];
                const V3 lp = va.p * wa + vb.p * wb + vc.p * wc, ln = va.n * wa + vb.n * wb + vc.n * wc;
                const V3 n = unit(a.n * wa + b.n * wb + c.n * wc);
                const V3 view = unit({-(px - cx) * (m_dist - z) / m_focal, (py - cy) * (m_dist - z) / m_focal, m_dist - z});
                const float ao = va.ao * wa + vb.ao * wb + vc.ao * wc;
                to.id[k] = quint8(part + 1);
                if (!grid) {
                    to.col[k] = pixel(light(n, view, p.paint(lp, ln, now, m_colours), ao));
                    continue;
                }
                to.normal[k] = packed(n);
                const float face = std::fmax(0.0f, dot(n, view)), rim = (1 - face) * (1 - face), near = clamp(0.62f + 0.5f * z / size, 0.25f, 1);
                const float up = std::fmax(0.0f, n.y * 0.55f + n.z * 0.6f);
                const bool moves = p.kind != Part::Fixed;
                const float on = moves ? pressed(p, lp, now) : 0;
                quint32 c8 = tinted(m_colours.line, (moves ? 0.10f : 0.035f) + 0.075f * up * ao + 0.17f * rim * near);
                if (on > 0) c8 = over(tinted(m_colours.accent, on * (0.62f + 0.3f * up)), c8);
                const float l = lines(p, p.grid, lp, unit(ln), n, turn, (m_dist - z) / m_focal);
                if (l > 0) c8 = over(tinted(on > 0.4f ? m_colours.ink : on > 0 ? m_colours.accent : m_colours.line, l * (moves ? 0.6f : 0.5f) * near * (0.5f + 0.5f * ao)), c8);
                to.col[k] = c8;
            }
        }
    }
}

QRect Scene::reach(const Part &p) const {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    const auto corners = [&](const M3 &turn, const V3 &at) {  // of its box
        for (int k = 0; k < 8; ++k) {
            const V3 q{k & 1 ? p.mesh->hi.x : p.mesh->lo.x, k & 2 ? p.mesh->hi.y : p.mesh->lo.y, k & 4 ? p.mesh->hi.z : p.mesh->lo.z};
            const V3 s = project(turn * q + at);
            x0 = std::fmin(x0, s.x), x1 = std::fmax(x1, s.x), y0 = std::fmin(y0, s.y), y1 = std::fmax(y1, s.y);
        }
    };
    if (!p.mesh) return {};
    if (p.kind == Part::Stick || p.kind == Part::Trigger || p.kind == Part::Cross) {  // as far as it turns
        Now n;
        for (int k = 0; k < 9; ++k) {
            const double a = k % 3 - 1, b = k / 3 - 1;
            n.s.lx = n.s.rx = a, n.s.ly = n.s.ry = b;
            n.s.lt = n.s.rt = (a + 1) / 2;
            n.pressed = (a < 0 ? Pads::bit(Pads::Left) : a > 0 ? Pads::bit(Pads::Right) : 0) | (b < 0 ? Pads::bit(Pads::Down) : b > 0 ? Pads::bit(Pads::Up) : 0);
            const Moved mv = moved(p, n);
            corners(mv.turn, mv.at);
        }
    } else {
        corners(p.turn, p.at);
        corners(p.turn, p.at + p.axis * p.travel);
    }
    const float more = 4 + 1.6f * m_focal / m_dist + 2 * m_line * float(m_fine);
    return QRect(QPoint(int(x0 - more), int(y0 - more)), QPoint(int(x1 + more), int(y1 + more))).intersected(QRect(0, 0, m_w, m_h));
}

// Side by side, on threads that stay. The pieces are whole rows of pixels.
void Scene::bands(const std::vector<QRect> &rects, const std::function<void(const QRect &)> &work) const {
    const int threads = qBound(1, int(std::thread::hardware_concurrency()) - 1, 12);
    std::vector<QRect> all;
    qint64 area = 0;
    for (const QRect &r : rects) area += qint64(r.width()) * r.height();
    const qint64 each = qMax<qint64>(4000, area / (threads * 2));  // some are quicker than others
    for (const QRect &r : rects) {
        if (r.isEmpty()) continue;
        const int rows = qBound(4, int(qMin<qint64>(each / r.width(), 1 << 20)), qMax(4, r.height())) / m_fine * m_fine;
        for (int y = r.top(); y <= r.bottom();) {
            const int end = qMin(r.bottom() + 1, (y + qMax(m_fine, rows)) / m_fine * m_fine);
            all.push_back(QRect(r.left(), y, r.width(), qMax(1, end - y)));
            y = all.back().bottom() + 1;
        }
    }
    std::atomic<int> next{0};
    const int n = int(all.size());
    const auto go = [&] {
        for (int i; (i = next++) < n;) work(all[size_t(i)]);
    };
    const int more = qMin(threads, n) - 1;
    QSemaphore done;
    for (int t = 0; t < more; ++t)
        QThreadPool::globalInstance()->start([&] {
            go();
            done.release();
        });
    go();
    if (more > 0) done.acquire(more);
}

// From samples to pixels.
void Scene::shrink(const QRect &r) {
    const int f = m_fine, n = f * f;
    const bool grid = m_look == Grid;
    for (int y = r.top() / f; y <= r.bottom() / f && y < m_px.height(); ++y) {
        auto *out = reinterpret_cast<quint32 *>(m_image.scanLine(y));
        for (int x = r.left() / f; x <= r.right() / f && x < m_px.width(); ++x) {
            quint32 a = 0, rr = 0, g = 0, b = 0;
            for (int v = 0; v < f; ++v)
                for (int u = 0; u < f; ++u) {
                    const quint32 c = grid ? sample(x * f + u, y * f + v) : m_front.col[size_t(y * f + v) * size_t(m_w) + size_t(x * f + u)];
                    a += c >> 24, rr += c >> 16 & 255, g += c >> 8 & 255, b += c & 255;
                }
            out[x] = (a / quint32(n)) << 24 | (rr / quint32(n)) << 16 | (g / quint32(n)) << 8 | b / quint32(n);
        }
    }
}

bool Scene::update(const Now &now) {
    if (!m_model || m_w < 8 || m_h < 8) return false;
    const QRect all(0, 0, m_w, m_h);
    const auto &parts = m_model->parts;
    const int count = int(parts.size());
    const size_t total = size_t(m_w) * size_t(m_h);
    const auto drawn = [&](int i) { return parts[size_t(i)].mesh && !parts[size_t(i)].mesh->empty(); };
    if (m_stale) {
        m_stale = false;
        m_back.col.assign(total, 0);
        m_back.normal.assign(m_look == Grid ? total : 0, 0);
        m_back.z.assign(total, -1e9f);
        m_back.id.assign(total, 0);
        m_inside.assign(m_look == Grid ? total : 0, 0);
        m_insideZ.assign(m_look == Grid ? total : 0, 1e9f);
        m_placed.resize(parts.size());
        m_reach.assign(parts.size(), QRect());
        for (int i = 0; i < count; ++i) {
            if (!drawn(i)) continue;
            place(i, parts[size_t(i)].kind == Part::Fixed ? Moved{parts[size_t(i)].turn, parts[size_t(i)].at} : moved(parts[size_t(i)], now));
            m_reach[size_t(i)] = reach(parts[size_t(i)]);
        }
        if (m_image.size() != m_px) m_image = QImage(m_px, QImage::Format_ARGB32_Premultiplied);
        bands({all}, [&](const QRect &band) {
            for (int i = 0; i < count; ++i)
                if (parts[size_t(i)].kind == Part::Fixed && drawn(i)) {
                    draw(i, band, now, m_back);
                    if (m_look == Grid) drawInside(i, band);
                }
        });
        m_front = m_back;
        if (m_look == Grid) edges(now);
        bands({all}, [&](const QRect &band) {
            for (int i = 0; i < count; ++i)
                if (parts[size_t(i)].kind != Part::Fixed && drawn(i)) draw(i, band, now, m_front);
        });
        m_image.bits();  // one picture for all of the threads
        bands({all}, [&](const QRect &band) { shrink(band); });
        m_now = now;
        return true;
    }
    if (now == m_now) return false;
    // only around what is another way now
    std::vector<QRect> dirty;
    const quint32 diff = (now.pressed ^ m_now.pressed) | (now.seen ^ m_now.seen);
    constexpr quint32 cross = 15;
    for (int i = 0; i < count; ++i) {
        const Part &p = parts[size_t(i)];
        if (!drawn(i)) continue;
        bool is = false;
        switch (p.kind) {
        case Part::Fixed: is = p.bit >= 0 && (diff & Pads::bit(p.bit)); break;
        case Part::Button: is = p.bit >= 0 && (diff & Pads::bit(p.bit)); break;
        case Part::Cross: is = diff & cross; break;
        case Part::Stick: is = (diff & Pads::bit(p.bit)) || (p.bit == Pads::LS ? now.s.lx != m_now.s.lx || now.s.ly != m_now.s.ly : now.s.rx != m_now.s.rx || now.s.ry != m_now.s.ry); break;
        case Part::Trigger: is = (diff & Pads::bit(p.bit)) || (p.bit == Pads::LT ? now.s.lt != m_now.s.lt : now.s.rt != m_now.s.rt); break;
        }
        if (!is) continue;
        if (p.kind != Part::Fixed) place(i, moved(p, now));
        if (!m_reach[size_t(i)].isEmpty()) dirty.push_back(m_reach[size_t(i)]);
    }
    m_now = now;
    if (dirty.empty()) return false;
    if (m_look == Grid) edges(now);
    // what overlaps becomes one
    for (size_t a = 0; a < dirty.size(); ++a)
        for (size_t b = a + 1; b < dirty.size();) {
            if (!dirty[a].intersects(dirty[b])) {
                ++b;
                continue;
            }
            dirty[a] |= dirty[b];
            dirty.erase(dirty.begin() + qsizetype(b));
            b = a + 1;
            if (a) a = 0, b = 1;  // it may reach another one now
        }
    bands(dirty, [&](const QRect &r) {
        for (int y = r.top(); y <= r.bottom(); ++y) {
            const size_t k = size_t(y) * size_t(m_w) + size_t(r.left());
            std::memcpy(&m_front.col[k], &m_back.col[k], size_t(r.width()) * sizeof(quint32));
            if (m_look == Grid) std::memcpy(&m_front.normal[k], &m_back.normal[k], size_t(r.width()) * sizeof(quint32));
            std::memcpy(&m_front.z[k], &m_back.z[k], size_t(r.width()) * sizeof(float));
            std::memcpy(&m_front.id[k], &m_back.id[k], size_t(r.width()));
        }
        for (int i = 0; i < count; ++i)
            if (parts[size_t(i)].kind != Part::Fixed && drawn(i)) draw(i, r, now, m_front);
    });
    m_image.bits();
    bands(dirty, [&](const QRect &r) { shrink(r); });
    return true;
}

int Scene::partAt(const QPointF &px) const {
    const int x = int(px.x() * m_fine), y = int(px.y() * m_fine);
    if (m_front.id.empty() || x < 0 || y < 0 || x >= m_w || y >= m_h) return -1;
    return int(m_front.id[size_t(y) * size_t(m_w) + size_t(x)]) - 1;
}

bool Scene::spot(int part, const V3 &local, QPointF *out) const {
    if (!m_model || m_front.id.empty() || part < 0 || part >= int(m_model->parts.size())) return false;
    const Part &p = m_model->parts[size_t(part)];
    const Moved mv = moved(p, m_now);
    const V3 c = project(mv.turn * local + mv.at);
    *out = QPointF(double(c.x) / m_fine, double(c.y) / m_fine);
    const int x = int(c.x), y = int(c.y), r = 2 * m_fine;
    // the part itself is in front there, or right beside: a point inside a button is under its top
    for (int dy = -r; dy <= r; ++dy)
        for (int dx = -r; dx <= r; ++dx) {
            const int sx = x + dx, sy = y + dy;
            if (sx < 0 || sy < 0 || sx >= m_w || sy >= m_h) continue;
            if (int(m_front.id[size_t(sy) * size_t(m_w) + size_t(sx)]) - 1 == part) return true;
        }
    return false;
}

bool Scene::quad(const Part &p, const Part::Label &l, float w, float h, QPolygonF *out) const {
    if (!m_model || m_front.id.empty()) return false;
    const Moved mv = moved(p, m_now);
    const V3 n = m_turn * (mv.turn * cross(l.u, l.v));
    if (n.z < 0.12f) return false;  // too much from the side
    const auto where = [&](const V3 &local) { return project(mv.turn * local + mv.at); };
    const V3 c = where(l.at);
    const int x = int(c.x), y = int(c.y);
    if (x < 0 || y < 0 || x >= m_w || y >= m_h) return false;
    if (m_front.z[size_t(y) * size_t(m_w) + size_t(x)] > c.z + 1.6f) return false;  // something is in front of it
    QPolygonF q;
    for (const auto &k : {std::pair{-1.f, 1.f}, {1.f, 1.f}, {1.f, -1.f}, {-1.f, -1.f}}) {
        const V3 s = where(l.at + l.u * (k.first * w * 0.5f) + l.v * (k.second * h * 0.5f));
        q << QPointF(double(s.x) / m_fine, double(s.y) / m_fine);
    }
    *out = q;
    return true;
}
}  // namespace P3
