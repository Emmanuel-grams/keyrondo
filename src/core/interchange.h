// Reading other programs' macros and writing AutoHotkey scripts.
#pragma once
#include "core/model.h"

namespace Interchange {
// A macro exported from Razer Synapse (XML).
QVector<Macro> fromSynapse(const QByteArray &xml, QString *err);
// An AutoHotkey v2 script. Actions it has no equivalent for become comments; their number is put in *skipped.
QString toAutoHotkey(const Macro &m, int *skipped);
}  // namespace Interchange
