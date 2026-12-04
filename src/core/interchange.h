// Reading other programs' macros and writing AutoHotkey scripts.
#pragma once
#include "core/model.h"

namespace Interchange {
// Which program a file is from: "synapse", "ghub", "icue", "tinytask", or "" (Keyrondo's own, or not known).
QString kindOf(const QString &path, const QByteArray &data);

// A macro exported from Razer Synapse (XML).
QVector<Macro> fromSynapse(const QByteArray &xml, QString *err);
// The macros in Logitech G HUB's settings: its settings.db, or the JSON inside it. *err may also be a note when
// macros were found but some steps couldn't be brought over.
QVector<Macro> fromGHub(const QString &path, QString *err);
QVector<Macro> fromGHubJson(const QByteArray &json, QString *err);
QString ghubSettings();     // where G HUB keeps them on this PC; "" when it isn't there
// The macros in a profile exported from Corsair iCUE (.cueprofile, XML).
QVector<Macro> fromICue(const QByteArray &xml, QString *err);
// A TinyTask recording (.rec): its keys, clicks and moves, as Keyrondo would have recorded them.
QVector<Macro> fromTinyTask(const QByteArray &rec, const QString &name, QString *err);

// An AutoHotkey v2 script. Actions it has no equivalent for become comments; their number is put in *skipped.
QString toAutoHotkey(const Macro &m, int *skipped);
}  // namespace Interchange
