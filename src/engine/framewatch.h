// Counts the pictures a game draws, while it draws them, so that a macro can do something on the 16th of them. From outside:
// when the game comes round to ask Windows for input (once per picture in most games), else when its pixels on the screen
// change, or, as administrator and only if it's turned on, when Windows itself reports a picture.
#pragma once
#include <QString>
#include <QVector>
#include <atomic>
#include <functional>
#include <memory>
#include <thread>

#include "engine/clock.h"

// What a macro needs of it; tests bring their own game.
class LiveFrames {
public:
    virtual ~LiveFrames() = default;
    virtual bool live() const = 0;              // it is being read now
    virtual qint64 count() const = 0;           // pictures so far
    virtual qint64 at(qint64 n) const = 0;      // when picture n began, in us (of the last 60)
    virtual double period() const = 0;          // us between two, of the last ones
    virtual bool wait(qint64 n, const Clock::Signal *stop, qint64 untilUs) = 0;  // true: picture n is there
};

class FrameCounter : public LiveFrames {
public:
    FrameCounter();
    ~FrameCounter() override;
    bool live() const override { return m_live; }
    qint64 count() const override { return m_count.load(std::memory_order_acquire); }
    qint64 at(qint64 n) const override { return m_at[quint64(n) % Keep].load(std::memory_order_acquire); }
    double period() const override { return m_period; }
    bool wait(qint64 n, const Clock::Signal *stop, qint64 untilUs) override;
    void tick(qint64 us);                       // a new picture. One thread only
    void setLive(bool on) { m_live = on; }

private:
    static constexpr int Keep = 64;
    std::atomic<qint64> m_count{0}, m_at[Keep];
    std::atomic<double> m_period{16667};
    std::atomic<bool> m_live{false};
    void *m_events[Keep];                       // set when that many are there
};

// Recognises the pictures in how long a window takes to answer.
class LoopTicks {
public:
    explicit LoopTicks(double periodUs) : m_period(periodUs) {}
    // An answer that came at `now` after having been asked at `asked`. How many new pictures there are: 0 or 1; more when it
    // turns out that some before were ones as well.
    int answer(qint64 asked, qint64 now);
    bool lost() const { return m_quick > 400 && m_quickFrom > 0 && m_last - m_quickFrom > 300000; }  // answers at once, always: says nothing
    double period() const { return m_period; }

private:
    double m_period;
    qint64 m_tick = 0, m_last = 0, m_quickFrom = 0;
    int m_quick = 0;
    QVector<double> m_lately;
    QVector<qint64> m_maybe;                    // earlier than expected, since the last picture
    int m_regular = 0, m_owed = 0;
    void remember(double us);
};

class PresentTrace;

class FrameWatch : public FrameCounter {
public:
    FrameWatch();
    ~FrameWatch() override;
    void acquire();                             // someone needs it; as often as release()
    void release();
    void setEvents(bool on) { m_useEvents = on; }  // Windows' picture events, as administrator
    QString source() const;                     // "loop", "screen", "events" or nothing
    quint64 window() const { return m_shown; }  // whose pictures

private:
    void run();
    bool probeLoop(void *w, double *period);
    void watchLoop(void *w, double period);
    bool watchScreen(void *w);
    bool watchEvents(void *w);
    bool go(void *w) const;                     // still wanted, and this window is in front
    static void *front();
    std::thread m_thread;
    std::atomic<bool> m_quit{false}, m_useEvents{false};
    std::atomic<int> m_users{0}, m_source{0};
    std::atomic<quint64> m_shown{0};
    Clock::Signal m_wake;
    std::unique_ptr<PresentTrace> m_trace;
};
