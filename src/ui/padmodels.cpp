// The controllers' shapes, in millimetres: x to the right, y towards the triggers, z towards us. Modelled after the real ones by
// their outlines, sizes and where everything sits; without their makers' marks.
#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QMutex>
#include <algorithm>

#include "ui/pad3d.h"

namespace P3 {
using Pads::Type;
namespace {

float smoothstep(float a, float b, float v) {
    const float t = clamp((v - a) / (b - a), 0, 1);
    return t * t * (3 - 2 * t);
}

struct Body {
    Outline out;
    std::function<float(float, float)> flat;         // instead of an outline
    float thick = 15, grip = 15, round = 12;          // half as thick as it is; in the grips; how round its edge
    float gripFrom = -14, gripTo = -44;
    float bendFrom = -8, bend = 0.0048f;              // the grips go away from us
    float topFrom = 22, top = 0.012f;                 // and so does the upper edge
    float crown = 0.0007f;                            // the middle is a little higher
    float mid = 0;                                    // the middle's z
    struct Well {
        float x, y, r, depth;
        V3 at, n;
    };
    std::vector<Well> wells;
    struct Gap {                                      // around a button
        float x, y, hx, hy, r, turn;
    };
    std::vector<Gap> gaps;
    std::vector<Field> cuts, adds;

    float edge(float x, float y) const { return flat ? flat(x, y) : out.at(x, y); }
    float lift(float x, float y) const {
        const float g = std::fmax(0.0f, bendFrom - y), t = std::fmax(0.0f, y - topFrom);
        return mid - bend * g * g - top * t * t - crown * x * x;
    }
    float raw(const V3 &p) const {
        const float t = thick + (grip - thick) * smoothstep(gripFrom, gripTo, p.y);
        return extrude(edge(p.x, p.y), p.z - lift(p.x, p.y), t, std::fmin(round, t - 0.5f)) * 0.86f;
    }
    float full(const V3 &p) const {
        float d = raw(p);
        for (const Field &a : adds) d = smin(d, a(p), 2.5f);
        for (const Well &w : wells) {
            const V3 q = p - w.at;
            const float up = dot(q, w.n);
            const V3 side = q - w.n * up;
            // a round hole that opens towards us, with a soft lip
            const float hole = std::fmax(length(side) - (w.r + 0.28f * std::fmax(0.0f, up + 1.5f)), -(up + w.depth));
            d = smax(d, -hole, 1.1f);
        }
        for (const Field &c : cuts) d = smax(d, -c(p), 0.6f);
        return d;
    }
    V3 surface(float x, float y, bool back = false) const {
        float z = back ? -60 : 60;
        for (int i = 0; i < 160; ++i) {
            const float d = raw({x, y, z});
            if (d < 0.01f) break;
            z += (back ? 1 : -1) * d * 0.9f;
        }
        return {x, y, z};
    }
    V3 normal(float x, float y, float e = 4, bool back = false) const {
        e = std::fmin(e, std::fmax(0.8f, -edge(x, y) * 0.4f));  // not over the edge
        const float zx = surface(x + e, y, back).z - surface(x - e, y, back).z, zy = surface(x, y + e, back).z - surface(x, y - e, back).z;
        return back ? unit({zx / (2 * e), zy / (2 * e), -1}) : unit({-zx / (2 * e), -zy / (2 * e), 1});
    }
    float gap(const V3 &p) const {  // how far from the nearest gap's line
        float d = 99;
        for (const Gap &g : gaps) {
            const float c = std::cos(g.turn), s = std::sin(g.turn), x = p.x - g.x, y = p.y - g.y;
            if (std::fabs(x) > g.hx + g.hy + 3 || std::fabs(y) > g.hx + g.hy + 3) continue;
            d = std::fmin(d, box2(x * c + y * s, -x * s + y * c, g.hx, g.hy, g.r));
        }
        return d;
    }
};

struct Maker {
    std::shared_ptr<Model> m = std::make_shared<Model>();
    std::shared_ptr<Body> b = std::make_shared<Body>();
    Type type = Type::Generic;
    Field shade;
    V3 metal = rgb(0x9a9ca2);

    static Surface plain(V3 c, float gloss = 26, float shine = 0.22f) { return {c, gloss, shine, 0}; }
    static Surface lit(const Surface &s, float on, bool seen, float rim, const Colours &c) { return P3::lit(s, on, seen, rim, c); }
    static bool on(const Now &n, int b) { return b >= 0 && (n.pressed & Pads::bit(b)); }
    static bool seen(const Now &n, int b) { return b >= 0 && (n.seen & Pads::bit(b)); }

    Part &add(const Part &p) {
        m->parts.push_back(p);
        Part &q = m->parts.back();
        if (q.mesh) {
            for (const Vertex &v : q.mesh->v) q.reach = std::fmax(q.reach, length(v.p));
            q.reach += 2;
        }
        return q;
    }
    static V3 whole(const V3 &lo, const V3 &hi) { return (lo + hi) * 0.5f; }

    void body(const std::function<Surface(const V3 &, const V3 &)> &paint, float cell = 0.75f) {
        const auto bd = b;
        shade = [bd](const V3 &p) { return bd->full(p); };
        Part p;
        const V2 lo = b->flat ? V2{-40, -70} : b->out.lo, hi = b->flat ? V2{40, 70} : b->out.hi;
        const Field f = shade;
        p.mesh = mesh(f, {lo.x - 4, lo.y - 4, -48}, {hi.x + 4, hi.y + 8, 30}, cell, &shade);
        p.paint = [bd, paint](const V3 &q, const V3 &n, const Now &, const Colours &) {
            Surface s = paint(q, n);
            if (n.z > 0.2f) {
                const float g = std::fabs(bd->gap(q) - 0.35f);
                if (g < 0.35f) s.colour = s.colour * 0.16f, s.shine = 0.02f;
            }
            return s;
        };
        add(p);
    }
    void well(float x, float y, float r, float depth = 7) {
        Body::Well w{x, y, r, depth, b->surface(x, y), b->normal(x, y, 8)};
        b->wells.push_back(w);
    }
    static bool inWell(const Body &bd, const V3 &q, float extra = 0) {
        for (const Body::Well &w : bd.wells) {
            const V3 d = q - w.at;
            const float up = dot(d, w.n);
            if (length(d - w.n * up) < w.r + extra && up < -0.6f && up > -w.depth - 1.5f) return true;
        }
        return false;
    }

    // ---- a stick: a cap on a dome, turning about a point below
    void stick(int bit, float x, float y, float r, V3 col, float tall = 5.5f, V3 ring = {-1, 0, 0}, float lean = 0.36f) {
        const V3 s = b->surface(x, y), n = b->normal(x, y, 8);
        const float deep = 15;  // from where it turns to the surface
        const Field f = [r, tall](const V3 &p) {
            const float rho = std::hypot(p.x, p.y);
            const float top = 15 + tall, knurl = 0.16f * std::cos(std::atan2(p.y, p.x) * 44);
            float cap = extrude(rho - r + knurl * smoothstep(r - 2.0f, r, rho), p.z - (top - 1.7f), 1.7f, 1.25f);
            const float bowl = length(p - V3{0, 0, top + 27}) - 28.1f;  // the hollow for the thumb
            cap = smax(cap, -bowl, 0.8f);
            const float ridge = std::hypot(rho - (r - 2.2f), p.z - (top - 0.35f)) - 0.55f;
            cap = smin(cap, ridge, 0.5f);
            const float stem = extrude(rho - r * 0.52f, p.z - 12, 6 + tall * 0.6f, 1);
            const float dome = std::fmax(length(p - V3{0, 0, 1}) - 13.2f, -(p.z - 4));
            return smin(smin(cap, stem, 2.2f), dome, 2.0f);
        };
        Part p;
        p.kind = Part::Stick;
        p.bit = bit;
        p.at = s - n * (deep + 0.6f);
        p.turn = frame(n);
        p.travel = lean;
        const float e = r + 1.2f;
        p.mesh = mesh(f, {-std::fmax(e, 14.0f), -std::fmax(e, 14.0f), 2}, {std::fmax(e, 14.0f), std::fmax(e, 14.0f), 15 + tall + 2}, 0.5f, &f);
        const bool ls = bit == Pads::LS;
        p.paint = [=](const V3 &q, const V3 &, const Now &now, const Colours &c) {
            const float rho = std::hypot(q.x, q.y);
            const bool cap = q.z > 15 + tall - 4 && rho > r * 0.5f;
            Surface sf = plain(col, 9, 0.07f);
            if (!cap && q.z < 13) sf = plain(col * 0.8f, 40, 0.18f);
            const float moved = std::hypot(float(ls ? now.s.lx : now.s.rx), float(ls ? now.s.ly : now.s.ry));
            if (ring.x >= 0 && rho > r - 0.9f && q.z > 15 + tall - 2.8f && q.z < 15 + tall - 0.7f) sf.colour = ring;
            if (q.z > 15 + tall - 4.5f && moved > 0.08f) sf.colour = mix(sf.colour, c.accent * 0.74f, 0.62f * clamp(moved, 0, 1)), sf.glow = 0.08f * clamp(moved, 0, 1);
            if (q.z > 15 + tall - 4.5f && on(now, bit)) sf = lit(sf, 1, false, 0, c);
            if (seen(now, bit) && rho > r - 1.0f && q.z > 15 + tall - 4) sf.colour = c.seen, sf.glow = 0.1f;
            return sf;
        };
        add(p).reach = 34;
    }

    // ---- something round that's pressed
    void round(int bit, float x, float y, float r, float h, V3 col, float labelSize = 0, V3 ink = {1, 1, 1}, float dome = 0.6f, float gloss = 60, float shine = 0.45f, bool back = false) {
        const V3 s = b->surface(x, y, back), n = b->normal(x, y, r, back);
        const Field f = [r, h, dome](const V3 &p) {
            const float rho = std::hypot(p.x, p.y);
            const float top = h + dome * (1 - rho * rho / (r * r));
            return extrude(rho - r, p.z - (top - 5) * 0.5f, (top + 5) * 0.5f, 0.75f) * 0.9f;
        };
        Part p;
        p.kind = Part::Button;
        p.bit = bit;
        p.at = s;
        p.turn = frame(n);
        p.axis = n * -1;
        p.travel = std::fmin(1.1f, h * 0.7f);
        p.mesh = mesh(f, {-r - 1, -r - 1, -2}, {r + 1, r + 1, h + dome + 1}, std::fmin(0.4f, r / 11), &f);
        p.paint = [=](const V3 &q, const V3 &, const Now &now, const Colours &c) { return lit(plain(col, gloss, shine), on(now, bit), seen(now, bit), std::hypot(q.x, q.y) / r, c); };
        if (labelSize > 0) p.labels.push_back({bit, {0, 0, h + dome}, {1, 0, 0}, {0, 1, 0}, labelSize, ink, true});
        add(p);
        if (!back) b->gaps.push_back({x, y, r, r, r, 0});
    }
    // a longish one; turn: in the plane
    void pill(int bit, float x, float y, float hx, float hy, float r, float h, V3 col, float turn = 0, float labelSize = 0, V3 ink = {1, 1, 1}, bool back = false, float gloss = 40, float shine = 0.3f, V3 labelAt = {0, 0, 0}) {
        const V3 s = b->surface(x, y, back), n = b->normal(x, y, std::fmax(hx, hy), back);
        const Field f = [=](const V3 &p) { return extrude(box2(p.x, p.y, hx, hy, r), p.z - (h - 5) * 0.5f, (h + 5) * 0.5f, std::fmin(0.6f, std::fmin(hx, hy) * 0.6f)); };
        Part p;
        p.kind = Part::Button;
        p.bit = bit;
        p.at = s;
        p.turn = frame(n) * M3::z(turn);
        p.axis = n * -1;
        p.travel = std::fmin(0.9f, h * 0.75f);
        p.mesh = mesh(f, {-hx - 1, -hy - 1, -2}, {hx + 1, hy + 1, h + 1}, std::fmin(0.4f, std::fmin(hx, hy) / 5), &f);
        p.paint = [=](const V3 &q, const V3 &, const Now &now, const Colours &c) { return lit(plain(col, gloss, shine), on(now, bit), seen(now, bit), 1 + box2(q.x, q.y, hx, hy, r) / std::fmin(hx, hy) * 0.55f, c); };
        if (labelSize > 0) p.labels.push_back({bit, V3{0, 0, h} + labelAt, {1, 0, 0}, {0, 1, 0}, labelSize, ink, labelAt.x == 0 && labelAt.y == 0});
        add(p);
        if (!back) b->gaps.push_back({x, y, hx, hy, r, turn});
    }
    // ---- one cross for four directions
    void cross4(float x, float y, float arm, float w, float h, V3 col, float gloss = 30, float shine = 0.25f, float dish = 0, V3 plate = {-1, 0, 0}, float plateR = 0) {
        const V3 s = b->surface(x, y), n = b->normal(x, y, arm);
        const Field f = [=](const V3 &p) {
            const float flat = std::fmin(box2(p.x, p.y, arm, w, 1.2f), box2(p.x, p.y, w, arm, 1.2f));
            const float rho = std::hypot(p.x, p.y);
            const float top = h - dish * std::exp(-rho * rho / (arm * arm * 0.18f)) + 0.35f * smoothstep(arm * 0.4f, arm, rho);
            float d = extrude(flat, p.z - (top - 5) * 0.5f, (top + 5) * 0.5f, 0.7f) * 0.9f;
            if (plateR > 0) {
                // a disc that rises towards its edge, cut into facets
                const float a = std::atan2(p.y, p.x), facet = std::fabs(std::sin(a * 2)) * 0.55f;
                const float up = h * 0.15f + 1.5f * smoothstep(plateR * 0.25f, plateR * 0.95f, rho) - facet * smoothstep(0, plateR, rho);
                d = smin(d, extrude(rho - plateR, p.z - (up - 5) * 0.5f, (up + 5) * 0.5f, 0.6f) * 0.85f, 0.35f);
            }
            return d;
        };
        Part p;
        p.kind = Part::Cross;
        p.at = s;
        p.turn = frame(n);
        p.travel = 0.1f;
        const float e = std::fmax(arm, plateR) + 1;
        p.mesh = mesh(f, {-e, -e, -2}, {e, e, h + 3}, 0.36f, &f);
        p.paint = [=](const V3 &q, const V3 &, const Now &now, const Colours &c) {
            const bool side = std::fabs(q.x) > std::fabs(q.y);
            const int bit = side ? (q.x > 0 ? Pads::Right : Pads::Left) : (q.y > 0 ? Pads::Up : Pads::Down);
            const float rho = std::hypot(q.x, q.y), flat = std::fmin(box2(q.x, q.y, arm, w, 1.2f), box2(q.x, q.y, w, arm, 1.2f));
            const bool onPlate = plateR > 0 && flat > 0.1f;
            Surface sf = plain(onPlate ? plate : col, gloss, shine);
            if (onPlate) return lit(sf, on(now, bit) ? 0.5f : 0, false, 0, c);
            const float along = side ? std::fabs(q.x) : std::fabs(q.y);
            sf = lit(sf, on(now, bit) && rho > w * 0.9f ? 1 : 0, false, 0, c);
            if (seen(now, bit) && along > arm - 1.0f) sf.colour = c.seen, sf.glow = 0.1f;
            // a small arrow in each arm
            const float tip = std::fabs(side ? q.y : q.x), k = arm * 0.80f - along;
            if (plateR <= 0 && q.z > h - 0.7f && k > 0 && k < w * 0.7f && tip < k * 0.75f && !on(now, bit)) sf.colour = sf.colour * 0.45f;
            return sf;
        };
        add(p).reach = e + 4;
        b->gaps.push_back({x, y, plateR > 0 ? plateR : arm, plateR > 0 ? plateR : w, plateR > 0 ? plateR : 1.2f, 0});
        if (plateR <= 0) b->gaps.push_back({x, y, w, arm, 1.2f, 0});
    }
    // ---- four buttons shaped like arrows
    void arrows(float x, float y, float from, float to, float w, float h, V3 col, V3 ink, float gloss = 40, float shine = 0.3f) {
        const int bits[] = {Pads::Right, Pads::Up, Pads::Left, Pads::Down};
        for (int k = 0; k < 4; ++k) {
            const float a = float(k) * float(M_PI) / 2, mid = (from + to) / 2, half = (to - from) / 2;
            const float px = x + mid * std::cos(a), py = y + mid * std::sin(a);
            const V3 s = b->surface(px, py), n = b->normal(x, y, to);
            const Field f = [=](const V3 &p) {  // a square whose inner end is a point
                const float point = (-p.x + std::fabs(p.y) - half * 0.95f + 0.2f) * 0.707f - half * 0.02f;
                const float flat = smax(box2(p.x, p.y, half, w, 1.5f), point, 1.0f);
                return extrude(flat, p.z - (h - 5) * 0.5f, (h + 5) * 0.5f, 0.6f);
            };
            Part p;
            p.kind = Part::Button;
            p.bit = bits[k];
            p.at = s;
            p.turn = frame(n) * M3::z(a);
            p.axis = n * -1;
            p.travel = 0.9f;
            p.mesh = mesh(f, {-half - 1, -w - 1, -2}, {half + 1, w + 1, h + 1}, 0.36f, &f);
            const int bit = bits[k];
            p.paint = [=](const V3 &q, const V3 &nn, const Now &now, const Colours &c) {
                Surface sf = lit(plain(col, gloss, shine), on(now, bit), false, 0, c);
                if (seen(now, bit) && q.x > half - 0.9f) sf.colour = c.seen, sf.glow = 0.1f;
                const float kx = (half - 1.6f) - q.x;
                if (nn.z > 0.8f && kx > 0 && kx < 2.2f && std::fabs(q.y) < kx * 0.75f && !on(now, bit)) sf.colour = ink;
                return sf;
            };
            add(p);
            b->gaps.push_back({px, py, half, w, 1.5f, a});
        }
    }
    // ---- a plate that follows the surface: region is flat, raised by so much
    void shell(Part::Kind kind, int bit, const std::function<float(float, float)> &region, float raise, V2 lo, V2 hi, float zlo, const std::function<Surface(const V3 &, const V3 &)> &paint, float travel = 0.6f, float labelSize = 0, V3 labelAt = {}, V3 ink = {1, 1, 1}, bool back = false) {
        const auto bd = b;
        const V3 c{(lo.x + hi.x) / 2, (lo.y + hi.y) / 2, 0};
        const V3 s = b->surface(c.x, c.y, back);
        const Field f = [=](const V3 &p) { return smax(bd->raw(p + V3{c.x, c.y, 0}) - raise, region(p.x + c.x, p.y + c.y), 0.7f); };
        const Field g = [=](const V3 &p) { return std::fmax(f(p), back ? p.z - zlo : zlo - p.z); };
        Part p;
        p.kind = kind;
        p.bit = bit;
        p.at = {c.x, c.y, 0};
        p.axis = b->normal(c.x, c.y, 6, back) * -1;
        p.travel = travel;
        p.mesh = mesh(g, {lo.x - c.x - 1, lo.y - c.y - 1, back ? -48 : zlo - 1}, {hi.x - c.x + 1, hi.y - c.y + 1, back ? zlo + 1 : 30}, 0.6f, kind == Part::Fixed ? nullptr : &f);
        p.paint = [=](const V3 &q, const V3 &n, const Now &now, const Colours &col) {
            Surface sf = paint(q + V3{c.x, c.y, 0}, n);
            return lit(sf, on(now, bit), seen(now, bit), region(q.x + c.x, q.y + c.y) > -0.9f ? 1 : 0, col);
        };
        if (labelSize > 0) {
            const V3 n = b->normal(labelAt.x, labelAt.y, 3, back), u = unit(cross({0, 1, 0}, n)) * (back ? -1.0f : 1.0f);
            const V3 at = b->surface(labelAt.x, labelAt.y, back) + n * raise - V3{c.x, c.y, 0};
            p.labels.push_back({bit, at, back ? u * -1 : u, cross(n, back ? u * -1 : u), labelSize, ink, true});
        }
        Part &q = add(p);
        q.reach = std::hypot(hi.x - lo.x, hi.y - lo.y) / 2 + std::fabs(s.z) + 14;
    }
    // ---- the shoulder buttons: a band along the upper edge
    void shoulder(int bit, float x0, float x1, float y0, float z0, float z1, float raise, V3 col, float labelSize, V3 ink, float gloss = 40, float shine = 0.3f, float sweep = 0) {
        const float side = bit == Pads::LB ? -1 : 1;
        const auto bd = b;
        const V3 c{side * (x0 + x1) / 2, y0 + 4, (z0 + z1) / 2};
        const Field f = [=](const V3 &l) {
            const V3 p = l + c;
            const float ax = p.x * side, low = y0 - sweep * (ax - x0);
            const float box = std::fmax(std::fmax(std::fmax(x0 - ax, ax - x1), low - p.y), std::fmax(z0 - p.z, p.z - z1));
            return smax(bd->raw(p) - raise, box, 1.6f);
        };
        Part p;
        p.kind = Part::Button;
        p.bit = bit;
        p.at = c;
        p.axis = unit({0, -0.75f, -0.35f});
        p.travel = 0.55f;
        const V2 hi = bd->flat ? V2{40, 70} : bd->out.hi;
        p.mesh = mesh(f, {(side > 0 ? x0 : -x1) - c.x - 1, y0 - sweep * (x1 - x0) - c.y - 1, z0 - c.z - 1}, {(side > 0 ? x1 : -x0) - c.x + 1, hi.y + 4 - c.y, z1 - c.z + 1}, 0.55f, &f);
        p.paint = [=](const V3 &q, const V3 &, const Now &now, const Colours &cs) {
            const float ax = (q.x + c.x) * side;
            return lit(plain(col, gloss, shine), on(now, bit), seen(now, bit), ax < x0 + 1 || ax > x1 - 1 ? 1 : 0, cs);
        };
        if (labelSize > 0) {
            // where the band looks up and towards us
            const float lx = side * (x0 * 0.45f + x1 * 0.55f);
            V3 at{lx, y0 + 12, z1 - 1.5f};
            for (int i = 0; i < 120; ++i) {
                const float d = bd->raw(at);
                if (d < 0.02f) break;
                at = at - unit({0, 0.8f, 0.6f}) * (d * 0.8f);
            }
            const float e = 0.8f;
            const V3 n = unit({bd->raw(at + V3{e, 0, 0}) - bd->raw(at - V3{e, 0, 0}), bd->raw(at + V3{0, e, 0}) - bd->raw(at - V3{0, e, 0}), bd->raw(at + V3{0, 0, e}) - bd->raw(at - V3{0, 0, e})});
            const V3 u = unit(V3{1, 0, 0} - n * n.x);  // level
            p.labels.push_back({bit, at + n * raise - c, u, cross(n, u), labelSize, ink, true});
        }
        add(p).reach = std::hypot(x1 - x0, 20) / 2 + 12;
    }
    // ---- a trigger: a bent blade on a hinge. line: how it goes away from the hinge, as y and z, and how thick it is there
    struct Knot {
        float y, z, r;
    };
    void trigger(int bit, float x, float y, float z, float half, const std::vector<Knot> &line, V3 col, float labelSize, V3 ink, float splay = 0.1f, float turn = 0.3f, float gloss = 34, float shine = 0.28f, float flare = 0) {
        const float side = bit == Pads::LT ? -1 : 1;
        const Field f = [=](const V3 &p) {
            float d = 99;
            for (size_t i = 0; i + 1 < line.size(); ++i) {
                const V2 a{line[i].y, line[i].z}, c{line[i + 1].y, line[i + 1].z};
                const float px = p.y - a.x, py = p.z - a.y, bx = c.x - a.x, by = c.y - a.y, h = clamp((px * bx + py * by) / (bx * bx + by * by), 0, 1);
                d = smin(d, std::hypot(px - bx * h, py - by * h) - (line[i].r * (1 - h) + line[i + 1].r * h), 1.2f);
            }
            const float w = half + flare * smoothstep(0, -22, p.z);
            return extrude(d, p.x, w, 2.4f) * 0.92f;
        };
        Part p;
        p.kind = Part::Trigger;
        p.bit = bit;
        p.at = {side * x, y, z};
        p.turn = M3::z(-side * splay);
        p.travel = turn;
        V3 lo{-half - flare - 2, 0, 0}, hi{half + flare + 2, 0, 0};
        for (const Knot &k : line) lo.y = std::fmin(lo.y, k.y - k.r - 1), hi.y = std::fmax(hi.y, k.y + k.r + 1), lo.z = std::fmin(lo.z, k.z - k.r - 1), hi.z = std::fmax(hi.z, k.z + k.r + 1);
        p.mesh = mesh(f, lo, hi, 0.55f, &f);
        float longest = 0;
        for (const Knot &k : line) longest = std::fmax(longest, -k.z);
        p.paint = [=](const V3 &q, const V3 &, const Now &now, const Colours &c) {
            const float v = float(bit == Pads::LT ? now.s.lt : now.s.rt);
            Surface sf = plain(col, gloss, shine);
            // fills from the tip as far as it's pulled
            if (v > 0 && -q.z > longest * (1 - v) - 1) sf = lit(sf, 0.4f + 0.6f * v, false, 0, c);
            if (seen(now, bit) && std::fabs(std::fabs(q.x) - half + 1.3f) < 0.35f) sf.colour = c.seen, sf.glow = 0.1f;
            return sf;
        };
        if (labelSize > 0) {
            const Knot &k = line[line.size() / 2];
            p.labels.push_back({bit, {0, k.y + k.r + 0.1f, k.z}, {1, 0, 0}, unit({0, 0.35f, -0.9f}), labelSize, ink, true});
        }
        add(p).reach = 40;
    }
    // ---- something that's only there to be seen
    void fixed(const Field &f, const V3 &lo, const V3 &hi, float cell, const std::function<Surface(const V3 &, const V3 &)> &paint) {
        Part p;
        p.mesh = mesh(f, lo, hi, cell, nullptr);
        p.paint = [paint](const V3 &q, const V3 &n, const Now &, const Colours &) { return paint(q, n); };
        add(p);
    }
    // Printed beside a button, on the body.
    void print(int bit, float x, float y, float size, V3 ink) {
        Part p;
        p.kind = Part::Fixed;
        p.at = b->surface(x, y) + b->normal(x, y, 3) * 0.1f;
        p.turn = frame(b->normal(x, y, 3));
        p.labels.push_back({bit, {}, {1, 0, 0}, {0, 1, 0}, size, ink, false});
        p.paint = [](const V3 &, const V3 &, const Now &, const Colours &) { return Surface(); };
        m->parts.push_back(p);
    }

    std::shared_ptr<Model> done(float size, float rx = -0.36f, V3 middle = {0, -8, -6}) {
        std::stable_sort(m->parts.begin(), m->parts.end(), [](const Part &x, const Part &y) { return (x.kind == Part::Fixed) > (y.kind == Part::Fixed); });
        m->size = size;
        m->middle = middle;
        m->rest = M3::x(-rx);
        m->name = Pads::typeName(type);
        return m;
    }
};

const V3 WHITE = rgb(0xf2f2f4), BLACK = rgb(0x17181a), COAL = rgb(0x232427), GREY = rgb(0x8d9096);

// ------------------------------------------------------------------------------------------------------ Xbox
std::shared_ptr<Model> xbox(Type t) {
    Maker k;
    k.type = t;
    Body &b = *k.b;
    const bool old = t == Type::Xbox360, elite = t == Type::XboxElite, series = t == Type::XboxSeries, generic = t == Type::Generic;
    if (old) b.out = Outline::mirrored({{0, 40}, {13, 41}, {27, 43.5f}, {41, 43.5f}, {54, 39.5f}, {65, 31}, {71.5f, 18}, {75, 2}, {77, -17}, {76.5f, -36}, {72.5f, -52}, {65, -61.5f}, {57, -61.5f}, {50, -54}, {44, -43}, {37, -34.5f}, {26, -30}, {12, -28.5f}, {0, -28.2f}});
    else b.out = Outline::mirrored({{0, 39.5f}, {14, 40}, {28, 41.5f}, {42, 41}, {54, 37.5f}, {63.5f, 30.5f}, {69.5f, 20}, {73, 6}, {75.5f, -10}, {76.5f, -27}, {75.5f, -43}, {71, -55.5f}, {64, -61}, {57, -60}, {50.5f, -53}, {45, -43}, {39, -34}, {31, -28.5f}, {18, -27}, {0, -26.8f}});
    b.thick = old ? 17 : 16;
    b.grip = old ? 16.5f : 15.5f;
    b.round = old ? 14.5f : 13;
    b.bend = old ? 0.0058f : 0.0062f;
    b.bendFrom = -6;
    b.topFrom = 20;
    b.top = 0.016f;
    b.mid = -2;
    const V3 shellCol = old ? rgb(0xe9e9e6) : generic ? rgb(0x3a3d44) : elite ? rgb(0x2b2c2f) : rgb(0x34363a);
    const V3 dark = rgb(0x141517);
    const float lx = old ? -44 : -42.5f, ly = old ? 10.5f : 11.5f, dx = old ? -22.5f : -21.5f, dy = old ? -13.5f : -12, rx = old ? 23 : 21.5f, ry = old ? -13.5f : -12, fx = 43, fy = old ? 12 : 12.5f;
    k.well(lx, ly, 12.2f, 6.5f);
    k.well(rx, ry, 12.2f, 6.5f);
    if (old) k.well(dx, dy, 13.8f, 2.2f);
    const auto bd = k.b;
    // ---- what's pressed
    k.stick(Pads::LS, lx, ly, old ? 9.6f : 9.4f, old ? rgb(0x77797c) : rgb(0x1b1c1e), 5.5f, elite ? rgb(0x7d8087) : V3{-1, 0, 0});
    k.stick(Pads::RS, rx, ry, old ? 9.6f : 9.4f, old ? rgb(0x77797c) : rgb(0x1b1c1e), 5.5f, elite ? rgb(0x7d8087) : V3{-1, 0, 0});
    if (old) k.cross4(dx, dy, 11.6f, 4.4f, 2.3f, rgb(0xb9bab8), 30, 0.25f, 0.6f, rgb(0xb0b1b0), 12.6f);
    else if (elite) k.cross4(dx, dy, 10.8f, 3.6f, 2.8f, rgb(0x6f7278), 70, 0.8f, 0.6f, rgb(0x63666c), 12);
    else if (series) k.cross4(dx, dy, 10.8f, 3.6f, 2.6f, rgb(0x17181a), 46, 0.5f, 0.6f, rgb(0x121315), 12);
    else k.cross4(dx, dy, 11.4f, 3.9f, 2.6f, rgb(0x191a1c), 40, 0.35f, 0.7f);
    const float gap = old ? 8.9f : 8.6f, fr = old ? 5.4f : 5.2f;
    const V3 green = rgb(0x58b947), red = rgb(0xe04a3a), blue = rgb(0x3f7fd8), yellow = rgb(0xf0b428);
    if (generic) {
        k.round(Pads::A, fx, fy - gap, fr, 2.4f, rgb(0x1c1d20), 5.6f, WHITE);
        k.round(Pads::B, fx + gap, fy, fr, 2.4f, rgb(0x1c1d20), 5.6f, WHITE);
        k.round(Pads::X, fx - gap, fy, fr, 2.4f, rgb(0x1c1d20), 5.6f, WHITE);
        k.round(Pads::Y, fx, fy + gap, fr, 2.4f, rgb(0x1c1d20), 5.6f, WHITE);
    } else if (old) {
        k.round(Pads::A, fx, fy - gap, fr, 2.2f, green, 5.4f, rgb(0x1c3f16), 1.3f, 110, 0.9f);
        k.round(Pads::B, fx + gap, fy, fr, 2.2f, red, 5.4f, rgb(0x4d130d), 1.3f, 110, 0.9f);
        k.round(Pads::X, fx - gap, fy, fr, 2.2f, blue, 5.4f, rgb(0x10294f), 1.3f, 110, 0.9f);
        k.round(Pads::Y, fx, fy + gap, fr, 2.2f, yellow, 5.4f, rgb(0x55400a), 1.3f, 110, 0.9f);
    } else {
        const V3 bc = elite ? rgb(0x0f1011) : rgb(0x101113);
        k.round(Pads::A, fx, fy - gap, fr, 2.4f, bc, 6, elite ? rgb(0xc9ccd2) : green, 0.9f, 100, 0.8f);
        k.round(Pads::B, fx + gap, fy, fr, 2.4f, bc, 6, elite ? rgb(0xc9ccd2) : red, 0.9f, 100, 0.8f);
        k.round(Pads::X, fx - gap, fy, fr, 2.4f, bc, 6, elite ? rgb(0xc9ccd2) : blue, 0.9f, 100, 0.8f);
        k.round(Pads::Y, fx, fy + gap, fr, 2.4f, bc, 6, elite ? rgb(0xc9ccd2) : yellow, 0.9f, 100, 0.8f);
    }
    if (old) {
        k.round(Pads::Guide, 0, 15, 9.2f, 1.1f, rgb(0xc9cac8), 0, WHITE, 1.0f, 70, 0.7f);
        k.pill(Pads::Back, -17.5f, 13.5f, 4.2f, 2.4f, 2.3f, 1.1f, rgb(0xcfd0ce), 0.12f, 0);
        k.pill(Pads::Start, 17.5f, 13.5f, 4.2f, 2.4f, 2.3f, 1.1f, rgb(0xcfd0ce), -0.12f, 0);
        k.print(Pads::Back, -17.5f, 18.6f, 2.5f, rgb(0x77797b));
        k.print(Pads::Start, 17.5f, 18.6f, 2.5f, rgb(0x77797b));
    } else {
        k.round(Pads::Guide, 0, 27.5f, 6.6f, 0.9f, generic ? rgb(0x2a2c31) : rgb(0xd9dbde), 0, WHITE, 0.4f, 90, 0.6f);
        k.round(Pads::Back, -11, 11.5f, 2.9f, 0.9f, dark, 0);
        k.round(Pads::Start, 11, 11.5f, 2.9f, 0.9f, dark, 0);
        k.print(Pads::Back, -11, 16.6f, 2.3f, rgb(0x9fa2a8));
        k.print(Pads::Start, 11, 16.6f, 2.3f, rgb(0x9fa2a8));
        if (series) k.pill(-1, 0, 5.2f, 3.9f, 1.9f, 1.8f, 0.8f, dark);  // Windows doesn't tell about this one
    }
    // ---- the body
    k.body([=](const V3 &p, const V3 &n) {
        Surface s = Maker::plain(shellCol, old ? 34 : 14, old ? 0.3f : 0.11f);
        if (Maker::inWell(*bd, p, 0.2f)) s = Maker::plain(old ? rgb(0x5c5e60) : dark * 0.8f, 20, 0.08f);
        // the band at the top, in which the middle button sits
        const float plate = old ? 99 : std::fmax(std::fabs(p.x) - 30 + std::fmax(0.0f, 33 - p.y) * 0.95f, 23.5f - p.y - 0.0f * n.z);
        if (plate < 0 && p.z > -14) s = Maker::plain(generic ? rgb(0x24262b) : elite ? rgb(0x2a2b2e) : rgb(0x0d0e0f), 80, 0.55f);
        if (elite && p.y < -18 && std::fabs(p.x) > 40) {  // rubber with a pattern
            const float w = std::sin(p.x * 2.4f + p.y * 1.4f) * std::sin(p.x * 2.4f - p.y * 1.4f);
            s = Maker::plain(rgb(0x151617) * (1 + 0.5f * (w > 0.2f)), 8, 0.05f);
        } else if (!old && !generic && p.y < -20 && std::fabs(p.x) > 44 && n.z < 0.75f) {
            const float w = std::sin(p.x * 3.4f) * std::sin(p.y * 3.4f);  // dots on the grips
            if (w > 0.55f) s.colour = s.colour * 0.7f;
        }
        // the line between its two halves
        if (std::fabs(p.z - bd->lift(p.x, p.y) + 2) < 0.22f && std::fabs(n.z) < 0.35f) s.colour = s.colour * 0.35f, s.shine = 0.02f;
        return s;
    });
    const V3 bump = old ? rgb(0xd5d5d2) : generic ? rgb(0x2b2d32) : elite ? rgb(0x4b4d52) : rgb(0x0e0f10);
    k.shoulder(Pads::LB, 19, 62, 33, -9, 6, 1.0f, bump, 4, old ? rgb(0x66686a) : rgb(0xb5b8be), old ? 40 : 85, old ? 0.3f : 0.6f, 0.32f);
    k.shoulder(Pads::RB, 19, 62, 33, -9, 6, 1.0f, bump, 4, old ? rgb(0x66686a) : rgb(0xb5b8be), old ? 40 : 85, old ? 0.3f : 0.6f, 0.32f);
    const std::vector<Maker::Knot> blade = old ? std::vector<Maker::Knot>{{-3, 4, 6}, {2.5f, -2, 6}, {4.5f, -9, 5.4f}, {1.5f, -16, 4.2f}, {1.2f, -21, 3}} : std::vector<Maker::Knot>{{-3, 4, 6.2f}, {3, -2, 6.2f}, {5.5f, -9, 5.6f}, {2.8f, -16.5f, 4.4f}, {3.6f, -22, 3}};
    const V3 tc = old ? rgb(0xc7c7c4) : generic ? rgb(0x2f3136) : elite ? rgb(0x2c2d30) : rgb(0x18191b);
    k.trigger(Pads::LT, 43, 33, -13, old ? 8 : 8.8f, blade, tc, 4.4f, old ? rgb(0x66686a) : rgb(0xb5b8be), 0.2f, 0.36f, 26, 0.22f, 1.2f);
    k.trigger(Pads::RT, 43, 33, -13, old ? 8 : 8.8f, blade, tc, 4.4f, old ? rgb(0x66686a) : rgb(0xb5b8be), 0.2f, 0.36f, 26, 0.22f, 1.2f);
    if (elite)  // the blades at the back, which Windows tells nothing about
        for (const float s : {-1.f, 1.f})
            for (const float y : {-2.f, -16.f}) k.pill(-1, s * (28 - (y + 16) * 0.1f), y, 12, 2.6f, 2.4f, 2.4f, rgb(0x8b8e94), s * 0.5f, 0, WHITE, true, 90, 0.9f);
    return k.done(88);
}

// ----------------------------------------------------------------------------------------------- PlayStation
std::shared_ptr<Model> ps4() {
    Maker k;
    k.type = Type::Ps4;
    Body &b = *k.b;
    b.out = Outline::mirrored({{0, 34}, {18, 34.2f}, {32, 34.6f}, {38, 36.5f}, {50, 38}, {61, 36}, {69.5f, 29}, {74.5f, 17}, {78, 0}, {80.5f, -19}, {80.8f, -38}, {77, -52.5f}, {70, -59.5f}, {62.5f, -58.5f}, {56.5f, -49.5f}, {50.5f, -37}, {44, -29.5f}, {36, -27.5f}, {26, -28}, {16, -25.5f}, {8, -21.5f}, {0, -20.5f}});
    b.thick = 13.5f;
    b.grip = 14.5f;
    b.round = 11.5f;
    b.bend = 0.0056f;
    b.bendFrom = -8;
    b.topFrom = 24;
    b.top = 0.01f;
    b.mid = -1;
    const V3 col = rgb(0x323439), dark = rgb(0x17181a);
    k.well(-26.5f, -11.5f, 13, 4.5f);
    k.well(26.5f, -11.5f, 13, 4.5f);
    const auto bd = k.b;
    k.stick(Pads::LS, -26.5f, -11.5f, 9.6f, rgb(0x1a1b1d), 6.2f);
    k.stick(Pads::RS, 26.5f, -11.5f, 9.6f, rgb(0x1a1b1d), 6.2f);
    k.arrows(-52, 10, 4.2f, 14.2f, 4.1f, 1.9f, rgb(0x242528), rgb(0x8f9298));
    k.round(Pads::A, 52, 10 - 11.8f, 5.3f, 1.8f, rgb(0x26272b), 6.2f, rgb(0x8fb3e8), 0.1f, 40, 0.35f);
    k.round(Pads::B, 52 + 11.8f, 10, 5.3f, 1.8f, rgb(0x26272b), 6.2f, rgb(0xe98a86), 0.1f, 40, 0.35f);
    k.round(Pads::X, 52 - 11.8f, 10, 5.3f, 1.8f, rgb(0x26272b), 6.2f, rgb(0xd9a0cf), 0.1f, 40, 0.35f);
    k.round(Pads::Y, 52, 10 + 11.8f, 5.3f, 1.8f, rgb(0x26272b), 6.2f, rgb(0x6fd0b8), 0.1f, 40, 0.35f);
    k.pill(Pads::Back, -34.5f, 22.5f, 1.7f, 3.5f, 1.6f, 0.9f, rgb(0x2b2c30));
    k.pill(Pads::Start, 34.5f, 22.5f, 1.7f, 3.5f, 1.6f, 0.9f, rgb(0x2b2c30));
    k.print(Pads::Back, -35.5f, 29, 2.1f, rgb(0x9a9da3));
    k.print(Pads::Start, 36.5f, 29, 2.1f, rgb(0x9a9da3));
    k.round(Pads::Guide, 0, -11.5f, 4.6f, 1.0f, rgb(0x2a2b2f), 2.8f, rgb(0xb5b8be), 0.2f);
    k.shell(Part::Button, Pads::Touch, [](float x, float y) { return box2(x, y - 18, 28.5f, 15.2f, 3.5f); }, 0.7f, {-28.5f, 2.8f}, {28.5f, 33.2f}, -2, [](const V3 &, const V3 &) { return Maker::plain(rgb(0x24262a), 11, 0.09f); }, 0.4f);
    k.body([=](const V3 &p, const V3 &n) {
        Surface s = Maker::plain(col, 13, 0.1f);
        if (Maker::inWell(*bd, p, 0.4f)) s = Maker::plain(dark, 40, 0.2f);
        const float ring = std::fabs(std::hypot(std::fabs(p.x) - 26.5f, p.y + 11.5f) - 14.2f);
        if (n.z > 0.5f && ring < 0.6f) s = Maker::plain(rgb(0x0d0e0f), 80, 0.6f);
        // the loudspeaker's holes
        if (n.z > 0.6f && std::fabs(p.y + 3) < 2.2f && std::fabs(p.x) < 8) {
            const float hx = p.x - std::round(p.x / 2) * 2, hy = p.y + 3 - std::round((p.y + 3) / 2) * 2;
            if (std::hypot(hx, hy) < 0.55f) s.colour = s.colour * 0.1f;
        }
        if (std::fabs(p.z - bd->lift(p.x, p.y) + 1) < 0.22f && std::fabs(n.z) < 0.35f) s.colour = s.colour * 0.35f;
        // the light at the back
        if (n.y > 0.55f && std::fabs(p.x) < 23 && std::fabs(p.z + 1 - bd->lift(p.x, p.y) + 4) < 3) s = {rgb(0x3f8cff), 40, 0.4f, 1.4f};
        return s;
    });
    k.shoulder(Pads::LB, 41, 66, 30, -7, 5, 0.9f, rgb(0x17181a), 3.8f, rgb(0xa5a8ae), 50, 0.35f, 0.25f);
    k.shoulder(Pads::RB, 41, 66, 30, -7, 5, 0.9f, rgb(0x17181a), 3.8f, rgb(0xa5a8ae), 50, 0.35f, 0.25f);
    const std::vector<Maker::Knot> blade{{-3, 4, 5.4f}, {1.8f, -2, 5.4f}, {3.4f, -8, 5}, {0.6f, -14.5f, 4}, {1.2f, -19, 2.8f}};
    k.trigger(Pads::LT, 53, 30, -13, 8.8f, blade, rgb(0x1a1b1d), 4, rgb(0xa5a8ae), 0.1f, 0.34f, 30, 0.25f, 0.6f);
    k.trigger(Pads::RT, 53, 30, -13, 8.8f, blade, rgb(0x1a1b1d), 4, rgb(0xa5a8ae), 0.1f, 0.34f, 30, 0.25f, 0.6f);
    return k.done(92);
}

std::shared_ptr<Model> ps5(bool edge) {
    Maker k;
    k.type = edge ? Type::Ps5Edge : Type::Ps5;
    Body &b = *k.b;
    b.out = Outline::mirrored({{0, 36.5f}, {18, 37}, {33, 38.5f}, {47, 40}, {59, 37.5f}, {68.5f, 30}, {74, 18}, {77.5f, 2}, {79.8f, -18}, {80, -38}, {77, -53}, {71, -62.5f}, {64.5f, -63.5f}, {58.5f, -58}, {52.5f, -46.5f}, {46.5f, -35}, {38.5f, -28.5f}, {28, -27.5f}, {17, -27}, {8, -25.5f}, {0, -25}});
    b.thick = 15.5f;
    b.grip = 16;
    b.round = 13.5f;
    b.bend = 0.0054f;
    b.bendFrom = -10;
    b.topFrom = 24;
    b.top = 0.011f;
    b.mid = -2;
    const V3 white = rgb(0xe9eaed), black = rgb(0x1c1d20);
    k.well(-28, -10, 12.8f, 5);
    k.well(28, -10, 12.8f, 5);
    const auto bd = k.b;
    k.stick(Pads::LS, -28, -10, 9.7f, rgb(0x17181a), 6);
    k.stick(Pads::RS, 28, -10, 9.7f, rgb(0x17181a), 6);
    const V3 clear = edge ? rgb(0x2a2b2f) : rgb(0xdcdee2), glyph = edge ? rgb(0xb9bcc2) : rgb(0x6c7078);
    k.arrows(-52.5f, 13, 4, 13.8f, 4.1f, 1.9f, clear, glyph, 70, 0.5f);
    k.round(Pads::A, 52.5f, 13 - 11.4f, 5.4f, 1.9f, clear, 6.2f, glyph, 0.3f, 90, 0.7f);
    k.round(Pads::B, 52.5f + 11.4f, 13, 5.4f, 1.9f, clear, 6.2f, glyph, 0.3f, 90, 0.7f);
    k.round(Pads::X, 52.5f - 11.4f, 13, 5.4f, 1.9f, clear, 6.2f, glyph, 0.3f, 90, 0.7f);
    k.round(Pads::Y, 52.5f, 13 + 11.4f, 5.4f, 1.9f, clear, 6.2f, glyph, 0.3f, 90, 0.7f);
    k.pill(Pads::Back, -37, 25.5f, 1.4f, 3.4f, 1.3f, 0.9f, rgb(0xc7cad0), 0.12f);
    k.pill(Pads::Start, 37, 25.5f, 1.4f, 3.4f, 1.3f, 0.9f, rgb(0xc7cad0), -0.12f);
    k.pill(Pads::Guide, 0, -8.5f, 5.2f, 3.2f, 2.6f, 1.0f, rgb(0x2b2c30), 0, 2.6f, rgb(0xb5b8be));
    k.pill(Pads::Mute, 0, -15.8f, 3.6f, 1.1f, 1.0f, 0.8f, rgb(0x33353a));
    // the light on both sides of the touchpad comes with the body's paint
    const auto pad = [](float x, float y) { return std::fmax(box2(x, y - 17, 33.5f - (34 - y) * 0.11f, 16.5f, 4.5f), -99.0f); };
    const V3 padCol = edge ? rgb(0x222327) : rgb(0xe3e5e9);
    k.shell(Part::Button, Pads::Touch, pad, 0.8f, {-34, 0.5f}, {34, 33.5f}, -2, [=](const V3 &p, const V3 &) {
        Surface s = Maker::plain(padCol, 12, 0.1f);
        if (std::sin(p.x * 3.1f) * std::sin(p.y * 3.1f) > 0.75f) s.colour = s.colour * 0.93f;
        return s;
    }, 0.4f);
    k.body([=](const V3 &p, const V3 &n) {
        Surface s = Maker::plain(white, 18, 0.16f);
        // the dark part in the middle, down to between the grips
        const float ax = std::fabs(p.x);
        const float mid = box2(ax, p.y + 17.5f, 46 + (p.y + 10) * 0.04f, 20.5f, 11);
        const bool wing = std::fabs(ax - 33.5f + (34 - p.y) * 0.11f - 1.1f) < 0.75f && p.y > 1.5f && p.y < 33;  // the strip of light
        if (mid < 0 && n.z > -0.4f) s = Maker::plain(black, 40, 0.25f);
        if (std::fabs(mid) < 0.25f && n.z > 0.2f) s.colour = s.colour * 0.5f;
        if (wing && n.z > 0.4f) s = {rgb(0x2f8fff), 40, 0.3f, 1.2f};
        if (Maker::inWell(*bd, p, 0.4f)) s = Maker::plain(rgb(0x101113), 30, 0.15f);
        const float ring = std::fabs(std::hypot(ax - 28, p.y + 10) - 13.7f);
        if (n.z > 0.4f && ring < 0.5f) s = Maker::plain(rgb(0x0c0d0e), 90, 0.7f);
        if (n.z > 0.6f && std::fabs(p.y + 2.2f) < 1.3f && ax < 7) {
            const float hx = p.x - std::round(p.x / 1.8f) * 1.8f, hy = p.y + 2.2f - std::round((p.y + 2.2f) / 1.8f) * 1.8f;
            if (std::hypot(hx, hy) < 0.45f) s.colour = s.colour * 0.1f;
        }
        if (n.z < -0.3f && ax < 40 && p.y > -20) s = Maker::plain(black, 16, 0.1f);
        if (n.y > 0.75f && ax < 36) s = Maker::plain(black, 16, 0.1f);
        return s;
    });
    const V3 bc = edge ? rgb(0x2a2b2f) : rgb(0xd4d6db), bi = edge ? rgb(0xa5a8ae) : rgb(0x6c7078);
    k.shoulder(Pads::LB, 42, 66, 31, -8, 5, 0.9f, bc, 3.8f, bi, 50, 0.35f, 0.3f);
    k.shoulder(Pads::RB, 42, 66, 31, -8, 5, 0.9f, bc, 3.8f, bi, 50, 0.35f, 0.3f);
    const std::vector<Maker::Knot> blade{{-3, 4, 6}, {2.4f, -2, 6}, {4.6f, -9, 5.4f}, {1.8f, -16.5f, 4.4f}, {2.6f, -22, 3}};
    const V3 tc = edge ? rgb(0x1c1d20) : rgb(0x26272b);
    k.trigger(Pads::LT, 54, 31, -15, 9.2f, blade, tc, 4.2f, rgb(0xb5b8be), 0.14f, 0.36f, 20, 0.18f, 0.8f);
    k.trigger(Pads::RT, 54, 31, -15, 9.2f, blade, tc, 4.2f, rgb(0xb5b8be), 0.14f, 0.36f, 20, 0.18f, 0.8f);
    if (edge) {
        k.pill(Pads::P1, -28, -25, 5, 1.5f, 1.4f, 1.3f, rgb(0x55585f), 0, 0, WHITE, false, 60, 0.5f);
        k.pill(Pads::P2, 28, -25, 5, 1.5f, 1.4f, 1.3f, rgb(0x55585f), 0, 0, WHITE, false, 60, 0.5f);
        k.pill(Pads::P3, -35, -8, 3.4f, 12, 3, 3, rgb(0x9a9da3), -0.35f, 0, WHITE, true, 90, 0.9f);
        k.pill(Pads::P4, 35, -8, 3.4f, 12, 3, 3, rgb(0x9a9da3), 0.35f, 0, WHITE, true, 90, 0.9f);
    }
    return k.done(92);
}

std::shared_ptr<Model> ps3() {
    Maker k;
    k.type = Type::Ps3;
    Body &b = *k.b;
    b.out = Outline::mirrored({{0, 24}, {14, 24.3f}, {25, 26}, {31, 30}, {40, 33.5f}, {52, 34}, {63, 30}, {71, 20}, {75.5f, 5}, {77.5f, -12}, {77.5f, -30}, {74, -45.5f}, {67.5f, -53}, {60.5f, -52}, {55.5f, -44}, {50.5f, -32}, {45, -22.5f}, {38, -21}, {29, -24.5f}, {20, -23.5f}, {13, -18}, {7, -14.5f}, {0, -14}});
    b.thick = 12;
    b.grip = 12.5f;
    b.round = 11;
    b.bend = 0.0046f;
    b.bendFrom = -8;
    b.topFrom = 18;
    b.top = 0.012f;
    const V3 col = rgb(0x292a2e);
    k.well(-23, -9.5f, 11.6f, 4);
    k.well(23, -9.5f, 11.6f, 4);
    const auto bd = k.b;
    k.stick(Pads::LS, -23, -9.5f, 9.8f, rgb(0x1d1e20), 6.6f);
    k.stick(Pads::RS, 23, -9.5f, 9.8f, rgb(0x1d1e20), 6.6f);
    k.arrows(-48.5f, 10, 3.8f, 13.2f, 4, 2.2f, rgb(0x26272a), rgb(0x777a80));
    const V3 bc = rgb(0x26272a);
    k.round(Pads::A, 48.5f, 10 - 11.2f, 5.2f, 2.2f, bc, 6, rgb(0x8fb3e8), 0.5f, 60, 0.5f);
    k.round(Pads::B, 48.5f + 11.2f, 10, 5.2f, 2.2f, bc, 6, rgb(0xe98a86), 0.5f, 60, 0.5f);
    k.round(Pads::X, 48.5f - 11.2f, 10, 5.2f, 2.2f, bc, 6, rgb(0xd9a0cf), 0.5f, 60, 0.5f);
    k.round(Pads::Y, 48.5f, 10 + 11.2f, 5.2f, 2.2f, bc, 6, rgb(0x6fd0b8), 0.5f, 60, 0.5f);
    k.pill(Pads::Back, -14.5f, 8.5f, 3.3f, 1.6f, 0.6f, 1.2f, rgb(0x2b2c30));
    k.pill(Pads::Start, 14.5f, 8.5f, 3.3f, 1.6f, 0.6f, 1.2f, rgb(0x2b2c30));
    k.print(Pads::Back, -14.5f, 12.8f, 2.2f, rgb(0x9a9da3));
    k.print(Pads::Start, 14.5f, 12.8f, 2.2f, rgb(0x9a9da3));
    k.round(Pads::Guide, 0, 1.5f, 4.6f, 1.4f, rgb(0x2a2b2f), 2.8f, rgb(0xb5b8be), 0.9f, 80, 0.6f);
    k.body([=](const V3 &p, const V3 &n) {
        Surface s = Maker::plain(col, 46, 0.32f);
        if (Maker::inWell(*bd, p, 0.3f)) s = Maker::plain(rgb(0x0f1011), 40, 0.2f);
        if (std::fabs(p.z - bd->lift(p.x, p.y)) < 0.22f && std::fabs(n.z) < 0.35f) s.colour = s.colour * 0.35f;
        for (int i = 0; i < 4; ++i)  // the lights that count controllers
            if (n.y > 0.5f && std::hypot(p.x + 7.5f - 5 * float(i), p.z - bd->lift(p.x, p.y) - 2) < 1) s = {i ? rgb(0x551410) : rgb(0xff5a4a), 40, 0.3f, i ? 0.2f : 1.4f};
        return s;
    });
    k.shoulder(Pads::LB, 36, 62, 27, -5, 6, 0.9f, rgb(0x222326), 3.8f, rgb(0xa5a8ae), 60, 0.45f, 0.2f);
    k.shoulder(Pads::RB, 36, 62, 27, -5, 6, 0.9f, rgb(0x222326), 3.8f, rgb(0xa5a8ae), 60, 0.45f, 0.2f);
    const std::vector<Maker::Knot> blade{{-2, 4, 5}, {2, -2, 5}, {3.4f, -7, 4.8f}, {1, -12, 4}, {-1, -16, 3.2f}};
    k.trigger(Pads::LT, 49, 26, -11, 8.6f, blade, rgb(0x1f2022), 4, rgb(0xa5a8ae), 0.1f, 0.3f, 60, 0.45f);
    k.trigger(Pads::RT, 49, 26, -11, 8.6f, blade, rgb(0x1f2022), 4, rgb(0xa5a8ae), 0.1f, 0.3f, 60, 0.45f);
    return k.done(88, -0.36f, {0, -8, -5});
}

// -------------------------------------------------------------------------------------------------- Nintendo
std::shared_ptr<Model> switchPro() {
    Maker k;
    k.type = Type::SwitchPro;
    Body &b = *k.b;
    b.out = Outline::mirrored({{0, 37}, {20, 37.5f}, {37, 38}, {51, 36.5f}, {62, 31}, {69, 21}, {72.5f, 7}, {74.8f, -10}, {76, -28}, {75, -46}, {71, -58.5f}, {64.5f, -65}, {57.5f, -64}, {51.5f, -55}, {46.5f, -43}, {41, -32.5f}, {33, -27}, {20, -25.5f}, {0, -25}});
    b.thick = 15;
    b.grip = 15.5f;
    b.round = 12.5f;
    b.bend = 0.0055f;
    b.bendFrom = -10;
    b.topFrom = 24;
    b.top = 0.012f;
    b.mid = -1;
    const V3 face = rgb(0x3c3e43), gripCol = rgb(0x2c2d31);
    k.well(-41.5f, 13, 11.8f, 6);
    k.well(21, -8.5f, 11.8f, 6);
    const auto bd = k.b;
    k.stick(Pads::LS, -41.5f, 13, 9.4f, rgb(0x1a1b1d), 6, rgb(0x3a3c40));
    k.stick(Pads::RS, 21, -8.5f, 9.4f, rgb(0x1a1b1d), 6, rgb(0x3a3c40));
    k.cross4(-21, -8.5f, 11.2f, 3.8f, 2.4f, rgb(0x1c1d1f), 22, 0.18f, 0.5f);
    const V3 bc = rgb(0x1c1d1f);
    k.round(Pads::A, 42, 13 - 10, 5.6f, 2.2f, bc, 5.6f, rgb(0xc9ccd2), 0.3f, 30, 0.25f);
    k.round(Pads::B, 42 + 10, 13, 5.6f, 2.2f, bc, 5.6f, rgb(0xc9ccd2), 0.3f, 30, 0.25f);
    k.round(Pads::X, 42 - 10, 13, 5.6f, 2.2f, bc, 5.6f, rgb(0xc9ccd2), 0.3f, 30, 0.25f);
    k.round(Pads::Y, 42, 13 + 10, 5.6f, 2.2f, bc, 5.6f, rgb(0xc9ccd2), 0.3f, 30, 0.25f);
    k.round(Pads::Back, -19, 23, 3.4f, 1.1f, bc, 4.4f, rgb(0xc9ccd2), 0.1f);
    k.round(Pads::Start, 19, 23, 3.4f, 1.1f, bc, 4.4f, rgb(0xc9ccd2), 0.1f);
    k.pill(Pads::Share, -11, 13.5f, 2.9f, 2.9f, 0.7f, 1.0f, bc);
    k.round(Pads::Guide, 11, 13.5f, 3.5f, 1.0f, bc, 0, WHITE, 0.1f);
    k.print(Pads::Share, -11, 8.6f, 1.9f, rgb(0x9a9da3));
    k.print(Pads::Guide, 11, 8.6f, 1.9f, rgb(0x9a9da3));
    k.body([=](const V3 &p, const V3 &n) {
        Surface s = Maker::plain(face, 60, 0.35f);  // smoky and shiny in front
        const float ax = std::fabs(p.x);
        const float plate = std::fmax(ax - 58 - (p.y + 10) * 0.05f + std::fmax(0.0f, -p.y - 14) * 1.15f, -26 - p.y);
        if (plate > 0 || n.z < 0.1f) s = Maker::plain(gripCol, 10, 0.08f);
        if (std::fabs(plate) < 0.3f && n.z > 0.1f) s.colour = s.colour * 0.3f;
        if (Maker::inWell(*bd, p, 0.3f)) s = Maker::plain(rgb(0x0e0f10), 30, 0.12f);
        if (plate > 0 && p.y < -30 && n.z < 0.8f && std::sin(p.x * 3.2f) * std::sin(p.y * 3.2f) > 0.6f) s.colour = s.colour * 0.75f;
        return s;
    });
    k.shoulder(Pads::LB, 22, 62, 31, -8, 5, 0.9f, rgb(0x1a1b1d), 4, rgb(0xa5a8ae), 40, 0.3f, 0.25f);
    k.shoulder(Pads::RB, 22, 62, 31, -8, 5, 0.9f, rgb(0x1a1b1d), 4, rgb(0xa5a8ae), 40, 0.3f, 0.25f);
    const std::vector<Maker::Knot> blade{{-3, 4, 5.8f}, {2, -2, 5.8f}, {4.2f, -8, 5.2f}, {1.6f, -15, 4.2f}, {0.5f, -20, 3.2f}};
    k.trigger(Pads::LT, 44, 31, -13, 9.8f, blade, rgb(0x161719), 4.4f, rgb(0xa5a8ae), 0.18f, 0.14f, 30, 0.22f, 0.6f);
    k.trigger(Pads::RT, 44, 31, -13, 9.8f, blade, rgb(0x161719), 4.4f, rgb(0xa5a8ae), 0.18f, 0.14f, 30, 0.22f, 0.6f);
    return k.done(88);
}

std::shared_ptr<Model> joyCon(bool left) {
    Maker k;
    k.type = left ? Type::JoyConL : Type::JoyConR;
    const float s = left ? 1.f : -1.f;  // modelled as the left one
    Body &b = *k.b;
    b.flat = [s](float x, float y) {
        const float r = x * s < 0 ? 16.5f : 2.0f;
        return box2(x, y, 17.9f, 51, r);
    };
    b.thick = 6.9f;
    b.grip = 6.9f;
    b.round = 3.2f;
    b.bend = b.top = b.crown = 0;
    const V3 col = left ? rgb(0x18b7dc) : rgb(0xff5346), bc = rgb(0x1c1d1f), ink = rgb(0xc9ccd2);
    const float sy = left ? 25.5f : -5, by = left ? -5 : 25.5f;
    k.well(-0.5f * s, sy, 10.2f, 3.4f);
    const auto bd = k.b;
    k.stick(left ? Pads::LS : Pads::RS, -0.5f * s, sy, 7.6f, rgb(0x1a1b1d), 4.6f, {-1, 0, 0}, 0.34f);
    const float g = 7.6f;
    if (left) {
        k.round(Pads::Up, -0.5f * s, by + g, 3.7f, 1.8f, bc, 3.6f, ink, 0.2f, 40, 0.3f);
        k.round(Pads::Down, -0.5f * s, by - g, 3.7f, 1.8f, bc, 3.6f, ink, 0.2f, 40, 0.3f);
        k.round(Pads::Left, -0.5f * s - g, by, 3.7f, 1.8f, bc, 3.6f, ink, 0.2f, 40, 0.3f);
        k.round(Pads::Right, -0.5f * s + g, by, 3.7f, 1.8f, bc, 3.6f, ink, 0.2f, 40, 0.3f);
        k.pill(Pads::Back, 11.5f, 43, 2.6f, 0.9f, 0.4f, 1.0f, bc);
        k.pill(Pads::Share, 7.5f, -26, 2.6f, 2.6f, 0.6f, 1.0f, bc);
    } else {
        k.round(Pads::Y, -0.5f * s, by + g, 3.7f, 1.8f, bc, 3.8f, ink, 0.2f, 40, 0.3f);
        k.round(Pads::A, -0.5f * s, by - g, 3.7f, 1.8f, bc, 3.8f, ink, 0.2f, 40, 0.3f);
        k.round(Pads::X, -0.5f * s - g, by, 3.7f, 1.8f, bc, 3.8f, ink, 0.2f, 40, 0.3f);
        k.round(Pads::B, -0.5f * s + g, by, 3.7f, 1.8f, bc, 3.8f, ink, 0.2f, 40, 0.3f);
        k.round(Pads::Start, -11.5f, 43, 2.7f, 1.0f, bc, 3.4f, ink, 0.1f);
        k.round(Pads::Guide, -7.5f, -26, 3.0f, 1.0f, bc, 0, WHITE, 0.1f);
    }
    k.body([=](const V3 &p, const V3 &) {
        Surface sf = Maker::plain(col, 22, 0.18f);
        if (Maker::inWell(*bd, p, 0.2f)) sf = Maker::plain(rgb(0x101113), 30, 0.12f);
        if (std::fabs(p.z) < 0.2f) sf.colour = sf.colour * 0.5f;
        return sf;
    }, 0.6f);
    // the rail on its straight side
    k.fixed([s](const V3 &p) { return roundBox(p - V3{s * 18.6f, 0, -1}, {1.6f, 47, 3.4f}, 0.6f); }, {s > 0 ? 16.f : -21.f, -49, -6}, {s > 0 ? 21.f : -16.f, 49, 4}, 0.6f, [](const V3 &, const V3 &) { return Maker::plain(rgb(0x1a1b1d), 40, 0.4f); });
    k.pill(Pads::P1, s * 13.2f, 14, 1.2f, 5, 1.0f, 0.8f, rgb(0x2b2c30), 0, 0, WHITE, true);
    k.pill(Pads::P2, s * 13.2f, -14, 1.2f, 5, 1.0f, 0.8f, rgb(0x2b2c30), 0, 0, WHITE, true);
    // shoulder and trigger follow the round end
    {
        Maker &m = k;
        const int bit = left ? Pads::LB : Pads::RB;
        const Field f = [=](const V3 &p) { return smax(bd->raw(p) - 0.8f, std::fmax(std::fmax(34 + (p.x * s) * 0.0f - p.y, p.x * s - 4), std::fabs(p.z - 2.5f) - 3.2f), 1.0f); };
        Part q;
        q.kind = Part::Button;
        q.bit = bit;
        q.axis = unit({s * 0.4f, -0.8f, -0.2f});
        q.travel = 0.8f;
        q.mesh = mesh(f, {-20, 32, -3}, {20, 54, 8}, 0.45f, &f);
        q.paint = [=](const V3 &, const V3 &, const Now &now, const Colours &c) { return Maker::lit(Maker::plain(bc, 40, 0.3f), Maker::on(now, bit), Maker::seen(now, bit), 0, c); };
        m.add(q);
        const int tb = left ? Pads::LT : Pads::RT;
        const Field t = [=](const V3 &p) {
            const float d = box2(p.x, p.y, 16.5f, 50, 15.5f);
            return extrude(std::fmax(std::fmax(d - 0.4f, 33 - p.y), p.x * s - 5), p.z + 11, 5.4f, 2);
        };
        Part r;
        r.kind = Part::Button;
        r.bit = tb;
        r.axis = unit({s * 0.4f, -0.8f, 0.2f});
        r.travel = 1.2f;
        r.mesh = mesh(t, {-19, 31, -18}, {19, 53, -4}, 0.5f, &t);
        r.paint = [=](const V3 &, const V3 &, const Now &now, const Colours &c) { return Maker::lit(Maker::plain(bc, 40, 0.3f), Maker::on(now, tb), Maker::seen(now, tb), 0, c); };
        m.add(r);
    }
    auto m = k.done(79, -0.22f, {0, 0, -4});
    return m;
}

std::shared_ptr<Model> stadia() {
    Maker k;
    k.type = Type::Stadia;
    Body &b = *k.b;
    b.out = Outline::mirrored({{0, 35}, {20, 35.5f}, {39, 36.5f}, {54, 35.5f}, {66, 30}, {74, 19}, {78.5f, 4}, {81, -14}, {81, -34}, {77.5f, -51}, {71, -62}, {63, -64}, {56.5f, -56.5f}, {51, -44.5f}, {45.5f, -34}, {37, -28.5f}, {25, -27}, {12, -26.5f}, {0, -26.5f}});
    b.thick = 14.5f;
    b.grip = 16;
    b.round = 13;
    b.bend = 0.0052f;
    b.bendFrom = -8;
    b.topFrom = 23;
    b.top = 0.011f;
    const V3 col = rgb(0xe9eaea), dark = rgb(0x2b2d31), orange = rgb(0xff6a3d);
    k.well(-27, -9, 12.4f, 5);
    k.well(27, -9, 12.4f, 5);
    const auto bd = k.b;
    k.stick(Pads::LS, -27, -9, 9.5f, rgb(0x34363b), 6, orange);
    k.stick(Pads::RS, 27, -9, 9.5f, rgb(0x34363b), 6, orange);
    k.cross4(-52, 12, 11, 3.9f, 2.3f, dark, 30, 0.25f, 0.5f);
    for (const auto &x : {std::tuple{int(Pads::A), 0.f, -1.f}, {int(Pads::B), 1.f, 0.f}, {int(Pads::X), -1.f, 0.f}, {int(Pads::Y), 0.f, 1.f}}) k.round(std::get<0>(x), 52 + 10.4f * std::get<1>(x), 12 + 10.4f * std::get<2>(x), 5.4f, 2, dark, 5.4f, rgb(0xd9dbe0), 0.5f, 40, 0.35f);
    k.pill(Pads::Back, -24, 22, 3.6f, 1.6f, 1.5f, 1.0f, dark);
    k.pill(Pads::Start, 24, 22, 3.6f, 1.6f, 1.5f, 1.0f, dark);
    k.round(Pads::Share, 11, 10, 3.1f, 1.0f, dark, 0);
    k.round(-1, -11, 10, 3.1f, 1.0f, dark, 0);
    k.round(Pads::Guide, 0, -8, 5, 1.0f, dark, 0, WHITE, 0.2f);
    k.print(Pads::Back, -24, 26.2f, 2, rgb(0x777a80));
    k.print(Pads::Start, 24, 26.2f, 2, rgb(0x777a80));
    k.print(Pads::Share, 11, 15, 2, rgb(0x777a80));
    k.body([=](const V3 &p, const V3 &n) {
        Surface s = Maker::plain(col, 16, 0.13f);
        if (Maker::inWell(*bd, p, 0.3f)) s = Maker::plain(rgb(0x34363b), 30, 0.12f);
        if (n.z < -0.35f) s = Maker::plain(rgb(0xd2d4d5), 10, 0.08f);
        return s;
    });
    k.shoulder(Pads::LB, 38, 64, 29, -7, 5, 0.9f, dark, 3.8f, rgb(0xb5b8be), 40, 0.3f, 0.25f);
    k.shoulder(Pads::RB, 38, 64, 29, -7, 5, 0.9f, dark, 3.8f, rgb(0xb5b8be), 40, 0.3f, 0.25f);
    const std::vector<Maker::Knot> blade{{-3, 4, 5.8f}, {2.2f, -2, 5.8f}, {4.2f, -8, 5.2f}, {1.6f, -15, 4.2f}, {2, -20, 3}};
    k.trigger(Pads::LT, 52, 29, -13, 9, blade, dark, 4.2f, rgb(0xb5b8be), 0.14f, 0.34f);
    k.trigger(Pads::RT, 52, 29, -13, 9, blade, dark, 4.2f, rgb(0xb5b8be), 0.14f, 0.34f);
    return k.done(92);
}

std::shared_ptr<Model> make(Type t) {
    switch (t) {
    case Type::Ps3: return ps3();
    case Type::Ps4: return ps4();
    case Type::Ps5: return ps5(false);
    case Type::Ps5Edge: return ps5(true);
    case Type::SwitchPro: return switchPro();
    case Type::JoyConL: return joyCon(true);
    case Type::JoyConR: return joyCon(false);
    case Type::Stadia: return stadia();
    case Type::Xbox360: case Type::XboxOne: case Type::XboxSeries: case Type::XboxElite: return xbox(t);
    default: return xbox(Type::Generic);
    }
}

QMutex g_lock;
QHash<int, std::shared_ptr<const Model>> g_models;
QString g_folder;
}  // namespace

std::shared_ptr<Model> makeModel(Type t) {
    const auto m = make(t);
    finish(*m);
    return m;
}

QString folder() {
    if (!g_folder.isEmpty()) return g_folder;
    const QString at = QCoreApplication::applicationDirPath() + QStringLiteral("/assets/pads");
    return QFile::exists(at) ? at : QCoreApplication::applicationDirPath() + QStringLiteral("/../assets/pads");
}

void setFolder(const QString &dir) {
    QMutexLocker l(&g_lock);
    g_folder = dir;
    g_models.clear();
}

std::vector<Type> modelTypes() { return {Type::XboxSeries, Type::XboxOne, Type::XboxElite, Type::Xbox360, Type::Ps5, Type::Ps5Edge, Type::Ps4, Type::Ps3, Type::SwitchPro, Type::JoyConL, Type::JoyConR, Type::GameCube, Type::GameCubeSwitch, Type::Stadia, Type::Generic}; }

bool ready(Type t) {
    QMutexLocker l(&g_lock);
    return g_models.contains(int(t == Type::Unknown ? Type::Generic : t));
}

std::shared_ptr<const Model> model(Type t) {
    if (t == Type::Unknown) t = Type::Generic;
    {
        QMutexLocker l(&g_lock);
        const auto it = g_models.constFind(int(t));
        if (it != g_models.constEnd()) return *it;
    }
    std::shared_ptr<const Model> m;
    QFile f(folder() + QLatin1Char('/') + Pads::typeKey(t) + QStringLiteral(".kpad"));
    if (f.open(QIODevice::ReadOnly)) m = load(f.readAll());
    if (!m) m = makeModel(t);
    QMutexLocker l(&g_lock);
    g_models.insert(int(t), m);
    return m;
}
}  // namespace P3
