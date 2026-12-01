// Reads what's needed of a binary glTF file (.glb): triangles with their materials and pictures.
#pragma once
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVector>
#include <algorithm>
#include <cstring>

#include "ui/pad3d.h"

namespace Glb {
using P3::V3;

struct Vert {
    V3 p, n;
    float u = 0, v = 0;
};
struct Material {
    QString name;
    V3 colour{1, 1, 1};  // linear
    float rough = 0.6f, metal = 0, glow = 0, alpha = 1;
    int image = -1;
};
struct Piece {            // one primitive
    QString node;
    int material = -1;
    std::vector<Vert> v;
    std::vector<quint32> i;
};
struct File {
    std::vector<Piece> pieces;
    std::vector<Material> materials;
    std::vector<QImage> images;
    QString error;
};

struct M4 {
    double m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};  // by columns
    M4 operator*(const M4 &o) const {
        M4 r;
        for (int c = 0; c < 4; ++c)
            for (int w = 0; w < 4; ++w) {
                double s = 0;
                for (int k = 0; k < 4; ++k) s += m[k * 4 + w] * o.m[c * 4 + k];
                r.m[c * 4 + w] = s;
            }
        return r;
    }
    V3 point(const V3 &p) const { return {float(m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12]), float(m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13]), float(m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14])}; }
    V3 dir(const V3 &n) const {  // of a normal: with the cofactors, so that any scale is fine
        const double a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
        return P3::unit({float((e * i - f * h) * n.x + (f * g - d * i) * n.y + (d * h - e * g) * n.z), float((c * h - b * i) * n.x + (a * i - c * g) * n.y + (b * g - a * h) * n.z), float((b * f - c * e) * n.x + (c * d - a * f) * n.y + (a * e - b * d) * n.z)});
    }
    double det() const { return m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) + m[8] * (m[1] * m[6] - m[5] * m[2]); }
};

inline File load(const QString &path) {
    File out;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return out.error = QStringLiteral("can't be opened"), out;
    const QByteArray all = f.readAll();
    if (all.size() < 28 || all.left(4) != "glTF") return out.error = QStringLiteral("not a GLB file"), out;
    const auto u32 = [&](qsizetype at) {
        quint32 v = 0;
        if (at + 4 <= all.size()) std::memcpy(&v, all.constData() + at, 4);
        return v;
    };
    const qsizetype jn = u32(12);
    if (20 + jn + 8 > all.size()) return out.error = QStringLiteral("cut off"), out;
    const QJsonObject j = QJsonDocument::fromJson(all.mid(20, jn)).object();
    const QByteArray bin = all.mid(28 + jn, u32(20 + jn));
    const QJsonArray views = j["bufferViews"].toArray(), accs = j["accessors"].toArray(), nodes = j["nodes"].toArray(), meshes = j["meshes"].toArray(), textures = j["textures"].toArray();
    // numbers of an accessor, as doubles
    const auto read = [&](int acc, int want) {
        std::vector<double> r;
        const QJsonObject a = accs.at(acc).toObject(), v = views.at(a["bufferView"].toInt()).toObject();
        const int type = a["componentType"].toInt(), n = a["count"].toInt();
        const QString t = a["type"].toString();
        const int comps = t == QLatin1String("SCALAR") ? 1 : t == QLatin1String("VEC2") ? 2 : t == QLatin1String("VEC3") ? 3 : 4;
        const int size = type == 5126 || type == 5125 ? 4 : type == 5122 || type == 5123 ? 2 : 1;
        const qint64 stride = v["byteStride"].toInt(comps * size), base = qint64(v["byteOffset"].toDouble()) + qint64(a["byteOffset"].toDouble());
        const bool norm = a["normalized"].toBool();
        if (n < 0 || n > 20000000 || comps < want) return r;
        r.resize(size_t(n) * size_t(want));
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < want; ++c) {
                const qint64 at = base + i * stride + c * size;
                if (at < 0 || at + size > bin.size()) return std::vector<double>();
                const char *p = bin.constData() + at;
                double x = 0;
                if (type == 5126) {
                    float q;
                    std::memcpy(&q, p, 4);
                    x = q;
                } else if (type == 5125) {
                    quint32 q;
                    std::memcpy(&q, p, 4);
                    x = q;
                } else if (type == 5123) {
                    quint16 q;
                    std::memcpy(&q, p, 2);
                    x = norm ? q / 65535.0 : q;
                } else if (type == 5122) {
                    qint16 q;
                    std::memcpy(&q, p, 2);
                    x = norm ? qMax(q / 32767.0, -1.0) : q;
                } else if (type == 5121) x = norm ? quint8(*p) / 255.0 : quint8(*p);
                else x = norm ? qMax(qint8(*p) / 127.0, -1.0) : qint8(*p);
                r[size_t(i) * size_t(want) + size_t(c)] = x;
            }
        return r;
    };
    for (const auto &x : j["images"].toArray()) {
        const QJsonObject v = views.at(x.toObject()["bufferView"].toInt()).toObject();
        out.images.push_back(QImage::fromData(bin.mid(qsizetype(v["byteOffset"].toDouble()), qsizetype(v["byteLength"].toDouble()))));
    }
    struct Tex {
        double ox = 0, oy = 0, sx = 1, sy = 1;
    };
    std::vector<Tex> moves;
    for (const auto &x : j["materials"].toArray()) {
        const QJsonObject o = x.toObject(), p = o["pbrMetallicRoughness"].toObject();
        Material m;
        m.name = o["name"].toString();
        const QJsonArray c = p["baseColorFactor"].toArray();
        if (c.size() == 4) m.colour = {float(c[0].toDouble()), float(c[1].toDouble()), float(c[2].toDouble())}, m.alpha = float(c[3].toDouble());
        m.rough = float(p["roughnessFactor"].toDouble(1));
        m.metal = float(p["metallicFactor"].toDouble(1));
        const QJsonArray e = o["emissiveFactor"].toArray();
        if (e.size() == 3) {
            const float k = float(qMax(qMax(e[0].toDouble(), e[1].toDouble()), e[2].toDouble()));
            if (k > 0.1f) m.glow = k, m.colour = {float(e[0].toDouble()), float(e[1].toDouble()), float(e[2].toDouble())};
        }
        Tex mv;
        if (p.contains("baseColorTexture")) {
            const QJsonObject t = p["baseColorTexture"].toObject();
            m.image = textures.at(t["index"].toInt()).toObject()["source"].toInt(-1);
            const QJsonObject tr = t["extensions"].toObject()["KHR_texture_transform"].toObject();
            const QJsonArray off = tr["offset"].toArray(), sc = tr["scale"].toArray();
            if (off.size() == 2) mv.ox = off[0].toDouble(), mv.oy = off[1].toDouble();
            if (sc.size() == 2) mv.sx = sc[0].toDouble(), mv.sy = sc[1].toDouble();
            if (p.contains("roughnessFactor") == false || p.contains("metallicRoughnessTexture")) m.rough = 0.55f, m.metal = 0;
        }
        out.materials.push_back(m);
        moves.push_back(mv);
    }
    const std::function<void(int, const M4 &, const QString &, int)> walk = [&](int n, const M4 &up, const QString &name, int depth) {
        if (depth > 60 || n < 0 || n >= nodes.size()) return;
        const QJsonObject o = nodes.at(n).toObject();
        M4 m;
        if (const QJsonArray a = o["matrix"].toArray(); a.size() == 16)
            for (int i = 0; i < 16; ++i) m.m[i] = a[i].toDouble();
        else {
            const QJsonArray t = o["translation"].toArray(), r = o["rotation"].toArray(), s = o["scale"].toArray();
            const double x = r.size() == 4 ? r[0].toDouble() : 0, y = r.size() == 4 ? r[1].toDouble() : 0, z = r.size() == 4 ? r[2].toDouble() : 0, w = r.size() == 4 ? r[3].toDouble() : 1;
            const double sx = s.size() == 3 ? s[0].toDouble() : 1, sy = s.size() == 3 ? s[1].toDouble() : 1, sz = s.size() == 3 ? s[2].toDouble() : 1;
            m.m[0] = (1 - 2 * (y * y + z * z)) * sx, m.m[1] = 2 * (x * y + z * w) * sx, m.m[2] = 2 * (x * z - y * w) * sx;
            m.m[4] = 2 * (x * y - z * w) * sy, m.m[5] = (1 - 2 * (x * x + z * z)) * sy, m.m[6] = 2 * (y * z + x * w) * sy;
            m.m[8] = 2 * (x * z + y * w) * sz, m.m[9] = 2 * (y * z - x * w) * sz, m.m[10] = (1 - 2 * (x * x + y * y)) * sz;
            if (t.size() == 3) m.m[12] = t[0].toDouble(), m.m[13] = t[1].toDouble(), m.m[14] = t[2].toDouble();
        }
        const M4 all4 = up * m;
        const QString own = o["name"].toString();
        if (o.contains("mesh")) {
            for (const auto &q : meshes.at(o["mesh"].toInt()).toObject()["primitives"].toArray()) {
                const QJsonObject pr = q.toObject(), at = pr["attributes"].toObject();
                if (pr["mode"].toInt(4) != 4) continue;
                const auto pos = read(at["POSITION"].toInt(), 3);
                const auto nor = at.contains("NORMAL") ? read(at["NORMAL"].toInt(), 3) : std::vector<double>();
                const auto uv = at.contains("TEXCOORD_0") ? read(at["TEXCOORD_0"].toInt(), 2) : std::vector<double>();
                Piece p;
                p.node = name.isEmpty() ? own : own.startsWith(QLatin1String("Object_")) ? name : own;
                p.material = pr["material"].toInt(-1);
                const Tex mv = p.material >= 0 && size_t(p.material) < moves.size() ? moves[size_t(p.material)] : Tex();
                p.v.resize(pos.size() / 3);
                for (size_t i = 0; i < p.v.size(); ++i) {
                    p.v[i].p = all4.point({float(pos[i * 3]), float(pos[i * 3 + 1]), float(pos[i * 3 + 2])});
                    if (nor.size() == pos.size()) p.v[i].n = all4.dir({float(nor[i * 3]), float(nor[i * 3 + 1]), float(nor[i * 3 + 2])});
                    if (uv.size() / 2 == p.v.size()) p.v[i].u = float(uv[i * 2] * mv.sx + mv.ox), p.v[i].v = float(uv[i * 2 + 1] * mv.sy + mv.oy);
                }
                if (pr.contains("indices"))
                    for (const double d : read(pr["indices"].toInt(), 1)) p.i.push_back(quint32(d));
                else
                    for (size_t i = 0; i < p.v.size(); ++i) p.i.push_back(quint32(i));
                p.i.resize(p.i.size() / 3 * 3);
                p.i.erase(std::remove_if(p.i.begin(), p.i.end(), [](quint32) { return false; }), p.i.end());
                bool good = true;
                for (const quint32 i : p.i) good &= i < p.v.size();
                if (!good || p.v.empty()) continue;
                if (all4.det() < 0)
                    for (size_t t = 0; t + 2 < p.i.size(); t += 3) std::swap(p.i[t + 1], p.i[t + 2]);
                out.pieces.push_back(std::move(p));
            }
        }
        for (const auto &c : o["children"].toArray()) walk(c.toInt(), all4, own.startsWith(QLatin1String("Object_")) ? name : own, depth + 1);
    };
    const QJsonArray scenes = j["scenes"].toArray();
    for (const auto &n : scenes.at(j["scene"].toInt()).toObject()["nodes"].toArray()) walk(n.toInt(), M4(), {}, 0);
    return out;
}
}  // namespace Glb
