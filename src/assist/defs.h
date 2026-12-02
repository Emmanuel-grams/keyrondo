// Every feature of Assistance: its page, name, what it does, where it reaches, and its settings with their defaults.
#pragma once
#include "core/schema.h"

namespace Assist {
// The pages: "keys", "mouse", "pad", "all". Def::tip says what it does, Def::group where it works ("games": most games;
// "pointer": where the pointer is used; "typing"; "all": every program; "desktop").
const QVector<Def> &defs();
const Def *def(const QString &id);
QJsonObject defaults(const QString &id);   // with "on": false
QString reach(const Def &d);               // in words
// A feature that only some games allow, which is never on by itself in a profile for every program.
bool gameOnly(const QString &id);
}  // namespace Assist
