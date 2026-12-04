// Triggers that aren't keys: time, programs, windows, the clipboard, files, the screen, the PC's state.
#pragma once
#include <QAbstractNativeEventFilter>
#include <QDateTime>
#include <QFileSystemWatcher>
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <atomic>
#include <memory>
#include <thread>

#include "auto/imap.h"
#include "core/model.h"

class Engine;
class WebHook;
class VoiceListener;
namespace Midi {
struct Msg;
}

class Monitors : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT
public:
    explicit Monitors(Engine *e);
    ~Monitors() override;
    void start();
    void rebuild();
    void corner(const QString &where);
    void checkGames();
    void devicesNow();         // what is connected has changed
    bool nativeEventFilter(const QByteArray &type, void *msg, qintptr *result) override;

    // When a time trigger is next due; invalid: never. (For tests too.)
    static QDateTime nextTime(const QJsonObject &p, const QDateTime &after);
    static QDateTime nextSchedule(const QJsonObject &p, const QDateTime &after);
    QString hookAddress(const QString &name) const;
    // Spoken commands: "" when none are wanted, else what's going on ("Listening for 3 phrases", or why it can't)
    QString voiceState() const { return m_voiceState; }
    VoiceListener *voice() const { return m_voice.get(); }
    void heard(const QString &phrase, double sure);   // as if it was said (tests)
    void midi(const Midi::Msg &m);                     // from a MIDI controller (tests too)
    bool midiListening() const { return m_midiId; }
    quint64 called(const QString &name, const QVariantMap &vars, QString *err);   // from outside: the run, 0 if none was started

private:
    struct Item {
        QString macroId;
        Trigger t;
        QDateTime due;       // time, every, date
        bool state = false;  // for triggers that fire when something becomes true
        qint64 nextMs = 0;
        QSet<QString> files;
    };
    void fire(const Item &i, const QVariantMap &vars = {});
    void tick();
    void scan();              // programs and windows
    void filesChanged(const QString &path);
    void session(const QString &event);
    void screenWorker();
    static QSet<QString> listing(const Item &i);
    void mailWorker();
    struct MailBox {  // a folder on a mail server: what was there at the last look
        Imap::Watch watch;
        qint64 due = 0;
        QString error;
    };
    void mailServers(const QVector<Item> &items, QHash<QString, MailBox> *boxes, qint64 now);
    void remember(const Item &i, const QDateTime &at);

    Engine *m_e;
    QVector<Item> m_items;
    QTimer m_tick, m_scan, m_hookCheck, m_fgTimer, m_gameTimer;
    QByteArray m_pids;  // the processes at the last look
    QFileSystemWatcher *m_files = nullptr;
    QSet<QString> m_processes;
    QHash<quintptr, QString> m_windows;
    QVector<Device> m_devices;
    QString m_frontExe;
    quintptr m_frontWin = 0;
    void *m_winEvent = nullptr;
    void *m_titleEvent = nullptr;
    quint32 m_clip = 0;
    bool m_plugged = true, m_wasIdle = false;
    bool m_started = false;
    std::atomic<bool> m_quit{false};
    std::thread m_screen;
    std::atomic<bool> m_wantScreen{false};
    QVector<Item> m_screenItems;
    QMutex *m_screenLock;
    int m_screenGen = 0;
    WebHook *m_hook = nullptr;
    void startVoice(const QVector<Item> &items);
    std::unique_ptr<VoiceListener> m_voice;
    QVector<QPair<QString, Item>> m_phrases;  // what's listened for, and whose it is
    QString m_voiceKey, m_voiceState;
    void startMidi(bool want);
    void midiDevicesChanged();
    int m_midiId = 0;
    QStringList m_midiDevices;
    QHash<QString, int> m_ccLast;         // the last value of each control, "device|channel|number"
    QTimer m_midiRefresh;
    std::thread m_mail;
    std::atomic<bool> m_wantMail{false};
    QVector<Item> m_mailItems;           // under m_screenLock
    int m_mailGen = 0;
};
