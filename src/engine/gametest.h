// Finds out how fast a game takes input. Two ways:
// "look": nothing is pressed. How often the game draws, and how often it asks Windows for input, gives an estimate.
// A test: a key is pressed in the game, faster and faster, and the screen shows how many presses arrived. The key
// either goes round (inventory open and closed, the next weapon), or there is a second key that undoes it.
// Everything comes from outside: Windows' screen, messages and input. Nothing is put into the game or read from it.
#pragma once
#include <QObject>
#include <QRect>
#include <QVector>
#include <atomic>
#include <functional>
#include <thread>

#include "core/frames.h"
#include "core/model.h"
#include "engine/winutil.h"

class Engine;

// A picture of the game, made small: three bytes per cell, the average colour of a few pixels.
struct Shot {
    int w = 0, h = 0;
    QVector<quint8> px;
};

// The game, as the test sees it.
class GamePort {
public:
    virtual ~GamePort() = default;
    virtual void key(bool back, bool down) = 0;  // the key, or the one that undoes it
    virtual bool waitUntil(qint64 us) = 0;       // false: it has to stop
    virtual qint64 now() = 0;
    virtual const Shot &shot() = 0;
    virtual void region(const QRect &cells) = 0; // only this part has to be up to date from now on
};

struct GameLook {
    int frameMed = 0, frame95 = 0;               // microseconds between two pictures; 0: couldn't be told
    int pumpMed = 0, pump95 = 0;                 // and until the game asks for messages again; 0: it answers at once
    int usual() const { return pumpMed > 0 ? pumpMed : frameMed; }
    int slow() const { return qMax(frame95, pump95); }
    static GameLook from(QVector<int> frames, QVector<int> pumps);
    int estimate() const;                        // how long a key has to be down, or up; 0: no idea
};

struct GameFound {
    int hold = 0, gap = 0;                       // microseconds
    int lag = 0;                                 // ms until a press shows
    int steps = 0;                               // how many different pictures the key makes
    bool round = false, perFrame = false;        // perFrame: the game looks at the keys once per picture
    int limit = 0;                               // microseconds: faster than this couldn't be tested with this key; 0: none
};

// The test itself. Doesn't know about Windows, so that it can be tried on made-up games.
class GameProbe {
public:
    using Progress = std::function<void(int percent, const QString &what)>;
    GameProbe(GamePort &p, bool hasBack, const GameLook &look, const Progress &progress) : m_p(p), m_back(hasBack), m_look(look), m_progress(progress) {}
    QString run(GameFound *f);                   // "": found; else why not
    static int safe(int us) { return us < 2500 ? us : int(us * 1.06) + 500; }
    QString log;                                 // what was tried

private:
    struct State {
        QVector<quint8> lo, hi;
    };
    struct Halt {
        QString why;
    };
    struct Seen {
        int state;
        qint64 changed;
    };
    void wait(qint64 us);
    void press(bool back, qint64 hold);
    State collect(int shots, qint64 every);
    void settle();
    int changed(const Shot &a, const Shot &b) const;
    void learn();
    int classify(const Shot &s) const;
    Seen watch(qint64 quiet, qint64 most);
    void toStart();
    enum Verdict { Right, Wrong, Unclear };
    Verdict burst(int n, int hold, int gap, int jitterHold, int jitterGap);
    bool good(int hold, int gap, int bursts, int jitterHold, int jitterGap, int atLeastUs);
    int bursts() const { return !m_round ? 3 : m_n == 2 ? 5 : m_n <= 4 ? 4 : 3; }
    int floorUs() const { return m_round ? 0 : 5000; }
    void step(int percent, const QString &what);

    GamePort &m_p;
    bool m_back;
    GameLook m_look;
    Progress m_progress;
    int m_noise = 0;
    QVector<State> m_states;
    QVector<int> m_cells;                        // those that tell the states apart
    QVector<QVector<int>> m_sep;
    int m_n = 0, m_cur = 0, m_unclear = 0;
    bool m_round = false;
    qint64 m_lag = 0;
    quint32 m_seed = 0x2545f491;
    int rnd(int n);
};

struct GameScan {
    Win::Hwnd window = 0;
    QString way = QStringLiteral("look");        // "rate" (only the frame rate), "look", "round", "undo"
    Keys::Code key = 0, back = 0;
    int seconds = 3;                             // before it begins
};

class GameTest : public QObject {
    Q_OBJECT
public:
    explicit GameTest(Engine *e, QObject *parent = nullptr);
    ~GameTest() override;
    void start(const GameScan &s);
    void cancel() { m_stop = true; }
    bool running() const { return m_running; }
    static QString problem(Engine *e, const GameScan &s);  // why it can't be scanned; "": it can
    static bool usableKey(Keys::Code c);

signals:
    void said(const QString &text, int ms);      // to be shown on the screen
    void hush();                                 // and nothing may be in front of the game from now on
    void progress(int percent, const QString &what);
    void finished(const GameSpeed &g, const QString &error, const QString &note);

private:
    void work();
    Engine *m_e;
    GameScan m_s;
    GameSpeed m_known;
    std::thread m_thread;
    std::atomic<bool> m_stop{false}, m_running{false};
};
Q_DECLARE_METATYPE(GameSpeed)
