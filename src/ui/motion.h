// How things move: the durations and curves of Windows 11, and the few kinds of transition Keyrondo is made of.
// From Freepad (the same author, GPL-3.0).
//
// What they have in common: they say where something comes from or goes to; nothing waits for them (a key, a click or the
// wheel ends them at once, and what is underneath is already the new state); with Movement set to Less, or Windows'
// animation effects off, there are none. Nothing ticks while nothing moves.
#pragma once
#include <QList>
#include <QPixmap>
#include <QPointer>
#include <QVariantAnimation>
#include <QWidget>
#include <functional>

class QAbstractButton;
class QStackedWidget;
class QTabBar;
class QTabWidget;
class QTimer;

namespace Motion {
// milliseconds
inline constexpr int FASTER = 83;   // fades, states of controls
inline constexpr int FAST = 167;    // small things, and everything that leaves
inline constexpr int NORMAL = 250;  // panels, things that move from place to place
inline constexpr int SLOW = 333;    // the largest

enum class Ease {
    Enter,  // 0,0,0,1: comes in quickly and settles
    Move,   // .55,.55,0,1: from one place to another
    Exit,   // 1,0,1,1: gets out of the way
    Fade    // even
};
double eased(Ease e, double t);

bool on();              // Windows and the person want it; tests (EG_SILENT) are still unless forced
int ms(int usual);
void force(int state);  // for tests: 1 on, 0 off, -1 as it is set
int running();          // how many transitions there are right now

// What moves gets a tick for each frame of the screen. When the app was held up, it goes on from where it was instead of
// making up for it with a jump.
class Moving {
public:
    virtual ~Moving();
    bool running() const { return m_on; }

protected:
    void begin(int ms);
    void halt();
    virtual void step(double t) = 0;  // even, 0 to 1
    virtual void done() = 0;

private:
    friend class Driver;
    bool m_on = false;
    double m_spent = 0, m_whole = 1;
};

// A number that gets somewhere. Sent elsewhere on its way, it goes on from where it is.
class Value : public QObject, public Moving {
    Q_OBJECT
public:
    Value(QWidget *of, std::function<void()> changed, double start = 0);
    void to(double end, int ms = FAST, Ease e = Ease::Enter);
    void set(double v);
    double now() const { return m_now; }
    double end() const { return m_end; }
    std::function<void()> finished;

private:
    void step(double t) override;
    void done() override;
    QPointer<QWidget> m_of;
    std::function<void()> m_changed;
    Ease m_ease = Ease::Enter;
    double m_start, m_end, m_now;
};

// Pictures in front of a part of the window, from what was there to what is there.
class Stage : public QWidget, public Moving {
    Q_OBJECT
public:
    using Draw = std::function<void(QPainter &p, const QPixmap &from, const QPixmap &to, double t)>;  // t is even, 0 to 1
    Stage(QWidget *over, const QPixmap &from);
    void play(const Draw &draw, int ms);
    void finish();
    QWidget *over() const { return m_over; }
    static Stage *on(QWidget *over);  // the one in front of it
    static void finishAll();

protected:
    void paintEvent(QPaintEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void step(double t) override {
        m_t = t;
        update();
    }
    void done() override { finish(); }
    QPointer<QWidget> m_over;
    QPixmap m_from, m_to;
    Draw m_draw;
    qint64 m_born;
    double m_t = 0;
};

enum class Way {
    Fade,
    Up,     // a page comes up a little
    Left,   // the next one comes from the right
    Right,  // the one before
};

// Make one before something changes, play it afterwards.
class Change {
public:
    explicit Change(QWidget *over, bool wanted = true);
    ~Change();
    void play(Way w, int ms = FAST);
    // a panel of `over` comes in from an edge or leaves over it; `panel` is where it is while it's there
    void panel(Qt::Edge edge, const std::function<QRect()> &panel, bool in);
    void play(const Stage::Draw &draw, int ms);
    bool wanted() const { return !m_from.isNull(); }

private:
    QPointer<QWidget> m_over;
    QPixmap m_from;
};

void switchTo(QStackedWidget *stack, int index, Way w);
// the pages of a QTabWidget come up a little when a tab is chosen
void tabs(QTabWidget *t);
// parts of a page come up one after the other
void cascade(QWidget *page, const QList<QWidget *> &parts);
// the start of the app, after Lyrelight's title (opening.cpp): its icon comes together out of its parts and its name
// appears, then the window opens from a beam of light; about two seconds, and a key or a click ends it
void welcome(QWidget *window, const QString &name);
// For what follows something live (a clock, the pointer, a controller): the timer ticks once for each picture the screen
// shows, precisely, as animations do. Anything slower moves in visible jumps. Called before each start(), as the window
// may be on another screen by then.
void everyFrame(QTimer &t, const QWidget *w = nullptr);
// a menu or a pop-up: it fades in, and drops into its place
void popIn(QWidget *popup, int drop = 6);
// for every button, field, menu and list of the app: fades when pointed at or pressed, menus that drop in, the wheel glides
void install();

// The chosen tab's line: it slides from tab to tab.
class TabLine : public QWidget {
    Q_OBJECT
public:
    explicit TabLine(QTabBar *bar);
    void snap();  // at once under the chosen tab: other tabs came, it didn't move from one to another

protected:
    void paintEvent(QPaintEvent *) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    QRectF target() const;
    QTabBar *m_bar;
    QRectF m_from, m_to;
    int m_tab = -1;
    Value m_t;
};

// One of a few buttons side by side is chosen: a lighter pill under it, sliding to the next one.
class Pill : public QObject {
    Q_OBJECT
public:
    Pill(QWidget *row, const QList<QAbstractButton *> &buttons);

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    QRectF rectOf(QAbstractButton *b) const;
    QWidget *m_row;
    QList<QAbstractButton *> m_buttons;
    QPointer<QAbstractButton> m_cur;
    QRectF m_from, m_to;
    Value m_t;
};
}  // namespace Motion
