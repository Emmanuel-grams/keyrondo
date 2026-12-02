// Assistance: what all of its filters share. Plain code without Windows, so that it can be tried with made-up input and a
// clock of its own. Everything works on the user's own input: it holds back, lets go early or a little later, shortens,
// and gives back what is still held. Nothing here presses anything by itself.
#pragma once
#include <QJsonObject>
#include <QMutex>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include "core/keys.h"

namespace Assist {
using Code = Keys::Code;

// One press or release, of a key, a mouse button or a controller's button.
struct Ev {
    Code c = 0;
    bool down = false;
    qint64 us = 0;
    quint32 scan = 0;     // where it is on the keyboard; 0x100 marks an extended key
    bool orig = false;    // the very event that came in, unchanged and right now: it may go on as it is
    bool repeat = false;  // Windows' repeat of a held key
};

// Why something was changed, for the page that tells it in words.
enum class Why : quint8 {
    Socd, Group, Cut, Together, Longer, Through, Bounce, Slow, Overlap, Toggle, Hold, OneShot, Caps, TapHold, OneHand, Repeat, Place,
    Blocked, Locked, Stuck, SecondButton, FastClick, Steady, Snap, Wobble, Precision, Landing, Jump, Doubled, Bump, Typing, Freeze, Wheel,
    Edge, Target, Dwell, Pad, Count
};
QString whyName(Why w);

struct Note {
    qint64 us = 0;
    Why why = Why::Socd;
    Code a = 0, b = 0;  // what was changed, and what because of
    int n = 0;          // ms, px or percent, as the kind says
};
QString noteText(const Note &n);   // "held back A: D was pressed 12 ms later"

// Notes from every thread; the page takes them now and then.
class Notes {
public:
    void put(const Note &n);
    QVector<Note> take();
    QVector<int> counts() const;   // by Why, since the start
    void clear();

private:
    mutable QMutex m_lock;
    QVector<Note> m_new;
    QVector<int> m_counts = QVector<int>(int(Why::Count), 0);
};

// "A D; W S" → {{A, D}, {W, S}}. Unknown names are left out; *bad gets them.
QVector<QVector<Code>> keyGroups(const QString &s, QStringList *bad = nullptr);
QVector<Code> keyList(const QString &s, QStringList *bad = nullptr);
QVector<Keys::Combo> comboList(const QString &s, QStringList *bad = nullptr);

// The key that is at this place on a US keyboard ("same place on every layout"), from its scan code. 0: none.
Code usAt(quint32 scan);
// The scan code of a key on a US keyboard. 0: unknown.
quint32 usScan(Code c);
// Where a key is on the keyboard: row, and its place along the row in key widths. False: not on the main block.
bool place(quint32 scan, double *row, double *col);
bool neighbours(quint32 a, quint32 b);
// The key on the other half, as if mirrored at the middle of the keyboard (Half-QWERTY). 0: none.
quint32 mirrored(quint32 scan);
bool leftHalf(quint32 scan);
bool isLetter(Code c);
bool isModifier(Code c);

// A feature's settings, as saved: {"on": true, ...}
struct Feature {
    QJsonObject p;
    bool on() const { return p.value("on").toBool(); }
    double num(const char *k, double def) const { return p.value(QLatin1String(k)).toDouble(def); }
    bool check(const char *k, bool def) const { return p.value(QLatin1String(k)).toBool(def); }
    QString text(const char *k, const QString &def = {}) const {
        const QJsonValue v = p.value(QLatin1String(k));
        return v.isString() ? v.toString() : def;
    }
};
using Features = QJsonObject;   // feature id → its settings
Feature feature(const Features &f, const char *id);
}  // namespace Assist
