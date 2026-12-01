// Finds out how fast this PC takes input: a small window of Keyrondo's own comes to the front, gets more and more of a
// key that means nothing, and counts what arrives. The fastest speed at which nothing is lost or late is the cap.
#pragma once
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <atomic>
#include <thread>

class Engine;

struct SpeedProfile {
    // inputs per call, microseconds between two calls, inputs per second
    int batch = 32, breather = 300, rate = 0;                      // with the keyboard hook in
    int lightBatch = 16, lightBreather = 500, lightRate = 0;       // and out
    qint64 when = 0;                                               // seconds since 1970
    QString machine;
    bool valid() const { return rate > 0; }
    QJsonObject toJson() const;
    static SpeedProfile fromJson(const QJsonObject &o);
    static QString thisMachine();                                  // changes with the PC, its processor and Windows
};
Q_DECLARE_METATYPE(SpeedProfile)

// One measurement, and what to make of it (for tests too).
struct SpeedSample {
    qint64 sent = 0, arrived = 0, late = 0, lost = 0;  // late: not there yet when the sending stopped
    double seconds = 0;
    double rate() const { return seconds > 0 ? double(sent - late) / seconds : 0; }
    // nothing lost, and what's on its way wasn't sent longer ago than 15 ms
    double mayBeLate(int batch) const { return qMax(double(qMax(3 * batch, 48)), rate() * 0.015); }
    bool clean(int batch) const { return sent > 0 && lost == 0 && double(late) <= mayBeLate(batch); }
    bool close(int batch) const { return lost == 0 && double(late) <= 4 * mayBeLate(batch); }  // worth a second try
    bool hopeless() const { return double(late + lost) > 0.6 * double(sent); }
};
int capOf(double rate);  // a little below, and round

class SpeedTest : public QObject {
    Q_OBJECT
public:
    explicit SpeedTest(Engine *e, QObject *parent = nullptr);
    ~SpeedTest() override;
    void start();
    void cancel() { m_stop = true; }
    bool running() const { return m_running; }

    // Finds the best setting with a measuring function. Pure: no window, no input.
    using Measure = std::function<SpeedSample(int batch, int breather, int ms)>;
    static bool search(const QVector<int> &batches, const Measure &m, const std::atomic<bool> &stop, int *batch, int *breather, double *rate, const std::function<void()> &step);

signals:
    void progress(int percent, const QString &what);
    void finished(const SpeedProfile &p, const QString &error);

private:
    void work();
    Engine *m_e;
    std::thread m_thread;
    std::atomic<bool> m_stop{false}, m_running{false};
};
