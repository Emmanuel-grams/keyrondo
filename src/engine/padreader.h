// Reads controllers: those of Xbox through XInput, all others as the reports they send (raw input), on a thread of its own.
// Nothing is read while nobody wants it.
#pragma once
#include <QHash>
#include <QMutex>
#include <QObject>
#include <atomic>
#include <functional>
#include <thread>

#include "core/pad.h"
#include "engine/devices.h"

struct PadInfo {
    int id = 0;                  // stays the same while it's connected
    int device = Devices::None;  // of Devices
    QString name, how;           // "XInput 1", "USB", "Bluetooth"
    Pads::Type type = Pads::Type::Unknown;
    Pads::State state;
    quint32 pressed = 0;         // with triggers and sticks as buttons
    qint64 last = 0;             // when it last reported something
    double hz = 0, best = 0, worstMs = 0;
    bool polled = false;         // asked for; else it reports by itself
    bool rumble = false;         // it can be made to
};

struct PadPress {
    int id = 0, device = Devices::None;
    Keys::Code code = 0;
    bool down = false;
    qint64 us = 0;
};

class PadReader : public QObject {
    Q_OBJECT
public:
    explicit PadReader(Devices *d, QObject *parent = nullptr);
    ~PadReader() override;
    void stop();                 // for good
    void acquire(bool fast);     // as often as release()
    void release(bool fast);
    bool active() const { return m_users > 0; }
    QVector<PadInfo> pads() const;
    void clearStats(int id);
    void rumble(int id, double strong, double weak, int ms);

    // What has changed, on the reader's thread: which are pressed on all of them together, and each single press.
    std::function<void(quint32 all)> onState;
    std::function<void(const PadPress &p)> onPress;
    // Every report, with sticks and triggers: for Assistance.
    std::function<void(int id, int device, const Pads::State &s, qint64 us)> onFull;

    // Tests: a report as if it came from the device `handle`
    void feed(quint64 handle, Pads::Type t, const QByteArray &report, int longest, qint64 us);
    void setState(quint64 handle, Pads::Type t, const Pads::State &s, qint64 us);
    void drop(quint64 handle);

signals:
    void listChanged();
    void press(const PadPress &p);       // on the reader's thread

private:
    struct Pad {
        PadInfo i;
        Pads::SwitchSticks sticks;
        Pads::Rate rate;
        int slot = -1;           // XInput's
        quint32 packet = 0;
        int longest = 0, outLength = 0;
        QString path;
        QByteArray preparsed;
        void *file = nullptr;    // to write to it
        bool asked = false;      // a Switch controller: to send everything
        qint64 rumbleUntil = 0, opened = 0;
    };
    friend struct PadProc;
    void run();
    void input(void *rawInputHandle);
    void poll(qint64 now);
    void list();                 // what's connected
    Pad *open(quint64 handle);
    void state(Pad &p, const Pads::State &s, qint64 us);
    void gone(quint64 key);
    void shout();
    void wakeSwitch(Pad &p);
    void setRumble(Pad &p, double strong, double weak);
    bool described(Pad &p, const QByteArray &report, Pads::State *s);
    static void closePad(Pad &p);

    Devices *m_devices;
    mutable QMutex m_lock;
    QHash<quint64, Pad> m_pads;  // by raw input's handle; 1 + slot for XInput's
    int m_next = 1;
    quint32 m_all = 0;
    std::thread m_thread;
    std::atomic<int> m_users{0}, m_fast{0};
    std::atomic<bool> m_quit{false}, m_relist{true};
    void *m_wake;
    void *m_window = nullptr;
    qint64 m_slotNext[4] = {};
};
Q_DECLARE_METATYPE(PadPress)
