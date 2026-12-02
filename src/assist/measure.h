// "Measure me": what someone's typing, clicking and pointing shows, and the settings that would help. It only suggests;
// research on settings that change themselves found them helpful for some and disturbing for others.
// And the sensitivity helper: centimetres per turn, and the same feel in another game.
#pragma once
#include <QJsonObject>
#include <QPointF>
#include <QVector>
#include <deque>

#include "assist/core.h"

namespace Assist {

struct Suggestion {
    QString feature;
    QJsonObject p;       // what to set, with "on": true
    QString why;
};

class Measure {
public:
    void key(Code c, bool down, qint64 us, quint32 scan = 0);
    void move(double dx, double dy, qint64 us);
    void wheel(int delta, qint64 us);
    void clear();
    QVector<Suggestion> suggestions() const;
    int presses() const { return m_presses; }
    int clicks() const { return m_clicks; }
    QString summary() const;

private:
    int m_presses = 0, m_clicks = 0, m_bounces = 0, m_overlaps = 0, m_short = 0, m_gaps = 0, m_reversals = 0, m_moves = 0;
    int m_bounceMax = 0, m_shortest = 1000, m_gapMax = 0;
    double m_clickMove = 0, m_clickMoveMax = 0, m_turns = 0;
    int m_clickMoves = 0;
    QHash<Code, qint64> m_down, m_up;
    QHash<Code, quint32> m_scan;
    qint64 m_lastDown = 0;
    Code m_lastKey = 0;
    bool m_button = false;
    QPointF m_clickAcc;
    double m_lastAngle = 0;
    qint64 m_lastMove = 0, m_wheelUs = 0;
    int m_wheelDir = 0;
};

// One full turn in a game: counts of the mouse for it, and the mouse's dots per inch.
inline double cmPer360(double counts, double dpi) { return dpi > 0 ? counts / dpi * 2.54 : 0; }
// The sensitivity for another game that turns the same: from what one count turns in each (degrees per count at sensitivity 1).
inline double sameFeel(double sens, double yawFrom, double yawTo) { return yawTo > 0 ? sens * yawFrom / yawTo : 0; }
// A mouse's dots per inch, from how far it went and how many counts that was.
inline double dpiFrom(double counts, double mm) { return mm > 0 ? counts / (mm / 25.4) : 0; }
}  // namespace Assist
