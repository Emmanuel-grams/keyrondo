#include "engine/framewatch.h"

#include <algorithm>
#include <cmath>

#include "engine/frametap.h"
#include "engine/presenttrace.h"

// ------------------------------------------------------------------------------------------------ counter
FrameCounter::FrameCounter() {
    for (int i = 0; i < Keep; ++i) {
        m_at[i] = 0;
        m_events[i] = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    }
}

FrameCounter::~FrameCounter() {
    for (void *e : m_events) CloseHandle(e);
}

void FrameCounter::tick(qint64 us) {
    const qint64 n = m_count.load(std::memory_order_relaxed) + 1;
    m_at[quint64(n) % Keep].store(us, std::memory_order_release);
    double lately[15];
    int k = 0;
    for (qint64 i = n; i > qMax<qint64>(1, n - 15); --i) {
        const qint64 d = at(i) - at(i - 1);
        if (d > 0 && d < 500000) lately[k++] = double(d);
    }
    if (k >= 3) {
        std::nth_element(lately, lately + k / 2, lately + k);
        m_period = lately[k / 2];
    }
    ResetEvent(m_events[quint64(n + Keep / 2) % Keep]);
    m_count.store(n, std::memory_order_release);
    SetEvent(m_events[quint64(n) % Keep]);
}

bool FrameCounter::wait(qint64 n, const Clock::Signal *stop, qint64 until) {
    for (;;) {
        const qint64 c = count();
        if (c >= n) return true;
        if (stop && stop->isSet()) return false;
        const qint64 left = until - Clock::us();
        if (left <= 0) return false;
        // the next one, whichever it is
        HANDLE hs[2] = {m_events[quint64(c + 1) % Keep], stop ? stop->handle() : nullptr};
        WaitForMultipleObjects(stop ? 2 : 1, hs, FALSE, DWORD(qBound(qint64(1), left / 1000 + 1, qint64(1000))));
    }
}

// ------------------------------------------------------------------------------------------------ loop
// While the game is still taking messages it answers at once. Then it calculates and draws, and the question waits until it
// comes round again: that's the next picture. But what it does with a single message can take time too, so an answer that had
// to wait, long before the next picture is due, may be just that. It only counts when such answers come evenly, again and
// again: then the game has become that much faster, and what was left out is made up for.
void LoopTicks::remember(double us) {
    if (us >= 500000) return;
    m_lately.append(us);
    if (m_lately.size() > 9) m_lately.removeFirst();
    QVector<double> v = m_lately;
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    m_period = v[v.size() / 2];
}

int LoopTicks::answer(qint64 asked, qint64 now) {
    const double waited = double(now - asked);
    if (!m_last) m_last = m_tick = now;
    const double since = double(now - m_tick);
    m_last = now;
    if (waited < qBound(350.0, m_period * 0.18, 1200.0) || since < qMin(m_period * 0.3, 1600.0)) {
        if (waited < 350) {
            if (!m_quick++) m_quickFrom = now;
        }
        return 0;
    }
    m_quick = 0;
    m_quickFrom = 0;
    QVector<double> parts;
    qint64 from = m_tick;
    for (const qint64 c : std::as_const(m_maybe)) {
        parts.append(double(c - from));
        from = c;
    }
    parts.append(double(now - from));
    const auto [least, most] = std::minmax_element(parts.begin(), parts.end());
    const bool even = *most <= *least * 1.35;
    const auto faster = [&](int n) {
        m_lately.clear();
        for (const double p : std::as_const(parts)) remember(p);
        m_tick = now;
        m_maybe.clear();
        m_regular = m_owed = 0;
        return n;
    };
    if (since < m_period * 0.6) {
        m_maybe.append(now);
        if (m_maybe.size() < 4) return 0;
        return even ? faster(int(m_maybe.size())) : (m_maybe.clear(), 0);  // much faster, all of a sudden
    }
    if (m_maybe.isEmpty() || !even) m_regular = m_owed = 0;
    else {
        ++m_regular;
        m_owed += int(m_maybe.size());
        if (m_regular >= 3) return faster(1 + m_owed);
    }
    remember(since);
    m_tick = now;
    m_maybe.clear();
    return 1;
}

// ------------------------------------------------------------------------------------------------ watch
FrameWatch::FrameWatch() = default;

FrameWatch::~FrameWatch() {
    m_quit = true;
    m_wake.set();
    if (m_thread.joinable()) m_thread.join();
}

void FrameWatch::acquire() {
    if (++m_users == 1) {
        m_wake.set();
        if (!m_thread.joinable()) m_thread = std::thread([this] { run(); });
    }
}

void FrameWatch::release() { --m_users; }

QString FrameWatch::source() const {
    static const char *names[] = {"", "loop", "screen", "events"};
    return live() ? QString::fromLatin1(names[m_source]) : QString();
}

void *FrameWatch::front() {
    const HWND w = GetForegroundWindow();
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    return !w || pid == GetCurrentProcessId() || w == GetDesktopWindow() || w == GetShellWindow() ? nullptr : w;
}

bool FrameWatch::go(void *w) const { return !m_quit && m_users > 0 && GetForegroundWindow() == w; }

void FrameWatch::run() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);  // it only ever waits; but what it waits for it has to see at once
    void *failed = nullptr;
    qint64 again = 0;
    while (!m_quit) {
        if (m_users <= 0) {
            setLive(false);
            m_wake.reset();
            if (m_users <= 0 && !m_quit) Clock::waitFor(m_wake, nullptr, 2000);
            continue;
        }
        void *w = front();
        if (!w || (w == failed && Clock::us() < again)) {
            setLive(false);
            m_shown = 0;
            Sleep(30);
            continue;
        }
        m_shown = quint64(reinterpret_cast<quintptr>(w));
        double period = 0;
        bool found = false;
        if (probeLoop(w, &period)) {
            m_source = 1;
            watchLoop(w, period);
            found = true;
        } else if (go(w) && m_useEvents && watchEvents(w)) found = true;
        else if (go(w)) {
            m_source = 2;
            found = watchScreen(w);
        }
        setLive(false);
        failed = found ? nullptr : w;
        again = Clock::us() + 1500000;  // a menu that stands still, a program that isn't a game
    }
}

static bool ask(HWND w, qint64 *asked, qint64 *now) {
    DWORD_PTR r;
    *asked = Clock::us();
    const bool ok = SendMessageTimeoutW(w, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 100, &r);
    *now = Clock::us();
    return ok;
}

// Whether the window is asked once per picture: then questions wait most of the time.
bool FrameWatch::probeLoop(void *w, double *period) {
    QVector<double> v;
    qint64 waited = 0, last = 0;
    const qint64 begin = Clock::us();
    while (go(w) && Clock::us() - begin < 450000 && v.size() < 7) {
        qint64 a, b;
        if (!ask(HWND(w), &a, &b)) return false;
        if (b - a >= 700) {
            waited += b - a;
            if (last) v.append(double(b - last));
            last = b;
        } else Clock::waitUntil(b + 200, nullptr);
    }
    if (v.size() < 4 || waited * 2 < Clock::us() - begin) return false;
    std::sort(v.begin(), v.end());
    *period = v[v.size() / 2];
    return true;
}

void FrameWatch::watchLoop(void *w, double period) {
    LoopTicks ticks(period);
    int seen = 0;
    qint64 last = Clock::us();
    while (go(w)) {
        qint64 a, b;
        const bool ok = ask(HWND(w), &a, &b);
        if (const int n = ok ? ticks.answer(a, b) : 0; n > 0) {
            for (int i = 0; i < n; ++i) tick(b);
            last = b;
            if (++seen >= 3) setLive(true);
            Clock::waitUntil(b + qBound(qint64(80), qint64(ticks.period() / 14), qint64(250)), nullptr, false);
            continue;
        }
        if (b - last > 400000 && b - last > qint64(10 * ticks.period())) {  // it stands still
            setLive(false);
            seen = 0;
        }
        if (ticks.lost()) return;  // another way, then
        if (!ok) Sleep(5);
        else Clock::waitUntil(b + qBound(qint64(80), qint64(ticks.period() / 14), qint64(250)), nullptr, false);
    }
}

bool FrameWatch::watchScreen(void *w) {
    FrameTap t;
    if (!t.open(HWND(w))) return false;
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    const QRect r = clientRect(HWND(w));
    int seen = 0;
    const qint64 begin = Clock::us();
    qint64 last = begin;
    while (go(w)) {
        qint64 when = 0;
        int count = 1;
        const int got = t.next(30, r, &when, &count);
        if (got < 0) return seen > 0;
        const qint64 now = Clock::us();
        if (!got || !t.changed(r)) {
            if (now - last > 600000) {
                setLive(false);
                if (seen < 8 || now - last > 3000000) return false;
            }
            continue;
        }
        last = now;
        tick(when / f.QuadPart * 1000000 + when % f.QuadPart * 1000000 / f.QuadPart);
        if (++seen >= 8) setLive(true);
    }
    return seen >= 8;
}

bool FrameWatch::watchEvents(void *w) {
    DWORD pid = 0;
    GetWindowThreadProcessId(HWND(w), &pid);
    std::atomic<qint64> last{0};
    std::atomic<int> seen{0};
    m_trace = std::make_unique<PresentTrace>();
    if (!m_trace->start([&](quint32 p, qint64 us) {
            if (p != pid || us <= last) return;
            last = us;
            tick(us);
            if (++seen >= 4) setLive(true);
        }, nullptr)) {
        m_trace.reset();
        m_useEvents = false;  // not allowed: not asked again and again
        return false;
    }
    m_source = 3;
    const qint64 begin = Clock::us();
    while (go(w)) {
        Sleep(15);
        const qint64 now = Clock::us(), l = last;
        if ((!l && now - begin > 700000) || (l && now - l > 3000000)) break;
        if (l && now - l > 600000) setLive(false);
    }
    m_trace.reset();
    return seen > 0;
}
