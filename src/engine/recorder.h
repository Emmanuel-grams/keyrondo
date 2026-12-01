// Turns what the user does into actions.
#pragma once
#include <QMutex>
#include <QObject>
#include <QPointF>
#include <QSet>

#include "core/model.h"
#include "engine/hook.h"

class Engine;

struct RecordOptions {
    enum Delays { Exact, Fixed, None } delays = Exact;
    int fixedMs = 50;
    enum Moves { NoMoves, Clicks, Path, RawMoves } moves = Clicks;
    bool window = false;     // positions measured from the window
    bool simplify = true;    // press + release become one action
    bool text = false;       // typing becomes text
    bool frames = false;     // a new macro is timed in frames
    bool keyboard = true, mouse = true;
    int countdown = 3;
    QStringList devices;     // only from these; empty: from all
    QJsonObject toJson() const;
    static RecordOptions fromJson(const QJsonObject &o);
};

struct Recorded {
    HookEvent e;
    QString text;            // what a key typed
    QPoint origin;           // of the window in front
};

class Recorder : public QObject {
    Q_OBJECT
public:
    explicit Recorder(Engine *e);
    void start(const RecordOptions &o);
    Actions stop();
    bool active() const { return m_active; }
    int count() const;
    qint64 elapsedMs() const;

    static Actions build(const QVector<Recorded> &events, const RecordOptions &o);
    static QVector<QPointF> simplify(const QVector<QPointF> &pts, double eps, QVector<int> *kept);

signals:
    void changed();

private:
    void take(const HookEvent &e);
    Engine *m_e;
    RecordOptions m_o;
    bool m_active = false;
    qint64 m_started = 0;
    mutable QMutex m_lock;
    QVector<Recorded> m_events;
    QSet<Keys::Code> m_ignored;
    int m_mouse = -1;        // the device that moves the pointer
    QMetaObject::Connection m_conn;
};
