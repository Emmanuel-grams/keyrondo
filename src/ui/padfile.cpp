#include "ui/padfile.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <cstring>

namespace P3 {
static constexpr char MAGIC[] = "KPAD1\n";

// ---------------------------------------------------------------------------------------------------- packing
namespace {
struct Writer {
    QByteArray b;
    void u32(quint32 v) { b.append(reinterpret_cast<const char *>(&v), 4); }
    void u16(quint16 v) { b.append(reinterpret_cast<const char *>(&v), 2); }
    void f32(float v) { b.append(reinterpret_cast<const char *>(&v), 4); }
    void bytes(const QByteArray &x) {
        u32(quint32(x.size()));
        b.append(x);
    }
    void var(quint32 v) {  // small numbers take little room
        while (v >= 128) b.append(char(v | 128)), v >>= 7;
        b.append(char(v));
    }
};

struct Reader {
    const QByteArray &b;
    qsizetype at = 0;
    bool ok = true;
    bool has(qsizetype n) { return ok = ok && n >= 0 && at + n <= b.size(); }
    quint32 u32() {
        quint32 v = 0;
        if (has(4)) std::memcpy(&v, b.constData() + at, 4), at += 4;
        return v;
    }
    quint16 u16() {
        quint16 v = 0;
        if (has(2)) std::memcpy(&v, b.constData() + at, 2), at += 2;
        return v;
    }
    float f32() {
        float v = 0;
        if (has(4)) std::memcpy(&v, b.constData() + at, 4), at += 4;
        return std::isfinite(v) ? v : (ok = false, 0.0f);
    }
    quint8 u8() { return has(1) ? quint8(b[at++]) : 0; }
    QByteArray bytes() {
        const quint32 n = u32();
        if (n > 64u << 20 || !has(n)) return ok = false, QByteArray();
        const QByteArray r = b.mid(at, n);
        at += n;
        return r;
    }
    quint32 var() {
        quint32 v = 0;
        for (int s = 0; s < 35; s += 7) {
            const quint8 c = u8();
            v |= quint32(c & 127) << s;
            if (!(c & 128)) break;
        }
        return v;
    }
};

// a direction as two numbers
void octahedron(const V3 &n, float *x, float *y) {
    const float s = std::fabs(n.x) + std::fabs(n.y) + std::fabs(n.z) + 1e-9f;
    float a = n.x / s, b = n.y / s;
    if (n.z < 0) {
        const float c = (1 - std::fabs(b)) * (a >= 0 ? 1.f : -1.f), d = (1 - std::fabs(a)) * (b >= 0 ? 1.f : -1.f);
        a = c, b = d;
    }
    *x = a, *y = b;
}
V3 fromOctahedron(float x, float y) {
    V3 n{x, y, 1 - std::fabs(x) - std::fabs(y)};
    if (n.z < 0) {
        const float a = (1 - std::fabs(n.y)) * (n.x >= 0 ? 1.f : -1.f), b = (1 - std::fabs(n.x)) * (n.y >= 0 ? 1.f : -1.f);
        n.x = a, n.y = b;
    }
    return unit(n);
}
quint16 unit16(float v) { return quint16(qBound(0, qRound((v * 0.5f + 0.5f) * 65535), 65535)); }
}  // namespace

QByteArray pack(const Packed &p) {
    Writer w;
    w.bytes(QJsonDocument(p.about).toJson(QJsonDocument::Compact));
    w.u32(quint32(p.parts.size()));
    for (const PackedPart &q : p.parts) {
        w.bytes(QJsonDocument(q.about).toJson(QJsonDocument::Compact));
        V3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
        for (const Vertex &v : q.v) {
            lo = {std::fmin(lo.x, v.p.x), std::fmin(lo.y, v.p.y), std::fmin(lo.z, v.p.z)};
            hi = {std::fmax(hi.x, v.p.x), std::fmax(hi.y, v.p.y), std::fmax(hi.z, v.p.z)};
        }
        for (const float f : {lo.x, lo.y, lo.z, hi.x, hi.y, hi.z}) w.f32(f);
        w.u32(quint32(q.v.size()));
        w.u32(quint32(q.i.size()));
        const auto part = [](float v, float a, float b) { return quint16(b > a ? qBound(0, qRound((v - a) / (b - a) * 65535), 65535) : 0); };
        // one kind of number after the other, as differences: that packs better
        const auto column = [&](const std::function<quint16(const Vertex &)> &f) {
            quint16 was = 0;
            QByteArray a, c;
            for (const Vertex &v : q.v) {
                const quint16 x = f(v), d = quint16(x - was);
                was = x;
                a.append(char(d & 255));
                c.append(char(d >> 8));
            }
            w.b.append(a);
            w.b.append(c);
        };
        column([&](const Vertex &v) { return part(v.p.x, lo.x, hi.x); });
        column([&](const Vertex &v) { return part(v.p.y, lo.y, hi.y); });
        column([&](const Vertex &v) { return part(v.p.z, lo.z, hi.z); });
        for (int k = 0; k < 2; ++k)
            column([&](const Vertex &v) {
                float x, y;
                octahedron(v.n, &x, &y);
                return unit16(k ? y : x);
            });
        for (const Vertex &v : q.v) w.b.append(char(qBound(0, qRound(v.ao * 255), 255)));
        qint64 was = 0;
        for (const quint32 i : q.i) {
            const qint64 d = qint64(i) - was;
            was = i;
            w.var(quint32(d < 0 ? (-d << 1) - 1 : d << 1));
        }
    }
    return QByteArray(MAGIC) + qCompress(w.b, 9);
}

bool unpack(const QByteArray &file, Packed *p, QString *error) {
    const auto no = [&](const char *why) {
        if (error) *error = QString::fromLatin1(why);
        return false;
    };
    if (!file.startsWith(MAGIC)) return no("not such a file");
    const QByteArray all = qUncompress(file.mid(qsizetype(sizeof MAGIC) - 1));
    if (all.isEmpty()) return no("damaged");
    Reader r{all};
    p->about = QJsonDocument::fromJson(r.bytes()).object();
    const quint32 parts = r.u32();
    if (parts > 254) return no("too many parts");
    for (quint32 k = 0; k < parts && r.ok; ++k) {
        PackedPart q;
        q.about = QJsonDocument::fromJson(r.bytes()).object();
        V3 lo, hi;
        for (float *f : {&lo.x, &lo.y, &lo.z, &hi.x, &hi.y, &hi.z}) *f = r.f32();
        const quint32 nv = r.u32(), ni = r.u32();
        if (nv > 4000000 || ni > 12000000 || ni % 3 || !r.has(qsizetype(nv) * 11 + ni)) return no("damaged");
        q.v.resize(nv);
        const auto column = [&](const std::function<void(Vertex &, quint16)> &f) {
            const char *a = all.constData() + r.at, *c = a + nv;
            quint16 was = 0;
            for (quint32 i = 0; i < nv; ++i) {
                was = quint16(was + (quint8(a[i]) | quint8(c[i]) << 8));
                f(q.v[i], was);
            }
            r.at += qsizetype(nv) * 2;
        };
        const auto back = [](quint16 x, float a, float b) { return a + (b - a) * float(x) / 65535; };
        column([&](Vertex &v, quint16 x) { v.p.x = back(x, lo.x, hi.x); });
        column([&](Vertex &v, quint16 x) { v.p.y = back(x, lo.y, hi.y); });
        column([&](Vertex &v, quint16 x) { v.p.z = back(x, lo.z, hi.z); });
        column([&](Vertex &v, quint16 x) { v.n.x = float(x) / 65535 * 2 - 1; });
        column([&](Vertex &v, quint16 x) { v.n = fromOctahedron(v.n.x, float(x) / 65535 * 2 - 1); });
        for (quint32 i = 0; i < nv; ++i) q.v[i].ao = float(quint8(all[r.at + i])) / 255;
        r.at += nv;
        q.i.resize(ni);
        qint64 was = 0;
        for (quint32 i = 0; i < ni && r.ok; ++i) {
            const quint32 z = r.var();
            was += z & 1 ? -qint64((z + 1ull) >> 1) : qint64(z >> 1);
            if (was < 0 || was >= qint64(nv)) return no("damaged");
            q.i[i] = quint32(was);
        }
        p->parts.push_back(std::move(q));
    }
    return r.ok && !p->parts.empty() ? true : no("damaged");
}

// --------------------------------------------------------------------------------------------------- the model
static V3 vec(const QJsonValue &v, const V3 &def = {}) {
    const QJsonArray a = v.toArray();
    return a.size() == 3 ? V3{float(a[0].toDouble()), float(a[1].toDouble()), float(a[2].toDouble())} : def;
}

std::shared_ptr<Model> load(const QByteArray &file, QString *error) {
    Packed k;
    if (!unpack(file, &k, error)) return nullptr;
    auto m = std::make_shared<Model>();
    m->title = k.about["title"].toString();
    m->author = k.about["author"].toString();
    m->url = k.about["url"].toString();
    m->licence = k.about["licence"].toString();
    m->name = k.about["name"].toString();
    m->size = qBound(20.0f, float(k.about["size"].toDouble(90)), 400.0f);
    m->middle = vec(k.about["middle"]);
    m->rest = M3::x(float(k.about["rest"].toDouble(0.36)));
    for (PackedPart &q : k.parts) {
        Part p;
        const QJsonObject &o = q.about;
        const QString kind = o["kind"].toString();
        p.kind = kind == QLatin1String("button") ? Part::Button : kind == QLatin1String("stick") ? Part::Stick : kind == QLatin1String("trigger") ? Part::Trigger : kind == QLatin1String("cross") ? Part::Cross : Part::Fixed;
        p.bit = qBound(-1, o["bit"].toInt(-1), int(Pads::Bits) - 1);
        p.at = vec(o["at"]);
        p.travel = float(o["travel"].toDouble(0.9));
        p.axis = vec(o["axis"], {0, 0, -1});
        Surface own;
        own.colour = vec(o["colour"], {0.5f, 0.5f, 0.5f});
        own.gloss = qBound(2.0f, float(o["gloss"].toDouble(24)), 300.0f);
        own.shine = qBound(0.0f, float(o["shine"].toDouble(0.2)), 2.0f);
        own.glow = qBound(0.0f, float(o["glow"].toDouble()), 4.0f);
        p.grid = qBound(-1.0f, float(o["grid"].toDouble(-1)), 50.0f);
        auto mesh = std::make_shared<Mesh>();
        mesh->v = std::move(q.v);
        mesh->i = std::move(q.i);
        if (!mesh->v.empty()) {
            mesh->lo = mesh->hi = mesh->v[0].p;
            for (const Vertex &v : mesh->v) {
                mesh->lo = {std::fmin(mesh->lo.x, v.p.x), std::fmin(mesh->lo.y, v.p.y), std::fmin(mesh->lo.z, v.p.z)};
                mesh->hi = {std::fmax(mesh->hi.x, v.p.x), std::fmax(mesh->hi.y, v.p.y), std::fmax(mesh->hi.z, v.p.z)};
                p.reach = std::fmax(p.reach, length(v.p));
            }
            p.reach += 3;
        }
        p.mesh = mesh;
        for (const auto &x : o["labels"].toArray()) {
            const QJsonObject l = x.toObject();
            p.labels.push_back({l["bit"].toInt(-1), vec(l["at"]), vec(l["u"], {1, 0, 0}), vec(l["v"], {0, 1, 0}), float(l["size"].toDouble()), vec(l["ink"], {1, 1, 1}), l["lit"].toBool(true)});
        }
        const int bit = p.bit;
        const V3 ax = p.axis, lo = mesh->lo, hi = mesh->hi;
        switch (p.kind) {
        case Part::Button:
            p.paint = [=](const V3 &, const V3 &n, const Now &now, const Colours &c) {
                const bool on = bit >= 0 && (now.pressed & Pads::bit(bit)), seen = bit >= 0 && (now.seen & Pads::bit(bit));
                return lit(own, on ? 1.f : 0.f, seen, std::fabs(dot(unit(n), ax)) < 0.55f ? 1.f : 0.f, c);
            };
            break;
        case Part::Stick:
            p.paint = [=](const V3 &q, const V3 &n, const Now &now, const Colours &c) {
                Surface s = own;
                const bool left = bit == Pads::LS;
                const float by = clamp(std::hypot(float(left ? now.s.lx : now.s.rx), float(left ? now.s.ly : now.s.ry)), 0, 1);
                if (by > 0.08f && q.z > hi.z - 6) s.colour = mix(s.colour, c.accent * 0.74f, 0.62f * by), s.glow = 0.08f * by;
                if ((now.pressed & Pads::bit(bit)) && q.z > hi.z - 6) s = lit(s, 1, false, 0, c);
                if ((now.seen & Pads::bit(bit)) && std::fabs(unit(n).z) < 0.4f && q.z > hi.z - 3.5f) s.colour = mix(s.colour, c.seen, 0.85f), s.glow = 0.1f;
                return s;
            };
            break;
        case Part::Trigger:
            p.paint = [=](const V3 &q, const V3 &n, const Now &now, const Colours &c) {
                Surface s = own;
                const float v = float(bit == Pads::LT ? now.s.lt : now.s.rt), along = (hi.z - q.z) / std::fmax(1.0f, hi.z - lo.z);  // 1 at its tip
                if (v > 0 && along > 1 - v - 0.02f) s = lit(s, 0.4f + 0.6f * v, false, 0, c);
                if ((now.seen & Pads::bit(bit)) && std::fabs(unit(n).x) > 0.75f) s.colour = mix(s.colour, c.seen, 0.6f), s.glow = 0.08f;
                return s;
            };
            break;
        case Part::Cross:
            p.paint = [=](const V3 &q, const V3 &n, const Now &now, const Colours &c) {
                const bool side = std::fabs(q.x) > std::fabs(q.y);
                const int b = side ? (q.x > 0 ? Pads::Right : Pads::Left) : (q.y > 0 ? Pads::Up : Pads::Down);
                const float r = std::hypot(q.x, q.y), most = std::fmax(hi.x, hi.y);
                return lit(own, (now.pressed & Pads::bit(b)) && r > most * 0.28f ? 1.f : 0.f, (now.seen & Pads::bit(b)) && r > most * 0.8f, unit(n).z < 0.7f ? 1.f : 0.f, c);
            };
            break;
        default: p.paint = [own](const V3 &, const V3 &, const Now &, const Colours &) { return own; };
        }
        m->parts.push_back(std::move(p));
    }
    finish(*m);
    std::stable_sort(m->parts.begin(), m->parts.end(), [](const Part &x, const Part &y) { return (x.kind == Part::Fixed) > (y.kind == Part::Fixed); });
    return m;
}
}  // namespace P3
