// Keyrondo's start, after Lyrelight's title: the icon comes together out of its parts (the key drops in, the two arrows
// come round it) and the name appears letter by letter; then the key becomes a beam of light and the window opens from
// it. About two seconds; a key, a click or the wheel ends it at once, and with less movement there is none.
#include <QCoreApplication>
#include <QFile>
#include <QFontMetricsF>
#include <QIcon>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QWidget>
#include <cmath>
#include <memory>

#include "ui/motion.h"
#include "ui/theme.h"

namespace Motion {
namespace {
double unit(double x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
double smooth(double x) {
    x = unit(x);
    return x * x * x * (x * (6 * x - 15) + 10);
}
double outExpo(double x) {
    x = unit(x);
    return x >= 1 ? 1 : 1 - std::exp2(-9 * x);
}
double outBack(double x) {  // a little past 1, and back
    x = unit(x) - 1;
    return 1 + 2.2 * x * x * x + 1.2 * x * x;
}
double ramp(double t, double a, double b) { return unit((t - a) / (b - a)); }

// in the title's seconds, as Lyrelight times it: when the title goes, when its beam opens, and how long the window takes
// to open; played PACE times as fast (Lyrelight's own takes almost four seconds, which is long for a tool)
constexpr double OUT = 2.0, OPENS = .40, TAKES = 1.15, PACE = 1.7;

// A picture that can be out of focus: itself at the size it is drawn, and halved again and again; between two of them
// it is a mix of both, as a graphics card's mipmaps are.
class Blurry {
public:
    Blurry() = default;
    Blurry(const QImage &img, double px, double room) {  // px: how wide it is drawn, in pixels of the screen
        if (img.isNull()) return;
        const int pad = qRound(qMax(img.width(), img.height()) * room);  // so that what blurs doesn't end at its edge
        QImage all(img.width() + 2 * pad, img.height() + 2 * pad, QImage::Format_ARGB32_Premultiplied);
        all.fill(Qt::transparent);
        {
            QPainter q(&all);
            q.drawImage(pad, pad, img);
        }
        m_padX = double(pad) / img.width();
        m_padY = double(pad) / img.height();
        QSize s = (QSizeF(all.size()) * (px / img.width())).toSize();
        for (int i = 0; i < 9 && s.width() >= 2 && s.height() >= 2; ++i, s /= 2)
            m_levels << all.scaled(s, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }
    bool isNull() const { return m_levels.isEmpty(); }
    QRectF around(const QRectF &r) const { return r.adjusted(-r.width() * m_padX, -r.height() * m_padY, r.width() * m_padX, r.height() * m_padY); }
    // what to draw for this blur (0 sharp, 1 as if halved, 2 as if quartered…), over around() of where it goes
    const QImage &at(double blur) const {
        blur = qBound(0.0, blur, double(m_levels.size() - 1));
        const int i = int(blur);
        const double f = blur - i;
        if (f < .03 || i + 1 >= m_levels.size()) return m_levels[i];
        if (f > .97) return m_levels[i + 1];
        const QImage &a = m_levels[i];
        if (m_mix.size() != a.size()) m_mix = QImage(a.size(), QImage::Format_ARGB32_Premultiplied);
        m_mix.fill(Qt::transparent);
        QPainter q(&m_mix);
        q.setRenderHint(QPainter::SmoothPixmapTransform);
        q.setOpacity(1 - f);
        q.drawImage(0, 0, a);
        q.setCompositionMode(QPainter::CompositionMode_Plus);
        q.setOpacity(f);
        q.drawImage(QRectF(QPointF(), a.size()), m_levels[i + 1]);
        return m_mix;
    }

private:
    QList<QImage> m_levels;
    mutable QImage m_mix;
    double m_padX = 0, m_padY = 0;
};

struct Rgb {
    double r, g, b;
};

enum class Kind { Glow, Streak, Beam };

// Light, as Lyrelight's shader makes it: added to what is there, so it only ever brightens
QImage light(Kind kind, Rgb c) {
    const QSize s = kind == Kind::Glow ? QSize(128, 128) : kind == Kind::Streak ? QSize(512, 96) : QSize(64, 256);
    QImage img(s, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < s.height(); ++y) {
        auto *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        const double vy = (y + .5) / s.height() * 2 - 1;
        for (int x = 0; x < s.width(); ++x) {
            const double vx = (x + .5) / s.width() * 2 - 1;
            double r = 0, g = 0, b = 0;
            if (kind == Kind::Glow) {  // round, bright in the middle
                const double k = std::pow(qMax(1 - std::hypot(vx, vy), 0.0), 3);
                r = c.r * k, g = c.g * k, b = c.b * k;
            } else if (kind == Kind::Streak) {  // as bright light makes in a wide lens
                const double yy = vy * 9, edge = 1 - vx * vx;
                const double k = std::exp(-yy * yy) * std::exp(-std::abs(vx) * 3) * edge;
                const double core = std::exp(-yy * yy * 14) * std::exp(-std::abs(vx) * 1.6) * edge;
                r = c.r * k * .55 + (c.r * .5 + .5) * core * .8;
                g = c.g * k * .55 + (c.g * .5 + .5) * core * .8;
                b = c.b * k * .55 + (c.b * .5 + .5) * core * .8;
            } else {  // upright, fading out at both ends
                const double xx = vx * 3, e = unit((std::abs(vy) - .72) / .28), ends = 1 - e * e * (3 - 2 * e);
                const double k = ends * (std::exp(-xx * xx * 10) + .30 * std::exp(-xx * xx));
                r = c.r * k, g = c.g * k, b = c.b * k;
            }
            r = unit(r), g = unit(g), b = unit(b);
            line[x] = qRgba(qRound(r * 255), qRound(g * 255), qRound(b * 255), qRound(qMax(r, qMax(g, b)) * 255));
        }
    }
    return img;
}

QImage part(const QString &name) {
    for (const QString &dir : {QCoreApplication::applicationDirPath() + QStringLiteral("/assets/"), QCoreApplication::applicationDirPath() + QStringLiteral("/../assets/")}) {
        const QString f = dir + QStringLiteral("title-") + name + QStringLiteral(".png");
        if (QFile::exists(f)) return QImage(f).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }
    return {};
}

struct Title {
    bool plain = false;  // high contrast: the parts and the name, no light
    QColor ground;
    Blurry tile, left, right, key;
    struct Letter {
        Blurry img;
        double w, h, mid;  // for a letter size of 1
    };
    QList<Letter> letters;
    double width = 0;  // of the whole name, for a letter size of 1
    QImage orange, blue, line, streakOrange, streakBlue, beam, point, edgeOrange, edgeBlue, edgeWhite;

    Title(QWidget *page, const QString &name) {
        plain = Theme::high();
        ground = plain ? Theme::BG : QColor(0, 0, 0);
        const double dpr = page->devicePixelRatioF(), u = qMin(page->width() / 1500.0, page->height() / 900.0);
        const double size = 300 * u * dpr;
        const QImage parts[] = {part(QStringLiteral("tile")), part(QStringLiteral("left")), part(QStringLiteral("right")), part(QStringLiteral("key"))};
        if (!parts[0].isNull() && !parts[1].isNull() && !parts[2].isNull() && !parts[3].isNull()) {
            tile = Blurry(parts[0], size, .25);
            left = Blurry(parts[1], size, .25);
            right = Blurry(parts[2], size, .25);
            key = Blurry(parts[3], size, .25);
        } else {  // the whole icon then
            tile = Blurry(Theme::appIcon().pixmap(256).toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied), size, .25);
        }
        // the name, one letter at a time
        const int px = qMax(8, qRound(118 * u * dpr)), pad = qRound(px * .3);
        QFont f = page->font();
        f.setPixelSize(px);
        f.setWeight(QFont::Light);
        const QFontMetricsF fm(f);
        double x = 0;
        for (const QChar ch : name) {
            const double adv = fm.horizontalAdvance(ch);
            QImage img(int(adv) + 2 * pad, int(fm.height()) + 2 * pad, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::transparent);
            QPainter q(&img);
            q.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
            QPainterPath path;
            path.addText(pad, pad + fm.ascent(), f, QString(ch));
            if (plain) {
                q.fillPath(path, Theme::TEXT);
            } else {
                QLinearGradient g(0, pad, 0, pad + fm.height());
                g.setColorAt(0, QColor(0xff, 0xff, 0xff));
                g.setColorAt(1, QColor(0xc9, 0xcf, 0xe4));
                q.fillPath(path, g);
            }
            q.end();
            letters << Letter{Blurry(img, img.width(), 0), img.width() / double(px), img.height() / double(px), (x + adv / 2) / px};
            x += adv + .055 * px;
        }
        width = (x - .055 * px) / px;
        if (plain) return;
        orange = light(Kind::Glow, {1.0, .40, .14});
        blue = light(Kind::Glow, {.16, .26, .75});
        line = light(Kind::Beam, {1.0, .80, .60});
        streakOrange = light(Kind::Streak, {1.0, .58, .34});
        streakBlue = light(Kind::Streak, {.45, .60, 1.0});
        beam = light(Kind::Beam, {.86, .90, 1.0});
        point = light(Kind::Glow, {.80, .86, 1.0});
        edgeOrange = light(Kind::Glow, {.95, .45, .20});
        edgeBlue = light(Kind::Glow, {.40, .55, 1.0});
        edgeWhite = light(Kind::Beam, {.88, .92, 1.0});
    }

    // t: seconds since it began; out: since it began to go (below 0: not yet)
    void paint(QPainter &p, double w, double h, double t, double out) const {
        const double u = qMin(w / 1500, h / 900), push = 1 + .030 * t / 3, size = 300 * u * push;
        const double cx = w / 2, iy = h / 2 - 96 * u, ty = h / 2 + 190 * u;
        const double go = out > 0 ? ramp(out, 0, .75) : 0, leave = 1 - smooth(go), grow = 1 + 1.1 * go * go * go;
        const auto shine = [&](const QImage &img, double x, double y, double ww, double hh, double a) {
            if (plain || a < .004 || img.isNull()) return;
            p.setCompositionMode(QPainter::CompositionMode_Plus);
            p.setOpacity(qMin(1.0, a));
            p.drawImage(QRectF(x - ww / 2, y - hh / 2, ww, hh), img);
            p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        };
        const auto picture = [&](const Blurry &b, double x, double y, double s, double turn, double a, double blur) {
            if (a < .004 || b.isNull()) return;
            p.save();
            p.translate(x, y);
            if (turn != 0) p.rotate(turn);
            p.setOpacity(qMin(1.0, a));
            const QRectF r(-s / 2, -s / 2, s, s);
            p.drawImage(b.around(r), b.at(blur));
            p.restore();
        };
        // light behind it all
        const double burst = ramp(t, .30, .46) * std::exp(-qMax(0.0, t - .46) * 2.1);
        shine(orange, cx, iy, size * 2.7, size * 2.7, (.16 * ramp(t, .1, .7) + .26 * burst) * leave);
        shine(blue, cx, iy, size * 4.2, size * 2.6, .12 * ramp(t, .2, 1.0) * leave);
        // the line that comes down before the key
        shine(line, cx, iy - h * .5 * (1 - outExpo(t / .34)), 26 * u, h * .62, .75 * ramp(t, 0, .16) * std::exp(-qMax(0.0, t - .20) * 5.5));
        // the tile comes into focus
        const double z = size * (1.16 - .16 * outExpo((t - .08) / .8)) * grow;
        picture(tile, cx, iy, z, 0, outExpo((t - .12) / .5) * leave, 4.2 * (1 - outExpo((t - .10) / .55)) + 3.5 * go * go);
        // the arrows come round into place, as the loop goes: the orange one on the left, the grey one on the right
        const double k = outBack((t - .16) / .52);
        for (const auto &[side, arrow] : {std::pair<double, const Blurry *>(-1, &left), std::pair<double, const Blurry *>(1, &right)})
            picture(*arrow, cx + side * size * .35 * go * go, iy, size * grow, -150 * (1 - k) + 70 * go * go, ramp(t, .16, .36) * leave,
                    2.5 * (1 - ramp(t, .16, .5)) + 3 * go);
        // the streak, when they meet
        const double streak = ramp(t, .40, .50) * std::exp(-qMax(0.0, t - .50) * 2.3), wide = .35 + .65 * outExpo((t - .40) / .9);
        shine(streakOrange, cx, iy, w * .95 * wide, 150 * u, .62 * streak * leave);
        shine(streakBlue, cx, iy, w * .60 * wide, 60 * u, .40 * streak * leave);
        // the name: wide apart and out of focus, then sharp, and a gleam goes over it
        const double spread = 1 + .26 * (1 - outExpo((t - .52) / 1.5)) + .012 * t + .55 * go * go;
        const double px = 118 * u * (1 + .25 * go * go), sweep = -1.1 + 2.6 * ramp(t, .95, 1.85);
        const bool gleams = !plain && t > .95 && t < 1.95;
        for (int i = 0; i < letters.size(); ++i) {
            const Letter &l = letters[i];
            const double lk = outExpo((t - .52 - .040 * i) / .60), a = lk * leave;
            if (a < .004) continue;
            const QRectF r = QRectF(0, 0, l.w * px, l.h * px).translated(cx + (l.mid - width / 2) * px * spread - l.w * px / 2, ty + 14 * u * (1 - lk) - l.h * px / 2);
            const QRectF at = l.img.around(r);
            const QImage &img = l.img.at(3.4 * (1 - lk) + 3 * go);
            p.setOpacity(qMin(1.0, a));
            p.drawImage(at, img);
            if (!gleams) continue;
            // where x + .30 y = sweep, x and y from -1 to 1 across the window (y upward), as in Lyrelight
            const double gx = 2 / w, gy = -.6 / h, g2 = gx * gx + gy * gy;
            const QPointF c = r.center();
            const double d = (c.x() - cx) * gx + (c.y() - h / 2) * gy - sweep;
            const QPointF mid = c - QPointF(gx, gy) * (d / g2), step = QPointF(gx, gy) * (.2 / g2);
            const auto local = [&](QPointF q) { return QPointF((q.x() - at.x()) * img.width() / at.width(), (q.y() - at.y()) * img.height() / at.height()); };
            QLinearGradient band(local(mid - step), local(mid + step));
            for (int s = 0; s <= 10; ++s) {
                const double dd = -.2 + .04 * s;
                band.setColorAt(s / 10.0, QColor::fromRgbF(1.0f, .86f, .66f, float(std::exp(-(dd / .075) * (dd / .075)))));
            }
            QImage glint = img.copy();
            {
                QPainter q(&glint);
                q.setCompositionMode(QPainter::CompositionMode_SourceIn);
                q.fillRect(glint.rect(), band);
            }
            p.setCompositionMode(QPainter::CompositionMode_Plus);
            p.setOpacity(qMin(1.0, a * .75));
            p.drawImage(at, glint);
            p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        }
        // the key last: it drops in first; when all goes it stays a moment, and stretches into a beam of light
        const double kk = outExpo((t - .06) / .40);
        picture(key, cx, iy - size * .55 * (1 - kk), size * grow, 0, ramp(t, .06, .22) * (1 - (out > 0 ? ramp(out, .05, .45) : 0)), 2 * (1 - kk));
        if (out > 0) {
            double tall = size + (h * 1.25 - size) * outExpo(out / .55);
            tall *= 1 - smooth(ramp(out, .55, 1.05));
            const double strength = ramp(out, 0, .30) * (1 - ramp(out, .95, 1.10));
            shine(beam, cx, h / 2 - 96 * u * (1 - smooth(out / .6)), (30 - 16 * ramp(out, 0, .8)) * u, tall, .9 * strength);
            const double glow = ramp(out, .62, 1.0) * (1 - smooth(ramp(out, 1.0, 2.1))), d = (60 + 190 * ramp(out, .9, 2.1)) * u;
            shine(point, cx, h / 2, d, d, .55 * glow);
        }
        p.setOpacity(1);
    }

    // the window, from the middle outwards, with light along both edges
    void open(QPainter &p, const QPixmap &to, double w, double h, double x) const {
        const double u = qMin(w / 1500, h / 900), half = qMin(w / 2, w * .5 * smooth(x) * 1.02);
        const QRectF slit(w / 2 - half, 0, 2 * half, h);
        const double dpr = to.devicePixelRatio();
        p.setOpacity(1);
        p.drawPixmap(slit, to, QRectF(slit.x() * dpr, 0, slit.width() * dpr, to.height()));
        if (plain) return;
        p.fillRect(slit, QColor(0, 0, 0, qRound(255 * .55 * (1 - smooth(x * 1.15)))));
        const double edge = std::pow(1 - x, .7) * smooth(x / .10);
        p.setCompositionMode(QPainter::CompositionMode_Plus);
        for (const double at : {w / 2 - half, w / 2 + half}) {
            for (const auto &[img, ww, hh, a] : {std::tuple<const QImage *, double, double, double>(&edgeOrange, 260 * u, 1.25 * h, .20),
                                                  std::tuple<const QImage *, double, double, double>(&edgeBlue, 120 * u, 1.10 * h, .24),
                                                  std::tuple<const QImage *, double, double, double>(&edgeWhite, 22 * u, 1.30 * h, .95)}) {
                if (a * edge < .004) continue;
                p.setOpacity(qMin(1.0, a * edge));
                p.drawImage(QRectF(at - ww / 2, h / 2 - hh / 2, ww, hh), *img);
            }
        }
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        p.setOpacity(1);
    }
};
}  // namespace

void welcome(QWidget *page, const QString &name) {
    if (!on() || !page->isVisible() || page->window()->isMinimized() || page->width() < 200 || page->height() < 160) return;
    if (Stage *s = Stage::on(page)) s->finish();
    const auto title = std::make_shared<const Title>(page, name);
    const double dpr = page->devicePixelRatioF();
    QPixmap first(page->size() * dpr);
    first.setDevicePixelRatio(dpr);
    first.fill(title->ground);
    constexpr double all = OUT + OPENS + TAKES;
    const auto draw = [title](QPainter &p, const QPixmap &, const QPixmap &to, double t01) {
        const QSizeF area = to.deviceIndependentSize();
        const double w = area.width(), h = area.height(), t = t01 * all, out = t - OUT;
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.fillRect(QRectF(0, 0, w, h), title->ground);
        title->paint(p, w, h, t, out > 0 ? out : -1);
        if (out > OPENS) title->open(p, to, w, h, unit((out - OPENS) / TAKES));
    };
    (new Stage(page, first))->play(draw, int(all / PACE * 1000));
}
}  // namespace Motion
