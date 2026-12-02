// Keys and buttons as they come, cleaned: a chain of stages, each of which may hold back, let go, wait or pass on.
// Runs on the hook's thread; its clock comes from outside, so that tests can make their own.
#pragma once
#include <functional>
#include <memory>
#include <QHash>

#include "assist/core.h"

namespace Assist {

class KeyFilter;

// Where a stage puts what it lets out: into the next stage.
class Out {
public:
    Out(KeyFilter *f, int next) : m_f(f), m_next(next) {}
    void operator()(const Ev &e) const;
    void note(Why w, Code a, Code b = 0, int n = 0, qint64 us = 0) const;

private:
    KeyFilter *m_f;
    int m_next;
};

class Stage {
public:
    virtual ~Stage() = default;
    void in(const Ev &e, const Out &o);
    virtual qint64 due() const { return 0; }            // when tick() wants to be called; 0: no need
    virtual void tick(qint64, const Out &) {}
    virtual void flush(qint64 us, const Out &o);        // lets go of everything it holds, at once
    bool isDown(Code c) const { return m_out.contains(c); }

protected:
    virtual void on(const Ev &e, const Out &o) = 0;
    void put(const Out &o, Ev e, bool orig = false);   // orig: the event as it came, right now
    bool mine(Code c) const { return m_keys.isEmpty() ? Keys::kind(c) == Keys::Keyboard : m_keys.contains(c); }
    QSet<Code> m_keys;                                  // the keys it's for; empty: every key of the keyboard
    QHash<Code, qint64> m_out;                          // down after this stage, since when

private:
    friend class KeyFilter;
};

class KeyFilter {
public:
    KeyFilter() = default;
    // the stages a profile's features ask for, in the order they work in
    static std::unique_ptr<KeyFilter> make(const Features &f, QStringList *problems = nullptr);
    // the controller's buttons: double presses, SOCD, toggles
    static std::unique_ptr<KeyFilter> makePad(const Features &f, QStringList *problems = nullptr);
    void add(std::unique_ptr<Stage> s) { m_st.push_back(std::move(s)); }
    bool empty() const { return m_st.empty(); }

    // In: one event. Out: what goes on, in order; the incoming one is among them with orig set when it goes on unchanged.
    QVector<Ev> feed(const Ev &e);
    QVector<Ev> tick(qint64 us);
    QVector<Ev> flush(qint64 us);       // everything held is let go
    qint64 due() const;

    // Everything passes unchanged while this is held.
    void setLetThrough(Code c) { m_through = c; }
    // For the stage that leaves out clicks while moving fast: px per ms now.
    std::function<double()> pointerSpeed;
    std::function<void(const Note &)> noted;
    // Where a scan code is on the user's layout: the key it is. Tests and Windows set it; 0: unknown.
    std::function<Code(quint32 scan)> keyAt;
    QSet<Code> downNow() const;         // after every stage

private:
    friend class Out;
    void at(int i, const Ev &e);
    std::vector<std::unique_ptr<Stage>> m_st;
    QVector<Ev> m_res;
    QSet<Code> m_held;                  // as it went out
    Code m_through = 0;
    bool m_open = false;                // the let-through key is held
};
}  // namespace Assist
