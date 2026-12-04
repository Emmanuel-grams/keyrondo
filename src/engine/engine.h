// Ties everything together: hooks, triggers, bindings, text snippets, profiles and the macros that are running.
#pragma once
#include <QDateTime>
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <atomic>
#include <memory>
#include <thread>

#include "core/model.h"
#include "core/schema.h"
#include "engine/devices.h"
#include "engine/failsafe.h"
#include "engine/hook.h"
#include "engine/winutil.h"
#include "engine/output.h"
#include "engine/padreader.h"
#include "engine/run.h"

struct LogLine {
    QDateTime at;
    QString level;  // info, error, log, start, end
    QString text, macro;
};

struct RunInfo {
    quint64 id;
    QString macroId, name, source;
    qint64 elapsedMs;
    bool paused;
};

struct AskRequest {
    QJsonObject what;
    Clock::Signal done;
    QVariant reply;
    std::atomic<bool> cancelled{false};
};

class Monitors;
class History;
class Assistant;
class ScriptHost;
struct Script;

class Engine : public QObject, public Host {
    Q_OBJECT
public:
    explicit Engine(Library *lib, QObject *parent = nullptr);
    ~Engine() override;

    void start(bool hooks);              // hooks = false: nothing global (tests, screenshots)
    void rebuild();                      // after the library changed
    Library *library() const { return m_lib; }
    Hook &hook() { return m_hook; }
    Devices &devices() { return m_devices; }
    PadReader &pads() { return m_pads; }
    Assistant *assistant() const { return m_assist; }
    Monitors *monitors() const { return m_monitors; }

    // ---- running
    struct Opts {
        QString source, triggerId;
        int from = 0, to = -1;
        bool debug = false, single = false, startPaused = false;
        QVector<Keys::Code> releaseFirst;
        QVariantMap vars;
        const Playback *play = nullptr;
        Keys::Code key = 0;              // what was pressed to start it
        int chain = 0;
    };
    quint64 startMacro(const QString &id, const Opts &o);             // any thread. 0: not started
    quint64 startProgram(std::shared_ptr<const Program> p, const Opts &o);
    // like pressing and letting go of the macro's key
    void trigger(const QString &id, const QString &triggerId, bool down, const QString &source, const QVector<Keys::Code> &mods, const Playback *play = nullptr, const QVariantMap &vars = {}, Keys::Code key = 0);
    void stopRun(quint64 id);
    void stopMacro(const QString &id);
    void stopAll();                                                  // panic
    bool anythingRuns() const;
    void setFrontWindow(const Win::Info &i);          // which window is in front
    bool waitsForWindow(const Macro &m) const;        // it's for a window that isn't in front now
    std::shared_ptr<Run> run(quint64 id) const;
    QVector<RunInfo> runs() const;
    bool macroRunning(const QString &id) const;

    bool suspended() const { return m_suspended; }
    void setSuspended(bool on);

    // ---- blocked games: while one runs, nothing here does
    bool blocked() const { return m_blocked; }
    QString blockedBy() const { return m_blockedBy; }
    void setBlockedBy(const QString &game);   // "": none
    static QString blockingGame(const QVector<Game> &games, const QSet<QString> &processesLower);

    // ---- profiles and layers
    QString profileId() const;           // the active one
    QString profileName() const;
    QString forcedProfile() const { return m_forced; }
    void forceProfile(const QString &id);  // "" = automatic
    void stepProfile(int d);
    int layer() const { return m_hook.layer(); }
    QString layerName() const;
    void setLayer(int l);

    // ---- log
    QVector<LogLine> logLines() const;
    void clearLog();

    // ---- key capture for the editors; counted, so that several may ask for it
    void setCapture(bool on);
    // Watching every input (the Devices page, the key tester): each who says so for itself. quiet: hotkeys rest meanwhile.
    void setWatch(const void *who, bool on, bool quiet = false);
    // Seeing what the hand presses, without raw input: keys on screen, the input overlay.
    void setSee(const void *who, bool on);

    // Host
    Output &out() override { return *m_out; }
    std::shared_ptr<const Program> program(const QString &idOrName) override;
    bool global(const QString &name, QVariant *v) override;
    void setGlobal(const QString &name, const QVariant &v) override;
    QVariant ask(const QJsonObject &request, Run &run) override;
    void show(const QJsonObject &request) override;
    void log(const QString &level, const QString &text, const Run *run) override;
    QVariant command(const QString &what, const QJsonObject &args, Run *run) override;
    bool keyDown(Keys::Code c) override;
    bool isMacroRunning(const QString &id) override { return macroRunning(id); }
    bool light(bool on) override;
    SpeedProfile speedProfile() override;
    GameLimit gameLimit() override {
        const quint64 v = m_gameLimit.load(std::memory_order_relaxed);
        return {int(v >> 32), int(v & 0xffffffff)};
    }
    double gameFps() override { return m_gameFps.load(std::memory_order_relaxed); }
    LiveFrames *liveFrames() override { return m_liveOn ? m_liveSource : nullptr; }
    int liveStallMs() override { return m_liveStall; }
    FrameWatch &frames() { return m_watch; }
    void setLiveSource(LiveFrames *l) { m_liveSource = l ? l : &m_watch; }  // tests
    void setFront(const QString &exe);   // which program is in front, for its limit and frame rate
    void setOutput(std::unique_ptr<Output> o) { m_out = std::move(o); }
    void setPad(quint32 state) { m_padDown = state; }
    void padEvent(Keys::Code c, bool down, int dev = -1);
    void checkDevices();                 // something was plugged in or taken out
    // Every device that was ever there, for lists; those that are connected now first.
    QVector<Device> knownDevices() const;

    // ---- Automation
    History &history() { return *m_history; }
    QVariant resultOf(quint64 run) const;       // of one that ended a moment ago
    QString startScript(const QString &id);     // "": it's on
    void stopScript(const QString &id);
    void stopScripts();
    bool scriptRunning(const QString &id) const;
    QStringList runningScripts() const;
    QString hookAddress(const QString &name) const;

    QVariantMap globals() const;
    void deleteGlobal(const QString &name);

    // A function of a binding, as if its key had been pressed. For the dispatcher thread.
    void execFunction(const Function &f, Keys::Code key, bool down, bool repeat);
    static QString charOf(const HookEvent &e);  // what a key press types, in the program in front

signals:
    void runStarted(quint64 id, const QString &macroId);
    void runEnded(quint64 id, const QString &macroId, const QString &error, quint32 errorUid);
    void logged();
    void asked(std::shared_ptr<AskRequest> r);
    void showRequested(const QJsonObject &r);
    void stateChanged();                 // suspended, profile, layer, blocked
    void gameBlocked(const QString &game, bool atStart);
    void gameOver();
    void wantMeasure();                  // a macro was set to maximum speed
    void wantSpeedDialog();
    void wantRestart();
    void captured(Keys::Code code, quint8 mods, bool down);
    void recordHotkey();
    void quickRunHotkey();
    void scanHotkey();
    void framesMissed(int missed, int frozen);
    void wantGameSpeeds();
    void rawEvent(const HookEvent &e);   // while recording; on the dispatcher thread
    void watched(const HookEvent &e);    // while keys are checked; on the dispatcher thread
    void devicesChanged();
    void foregroundChanged(const QString &exe, const QString &title);
    void wantMacroOn(const QString &id, const QString &to);
    void historyChanged();
    void scriptsChanged();
    void scriptEnded(const QString &id, int code, const QString &out);
    void panicked();                     // the emergency stop
    // A mouse gesture as it's drawn, on the dispatcher thread: 0 begins at `at`, 1 the pointer is there, 2 it was drawn
    // and `what` is the macro it started ("" none), 3 it was a click or a drag after all. `at` in physical pixels.
    void gestureDrawn(int phase, QPoint at, const QString &shape, const QString &what);

private:
    friend class Monitors;
    struct HotRef {
        enum Kind { Macro, Panic, Suspend, Record, Quick, Scan, Fail } kind;
        QString macroId, triggerId, gesture;
        int ms = 350;
        Keys::Combo combo;
        QStringList from = {};
    };
    struct Seq {
        QString macroId, triggerId;
        QVector<Keys::Combo> keys;
        int ms;
        QStringList from = {};
        int at = 0;
        qint64 last = 0;
    };
    struct Typed {
        QString text, macroId, triggerId;  // macroId: a macro's trigger; else a snippet
        int snippet = -1;
        bool erase = true, inside = false, immediate = true;
        QStringList from = {};
    };
    struct Gesture {
        HotRef ref;
        int count = 0;
        qint64 downAt = 0, due = 0;
        bool isDown = false, fired = false;
    };
    struct Snapshot {  // what the dispatcher works with; replaced as a whole
        QVector<HotRef> hots;
        QVector<Seq> seqs;
        QVector<Typed> typed;
        QVector<Snippet> snippets;
        QVector<QMap<Keys::Code, Function>> layers;
        QHash<QString, std::shared_ptr<const Program>> programs;
        QHash<QString, QString> byName;
        QHash<Keys::Code, QVector<int>> pads;  // controllers' buttons → hots
        QString profileId, profileName;
        QStringList layerNames;
        SpeedProfile speed;
        QHash<QString, Script> scripts;
        struct After {
            QString macroId, triggerId, of, how;
        };
        QVector<After> after;
        struct Gestured {
            QString macroId, triggerId;
            Keys::Code button;
            QStringList want;
        };
        QVector<Gestured> gestures;
        int gen = 0;
        // accessibility
        bool holdToggle = false;   // what plays while a key is held: one press starts it, the next one stops it
        qint64 slowUs = 0;         // a hotkey has to be held this long
        double times = 1;          // double presses, long presses and so on: how much more time there is
    };
    struct Turbo {
        Keys::Code key;
        Keys::Combo combo;
        bool dbl;
        qint64 every, next;
        bool isDown;
    };
    struct Multi {
        Function f;
        qint64 due = 0;
        int state = 0;  // 1: down, waiting; 2: holding; 3: let go, waiting for a second tap; 4: double, down
        Function active;
    };

    struct Slow {  // a hotkey that isn't held long enough yet
        HookEvent e;
        qint64 due;
    };

    void guard();
    bool failDown() const;
    void dispatch();
    bool holdToggle() const;
    void handle(const HookEvent &e);
    void flush();
    void panic();
    void hot(int i, bool down, const HookEvent &e);
    void fire(const HotRef &r, bool down, const QVector<Keys::Code> &mods);
    std::shared_ptr<Snapshot> snapFor(int gen) const;
    void timers(qint64 now);
    qint64 nextDue() const;
    void typedKey(const HookEvent &e);
    void gesture(const HookEvent &e);
    void expand(const Typed &t, int erase, const QStringList &groups, const QString &ending);
    void pressCombo(const Keys::Combo &c, bool down);
    void runMulti(Keys::Code key, Multi &m, bool down);
    void finishRun(const std::shared_ptr<Run> &r);
    void chained(const std::shared_ptr<Run> &r);
    void sayFrames(const Program &p, const Run *r);
    QString pickProfile(const QString &exe, const QString &title) const;
    void onForeground();
    static bool usesPad(const Macro &m);
    void updatePads();
    static quint32 padBit(Keys::Code c) { return Keys::kind(c) == Keys::Pad && Keys::vk(c) ? 1u << (Keys::vk(c) - 1) : 0; }

    Library *m_lib;
    Devices m_devices;
    PadReader m_pads{&m_devices};
    bool m_padUsed = false, m_padWanted = false;
    Hook m_hook;
    std::unique_ptr<Output> m_out;
    std::thread m_dispatcher, m_guard;   // m_guard: the emergency stop, whatever else may be stuck
    mutable QMutex m_failLock;
    FailSafe m_fail;
    Keys::Combo m_failCombo;
    std::atomic<bool> m_quit{false};
    std::shared_ptr<Snapshot> m_snap;
    mutable QMutex m_snapLock;

    mutable QMutex m_runLock;
    QHash<quint64, std::shared_ptr<Run>> m_runs;
    QVector<QPair<quint64, QVariant>> m_results;
    QHash<QString, int> m_queued, m_cycle;
    QThreadPool m_pool;

    mutable QMutex m_globalLock;
    QVariantMap m_globals;
    mutable QMutex m_logLock;
    QVector<LogLine> m_log;

    std::atomic<bool> m_suspended{false}, m_blocked{false};
    std::atomic<bool> m_watched{false};    // someone looks at every key: while keys are also kept, the emergency stop still works
    QString m_blockedBy;
    bool m_starting = false;
    QString m_forced, m_active;          // profiles
    QString m_fgExe, m_fgTitle;
    Win::Info m_front;                                // the window in front, for macros that are only for one
    QStringList m_waiting;                            // those whose window isn't in front
    std::atomic<quint64> m_gameLimit{0};  // hold << 32 | gap
    std::atomic<double> m_gameFps{0};
    std::atomic<bool> m_gameSteady{true};
    FrameWatch m_watch;
    LiveFrames *m_liveSource = &m_watch;
    std::atomic<bool> m_liveOn{true};
    std::atomic<int> m_liveStall{250};
    bool m_liveMacros = false, m_warm = false;   // some macro follows real pictures; the reader is kept ready for it
    QString m_limitOf;                   // under m_globalLock: the game's name, and for which macros it was said
    QSet<QString> m_limitTold;
    std::atomic<quint32> m_padDown{0};
    Monitors *m_monitors = nullptr;
    Assistant *m_assist = nullptr;
    std::unique_ptr<History> m_history;
    QThread *m_scriptThread = nullptr;
    ScriptHost *m_scripts = nullptr;     // lives on m_scriptThread
    QStringList m_scriptsBefore;         // were on when a blocked game began
    QTimer m_limits;                     // flows that take too long
    bool m_hooks = false;
    int m_captures = 0;
    QHash<const void *, bool> m_watchers;
    QSet<const void *> m_seers;
    QMutex m_lightLock;
    int m_lights = 0;
    Keys::Combo m_panicCombo;            // under m_lightLock

    // dispatcher thread only
    QHash<QString, Gesture> m_gestures;  // by trigger
    QHash<Keys::Code, Function> m_activeBind;
    QHash<Keys::Code, int> m_layerBefore;
    QVector<Turbo> m_turbos;
    QVector<Slow> m_slow;
    QHash<Keys::Code, Multi> m_multis;
    QString m_buffer;
    int m_bufferDev = -1;                // where what was typed came from; -2: from several
    std::shared_ptr<Snapshot> m_lastSnap;
    QVector<std::shared_ptr<Snapshot>> m_oldSnaps;
    int m_gen = 0;
    QVector<QPointF> m_gesture;          // the line being drawn
    QPoint m_gestureShown;
    int m_corner = -1;
    qint64 m_cornerDue = 0;
};
Q_DECLARE_METATYPE(std::shared_ptr<AskRequest>)
Q_DECLARE_METATYPE(HookEvent)
