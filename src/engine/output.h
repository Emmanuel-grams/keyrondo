// Sends keyboard and mouse input.
#pragma once
#include <QPoint>
#include <QSet>
#include <QString>

#include "core/keys.h"
#include "engine/clock.h"

// Marks everything Keyrondo sends, so its own hooks can leave it alone.
constexpr quintptr EG_SIGNATURE = 0xE6ACC0DE;

// One thing to send.
struct OutEv {
    enum Type : quint8 { Key, Button, Wheel, MoveTo, MoveBy, Text } type;
    bool down = false;
    Keys::Code code = 0;  // Text: a UTF-16 unit
    int x = 0, y = 0;
};

struct Output {
    virtual ~Output() = default;
    virtual void send(const OutEv *e, int n);  // in one go, where that's possible
    virtual void key(Keys::Code c, bool down) = 0;
    virtual void button(Keys::Code c, bool down) = 0;
    virtual void wheel(int dx, int dy) = 0;  // 120 per notch
    virtual void moveTo(int x, int y) = 0;   // physical pixels, whole desktop
    virtual void moveBy(int dx, int dy) = 0;
    virtual void text(const QString &s) = 0;
    virtual QPoint cursor() = 0;

    // key or mouse button, whichever the code is
    void press(Keys::Code c, bool down) {
        if (Keys::kind(c) == Keys::Mouse) button(c, down);
        else key(c, down);
    }
};

class WinOutput : public Output {
public:
    void send(const OutEv *e, int n) override;
    void key(Keys::Code c, bool down) override;
    void button(Keys::Code c, bool down) override;
    void wheel(int dx, int dy) override;
    void moveTo(int x, int y) override;
    void moveBy(int dx, int dy) override;
    void text(const QString &s) override;
    QPoint cursor() override;
    static void maskModifier();  // keeps a lone Win / Alt press from opening a menu
    static bool scanCodesOnly;
};

// To one window in the background, as window messages: it doesn't have to be in front, and the keyboard and the pointer
// stay the user's. Programs that read the keyboard or the mouse directly (most games) get nothing. Any thread.
// stop: the run's, so that waiting for a slow window never holds a stop up.
class PostOutput : public Output {
public:
    explicit PostOutput(quintptr hwnd, const Clock::Signal *stop = nullptr);
    bool gone() const { return m_gone; }  // the window was closed
    void key(Keys::Code c, bool down) override;
    void button(Keys::Code c, bool down) override;
    void wheel(int dx, int dy) override;
    void moveTo(int x, int y) override;
    void moveBy(int dx, int dy) override { moveTo(m_at.x() + dx, m_at.y() + dy); }
    void text(const QString &s) override;
    QPoint cursor() override { return m_at; }  // its own pointer, on the screen; it begins in the middle of the window

private:
    bool post(quintptr to, unsigned msg, quintptr w, qintptr l);
    void keepUp(quintptr to);            // until that window has taken what came before
    const Clock::Signal *m_stop;
    quintptr focus();                    // what takes keys in it
    quintptr under(QPoint *client);      // the child window at the pointer, and where that is in it
    quintptr mouseKeys() const;          // MK_ flags
    quintptr m_hwnd, m_focus = 0, m_capture = 0;
    qint64 m_focusAt = 0;
    QPoint m_at;
    quint32 m_buttons = 0;               // MK_ flags of the buttons it holds
    bool m_shift = false, m_ctrl = false, m_alt = false, m_gone = false;
    unsigned m_lastMsg = 0;              // for double clicks
    quintptr m_lastWnd = 0;
    QPoint m_lastAt;
    qint64 m_lastTime = 0;
};

// What the game in front can take: microseconds a key has to stay down, and up.
struct GameLimit {
    int hold = 0, gap = 0;
    bool on() const { return hold + gap > 0; }
};

// Asked before every single input while a game's limit applies.
struct Pace {
    virtual ~Pace() = default;
    virtual bool on() = 0;
    virtual bool wait(const OutEv &e) = 0;  // until it may be sent; false: stopped
    virtual void sent(const OutEv &e) = 0;
};

// Collects what a macro sends at maximum speed, so that it goes out in as few calls as possible. Off: passes it on.
class Batch : public Output {
public:
    explicit Batch(Output &real) : m_real(&real) {}
    void setReal(Output &real) { m_real = &real; }
    void setOn(bool on, int limit) { m_on = on, m_limit = limit; }
    bool on() const { return m_on; }
    void setPace(Pace *p) { m_pace = p; }
    bool full() const { return m_ev.size() >= (m_pace && m_pace->on() ? 1 : m_limit); }
    qint64 total() const { return m_total + m_ev.size(); }
    int flush();  // how many were sent
    void drop();
    void add(const QVector<OutEv> &ev) { m_ev += ev; }
    void send(const OutEv *e, int n) override;
    void key(Keys::Code c, bool down) override { put({OutEv::Key, down, c}); }
    void button(Keys::Code c, bool down) override { put({OutEv::Button, down, c}); }
    void wheel(int dx, int dy) override { put({OutEv::Wheel, true, 0, dx, dy}); }
    void moveTo(int x, int y) override { put({OutEv::MoveTo, true, 0, x, y}); }
    void moveBy(int dx, int dy) override { put({OutEv::MoveBy, true, 0, dx, dy}); }
    void text(const QString &s) override;
    QPoint cursor() override {
        flush();
        return m_real->cursor();
    }

private:
    void put(const OutEv &e);
    void paced(const OutEv &e);
    void onlyReleases();
    Output *m_real;
    Pace *m_pace = nullptr;
    bool m_on = false;
    int m_limit = 256;
    qint64 m_total = 0;
    QVector<OutEv> m_ev;
};
