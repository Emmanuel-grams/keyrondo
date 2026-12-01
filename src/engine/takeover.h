// Keyrondo was called EG Macros until 1.3. This takes over what that left behind: macros and settings, starting with
// Windows, and shortcuts on the desktop that run a macro. Nothing is taken away from the old folder.
#pragma once
#include <QString>

namespace Takeover {
QString oldData();                                              // where EG Macros kept everything
QString newData();

// Works before there's a QApplication.
bool oldRunning(const QString &oldDir);
bool quitOld(const QString &oldDir, int timeoutMs);             // asks it to save and quit. False: it still runs
enum Copied { Nothing, Done, Failed };
Copied copyData(const QString &oldDir, const QString &newDir);  // only when there's no library in the new folder yet

bool autostart(const QString &runKey = QString());              // EG Macros started with Windows: now this program does
int shortcuts(const QString &folder, const QString &exe);       // how many now start this program
}  // namespace Takeover
