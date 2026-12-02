// The pointer, cleaned: steadiness, angle snapping, slower when wanted, paths without jumps, bumps left out, the wheel, and
// what happens at the edges of monitors. Works on movements; whoever calls it sends what comes out.
#pragma once
#include <QPointF>
#include <QRect>
#include <deque>
#include <functional>
#include <memory>

#include "assist/core.h"

namespace Assist {

// Steady when slow, quick when fast (Casiez, Roussel, Vogel: the 1€ filter).
class OneEuro {
public:
    void set(double minCutoff, double beta, double dCutoff = 1.0) { m_min = minCutoff, m_beta = beta, m_dc = dCutoff; }
    double put(double x, double dtSec);
    void reset() { m_started = false; }
    double value() const { return m_x; }

private:
    static double alpha(double cutoff, double dt);
    double m_min = 1, m_beta = 0, m_dc = 1;
    bool m_started = false;
    double m_x = 0, m_dx = 0;
};

class PointerFilter {
public:
    // raw: in games that read the mouse directly; numbers are counts instead of pixels
    static std::unique_ptr<PointerFilter> make(const Features &f, bool raw);
    bool empty() const { return !m_any; }
    bool smooths() const { return m_steady != None; }

    // A movement as it came; what it should be instead, in the same units. Fractions are kept by the caller.
    QPointF move(double dx, double dy, qint64 us);
    QPointF tick(qint64 us);      // what's still to come of a smoothed movement
    qint64 due() const;
    void reset();

    void buttonDown(qint64 us);   // steady clicks: the pointer stays still for a moment
    void typed(qint64 us);
    double speed() const { return m_speed; }   // per ms, lately

    std::function<bool(Code)> held;            // is this key or button held now
    std::function<double()> target;            // 0 to 1: how much the crosshair is over a target
    std::function<void(const Note &)> noted;

private:
    enum Steady { None, Euro, Average, String, Tremor };
    QPointF gain(QPointF d, qint64 us);
    QPointF smooth(QPointF d, qint64 us, bool fromTick);
    void note(Why w, int n, qint64 us, Code a = 0);
    bool isHeld(Code c) const { return c && held && held(c); }

    bool m_any = false;
    // paths
    bool m_doubled = false;
    double m_jump = 0;
    QPointF m_prev, m_spike;
    qint64 m_prevUs = 0, m_spikeUs = 0;
    // bumps, typing
    double m_bumpPx = 0;
    int m_restMs = 0, m_typingMs = 0;
    QPointF m_bumpAcc;
    bool m_bumping = false;
    qint64 m_lastMove = 0, m_typedAt = 0;
    // steady clicks
    int m_freezeMs = 0;
    double m_freezePx = 0;
    qint64 m_frozeAt = 0;
    QPointF m_freezeAcc;
    // direction
    double m_rotate = 0;          // radians
    QVector<double> m_snapTo;     // radians
    double m_snapStrength = 0, m_snapWithin = 0, m_snapSpeed = 0;
    Code m_snapKey = 0, m_axisKey = 0;
    int m_axis = 0;               // 1: across, 2: up and down
    bool m_axisWas = false;
    // gain
    double m_scale = 1;           // raw input for old games: slower, exactly
    Code m_precKey = 0, m_aimKey = 0, m_targetKey = 0;
    double m_prec = 1, m_aimSlow = 1, m_aimWobble = 0, m_aimLanding = 0, m_wobble = 0, m_landing = 0, m_target = 0;
    bool m_aim = false;
    std::deque<std::pair<qint64, double>> m_dirs;   // when, which way: every 2 px at most
    QPointF m_dirAcc;
    double m_speed = 0, m_now = 0, m_quick = 0, m_peak = 0;   // per ms: lately, this movement, the last few ms, the fastest lately
    // steadiness
    Steady m_steady = None;
    double m_strength = 0, m_string = 0;
    OneEuro m_ex, m_ey;
    QPointF m_raw, m_out;         // where the hand is, where the pointer is
    std::deque<std::pair<qint64, QPointF>> m_window;
    QPointF m_t1, m_t2;           // tremor: two passes
    qint64 m_smoothUs = 0;
    bool m_tail = false;
    qint64 m_noteAt[int(Why::Count)] = {};
};

// The wheel: notches the wrong way, doubled notches, speed, sideways.
class WheelFilter {
public:
    static std::unique_ptr<WheelFilter> make(const Features &f);
    // 120 a notch; one of them is 0. What to send instead; (0, 0): nothing.
    QPoint wheel(int dx, int dy, qint64 us);
    std::function<bool(Code)> held;
    std::function<void(const Note &)> noted;

private:
    int m_reverse = 0, m_notch = 0;
    double m_speed = 1, m_accel = 0;
    Code m_side = 0;
    int m_lastDir = 0;   // +1, -1; with the axis: ±2
    qint64 m_lastUs = 0;
    double m_restX = 0, m_restY = 0;
};

// Edges between monitors, going round, the same speed on monitors of different sizes.
class Edges {
public:
    static std::unique_ptr<Edges> make(const Features &f);
    void setScreens(const QVector<QRect> &rects, const QVector<double> &scales, int primary);
    // from where the pointer is to where it would go: where it goes
    QPoint apply(QPoint from, QPointF delta, qint64 us);
    bool scales() const { return m_dpi; }
    std::function<void(const Note &)> noted;

private:
    int at(QPoint p) const;
    int m_sticky = 0;
    bool m_wrap = false, m_dpi = false;
    QVector<QRect> m_r;
    QVector<double> m_s;
    int m_primary = 0;
    double m_push = 0;
    QPointF m_rest;
    qint64 m_noteAt = 0;
};
}  // namespace Assist
