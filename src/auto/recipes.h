// Ready-made macros and flows, to be changed and built upon: some made here, most from assets/library.json.
#pragma once
#include <QStringList>
#include <QVector>
#include <functional>

#include "core/model.h"
#include "core/schema.h"

struct Recipe {
    QString id, name, cat, icon, text;
    QStringList needs;                    // Excel, Word, PowerPoint, Outlook, Browser, AutoHotkey, Python, Password
    bool samples = false;                 // works on the sample files at first
    std::function<Macro()> make;          // without an ID
    std::function<QVector<Script>()> scripts = nullptr;
    // ---- those from the library
    QString side = QStringLiteral("auto"); // "game" or "auto"
    QStringList games = {};                    // what it's for: kinds of games, or programs
    QString rules = {};                        // "": fine anywhere; "online": look at the game's rules; "alone": for playing alone
    QString tip = {};                          // how to go about it
    Params params = {};                        // what can be set before it's added
    QJsonObject json = {};                     // the macro, with @@id@@ where a parameter goes
};

const QVector<Recipe> &recipes();         // the ones made here: flows across several programs
const QVector<Recipe> &library();         // those of assets/library.json, of both sides
QVector<const Recipe *> ready(const QString &side);
const Recipe *readyById(const QString &id);
QStringList readyCategories(const QString &side);
QJsonObject readyDefaults(const Recipe &r);
// The macro with these values, without an ID. Triggers that start it without a key are off, unless `self`.
Macro readyMacro(const Recipe &r, const QJsonObject &values = {}, bool self = false);
bool startsItself(const Trigger &t);      // at a time, when something happens: not by a key
bool typedWith(const QString &keys);      // a key one writes or clicks with: as a hotkey it would be missed everywhere else
QStringList missing(const Recipe &r);     // what it needs and isn't on this PC
