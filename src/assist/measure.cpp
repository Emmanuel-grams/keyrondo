#include "assist/measure.h"

#include <cmath>

namespace Assist {

void Measure::clear() { *this = Measure(); }

void Measure::key(Code c, bool down, qint64 us, quint32 scan) {
    const bool button = Keys::kind(c) == Keys::Mouse && !Keys::isWheel(c);
    if (down) {
        if (m_down.contains(c)) return;  // a repeat
        const auto up = m_up.constFind(c);
        if (up != m_up.constEnd()) {
            const int gap = int((us - *up) / 1000);
            if (gap < 60) {
                ++m_bounces;
                m_bounceMax = qMax(m_bounceMax, gap);
            }
        }
        if (!button && !isModifier(c)) {
            ++m_presses;
            // another key still going down a moment ago, next to this one
            for (auto it = m_down.constBegin(); it != m_down.constEnd(); ++it)
                if (Keys::kind(it.key()) == Keys::Keyboard && !isModifier(it.key()) && us - it.value() < 40000 && neighbours(m_scan.value(it.key()), scan)) {
                    ++m_overlaps;
                    break;
                }
        }
        if (button) {
            ++m_clicks;
            m_button = true;
            m_clickAcc = {};
        }
        m_down.insert(c, us);
        m_scan.insert(c, scan);
        m_lastDown = us;
        m_lastKey = c;
        return;
    }
    const auto d = m_down.constFind(c);
    if (d == m_down.constEnd()) return;
    const int held = int((us - *d) / 1000);
    m_down.remove(c);
    m_up.insert(c, us);
    if (held < 25 && !button) {
        ++m_short;
        m_shortest = qMin(m_shortest, held);
    }
    if (button) {
        const double moved = std::hypot(m_clickAcc.x(), m_clickAcc.y());
        m_clickMove += moved;
        m_clickMoveMax = qMax(m_clickMoveMax, moved);
        ++m_clickMoves;
        m_button = false;
    }
}

void Measure::move(double dx, double dy, qint64 us) {
    ++m_moves;
    if (m_button) m_clickAcc += QPointF(dx, dy);
    const double l = std::hypot(dx, dy);
    if (l > 0.5 && l < 6) {  // slow movement: how often the direction turns round
        const double a = std::atan2(dy, dx);
        double t = std::abs(a - m_lastAngle);
        if (t > M_PI) t = 2 * M_PI - t;
        if (us - m_lastMove < 30000 && t > M_PI / 2) m_turns += 1;
        m_lastAngle = a;
    }
    m_lastMove = us;
}

void Measure::wheel(int delta, qint64 us) {
    const int dir = delta > 0 ? 1 : -1;
    if (m_wheelDir && dir != m_wheelDir && us - m_wheelUs < 80000) ++m_reversals;
    m_wheelDir = dir;
    m_wheelUs = us;
}

QVector<Suggestion> Measure::suggestions() const {
    QVector<Suggestion> s;
    if (m_presses >= 20 && m_bounces >= 2)
        s.append({QStringLiteral("bounce"), {{"on", true}, {"ms", qBound(30, m_bounceMax * 3 / 2 + 10, 150)}},
                  QStringLiteral("%1 keys came again within %2 ms of being let go.").arg(m_bounces).arg(m_bounceMax)});
    if (m_presses >= 20 && m_overlaps * 20 >= m_presses)
        s.append({QStringLiteral("overlap"), {{"on", true}, {"neighbours", true}, {"ms", 50}},
                  QStringLiteral("%1 of %2 presses hit a neighbouring key that was still going down.").arg(m_overlaps).arg(m_presses)});
    if (m_short >= 3)
        s.append({QStringLiteral("longer"), {{"on", true}, {"hold", 30}}, QStringLiteral("%1 taps were shorter than 25 ms, the shortest %2 ms: games at few frames a second miss those.").arg(m_short).arg(m_shortest)});
    if (m_clickMoves >= 5 && m_clickMove / m_clickMoves > 3)
        s.append({QStringLiteral("clicks"), {{"on", true}, {"px", qBound(4, int(std::ceil(m_clickMoveMax)) + 2, 40)}},
                  QStringLiteral("The pointer moved %1 px on average while a button was down.").arg(m_clickMove / m_clickMoves, 0, 'f', 1)});
    if (m_moves >= 200 && m_turns > m_moves * 0.08)
        s.append({QStringLiteral("steady"), {{"on", true}, {"kind", "euro"}, {"strength", 50}}, QStringLiteral("Slow movements kept turning round: a shake.")});
    if (m_reversals >= 2)
        s.append({QStringLiteral("wheel"), {{"on", true}, {"reverse", 80}}, QStringLiteral("The wheel jumped the wrong way %1 times.").arg(m_reversals)});
    return s;
}

QString Measure::summary() const {
    return QStringLiteral("%1 key presses, %2 clicks, %3 movements").arg(m_presses).arg(m_clicks).arg(m_moves);
}
}  // namespace Assist
