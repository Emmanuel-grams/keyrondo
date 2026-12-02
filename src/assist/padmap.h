// A controller as keyboard and mouse, with its sticks and triggers shaped first: everything for controllers that works
// without a driver, because what comes out is keys and pointer movement that Keyrondo sends itself.
#pragma once
#include <QHash>
#include <QPointF>
#include <memory>

#include "assist/keyfilter.h"
#include "assist/pointer.h"
#include "core/pad.h"

namespace Assist {

class StickShape {
public:
    void set(const Feature &f);                // "stick"; off: as it is
    QPointF apply(double x, double y, qint64 us);
    double edgeAt(double angle) const;         // what was learned, 0: nothing yet

private:
    bool m_on = false;
    double m_dead = 0.08, m_outer = 0.95, m_curve = 1, m_smooth = 0;
    bool m_radial = true, m_circle = true, m_square = false, m_snapback = true;
    int m_gate = 0, m_dir = -1;
    QVector<double> m_edge = QVector<double>(72, 0.0);
    OneEuro m_ex, m_ey;
    QPointF m_prev;
    qint64 m_prevUs = 0, m_snapUntil = 0;
};

class TriggerShape {
public:
    void set(const Feature &f);
    bool update(double v);                     // pressed now
    bool second() const { return m_second; }
    bool down() const { return m_down; }

private:
    double m_point = 0.3, m_secondAt = 0.9;
    bool m_hair = false, m_down = false, m_second = false;
    double m_peak = 0, m_low = 1;
};

class PadMapper {
public:
    static std::unique_ptr<PadMapper> make(const Features &f, QStringList *problems = nullptr);
    void state(int pad, const Pads::State &s, qint64 us);
    void keep(const QVector<int> &ids);       // those that are still connected
    struct Out {
        QVector<Ev> keys;                      // keyboard keys and mouse buttons
        double dx = 0, dy = 0;                 // pixels
        double wheel = 0, hwheel = 0;          // 120 a notch
    };
    Out tick(qint64 us);
    Out flush(qint64 us);
    bool moving() const { return m_moving; }
    std::function<void(const Note &)> noted;

private:
    enum Use { Wasd, Arrows, Pointer, Wheel, Nothing };
    static Use useOf(const QString &s);
    void key(Code c, bool down, qint64 us, Out &o);
    Code target(Code pad) const;
    void put(const QVector<Ev> &padEvents, qint64 us, Out &o);

    bool m_copilot = false, m_gyro = false;
    QString m_hand;
    Use m_left = Wasd, m_right = Pointer;
    double m_speed = 1200, m_curve = 2, m_dirs = 0.5;
    QHash<int, Code> m_buttons;                // Pads bit → key
    StickShape m_sl, m_sr;
    TriggerShape m_tl, m_tr;
    Code m_second = 0;
    bool m_secondDown = false;
    double m_gyroSpeed = 20, m_gyroSteady = 0.3;
    Code m_gyroKey = 0;
    std::unique_ptr<KeyFilter> m_filter;       // double presses, toggles, SOCD
    QHash<int, Pads::State> m_pads;
    quint32 m_bits = 0;                        // as Pads codes, before the filter
    QHash<Code, int> m_count;                  // keys down, by how many pad buttons
    QSet<Code> m_padDown;                      // after the filter
    int m_ldir = -1, m_rdir = -1;
    qint64 m_last = 0;
    bool m_moving = false;
};
}  // namespace Assist
