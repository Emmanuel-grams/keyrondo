// Keys chosen on a picture, kept as the text a setting has: "W A S D", "A D; W S", "LWin Alt+Tab", "A=Space B=LCtrl".
// What a click on a key does to that text, without any window, so that it can be tested.
#pragma once
#include <QMap>
#include <QStringList>
#include <QVector>

#include "core/keys.h"

namespace Assist::Choice {
enum class Mode { Keys, Pairs, Groups, Combos, Key, PadKeys, PadPairs, PadKey };
Mode modeOf(const QString &pick);       // "keys", "pairs", "groups", "combos", "key", "padkeys", "padpairs", "padkey"
bool forPad(Mode m);                    // controller buttons, not keys
bool grouped(Mode m);                   // pairs and groups: several lists
bool takes(Mode m, Keys::Code c);       // a controller's button for a controller's mode, anything else for the rest

// The text as groups of names. Lists, combinations and one key are one group.
QVector<QStringList> parse(Mode m, const QString &text);
QString format(Mode m, const QVector<QStringList> &groups);

struct State {
    QVector<QStringList> g;
    int cur = -1;                       // the group the next click goes to; -1: a new one
    quint8 mods = 0;                    // combinations: Ctrl, Shift, Alt, Win held down on the picture
    Keys::Code lastMod = 0;             // the one held last, for "on its own"
};
State start(Mode m, const QString &text);
// A key clicked or pressed: added, or taken away when it's there already. A modifier, for combinations, is held or let go.
void click(Mode m, State &s, Keys::Code c);
void alone(State &s);                   // combinations: the modifier held last, on its own
void newGroup(State &s);                // the next click starts another group
int groupOf(const State &s, const QString &name);   // -1: in none
QString heldText(const State &s);       // "Ctrl+Alt+…", or empty

// The controller mapping's buttons: "A=Space B=LCtrl", by Pads bit.
QMap<int, QString> padButtons(const QString &text, QStringList *bad = nullptr);
QString padButtonsText(const QMap<int, QString> &m);
QString padName(int bit);               // "A", "LB", "Up", as the mapping writes them; empty: none
int padBit(const QString &name);        // "A" or "PadA"; -1: none
}  // namespace Assist::Choice
