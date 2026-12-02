// Profiles of Assistance: one for every program, and one each for programs and games that want something else. Saved in
// the library's settings under "assist".
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <QVector>

#include "assist/core.h"

namespace Assist {

struct Profile {
    QString id, name;
    bool on = true;
    QStringList apps;      // exe names; empty: every program
    QString title;         // also has to be in the window's title
    Features f;
    QJsonObject toJson() const;
    static Profile fromJson(const QJsonObject &o);
    bool any() const;      // some feature is on
};

struct Settings {
    bool on = false;               // Assistance as a whole; off by default
    QVector<Profile> profiles;     // [0]: every program
    QStringList single;            // games confirmed as played alone or with friends, for the slowdown over targets
    bool told = false;             // the warning of the first start was shown
    QString key = QStringLiteral("Ctrl+Alt+F12");   // turns it on and off
    QJsonObject toJson() const;
    static Settings fromJson(const QJsonObject &o);
    // which profile for this program; 0: the one for every program. Profiles for a program take the place of the one for every
    // program, they don't add to it.
    int pick(const QString &exe, const QString &title) const;
};

struct Preset {
    QString id, name, text;
    Features f;
};
const QVector<Preset> &presets();
// A preset added to a profile's features: what it sets is on, the rest is left as it was.
Features withPreset(const Features &f, const Preset &p);
// Short words for what's on in a profile: "SOCD, steadiness".
QString onText(const Features &f, int most = 4);
}  // namespace Assist
