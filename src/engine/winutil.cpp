#include <atomic>

#include "engine/winutil.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QRegularExpression>
#include <QSettings>

#include <initguid.h>
#include <windows.h>
#include <dwmapi.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <powrprof.h>
#include <sapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <uiautomation.h>
#include <windowsx.h>

#include "engine/clock.h"

namespace Win {

static HWND H(Hwnd h) { return reinterpret_cast<HWND>(h); }
static QString W(const wchar_t *s, int n = -1) { return QString::fromWCharArray(s, n); }
static const wchar_t *L(const QString &s) { return reinterpret_cast<const wchar_t *>(s.utf16()); }

namespace {
struct Com {  // COM for the length of a call, on any thread
    HRESULT hr;
    Com() : hr(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~Com() {
        if (SUCCEEDED(hr)) CoUninitialize();
    }
};
template <class T>
struct Ptr {
    T *p = nullptr;
    ~Ptr() {
        if (p) p->Release();
    }
    T *operator->() const { return p; }
    T **operator&() { return &p; }
    explicit operator bool() const { return p; }
};
}  // namespace

// ------------------------------------------------------------------------------------------------ windows
Hwnd active() { return Hwnd(GetForegroundWindow()); }

static QString exeOfPid(DWORD pid) {
    if (!pid) return {};
    const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return {};
    wchar_t buf[MAX_PATH * 2];
    DWORD n = MAX_PATH * 2;
    QString s;
    if (QueryFullProcessImageNameW(p, 0, buf, &n)) s = QFileInfo(W(buf, int(n))).fileName();
    CloseHandle(p);
    return s;
}

static BOOL CALLBACK hostedChild(HWND h, LPARAM lp) {
    auto *io = reinterpret_cast<QPair<DWORD, DWORD> *>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != io->first) {
        io->second = pid;
        return FALSE;
    }
    return TRUE;
}

static DWORD pidOf(HWND h) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    return pid;
}

QString exeOf(Hwnd h) {
    if (!h) return {};
    const DWORD pid = pidOf(H(h));
    QString s = exeOfPid(pid);
    if (s.compare(QLatin1String("ApplicationFrameHost.exe"), Qt::CaseInsensitive) == 0) {  // a Store app's frame
        QPair<DWORD, DWORD> io(pid, 0);
        EnumChildWindows(H(h), hostedChild, reinterpret_cast<LPARAM>(&io));
        if (io.second) s = exeOfPid(io.second);
    }
    return s;
}

QString title(Hwnd h) {
    wchar_t buf[512];
    // not GetWindowText: that can hang on a window that doesn't answer
    const int n = InternalGetWindowText(H(h), buf, 512);
    return W(buf, n);
}

Info info(Hwnd h) {
    Info i;
    i.hwnd = h;
    if (!h) return i;
    i.title = title(h);
    i.exe = exeOf(h);
    wchar_t cls[256];
    i.cls = W(cls, GetClassNameW(H(h), cls, 256));
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(H(h), DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r))) GetWindowRect(H(h), &r);
    i.rect = QRect(QPoint(r.left, r.top), QSize(r.right - r.left, r.bottom - r.top));
    i.pid = pidOf(H(h));
    return i;
}

struct Spec {
    QString title, exe, cls;
    QRegularExpression re;
    bool hasRe = false;
};

static Spec parseSpec(const QString &s) {
    static const QRegularExpression tok(QStringLiteral("(?:^|\\s)(exe|class):(\"[^\"]*\"|\\S+)"), QRegularExpression::CaseInsensitiveOption);
    Spec sp;
    QString rest = s;
    auto it = tok.globalMatch(s);
    while (it.hasNext()) {
        const auto m = it.next();
        QString v = m.captured(2);
        if (v.startsWith(QLatin1Char('"'))) v = v.mid(1, v.size() - 2);
        (m.captured(1).compare(QLatin1String("exe"), Qt::CaseInsensitive) == 0 ? sp.exe : sp.cls) = v;
        rest.replace(m.captured(0), QString());
    }
    rest = rest.trimmed();
    if (rest.startsWith(QLatin1String("re:"), Qt::CaseInsensitive)) {
        sp.re = QRegularExpression(rest.mid(3), QRegularExpression::CaseInsensitiveOption);
        sp.hasRe = sp.re.isValid();
    } else sp.title = rest;
    return sp;
}

static bool hit(const Info &i, const Spec &s) {
    if (!s.exe.isEmpty() && i.exe.compare(s.exe, Qt::CaseInsensitive) != 0 &&
        QFileInfo(i.exe).completeBaseName().compare(s.exe, Qt::CaseInsensitive) != 0)
        return false;
    if (!s.cls.isEmpty() && i.cls.compare(s.cls, Qt::CaseInsensitive) != 0) return false;
    if (s.hasRe && !s.re.match(i.title).hasMatch()) return false;
    return s.title.isEmpty() || i.title.contains(s.title, Qt::CaseInsensitive);
}

bool matches(const Info &i, const QString &spec) { return i.hwnd && hit(i, parseSpec(spec)); }

static bool switchable(HWND h) {
    if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return false;
    const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return false;
    int cloaked = 0;
    DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
    wchar_t b[2];
    return !cloaked && InternalGetWindowText(h, b, 2) > 0;
}

QVector<Info> list() {
    QVector<Info> v;
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        if (switchable(h)) reinterpret_cast<QVector<Info> *>(lp)->append(info(Hwnd(h)));
        return TRUE;
    }, reinterpret_cast<LPARAM>(&v));
    return v;
}

Hwnd find(const QString &spec) {
    if (spec.trimmed().isEmpty()) return active();
    const Spec s = parseSpec(spec);
    const Info a = info(active());
    if (a.hwnd && hit(a, s)) return a.hwnd;
    struct Ctx {
        const Spec *s;
        Hwnd found;
    } c{&s, 0};
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto *x = reinterpret_cast<Ctx *>(lp);
        if (switchable(h) && hit(info(Hwnd(h)), *x->s)) {
            x->found = Hwnd(h);
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&c));
    return c.found;
}

Hwnd at(QPoint p) {
    const HWND h = WindowFromPoint(POINT{p.x(), p.y()});
    return Hwnd(h ? GetAncestor(h, GA_ROOT) : nullptr);
}

QString specFor(const Info &i) {
    if (!i.exe.isEmpty()) return QStringLiteral("exe:") + (i.exe.contains(QLatin1Char(' ')) ? QLatin1Char('"') + i.exe + QLatin1Char('"') : i.exe);
    return i.title;
}

bool activate(Hwnd hw) {
    const HWND h = H(hw);
    if (!h) return false;
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
    if (GetForegroundWindow() == h) return true;
    if (!SetForegroundWindow(h)) {
        // Windows only lets the app in front hand over the foreground; joining its input queue counts
        const DWORD me = GetCurrentThreadId(), front = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
        if (front && front != me && AttachThreadInput(me, front, TRUE)) {
            BringWindowToTop(h);
            SetForegroundWindow(h);
            AttachThreadInput(me, front, FALSE);
        }
    }
    for (int i = 0; i < 20 && GetForegroundWindow() != h; ++i) Sleep(10);
    return GetForegroundWindow() == h;
}

void close(Hwnd h) { PostMessageW(H(h), WM_CLOSE, 0, 0); }

void setState(Hwnd h, const QString &s) {
    const int cmd = s == QLatin1String("minimize") ? SW_MINIMIZE : s == QLatin1String("maximize") ? SW_MAXIMIZE
                  : s == QLatin1String("hide") ? SW_HIDE : s == QLatin1String("show") ? SW_SHOW : SW_RESTORE;
    ShowWindowAsync(H(h), cmd);
}

void setTop(Hwnd h, bool on) { SetWindowPos(H(h), on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); }
bool isTop(Hwnd h) { return GetWindowLongPtrW(H(h), GWL_EXSTYLE) & WS_EX_TOPMOST; }

void setOpacity(Hwnd h, int pct) {
    const LONG_PTR ex = GetWindowLongPtrW(H(h), GWL_EXSTYLE);
    if (pct >= 100) {
        if (ex & WS_EX_LAYERED) SetLayeredWindowAttributes(H(h), 0, 255, LWA_ALPHA);
        return;
    }
    SetWindowLongPtrW(H(h), GWL_EXSTYLE, ex | WS_EX_LAYERED);
    SetLayeredWindowAttributes(H(h), 0, BYTE(qBound(10, pct, 100) * 255 / 100), LWA_ALPHA);
}

void moveTo(Hwnd hw, const QRect &r, bool move, bool size) {
    const HWND h = H(hw);
    if (IsZoomed(h) || IsIconic(h)) ShowWindow(h, SW_RESTORE);
    // the frame Windows reports has an invisible border around the one that's drawn
    RECT outer{}, vis{};
    GetWindowRect(h, &outer);
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &vis, sizeof vis))) vis = outer;
    const int l = vis.left - outer.left, t = vis.top - outer.top;
    const int dw = (outer.right - outer.left) - (vis.right - vis.left), dh = (outer.bottom - outer.top) - (vis.bottom - vis.top);
    SetWindowPos(h, nullptr, r.x() - l, r.y() - t, r.width() + dw, r.height() + dh,
                 SWP_NOZORDER | SWP_NOACTIVATE | (move ? 0 : SWP_NOMOVE) | (size ? 0 : SWP_NOSIZE));
}

QPoint clientOrigin(Hwnd h) {
    POINT p{0, 0};
    ClientToScreen(H(h), &p);
    return {p.x, p.y};
}

static HWND focusOf(HWND h) {
    GUITHREADINFO g{};
    g.cbSize = sizeof g;
    if (GetGUIThreadInfo(GetWindowThreadProcessId(h, nullptr), &g) && g.hwndFocus && (g.hwndFocus == h || IsChild(h, g.hwndFocus))) return g.hwndFocus;
    // in the background nothing has the focus: the biggest text-like child is the best guess
    struct Ctx {
        HWND best;
        qint64 area;
    } c{nullptr, 0};
    EnumChildWindows(h, [](HWND w, LPARAM lp) -> BOOL {
        wchar_t cls[128];
        const QString n = W(cls, GetClassNameW(w, cls, 128));
        if (IsWindowVisible(w) && (n.contains(QLatin1String("Edit"), Qt::CaseInsensitive) || n.contains(QLatin1String("Scintilla")) ||
                                   n.contains(QLatin1String("RenderWidget")))) {
            RECT r;
            GetWindowRect(w, &r);
            const qint64 a = qint64(r.right - r.left) * (r.bottom - r.top);
            auto *x = reinterpret_cast<Ctx *>(lp);
            if (a > x->area) x->best = w, x->area = a;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&c));
    return c.best ? c.best : h;
}

Hwnd focusIn(Hwnd h) { return Hwnd(focusOf(H(h))); }

bool postKeys(Hwnd h, quint32 vk, bool down) {
    const LPARAM scan = LPARAM(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)) << 16;
    return PostMessageW(focusOf(H(h)), down ? WM_KEYDOWN : WM_KEYUP, vk, down ? scan | 1 : scan | 1 | (LPARAM(1) << 30) | (LPARAM(1) << 31));
}

bool postText(Hwnd h, const QString &s) {
    const HWND f = focusOf(H(h));
    bool ok = f != nullptr;
    for (const QChar c : s)
        if (c != QLatin1Char('\r')) ok &= PostMessageW(f, WM_CHAR, c == QLatin1Char('\n') ? L'\r' : c.unicode(), 1) != 0;
    return ok;
}

bool postClick(Hwnd hw, QPoint client, const QString &button, int count) {
    HWND h = H(hw);
    POINT p{client.x(), client.y()};
    for (;;) {  // down to the child control that is really there
        const HWND c = ChildWindowFromPointEx(h, p, CWP_SKIPINVISIBLE | CWP_SKIPDISABLED | CWP_SKIPTRANSPARENT);
        if (!c || c == h) break;
        MapWindowPoints(h, c, &p, 1);
        h = c;
    }
    const bool r = button.startsWith(QLatin1Char('R')), m = button.startsWith(QLatin1Char('M'));
    const UINT d = r ? WM_RBUTTONDOWN : m ? WM_MBUTTONDOWN : WM_LBUTTONDOWN;
    const UINT u = r ? WM_RBUTTONUP : m ? WM_MBUTTONUP : WM_LBUTTONUP;
    const WPARAM k = r ? MK_RBUTTON : m ? MK_MBUTTON : MK_LBUTTON;
    const LPARAM lp = MAKELPARAM(p.x, p.y);
    bool ok = true;
    for (int i = 0; i < count; ++i) ok &= PostMessageW(h, d, k, lp) && PostMessageW(h, u, 0, lp);
    return ok;
}

static bool tokenElevated(HANDLE process) {
    HANDLE t;
    if (!OpenProcessToken(process, TOKEN_QUERY, &t)) return true;
    TOKEN_ELEVATION e{};
    DWORD n = 0;
    const bool ok = GetTokenInformation(t, TokenElevation, &e, sizeof e, &n);
    CloseHandle(t);
    return !ok || e.TokenIsElevated;
}

bool elevated(quint32 pid) {
    const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return pid != 0 && GetLastError() == ERROR_ACCESS_DENIED;
    const bool e = tokenElevated(p);
    CloseHandle(p);
    return e;
}

bool selfElevated() {
    static const bool e = tokenElevated(GetCurrentProcess());
    return e;
}

// ---------------------------------------------------------------------------------------------- processes
template <class F>
static void eachProcess(F f) {
    const HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W e{};
    e.dwSize = sizeof e;
    for (BOOL ok = Process32FirstW(s, &e); ok; ok = Process32NextW(s, &e))
        if (!f(e.th32ProcessID, W(e.szExeFile))) break;
    CloseHandle(s);
}

static bool sameExe(const QString &have, const QString &want) {
    return have.compare(want, Qt::CaseInsensitive) == 0 || QFileInfo(have).completeBaseName().compare(want, Qt::CaseInsensitive) == 0;
}

bool running(const QString &exe) {
    bool r = false;
    eachProcess([&](DWORD, const QString &n) { return !(r = sameExe(n, exe)); });
    return r;
}

QVector<qint64> startedAt(const QString &exe) {
    QVector<qint64> v;
    eachProcess([&](DWORD pid, const QString &name) {
        if (!sameExe(name, exe)) return true;
        if (const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            FILETIME made, ended, k, u;
            if (GetProcessTimes(p, &made, &ended, &k, &u)) v << qint64((quint64(made.dwHighDateTime) << 32 | made.dwLowDateTime) / 10000) - 11644473600000LL;
            CloseHandle(p);
        }
        return true;
    });
    return v;
}

QStringList processes() {
    QStringList l;
    eachProcess([&](DWORD, const QString &n) { l << n; return true; });
    return l;
}

int kill(const QString &exe, bool force) {
    int n = 0;
    QVector<DWORD> pids;
    eachProcess([&](DWORD pid, const QString &name) {
        if (pid != GetCurrentProcessId() && sameExe(name, exe)) pids << pid;
        return true;
    });
    if (!force) {
        for (const Info &i : list())
            if (pids.contains(i.pid)) close(i.hwnd), ++n;
        return n;
    }
    for (const DWORD pid : pids) {
        const HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        if (p && TerminateProcess(p, 1)) ++n;
        if (p) CloseHandle(p);
    }
    return n;
}

// -------------------------------------------------------------------------------------------- input state
bool physicallyDown(quint32 vk) { return GetAsyncKeyState(int(vk)) & 0x8000; }
bool toggled(quint32 vk) { return GetKeyState(int(vk)) & 1; }

qint64 idleMs() {
    LASTINPUTINFO l{};
    l.cbSize = sizeof l;
    GetLastInputInfo(&l);
    return qint64(DWORD(GetTickCount() - l.dwTime));
}

// ---------------------------------------------------------------------------------------------- clipboard
namespace {
struct ClipLock {
    bool ok = false;
    ClipLock() {
        for (int i = 0; i < 40 && !(ok = OpenClipboard(nullptr)); ++i) Sleep(10);  // another app may have it open
    }
    ~ClipLock() {
        if (ok) CloseClipboard();
    }
};
}  // namespace

QString clipText() {
    ClipLock l;
    QString s;
    if (!l.ok) return s;
    if (const HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto *p = static_cast<const wchar_t *>(GlobalLock(h))) {
            s = W(p, int(wcsnlen(p, GlobalSize(h) / 2)));
            GlobalUnlock(h);
        }
    } else if (const HANDLE f = GetClipboardData(CF_HDROP)) {  // copied files: their paths
        const auto d = static_cast<HDROP>(f);
        QStringList out;
        for (UINT i = 0, n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0); i < n; ++i) {
            wchar_t b[MAX_PATH * 2];
            out << W(b, int(DragQueryFileW(d, i, b, MAX_PATH * 2)));
        }
        s = out.join(QLatin1Char('\n'));
    }
    return s.replace(QLatin1String("\r\n"), QLatin1String("\n"));
}

static bool putClip(UINT fmt, const void *data, size_t n) {
    const HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, qMax<size_t>(n, 1));
    if (!g) return false;
    if (void *p = GlobalLock(g)) {
        memcpy(p, data, n);
        GlobalUnlock(g);
        if (SetClipboardData(fmt, g)) return true;
    }
    GlobalFree(g);
    return false;
}

bool setClipText(const QString &t) {
    QString s = t;
    s.replace(QLatin1String("\r\n"), QLatin1String("\n")).replace(QLatin1Char('\n'), QLatin1String("\r\n"));
    ClipLock l;
    if (!l.ok) return false;
    EmptyClipboard();
    return putClip(CF_UNICODETEXT, s.utf16(), size_t(s.size() + 1) * 2);
}

bool setClipImage(const QByteArray &dib) {
    ClipLock l;
    if (!l.ok) return false;
    EmptyClipboard();
    return putClip(CF_DIB, dib.constData(), size_t(dib.size()));
}

ClipData saveClip() {
    ClipData c;
    ClipLock l;
    if (!l.ok) return c;
    qint64 total = 0;
    for (UINT f = EnumClipboardFormats(0); f; f = EnumClipboardFormats(f)) {
        // these aren't memory blocks, or Windows makes them from another format by itself
        if (f == CF_BITMAP || f == CF_METAFILEPICT || f == CF_ENHMETAFILE || f == CF_PALETTE || f == CF_OWNERDISPLAY || f == CF_TEXT ||
            f == CF_OEMTEXT || f == CF_LOCALE || (f >= CF_PRIVATEFIRST && f <= CF_PRIVATELAST) || (f >= CF_GDIOBJFIRST && f <= CF_GDIOBJLAST))
            continue;
        const HANDLE h = GetClipboardData(f);
        if (!h) continue;
        const size_t n = GlobalSize(h);
        if (!n || (total += qint64(n)) > 256ll * 1024 * 1024) continue;
        if (const void *p = GlobalLock(h)) {
            c.formats.append({f, QByteArray(static_cast<const char *>(p), qsizetype(n))});
            GlobalUnlock(h);
        }
    }
    return c;
}

void restoreClip(const ClipData &c) {
    ClipLock l;
    if (!l.ok) return;
    EmptyClipboard();
    for (const auto &f : c.formats) putClip(f.first, f.second.constData(), size_t(f.second.size()));
}

quint32 clipSerial() { return GetClipboardSequenceNumber(); }

// ------------------------------------------------------------------------------------------------- system
template <class F>
static bool withVolume(F f) {
    Com com;
    Ptr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), reinterpret_cast<void **>(&en)))) return false;
    Ptr<IMMDevice> dev;
    if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev))) return false;
    Ptr<IAudioEndpointVolume> vol;
    if (FAILED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void **>(&vol)))) return false;
    f(vol.p);
    return true;
}

bool setVolume(double pct, bool relative) {
    return withVolume([&](IAudioEndpointVolume *v) {
        float cur = 0;
        v->GetMasterVolumeLevelScalar(&cur);
        v->SetMasterVolumeLevelScalar(float(qBound(0.0, (relative ? cur * 100 : 0) + pct, 100.0) / 100), nullptr);
    });
}

double volume() {
    float cur = 0;
    withVolume([&](IAudioEndpointVolume *v) { v->GetMasterVolumeLevelScalar(&cur); });
    return qRound(cur * 100);
}

void setMute(int mode) {
    withVolume([&](IAudioEndpointVolume *v) {
        BOOL m = FALSE;
        v->GetMute(&m);
        v->SetMute(mode == 2 ? !m : mode == 1, nullptr);
    });
}

bool muted() {
    BOOL m = FALSE;
    withVolume([&](IAudioEndpointVolume *v) { v->GetMute(&m); });
    return m;
}

bool power(const QString &w, QString *err) {
    auto fail = [&](const char *what) {
        if (err) *err = QStringLiteral("%1 failed (error %2)").arg(QString::fromLatin1(what)).arg(GetLastError());
        return false;
    };
    if (w == QLatin1String("lock")) return LockWorkStation() || fail("Locking");
    if (w == QLatin1String("monitoroff")) {
        PostMessageW(GetDesktopWindow(), WM_SYSCOMMAND, SC_MONITORPOWER, 2);
        DefWindowProcW(GetDesktopWindow(), WM_SYSCOMMAND, SC_MONITORPOWER, 2);
        return true;
    }
    HANDLE t;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &t)) {
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid);
        AdjustTokenPrivileges(t, FALSE, &tp, 0, nullptr, nullptr);
        CloseHandle(t);
    }
    if (w == QLatin1String("sleep")) return SetSuspendState(FALSE, FALSE, FALSE) || fail("Sleep");
    if (w == QLatin1String("hibernate")) return SetSuspendState(TRUE, FALSE, FALSE) || fail("Hibernate");
    const DWORD why = SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_FLAG_PLANNED;
    if (w == QLatin1String("shutdown")) return ExitWindowsEx(EWX_POWEROFF | EWX_FORCEIFHUNG, why) || fail("Shut down");
    if (w == QLatin1String("restart")) return ExitWindowsEx(EWX_REBOOT | EWX_FORCEIFHUNG, why) || fail("Restart");
    if (w == QLatin1String("signout")) return ExitWindowsEx(EWX_LOGOFF | EWX_FORCEIFHUNG, why) || fail("Sign out");
    if (err) *err = QStringLiteral("unknown power action");
    return false;
}

bool recycle(const QString &path) {
    std::wstring from = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath()).toStdWString();
    from.push_back(L'\0');
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}

int battery() {
    SYSTEM_POWER_STATUS s{};
    return GetSystemPowerStatus(&s) && s.BatteryLifePercent <= 100 && !(s.BatteryFlag & 128) ? s.BatteryLifePercent : -1;
}

bool pluggedIn() {
    SYSTEM_POWER_STATUS s{};
    return !GetSystemPowerStatus(&s) || s.ACLineStatus != 0;
}

bool sessionLocked() {
    // the lock screen has its own desktop, which other programs can't open
    const HDESK d = OpenInputDesktop(0, FALSE, GENERIC_READ);
    if (!d) return true;
    CloseDesktop(d);
    return false;
}

static const char *RUN_KEY = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";

bool startWithWindows() { return QSettings(QLatin1String(RUN_KEY), QSettings::NativeFormat).contains(QStringLiteral("Keyrondo")); }

void setStartWithWindows(bool on) {
    QSettings s(QLatin1String(RUN_KEY), QSettings::NativeFormat);
    if (on) s.setValue(QStringLiteral("Keyrondo"), QStringLiteral("\"%1\" --tray").arg(QDir::toNativeSeparators(QCoreApplication::applicationFilePath())));
    else s.remove(QStringLiteral("Keyrondo"));
}

bool stickyKeys() {
    STICKYKEYS k{};
    k.cbSize = sizeof k;
    return SystemParametersInfoW(SPI_GETSTICKYKEYS, sizeof k, &k, 0) && (k.dwFlags & SKF_STICKYKEYSON);
}

bool highContrast() {
    HIGHCONTRASTW h{};
    h.cbSize = sizeof h;
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof h, &h, 0) && (h.dwFlags & HCF_HIGHCONTRASTON);
}

bool animations() {
    BOOL on = TRUE;
    return !SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0) || on;
}

bool silent() {
    static const bool on = qEnvironmentVariableIsSet("EG_SILENT");
    return on;
}

static std::atomic<int> g_hush{0};
void hush() { ++g_hush; }

void speak(const QString &text, int rate, const std::atomic<bool> *stop) {
    if (silent()) return;
    const int hushed = g_hush;
    Com com;
    Ptr<ISpVoice> v;
    if (FAILED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice, reinterpret_cast<void **>(&v)))) return;
    v->SetRate(qBound(-10, rate, 10));
    v->Speak(L(text), SPF_ASYNC | SPF_IS_NOT_XML, nullptr);
    while (v->WaitUntilDone(50) == S_FALSE)
        if ((stop && *stop) || g_hush != hushed) {
            v->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr);
            break;
        }
}

bool shortcut(const QString &lnk, const QString &target, const QString &args, const QString &desc) {
    Com com;
    Ptr<IShellLinkW> s;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void **>(&s)))) return false;
    const QString t = QDir::toNativeSeparators(target), d = QDir::toNativeSeparators(QFileInfo(target).path()), l = QDir::toNativeSeparators(lnk);
    s->SetPath(L(t));
    s->SetArguments(L(args));
    s->SetDescription(L(desc));
    s->SetWorkingDirectory(L(d));
    Ptr<IPersistFile> f;
    if (FAILED(s->QueryInterface(IID_IPersistFile, reinterpret_cast<void **>(&f)))) return false;
    return SUCCEEDED(f->Save(L(l), TRUE));
}

bool retarget(const QString &lnk, const QString &oldExe, const QString &newTarget) {
    Com com;
    Ptr<IShellLinkW> s;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void **>(&s)))) return false;
    Ptr<IPersistFile> f;
    const QString l = QDir::toNativeSeparators(lnk);
    if (FAILED(s->QueryInterface(IID_IPersistFile, reinterpret_cast<void **>(&f))) || FAILED(f->Load(L(l), STGM_READWRITE))) return false;
    wchar_t path[MAX_PATH] = L"", args[1024] = L"";
    s->GetPath(path, MAX_PATH, nullptr, SLGP_RAWPATH);
    s->GetArguments(args, 1024);
    const QString was = QString::fromWCharArray(path);
    if (was.mid(was.lastIndexOf(QLatin1Char('\\')) + 1).compare(oldExe, Qt::CaseInsensitive) != 0 || !args[0]) return false;
    const QString t = QDir::toNativeSeparators(newTarget), d = QDir::toNativeSeparators(QFileInfo(newTarget).path());
    s->SetPath(L(t));
    s->SetWorkingDirectory(L(d));
    return SUCCEEDED(f->Save(L(l), TRUE));
}

// ---------------------------------------------------------------------------------------- UI Automation
namespace {
struct TypeName {
    const char *name;
    CONTROLTYPEID id;
};
const TypeName typeNames[] = {
    {"Button", UIA_ButtonControlTypeId}, {"CheckBox", UIA_CheckBoxControlTypeId}, {"ComboBox", UIA_ComboBoxControlTypeId},
    {"Edit", UIA_EditControlTypeId}, {"Link", UIA_HyperlinkControlTypeId}, {"Image", UIA_ImageControlTypeId},
    {"ListItem", UIA_ListItemControlTypeId}, {"Menu", UIA_MenuControlTypeId}, {"MenuItem", UIA_MenuItemControlTypeId},
    {"RadioButton", UIA_RadioButtonControlTypeId}, {"Slider", UIA_SliderControlTypeId}, {"Tab", UIA_TabItemControlTypeId},
    {"Text", UIA_TextControlTypeId}, {"TreeItem", UIA_TreeItemControlTypeId}, {"Document", UIA_DocumentControlTypeId},
    {"Pane", UIA_PaneControlTypeId}, {"Group", UIA_GroupControlTypeId}, {"Window", UIA_WindowControlTypeId},
};

bool automation(Ptr<IUIAutomation> &a) {
    return SUCCEEDED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_IUIAutomation, reinterpret_cast<void **>(&a)));
}

QString bstr(BSTR b) {
    const QString s = b ? W(b, int(SysStringLen(b))) : QString();
    if (b) SysFreeString(b);
    return s;
}

// The first element that has this type and id, and whose name matches: exactly if any does, else in part.
bool findElement(IUIAutomation *a, Hwnd root, const QString &name, const QString &type, const QString &autoId,
                 Ptr<IUIAutomationElement> &out, QString *err) {
    Ptr<IUIAutomationElement> top;
    if (FAILED(a->ElementFromHandle(H(root), &top)) || !top) {
        if (err) *err = QStringLiteral("the window doesn't answer");
        return false;
    }
    Ptr<IUIAutomationCondition> cond;
    CONTROLTYPEID id = 0;
    for (const auto &t : typeNames)
        if (type.compare(QLatin1String(t.name), Qt::CaseInsensitive) == 0) id = t.id;
    if (id) {
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_I4;
        v.lVal = id;
        a->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &cond);
    } else a->CreateTrueCondition(&cond);
    if (!cond) return false;
    Ptr<IUIAutomationElementArray> all;
    if (FAILED(top->FindAll(TreeScope_Descendants, cond.p, &all)) || !all) {
        if (err) *err = QStringLiteral("the window can't be searched");
        return false;
    }
    int n = 0;
    all->get_Length(&n);
    IUIAutomationElement *part = nullptr;
    for (int i = 0; i < n; ++i) {
        IUIAutomationElement *e = nullptr;
        if (FAILED(all->GetElement(i, &e)) || !e) continue;
        BSTR b = nullptr;
        e->get_CurrentName(&b);
        const QString en = bstr(b);
        b = nullptr;
        bool ok = true;
        if (!autoId.isEmpty()) {
            e->get_CurrentAutomationId(&b);
            ok = bstr(b) == autoId;
        }
        if (ok && (name.isEmpty() || en.compare(name, Qt::CaseInsensitive) == 0)) {
            if (part) part->Release();
            *&out = e;
            return true;
        }
        if (ok && !part && en.contains(name, Qt::CaseInsensitive)) part = e;
        else e->Release();
    }
    *&out = part;
    if (!part && err) *err = QStringLiteral("there's no such element in the window");
    return part;
}

QRect rectOf(IUIAutomationElement *e) {
    RECT r{};
    e->get_CurrentBoundingRectangle(&r);
    return QRect(QPoint(r.left, r.top), QSize(r.right - r.left, r.bottom - r.top));
}
}  // namespace

bool uiClick(Hwnd root, const QString &name, const QString &type, const QString &autoId, bool invoke, QPoint *where, QString *err) {
    Com com;
    Ptr<IUIAutomation> a;
    Ptr<IUIAutomationElement> e;
    if (!automation(a) || !findElement(a.p, root, name, type, autoId, e, err)) return false;
    if (where) *where = rectOf(e.p).center();
    if (!invoke) return true;
    Ptr<IUnknown> u;
    if (SUCCEEDED(e->GetCurrentPattern(UIA_InvokePatternId, &u)) && u) {
        Ptr<IUIAutomationInvokePattern> p;
        if (SUCCEEDED(u->QueryInterface(IID_IUIAutomationInvokePattern, reinterpret_cast<void **>(&p))) && SUCCEEDED(p->Invoke())) return true;
    }
    Ptr<IUnknown> t;
    if (SUCCEEDED(e->GetCurrentPattern(UIA_TogglePatternId, &t)) && t) {
        Ptr<IUIAutomationTogglePattern> p;
        if (SUCCEEDED(t->QueryInterface(IID_IUIAutomationTogglePattern, reinterpret_cast<void **>(&p))) && SUCCEEDED(p->Toggle())) return true;
    }
    Ptr<IUnknown> s;
    if (SUCCEEDED(e->GetCurrentPattern(UIA_SelectionItemPatternId, &s)) && s) {
        Ptr<IUIAutomationSelectionItemPattern> p;
        if (SUCCEEDED(s->QueryInterface(IID_IUIAutomationSelectionItemPattern, reinterpret_cast<void **>(&p))) && SUCCEEDED(p->Select())) return true;
    }
    if (err) *err = QStringLiteral("this element can't be pressed without the mouse");
    return false;
}

bool uiText(Hwnd root, const QString &name, const QString &type, const QString &autoId, QString *out, QString *err) {
    Com com;
    Ptr<IUIAutomation> a;
    Ptr<IUIAutomationElement> e;
    if (!automation(a) || !findElement(a.p, root, name, type, autoId, e, err)) return false;
    Ptr<IUnknown> u;
    if (SUCCEEDED(e->GetCurrentPattern(UIA_ValuePatternId, &u)) && u) {
        Ptr<IUIAutomationValuePattern> p;
        BSTR b = nullptr;
        if (SUCCEEDED(u->QueryInterface(IID_IUIAutomationValuePattern, reinterpret_cast<void **>(&p))) && SUCCEEDED(p->get_CurrentValue(&b))) {
            *out = bstr(b);
            return true;
        }
    }
    BSTR b = nullptr;
    e->get_CurrentName(&b);
    *out = bstr(b);
    return true;
}

Element uiAt(QPoint p) {
    Element el;
    Com com;
    Ptr<IUIAutomation> a;
    Ptr<IUIAutomationElement> e;
    if (!automation(a) || FAILED(a->ElementFromPoint(POINT{p.x(), p.y()}, &e)) || !e) return el;
    BSTR b = nullptr;
    e->get_CurrentName(&b);
    el.name = bstr(b);
    b = nullptr;
    e->get_CurrentAutomationId(&b);
    el.id = bstr(b);
    CONTROLTYPEID t = 0;
    e->get_CurrentControlType(&t);
    for (const auto &n : typeNames)
        if (n.id == t) el.type = QString::fromLatin1(n.name);
    el.rect = rectOf(e.p);
    return el;
}
}  // namespace Win
