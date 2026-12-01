// What the keyboard and mouse check has seen: every press with its device and its times.
#pragma once
#include <QHash>
#include <QVector>

#include "engine/hook.h"

struct KeyPress {
    int id = 0;
    Keys::Code code = 0;
    int dev = -1;            // -1: unknown
    quint32 scan = 0;
    int how = 0;             // 1: kept from programs by Keyrondo, 2: sent by Keyrondo
    qint64 down = 0, up = 0; // us; up 0: still held
    qint64 gap = -1;         // since the press before, of any key; -1: the first one
    qint64 rest = -1;        // since this key was let go
    int repeats = 0;
    qint64 firstRepeat = 0, lastRepeat = 0;
    bool bounce = false;     // again so soon that no finger did it
    qint64 held(qint64 now) const { return (up ? up : now) - down; }
};

class KeyStats {
public:
    static constexpr qint64 Bounce = 30000;
    // True: something is new. Presses whose times have changed are in dirty().
    bool put(const HookEvent &e);
    const QVector<KeyPress> &presses() const { return m_p; }
    const KeyPress *find(int id) const;
    QVector<int> takeDirty();
    void clear();

    struct Summary {
        int presses = 0, held = 0, most = 0, bounces = 0, wheel = 0;
        double shortest = 0, average = 0, longest = 0;   // ms held
        double gapShortest = 0, gapAverage = 0;          // ms between presses that follow each other
        int bestSecond = 0;                              // presses in the busiest second
        double repeatDelay = 0, repeatRate = 0;          // ms, per second
        Keys::Code worst = 0;                            // what bounces most
        QHash<Keys::Code, int> bounced;
    };
    Summary summary(qint64 now, int dev = -2) const;     // of one device; -2: of all
    struct OfKey {
        int presses = 0, bounces = 0;
        double shortest = 0, average = 0;
    };
    OfKey ofKey(Keys::Code c) const;

private:
    static constexpr int Keep = 4000;
    QVector<KeyPress> m_p;
    QHash<Keys::Code, qint64> m_up;
    QVector<int> m_dirty;
    int m_next = 1;
    qint64 m_last = 0;
};
