#include "engine/speedtest.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QSettings>
#include <QSysInfo>
#include <QThread>
#include <cmath>

#include "engine/engine.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

static constexpr WORD NOTHING = 0xE8;  // a virtual key that is assigned to nothing

QJsonObject SpeedProfile::toJson() const {
    return {{"batch", batch}, {"breather", breather}, {"rate", rate}, {"lightBatch", lightBatch}, {"lightBreather", lightBreather}, {"lightRate", lightRate}, {"when", double(when)}, {"machine", machine}};
}

SpeedProfile SpeedProfile::fromJson(const QJsonObject &o) {
    SpeedProfile p;
    if (o.isEmpty()) return p;
    auto get = [&](const char *k, int def, int lo, int hi) { return qBound(lo, o.value(QLatin1String(k)).toInt(def), hi); };
    p.batch = get("batch", p.batch, 2, 256);
    p.breather = get("breather", p.breather, 0, 20000);
    p.rate = get("rate", 0, 0, 10000000);
    p.lightBatch = get("lightBatch", p.lightBatch, 2, 256);
    p.lightBreather = get("lightBreather", p.lightBreather, 0, 20000);
    p.lightRate = get("lightRate", 0, 0, 10000000);
    p.when = qint64(o.value(QStringLiteral("when")).toDouble());
    p.machine = o.value(QStringLiteral("machine")).toString();
    return p;
}

QString SpeedProfile::thisMachine() {
    static const QString id = [] {
        const QSettings cpu(QStringLiteral("HKEY_LOCAL_MACHINE\\HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0"), QSettings::NativeFormat);
        const QByteArray s = QSysInfo::machineUniqueId() + '|' + cpu.value(QStringLiteral("ProcessorNameString")).toString().toUtf8() + '|' + QByteArray::number(QThread::idealThreadCount()) + '|' + QSysInfo::kernelVersion().toUtf8();
        return QString::fromLatin1(QCryptographicHash::hash(s, QCryptographicHash::Sha256).toHex().left(16));  // not the ID itself
    }();
    return id;
}

int capOf(double rate) {
    const double r = rate * 0.97;
    if (r < 100) return qMax(0, int(r));
    const double step = std::pow(10, std::floor(std::log10(r)) - 1);  // two digits
    return int(std::floor(r / step) * step);
}

// For every size of portion the shortest pause at which everything still arrives in time; then the fastest of those,
// tried for longer. A PC does other things too: what fails is tried a second time before it counts as too fast.
bool SpeedTest::search(const QVector<int> &batches, const Measure &m, const std::atomic<bool> &stop, int *batch, int *breather, double *rate, const std::function<void()> &step) {
    static const int pauses[] = {100, 150, 200, 300, 400, 550, 750, 1000, 1500, 2500, 4000, 7000, 12000};
    struct Found {
        int batch, breather;
        double rate;
    };
    const auto good = [&](int b, int p, int ms, SpeedSample *s) {
        for (int attempt = 0; attempt < 2 && !stop; ++attempt) {
            *s = m(b, p, ms);
            step();
            if (stop) return false;
            if (s->clean(b)) return true;
            if (!s->close(b)) return false;
        }
        return false;
    };
    QVector<Found> found;
    for (const int b : batches) {
        double best = 0;
        for (const Found &f : std::as_const(found)) best = qMax(best, f.rate);
        for (int i = 0; i < int(std::size(pauses)); ++i) {
            const int p = pauses[i];
            if (best > 0 && b * 1e6 / p < best) break;  // can't be faster than what there is
            SpeedSample s;
            const bool ok = good(b, p, 220, &s);
            if (stop) return false;
            if (ok) {
                found.append({b, p, s.rate()});
                break;
            }
            if (s.hopeless()) ++i;
        }
        if (best > 0 && found.last().rate < best * 1.03) break;  // bigger portions don't help any more
    }
    std::sort(found.begin(), found.end(), [](const Found &a, const Found &b) { return a.rate > b.rate; });
    for (Found f : std::as_const(found))
        for (int attempt = 0; attempt < 4; ++attempt) {
            SpeedSample s;
            if (good(f.batch, f.breather, 1000, &s)) {
                *batch = f.batch;
                *breather = f.breather;
                *rate = s.rate();
                return true;
            }
            if (stop) return false;
            f.breather = f.breather * 5 / 4 + 20;
        }
    return false;
}

// ------------------------------------------------------------------------------------------------- window
namespace {
std::atomic<qint64> g_got{0};
std::atomic<bool> g_escape{false};
std::atomic<int> g_percent{0};

LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
        if (w == NOTHING) ++g_got;
        else if (w == VK_ESCAPE) g_escape = true;
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        const HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        const HBRUSH bg = CreateSolidBrush(RGB(0x1d, 0x1d, 0x20)), track = CreateSolidBrush(RGB(0x34, 0x34, 0x3a)), bar = CreateSolidBrush(RGB(0xff, 0x7a, 0x3d));
        FillRect(dc, &r, bg);
        const int dpi = int(GetDpiForWindow(h));
        auto px = [dpi](int v) { return MulDiv(v, dpi, 96); };
        RECT t{px(18), px(58), r.right - px(18), px(64)};
        FillRect(dc, &t, track);
        t.right = t.left + (t.right - t.left) * g_percent / 100;
        FillRect(dc, &t, bar);
        SetBkMode(dc, TRANSPARENT);
        // EG Tessel, as the rest of Keyrondo (the window registers it for this program); Segoe UI where it isn't there
        auto face = [dc, &px](int size, int weight, const wchar_t *name) {
            HFONT h = CreateFontW(-px(size), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, name);
            const HGDIOBJ was = SelectObject(dc, h);
            wchar_t got[LF_FACESIZE] = {};
            GetTextFaceW(dc, LF_FACESIZE, got);
            SelectObject(dc, was);
            if (lstrcmpiW(got, name) == 0) return h;
            DeleteObject(h);
            return CreateFontW(-px(size), 0, 0, 0, weight == FW_NORMAL ? FW_NORMAL : FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        };
        const HFONT f = face(14, FW_SEMIBOLD, L"EG Tessel SemiBold"), s = face(12, FW_NORMAL, L"EG Tessel");
        const HGDIOBJ old = SelectObject(dc, f);
        SetTextColor(dc, RGB(0xd8, 0xd8, 0xdc));
        RECT a{px(18), px(12), r.right - px(18), px(34)};
        DrawTextW(dc, L"Finding the fastest speed for this PC…", -1, &a, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        SelectObject(dc, s);
        SetTextColor(dc, RGB(0x8b, 0x8b, 0x93));
        RECT b{px(18), px(32), r.right - px(18), px(54)};
        DrawTextW(dc, L"Leave the keyboard and mouse alone for a moment. Esc cancels.", -1, &b, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        SelectObject(dc, old);
        DeleteObject(f);
        DeleteObject(s);
        DeleteObject(bg);
        DeleteObject(track);
        DeleteObject(bar);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_CLOSE: DestroyWindow(h); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    default: return DefWindowProcW(h, m, w, l);
    }
}
}  // namespace

SpeedTest::SpeedTest(Engine *e, QObject *parent) : QObject(parent), m_e(e) { qRegisterMetaType<SpeedProfile>(); }

SpeedTest::~SpeedTest() {
    m_stop = true;
    if (m_thread.joinable()) m_thread.join();
}

void SpeedTest::start() {
    if (m_running) return;
    if (m_thread.joinable()) m_thread.join();
    if (m_e->blocked()) return emit finished({}, QStringLiteral("%1 is running. Measure when the game is closed.").arg(m_e->blockedBy()));
    if (!m_e->runs().isEmpty()) return emit finished({}, QStringLiteral("A macro is running. Stop it first."));
    if (!m_e->hook().working()) return emit finished({}, QStringLiteral("The keyboard hook isn't in, so this can't be measured now."));
    m_stop = false;
    m_running = true;
    m_thread = std::thread([this] { work(); });
}

void SpeedTest::work() {
    g_got = 0;
    g_escape = false;
    g_percent = 0;
    std::atomic<HWND> window{nullptr};
    std::atomic<bool> ready{false};
    // a thread of its own, as a program that does nothing but take input
    std::thread ui([&] {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        WNDCLASSW wc{};
        wc.lpfnWndProc = proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_WAIT);
        wc.lpszClassName = L"KeyrondoSpeedTest";
        RegisterClassW(&wc);
        POINT p{};
        GetCursorPos(&p);
        MONITORINFO mi{};
        mi.cbSize = sizeof mi;
        GetMonitorInfoW(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), &mi);
        const int dpi = int(GetDpiForSystem()), w = MulDiv(430, dpi, 96), h = MulDiv(84, dpi, 96);
        const HWND x = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, wc.lpszClassName, L"Keyrondo: finding the fastest speed", WS_POPUP | WS_BORDER, (mi.rcWork.left + mi.rcWork.right - w) / 2, mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top) / 3, w, h, nullptr, nullptr, wc.hInstance, nullptr);
        window = x;
        ShowWindow(x, SW_SHOW);
        const HWND was = GetForegroundWindow();
        const DWORD front = GetWindowThreadProcessId(was, nullptr), me = GetCurrentThreadId();
        if (front && front != me) AttachThreadInput(me, front, TRUE);
        SetForegroundWindow(x);
        SetFocus(x);
        if (front && front != me) AttachThreadInput(me, front, FALSE);
        ready = true;
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == WM_CLOSE && GetForegroundWindow() == x && IsWindow(was)) SetForegroundWindow(was);
            DispatchMessageW(&msg);
        }
    });
    while (!ready) Sleep(5);
    m_e->hook().setRawRest(true);  // else the hook, which is to be measured, isn't called for this window
    const HWND win = window;
    for (int i = 0; i < 40 && GetForegroundWindow() != win; ++i) Sleep(10);
    Sleep(150);

    QString error;
    WinOutput out;
    const bool logged = qEnvironmentVariableIsSet("EG_SPEED_LOG");
    bool behind = false, light = false;
    auto lostFront = [&] { return GetForegroundWindow() != win; };
    const SpeedTest::Measure measure = [&](int batch, int breather, int ms) {
        SpeedSample s;
        QVector<OutEv> ev;
        for (int i = 0; i < batch; ++i) ev.append({OutEv::Key, i % 2 == 0, Keys::make(Keys::Keyboard, NOTHING)});
        g_got = 0;
        const qint64 t0 = Clock::us(), end = t0 + ms * 1000ll;
        while (Clock::us() < end) {
            // never into another window: what's sent there would be somebody else's
            if (m_stop || g_escape || m_e->blocked() || lostFront()) {
                if (!m_stop && !g_escape) behind = !m_e->blocked();
                m_stop = true;
                break;
            }
            out.send(ev.constData(), batch);
            s.sent += batch;
            Clock::waitUntil(Clock::us() + breather, nullptr);
        }
        const qint64 atEnd = g_got, t1 = Clock::us();
        s.seconds = double(t1 - t0) / 1e6;
        s.late = qMax<qint64>(0, s.sent - atEnd);
        for (qint64 last = -1, quiet = 0; g_got < s.sent && quiet < 10;) {  // until nothing more comes
            Sleep(10);
            quiet = g_got == last ? quiet + 1 : 0;
            last = g_got;
        }
        s.arrived = g_got;
        s.lost = qMax<qint64>(0, s.sent - s.arrived);
        if (logged) qInfo("%s %3d at a time, %5d us: %6.0f/s, %lld late, %lld lost", light ? "out" : "in ", batch, breather, s.rate(), s.late, s.lost);
        return s;
    };
    SpeedProfile p;
    int steps = 0;
    const auto step = [&] {
        ++steps;
        g_percent = qMin(96, steps * 100 / 34);
        InvalidateRect(win, nullptr, FALSE);
        emit progress(g_percent, QString());
    };
    bool ok = false;
    if (lostFront()) error = QStringLiteral("The measuring window didn't come to the front. Try again.");
    else {
        emit progress(1, QString());
        double r = 0, lr = 0;
        ok = search({16, 32, 64}, measure, m_stop, &p.batch, &p.breather, &r, step);
        p.rate = ok ? capOf(r) : 0;
        if (ok && m_e->light(true)) {
            light = true;
            if (search({8, 16, 32}, measure, m_stop, &p.lightBatch, &p.lightBreather, &lr, step)) p.lightRate = capOf(lr);
            m_e->light(false);
        }
        if (!light || p.lightRate <= 0) {  // the hook has to stay: then that's the cap
            p.lightBatch = p.batch;
            p.lightBreather = p.breather;
            p.lightRate = p.rate;
        }
        if (g_escape || m_stop) error = behind ? QStringLiteral("Stopped: another window came to the front.") : m_e->blocked() ? QStringLiteral("Stopped: %1 has started.").arg(m_e->blockedBy()) : QStringLiteral("Cancelled.");
        else if (!ok) error = QStringLiteral("No steady speed was found. Close programs that are busy and try again.");
    }
    m_e->hook().setRawRest(false);
    PostMessageW(win, WM_CLOSE, 0, 0);
    ui.join();
    if (!error.isEmpty()) p = SpeedProfile();
    else {
        p.when = QDateTime::currentSecsSinceEpoch();
        p.machine = SpeedProfile::thisMachine();
    }
    m_running = false;
    emit finished(p, error);
}
