#include "engine/assistant.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QJsonArray>
#include <cmath>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

#include "core/model.h"
#include "engine/compat.h"
#include "engine/frametap.h"
#include "engine/output.h"
#include "engine/padreader.h"
#include "engine/screen.h"

using namespace Assist;

enum { HotOnOff = 0xA551, HotGlide = 0xA552 };

// Monitors in physical pixels, with how large Windows draws on each.
static void monitors(QVector<QRect> *rects, QVector<double> *scales, int *primary) {
    struct Out {
        QVector<QRect> *r;
        QVector<double> *s;
        int *p;
    } o{rects, scales, primary};
    using Dpi = HRESULT(WINAPI *)(HMONITOR, int, UINT *, UINT *);
    static const Dpi dpi = [] {
        const HMODULE m = LoadLibraryW(L"shcore.dll");
        return m ? reinterpret_cast<Dpi>(reinterpret_cast<void *>(GetProcAddress(m, "GetDpiForMonitor"))) : nullptr;
    }();
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM l) -> BOOL {
        auto *o = reinterpret_cast<Out *>(l);
        MONITORINFO i{};
        i.cbSize = sizeof i;
        if (!GetMonitorInfoW(m, &i)) return TRUE;
        UINT x = 96, y = 96;
        if (dpi) dpi(m, 0, &x, &y);
        if (i.dwFlags & MONITORINFOF_PRIMARY) *o->p = int(o->r->size());
        o->r->append(QRect(i.rcMonitor.left, i.rcMonitor.top, i.rcMonitor.right - i.rcMonitor.left, i.rcMonitor.bottom - i.rcMonitor.top));
        o->s->append(x / 96.0);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&o));
}

Assistant::Assistant(Library *lib, Hook *hook, PadReader *pads, QObject *parent) : QObject(parent), m_lib(lib), m_hook(hook), m_pads(pads) {
    m_tick.setInterval(50);
    connect(&m_tick, &QTimer::timeout, this, [this] {
        keepIn();
        dwell();
        watchReads();
    });
    m_pause.setSingleShot(true);
    connect(&m_pause, &QTimer::timeout, this, [this] { pauseFor(0); });
    m_minute.setInterval(60000);
    connect(&m_minute, &QTimer::timeout, this, &Assistant::strain);
    m_pads->onFull = [this](int id, int, const Pads::State &s, qint64 us) {
        QMutexLocker l(&m_padLock);
        if (m_mapper) m_mapper->state(id, s, us);
    };
    m_set = Settings::fromJson(m_lib->setting(QStringLiteral("assist")).toJsonObject());
    m_saved = m_set.toJson();
}

Assistant::~Assistant() { stop(); }

void Assistant::stop() {
    if (m_pads) m_pads->onFull = nullptr;
    padStart(false);
    crossStart(false, {}, {}, 0, 0, 0);
    if (m_hooks) {
        QCoreApplication::instance()->removeNativeEventFilter(this);
        UnregisterHotKey(nullptr, HotOnOff);
        UnregisterHotKey(nullptr, HotGlide);
    }
    restoreSpeed();
    if (m_clipped) ClipCursor(nullptr);
    m_clipped = false;
    if (m_live) m_hook->setAssist(nullptr);
    m_live.reset();
    m_tick.stop();
    m_minute.stop();
    m_started = false;
}

void Assistant::start(bool hooks) {
    m_hooks = hooks;
    m_started = true;
    if (hooks) {
        // after a crash: the pointer speed it had before
        const QJsonObject was = m_lib->setting(QStringLiteral("assistSpeedWas")).toJsonObject();
        if (!was.isEmpty()) {
            int epp[3] = {was.value("a").toInt(), was.value("b").toInt(), was.value("c").toInt()};
            SystemParametersInfoW(SPI_SETMOUSESPEED, 0, reinterpret_cast<PVOID>(intptr_t(was.value("speed").toInt(10))), 0);
            SystemParametersInfoW(SPI_SETMOUSE, 0, epp, 0);
            m_lib->setSetting(QStringLiteral("assistSpeedWas"), QVariant());
        }
        QCoreApplication::instance()->installNativeEventFilter(this);
        m_tick.start();
        m_minute.start();
    }
    apply();
}

void Assistant::reload() {
    const QJsonObject o = m_lib->setting(QStringLiteral("assist")).toJsonObject();
    if (o == m_saved) return;
    m_set = Settings::fromJson(o);
    m_saved = m_set.toJson();
    apply();
}

void Assistant::setSettings(const Settings &s) {
    m_set = s;
    m_saved = m_set.toJson();
    m_lib->setSetting(QStringLiteral("assist"), m_saved);
    apply();
}

void Assistant::setOn(bool on) {
    if (m_set.on == on) return;
    Settings s = m_set;
    s.on = on;
    setSettings(s);
}

void Assistant::setBlocked(bool b) {
    if (m_blocked == b) return;
    m_blocked = b;
    apply();
}

void Assistant::setPaused(bool p) {
    if (m_paused == p) return;
    m_paused = p;
    apply();
}

void Assistant::pauseFor(int seconds) {
    m_pauseEnds = seconds > 0 ? QDateTime::currentMSecsSinceEpoch() + seconds * 1000ll : 0;
    if (seconds > 0) m_pause.start(seconds * 1000);
    else m_pause.stop();
    apply();
}

int Assistant::pausedFor() const {
    const qint64 left = m_pauseEnds - QDateTime::currentMSecsSinceEpoch();
    return m_pauseEnds && left > 0 ? int((left + 999) / 1000) : 0;
}

QString Assistant::readsText(Reads r) {
    switch (r) {
    case Reads::Pointer: return QStringLiteral("the pointer, probably: it keeps it in the middle of its window, so Windows' speed and acceleration count");
    case Reads::DirectInput: return QStringLiteral("DirectInput, which reads raw input itself: it gets the mouse's own numbers already");
    default: return QStringLiteral("not known yet: move the mouse in the game for a moment");
    }
}

// How the program in front reads the mouse: DirectInput can be seen in what it has loaded; a game that reads the pointer keeps
// putting it back in the middle of its window and hides it. Raw input can't be seen from outside. Nothing goes into the game.
void Assistant::watchReads() {
    if (!m_hooks || m_blocked || m_exe.isEmpty()) return;
    const HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (!pid || pid == GetCurrentProcessId()) return;   // Keyrondo's own window: the program before it stays the one meant
    const QString key = m_exe.toLower();
    if (key != m_readsOf) {
        m_readsOf = key;
        m_centred = m_looked = 0;
        if (!m_reads.contains(key) && !(isBlocked && isBlocked(m_exe))) {
            const QStringList mods = Compat::modules(pid);
            if (mods.contains(QStringLiteral("dinput8.dll")) || mods.contains(QStringLiteral("dinput.dll"))) m_reads.insert(key, Reads::DirectInput);
        }
    }
    if (m_reads.value(key) == Reads::DirectInput || (isBlocked && isBlocked(m_exe))) return;
    const QRect r = clientRect(fg);
    if (r.width() < 200) return;
    CURSORINFO ci{};
    ci.cbSize = sizeof ci;
    if (!GetCursorInfo(&ci)) return;
    const bool hidden = !(ci.flags & CURSOR_SHOWING);
    const QPoint c = r.center(), at(ci.ptScreenPos.x, ci.ptScreenPos.y);
    if (!hidden) {
        m_centred = qMax(0, m_centred - 1);
        return;
    }
    ++m_looked;
    if ((at - c).manhattanLength() <= 4) ++m_centred;
    if (m_looked >= 40) {
        if (m_centred * 10 >= m_looked * 7 && m_reads.value(key) != Reads::Pointer) {
            m_reads.insert(key, Reads::Pointer);
            emit changed();
        }
        m_looked = m_centred = 0;
    }
}

void Assistant::front(const QString &exe, const QString &title) {
    // looking at Keyrondo itself leaves things as they are
    if (exe.compare(QFileInfo(QCoreApplication::applicationFilePath()).fileName(), Qt::CaseInsensitive) == 0) return;
    const bool changed = exe != m_exe || title != m_title;
    m_exe = exe;
    m_title = title;
    if (m_live && m_live->stuck && m_hooks && !(macrosRun && macrosRun())) m_hook->releaseStuck();
    if (changed) apply();
}

void Assistant::panic() {
    m_hook->setAssist(nullptr);
    m_hook->setLocked(0);
    QMetaObject::invokeMethod(this, [this] { setOn(false); }, Qt::QueuedConnection);
}

void Assistant::lockFor(int seconds) {
    m_hook->setLocked(Clock::us() + seconds * 1000000ll);
    m_notes->put({Clock::us(), Why::Locked, 0, 0, seconds});
}

QString Assistant::profileName() const { return m_profile < m_set.profiles.size() ? m_set.profiles[m_profile].name : QString(); }

QString Assistant::state() const {
    if (!m_set.on) return QStringLiteral("Off");
    if (m_blocked) return QStringLiteral("Off while a blocked game runs");
    if (m_paused) return QStringLiteral("Resting while you try it out");
    if (const int s = pausedFor()) return QStringLiteral("Paused for %1:%2 more").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
    const Assist::Profile &p = m_set.profiles.value(m_profile);
    if (!m_live && !m_padOn) return QStringLiteral("On; %1 has nothing on").arg(p.name);
    return QStringLiteral("On: %1 (%2)").arg(p.name, onText(p.f, 3));
}

void Assistant::apply() {
    const bool can = m_set.on && !m_blocked && !m_paused && !pausedFor() && m_started;
    m_profile = qBound(0, m_set.pick(m_exe, m_title), int(m_set.profiles.size()) - 1);
    const Assist::Profile *p = can && !m_set.profiles.isEmpty() ? &m_set.profiles[m_profile] : nullptr;
    if (!p || !p->any()) {
        if (m_live) m_hook->setAssist(nullptr);
        m_live.reset();
        {
            QMutexLocker l(&m_padLock);
            m_mapper.reset();
        }
        padStart(false);
        crossStart(false, {}, {}, 0, 0, 0);
        pointerSpeed(nullptr);
        m_keepIn = m_dwell = m_strain = false;
        m_problems.clear();
        hotkeys(nullptr);
        emit changed();
        return;
    }
    compile(*p);
    emit changed();
}

void Assistant::compile(const Assist::Profile &p) {
    auto live = std::make_shared<AssistLive>();
    QStringList bad;
    const auto noted = [n = m_notes](const Note &x) { n->put(x); };
    live->keys = KeyFilter::make(p.f, &bad);
    if (live->keys->empty() && !feature(p.f, "letthrough").on()) live->keys.reset();
    const bool raw = feature(p.f, "rawfix").on();
    live->pointer = PointerFilter::make(p.f, raw);
    if (live->pointer->empty()) live->pointer.reset();
    live->raw = raw && live->pointer;
    Hook *h = m_hook;
    if (live->pointer) {
        live->pointer->held = [h](Code c) { return h->isDown(c); };
        live->pointer->target = [t = m_target] { return t->load(); };
        live->pointer->noted = noted;
    }
    if (live->keys) {
        live->keys->noted = noted;
        live->keys->keyAt = [](quint32 scan) -> Code {
            const UINT vk = MapVirtualKeyW((scan & 0xff) | (scan & 0x100 ? 0xE000 : 0), MAPVK_VSC_TO_VK_EX);
            return vk ? Keys::fromHook(vk, scan & 0x100) : 0;
        };
        if (AssistLive *l = live.get()) live->keys->pointerSpeed = [l] { return l->pointer ? l->pointer->speed() : 0.0; };
    }
    live->wheel = WheelFilter::make(p.f);
    if (live->wheel) {
        live->wheel->held = [h](Code c) { return h->isDown(c); };
        live->wheel->noted = noted;
    }
    live->edges = Edges::make(p.f);
    if (live->edges) {
        QVector<QRect> r;
        QVector<double> s;
        int primary = 0;
        monitors(&r, &s, &primary);
        live->edges->setScreens(r, s, primary);
        live->edges->noted = noted;
    }
    live->notes = m_notes;
    live->target = m_target;
    live->strain = feature(p.f, "strain").on();
    live->stuck = feature(p.f, "stuck").on();
    // the controller
    QStringList padBad;
    std::unique_ptr<PadMapper> mapper = PadMapper::make(p.f, &padBad);
    bad += padBad;
    {
        QMutexLocker l(&m_padLock);
        if (m_mapper) {  // what the last one holds is let go
            const PadMapper::Out o = m_mapper->flush(Clock::us());
            if (m_hooks) {
                WinOutput out;
                for (const Ev &e : o.keys) out.press(e.c, e.down);
            }
        }
        m_mapper = std::move(mapper);
        if (m_mapper) m_mapper->noted = noted;
    }
    padStart(m_mapper != nullptr && m_hooks);
    const bool any = live->keys || live->pointer || live->wheel || live->edges || live->strain || live->stuck;
    m_live = any ? live : nullptr;
    m_hook->setAssist(m_live);
    // the slowdown over targets: only in games that were confirmed as played alone or with friends, never in a blocked one
    const Feature t = feature(p.f, "target");
    bool single = false;
    for (const QString &s : std::as_const(m_set.single)) single |= s.compare(m_exe, Qt::CaseInsensitive) == 0;
    const bool cross = t.on() && t.check("single", false) && single && !(isBlocked && isBlocked(m_exe)) && m_hooks;
    if (t.on() && !cross) bad << QStringLiteral("the slowdown over targets waits for this game to be confirmed as played alone or with friends");
    crossStart(cross, QColor(t.text("normal", QStringLiteral("#FFFFFF"))), QColor(t.text("over", QStringLiteral("#FF0000"))), int(t.num("tol", 40)), int(t.num("size", 12)),
               int(t.num("fade", 60)));
    pointerSpeed(&p);
    m_keepIn = feature(p.f, "keepin").on();
    const Feature d = feature(p.f, "dwell");
    m_dwell = d.on();
    m_dwellMs = int(d.num("ms", 800));
    m_dwellPx = int(d.num("px", 6));
    m_dwellKind = d.text("kind");
    m_strain = live->strain;
    m_strainEvery = int(feature(p.f, "strain").num("minutes", 50));
    bad.removeDuplicates();
    m_problems = bad;
    hotkeys(&p);
}

// ---------------------------------------------------------------------------------------------------- hotkeys
void Assistant::hotkeys(const Assist::Profile *p) {
    if (!m_hooks) return;
    const auto reg = [](int id, const QString &combo) {
        UnregisterHotKey(nullptr, id);
        const Keys::Combo c = Keys::Combo::parse(combo);
        if (!c.valid() || Keys::kind(c.code) != Keys::Keyboard) return 0;
        UINT mods = MOD_NOREPEAT;
        if (c.mods & Keys::Ctrl) mods |= MOD_CONTROL;
        if (c.mods & Keys::Shift) mods |= MOD_SHIFT;
        if (c.mods & Keys::Alt) mods |= MOD_ALT;
        if (c.mods & Keys::Win) mods |= MOD_WIN;
        return RegisterHotKey(nullptr, id, mods, Keys::vk(c.code)) ? id : 0;
    };
    m_onKey = reg(HotOnOff, m_set.key);
    const Feature g = p ? feature(p->f, "glide") : Feature{};
    if (p && g.on()) m_glideKey = reg(HotGlide, g.text("key"));
    else {
        UnregisterHotKey(nullptr, HotGlide);
        m_glideKey = 0;
    }
}

bool Assistant::nativeEventFilter(const QByteArray &, void *message, qintptr *) {
    const MSG *m = static_cast<const MSG *>(message);
    if (m->message != WM_HOTKEY || m->hwnd) return false;
    if (m->wParam == HotOnOff) {
        setOn(!m_set.on);
        return true;
    }
    if (m->wParam == HotGlide) {
        emit glide();
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------------------------------- pointer speed
void Assistant::pointerSpeed(const Assist::Profile *p) {
    const Feature f = p ? feature(p->f, "speed") : Feature{};
    const bool oneone = p && feature(p->f, "oneone").on();
    if (!p || !(f.on() || oneone) || !m_hooks) return restoreSpeed();
    if (!m_speedSet) {
        SystemParametersInfoW(SPI_GETMOUSESPEED, 0, &m_speedWas, 0);
        SystemParametersInfoW(SPI_GETMOUSE, 0, m_eppWas, 0);
        m_lib->setSetting(QStringLiteral("assistSpeedWas"), QJsonObject{{"speed", m_speedWas}, {"a", m_eppWas[0]}, {"b", m_eppWas[1]}, {"c", m_eppWas[2]}});
        m_speedSet = true;
    }
    // raw input for old games: 6 of 11 (10 of 20) without precision is one count, one pixel
    SystemParametersInfoW(SPI_SETMOUSESPEED, 0, reinterpret_cast<PVOID>(intptr_t(oneone ? 10 : qBound(1, int(f.num("speed", 10)), 20))), 0);
    const QString epp = oneone ? QStringLiteral("off") : f.text("epp");
    int a[3] = {m_eppWas[0], m_eppWas[1], m_eppWas[2]};
    if (epp == QLatin1String("on")) {
        a[2] = 1;
        if (!a[0] && !a[1]) a[0] = 6, a[1] = 10;
    } else if (epp == QLatin1String("off")) a[2] = 0;
    SystemParametersInfoW(SPI_SETMOUSE, 0, a, 0);
}

void Assistant::restoreSpeed() {
    if (!m_speedSet) return;
    SystemParametersInfoW(SPI_SETMOUSESPEED, 0, reinterpret_cast<PVOID>(intptr_t(m_speedWas)), 0);
    SystemParametersInfoW(SPI_SETMOUSE, 0, m_eppWas, 0);
    m_speedSet = false;
    m_lib->setSetting(QStringLiteral("assistSpeedWas"), QVariant());
}

// ---------------------------------------------------------------------------------------------------- the pointer stays in
void Assistant::keepIn() {
    const HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    const bool want = m_keepIn && m_live && fg && !IsIconic(fg) && pid != GetCurrentProcessId();
    if (want) {
        const QRect r = clientRect(fg);
        if (!r.isEmpty()) {
            const RECT c{r.left(), r.top(), r.right() + 1, r.bottom() + 1};
            ClipCursor(&c);
            m_clipped = true;
            return;
        }
    }
    if (m_clipped) ClipCursor(nullptr);
    m_clipped = false;
}

// ---------------------------------------------------------------------------------------------------- dwell click
void Assistant::dwell() {
    if (!m_dwell || !m_live) return;
    QUERY_USER_NOTIFICATION_STATE st = QUNS_ACCEPTS_NOTIFICATIONS;
    SHQueryUserNotificationState(&st);
    const HWND fg = GetForegroundWindow();
    bool full = st == QUNS_RUNNING_D3D_FULL_SCREEN || st == QUNS_BUSY || st == QUNS_PRESENTATION_MODE;
    if (fg && !full) {  // a window as large as its monitor: a game, most likely
        RECT w{};
        MONITORINFO mi{};
        mi.cbSize = sizeof mi;
        if (GetWindowRect(fg, &w) && GetMonitorInfoW(MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST), &mi))
            full = w.left <= mi.rcMonitor.left && w.top <= mi.rcMonitor.top && w.right >= mi.rcMonitor.right && w.bottom >= mi.rcMonitor.bottom &&
                   !(GetWindowLongW(fg, GWL_STYLE) & WS_CAPTION);
    }
    POINT pt;
    GetCursorPos(&pt);
    const QPoint p(pt.x, pt.y);
    const qint64 now = Clock::us();
    const bool buttons = (GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000;
    if (full || buttons || (p - m_dwellAt).manhattanLength() > m_dwellPx) {
        if ((p - m_dwellAt).manhattanLength() > m_dwellPx * 2 || full || buttons) m_dwellDone = full || buttons;
        m_dwellAt = p;
        m_dwellSince = now;
        if (!full && !buttons) m_dwellDone = false;
        return;
    }
    if (m_dwellDone || now - m_dwellSince < m_dwellMs * 1000ll) return;
    m_dwellDone = true;
    WinOutput out;
    const Code l = Keys::mouse(Keys::LButton), r = Keys::mouse(Keys::RButton);
    const Code b = m_dwellKind == QLatin1String("right") ? r : l;
    for (int i = 0; i < (m_dwellKind == QLatin1String("double") ? 2 : 1); ++i) {
        out.button(b, true);
        out.button(b, false);
    }
    m_notes->put({Clock::us(), Why::Dwell, b, 0, 0});
}

// ---------------------------------------------------------------------------------------------------- strain
void Assistant::strain() {
    if (!m_strain) {
        m_strainMinutes = 0;
        return;
    }
    const int total = m_hook->pressedLeft + m_hook->pressedRight + m_hook->clicked;
    if (total > m_strainSeen + 20) {
        ++m_strainMinutes;
        m_strainIdle = 0;
    } else if (++m_strainIdle >= 5) m_strainMinutes = 0;  // a break: counting starts afresh
    m_strainSeen = total;
    if (m_strainMinutes >= m_strainEvery) {
        emit breakDue(m_strainMinutes);
        m_strainMinutes = 0;
    }
}

// ---------------------------------------------------------------------------------------------------- the controller
void Assistant::padStart(bool on) {
    if (on == m_padOn) return;
    if (on) {
        m_pads->acquire(true);
        m_padQuit = false;
        m_padOn = true;
        m_padThread = std::thread([this] { padLoop(); });
        return;
    }
    m_padQuit = true;
    if (m_padThread.joinable()) m_padThread.join();
    m_padOn = false;
    m_pads->release(true);
}

void Assistant::padLoop() {
    WinOutput out;
    double fx = 0, fy = 0, fw = 0, fh = 0;
    qint64 next = Clock::us();
    int n = 0;
    while (!m_padQuit) {
        next += 4000;
        Clock::waitUntil(next, nullptr, false);
        const qint64 now = Clock::us();
        if (now - next > 100000) next = now;
        QVector<int> ids;
        if (++n % 50 == 0)
            for (const PadInfo &i : m_pads->pads()) ids << i.id;
        PadMapper::Out o;
        {
            QMutexLocker l(&m_padLock);
            if (!m_mapper) continue;
            if (n % 50 == 0) m_mapper->keep(ids);
            o = m_mapper->tick(now);
        }
        for (const Ev &e : o.keys) out.press(e.c, e.down);
        fx += o.dx, fy += o.dy, fw += o.wheel, fh += o.hwheel;
        const int ix = int(std::trunc(fx)), iy = int(std::trunc(fy)), iw = int(std::trunc(fw)), ih = int(std::trunc(fh));
        fx -= ix, fy -= iy, fw -= iw, fh -= ih;
        if (ix || iy) out.moveBy(ix, iy);
        if (iw || ih) out.wheel(ih, iw);
    }
    QMutexLocker l(&m_padLock);
    if (m_mapper)
        for (const Ev &e : m_mapper->flush(Clock::us()).keys) out.press(e.c, e.down);
}

// ---------------------------------------------------------------------------------------------------- the crosshair
void Assistant::crossStart(bool on, const QColor &normal, const QColor &over, int tol, int size, int fadeMs) {
    if (m_crossThread.joinable()) {
        m_crossQuit = true;
        m_crossThread.join();
    }
    m_target->store(0);
    if (!on) return;
    m_crossQuit = false;
    m_crossThread = std::thread([this, normal, over, tol, size, fadeMs] { crossLoop(normal, over, tol, size, fadeMs); });
}

// Looks at the few pixels in the middle of the game's window, and nothing else: whether the crosshair has the colour it has
// over an enemy.
void Assistant::crossLoop(QColor normal, QColor over, int tol, int size, int fadeMs) {
    std::unique_ptr<FrameTap> tap;
    HWND opened = nullptr;
    double t = 0;
    qint64 last = Clock::us();
    QImage img;
    while (!m_crossQuit) {
        const HWND fg = GetForegroundWindow();
        const QRect cr = clientRect(fg);
        if (cr.isEmpty()) {
            Sleep(100);
            continue;
        }
        const QRect box(cr.center() - QPoint(size / 2, size / 2), QSize(size, size));
        if (!tap || opened != fg) {
            tap = std::make_unique<FrameTap>();
            if (!tap->open(fg)) tap.reset();
            opened = fg;
        }
        if (tap) {
            qint64 w = 0;
            int c = 0;
            const int r = tap->next(20, box, &w, &c);
            if (r < 0) {
                tap.reset();
                Sleep(50);
                continue;
            }
            const QImage b = tap->box(box);
            if (!b.isNull()) img = b;
        } else {
            img = Screen::grab(box);
            Sleep(16);
        }
        int hit = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x) {
                const QRgb p = img.pixel(x, y);
                if (Screen::closeTo(p, over.rgb(), tol) && !Screen::closeTo(p, normal.rgb(), tol)) ++hit;
            }
        const qint64 now = Clock::us();
        const double goal = hit >= 2 ? 1 : 0, step = fadeMs > 0 ? (now - last) / (fadeMs * 1000.0) : 1;
        last = now;
        t += qBound(-step, goal - t, step);
        m_target->store(t);
    }
    m_target->store(0);
}

bool Assistant::precisionOn() {
    int a[3] = {};
    SystemParametersInfoW(SPI_GETMOUSE, 0, a, 0);
    return a[2] != 0;
}
