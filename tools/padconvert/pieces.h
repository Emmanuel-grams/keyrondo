// A model turned and scaled as Keyrondo has it (mm; x right, y towards the triggers, z towards us), in its loose pieces.
#pragma once
#include <map>
#include <numeric>
#include <unordered_map>

#include "glb.h"

using P3::V3;

struct Loose {            // what hangs together
    int id = 0, piece = 0, material = -1;
    QString node;
    std::vector<quint32> tris;   // first index of each triangle in its piece
    V3 lo, hi;
    V3 mid() const { return (lo + hi) * 0.5f; }
    V3 size() const { return hi - lo; }
};

// "x,z,-y": which of the file's axes is ours
inline V3 turned(const V3 &p, const QString &axes) {
    const QStringList l = axes.split(QLatin1Char(','));
    const auto one = [&](const QString &s) {
        const float v = s.endsWith(QLatin1Char('x')) ? p.x : s.endsWith(QLatin1Char('y')) ? p.y : p.z;
        return s.startsWith(QLatin1Char('-')) ? -v : v;
    };
    return {one(l.value(0)), one(l.value(1)), one(l.value(2))};
}

inline bool mirrors(const QString &axes) {
    const V3 a = turned({1, 0, 0}, axes), b = turned({0, 1, 0}, axes), c = turned({0, 0, 1}, axes);
    return P3::dot(P3::cross(a, b), c) < 0;
}

// Turns, scales to a width, puts the middle to 0 and leans it by so many degrees about x.
inline void arrange(Glb::File &f, const QString &axes, float width, float lean, const std::function<bool(const Glb::Piece &)> &wanted = {}) {
    if (wanted) f.pieces.erase(std::remove_if(f.pieces.begin(), f.pieces.end(), [&](const Glb::Piece &p) { return !wanted(p); }), f.pieces.end());
    const bool flip = mirrors(axes);
    const P3::M3 r = P3::M3::x(lean * float(M_PI) / 180);
    V3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (auto &p : f.pieces) {
        for (auto &v : p.v) {
            v.p = r * turned(v.p, axes);
            v.n = r * turned(v.n, axes);
            lo = {std::fmin(lo.x, v.p.x), std::fmin(lo.y, v.p.y), std::fmin(lo.z, v.p.z)};
            hi = {std::fmax(hi.x, v.p.x), std::fmax(hi.y, v.p.y), std::fmax(hi.z, v.p.z)};
        }
        if (flip)
            for (size_t t = 0; t + 2 < p.i.size(); t += 3) std::swap(p.i[t + 1], p.i[t + 2]);
    }
    const V3 mid = (lo + hi) * 0.5f;
    const float k = width / (hi.x - lo.x);
    for (auto &p : f.pieces)
        for (auto &v : p.v) v.p = (v.p - mid) * k;
}

inline std::vector<Loose> loose(const Glb::File &f, float weld = 0.01f) {
    std::vector<Loose> out;
    for (size_t pi = 0; pi < f.pieces.size(); ++pi) {
        const auto &p = f.pieces[pi];
        std::vector<quint32> up(p.v.size());
        std::iota(up.begin(), up.end(), 0u);
        const std::function<quint32(quint32)> root = [&](quint32 a) {
            while (up[a] != a) a = up[a] = up[up[a]];
            return a;
        };
        std::unordered_map<quint64, quint32> at;
        for (quint32 i = 0; i < p.v.size(); ++i) {
            const auto q = [&](float x) { return quint64(qint64(std::floor(x / weld + 0.5f)) & 0x1fffff); };
            const quint64 key = q(p.v[i].p.x) << 42 | q(p.v[i].p.y) << 21 | q(p.v[i].p.z);
            const auto it = at.find(key);
            if (it == at.end()) at[key] = i;
            else up[root(i)] = root(it->second);
        }
        for (size_t t = 0; t + 2 < p.i.size(); t += 3) {
            up[root(p.i[t])] = root(p.i[t + 1]);
            up[root(p.i[t + 1])] = root(p.i[t + 2]);
        }
        std::map<quint32, size_t> which;
        for (size_t t = 0; t + 2 < p.i.size(); t += 3) {
            const quint32 r = root(p.i[t]);
            auto it = which.find(r);
            if (it == which.end()) {
                Loose l;
                l.piece = int(pi);
                l.material = p.material;
                l.node = p.node;
                l.lo = {1e9f, 1e9f, 1e9f};
                l.hi = {-1e9f, -1e9f, -1e9f};
                it = which.emplace(r, out.size()).first;
                out.push_back(l);
            }
            Loose &l = out[it->second];
            l.tris.push_back(quint32(t));
            for (int k = 0; k < 3; ++k) {
                const V3 &v = p.v[p.i[t + size_t(k)]].p;
                l.lo = {std::fmin(l.lo.x, v.x), std::fmin(l.lo.y, v.y), std::fmin(l.lo.z, v.z)};
                l.hi = {std::fmax(l.hi.x, v.x), std::fmax(l.hi.y, v.y), std::fmax(l.hi.z, v.z)};
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const Loose &a, const Loose &b) { return a.tris.size() > b.tris.size(); });
    for (size_t i = 0; i < out.size(); ++i) out[i].id = int(i);
    return out;
}
