#include "engine/takeover.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

#include "engine/winutil.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace Takeover {

// KEYRONDO_LOCAL: somewhere else than %LOCALAPPDATA% (tests)
static QString local() { return qEnvironmentVariable("KEYRONDO_LOCAL", QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)); }
QString oldData() { return local() + QStringLiteral("/EGMacros"); }
QString newData() { return local() + QStringLiteral("/Keyrondo"); }

// The pipe EG Macros listens on for a second start; named as it named it.
static std::wstring pipe(const QString &oldDir) {
    const QString n = QStringLiteral("EGMacros-") + QString::number(qHash(QDir(oldDir).absolutePath().toLower()), 16) + QLatin1Char('-') + qEnvironmentVariable("USERNAME");
    return (QStringLiteral("\\\\.\\pipe\\") + n).toStdWString();
}

bool oldRunning(const QString &oldDir) {
    if (WaitNamedPipeW(pipe(oldDir).c_str(), 1)) return true;
    return GetLastError() != ERROR_FILE_NOT_FOUND;  // it's there, and busy
}

bool quitOld(const QString &oldDir, int timeoutMs) {
    if (!oldRunning(oldDir)) return true;
    const std::wstring name = pipe(oldDir);
    const ULONGLONG end = GetTickCount64() + ULONGLONG(timeoutMs);
    bool asked = false;
    while (GetTickCount64() < end) {
        if (!asked) {
            const HANDLE h = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (h != INVALID_HANDLE_VALUE) {
                static const char what[] = "[\"--quit\"]\n";
                DWORD n = 0;
                asked = WriteFile(h, what, sizeof what - 1, &n, nullptr) && n == sizeof what - 1;
                FlushFileBuffers(h);
                CloseHandle(h);
            }
        }
        if (!oldRunning(oldDir)) {
            Sleep(250);  // its last save
            return true;
        }
        Sleep(60);
    }
    return false;
}

Copied copyData(const QString &oldDir, const QString &newDir) {
    static const QString lib = QStringLiteral("/library.json");
    if (QFile::exists(newDir + lib) || !QFile::exists(oldDir + lib)) return Nothing;
    const QDir from(oldDir);
    QDirIterator it(oldDir, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    bool ok = QDir().mkpath(newDir);
    while (ok && it.hasNext()) {
        const QString f = it.next(), rel = from.relativeFilePath(f), to = newDir + QLatin1Char('/') + rel;
        if (rel == QLatin1String("library.json")) continue;
        if (!QDir().mkpath(QFileInfo(to).absolutePath())) return Failed;
        if (!QFile::exists(to)) QFile::copy(f, to);  // a backup that can't be read doesn't matter
    }
    if (!ok) return Failed;
    // last, and whole: until it's there, the next start tries again
    const QString part = newDir + lib + QStringLiteral(".part");
    QFile::remove(part);
    if (!QFile::copy(oldDir + lib, part) || QFileInfo(part).size() != QFileInfo(oldDir + lib).size() || !QFile::rename(part, newDir + lib)) {
        QFile::remove(part);
        return Failed;
    }
    return Done;
}

bool autostart(const QString &runKey) {
    QSettings s(runKey.isEmpty() ? QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run") : runKey, QSettings::NativeFormat);
    static const QString was = QStringLiteral("EG Macros"), is = QStringLiteral("Keyrondo");
    if (!s.contains(was)) return false;
    if (!s.contains(is)) s.setValue(is, QStringLiteral("\"%1\" --tray").arg(QDir::toNativeSeparators(QCoreApplication::applicationFilePath())));
    s.remove(was);
    return true;
}

int shortcuts(const QString &folder, const QString &exe) {
    int n = 0;
    // System: shortcuts to what isn't there any more
    for (const QFileInfo &f : QDir(folder).entryInfoList({QStringLiteral("*.lnk")}, QDir::Files | QDir::System))
        if (Win::retarget(f.absoluteFilePath(), QStringLiteral("EGMacros.exe"), exe)) ++n;
    return n;
}
}  // namespace Takeover
