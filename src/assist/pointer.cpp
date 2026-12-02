#include "assist/pointer.h"

#include <QRegularExpression>
#include <cmath>

namespace Assist {

static double len(QPointF p) { return std::hypot(p.x(), p.y()); }
static double wrapAngle(double a) {
    while (a > M_PI) a -= 2 * M_PI;
    while (a < -M_PI) a += 2 * M_PI;
    return a;
}

double OneEuro::alpha(double cutoff, double dt) {
    const double tau = 1.0 / (2 * M_PI * qMax(cutoff, 1e-4));
    return 1.0 / (1.0 + tau / dt);
}

double OneEuro::put(double x, double dt) {
    if (!m_started) {
        m_started = true;
        m_x = x;
        m_dx = 0;
        return x;
    }
    const double dx = (x - m_x) / dt;
    m_dx += alpha(m_dc, dt) * (dx - m_dx);
    m_x += alpha(m_min + m_beta * std::abs(m_dx), dt) * (x - m_x);
    return m_x;
}

// ---------------------------------------------------------------------------------------------------- the pointer
std::unique_ptr<PointerFilter> PointerFilter::make(const Features &f, bool raw) {
    auto p = std::make_unique<PointerFilter>();
    Q_UNUSED(raw);
    const auto on = [&](const char *id) { return feature(f, id).on(); };
    const auto key = [&](const Feature &x, const char *k) { return Keys::fromName(x.text(k).trimmed()); };
    if (on("paths")) {
        const Feature x = feature(f, "paths");
        p->m_doubled = x.check("doubled", true);
        p->m_jump = x.num("jump", 150);
        p->m_any = true;
    }
    if (on("bumps")) {
        const Feature x = feature(f, "bumps");
        p->m_bumpPx = x.num("px", 3);
        p->m_restMs = int(x.num("rest", 400));
        p->m_typingMs = int(x.num("typing", 0));
        p->m_any = true;
    }
    if (on("clicks")) {
        const Feature x = feature(f, "clicks");
        p->m_freezeMs = int(x.num("freeze", 250));
        p->m_freezePx = x.num("px", 10);
        p->m_any |= p->m_freezeMs > 0;
    }
    if (on("hand")) {
        p->m_rotate = feature(f, "hand").num("degrees", 0) * M_PI / 180;
        p->m_any |= p->m_rotate != 0;
    }
    if (on("snap")) {
        const Feature x = feature(f, "snap");
        const QString a = x.text("angles");
        QVector<double> deg;
        if (a == QLatin1String("45")) deg = {0, 45, 90, 135, 180, 225, 270, 315};
        else if (a == QLatin1String("own"))
            for (const QString &t : x.text("own").split(QRegularExpression(QStringLiteral("[\\s,;]+")), Qt::SkipEmptyParts)) {
                bool ok = false;
                const double d = t.toDouble(&ok);
                if (ok) deg << d << d + 180;
            }
        else deg = {0, 90, 180, 270};
        for (const double d : deg) p->m_snapTo.append(wrapAngle(d * M_PI / 180));
        p->m_snapStrength = x.num("strength", 100) / 100;
        p->m_snapWithin = x.num("within", 20) * M_PI / 180;
        p->m_snapSpeed = x.num("speed", 0);
        p->m_snapKey = key(x, "key");
        p->m_any = true;
    }
    if (on("axis")) {
        p->m_axisKey = key(feature(f, "axis"), "key");
        p->m_any |= p->m_axisKey != 0;
    }
    if (on("precision")) {
        const Feature x = feature(f, "precision");
        p->m_precKey = key(x, "key");
        p->m_prec = x.num("percent", 40) / 100;
        p->m_any |= p->m_precKey != 0;
    }
    if (on("wobble")) {
        p->m_wobble = feature(f, "wobble").num("strength", 50) / 100;
        p->m_any = true;
    }
    if (on("landing")) {
        p->m_landing = feature(f, "landing").num("strength", 40) / 100;
        p->m_any = true;
    }
    if (on("aim")) {
        const Feature x = feature(f, "aim");
        p->m_aim = true;
        p->m_aimKey = key(x, "key");
        p->m_aimSlow = x.num("slow", 70) / 100;
        p->m_aimWobble = x.num("wobble", 30) / 100;
        p->m_aimLanding = x.num("landing", 30) / 100;
        p->m_any = true;
    }
    if (on("target") && feature(f, "target").check("single", false)) {
        const Feature x = feature(f, "target");
        p->m_target = x.num("strength", 35) / 100;
        p->m_targetKey = key(x, "key");
        p->m_any = true;
    }
    if (on("oneone")) {
        p->m_scale = qBound(0.05, feature(f, "oneone").num("speed", 100) / 100, 1.0);
        p->m_any |= p->m_scale < 0.999;
    }
    if (on("steady")) {
        const Feature x = feature(f, "steady");
        const QString k = x.text("kind");
        p->m_steady = k == QLatin1String("average") ? Average : k == QLatin1String("string") ? String : k == QLatin1String("tremor") ? Tremor : Euro;
        p->m_strength = qBound(0.01, x.num("strength", 50) / 100, 1.0);
        p->m_string = x.num("length", 20);
        const double minCutoff = 5.0 * std::pow(0.04, p->m_strength);
        p->m_ex.set(minCutoff, 0.006);
        p->m_ey.set(minCutoff, 0.006);
        p->m_any = true;
    }
    return p;
}

void PointerFilter::note(Why w, int n, qint64 us, Code a) {
    if (!noted || us - m_noteAt[int(w)] < 400000) return;
    m_noteAt[int(w)] = us;
    noted({us, w, a, 0, n});
}

void PointerFilter::buttonDown(qint64 us) {
    if (m_freezeMs <= 0) return;
    m_frozeAt = us;
    m_freezeAcc = {};
}

void PointerFilter::typed(qint64 us) { m_typedAt = us; }

void PointerFilter::reset() {
    m_ex.reset();
    m_ey.reset();
    m_raw = m_out = m_t1 = m_t2 = m_bumpAcc = m_freezeAcc = {};
    m_window.clear();
    m_dirs.clear();
    m_dirAcc = {};
    m_speed = m_now = m_quick = m_peak = 0;
    m_tail = false;
    m_smoothUs = m_prevUs = m_spikeUs = m_lastMove = 0;
    m_bumping = false;
}

QPointF PointerFilter::move(double dx, double dy, qint64 us) {
    QPointF d(dx, dy);
    const double l = len(d);
    // a report that came twice at once
    if (m_doubled && m_prevUs && us - m_prevUs < 50 && d == m_prev && l > 0) {
        note(Why::Doubled, 0, us);
        return {};
    }
    const double dtMs = m_prevUs ? qBound(0.05, (us - m_prevUs) / 1000.0, 100.0) : 8.0;
    m_prev = d;
    m_prevUs = us;
    // jumps, and the way back from one
    if (m_jump > 0) {
        if (m_spikeUs && us - m_spikeUs < 30000 && len(d + m_spike) < l * 0.25 + 2) {
            m_spikeUs = 0;
            return {};
        }
        if (l > m_jump && l > 8 * qMax(m_speed, 0.05) * dtMs) {
            m_spike = d;
            m_spikeUs = us;
            note(Why::Jump, int(l), us);
            return {};
        }
    }
    // speeds: smoothed over about 25 ms, and the fastest of the last 100 ms or so, without keeping every report of a fast mouse
    m_now = l / dtMs;
    m_speed += (1 - std::exp(-dtMs / 25.0)) * (m_now - m_speed);
    m_quick += (1 - std::exp(-dtMs / 5.0)) * (m_now - m_quick);
    m_peak = qMax(m_now, m_peak * std::exp(-dtMs / 100.0));
    // still while typing; a bump after a rest
    if (m_typingMs > 0 && m_typedAt && us - m_typedAt < m_typingMs * 1000ll) {
        m_lastMove = us;
        note(Why::Typing, 0, us);
        return {};
    }
    if (m_bumpPx > 0) {
        if (m_lastMove && us - m_lastMove > m_restMs * 1000ll) {
            if (m_bumping && len(m_bumpAcc) > 0) note(Why::Bump, int(std::ceil(len(m_bumpAcc))), us);
            m_bumping = true;
            m_bumpAcc = {};
        }
        m_lastMove = us;
        if (m_bumping) {
            m_bumpAcc += d;
            if (len(m_bumpAcc) <= m_bumpPx) return {};
            m_bumping = false;
            d = m_bumpAcc;
        }
    } else m_lastMove = us;
    // still while a button goes down
    if (m_freezeMs > 0 && m_frozeAt && us - m_frozeAt < m_freezeMs * 1000ll) {
        m_freezeAcc += d;
        if (len(m_freezeAcc) <= m_freezePx) {
            note(Why::Freeze, 0, us);
            return {};
        }
        d = m_freezeAcc;
        m_frozeAt = 0;
    }
    // which way
    if (m_rotate != 0) {
        const double c = std::cos(m_rotate), s = std::sin(m_rotate);
        d = QPointF(d.x() * c + d.y() * s, -d.x() * s + d.y() * c);  // turned to the left as seen on the screen
    }
    if (m_axisKey) {
        const bool h = isHeld(m_axisKey);
        if (h && !m_axisWas) m_axis = 0;
        m_axisWas = h;
        if (h) {
            if (!m_axis && len(d) > 0.5) m_axis = std::abs(d.x()) >= std::abs(d.y()) ? 1 : 2;
            if (m_axis == 1) d.setY(0);
            else if (m_axis == 2) d.setX(0);
        }
    }
    if (!m_snapTo.isEmpty() && len(d) > 0 && (!m_snapKey || isHeld(m_snapKey)) && m_speed >= m_snapSpeed) {
        const double a = std::atan2(-d.y(), d.x());
        double best = 10, to = 0;
        for (const double t : std::as_const(m_snapTo)) {
            const double diff = wrapAngle(t - a);
            if (std::abs(diff) < std::abs(best)) best = diff, to = t;
        }
        if (std::abs(best) <= m_snapWithin) {
            const double b = a + best * m_snapStrength, n = len(d);
            d = QPointF(n * std::cos(b), -n * std::sin(b));
            if (std::abs(best) > 0.01) note(Why::Snap, int(std::lround(to * 180 / M_PI + 360)) % 360, us);
        }
    }
    d = gain(d, us);
    return smooth(d, us, false);
}

QPointF PointerFilter::gain(QPointF d, qint64 us) {
    double g = m_scale;
    if (m_precKey && isHeld(m_precKey)) {
        g *= m_prec;
        note(Why::Precision, int(m_prec * 100), us, m_precKey);
    }
    const bool aiming = m_aim && (!m_aimKey || isHeld(m_aimKey));
    if (aiming) g *= m_aimSlow;
    // the path wobbles: the direction keeps changing (Angle Mouse)
    const double w = qMin(0.9, m_wobble + (aiming ? m_aimWobble : 0));
    m_dirAcc += d;
    if (len(m_dirAcc) >= 2) {
        m_dirs.push_back({us, std::atan2(-m_dirAcc.y(), m_dirAcc.x())});
        m_dirAcc = {};
    }
    while (!m_dirs.empty() && (us - m_dirs.front().first > 120000 || m_dirs.size() > 24)) m_dirs.pop_front();
    if (w > 0 && m_dirs.size() >= 3) {
        double dev = 0;
        for (size_t i = 1; i < m_dirs.size(); ++i) dev += std::abs(wrapAngle(m_dirs[i].second - m_dirs[i - 1].second));
        dev /= double(m_dirs.size() - 1);
        const double k = qBound(0.0, dev / (M_PI / 2), 1.0);
        if (k > 0.05) {
            g *= 1 - w * k;
            note(Why::Wobble, int(w * k * 100), us);
        }
    }
    // the end of a quick movement
    const double L = qMin(0.9, m_landing + (aiming ? m_aimLanding : 0));
    if (L > 0) {
        const double peak = m_peak, now = m_quick;
        if (peak > 1.0 && now < 0.6 * peak) {
            const double k = 1 - L * (1 - now / peak);
            g *= k;
            note(Why::Landing, int((1 - k) * 100), us);
        }
    }
    if (m_target > 0 && target && (!m_targetKey || isHeld(m_targetKey))) {
        const double t = qBound(0.0, target(), 1.0);
        if (t > 0) {
            g *= 1 - m_target * t;
            note(Why::Target, int(m_target * t * 100), us);
        }
    }
    return d * g;
}

QPointF PointerFilter::smooth(QPointF d, qint64 us, bool fromTick) {
    if (m_steady == None) return d;
    Q_UNUSED(fromTick);
    m_raw += d;
    const double dt = m_smoothUs ? qBound(0.0005, (us - m_smoothUs) / 1e6, 0.05) : 0.008;
    m_smoothUs = us;
    QPointF to = m_raw;
    switch (m_steady) {
    case Euro: to = QPointF(m_ex.put(m_raw.x(), dt), m_ey.put(m_raw.y(), dt)); break;
    case Average: {
        m_window.push_back({us, m_raw});
        const qint64 span = qint64(2000 + m_strength * 120000);
        while (m_window.size() > 1 && us - m_window.front().first > span) m_window.pop_front();
        QPointF sum;
        for (const auto &w : m_window) sum += w.second;
        to = sum / double(m_window.size());
        break;
    }
    case String: {
        const QPointF v = m_raw - m_out;
        const double n = len(v);
        to = n > m_string ? m_out + v * ((n - m_string) / n) : m_out;
        break;
    }
    case Tremor: {
        const double fc = 12 - 10 * m_strength, tau = 1.0 / (2 * M_PI * fc), a = 1.0 / (1.0 + tau / dt);
        m_t1 += a * (m_raw - m_t1);
        m_t2 += a * (m_t1 - m_t2);
        to = m_t2;
        break;
    }
    case None: break;
    }
    const QPointF out = to - m_out;
    m_out = to;
    m_tail = m_steady != String && len(m_raw - m_out) > 0.3;
    if (len(d - out) > 0.5) note(Why::Steady, 0, us);
    return out;
}

QPointF PointerFilter::tick(qint64 us) {
    if (!m_tail) return {};
    return smooth({}, us, true);
}

qint64 PointerFilter::due() const { return m_tail ? m_smoothUs + 4000 : 0; }

// ---------------------------------------------------------------------------------------------------- the wheel
std::unique_ptr<WheelFilter> WheelFilter::make(const Features &f) {
    const Feature x = feature(f, "wheel");
    if (!x.on()) return nullptr;
    auto w = std::make_unique<WheelFilter>();
    w->m_reverse = int(x.num("reverse", 80));
    w->m_notch = int(x.num("notch", 0));
    w->m_speed = x.num("speed", 100) / 100;
    w->m_accel = x.num("accel", 0) / 100;
    w->m_side = Keys::fromName(x.text("sideways").trimmed());
    return w;
}

QPoint WheelFilter::wheel(int dx, int dy, qint64 us) {
    const int dir = dy ? (dy > 0 ? 1 : -1) : (dx > 0 ? 2 : -2);
    const qint64 since = m_lastUs ? us - m_lastUs : INT64_MAX;
    if (m_reverse > 0 && since < m_reverse * 1000ll && dir == -m_lastDir) {
        if (noted) noted({us, Why::Wheel, 0, 0, 1});
        return {};
    }
    if (m_notch > 0 && since < m_notch * 1000ll && dir == m_lastDir) {
        if (noted) noted({us, Why::Wheel, 0, 0, 2});
        return {};
    }
    m_lastDir = dir;
    m_lastUs = us;
    double k = m_speed;
    if (m_accel > 0 && since < 80000) k *= 1 + m_accel * (80000 - since) / 80000.0;
    const double x = dx * k + m_restX, y = dy * k + m_restY;
    int ox = int(x), oy = int(y);
    m_restX = x - ox, m_restY = y - oy;
    if (m_side && held && held(m_side) && oy) {
        ox = -oy;
        oy = 0;
    }
    return {ox, oy};
}

// ---------------------------------------------------------------------------------------------------- monitors
std::unique_ptr<Edges> Edges::make(const Features &f) {
    const Feature x = feature(f, "edges");
    if (!x.on()) return nullptr;
    auto e = std::make_unique<Edges>();
    e->m_sticky = int(x.num("sticky", 0));
    e->m_wrap = x.check("wrap", false);
    e->m_dpi = x.check("dpi", false);
    if (!e->m_sticky && !e->m_wrap && !e->m_dpi) return nullptr;
    return e;
}

void Edges::setScreens(const QVector<QRect> &r, const QVector<double> &s, int primary) {
    m_r = r;
    m_s = s;
    m_primary = qBound(0, primary, int(qMax(qsizetype(1), r.size())) - 1);
}

int Edges::at(QPoint p) const {
    for (int i = 0; i < m_r.size(); ++i)
        if (m_r[i].contains(p)) return i;
    return -1;
}

QPoint Edges::apply(QPoint from, QPointF d, qint64 us) {
    const int m = at(from);
    if (m_dpi && m >= 0 && m_primary < m_s.size() && m < m_s.size() && m_s[m_primary] > 0) d *= m_s[m] / m_s[m_primary];
    d += m_rest;
    QPoint to = from + QPoint(int(std::trunc(d.x())), int(std::trunc(d.y())));
    m_rest = d - QPointF(std::trunc(d.x()), std::trunc(d.y()));
    const int n = at(to);
    const auto clampTo = [](const QRect &r, QPoint p) { return QPoint(qBound(r.left(), p.x(), r.right()), qBound(r.top(), p.y(), r.bottom())); };
    if (m >= 0 && n >= 0 && n != m && m_sticky > 0) {
        m_push += len(d);
        if (m_push < m_sticky) {
            if (noted && us - m_noteAt > 400000) {
                m_noteAt = us;
                noted({us, Why::Edge, 0, 0, 0});
            }
            return clampTo(m_r[m], to);
        }
        m_push = 0;
    } else if (n == m) m_push = 0;
    if (n < 0 && m >= 0) {
        if (m_wrap) {
            QRect all;
            for (const QRect &r : std::as_const(m_r)) all |= r;
            if (to.x() < all.left()) to.setX(all.right());
            else if (to.x() > all.right()) to.setX(all.left());
            if (to.y() < all.top()) to.setY(all.bottom());
            else if (to.y() > all.bottom()) to.setY(all.top());
            if (at(to) < 0) to = clampTo(m_r[m], to);
        } else to = clampTo(m_r[m], to);
    }
    return to;
}
}  // namespace Assist
