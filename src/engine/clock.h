// Microsecond time and interruptible, accurate waiting.
#pragma once
#include <QtGlobal>
#include <atomic>

namespace Clock {
qint64 us();  // monotonic microseconds

// A flag that wakes up whoever is waiting on it.
class Signal {
public:
    Signal();
    ~Signal();
    Signal(const Signal &) = delete;
    Signal &operator=(const Signal &) = delete;
    void set();
    void reset();
    bool isSet() const { return m_set.load(std::memory_order_acquire); }
    void *handle() const { return m_event; }

private:
    void *m_event;
    std::atomic<bool> m_set{false};
};

// Waits until a point in time. Returns true when the signal (which may be null) interrupted it.
// exact: spins through the last half millisecond.
bool waitUntil(qint64 dueUs, const Signal *stop, bool exact = true);
// Waits for the signal. Returns true when it was set, false after the timeout (ms; negative: forever).
bool waitFor(const Signal &s, const Signal *stop, int timeoutMs);
}  // namespace Clock
