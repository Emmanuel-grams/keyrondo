#include "assist/padmap.h"

#include <QRegularExpression>
#include <cmath>

namespace Assist {
using namespace Pads;

static double len(QPointF p) { return std::hypot(p.x(), p.y()); }
static double wrapAngle(double a) {
    while (a > M_PI) a -= 2 * M_PI;
    while (a < -M_PI) a += 2 * M_PI;
    return a;
}

// ---------------------------------------------------------------------------------------------------- a stick
void StickShape::set(const Feature &f) {
    m_on = f.on();
    m_dead = f.num("dead", 8) / 100;
    m_outer = qMax(m_dead + 0.05, f.num("outer", 95) / 100);
    m_radial = f.text("shape") != QLatin1String("axial");
    m_curve = qMax(1.0, f.num("curve", 1));
    m_circle = f.check("circle", true);
    m_square = f.check("square", false);
    m_gate = f.text("gate").toInt();
    m_snapback = f.check("snapback", true);
    m_smooth = f.num("smooth", 0) / 100;
    const double c = 8.0 * std::pow(0.05, m_smooth);
    m_ex.set(c, 0.3);
    m_ey.set(c, 0.3);
}

double StickShape::edgeAt(double a) const {
    const int i = qBound(0, int((wrapAngle(a) + M_PI) / (2 * M_PI) * 72), 71);
    return m_edge[i];
}

QPointF StickShape::apply(double x, double y, qint64 us) {
    QPointF v(x, y);
    double m = len(v);
    const double a = std::atan2(y, x);
    if (m > 0.5) {  // learns how far it reaches each way
        const int i = qBound(0, int((a + M_PI) / (2 * M_PI) * 72), 71);
        m_edge[i] = qMax(m_edge[i], qMin(m, 1.0));
    }
    if (!m_on) return v;
    if (m_circle && m > 0) {
        const double e = edgeAt(a);
        if (e >= 0.6) m = qMin(1.0, m / e);
        v = QPointF(std::cos(a), std::sin(a)) * m;
    }
    const auto shape = [&](double r) {
        if (r < m_dead) return 0.0;
        return std::pow(qBound(0.0, (r - m_dead) / (m_outer - m_dead), 1.0), m_curve);
    };
    if (m_radial) {
        m = shape(m);
        v = QPointF(std::cos(a), std::sin(a)) * m;
    } else {
        v = QPointF(std::copysign(shape(std::abs(v.x())), v.x()), std::copysign(shape(std::abs(v.y())), v.y()));
        m = len(v);
    }
    if (m_square && m > 0) {
        const double k = 1.0 / qMax(std::abs(std::cos(a)), std::abs(std::sin(a)));
        v = QPointF(qBound(-1.0, v.x() * k, 1.0), qBound(-1.0, v.y() * k, 1.0));
    }
    if (m_gate > 0 && m > 0) {
        const double size = 2 * M_PI / m_gate;
        if (m_dir < 0 || std::abs(wrapAngle(a - m_dir * size)) > size / 2 + 0.17) m_dir = int(std::lround(a / size + m_gate)) % m_gate;
        v = QPointF(std::cos(m_dir * size), std::sin(m_dir * size)) * m;
    } else if (m == 0) m_dir = -1;
    // a stick that's let go springs past the middle
    if (m_snapback) {
        const double pm = len(m_prev), dot = v.x() * m_prev.x() + v.y() * m_prev.y();
        if (pm > 0.6 && dot < 0 && us - m_prevUs < 40000) m_snapUntil = us + 40000;
        if (us < m_snapUntil && dot <= 0) v = {};
        else if (us >= m_snapUntil) m_snapUntil = 0;
    }
    m_prev = v;
    m_prevUs = us;
    if (m_smooth > 0) {
        const double dt = 0.004;
        v = QPointF(m_ex.put(v.x(), dt), m_ey.put(v.y(), dt));
    }
    return v;
}

// ---------------------------------------------------------------------------------------------------- a trigger
void TriggerShape::set(const Feature &f) {
    if (!f.on()) return;
    m_point = f.num("point", 30) / 100;
    m_hair = f.check("hair", true);
    m_secondAt = f.num("secondAt", 90) / 100;
}

bool TriggerShape::update(double v) {
    m_second = v >= m_secondAt;
    if (!m_down) {
        // after letting go early it counts again as soon as it goes down a little
        if (v >= m_point && (!m_hair || m_low >= 1 || v >= m_low + 0.06)) {
            m_down = true;
            m_peak = v;
        }
        m_low = qMin(m_low, v);
        if (v < m_point) m_low = 1;
    } else {
        m_peak = qMax(m_peak, v);
        if (m_hair ? v < m_peak - 0.06 || v < m_point - 0.05 : v < m_point - 0.05) {
            m_down = false;
            m_low = v;
        }
    }
    return m_down;
}

// ---------------------------------------------------------------------------------------------------- the controller
PadMapper::Use PadMapper::useOf(const QString &s) {
    if (s == QLatin1String("arrows")) return Arrows;
    if (s == QLatin1String("pointer")) return Pointer;
    if (s == QLatin1String("wheel")) return Wheel;
    if (s == QLatin1String("none")) return Nothing;
    return Wasd;
}

static int bitOf(QString n) {
    if (n.startsWith(QLatin1String("Pad"))) n = n.mid(3);
    static const QHash<QString, int> names = {
        {"A", A}, {"B", B}, {"X", X}, {"Y", Y}, {"LB", LB}, {"RB", RB}, {"LT", LT}, {"RT", RT}, {"Start", Start}, {"Back", Back}, {"LS", LS}, {"RS", RS},
        {"Up", Up}, {"Down", Down}, {"Left", Left}, {"Right", Right}, {"Guide", Guide}, {"Share", Share}, {"Touch", Touch}, {"Mute", Mute},
        {"P1", P1}, {"P2", P2}, {"P3", P3}, {"P4", P4}};
    return names.value(n, -1);
}

std::unique_ptr<PadMapper> PadMapper::make(const Features &f, QStringList *problems) {
    const Feature map = feature(f, "padmap");
    if (!map.on()) return nullptr;
    auto p = std::make_unique<PadMapper>();
    QStringList bad;
    p->m_left = useOf(map.text("left"));
    p->m_right = useOf(map.text("right"));
    p->m_speed = map.num("speed", 1200);
    p->m_curve = qMax(1.0, map.num("curve", 2));
    p->m_dirs = map.num("dirs", 50) / 100;
    for (const QString &t : map.text("buttons").split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts)) {
        const int eq = int(t.indexOf(QLatin1Char('=')));
        const int b = eq > 0 ? bitOf(t.left(eq)) : -1;
        const Code c = eq > 0 ? Keys::fromName(t.mid(eq + 1)) : 0;
        if (b < 0 || !c || Keys::kind(c) == Keys::Pad) bad << t;
        else p->m_buttons.insert(b, c);
    }
    p->m_sl.set(feature(f, "stick"));
    p->m_sr.set(feature(f, "stick"));
    const Feature trig = feature(f, "trigger");
    p->m_tl.set(trig);
    p->m_tr.set(trig);
    if (trig.on()) p->m_second = Keys::fromName(trig.text("second").trimmed());
    p->m_copilot = feature(f, "copilot").on();
    if (feature(f, "padhand").on()) p->m_hand = feature(f, "padhand").text("how");
    const Feature g = feature(f, "gyro");
    p->m_gyro = g.on();
    p->m_gyroSpeed = g.num("speed", 20);
    p->m_gyroSteady = g.num("steady", 30) / 100;
    p->m_gyroKey = Keys::fromName(g.text("key").trimmed());
    QStringList more;
    p->m_filter = KeyFilter::makePad(f, &more);
    p->m_filter->noted = [q = p.get()](const Note &n) {
        if (q->noted) q->noted(n);
    };
    bad += more;
    if (problems) *problems = bad;
    return p;
}

void PadMapper::state(int pad, const Pads::State &s, qint64) { m_pads.insert(pad, s); }

void PadMapper::keep(const QVector<int> &ids) {
    for (auto it = m_pads.begin(); it != m_pads.end();)
        if (!ids.contains(it.key())) it = m_pads.erase(it);
        else ++it;
}

Code PadMapper::target(Code pad) const {
    const int b = int(Keys::vk(pad)) - 1;
    if (m_buttons.contains(b)) return m_buttons.value(b);
    const auto dirKey = [](Use u, int d) -> Code {
        static const quint32 wasd[] = {'W', 'S', 'A', 'D'}, arrows[] = {0x26, 0x28, 0x25, 0x27};
        if (u == Wasd) return Keys::make(Keys::Keyboard, wasd[d]);
        if (u == Arrows) return Keys::make(Keys::Keyboard, arrows[d], false);
        return 0;
    };
    if (b >= LSUp && b <= LSRight) return dirKey(m_left, b - LSUp);
    if (b >= RSUp && b <= RSRight) return dirKey(m_right, b - RSUp);
    return 0;
}

void PadMapper::key(Code c, bool down, qint64 us, Out &o) {
    if (down) {
        if (m_count[c]++ == 0) o.keys.append({c, true, us});
        return;
    }
    const auto it = m_count.find(c);
    if (it == m_count.end()) return;
    if (--*it <= 0) {
        m_count.erase(it);
        o.keys.append({c, false, us});
    }
}

void PadMapper::put(const QVector<Ev> &evs, qint64 us, Out &o) {
    for (const Ev &e : evs) {
        if (e.repeat) continue;
        if (e.down) m_padDown.insert(e.c);
        else m_padDown.remove(e.c);
        if (const Code t = target(e.c)) key(t, e.down, us, o);
    }
}

static quint32 dirBits(QPointF v, double th, int first, int *was) {
    const double m = len(v);
    if (m < th) {
        *was = -1;
        return 0;
    }
    const double a = std::atan2(v.y(), v.x()), size = M_PI / 4;
    if (*was < 0 || std::abs(wrapAngle(a - *was * size)) > size / 2 + 0.17) *was = int(std::lround(a / size + 8)) % 8;
    // first: Up, Down, Left, Right
    static const quint32 sectors[8] = {8, 1 | 8, 1, 1 | 4, 4, 2 | 4, 2, 2 | 8};
    quint32 b = 0;
    for (int k = 0; k < 4; ++k)
        if (sectors[*was] & (1u << k)) b |= bit(first + k);
    return b;
}

PadMapper::Out PadMapper::tick(qint64 us) {
    Out o;
    const double dt = m_last ? qBound(0.0, (us - m_last) / 1e6, 0.05) : 0;
    m_last = us;
    if (m_pads.isEmpty()) {
        if (m_bits || !m_count.isEmpty()) return flush(us);
        return o;
    }
    QList<int> ids = m_pads.keys();
    std::sort(ids.begin(), ids.end());
    State s = m_pads.value(ids.first());
    if (m_copilot)
        for (int i = 1; i < ids.size(); ++i) {
            const State &t = m_pads[ids[i]];
            s.buttons |= t.buttons;
            if (std::hypot(t.lx, t.ly) > std::hypot(s.lx, s.ly)) s.lx = t.lx, s.ly = t.ly;
            if (std::hypot(t.rx, t.ry) > std::hypot(s.rx, s.ry)) s.rx = t.rx, s.ry = t.ry;
            s.lt = qMax(s.lt, t.lt), s.rt = qMax(s.rt, t.rt);
            if (t.gyro) s.gyro = true, s.yaw += t.yaw, s.pitch += t.pitch;
        }
    double lx = s.lx, ly = s.ly, rx = s.rx, ry = s.ry;
    if (m_hand == QLatin1String("swap")) std::swap(lx, rx), std::swap(ly, ry);
    else if (m_hand == QLatin1String("left") && (s.buttons & bit(LB))) rx = lx, ry = ly, lx = ly = 0;
    else if (m_hand == QLatin1String("right") && (s.buttons & bit(RB))) lx = rx, ly = ry, rx = ry = 0;
    const QPointF L = m_sl.apply(lx, ly, us), R = m_sr.apply(rx, ry, us);
    quint32 bits = s.buttons & ~(bit(LT) | bit(RT) | 0xFF000000u);
    if (m_tl.update(s.lt)) bits |= bit(LT);
    if (m_tr.update(s.rt)) bits |= bit(RT);
    if (m_left == Wasd || m_left == Arrows) bits |= dirBits(L, m_dirs, LSUp, &m_ldir);
    if (m_right == Wasd || m_right == Arrows) bits |= dirBits(R, m_dirs, RSUp, &m_rdir);
    for (int b = 0; b < Bits; ++b)
        if ((bits ^ m_bits) & bit(b)) put(m_filter->feed({code(b), bool(bits & bit(b)), us}), us, o);
    m_bits = bits;
    put(m_filter->tick(us), us, o);
    if (m_second) {
        const bool sec = m_tl.second() || m_tr.second();
        if (sec != m_secondDown) {
            m_secondDown = sec;
            key(m_second, sec, us, o);
        }
    }
    m_moving = false;
    const auto stick = [&](QPointF v, Use u) {
        const double m = len(v);
        if (m <= 0) return;
        m_moving = true;
        if (u == Pointer) {
            const double sp = m_speed * std::pow(qMin(m, 1.0), m_curve);
            o.dx += v.x() / m * sp * dt;
            o.dy -= v.y() / m * sp * dt;
        } else if (u == Wheel) {
            o.wheel += v.y() * 10 * 120 * dt;
            o.hwheel += v.x() * 10 * 120 * dt;
        }
    };
    stick(L, m_left);
    stick(R, m_right);
    if (m_gyro && s.gyro && (!m_gyroKey || m_padDown.contains(m_gyroKey))) {
        const double th = m_gyroSteady * 3;  // degrees a second that count as holding still
        const auto f = [&](double r) { return std::abs(r) < th ? 0.0 : r - std::copysign(th, r); };
        const double x = -f(s.yaw) * m_gyroSpeed * dt, y = -f(s.pitch) * m_gyroSpeed * dt;
        o.dx += x;
        o.dy += y;
        m_moving |= x != 0 || y != 0;
    }
    return o;
}

PadMapper::Out PadMapper::flush(qint64 us) {
    Out o;
    put(m_filter->flush(us), us, o);
    const QList<Code> held = m_count.keys();
    for (const Code c : held) o.keys.append({c, false, us});
    m_count.clear();
    m_padDown.clear();
    m_bits = 0;
    m_secondDown = false;
    m_moving = false;
    return o;
}
}  // namespace Assist
