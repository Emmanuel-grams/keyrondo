// Which keyboards, mice and controllers are connected, and which of them an input came from.
#pragma once
#include <QHash>
#include <QMutex>
#include <QObject>
#include <atomic>
#include <memory>
#include <thread>

#include "core/device.h"

class Devices : public QObject {
    Q_OBJECT
public:
    enum { None = -1, Software = 0 };   // of index()
    explicit Devices(QObject *parent = nullptr);
    ~Devices() override;

    void start();                       // watches what's plugged in and taken out
    void rescan();                      // now, on this thread
    QVector<Device> list() const;       // what's connected, without "Other software"
    // A device as raw input calls it. The numbers stay the same while Keyrondo runs. Any thread.
    int index(quint64 handle);
    int indexOf(const QString &unit);   // -1: never seen
    Device at(int index) const;
    bool connected(const QString &rule) const;

    struct Seen {
        Device d;
        quint64 handle = 0;             // raw input's
        QString path;
        QString whole = {};             // the physical device it's a part of; empty: not known
        int part = 0;                   // the lowest is what the device mainly is
    };
    static QVector<Seen> scan();
    QVector<Seen> seen() const;         // the last scan, with handles

    void set(const QVector<Seen> &now);  // what a scan found; tests make it up

signals:
    void changed();

private:
    void watch();
    mutable QMutex m_lock;
    QVector<Device> m_all;              // every one that was ever there; [0] is other software
    QVector<Device> m_now;
    QVector<Seen> m_seen;
    QHash<quint64, int> m_handles;
    std::thread m_thread;
    std::atomic<unsigned long> m_threadId{0};
    std::atomic<bool> m_unknown{false};
};
