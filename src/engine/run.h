// One run of a macro: the interpreter, its variables and everything it holds down.
#pragma once
#include <QHash>
#include <QMutex>
#include <QSet>
#include <QVariant>
#include <atomic>
#include <memory>

#include "core/expr.h"
#include "core/schema.h"
#include "engine/clock.h"
#include "engine/framewatch.h"
#include "engine/output.h"
#include "engine/speedtest.h"

struct RunError {
    QString text;
};
struct StopRun {};
struct LeaveLoop {};

class Run;

// Something a run has opened (a workbook, a browser, a database). Closed on the run's own thread when the run ends.
struct Resource {
    virtual ~Resource() = default;
};

// What a run needs from the rest of the app. Everything is called from the run's own thread.
struct Host {
    virtual ~Host() = default;
    virtual Output &out() = 0;
    virtual std::shared_ptr<const Program> program(const QString &idOrName) = 0;
    virtual bool global(const QString &name, QVariant *v) = 0;
    virtual void setGlobal(const QString &name, const QVariant &v) = 0;
    virtual QVariant ask(const QJsonObject &request, Run &run) = 0;  // message, input, choice; waits for the answer
    virtual void show(const QJsonObject &request) = 0;               // osd, notification, sound: doesn't wait
    virtual void log(const QString &level, const QString &text, const Run *run) = 0;
    virtual QVariant command(const QString &what, const QJsonObject &args, Run *run) = 0;
    virtual bool keyDown(Keys::Code c) = 0;
    virtual bool isMacroRunning(const QString &id) = 0;
    virtual SpeedProfile speedProfile() { return {}; }  // of this PC; not valid: not measured, or turned off
    virtual GameLimit gameLimit() { return {}; }            // of the game in front, if there is one
    virtual double gameFps() { return 0; }                  // of the game in front; 0: not known
    virtual LiveFrames *liveFrames() { return nullptr; }    // its real pictures; null: turned off
    virtual int liveStallMs() { return 250; }               // without a picture for so long: it goes on without
    virtual bool light(bool on) = 0;  // the keyboard hook out (true: done) or back in
};

class Run : public Expr::Env, public std::enable_shared_from_this<Run> {
public:
    Run(Host &h, std::shared_ptr<const Program> p);

    // ---- from outside, any thread
    void stop() { stopSig.set(); }
    void setPaused(bool on);
    bool paused() const { return m_paused; }
    void step();                           // run one action, then pause
    QVariantMap variables() const;
    quint32 currentUid() const { return m_uid.load(std::memory_order_relaxed); }
    qint64 elapsedUs() const { return Clock::us() - started; }

    Host &host;
    const std::shared_ptr<const Program> prog;
    const quint64 id;
    Clock::Signal stopSig;
    Clock::Signal released;                // the trigger was let go
    QString source;                        // what started it
    QString triggerId;
    qint64 started = 0;
    std::atomic<bool> finished{false};
    std::atomic<double> speed{100};
    std::atomic<int> unread{0};            // times the pictures couldn't be read any more
    std::atomic<int> missed{0}, frozen{0};  // pictures that went by before it could act; times the game stood still
    std::atomic<bool> slowed{false};       // a game's limit made it wait
    int from = 0, to = -1;                 // part of the macro to run; -1: to the end
    int sectionIndex = -1;                 // PlayMode::Cycle: which step
    bool debug = false;                    // stops at breakpoints
    bool single = false;                   // ignore the playback mode: one pass
    QVector<Keys::Code> releaseFirst;      // modifiers of the trigger
    Keys::Code key = 0;                    // the trigger's key
    QString error;
    quint32 errorUid = 0;

    struct Stage {
        QString name;
        qint64 us = 0;                     // since the start
    };
    QVector<Stage> stages() const;         // the steps it has gone through, any thread
    void stage(const QString &name);
    QVariantMap start;                     // variables it begins with (from a web hook, a file, a form)
    int failedRows = 0;                    // items a loop went on after
    QVariant result() const { return m_result; }

    void execute();                        // the whole run, on the calling thread

    // ---- for actions and conditions
    double num(const QJsonObject &p, const char *key, double def = 0);
    int integer(const QJsonObject &p, const char *key, int def = 0) { return qRound(num(p, key, def)); }
    QString text(const QJsonObject &p, const char *key);
    QString raw(const QJsonObject &p, const char *key) const { return p.value(QLatin1String(key)).toString(); }
    bool flag(const QJsonObject &p, const char *key) const { return p.value(QLatin1String(key)).toBool(); }
    bool test(const Condition &c);
    bool testAll(const QVector<Condition> &cs);
    void setVar(const QString &name, const QVariant &v, bool global = false);
    void setSecret(const QString &name, const QString &v);   // a variable that isn't shown anywhere
    QString mask(QString s) const;                           // a text without the secrets
    void timeOut() {
        timedOut = true;
        stop();
    }
    std::atomic<bool> timedOut{false};
    QString failedAt;                                        // what failed, in words
    QString picture;                                         // of the screen, when it did
    int chain = 0;                                           // flows that were started because another one ended
    void sleep(double t, bool scaled = true);    // a time of the macro: ms, or frames. Not scaled: ms that are needed at any speed
    void sleepMs(double ms);                     // ms in every macro, with its speed
    void untilFrame(double n);                   // of this pass; the first one is 1
    double real(double t) const;                 // a time of the macro, in ms, with its speed
    double fps() const;                          // frames a second, as they count now
    int frame() const { return m_frame.load(std::memory_order_relaxed); }  // of this pass
    double shownFps() const { return m_onLive && m_livePer > 0 ? 1e6 / m_livePer : m_per > 0 ? 1e6 / m_per : 60; }  // any thread: just to show it
    bool onPictures() const { return m_onLive.load(std::memory_order_relaxed); }  // following the game's real ones
    bool inFrames() const { return m_frames.load(std::memory_order_relaxed); }
    void settle(double ms) {                     // a moment for a program to notice something
        if (!m_max) sleep(ms, false);
    }
    bool max() const { return m_max; }
    // Maximum speed: inputs per call, and microseconds between two calls in which a program can catch up. Without that
    // pause more is sent but less arrives. From SpeedTest, or standard values.
    SpeedProfile fast_;                          // what applies to this run
    Output &out() { return m_batch; }
    void flush();                                // sends what has been collected
    void check();                          // throws StopRun when stopped; waits while paused
    bool stopped() const { return stopSig.isSet(); }
    const std::atomic<bool> *stopFlag() const { return &m_stopFlag; }
    void press(Keys::Code c, bool down);
    void tap(const Keys::Combo &c, double holdMs);
    void type(const QString &s, double perCharMs);
    void paste(const QString &s);
    QPoint where(const QJsonObject &p, const char *key, const char *relKey);  // a Point param, resolved to the screen
    quintptr front() const;                      // "the window in front" to it: the one it sends to in the background, if it does
    quintptr into() const { return m_target; }   // that window; 0: real input
    void moveTo(QPoint target, double ms, const QString &style);
    void runProgram(const std::shared_ptr<const Program> &p, int from, int to, const QVariantList &args, QVariant *result);
    void releaseAll();
    // waits for fn() to be true. timeoutMs < 0: forever. False when it timed out.
    bool waitUntil(double timeoutMs, int everyMs, const std::function<bool()> &fn);

    // What it has opened, by name ("" : the last one of that kind). Made by the actions, kept until the run ends.
    template <class T>
    std::shared_ptr<T> resource(const QString &name) const {
        for (int i = int(m_res.size()) - 1; i >= 0; --i)
            if (name.isEmpty() || m_res[i].first.compare(name, Qt::CaseInsensitive) == 0)
                if (auto r = std::dynamic_pointer_cast<T>(m_res[i].second)) return r;
        return nullptr;
    }
    void keep(const QString &name, std::shared_ptr<Resource> r);
    void drop(const std::shared_ptr<Resource> &r);

    // Expr::Env
    QVariant var(const QString &name) override;
    bool call(const QString &name, const QVariantList &args, QVariant &out, QString &err) override;

private:
    struct Scope {
        QVariantMap vars;
    };
    void pass(int from, int to);
    void interpret(const Program &p, int from, int to);
    void before(const Action &a);
    void gap();

    mutable QMutex m_lock;                 // for m_scopes
    QVector<Scope> m_scopes{1};
    QHash<Keys::Code, int> m_held;
    std::atomic<quint32> m_uid{0};
    std::atomic<bool> m_paused{false}, m_stepping{false}, m_stopFlag{false};
    Clock::Signal m_resume;
    qint64 m_due = 0;
    // frames: they lie on a beat of their own that begins with the run, so that nothing adds up
    void sleepFrames(double n);
    void waitDue();
    double period();                             // us; the beat begins anew when the rate changes
    qint64 nextBeat();                           // the frame to count on from, after whatever came in between
    std::atomic<double> m_per{0};
    qint64 m_anchor = 0, m_at = 0;               // when the beat began, and which frame of it this is
    qint64 m_passFrame = 0, m_passAt = 0, m_paced = 0, m_pacedFrom = 0;
    bool m_offBeat = false;                      // something was waited for in ms
    // the game's real pictures: which one this is, and the one this pass began with. -1: not following
    LiveFrames *live() const;
    void joinLive(LiveFrames *l);
    void leaveLive();
    bool waitLive(LiveFrames *l, qint64 picture);  // false: the game stands still
    qint64 m_liveAt = -1, m_livePass = 0;
    std::atomic<bool> m_onLive{false};
    std::atomic<double> m_livePer{0};
    std::atomic<int> m_frame{1};
    std::atomic<bool> m_frames{false};
    const Playback *m_unit = nullptr;            // of the macro that is being worked on: another one may be called
    int m_depth = 0;
    qint64 m_count = 0;
    QVariant m_result;
    QVector<QPair<QString, std::shared_ptr<Resource>>> m_res;
    void dropAll();
    QVector<Stage> m_stages;
    QSet<QString> m_secret;
    QStringList m_secrets;
    Batch m_batch;
    std::unique_ptr<PostOutput> m_into;          // Playback::into: what it sends goes to that window instead
    quintptr m_target = 0;
    void aim();
    struct GamePace : Pace {
        Run &r;
        GameLimit g;
        explicit GamePace(Run &run) : r(run) {}
        bool on() override;
        bool wait(const OutEv &e) override;
        void sent(const OutEv &e) override;
    } m_pace{*this};
    bool m_max = false, m_wantLight = false, m_light = false, m_keyWas = true;
    void lighten();
    int m_rate = 0;
    qint64 m_rateDue = 0;
    bool fast(const Program::Fast &f);
    struct Return {};
};
