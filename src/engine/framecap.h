// A program's frame rate, capped by the graphics driver's own limiter, for as long as Keyrondo is asked to. With an
// NVIDIA card that is "Max Frame Rate" in the driver's profile for that program, as its control panel sets it. Nothing is
// put into the program itself, so anti-cheat has nothing to see. Any thread, one at a time.
#pragma once
#include <QJsonObject>
#include <QString>

namespace FrameCap {

// How to put it back.
struct Undo {
    QString exe;
    QString profile;      // the driver's profile it was set in
    bool made = false;    // that profile was made for it, and goes again
    bool had = false;     // the profile had a limit of its own before
    quint32 was = 0;      // which
    int fps = 0;          // what it was capped at
    bool valid() const { return !exe.isEmpty() && !profile.isEmpty(); }
    QJsonObject toJson() const;
    static Undo fromJson(const QJsonObject &o);
};

QString unavailable();                   // why it can't be done on this PC; "": it can
bool set(const QString &exe, int fps, Undo *undo, QString *err);
bool undo(const Undo &u, QString *err, bool *did = nullptr);  // did: there was something to put back
int current(const QString &exe, QString *profile = nullptr, QString *err = nullptr);  // the limit there now; 0: none; -1: unknown
constexpr int FPS_MAX = 1023;            // the driver's highest

}  // namespace FrameCap
