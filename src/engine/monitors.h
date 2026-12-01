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
#include <thread>

#include "core/model.h"

class Engine;
class WebHook;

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
    std::thread m_mail;
    std::atomic<bool> m_wantMail{false};
    QVector<Item> m_mailItems;           // under m_screenLock
    int m_mailGen = 0;
};
