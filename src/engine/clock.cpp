#include "engine/clock.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace Clock {

qint64 us() {
    static const qint64 freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f.QuadPart;
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return c.QuadPart / freq * 1000000 + c.QuadPart % freq * 1000000 / freq;
}

Signal::Signal() : m_event(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
Signal::~Signal() { CloseHandle(m_event); }

void Signal::set() {
    m_set.store(true, std::memory_order_release);
    SetEvent(m_event);
}

void Signal::reset() {
    m_set.store(false, std::memory_order_release);
    ResetEvent(m_event);
}

// One timer per thread. Fiber-local rather than thread_local: MinGW frees a thread's thread_locals before it runs
// their destructors.
static HANDLE threadTimer() {
    static const DWORD slot = FlsAlloc([](void *h) {
        if (h) CloseHandle(h);
    });
    HANDLE h = FlsGetValue(slot);
    if (!h) {
        h = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!h) h = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);  // before Windows 10 1803
        FlsSetValue(slot, h);
    }
    return h;
}

bool waitUntil(qint64 due, const Signal *stop, bool exact) {
    const qint64 spin = exact ? 600 : 0;  // the timer wakes up within half a millisecond; the rest is spun away
    const HANDLE timer = threadTimer();
    for (;;) {
        if (stop && stop->isSet()) return true;
        const qint64 left = due - us();
        if (left <= 0) return false;
        if (left <= spin) {
            while (us() < due) {
                if (stop && stop->isSet()) return true;
                YieldProcessor();
            }
            return false;
        }
        if (!timer) {
            if (stop) WaitForSingleObject(stop->handle(), DWORD((left - spin) / 1000 + 1));
            else Sleep(DWORD((left - spin) / 1000 + 1));
            continue;
        }
        LARGE_INTEGER t;
        t.QuadPart = -(left - spin) * 10;
        SetWaitableTimer(timer, &t, 0, nullptr, nullptr, FALSE);
        HANDLE hs[2] = {timer, stop ? stop->handle() : nullptr};
        WaitForMultipleObjects(stop ? 2 : 1, hs, FALSE, INFINITE);
    }
}

bool waitFor(const Signal &s, const Signal *stop, int timeoutMs) {
    HANDLE hs[2] = {s.handle(), stop ? stop->handle() : nullptr};
    return WaitForMultipleObjects(stop ? 2 : 1, hs, FALSE, timeoutMs < 0 ? INFINITE : DWORD(timeoutMs)) == WAIT_OBJECT_0;
}
}  // namespace Clock
