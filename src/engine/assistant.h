// Assistance as a whole: which profile counts for the program in front, what goes to the hook, the controller as keyboard
// and mouse, the crosshair for the slowdown over targets, pointer speed, the pointer kept in a window, dwell clicks, strain.
#pragma once
#include <QAbstractNativeEventFilter>
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QTimer>
#include <atomic>
#include <memory>
#include <thread>

#include "assist/padmap.h"
#include "assist/profiles.h"
#include "engine/hook.h"

class Library;
class PadReader;

class Assistant : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT
public:
    Assistant(Library *lib, Hook *hook, PadReader *pads, QObject *parent = nullptr);
    ~Assistant() override;
    void start(bool hooks);                // hooks = false: nothing global (tests, screenshots)
    void stop();

    Assist::Settings settings() const { return m_set; }
    void setSettings(const Assist::Settings &s);   // saves, and applies
    bool on() const { return m_set.on; }
    void setOn(bool on);
    void setBlocked(bool b);               // a blocked game runs
    void setPaused(bool p);                // while something is tried or measured
    void pauseFor(int seconds);            // 0: not any more
    int pausedFor() const;                 // seconds left
    void front(const QString &exe, const QString &title);
    void panic();                          // the emergency stop: off, at once
    void lockFor(int seconds);             // cleaning: keyboard and mouse do nothing for a while
    void reload();                         // the library changed

    int profileIndex() const { return m_profile; }
    QString profileName() const;
    QString frontExe() const { return m_exe; }
    bool active() const { return bool(m_live); }
    QString state() const;                 // in words: on, off, and why
    QStringList problems() const { return m_problems; }
    std::shared_ptr<Assist::Notes> notes() const { return m_notes; }
    double target() const { return m_target->load(); }
    // How the program in front reads the mouse, as far as can be seen from outside.
    enum class Reads { Unknown, Pointer, DirectInput };
    Reads reads() const { return readsOf(m_exe); }
    Reads readsOf(const QString &exe) const { return m_reads.value(exe.toLower(), Reads::Unknown); }
    static QString readsText(Reads r);
    bool speedSet() const { return m_speedSet; }   // Windows' pointer speed is this profile's now
    static bool precisionOn();             // Windows' Enhance pointer precision
    void setReads(const QString &exe, Reads r) { m_reads.insert(exe.toLower(), r); }   // tests
    Hook *hook() const { return m_hook; }

    bool padRunning() const { return m_padOn; }
    int strainMinutes() const { return m_strainMinutes; }
    std::shared_ptr<AssistLive> live() const { return m_live; }  // tests
    // A blocked game: Assistance is never on there, whatever the profile says.
    std::function<bool(const QString &exe)> isBlocked;
    std::function<bool()> macrosRun;       // stuck keys aren't let go while a macro may hold some

    bool nativeEventFilter(const QByteArray &type, void *message, qintptr *result) override;

signals:
    void changed();                        // on or off, profile, problems
    void glide();                          // the one-button pointer's key
    void breakDue(int minutes);

private:
    void apply();
    void compile(const Assist::Profile &p);
    void hotkeys(const Assist::Profile *p);
    void pointerSpeed(const Assist::Profile *p);
    void restoreSpeed();
    void keepIn();
    void dwell();
    void watchReads();
    void strain();
    void padStart(bool on);
    void padLoop();
    void crossStart(bool on, const QColor &normal, const QColor &over, int tol, int size, int fadeMs);
    void crossLoop(QColor normal, QColor over, int tol, int size, int fadeMs);

    Library *m_lib;
    Hook *m_hook;
    PadReader *m_pads;
    bool m_hooks = false, m_blocked = false, m_paused = false, m_started = false;
    Assist::Settings m_set;
    QJsonObject m_saved;                   // what was last read or written
    QString m_exe, m_title;
    int m_profile = 0;
    std::shared_ptr<AssistLive> m_live;
    std::shared_ptr<Assist::Notes> m_notes = std::make_shared<Assist::Notes>();
    std::shared_ptr<std::atomic<double>> m_target = std::make_shared<std::atomic<double>>(0.0);
    QStringList m_problems;
    QTimer m_tick;                         // 50 ms: pointer kept in, dwell
    QTimer m_pause;
    qint64 m_pauseEnds = 0;                // ms since the epoch
    QHash<QString, Reads> m_reads;         // by exe, small letters
    int m_centred = 0, m_looked = 0;       // of the last looks at the pointer: how often it was in the middle of the window
    QString m_readsOf;
    QTimer m_minute;
    // hotkeys
    int m_onKey = 0, m_glideKey = 0;
    // pointer speed
    bool m_speedSet = false;
    int m_speedWas = 10;
    int m_eppWas[3] = {};
    // keeping the pointer in
    bool m_clipped = false;
    bool m_keepIn = false;
    // dwell
    bool m_dwell = false;
    int m_dwellMs = 800, m_dwellPx = 6;
    QString m_dwellKind;
    QPoint m_dwellAt;
    qint64 m_dwellSince = 0;
    bool m_dwellDone = true;
    // strain
    bool m_strain = false;
    int m_strainEvery = 50, m_strainMinutes = 0, m_strainIdle = 0, m_strainSeen = 0;
    // the controller
    QMutex m_padLock;
    std::unique_ptr<Assist::PadMapper> m_mapper;
    std::thread m_padThread;
    std::atomic<bool> m_padQuit{false}, m_padOn{false};
    // the crosshair
    std::thread m_crossThread;
    std::atomic<bool> m_crossQuit{false};
};
