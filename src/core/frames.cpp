#include "core/frames.h"

#include <algorithm>
#include <cmath>

#include "core/defs.h"

static const double RATES[] = {24, 25, 30, 36, 40, 45, 48, 50, 60, 72, 75, 80, 90, 100, 120, 144, 160, 165, 170, 175, 180, 200, 240, 250, 280, 300, 360, 400, 480, 500};

namespace Frames {
double ms(double frames, double fps) { return frames * 1000 / qMax(1.0, fps); }
double frames(double ms, double fps) { return ms > 0 ? qMax(1.0, std::round(ms * fps / 1000)) : 0; }

static QJsonValue one(const QJsonValue &v, bool toFrames, double fps) {
    if (v.isDouble()) return toFrames ? frames(v.toDouble(), fps) : std::round(ms(v.toDouble(), fps) * 100) / 100;
    const QString s = v.toString().trimmed();  // an expression
    if (s.isEmpty()) return v;
    return toFrames ? QStringLiteral("round((%1) * %2 / 1000)").arg(s).arg(fps, 0, 'g', 6) : QStringLiteral("(%1) * 1000 / %2").arg(s).arg(fps, 0, 'g', 6);
}

Action converted(Action a, bool toFrames, double fps) {
    if (const Def *d = actionDefs().find(a.type))
        for (const Param &p : d->params)
            if (p.time && a.p.contains(p.id)) a.p[p.id] = one(a.p.value(p.id), toFrames, fps);
    return a;
}

void convert(Actions &list, bool toFrames, double fps) {
    double at = 0;      // ms, exactly
    double frame = 0;   // where that is in frames
    const auto next = [&](double ms, double least) {
        at += ms;
        const double n = qMax(least, std::round(at * fps / 1000) - frame);
        frame += n;
        return n;
    };
    for (Action &a : list) {
        if (!toFrames) {
            a = converted(a, false, fps);
            continue;
        }
        const bool fixed = a.p.value("ms").isDouble() && a.p.value("max").toDouble() <= a.p.value("ms").toDouble();
        if (a.type == QLatin1String("delay") && fixed) {
            a.p["ms"] = next(a.p.value("ms").toDouble(), 0);
            a.p["max"] = 0;
        } else if ((a.type == QLatin1String("key.tap") || a.type == QLatin1String("mouse.click")) && a.p.value("hold").isDouble() && a.p.value("times").toDouble(1) <= 1) {
            const double hold = a.p.value("hold").toDouble();
            a.p["hold"] = next(hold, hold > 0 ? 1 : 0);
            a.p["gap"] = one(a.p.value("gap"), true, fps);
        } else {
            const double was = duration(a, Playback());
            a = converted(a, true, fps);
            Playback p;
            p.frames = true;
            p.fps = fps;
            at += was;
            frame += duration(a, p);
        }
    }
}

void convert(Playback &p, bool toFrames, double fps) {
    p.gapMin = qRound(one(p.gapMin, toFrames, fps).toDouble());
    p.gapMax = qRound(one(p.gapMax, toFrames, fps).toDouble());
}

double duration(const Action &a, const Playback &p) {
    const Def *d = actionDefs().find(a.type);
    if (!d || !d->duration || !a.on) return 0;
    const double t = d->duration(a.p);
    if (!p.frames) return t;
    if (a.type == QLatin1String("mouse.drag")) return a.p.value("ms").toDouble() + 90 * p.fps / 1000;  // 90 ms for programs to notice
    for (const Param &x : d->params)
        if (x.time) return t;
    return t * p.fps / 1000;  // recorded movement, a sound: always ms
}

QVector<double> times(const Actions &a, const Playback &p, double *total) {
    QVector<double> v(a.size(), 0);
    double t = 0;
    for (int i = 0; i < a.size(); ++i) {
        v[i] = t;
        if (a[i].type == QLatin1String("wait.frame") && a[i].on) t = qMax(t, (a[i].p.value("n").toDouble(1) - 1) * (p.frames ? 1 : ms(1, p.fps)));
        else t += duration(a[i], p);
    }
    if (total) *total = t;
    return v;
}

QString text(double n) {
    const QString s = QString::number(n, 'g', 6);
    return n == 1 ? QStringLiteral("1 frame") : s + QStringLiteral(" frames");
}

QString summary(const Action &a, const Playback &p, const Library *lib) {
    if (p.frames && a.type == QLatin1String("delay")) {
        const QString lo = D::n(a.p, "ms"), hi = D::n(a.p, "max");
        if (hi.isEmpty() || hi == QLatin1String("0") || hi == lo) return D::isNum(a.p, "ms") ? text(lo.toDouble()) : lo + QStringLiteral(" frames");
        return QStringLiteral("%1 – %2 frames").arg(lo, hi);
    }
    return actionDefs().summary(a.type, a.p, lib);
}

QString rate(double fps) { return QString::number(std::round(fps * 10) / 10, 'g', 5); }
}  // namespace Frames

// ------------------------------------------------------------------------------------------------ frame rate
double FrameRate::common(double fps, double within) {
    double best = 0;
    for (const double r : RATES)
        if (std::abs(fps - r) <= r * within && (best == 0 || std::abs(fps - r) < std::abs(fps - best))) best = r;
    return best;
}

double FrameRate::below(double fps) {
    double best = 0;
    for (const double r : RATES)
        if (r <= fps * 1.015) best = r;
    return best;
}

// Single pictures say little: a screen shows them at its own beat, so 60 a second come as 13.9 and 20.8 ms apart on one with
// 144 Hz. So it's counted over half a second, again and again.
FrameRate FrameRate::of(const QVector<int> &us, const QString &from) {
    FrameRate f;
    qint64 all = 0;
    for (const int x : us) all += x;
    if (us.size() < 20 || all < 1200000) return f;
    QVector<double> r;
    const qint64 window = 500000, step = 100000;
    QVector<qint64> at{0};
    for (const int x : us) at.append(at.last() + x);
    for (qint64 t = 0; t + window <= all; t += step) {
        // between the first and the last picture inside of it
        const auto a = std::lower_bound(at.begin(), at.end(), t), b = std::upper_bound(at.begin(), at.end(), t + window) - 1;
        if (b - a >= 2) r.append(double(b - a) * 1e6 / double(*b - *a));
        else r.append(a == at.end() || b < a ? 0 : 1e6 / double(window));
    }
    if (r.isEmpty()) return f;
    std::sort(r.begin(), r.end());
    const auto part = [&](double p) { return r[qBound(0, int(std::round((r.size() - 1) * p)), int(r.size()) - 1)]; };
    f.usual = part(0.5);
    f.low = part(0.05);
    f.high = part(0.95);
    f.from = from;
    if (f.usual < 5) return FrameRate();
    const double base = common(f.usual, 0.025) > 0 ? common(f.usual, 0.025) : std::round(f.usual * 10) / 10;
    const auto near = [&](double x) {
        int n = 0;
        for (const double v : std::as_const(r)) n += std::abs(v - x) <= x * 0.045;
        return int(std::round(100.0 * n / r.size()));
    };
    f.fps = base;
    f.steady = near(base);
    if (!f.isSteady()) {  // what it always reaches
        const double b = below(f.low);
        f.fps = b > 0 ? b : std::round(f.low * 10) / 10;
    }
    return f;
}

// The screen shows a game's pictures, but no more than it has itself, and other programs' as well where they're in the way.
// The loop, how often a game asks for input, is once per picture in most games.
FrameRate FrameRate::best(const FrameRate &screen, const FrameRate &loop, double refresh) {
    if (screen.fps <= 0) return loop;
    const bool full = refresh > 0 && screen.usual > refresh * 0.96;
    if (loop.fps > 0) {
        if (screen.usual > loop.usual * 1.06) return loop;             // half-drawn pictures count twice, or another program's
        if (full && loop.usual > screen.usual * 1.06) return loop;     // more than the screen can show
        if (std::abs(screen.usual - loop.usual) <= loop.usual * 0.06) return loop.steady > screen.steady ? loop : screen;
    }
    FrameRate f = screen;
    f.more = full && loop.fps <= 0;
    return f;
}

QString FrameRate::text() const {
    if (fps <= 0) return {};
    if (isSteady()) return QStringLiteral("%1 fps, steady").arg(Frames::rate(fps)) + (more ? QStringLiteral(" (or more: the screen shows no more)") : QString());
    return QStringLiteral("not steady, %1 to %2 fps; it always reaches %3").arg(qRound(low)).arg(qRound(high)).arg(Frames::rate(fps));
}
