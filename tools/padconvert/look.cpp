// padlook <glb> <picture.png> <axes> <width> <lean> [node filter]: a model from three sides, in its own colours and in its loose
// pieces, numbered. For finding out which piece is what.
#include <QDebug>
#include <QGuiApplication>
#include <QPainter>

#include "pieces.h"

using namespace P3;

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    const QStringList a = app.arguments();
    if (a.size() < 6) return 2;
    Glb::File f = Glb::load(a[1]);
    if (!f.error.isEmpty()) {
        qWarning() << f.error;
        return 1;
    }
    const QString only = a.value(6);
    arrange(f, a[3], a[4].toFloat(), a[5].toFloat(), [&](const Glb::Piece &p) {
        if (only.isEmpty()) return true;
        for (const QString &w : only.split(QLatin1Char('|')))
            if (p.node.contains(w)) return true;
        return false;
    });
    const auto ls = loose(f);
    V3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (const auto &l : ls) lo = {std::fmin(lo.x, l.lo.x), std::fmin(lo.y, l.lo.y), std::fmin(lo.z, l.lo.z)}, hi = {std::fmax(hi.x, l.hi.x), std::fmax(hi.y, l.hi.y), std::fmax(hi.z, l.hi.z)};
    qInfo("box %.1f x %.1f x %.1f mm, %d loose pieces", double(hi.x - lo.x), double(hi.y - lo.y), double(hi.z - lo.z), int(ls.size()));
    const auto build = [&](bool own) {
        auto m = std::make_shared<Model>();
        for (const auto &l : ls) {
            const auto &pc = f.pieces[size_t(l.piece)];
            Part p;
            p.mesh = std::make_shared<Mesh>();
            for (const quint32 t : l.tris)
                for (quint32 k = 0; k < 3; ++k) {
                    Vertex v;
                    v.p = pc.v[pc.i[t + k]].p;
                    v.n = pc.v[pc.i[t + k]].n;
                    p.mesh->i.push_back(quint32(p.mesh->v.size()));
                    p.mesh->v.push_back(v);
                }
            const Glb::Material mt = l.material >= 0 ? f.materials[size_t(l.material)] : Glb::Material();
            const V3 c = own ? V3{std::fmax(mt.colour.x, 0.012f), std::fmax(mt.colour.y, 0.012f), std::fmax(mt.colour.z, 0.012f)} : rgb(quint32(qHash(l.id * 7919 + 13)) & 0xffffff);
            p.paint = [c](const V3 &, const V3 &, const Now &, const Colours &) { return Surface{c, 24, 0.2f, 0}; };
            m->parts.push_back(p);
        }
        m->size = float(qMax(88.0, double(length(hi - lo)) * 0.52));
        return m;
    };
    QImage all(1800, 1500, QImage::Format_ARGB32_Premultiplied);
    all.fill(QColor(0x30, 0x32, 0x38));
    QPainter p(&all);
    QFont font(QStringLiteral("Segoe UI"));
    font.setPixelSize(13);
    font.setBold(true);
    p.setFont(font);
    const M3 views[] = {M3(), M3::x(1.3f), M3::y(float(M_PI)), M3::x(0.25f) * M3::y(0.5f)};
    for (int k = 0; k < 4; ++k) {
        const QPoint at((k % 2) * 900, (k / 2) * 750);
        Scene s;
        s.setModel(build(k == 0 || k == 3));
        s.setColours({rgb(0xff7a3d), rgb(0x7fc99a), rgb(0xffffff)});
        s.setView(views[k], {900, 750}, 1, 2);
        s.update({});
        p.drawImage(at, s.image());
        if (k == 3) continue;
        for (const auto &l : ls) {
            const QPointF q = [&] {
                const V3 c = views[k] * l.mid();
                const float size = s.model()->size, d = 520, foc = std::fmin(1800 / (2.06f * size), 1500 / (1.42f * size)) * d / 2;
                return QPointF(450 + c.x * foc / (d - c.z), 375 - c.y * foc / (d - c.z));
            }();
            if (l.tris.size() < 8 || l.size().x > (hi.x - lo.x) * 0.7f) continue;
            p.setPen(Qt::black);
            p.drawText(QPointF(at) + q + QPointF(1, 1), QString::number(l.id));
            p.setPen(Qt::yellow);
            p.drawText(QPointF(at) + q, QString::number(l.id));
        }
    }
    p.end();
    all.save(a[2]);
    for (const auto &l : ls) {
        if (l.tris.size() < 2) continue;
        qInfo().noquote() << QStringLiteral("%1 tris %2 mat %3 %4 mid %5 %6 %7 size %8 %9 %10").arg(l.id, 3).arg(l.tris.size(), 6).arg(l.material, 2).arg(l.node.left(22), -22).arg(double(l.mid().x), 6, 'f', 1).arg(double(l.mid().y), 6, 'f', 1).arg(double(l.mid().z), 6, 'f', 1).arg(double(l.size().x), 6, 'f', 1).arg(double(l.size().y), 6, 'f', 1).arg(double(l.size().z), 6, 'f', 1);
    }
    return 0;
}
