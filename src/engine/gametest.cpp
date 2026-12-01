#include "engine/gametest.h"

#include <QDateTime>
#include <QFileInfo>
#include <QImage>
#include <algorithm>

#include "engine/engine.h"
#include "engine/frametap.h"
#include "engine/presenttrace.h"
#include "engine/screen.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace {
// Whether the window is in front. While Windows hands over from one to another nothing is, for a moment.
bool inFront(HWND w) {
    for (int i = 0; i < 30; ++i) {
        const HWND f = GetForegroundWindow();
        if (f) return f == w;
        Sleep(10);
    }
    return false;
}
QString notInFront() {
    const Win::Info i = Win::info(Win::active());
    const QString n = i.title.trimmed().isEmpty() ? i.exe : i.title.trimmed().left(40);
    return n.isEmpty() ? QStringLiteral("Stopped: the game isn't in front any more.") : QStringLiteral("Stopped: “%1” came to the front.").arg(n);
}

// The time between the pictures of a window, in microseconds.
QVector<int> framesOf(HWND w, int ms, const std::function<bool()> &stop) {
    QVector<int> v, unsure;
    FrameTap t;
    if (!t.open(w)) return v;
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    const QRect r = clientRect(w);
    qint64 last = 0;
    int missed = 0;
    for (const qint64 end = Clock::us() + ms * 1000ll; Clock::us() < end && !stop();) {
        qint64 when = 0;
        int count = 1;
        const int got = t.next(40, r, &when, &count);
        if (got < 0) break;
        if (!got) continue;
        missed += count - 1;
        if (!t.changed(r)) continue;
        // where the screen changed without this being told, it can't be known whether that was the game
        if (last && when > last) (missed ? unsure : v).append(int((when - last) * 1000000 / f.QuadPart));
        last = when;
        missed = 0;
    }
    return v.size() < 8 ? v + unsure : v;
}

// How long a window takes to answer, over and over. It can only answer when its program asks Windows for messages,
// and a game does that once per picture. The message itself means nothing; Windows sends it to see whether a program hangs.
QVector<int> pumpsOf(HWND w, int ms, const std::function<bool()> &stop, QVector<int> *loops = nullptr) {
    QVector<int> v;
    qint64 last = 0, waited = 0;
    const qint64 begin = Clock::us();
    for (const qint64 end = begin + ms * 1000ll; Clock::us() < end && !stop();) {
        const qint64 t = Clock::us();
        DWORD_PTR r;
        if (!SendMessageTimeoutW(w, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 500, &r)) break;
        const qint64 now = Clock::us();
        v.append(int(now - t));
        if (v.last() < 1000) Clock::waitUntil(now + 250, nullptr);
        else if (loops) {  // it had to wait for the next time the game asks: once around
            if (last) loops->append(int(now - last));
            last = now;
            waited += now - t;
        }
    }
    // a window that answers at once most of the time isn't asked once per picture: that says nothing
    if (loops && waited * 2 < Clock::us() - begin) loops->clear();
    return v;
}

// ------------------------------------------------------------------------------------------------ port
class WinGamePort : public GamePort {
public:
    WinGamePort(HWND w, Keys::Code key, Keys::Code back, Engine *e, const std::atomic<bool> &stop) : m_w(w), m_e(e), m_stop(stop), m_rect(clientRect(w)) {
        m_code[0] = key;
        m_code[1] = back;
        m_cell = qBound(2, m_rect.width() / 480, 8);
        m_shot.w = m_rect.width() / m_cell;
        m_shot.h = m_rect.height() / m_cell;
        m_shot.px.fill(0, 3 * m_shot.w * m_shot.h);
        m_region = QRect(0, 0, m_shot.w, m_shot.h);
        // an exclusive full screen can't be seen the ordinary way
        const Shot &s = shot();
        bool plain = true;
        for (int i = 3; i < s.px.size() && plain; ++i) plain = std::abs(s.px[i] - s.px[i % 3]) < 4;
        if (plain && m_tap.open(w) && !m_tap.image(m_rect).isNull()) m_useTap = true;
    }
    ~WinGamePort() override {
        for (int i = 0; i < 2; ++i)
            if (m_down[i]) key(i, false);
    }
    void key(bool back, bool down) override {
        m_down[back] = down;
        m_out.press(m_code[back], down);
    }
    qint64 now() override { return Clock::us(); }
    bool waitUntil(qint64 us) override {
        do {
            if (!fine()) return false;
            Clock::waitUntil(qMin(us, Clock::us() + 20000), nullptr);
        } while (Clock::us() < us);
        return true;
    }
    void region(const QRect &cells) override { m_region = cells & QRect(0, 0, m_shot.w, m_shot.h); }
    const Shot &shot() override {
        const QRect px(m_rect.x() + m_region.x() * m_cell, m_rect.y() + m_region.y() * m_cell, m_region.width() * m_cell, m_region.height() * m_cell);
        const QImage img = m_useTap ? m_tap.image(px) : Screen::grab(px);
        if (img.width() < px.width() || img.height() < px.height()) return m_shot;
        for (int y = 0; y < m_region.height(); ++y)
            for (int x = 0; x < m_region.width(); ++x) {
                quint32 r = 0, g = 0, b = 0;
                for (int j = 0; j < m_cell; ++j) {
                    const auto *row = reinterpret_cast<const QRgb *>(img.constScanLine(y * m_cell + j)) + x * m_cell;
                    for (int i = 0; i < m_cell; ++i) r += qRed(row[i]), g += qGreen(row[i]), b += qBlue(row[i]);
                }
                quint8 *d = m_shot.px.data() + 3 * ((m_region.y() + y) * m_shot.w + m_region.x() + x);
                const quint32 n = quint32(m_cell * m_cell);
                d[0] = quint8(r / n), d[1] = quint8(g / n), d[2] = quint8(b / n);
            }
        return m_shot;
    }
    QString why;  // it stopped

private:
    bool fine() {
        if (!why.isEmpty()) return false;
        const qint64 t = Clock::us();
        if (t < m_next) return true;
        m_next = t + 4000;
        if (m_stop) why = QStringLiteral("Cancelled.");
        else if (m_e->blocked()) why = QStringLiteral("Stopped: %1 has started.").arg(m_e->blockedBy());
        else if (!inFront(m_w)) why = notInFront();
        else if (clientRect(m_w).size() != m_rect.size()) why = QStringLiteral("Stopped: the game's window changed its size.");
        else if (m_e->hook().working()) {
            if (m_e->hook().isDown(Keys::make(Keys::Keyboard, VK_ESCAPE))) why = QStringLiteral("Cancelled.");
            else
                for (quint32 vk = 8; vk < 255 && why.isEmpty(); ++vk)
                    if (m_e->hook().isDown(Keys::make(Keys::Keyboard, vk)) || m_e->hook().isDown(Keys::make(Keys::Keyboard, vk, true))) why = QStringLiteral("Stopped: a key was pressed on the keyboard.");
        }
        return why.isEmpty();
    }
    HWND m_w;
    Engine *m_e;
    const std::atomic<bool> &m_stop;
    QRect m_rect, m_region;
    Keys::Code m_code[2];
    bool m_down[2] = {false, false};
    int m_cell = 4;
    Shot m_shot;
    WinOutput m_out;
    FrameTap m_tap;
    bool m_useTap = false;
    qint64 m_next = 0;
};
}  // namespace

// ------------------------------------------------------------------------------------------------ GameTest
GameTest::GameTest(Engine *e, QObject *parent) : QObject(parent), m_e(e) { qRegisterMetaType<GameSpeed>(); }

GameTest::~GameTest() {
    m_stop = true;
    if (m_thread.joinable()) m_thread.join();
}

bool GameTest::usableKey(Keys::Code c) {
    if (!c) return false;
    if (Keys::kind(c) == Keys::Mouse) return !Keys::isWheel(c);
    if (Keys::kind(c) != Keys::Keyboard) return false;
    const int vk = Keys::vk(c);
    return vk != VK_ESCAPE && vk != VK_LWIN && vk != VK_RWIN && vk != VK_SNAPSHOT && vk != VK_SLEEP;
}

QString GameTest::problem(Engine *e, const GameScan &s) {
    if (e->blocked()) return QStringLiteral("%1 is running: macros are off in it, so there is nothing to scan.").arg(e->blockedBy());
    const HWND w = reinterpret_cast<HWND>(s.window);
    const Win::Info i = Win::info(s.window);
    if (!w || !IsWindow(w) || i.exe.isEmpty()) return QStringLiteral("Choose a game that is running.");
    if (i.pid == GetCurrentProcessId()) return QStringLiteral("Bring the game to the front first.");
    if (e->library()->blockGames())
        for (const Game &g : e->library()->games())
            if (g.on && g.exe.compare(i.exe, Qt::CaseInsensitive) == 0) return QStringLiteral("%1 is on the list of blocked games: macros are off in it, so there is nothing to scan.").arg(g.name.isEmpty() ? g.exe : g.name);
    if (!e->runs().isEmpty()) return QStringLiteral("A macro is running. Stop it first.");
    if (s.way == QLatin1String("look") || s.way == QLatin1String("rate")) return {};
    if (!usableKey(s.key)) return QStringLiteral("Choose the key to test with: a key or a mouse button.");
    if (s.way == QLatin1String("undo") && (!usableKey(s.back) || s.back == s.key)) return QStringLiteral("Choose the key that undoes it: another one than the first.");
    if (Win::elevated(i.pid) && !Win::selfElevated()) return QStringLiteral("%1 runs as administrator, so Keyrondo can't press keys in it. Use File › Restart as administrator first.").arg(i.exe);
    return {};
}

void GameTest::start(const GameScan &s) {
    if (m_running) return;
    if (m_thread.joinable()) m_thread.join();
    m_s = s;
    if (const QString why = problem(m_e, s); !why.isEmpty()) {
        if (qEnvironmentVariableIsSet("EG_SPEED_LOG")) qInfo().noquote() << "scan ended:" << why;
        return emit finished({}, why, {});
    }
    m_known = m_e->library()->gameSpeed(Win::exeOf(m_s.window));
    m_stop = false;
    m_running = true;
    m_thread = std::thread([this] { work(); });
}

void GameTest::work() {
    const HWND w = reinterpret_cast<HWND>(m_s.window);
    const bool test = m_s.way != QLatin1String("look") && m_s.way != QLatin1String("rate");
    const Win::Info info = Win::info(m_s.window);
    GameSpeed g = m_known;
    if (g.exe.isEmpty()) {
        g.exe = info.exe;
        g.name = info.title.trimmed().left(60);
        if (g.name.isEmpty()) g.name = QFileInfo(info.exe).completeBaseName();
    }
    QString error, note;
    const auto end = [&](const QString &err) {
        m_running = false;
        if (qEnvironmentVariableIsSet("EG_SPEED_LOG")) qInfo().noquote() << "scan ended:" << (err.isEmpty() ? note : err);
        emit finished(err.isEmpty() ? g : GameSpeed(), err, note);
    };
    const auto why = [&]() -> QString {
        if (m_stop) return QStringLiteral("Cancelled.");
        if (m_e->blocked()) return QStringLiteral("Stopped: %1 has started.").arg(m_e->blockedBy());
        if (!IsWindow(w)) return QStringLiteral("Stopped: the game was closed.");
        return {};
    };
    if (GetForegroundWindow() != w) Win::activate(m_s.window);
    for (int left = m_s.seconds; left > 0; --left) {
        emit said(test ? QStringLiteral("Scanning %1 in %2 …  Hands off then. Esc cancels.").arg(g.name).arg(left) : QStringLiteral("Looking at %1 in %2 …").arg(g.name).arg(left), 1400);
        for (int i = 0; i < 50; ++i) {
            Sleep(20);
            if (m_e->hook().working() && m_e->hook().isDown(Keys::make(Keys::Keyboard, VK_ESCAPE))) m_stop = true;
            if (const QString x = why(); !x.isEmpty()) return end(x);
        }
    }
    if (!inFront(w)) return end(QStringLiteral("The game wasn't in front. Go to the game before the seconds are over."));
    emit hush();
    Sleep(350);
    emit progress(1, QStringLiteral("Looking how often the game draws, and asks for input"));
    const auto stopLook = [&] { return !why().isEmpty() || !inFront(w) || (m_e->hook().working() && m_e->hook().isDown(Keys::make(Keys::Keyboard, VK_ESCAPE))); };
    // both at once: the frame rate, and whether it is steady, needs some time
    const int ms = test ? 4000 : 8000;
    QVector<int> frames, pumps, loops;
    std::atomic<bool> lookDone{false};
    std::thread bar([&] {
        for (int i = 0; i < 100 && !lookDone; ++i) {
            Sleep(DWORD(ms / 100));
            emit progress(test ? 1 + i / 25 : 1 + i * 95 / 100, QStringLiteral("Looking how often the game draws, and asks for input"));
        }
    });
    std::thread eye([&] { frames = framesOf(w, ms, stopLook); });
    pumps = pumpsOf(w, ms, stopLook, &loops);
    eye.join();
    lookDone = true;
    bar.join();
    if (stopLook()) return end(!inFront(w) ? notInFront() : why().isEmpty() ? QStringLiteral("Cancelled.") : why());
    if (pumps.isEmpty()) return end(QStringLiteral("%1 doesn't answer Windows. Wait until it has loaded, and try again.").arg(g.name));
    const GameLook look = GameLook::from(frames, pumps);
    if (qEnvironmentVariableIsSet("EG_SPEED_LOG")) qInfo("look: %d frames, median %d us, 95 %% %d us; %d answers, median wait %d us, 95 %% %d us", int(frames.size()), look.frameMed, look.frame95, int(pumps.size()), look.pumpMed, look.pump95);
    g.when = QDateTime::currentSecsSinceEpoch();
    g.way = m_s.way;
    // ---- the frame rate
    DEVMODEW dm{};
    dm.dmSize = sizeof dm;
    MONITORINFOEXW mon{};
    mon.cbSize = sizeof mon;
    GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mon);
    const double refresh = EnumDisplaySettingsW(mon.szDevice, ENUM_CURRENT_SETTINGS, &dm) ? double(dm.dmDisplayFrequency) : 0;
    const FrameRate screen = FrameRate::of(frames, QStringLiteral("screen")), loop = FrameRate::of(loops, QStringLiteral("loop"));
    const FrameRate rate = FrameRate::best(screen, loop, refresh);
    if (qEnvironmentVariableIsSet("EG_SPEED_LOG")) qInfo().noquote() << "screen:" << screen.text() << screen.usual << screen.steady << "| loop:" << loop.text() << loop.usual << loop.steady << "| refresh" << refresh << "->" << rate.text() << rate.from;
    if (rate.fps > 0) {
        g.fps = rate.fps;
        g.fpsLow = rate.low;
        g.fpsHigh = rate.high;
        g.steady = rate.steady;
        g.fpsWhen = g.when;
    }
    if (m_s.way == QLatin1String("rate")) {
        if (rate.fps <= 0) return end(QStringLiteral("%1 shows nothing new and answers at once, so its frame rate can't be told. Look while the game is playing, not in a menu that stands still.").arg(g.name));
        g.way = m_known.way;
        g.when = m_known.when;
        note = rate.text();
        emit progress(100, {});
        return end({});
    }
    g.frame = look.frame95;
    if (!test) {
        const int us = look.estimate();
        if (!us && rate.fps <= 0) return end(QStringLiteral("%1 shows nothing new and answers at once, so looking doesn't tell its speed. Look while the game is playing, or test with a key.").arg(g.name));
        if (us) {
            g.hold = g.gap = us;
            g.how = QStringLiteral("look");
        }
        note = rate.fps > 0 ? rate.text() : QStringLiteral("it takes input every %1 ms").arg(look.usual() / 1000.0, 0, 'f', 1);
        emit progress(100, {});
        return end({});
    }
    WinGamePort port(w, m_s.key, m_s.back, m_e, m_stop);
    // the hotkey that started this may still be down
    for (int i = 0; i < 100 && m_e->hook().working(); ++i) {
        bool any = false;
        for (quint32 vk = 8; vk < 255; ++vk) any |= m_e->hook().isDown(Keys::make(Keys::Keyboard, vk)) || m_e->hook().isDown(Keys::make(Keys::Keyboard, vk, true));
        if (!any) break;
        Sleep(20);
    }
    GameProbe probe(port, m_s.way == QLatin1String("undo"), look, [this](int p, const QString &s) { emit progress(p, s); });
    GameFound f;
    error = probe.run(&f);
    if (qEnvironmentVariableIsSet("EG_SPEED_LOG")) qInfo().noquote() << probe.log;
    if (!error.isEmpty()) return end(!port.why.isEmpty() ? port.why : error);
    g.hold = f.hold;
    g.gap = f.gap;
    g.lag = f.lag;
    g.how = QStringLiteral("test");
    g.key = Keys::name(m_s.key);
    g.back = m_s.way == QLatin1String("undo") ? Keys::name(m_s.back) : QString();
    note = f.perFrame ? QStringLiteral("it looks at the keys once per picture, so with fewer pictures a second it takes less") : QStringLiteral("it takes every press, however short");
    if (!f.perFrame && f.hold + f.gap > 12000) note = QStringLiteral("more than that gets lost");
    if (f.limit && f.hold + f.gap <= f.limit) note = QStringLiteral("more couldn't be tested with this key");
    if (rate.fps > 0) note = rate.text() + QStringLiteral("; ") + note;
    end({});
}
