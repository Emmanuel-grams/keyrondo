// padconvert <folder of the .glb files> <folder for the .kpad files> [which]
// Makes Keyrondo's files out of the downloaded models: which piece is which button, where things turn, how deep everything lies.
// Letters, logos and pictures are left out; Keyrondo prints its own letters.
#include <QCoreApplication>
#include <set>
#include <map>
#include <QDir>
#include <QSet>
#include <array>
#include <atomic>
#include <thread>

#include "pieces.h"
#include "ui/padfile.h"

using namespace P3;
using Pads::Bit;

struct Corner {
    V3 p, n;
    float ao = 1;
};
struct Tri {
    Corner c[3];
    int mat = 0, id = 0;
    V3 mid() const { return (c[0].p + c[1].p + c[2].p) * (1 / 3.f); }
};
using Soup = std::vector<Tri>;

static void box(const Soup &s, V3 *lo, V3 *hi) {
    *lo = {1e9f, 1e9f, 1e9f}, *hi = {-1e9f, -1e9f, -1e9f};
    for (const Tri &t : s)
        for (const Corner &c : t.c) {
            *lo = {std::fmin(lo->x, c.p.x), std::fmin(lo->y, c.p.y), std::fmin(lo->z, c.p.z)};
            *hi = {std::fmax(hi->x, c.p.x), std::fmax(hi->y, c.p.y), std::fmax(hi->z, c.p.z)};
        }
}

static void operator+=(Soup &a, const Soup &b) { a.insert(a.end(), b.begin(), b.end()); }

// A letter on a part: how high (mm), and the place that's seen from this direction, beside the middle.
struct Print {
    Print(float s = 0, const V3 &a = {}, const V3 &d = {0, 0, 1}) : size(s), at(a), dir(d) {}
    float size;
    V3 at, dir;
};

class Conv {
public:
    Conv(const QString &file, const QString &axes, float width, const std::function<bool(const Glb::Piece &)> &wanted = {}) {
        Glb::File f = Glb::load(file);
        if (!f.error.isEmpty()) qFatal("%s: %s", qPrintable(file), qPrintable(f.error));
        arrange(f, axes, width, 0, wanted);
        mats = f.materials;
        for (const Loose &l : loose(f)) {
            const Glb::Piece &p = f.pieces[size_t(l.piece)];
            for (const quint32 t : l.tris) {
                Tri x;
                x.mat = std::max(0, l.material);
                x.id = l.id;
                for (int k = 0; k < 3; ++k) {
                    const Glb::Vert &v = p.v[p.i[t + size_t(k)]];
                    x.c[k] = {v.p, v.n, 1};
                }
                const V3 g = P3::cross(x.c[1].p - x.c[0].p, x.c[2].p - x.c[0].p);
                if (length(g) < 1e-9f) continue;
                for (Corner &c : x.c) c.n = length(c.n) < 0.5f ? unit(g) : unit(c.n);
                all.push_back(x);
            }
        }
    }

    void turn(const M3 &by) {
        for (Tri &t : all)
            for (Corner &c : t.c) c.p = by * c.p, c.n = by * c.n;
    }

    // Takes what's engraved out of a place: its points go to the middle of those beside them, over and over.
    void smooth(const V3 &at, float r, int times) {
        std::map<std::array<int, 3>, int> ids;
        std::vector<V3> pts;
        const auto id = [&](const V3 &p) {
            const std::array<int, 3> q{int(std::lround(p.x * 500)), int(std::lround(p.y * 500)), int(std::lround(p.z * 500))};
            const auto [it, fresh] = ids.emplace(q, int(pts.size()));
            if (fresh) pts.push_back(p);
            return it->second;
        };
        std::vector<std::array<int, 3>> near;
        std::vector<Tri *> tris;
        for (Tri &t : all) {
            const V3 m = t.mid() - at;
            if (dot(m, m) > (r + 3) * (r + 3)) continue;
            near.push_back({id(t.c[0].p), id(t.c[1].p), id(t.c[2].p)});
            tris.push_back(&t);
        }
        std::vector<std::set<int>> beside(pts.size());
        for (const auto &n : near)
            for (int k = 0; k < 3; ++k) beside[size_t(n[k])].insert(n[(k + 1) % 3]), beside[size_t(n[k])].insert(n[(k + 2) % 3]);
        std::vector<float> w(pts.size());
        for (size_t i = 0; i < pts.size(); ++i) {
            const V3 d = pts[i] - at;
            w[i] = std::clamp((r - std::sqrt(dot(d, d))) / 2.5f, 0.0f, 1.0f);
        }
        // pieces that aren't joined to the rest are part of the sign
        std::vector<int> piece(pts.size(), -1);
        std::vector<bool> joined;
        for (size_t i = 0; i < pts.size(); ++i) {
            if (piece[i] >= 0) continue;
            const int p = int(joined.size());
            joined.push_back(false);
            std::vector<size_t> todo{i};
            piece[i] = p;
            while (!todo.empty()) {
                const size_t x = todo.back();
                todo.pop_back();
                if (w[x] <= 0) joined[size_t(p)] = true;
                for (const int b : beside[x])
                    if (piece[size_t(b)] < 0) piece[size_t(b)] = p, todo.push_back(size_t(b));
            }
        }
        for (int n = 0; n < times; ++n) {
            std::vector<V3> next = pts;
            for (size_t i = 0; i < pts.size(); ++i) {
                if (w[i] <= 0 || beside[i].empty()) continue;
                V3 sum{0, 0, 0};
                for (const int b : beside[i]) sum = sum + pts[size_t(b)];
                next[i] = pts[i] + (sum * (1 / float(beside[i].size())) - pts[i]) * (0.6f * w[i]);
            }
            pts.swap(next);
        }
        std::vector<V3> normal(pts.size(), V3{0, 0, 0});
        for (const auto &n : near) {
            const V3 c = P3::cross(pts[size_t(n[1])] - pts[size_t(n[0])], pts[size_t(n[2])] - pts[size_t(n[0])]);
            for (int k = 0; k < 3; ++k) normal[size_t(n[k])] = normal[size_t(n[k])] + c;
        }
        for (size_t i = 0; i < tris.size(); ++i)
            for (int k = 0; k < 3; ++k) {
                const size_t v = size_t(near[i][k]);
                if (w[v] <= 0) continue;
                Corner &c = tris[i]->c[k];
                c.p = pts[v];
                if (dot(normal[v], normal[v]) > 1e-12f) c.n = unit(c.n * (1 - w[v]) + unit(normal[v]) * w[v]);
            }
        std::set<const Tri *> gone;
        for (size_t i = 0; i < tris.size(); ++i)
            if (!joined[size_t(piece[size_t(near[i][0])])]) gone.insert(tris[i]);
        Soup rest;
        for (const Tri &t : all)
            if (!gone.count(&t)) rest.push_back(t);
        qInfo("%s: %d triangles of a sign taken off", qPrintable(key), int(gone.size()));
        all.swap(rest);
    }

    // ---- choosing
    Soup takeIf(const std::function<bool(const Tri &)> &f) {
        Soup out, rest;
        for (const Tri &t : all) (f(t) ? out : rest).push_back(t);
        all.swap(rest);
        return out;
    }
    Soup take(const QSet<int> &ids) {
        Soup s = takeIf([&](const Tri &t) { return ids.contains(t.id); });
        if (s.empty()) qWarning("%s: nothing taken", qPrintable(key));
        return s;
    }
    void drop(const QSet<int> &ids) { take(ids); }
    // cuts along a plane; keeps what's on the side of n, the rest goes to other
    static Soup split(const Soup &s, const V3 &n, float d, Soup *other) {
        Soup in;
        for (const Tri &t : s) {
            float h[3];
            int side = 0;
            for (int k = 0; k < 3; ++k) {
                h[k] = dot(t.c[k].p, n) - d;
                side += h[k] >= 0;
            }
            if (side == 3 || side == 0) {
                if (side) in.push_back(t);
                else if (other) other->push_back(t);
                continue;
            }
            const bool one = side == 1;
            int k = 0;
            while ((h[k] >= 0) != one) ++k;  // the corner that's alone
            const Corner a = t.c[k], b = t.c[(k + 1) % 3], c = t.c[(k + 2) % 3];
            const auto cut = [&](const Corner &p, const Corner &q) {
                const float hp = dot(p.p, n) - d, hq = dot(q.p, n) - d, f = hp / (hp - hq);
                return Corner{P3::mix(p.p, q.p, f), unit(P3::mix(p.n, q.n, f)), p.ao + (q.ao - p.ao) * f};
            };
            const Corner ab = cut(a, b), ac = cut(a, c);
            Tri x = t, y = t, z = t;
            x.c[0] = a, x.c[1] = ab, x.c[2] = ac;
            y.c[0] = ab, y.c[1] = b, y.c[2] = c;
            z.c[0] = ab, z.c[1] = c, z.c[2] = ac;
            if (one) {
                in.push_back(x);
                if (other) other->push_back(y), other->push_back(z);
            } else {
                in.push_back(y), in.push_back(z);
                if (other) other->push_back(x);
            }
        }
        return in;
    }
    void flip(const QSet<int> &ids) {  // what's inside out
        for (Tri &t : all) {
            if (!ids.contains(t.id)) continue;
            std::swap(t.c[1], t.c[2]);
            for (Corner &c : t.c) c.n = c.n * -1;
        }
    }
    // a round hole, in what's further to the front than zFrom
    void hole(float x, float y, float r, float zFrom) {
        Soup in, rest;
        for (const Tri &t : all) (t.mid().z > zFrom && std::hypot(t.mid().x - x, t.mid().y - y) < r * 1.5f ? in : rest).push_back(t);
        for (int i = 0; i < 64; ++i) {
            const float a = float(i) * float(M_PI) / 32;
            const V3 n{-std::cos(a), -std::sin(a), 0};
            in = split(in, n, dot(n, {x, y, 0}) - r, &rest);
        }
        all.swap(rest);
    }
    void paint(int mat, quint32 hex, float rough = -1) {
        mats[size_t(mat)].colour = rgb(hex);
        if (rough >= 0) mats[size_t(mat)].rough = rough;
    }
    void paintAll(quint32 hex, float rough = 0.5f) {
        for (size_t i = 0; i < mats.size(); ++i) paint(int(i), hex, rough);
    }
    // another colour for some of it
    Soup coloured(Soup s, quint32 hex, float rough = 0.4f) {
        Glb::Material m;
        m.colour = rgb(hex);
        m.rough = rough;
        mats.push_back(m);
        for (Tri &t : s) t.mat = int(mats.size()) - 1;
        return s;
    }

    // Fewer triangles: everything within a cell becomes one corner.
    static Soup coarse(const Soup &s, float cell) {
        struct Sum {
            V3 p, n;
            float ao = 0, k = 0;
        };
        const auto where = [&](const V3 &p) { return std::array<int, 3>{int(std::floor(p.x / cell)), int(std::floor(p.y / cell)), int(std::floor(p.z / cell))}; };
        std::map<std::array<int, 3>, Sum> cells;
        for (const Tri &t : s)
            for (const Corner &c : t.c) {
                Sum &x = cells[where(c.p)];
                x.p = x.p + c.p, x.n = x.n + c.n, x.ao += c.ao, x.k += 1;
            }
        Soup out;
        for (const Tri &t : s) {
            const auto a = where(t.c[0].p), b = where(t.c[1].p), c = where(t.c[2].p);
            if (a == b || b == c || a == c) continue;
            Tri q = t;
            for (int k = 0; k < 3; ++k) {
                const Sum &x = cells[where(t.c[k].p)];
                q.c[k] = {x.p * (1 / x.k), unit(x.n), x.ao / x.k};
            }
            out.push_back(q);
        }
        return out;
    }
    static Soup soup(const Mesh &m) {
        Soup out;
        for (size_t t = 0; t + 2 < m.i.size(); t += 3) {
            Tri q;
            for (int k = 0; k < 3; ++k) q.c[k] = {m.v[m.i[t + size_t(k)]].p, unit(m.v[m.i[t + size_t(k)]].n), 1};
            out.push_back(q);
        }
        return out;
    }
    static Soup mirrored(Soup s) {  // left for right
        for (Tri &t : s) {
            std::swap(t.c[1], t.c[2]);
            for (Corner &c : t.c) c.p.x = -c.p.x, c.n.x = -c.n.x;
        }
        return s;
    }
    static Soup moved(Soup s, const V3 &by) {
        for (Tri &t : s)
            for (Corner &c : t.c) c.p = c.p + by;
        return s;
    }

    // ---- how deep everything lies
    static void fine(Soup &s, float most) {
        Soup todo, out;
        todo.swap(s);
        const float m2 = most * most;
        while (!todo.empty()) {
            const Tri t = todo.back();
            todo.pop_back();
            int k = -1;
            float longest = m2;
            for (int e = 0; e < 3; ++e) {
                const V3 d = t.c[(e + 1) % 3].p - t.c[e].p;
                if (dot(d, d) > longest) longest = dot(d, d), k = e;
            }
            if (k < 0) {
                out.push_back(t);
                continue;
            }
            const Corner &a = t.c[k], &b = t.c[(k + 1) % 3];
            Tri x = t, y = t;
            const Corner m{(a.p + b.p) * 0.5f, unit(a.n + b.n), 1};
            x.c[(k + 1) % 3] = m;
            y.c[k] = m;
            todo.push_back(x);
            todo.push_back(y);
        }
        s.swap(out);
    }

    void shade(float most = 3.2f) {
        fine(all, most);
        constexpr int N = 120, S = 600;
        constexpr float R = 130, STEP = 2 * R / S;
        std::vector<float> sum(all.size() * 3, 0), full(all.size() * 3, 0);
        std::atomic<int> next{0};
        std::vector<std::thread> ts;
        std::mutex lock;
        for (unsigned w = 0; w < std::max(1u, std::thread::hardware_concurrency()); ++w)
            ts.emplace_back([&] {
                std::vector<float> z(size_t(S) * S), mySum(sum.size(), 0), myFull(sum.size(), 0);
                for (int d; (d = next++) < N;) {
                    const float h = 1 - (float(d) + 0.5f) * 2 / N, r = std::sqrt(std::fmax(0.0f, 1 - h * h)), a = float(d) * 2.399963f;
                    const V3 dir{r * std::cos(a), r * std::sin(a), h}, u = unit(P3::cross(std::fabs(dir.y) < 0.9f ? V3{0, 1, 0} : V3{1, 0, 0}, dir)), v = P3::cross(dir, u);
                    std::fill(z.begin(), z.end(), -1e9f);
                    for (const Tri &t : all) {
                        float px[3], py[3], pz[3];
                        for (int k = 0; k < 3; ++k) px[k] = (dot(t.c[k].p, u) + R) / STEP, py[k] = (dot(t.c[k].p, v) + R) / STEP, pz[k] = dot(t.c[k].p, dir);
                        const float area = (px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]);
                        if (std::fabs(area) < 1e-9f) continue;
                        const int x0 = std::max(0, int(std::ceil(std::fmin(px[0], std::fmin(px[1], px[2])) - 0.5f))), x1 = std::min(S - 1, int(std::floor(std::fmax(px[0], std::fmax(px[1], px[2])) - 0.5f)));
                        const int y0 = std::max(0, int(std::ceil(std::fmin(py[0], std::fmin(py[1], py[2])) - 0.5f))), y1 = std::min(S - 1, int(std::floor(std::fmax(py[0], std::fmax(py[1], py[2])) - 0.5f)));
                        for (int y = y0; y <= y1; ++y)
                            for (int x = x0; x <= x1; ++x) {
                                const float qx = float(x) + 0.5f, qy = float(y) + 0.5f;
                                const float wa = ((px[1] - qx) * (py[2] - qy) - (px[2] - qx) * (py[1] - qy)) / area, wb = ((px[2] - qx) * (py[0] - qy) - (px[0] - qx) * (py[2] - qy)) / area, wc = 1 - wa - wb;
                                if (wa < 0 || wb < 0 || wc < 0) continue;
                                float &at = z[size_t(y) * S + size_t(x)];
                                at = std::fmax(at, pz[0] * wa + pz[1] * wb + pz[2] * wc);
                            }
                    }
                    for (size_t i = 0; i < all.size(); ++i)
                        for (int k = 0; k < 3; ++k) {
                            const Corner &c = all[i].c[k];
                            const float facing = dot(c.n, dir);
                            if (facing <= 0.02f) continue;
                            const V3 p = c.p + c.n * 0.5f;
                            const int x = int((dot(p, u) + R) / STEP), y = int((dot(p, v) + R) / STEP);
                            myFull[i * 3 + size_t(k)] += facing;
                            if (x < 0 || y < 0 || x >= S || y >= S || z[size_t(y) * S + size_t(x)] < dot(p, dir) + 0.45f) mySum[i * 3 + size_t(k)] += facing;
                        }
                }
                const std::lock_guard l(lock);
                for (size_t i = 0; i < sum.size(); ++i) sum[i] += mySum[i], full[i] += myFull[i];
            });
        for (auto &t : ts) t.join();
        for (size_t i = 0; i < all.size(); ++i)
            for (int k = 0; k < 3; ++k) all[i].c[k].ao = full[i * 3 + size_t(k)] > 0 ? clamp(0.1f + 0.95f * std::pow(sum[i * 3 + size_t(k)] / full[i * 3 + size_t(k)], 0.8f), 0, 1) : 0.4f;
    }

    // ---- what's hit first from somewhere
    struct Hit {
        V3 p, n;
        bool there = false;
    };
    static Hit hit(const Soup &s, const V3 &from, const V3 &dir) {
        Hit h;
        float best = 1e9f;
        for (const Tri &t : s) {
            const V3 e1 = t.c[1].p - t.c[0].p, e2 = t.c[2].p - t.c[0].p, q = P3::cross(dir, e2);
            const float det = dot(e1, q);
            if (std::fabs(det) < 1e-12f) continue;
            const V3 w = from - t.c[0].p;
            const float u = dot(w, q) / det;
            if (u < 0 || u > 1) continue;
            const V3 r = P3::cross(w, e1);
            const float v = dot(dir, r) / det;
            if (v < 0 || u + v > 1) continue;
            const float d = dot(e2, r) / det;
            if (d < 0 || d > best) continue;
            best = d;
            h = {from + dir * d, unit(t.c[0].n * (1 - u - v) + t.c[1].n * u + t.c[2].n * v), true};
        }
        return h;
    }
    Hit front(float x, float y) const { return hit(all, {x, y, 200}, {0, 0, -1}); }

    // ---- what comes out
    QJsonObject base(const char *kind, int bit, const V3 &at) const { return {{"kind", QLatin1String(kind)}, {"bit", bit}, {"at", arr(at)}}; }
    static QJsonArray arr(const V3 &v) {
        const auto r = [](float x) { return std::round(double(x) * 1000) / 1000; };
        return {r(v.x), r(v.y), r(v.z)};
    }
    void emitPart(QJsonObject about, const Soup &s, const V3 &at) {
        std::map<int, Soup> by;
        for (const Tri &t : s) by[t.mat].push_back(t);
        bool first = true;
        for (const auto &[mat, tris] : by) {
            PackedPart p;
            const Glb::Material &m = mats[size_t(mat)];
            p.about = about;
            if (!first) p.about.remove(QStringLiteral("labels"));
            first = false;
            const auto in = [](float v) { return clamp(v, 0.012f, 0.82f); };
            p.about["colour"] = arr({in(m.colour.x), in(m.colour.y), in(m.colour.z)});
            const float smooth = 1 - clamp(m.rough, 0, 1);
            p.about["gloss"] = std::round(double(9 + 60 * smooth * smooth));
            p.about["shine"] = std::round(double(0.07f + 0.3f * smooth + 0.15f * m.metal) * 100) / 100;
            if (m.glow > 0) p.about["glow"] = double(m.glow);
            std::map<std::array<int, 7>, quint32> at7;
            for (const Tri &t : tris)
                for (const Corner &c : t.c) {
                    const V3 q = c.p - at;
                    const std::array<int, 7> k{qRound(q.x * 2000), qRound(q.y * 2000), qRound(q.z * 2000), qRound(c.n.x * 60), qRound(c.n.y * 60), qRound(c.n.z * 60), qRound(c.ao * 60)};
                    const auto it = at7.find(k);
                    if (it != at7.end()) {
                        p.i.push_back(it->second);
                        continue;
                    }
                    at7[k] = quint32(p.v.size());
                    p.i.push_back(quint32(p.v.size()));
                    p.v.push_back({q, c.n, c.ao});
                }
            out.parts.push_back(std::move(p));
        }
    }
    // A label on a part: where a line from in front of it hits.
    static QJsonArray labels(int bit, const Print &pr, const Soup &s, const V3 &at) {
        if (pr.size <= 0) return {};
        const V3 d = unit(pr.dir), c = at + pr.at;
        const Hit h = hit(s, c + d * 120, d * -1);
        if (!h.there) {
            qWarning("a label misses its part");
            return {};
        }
        const V3 n = unit(h.n + d * 1.5f), u = unit(P3::cross({0, 1, -1}, n)), v = P3::cross(n, u);  // upright from the front and from above
        return {QJsonObject{{"bit", bit}, {"at", arr(h.p + n * 0.15f - at)}, {"u", arr(u)}, {"v", arr(v)}, {"size", double(pr.size)}}};
    }
    void fixed(const Soup &s, float grid = -1) {
        QJsonObject o = base("fixed", -1, {});
        if (grid >= 0) o["grid"] = double(grid);
        emitPart(o, s, {});
    }
    void button(int bit, const Soup &s, const Print &pr = {}, const V3 &axis = {0, 0, -1}, float travel = 0.9f, float grid = -1) {
        if (s.empty()) return;
        V3 lo, hi;
        box(s, &lo, &hi);
        const V3 at = (lo + hi) * 0.5f;
        QJsonObject o = base("button", bit, at);
        o["axis"] = arr(unit(axis));
        // it mustn't sink into what's around it
        const V3 in = unit(axis);
        const Hit top = hit(s, at - in * 120, in), under = hit(all, at - in * 120, in);
        if (top.there && under.there)
            if (const float out = dot(under.p - top.p, in); out > 0) travel = std::fmin(travel, std::fmax(0.15f, out * 0.5f));
        o["travel"] = double(travel);
        if (grid >= 0) o["grid"] = double(grid);
        o["labels"] = labels(bit, pr, s, at);
        emitPart(o, s, at);
    }
    void stick(int bit, const Soup &s, float depth, float turn = 0.3f) {
        V3 lo, hi;
        box(s, &lo, &hi);
        stickAt(bit, s, {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, hi.z - depth}, turn);
    }
    void stickAt(int bit, const Soup &s, const V3 &at, float turn = 0.3f) {
        QJsonObject o = base("stick", bit, at);
        o["travel"] = double(turn);
        emitPart(o, s, at);
    }
    // turns about a line from left to right, somewhere in its box
    void trigger(int bit, const Soup &s, float up, float front, const Print &pr, float turn = 0.26f) {
        V3 lo, hi;
        box(s, &lo, &hi);
        const V3 at{(lo.x + hi.x) * 0.5f, lo.y + (hi.y - lo.y) * up, lo.z + (hi.z - lo.z) * front};
        QJsonObject o = base("trigger", bit, at);
        o["travel"] = double(turn);
        o["labels"] = labels(bit, pr, s, at);
        emitPart(o, s, at);
    }
    void cross(const Soup &s, float turn = 0.09f) {
        V3 lo, hi;
        box(s, &lo, &hi);
        const V3 at = (lo + hi) * 0.5f;
        QJsonObject o = base("cross", -1, at);
        o["travel"] = double(turn);
        emitPart(o, s, at);
    }
    void print(int bit, float x, float y, float size) {  // on what doesn't move
        const Hit h = front(x, y);
        if (!h.there) return;
        const V3 u = unit(P3::cross({0, 1, 0}, h.n)), v = P3::cross(h.n, u);
        PackedPart p;  // has to have a shape: a tiny one
        Soup s = disc(x, y, 0.25f, 0.02f);
        QJsonObject o = base("fixed", -1, {});
        o["grid"] = 0;
        o["labels"] = QJsonArray{QJsonObject{{"bit", bit}, {"at", arr(h.p + h.n * 0.1f)}, {"u", arr(u)}, {"v", arr(v)}, {"size", double(size)}, {"lit", false}}};
        emitPart(o, coloured(s, 0x101113), {});
    }
    // something round, or longer than wide, that lies on the surface
    Soup disc(float x, float y, float r, float high, float longer = 0, float turned = 0, float bend = 0.35f) const { return disc(front(x, y), r, high, longer, turned, bend); }
    // in the place of what's there
    Soup instead(const QSet<int> &ids, float r, float high, float longer = 0, float bend = 0.35f, float lower = 0) {
        const Soup s = take(ids);
        V3 lo, hi;
        box(s, &lo, &hi);
        Hit h = hit(s, {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, 200}, {0, 0, -1});
        if (!h.there) h = {(lo + hi) * 0.5f, {0, 0, 1}, true};
        V3 n;  // which way all of its front faces
        for (const Tri &t : s) {
            const V3 g = P3::cross(t.c[1].p - t.c[0].p, t.c[2].p - t.c[0].p);
            if (unit(g).z > 0.5f) n = n + g;
        }
        h.n = unit(n);
        h.p = h.p - h.n * (high + lower);
        return disc(h, r, high, longer, 0, bend);
    }
    static Soup disc(const Hit &h, float r, float high, float longer, float turned, float bend) {
        const M3 f = frame(h.n);
        const float c = std::cos(turned), s = std::sin(turned);
        const Field shape = [=](const V3 &p) {
            const float px = p.x * c + p.y * s, py = p.y * c - p.x * s;
            const float d = box2(px, py, r + longer, r, r - 0.02f);
            return extrude(d, p.z, high, std::fmin(high, bend + 0.15f));
        };
        const float reach = r + longer + 0.6f;
        const auto m = mesh(shape, {-reach, -reach, -high - 0.6f}, {reach, reach, high + 0.6f}, 0.28f);
        Soup out;
        for (size_t t = 0; t + 2 < m->i.size(); t += 3) {
            Tri q;
            for (int k = 0; k < 3; ++k) {
                const Vertex &v = m->v[m->i[t + size_t(k)]];
                q.c[k] = {f * v.p + h.p, unit(f * v.n), 1};
            }
            out.push_back(q);
        }
        return out;
    }
    void save(const QString &dir, const QString &as, const QJsonObject &credit, float size, float rest = 0.36f, const V3 &middle = {}, float grid = -1) {
        fixed(all, grid);
        out.about = credit;
        out.about["size"] = double(size);
        out.about["rest"] = double(rest);
        out.about["middle"] = arr(middle);
        std::stable_sort(out.parts.begin(), out.parts.end(), [](const PackedPart &a, const PackedPart &b) { return a.v.size() > b.v.size(); });
        const QByteArray b = pack(out);
        QFile f(dir + QLatin1Char('/') + as + QStringLiteral(".kpad"));
        if (!f.open(QIODevice::WriteOnly) || f.write(b) != b.size()) qFatal("can't write %s", qPrintable(f.fileName()));
        size_t tris = 0;
        for (const PackedPart &p : out.parts) tris += p.i.size() / 3;
        qInfo("%-12s %3d parts %7d triangles %6d KB", qPrintable(as), int(out.parts.size()), int(tris), int(b.size() / 1024));
        QString why;
        if (!load(b, &why)) qFatal("can't be read again: %s", qPrintable(why));
    }

    QString key;
    Soup all;
    std::vector<Glb::Material> mats;
    Packed out;
};

static QJsonObject credit(const char *title, const char *author, const char *url) {
    return {{"title", QString::fromUtf8(title)}, {"author", QString::fromUtf8(author)}, {"url", QLatin1String(url)}, {"licence", QStringLiteral("CC BY 4.0")}};
}

static const V3 PRESS{0, -0.8f, -0.45f};  // a shoulder button goes this way

// ------------------------------------------------------------------------------------------------ the controllers
static void ps4(const QString &from, const QString &to) {
    Conv k(from + "/dualshoke_4.glb", "x,y,z", 162);
    k.key = "ps4";
    k.drop({12, 13, 16, 17, 18, 19, 20, 21, 22, 23, 28, 33, 36, 37});  // letters and signs
    k.shade();
    k.button(Pads::Touch, k.take({0}), {}, {0, 0, -1}, 0.5f, 3);
    k.trigger(Pads::LT, k.take({3}), 0.85f, 0.95f, {4.2f, {0, 0, 0}, {0, 1, 0.1f}});
    k.trigger(Pads::RT, k.take({2}), 0.85f, 0.95f, {4.2f, {0, 0, 0}, {0, 1, 0.1f}});
    k.button(Pads::LB, k.take({9}), {3.6f, {0, 0, 0}, {0, 0.7f, 0.7f}}, PRESS);
    k.button(Pads::RB, k.take({6}), {3.6f, {0, 0, 0}, {0, 0.7f, 0.7f}}, PRESS);
    k.stick(Pads::LS, k.take({4}), 15);
    k.stick(Pads::RS, k.take({5}), 15);
    k.button(Pads::Back, k.take({8}), {}, {0, 0, -1}, 0.5f);
    k.button(Pads::Start, k.take({7}), {}, {0, 0, -1}, 0.5f);
    k.button(Pads::Guide, k.take({10}), {1.9f}, {0, 0, -1}, 0.5f);
    const Soup y = k.take({14});  // the others have their signs cut out of them
    k.button(Pads::B, Conv::moved(y, {11.3f, -11.7f, -0.1f}), {5.2f});
    k.button(Pads::A, Conv::moved(y, {0, -21.9f, 0}), {5.2f});
    k.button(Pads::Y, y, {5.2f});
    k.button(Pads::X, k.take({15}), {5.2f});
    k.button(Pads::Up, k.take({27}));
    k.button(Pads::Down, k.take({26}));
    k.button(Pads::Left, k.take({25}));
    k.button(Pads::Right, k.take({24}));
    k.save(to, "ps4", credit("DualShoke 4", "YarikLegendary", "https://sketchfab.com/3d-models/dualshoke-4-fa268afa470744fabd87c478f88fc605"), 82, 0.4f);
}

static void ps5(const QString &from, const QString &to, bool edge) {
    Conv k(from + "/ps5_controller.glb", "x,y,z", 160);
    k.key = edge ? "ps5edge" : "ps5";
    k.drop({9, 10, 13, 14, 26, 27, 28, 29, 34, 35, 36, 37, 23, 64});
    k.shade();
    k.button(Pads::Touch, k.take({4, 22}), {}, {0, 0, -1}, 0.5f, 3);
    k.trigger(Pads::LT, k.take({11}), 0.85f, 0.9f, {4.2f, {0, 0, 0}, {0, 1, 0.1f}});
    k.trigger(Pads::RT, k.take({12}), 0.85f, 0.9f, {4.2f, {0, 0, 0}, {0, 1, 0.1f}});
    k.button(Pads::LB, k.take({25}), {3.6f, {0, 0, 0}, {0, 0.7f, 0.7f}}, PRESS);
    k.button(Pads::RB, k.take({24}), {3.6f, {0, 0, 0}, {0, 0.7f, 0.7f}}, PRESS);
    k.stick(Pads::LS, k.take({5}), 15);
    k.stick(Pads::RS, k.take({6}), 15);
    k.button(Pads::Y, k.take({16}), {5.2f});
    k.button(Pads::B, k.take({15}), {5.2f});
    k.button(Pads::A, k.take({18}), {5.2f});
    k.button(Pads::X, k.take({17}), {5.2f});
    k.button(Pads::Up, k.take({42, 52, 32}));
    k.button(Pads::Right, k.take({39, 51, 33}));
    k.button(Pads::Down, k.take({41, 50, 31}));
    k.button(Pads::Left, k.take({43, 49, 30, 38, 40}));
    k.button(Pads::Back, k.take({57}), {}, {0, 0, -1}, 0.5f);
    k.button(Pads::Start, k.take({58}), {}, {0, 0, -1}, 0.5f);
    k.button(Pads::Guide, k.coloured(k.instead({48}, 4.9f, 1.6f, 1.6f, 0.35f, -1.9f), 0x17181a), {2.8f}, {0, 0, -1}, 0.5f);
    k.button(Pads::Mute, k.take({19, 60}), {}, {0, 0, -1}, 0.5f);
    if (edge) {  // the same, with a button below each stick and two levers behind
        for (const float s : {-1.f, 1.f}) {
            k.button(s < 0 ? Pads::P1 : Pads::P2, k.coloured(k.disc(s * 25.4f, -13.4f, 1.3f, 0.9f, 2.8f, s * 0.1f), 0x17181a), {}, {0, 0, -1}, 0.5f, 0);
            const Conv::Hit h = Conv::hit(k.all, {s * 29, -4, -120}, {0, 0, 1});
            if (!h.there) qFatal("no back");
            const V3 n = h.n, u = unit(P3::cross({0, 1, 0}, n)), v = P3::cross(n, u);
            const Field f = [=](const V3 &p) {
                const V3 q = p - h.p;
                return extrude(box2(dot(q, u), dot(q, v), 4.6f, 10, 4), dot(q, n), 2.2f, 1);
            };
            k.button(s < 0 ? Pads::P3 : Pads::P4, k.coloured(Conv::soup(*mesh(f, h.p - V3{13, 13, 13}, h.p + V3{13, 13, 13}, 0.35f)), 0x6b6d72), {}, n * -1, 0.7f, 2.4f);
        }
    }
    k.save(to, k.key, credit("PS5 Controller", "Taohid Animation", "https://sketchfab.com/3d-models/ps5-controller-b7bb9c5102a04cb0b1966c6d02bad7d6"), 82, 0.4f);
}

static void ps3(const QString &from, const QString &to) {
    Conv k(from + "/playstation_3_dualshock.glb", "x,-z,y", 157);
    k.key = "ps3";
    k.takeIf([&](const Tri &t) { return t.mat == 14 || t.mat == 16; });  // what's written on it
    k.drop({38, 61, 64, 71, 39, 44, 47, 73, 74, 76});
    k.turn(M3::z(-0.026f));  // it lies a little askew
    k.paintAll(0x1d1e20, 0.5f);
    k.shade();
    // L1, L2, R1 and R2 are only drawn on it: plates over them
    for (const float s : {-1.f, 1.f}) {
        const auto plate = [&](const V3 &at, const V3 &from3, float w, float h) {
            const V3 d = unit(from3);
            const Conv::Hit hit = Conv::hit(k.all, at + d * 60, d * -1);
            if (!hit.there) qFatal("no shoulder");
            const V3 n = unit(hit.n + d), u = unit(P3::cross({0, 1, -1}, n)), v = P3::cross(n, u);
            const Field f = [=](const V3 &p) {
                const V3 q = p - hit.p;
                return extrude(box2(dot(q, u), dot(q, v), w, h, 2.2f), dot(q, n), 1.6f, 0.7f);
            };
            const float r = std::fmax(w, h) + 3;
            return k.coloured(Conv::soup(*mesh(f, hit.p - V3{r, r, r}, hit.p + V3{r, r, r}, 0.35f)), 0x17181a);
        };
        const Soup one = plate({s * 45, 41, 30.5f}, {0, 0.75f, 0.65f}, 9.4f, 4.2f), two = plate({s * 45, 47, 17}, {0, 1, 0.25f}, 10, 8);
        k.button(s < 0 ? Pads::LB : Pads::RB, one, {3.4f, {}, {0, 0.75f, 0.65f}}, {0, -0.75f, -0.65f}, 0.7f, 0);
        k.trigger(s < 0 ? Pads::LT : Pads::RT, two, 1, 1, {4.2f, {0, 0, -4}, {0, 1, 0.25f}}, 0.12f);
    }
    k.stick(Pads::LS, k.take({19, 22, 29, 55, 80}), 15);
    k.stick(Pads::RS, k.take({18, 21, 28, 60}), 15);
    k.button(Pads::Up, k.take({43}));
    k.button(Pads::Left, k.take({40}));
    k.button(Pads::Right, k.take({41}));
    k.button(Pads::Down, k.take({42}));
    k.button(Pads::Y, k.take({11}), {5.2f});
    k.button(Pads::B, k.take({12}), {5.2f});
    k.button(Pads::A, k.take({13}), {5.2f});
    k.button(Pads::X, k.take({14}), {5.2f});
    k.button(Pads::Guide, k.take({16}), {2.8f}, {0, 0, -1}, 0.5f);
    k.button(Pads::Back, k.take({24}), {}, {0, 0, -1}, 0.5f);
    k.button(Pads::Start, k.take({20}), {}, {0, 0, -1}, 0.5f);
    k.save(to, "ps3", credit("Playstation 3 dualshock", "BayBird", "https://sketchfab.com/3d-models/playstation-3-dualshock-1608fc9924344b529d71a66f2560fcd3"), 83, 0.25f);
}

static void xboxOne(const QString &from, const QString &to, bool series) {
    Conv k(from + "/xbox_one_controller_free.glb", "x,y,z", 153);
    k.key = series ? "xboxseries" : "xboxone";
    k.drop({6, 8, 9, 10, 11, 12, 13, 14, 15});
    k.paint(3, series ? 0x2a2b2e : 0xd9dadc, 0.6f);
    k.shade();
    // the bumpers, the triggers and the bar between them are one piece
    Soup top = k.take({5}), bar, low, other;
    const Soup left = Conv::split(top, {-1, 0, 0}, 17.5f, &other), right = Conv::split(other, {1, 0, 0}, 17.5f, &bar);
    Soup lt, rt;
    const V3 cut = unit({0, 0.25f, 1});
    const Soup lb = Conv::split(left, cut, 10.2f, &lt), rb = Conv::split(right, cut, 10.2f, &rt);
    k.all += bar;
    k.button(Pads::LB, lb, {3.8f, {0, 0, 0}, {0, 0.7f, 0.8f}}, PRESS);
    k.button(Pads::RB, rb, {3.8f, {0, 0, 0}, {0, 0.7f, 0.8f}}, PRESS);
    k.trigger(Pads::LT, lt, 0.8f, 0.9f, {4.4f, {0, 0, -4}, {0, 1, 0}});
    k.trigger(Pads::RT, rt, 0.8f, 0.9f, {4.4f, {0, 0, -4}, {0, 1, 0}});
    k.stick(Pads::LS, k.take({1}), 13);
    k.stick(Pads::RS, k.take({2}), 13);
    k.button(Pads::Back, k.take({4}), {}, {0, 0, -1}, 0.5f);
    k.button(Pads::Start, k.take({3}), {}, {0, 0, -1}, 0.5f);
    k.cross(k.take({7}));
    k.button(Pads::Y, k.take({18}), {5.4f});
    k.button(Pads::X, k.take({19}), {5.4f});
    k.button(Pads::B, k.take({16}), {5.4f});
    k.button(Pads::A, k.take({17}), {5.4f});
    k.button(Pads::Guide, k.coloured(k.disc(0, 37.3f, 6.2f, 0.9f), 0x101113), {}, {0, 0, -1}, 0.5f, 2.4f);
    if (series) k.fixed(k.coloured(k.disc(0, 10.5f, 1.7f, 0.6f, 1.7f), 0x101113));
    k.save(to, k.key, credit("Xbox One Controller Free", "paxillop", "https://sketchfab.com/3d-models/xbox-one-controller-free-97fb54c001f84a6896b6ce8eb7a1814d"), 79, 0.38f);
}

static void elite(const QString &from, const QString &to) {
    Conv k(from + "/xbox_elite_2.glb", "x,-z,y", 153);
    k.key = "xboxelite";
    k.drop({3, 4, 5, 8, 9, 25, 34, 35, 36, 37, 38, 39, 40, 41, 46, 47, 31});
    k.shade();
    for (const auto &x : {std::tuple{int(Pads::LS), 1, 19, V3{-40, 19.1f, 14}}, {int(Pads::RS), 0, 20, V3{20.3f, -5.1f, 14}}}) {
        Soup s = Conv::coarse(k.take({std::get<1>(x)}), 0.5f);
        s += k.take({std::get<2>(x)});
        k.stickAt(std::get<0>(x), s, std::get<3>(x));
    }
    k.button(Pads::LB, k.take({10}), {3.8f, {4, 0, 0}, {0, 0.75f, 0.7f}}, PRESS);
    k.button(Pads::RB, k.take({11}), {3.8f, {-4, 0, 0}, {0, 0.75f, 0.7f}}, PRESS);
    k.trigger(Pads::LT, k.take({13}), 0.8f, 0.95f, {4.4f, {0, 0, -2}, {0, 1, 0.1f}});
    k.trigger(Pads::RT, k.take({12}), 0.8f, 0.95f, {4.4f, {0, 0, -2}, {0, 1, 0.1f}});
    k.cross(k.take({14}));
    // its round buttons have eight corners
    k.button(Pads::Back, k.coloured(k.instead({68}, 4.85f, 1.4f), 0x17181a), {}, {0, 0, -1}, 0.5f);
    k.button(Pads::Start, k.coloured(k.instead({67}, 4.85f, 1.4f), 0x17181a), {}, {0, 0, -1}, 0.5f);
    const std::tuple<int, int, int> face[] = {{Pads::A, 51, 61}, {Pads::B, 52, 66}, {Pads::X, 53, 65}, {Pads::Y, 54, 64}};
    for (const auto &[bit, cover, inside] : face) {
        k.drop({inside});
        k.button(bit, k.coloured(k.instead({cover}, 6.5f, 2.6f, 0, 1.1f), 0x17181a), {5.4f});
    }
    k.button(Pads::Guide, k.coloured(k.instead({23}, 6.8f, 1.2f, 0, 0.35f, -0.6f), 0x101113), {}, {0, 0, -1}, 0.5f, 2.4f);
    k.save(to, "xboxelite", credit("XBOX ELITE 2", "Vrah (Wee.Patt)", "https://sketchfab.com/3d-models/xbox-elite-2-8a9ef66d68be4fb9a1f320ce716a2017"), 80, 0.38f);
}

static void x360(const QString &from, const QString &to) {
    Conv k(from + "/xbox_360_controller.glb", "x,-z,y", 154);
    k.key = "xbox360";
    k.paintAll(0xd6d7d9, 0.6f);
    k.shade();
    const quint32 dark = 0x2a2b2e, grey = 0x6b6d72;
    k.stick(Pads::LS, k.coloured(k.take({2}), dark), 14);
    k.stick(Pads::RS, k.coloured(k.take({3}), dark), 14);
    k.cross(k.coloured(k.take({1}), grey));
    k.button(Pads::LB, k.coloured(k.take({4}), dark), {3.8f, {0, 0, 0}, {0, 0.7f, 0.8f}}, PRESS);
    k.button(Pads::RB, k.coloured(k.take({5}), dark), {3.8f, {0, 0, 0}, {0, 0.7f, 0.8f}}, PRESS);
    k.trigger(Pads::LT, k.coloured(k.take({7}), dark), 0.8f, 0.95f, {4.2f, {0, 0, 0}, {0, 1, 0.1f}});
    k.trigger(Pads::RT, k.coloured(k.take({6}), dark), 0.8f, 0.95f, {4.2f, {0, 0, 0}, {0, 1, 0.1f}});
    k.button(Pads::Guide, k.coloured(k.take({9}), 0xb9bbbf), {}, {0, 0, -1}, 0.5f, 2.4f);
    k.button(Pads::Back, k.coloured(k.take({13}), grey), {}, {0, 0, -1}, 0.5f);
    k.button(Pads::Start, k.coloured(k.take({14}), grey), {}, {0, 0, -1}, 0.5f);
    k.button(Pads::Y, k.coloured(k.take({16}), 0xc8a22c), {5.6f});
    k.button(Pads::B, k.coloured(k.take({15}), 0xb43a34), {5.6f});
    k.button(Pads::A, k.coloured(k.take({18}), 0x4f9a41), {5.6f});
    k.button(Pads::X, k.coloured(k.take({17}), 0x3b62b5), {5.6f});
    k.all += k.coloured(k.take({8, 11, 12, 10}), grey);
    k.save(to, "xbox360", credit("Xbox 360 Controller", "Harpiart", "https://sketchfab.com/3d-models/xbox-360-controller-08bb78e6d7344a5cbf339123bd138966"), 87, 0.4f, {0, 5, 0});
}

static void joyCon(const QString &from, const QString &to, bool left) {
    Conv k(from + "/nintendo_switch_console.glb", "-x,y,-z", 239);
    k.key = left ? "joyconl" : "joyconr";
    const float s = left ? -1.f : 1.f;
    k.takeIf([&](const Tri &t) { return t.mid().x * s < 86; });  // the console
    if (left) k.flip({11, 13});
    else k.drop({62, 65, 47, 69});
    V3 lo, hi;
    box(k.all, &lo, &hi);
    const V3 mid{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
    for (Tri &t : k.all)
        for (Corner &c : t.c) c.p = c.p - mid;
    k.shade(2.2f);
    const V3 in{left ? 0.4f : -0.4f, -0.85f, -0.1f};
    if (left) {
        k.stick(Pads::LS, k.take({3, 21, 23}), 10, 0.34f);
        k.button(Pads::LB, k.take({9}), {}, in, 0.7f, 2.4f);
        k.button(Pads::LT, k.take({11}), {}, in, 1.1f, 2.4f);
        k.button(Pads::Back, k.take({19}));
        k.button(Pads::Share, k.take({12}), {}, {0, 0, -1}, 0.5f);
        k.button(Pads::Up, k.coloured(k.instead({18}, 4.0f, 1.3f, 0, 0.6f), 0x17181a), {3.6f});
        k.button(Pads::Down, k.coloured(k.instead({15}, 4.0f, 1.3f, 0, 0.6f), 0x17181a), {3.6f});
        k.button(Pads::Left, k.coloured(k.instead({16}, 4.0f, 1.3f, 0, 0.6f), 0x17181a), {3.6f});
        k.button(Pads::Right, k.coloured(k.instead({17}, 4.0f, 1.3f, 0, 0.6f), 0x17181a), {3.6f});
    } else {
        k.stick(Pads::RS, k.take({2, 20, 24}), 10, 0.34f);
        k.button(Pads::RB, k.take({10}), {}, in, 0.7f, 2.4f);
        k.button(Pads::RT, k.take({6}), {}, in, 1.1f, 2.4f);
        k.button(Pads::Start, k.take({7}));
        k.button(Pads::Guide, k.take({22, 35, 36}), {}, {0, 0, -1}, 0.5f);
        k.button(Pads::Y, k.take({40}), {3.6f});
        k.button(Pads::B, k.take({38}), {3.6f});
        k.button(Pads::A, k.take({39}), {3.6f});
        k.button(Pads::X, k.take({37}), {3.6f});
    }
    // SL and SR are on the rail, towards the console
    for (const int up : {1, -1}) {
        const V3 from3{left ? 60.f : -60.f, float(up) * 13, 0};
        const Conv::Hit h = Conv::hit(k.all, from3, {left ? -1.f : 1.f, 0, 0});
        if (!h.there) qFatal("no rail");
        const Field f = [&](const V3 &p) { return roundBox(p - h.p, {0.9f, 4.4f, 1.1f}, 0.8f); };
        const auto m = mesh(f, h.p - V3{2, 6, 2}, h.p + V3{2, 6, 2}, 0.25f);
        Soup b;
        for (size_t t = 0; t + 2 < m->i.size(); t += 3) {
            Tri q;
            for (int c = 0; c < 3; ++c) q.c[c] = {m->v[m->i[t + size_t(c)]].p, m->v[m->i[t + size_t(c)]].n, 1};
            b.push_back(q);
        }
        // on the left one SL is above, on the right one below
        k.button((up > 0) == left ? Pads::P1 : Pads::P2, k.coloured(b, 0x2b2c30), {}, {left ? -1.f : 1.f, 0, 0}, 0.5f);
    }
    k.save(to, k.key, credit("Nintendo Switch Console", "eltayerkebulan", "https://sketchfab.com/3d-models/nintendo-switch-console-433f1c9eb2a14c9da8c5835e4f35714e"), 80, 0.2f, {}, 3.4f);
}

static void switchPro(const QString &from, const QString &to) {
    Conv k(from + "/nintendo_switch_pro_controller.glb", "x,y,z", 152);
    k.key = "switchpro";
    k.smooth({-46.5f, -24, -17.5f}, 10, 12000);  // a sign that's engraved on the back
    k.paintAll(0x3a3b3f, 0.55f);
    k.shade(6);
    // it's all one piece: cut by where things are
    const quint32 dark = 0x17181a;
    const Soup whole = k.all;
    k.all = Conv::coarse(k.all, 0.85f);
    const auto round = [&](float x, float y, float r) {
        Soup s;
        for (const Tri &t : whole)
            if (const V3 m = t.mid(); m.z > 6 && std::hypot(m.x - x, m.y - y) < r) s.push_back(t);
        return s;
    };
    const std::tuple<int, float, float> sticks[] = {{Pads::LS, -41.4f, 22.3f}, {Pads::RS, 19.4f, 1.4f}};
    for (const auto &[bit, x, y] : sticks) {
        Soup s = round(x, y, 9.3f);
        V3 lo, hi;
        box(s, &lo, &hi);
        Soup low;
        s = Conv::split(s, {0, 0, 1}, hi.z - 6, &low);
        const float z = hi.z - 6.5f;
        // its neck, down into the body, and the floor there
        const Field neck = [=](const V3 &p) { return std::fmax(std::hypot(p.x - x, p.y - y) - 4.6f, std::fabs(p.z - z + 2.5f) - 3.5f); };
        const Field cap = [=](const V3 &p) { return std::fmax(std::hypot(p.x - x, p.y - y) - 8.9f, std::fabs(p.z - z) - 0.5f); };
        const Field both = [=](const V3 &p) { return std::fmin(neck(p), cap(p)); };
        Soup more = Conv::soup(*mesh(both, {x - 11, y - 11, z - 8}, {x + 11, y + 11, z + 3}, 0.4f));
        s = Conv::coarse(s, 0.45f);
        s += more;
        k.stickAt(bit, k.coloured(s, dark, 0.6f), {x, y, hi.z - 13}, 0.3f);
        k.hole(x, y, 10.4f, 6);
        const Field floor = [=](const V3 &p) { return std::fmax(std::hypot(p.x - x, p.y - y) - 10.8f, std::fabs(p.z - z + 5.2f) - 0.6f); };
        k.fixed(k.coloured(Conv::soup(*mesh(floor, {x - 13, y - 13, z - 8}, {x + 13, y + 13, z - 2}, 0.4f)), dark, 0.7f), 0);
    }
    const std::tuple<int, float, float> face[] = {{Pads::Y, 39.2f, 32.2f}, {Pads::X, 27.4f, 21.9f}, {Pads::B, 51.9f, 22.2f}, {Pads::A, 39.3f, 12.0f}};
    for (const auto &[bit, x, y] : face) k.button(bit, k.coloured(k.disc(x, y, 6.1f, 1.5f, 0, 0, 0.9f), dark), {5.6f});
    k.button(Pads::Back, k.coloured(k.disc(-19.2f, 33.5f, 3.3f, 1.0f), dark), {4.4f}, {0, 0, -1}, 0.5f);
    k.button(Pads::Start, k.coloured(k.disc(19.2f, 33.4f, 3.3f, 1.0f), dark), {4.4f}, {0, 0, -1}, 0.5f);
    k.button(Pads::Guide, k.coloured(k.disc(11.9f, 22.2f, 3.4f, 1.0f), dark), {}, {0, 0, -1}, 0.5f);
    {
        const Conv::Hit h = k.front(-11.9f, 22.2f);
        const Field f = [=](const V3 &p) { return roundBox(p - h.p, {3, 3, 0.9f}, 0.6f); };
        k.button(Pads::Share, k.coloured(Conv::soup(*mesh(f, h.p - V3{4, 4, 2}, h.p + V3{4, 4, 2}, 0.25f)), dark), {}, {0, 0, -1}, 0.5f);
        const Conv::Hit d = k.front(-20.8f, 1.6f);
        const M3 fr = frame(d.n);
        const M3 back{{fr.a.x, fr.b.x, fr.c.x}, {fr.a.y, fr.b.y, fr.c.y}, {fr.a.z, fr.b.z, fr.c.z}};
        const Field x = [=](const V3 &q) {
            const V3 p = back * (q - d.p);
            return extrude(std::fmin(box2(p.x, p.y, 10.4f, 3.5f, 0.8f), box2(p.x, p.y, 3.5f, 10.4f, 0.8f)), p.z, 1.6f, 0.6f);
        };
        k.cross(k.coloured(Conv::soup(*mesh(x, d.p - V3{12, 12, 6}, d.p + V3{12, 12, 6}, 0.35f)), dark));
    }
    for (const float s : {-1.f, 1.f}) {
        Soup rest, b = k.all;
        const auto cut = [&](const V3 &n, float d) {
            const V3 u = unit(n);
            b = Conv::split(b, u, d / length(n), &rest);
        };

        cut({s * 0.236f, 1, -0.2f}, 40 + 0.236f * 59);
        cut({0, 0, -1}, -12.4f);
        cut({s, 0, 0.53f}, 28.4f);
        Soup z, bumper = Conv::split(b, {0, 0, 1}, 0.6f, &z);
        k.all = rest;
        // the trigger reaches further down behind
        b = k.all, rest.clear();
        cut({0, 0, -1}, -0.6f);
        cut({s * 0.236f, 1, -0.5f}, 40.5f + 0.236f * 59);
        cut({s, 0, 0.2f}, 31);
        k.all = rest;
        z += b;
        k.button(s < 0 ? Pads::LB : Pads::RB, k.coloured(bumper, 0x2b2c30), {3.8f, {0, 0, 0}, {0, 0.9f, 0.45f}}, PRESS, 0.7f, 3);
        k.trigger(s < 0 ? Pads::LT : Pads::RT, k.coloured(z, 0x2b2c30), 0.6f, 0.95f, {4.2f, {0, 0, -4}, {0, 1, 0}}, 0.1f);
    }
    k.save(to, "switchpro", credit("Nintendo Switch Pro Controller", "wdwadwadawfef4tr454feewdf", "https://sketchfab.com/3d-models/nintendo-switch-pro-controller-7b739b6bde5445e3ba4b861ed84fdfdf"), 79, 0.36f);
}

static void gameCube(const QString &from, const QString &to, bool forSwitch) {
    Conv k(from + "/nintendo_gamecube_controller.glb", "x,y,z", 140);
    k.key = forSwitch ? "gamecubeswitch" : "gamecube";
    const quint32 shell = forSwitch ? 0x232326 : 0x4b3f94, grey = forSwitch ? 0x9a9ca2 : 0xb9bbc2;
    k.paintAll(shell, 0.5f);
    k.shade();
    k.stick(Pads::LS, k.coloured(k.take({2}), grey), 13, 0.28f);
    // the C-stick and its eight-sided bowl are one piece
    Soup c = k.take({6}), bowl;
    V3 lo, hi;
    box(c, &lo, &hi);
    const V3 mid = (lo + hi) * 0.5f;
    for (int i = 0; i < 48; ++i) {
        const float a = float(i) * float(M_PI) / 24;
        const V3 n{-std::cos(a), -std::sin(a), 0};
        c = Conv::split(c, n, dot(n, mid) - 7.2f, &bowl);
    }
    k.all += k.coloured(bowl, 0xd9a520);
    Soup stem = c;
    const Field floor = [=](const V3 &p) { return std::fmax(std::hypot(p.x - mid.x, p.y - mid.y) - 7.6f, std::fabs(p.z - lo.z - 0.6f) - 0.6f); };
    k.fixed(k.coloured(Conv::soup(*mesh(floor, {mid.x - 9, mid.y - 9, lo.z - 1}, {mid.x + 9, mid.y + 9, lo.z + 2}, 0.4f)), 0x8a6a14), 0);
    k.stickAt(Pads::RS, k.coloured(stem, 0xe0ad24), {mid.x, mid.y, hi.z - 12}, 0.26f);
    k.cross(k.coloured(k.take({3}), grey));
    k.button(Pads::A, k.coloured(k.take({13}), 0x2fae8f), {6.4f});
    k.button(Pads::B, k.coloured(k.take({16}), 0xc8362f), {4.2f});
    k.button(Pads::Y, k.coloured(k.take({14}), grey), {4.4f}, {0, 0, -1}, 0.9f, 0);
    k.button(Pads::X, k.coloured(k.take({15}), grey), {4.4f}, {0, 0, -1}, 0.9f, 0);
    const Soup z = k.coloured(k.take({17}), forSwitch ? grey : 0x5a4bb0);
    k.button(Pads::RB, z, {3.8f, {}, {0, 1, 0.35f}}, {0, -1, -0.35f}, 0.7f, 3);
    if (forSwitch) k.button(Pads::LB, Conv::mirrored(z), {3.8f, {}, {0, 1, 0.35f}}, {0, -1, -0.35f}, 0.7f, 3);
    k.trigger(Pads::LT, k.coloured(k.take({5}), grey), 0.4f, 0.95f, {4.2f, {}, {0, 1, 0.1f}}, 0.2f);
    k.trigger(Pads::RT, k.coloured(k.take({4}), grey), 0.4f, 0.95f, {4.2f, {}, {0, 1, 0.1f}}, 0.2f);
    if (forSwitch) {  // Home in the place of Start, and three small ones
        k.button(Pads::Back, k.coloured(k.disc(-9.5f, 27, 2.6f, 1.0f), grey), {3.4f}, {0, 0, -1}, 0.5f);
        k.button(Pads::Start, k.coloured(k.disc(9.5f, 27, 2.6f, 1.0f), grey), {3.4f}, {0, 0, -1}, 0.5f);
        k.button(Pads::Guide, k.coloured(k.take({18}), grey), {}, {0, 0, -1}, 0.5f);
        const Conv::Hit h = k.front(0, 27);
        const Field f = [=](const V3 &p) { return roundBox(p - h.p, {2, 2, 0.9f}, 0.5f); };
        k.button(Pads::Share, k.coloured(Conv::soup(*mesh(f, h.p - V3{3, 3, 2}, h.p + V3{3, 3, 2}, 0.25f)), grey), {}, {0, 0, -1}, 0.5f);
    } else k.button(Pads::Start, k.coloured(k.take({18}), grey), {}, {0, 0, -1}, 0.5f);
    k.save(to, k.key, credit("Nintendo GameCube Controller", "Josevan Danusastra", "https://sketchfab.com/3d-models/nintendo-gamecube-controller-01d506e601b64668b82195e914af54f1"), 75, 0.3f);
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const QStringList a = app.arguments();
    if (a.size() < 3) return 2;
    QDir().mkpath(a[2]);
    const auto wanted = [&](const char *w) { return a.size() < 4 || a[3].split(QLatin1Char(',')).contains(QLatin1String(w)); };
    if (wanted("ps4")) ps4(a[1], a[2]);
    if (wanted("ps3")) ps3(a[1], a[2]);
    if (wanted("ps5")) ps5(a[1], a[2], false);
    if (wanted("ps5edge")) ps5(a[1], a[2], true);
    if (wanted("xboxone")) xboxOne(a[1], a[2], false);
    if (wanted("xboxseries")) xboxOne(a[1], a[2], true);
    if (wanted("xboxelite")) elite(a[1], a[2]);
    if (wanted("xbox360")) x360(a[1], a[2]);
    if (wanted("switchpro")) switchPro(a[1], a[2]);
    if (wanted("gamecube")) gameCube(a[1], a[2], false);
    if (wanted("gamecubeswitch")) gameCube(a[1], a[2], true);
    if (wanted("joyconl")) joyCon(a[1], a[2], true);
    if (wanted("joyconr")) joyCon(a[1], a[2], false);
    return 0;
}
