#include "engine/compat.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>

namespace Compat {
const wchar_t *const LayersKey = L"Software\\Microsoft\\Windows NT\\CurrentVersion\\AppCompatFlags\\Layers";

QString exePath(quint32 pid) {
    const HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return {};
    wchar_t buf[MAX_PATH * 2];
    DWORD n = DWORD(std::size(buf));
    const bool ok = QueryFullProcessImageNameW(h, 0, buf, &n);
    CloseHandle(h);
    return ok ? QString::fromWCharArray(buf, int(n)) : QString();
}

quint32 pidOf(const QString &exe) {
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W e{};
    e.dwSize = sizeof e;
    quint32 pid = 0;
    for (BOOL ok = Process32FirstW(snap, &e); ok && !pid; ok = Process32NextW(snap, &e))
        if (exe.compare(QString::fromWCharArray(e.szExeFile), Qt::CaseInsensitive) == 0) pid = e.th32ProcessID;
    CloseHandle(snap);
    return pid;
}

QStringList modules(quint32 pid) {
    QStringList out;
    if (!pid) return out;
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return out;
    MODULEENTRY32W m{};
    m.dwSize = sizeof m;
    for (BOOL ok = Module32FirstW(snap, &m); ok; ok = Module32NextW(snap, &m)) out << QString::fromWCharArray(m.szModule).toLower();
    CloseHandle(snap);
    return out;
}

QString withHighDpi(const QString &flags, bool on) {
    QStringList t = flags.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    // the three overrides of the same setting: only one of them at a time
    for (const char *x : {"HIGHDPIAWARE", "DPIUNAWARE", "GDIDPISCALING"}) t.removeAll(QLatin1String(x));
    t.removeAll(QStringLiteral("~"));
    if (on) t << QStringLiteral("HIGHDPIAWARE");
    if (t.isEmpty()) return {};
    t.prepend(QStringLiteral("~"));   // set by the user, not by Windows' own lists
    return t.join(QLatin1Char(' '));
}

static QString read(const QString &path, const wchar_t *key) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, key, 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return {};
    wchar_t buf[1024];
    DWORD type = 0, size = sizeof buf - sizeof(wchar_t);
    const std::wstring name = path.toStdWString();
    QString v;
    if (RegQueryValueExW(k, name.c_str(), nullptr, &type, reinterpret_cast<BYTE *>(buf), &size) == ERROR_SUCCESS && type == REG_SZ) {
        buf[size / sizeof(wchar_t)] = 0;
        v = QString::fromWCharArray(buf);
    }
    RegCloseKey(k);
    return v;
}

bool highDpi(const QString &path, const wchar_t *key) {
    return read(path, key).split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QStringLiteral("HIGHDPIAWARE"));
}

bool setHighDpi(const QString &path, bool on, const wchar_t *key, QString *error) {
    if (path.isEmpty()) {
        if (error) *error = QStringLiteral("the program's file isn't known");
        return false;
    }
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, key, 0, nullptr, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) {
        if (error) *error = QStringLiteral("Windows didn't let the setting be written");
        return false;
    }
    const QString now = withHighDpi(read(path, key), on);
    const std::wstring name = path.toStdWString(), data = now.toStdWString();
    LSTATUS r;
    if (now.isEmpty()) {
        r = RegDeleteValueW(k, name.c_str());
        if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;
    } else r = RegSetValueExW(k, name.c_str(), 0, REG_SZ, reinterpret_cast<const BYTE *>(data.c_str()), DWORD((data.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
    if (r != ERROR_SUCCESS && error) *error = QStringLiteral("Windows didn't let the setting be written");
    return r == ERROR_SUCCESS;
}
}  // namespace Compat
