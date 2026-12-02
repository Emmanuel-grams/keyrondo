// What Windows keeps for each program: its compatibility settings, and what can be seen of a running program from outside
// (which modules it has loaded), for Raw input for old games. Nothing here goes into another program.
#pragma once
#include <QString>
#include <QStringList>

namespace Compat {
// Where Windows keeps the user's own compatibility settings, under HKEY_CURRENT_USER.
extern const wchar_t *const LayersKey;

QString exePath(quint32 pid);                        // the program's file; empty when it can't be asked
quint32 pidOf(const QString &exe);                   // a running program of that name; 0: none
QStringList modules(quint32 pid);                    // the names of its modules, in small letters; empty when it can't be asked

// "High DPI scaling override: Application": the program draws for itself, so Windows doesn't scale its pointer positions.
// key: another place under HKEY_CURRENT_USER, for tests.
bool highDpi(const QString &path, const wchar_t *key = LayersKey);
bool setHighDpi(const QString &path, bool on, const wchar_t *key = LayersKey, QString *error = nullptr);
// The flags as text, with HIGHDPIAWARE put in or taken out: "~ RUNASADMIN HIGHDPIAWARE". Empty: nothing is left.
QString withHighDpi(const QString &flags, bool on);
}  // namespace Compat
