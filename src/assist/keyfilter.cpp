#include "assist/keyfilter.h"

#include <optional>

namespace Assist {

static Code K(quint32 vk) { return Keys::make(Keys::Keyboard, vk); }
static const Code LShift = K(0xA0), RShift = K(0xA1), CapsLock = K(0x14), Space = K(0x20);

void Out::operator()(const Ev &e) const { m_f->at(m_next, e); }
void Out::note(Why w, Code a, Code b, int n, qint64 us) const {
    if (m_f->noted) m_f->noted({us, w, a, b, n});
}

void Stage::in(const Ev &e, const Out &o) { on(e, o); }

void Stage::put(const Out &o, Ev e, bool orig) {
    e.orig = orig && e.orig;
    if (!e.repeat) {
        if (e.down) m_out.insert(e.c, e.us);
        else m_out.remove(e.c);
    }
    o(e);
}

void Stage::flush(qint64 us, const Out &o) {
    const QList<Code> held = m_out.keys();
    for (const Code c : held) put(o, {c, false, us});
}

namespace {
// Repeats go on while the key is down after this stage.
class Plain : public Stage {
protected:
    bool repeat(const Ev &e, const Out &o) {
        if (!e.repeat) return false;
        if (isDown(e.c)) put(o, e, true);
        return true;
    }
};

// ---------------------------------------------------------------------------------------------------- keys off
class Blocked : public Plain {
public:
    Blocked(QVector<Keys::Combo> c, QVector<Code> w) : m_combos(std::move(c)) {
        for (Code x : w) m_while.insert(x);
    }

protected:
    void on(const Ev &e, const Out &o) override {
        if (e.down) m_phys.insert(e.c);
        else m_phys.remove(e.c);
        if (repeat(e, o)) return;
        if (!e.down) {
            if (!m_eaten.remove(e.c)) put(o, e, true);
            return;
        }
        quint8 mods = 0;
        bool when = m_while.isEmpty();
        for (const Code c : std::as_const(m_phys)) {
            if (c != e.c) mods |= Keys::modOf(c);
            when |= m_while.contains(c);
        }
        for (const Keys::Combo &k : std::as_const(m_combos))
            if (when && k.code == e.c && (k.mods & mods) == k.mods) {
                m_eaten.insert(e.c);
                o.note(Why::Blocked, e.c, 0, 0, e.us);
                return;
            }
        put(o, e, true);
    }

private:
    QVector<Keys::Combo> m_combos;
    QSet<Code> m_while, m_phys, m_eaten;
};

// ---------------------------------------------------------------------------------------------------- brushes
class Slow : public Plain {
public:
    Slow(QVector<Code> keys, int ms) : m_ms(ms) {
        for (Code c : keys) m_keys.insert(c);
    }
    qint64 due() const override {
        qint64 d = 0;
        for (auto it = m_pend.constBegin(); it != m_pend.constEnd(); ++it) d = d ? qMin(d, it.value() + m_ms * 1000ll) : it.value() + m_ms * 1000ll;
        return d;
    }
    void tick(qint64 us, const Out &o) override {
        for (auto it = m_pend.begin(); it != m_pend.end();)
            if (it.value() + m_ms * 1000ll <= us) {
                const Code c = it.key();
                it = m_pend.erase(it);
                put(o, {c, true, us});
            } else ++it;
    }
    void flush(qint64 us, const Out &o) override {
        m_pend.clear();
        Stage::flush(us, o);
    }

protected:
    void on(const Ev &e, const Out &o) override {
        if (!mine(e.c)) return put(o, e, true);
        if (repeat(e, o)) return;
        if (e.down) {
            m_pend.insert(e.c, e.us);
            return;
        }
        if (m_pend.contains(e.c)) {
            o.note(Why::Slow, e.c, 0, int((e.us - m_pend.take(e.c)) / 1000), e.us);
            return;
        }
        put(o, e, true);
    }

private:
    int m_ms;
    QHash<Code, qint64> m_pend;
};

// ---------------------------------------------------------------------------------------------------- double presses
class Bounce : public Plain {
public:
    Bounce(QVector<Code> keys, int ms) : m_ms(ms) {
        for (Code c : keys) m_keys.insert(c);
    }

protected:
    void on(const Ev &e, const Out &o) override {
        if (!mine(e.c) || Keys::isWheel(e.c)) return put(o, e, true);
        if (repeat(e, o)) return;
        if (e.down) {
            const auto up = m_lastUp.constFind(e.c);
            if (up != m_lastUp.constEnd() && e.us - *up < m_ms * 1000ll) {
                m_eaten.insert(e.c);
                o.note(Why::Bounce, e.c, 0, int((e.us - *up) / 1000), e.us);
                return;
            }
            return put(o, e, true);
        }
        m_lastUp.insert(e.c, e.us);
        if (!m_eaten.remove(e.c)) put(o, e, true);
    }

private:
    int m_ms;
    QHash<Code, qint64> m_lastUp;
    QSet<Code> m_eaten;
};

// ---------------------------------------------------------------------------------------------------- held through gaps
class Through : public Plain {
public:
    Through(QVector<Code> keys, int ms) : m_ms(ms) {
        for (Code c : keys) m_keys.insert(c);
    }
    qint64 due() const override {
        qint64 d = 0;
        for (const qint64 u : m_up) d = d ? qMin(d, u + m_ms * 1000ll) : u + m_ms * 1000ll;
        return d;
    }
    void tick(qint64 us, const Out &o) override {
        for (auto it = m_up.begin(); it != m_up.end();)
            if (it.value() + m_ms * 1000ll <= us) {
                const Code c = it.key();
                it = m_up.erase(it);
                put(o, {c, false, us});
            } else ++it;
    }
    void flush(qint64 us, const Out &o) override {
        m_up.clear();
        Stage::flush(us, o);
    }

protected:
    void on(const Ev &e, const Out &o) override {
        if (!mine(e.c) || Keys::isWheel(e.c)) return put(o, e, true);
        if (repeat(e, o)) return;
        if (!e.down) {
            if (isDown(e.c)) m_up.insert(e.c, e.us);
            else put(o, e, true);
            return;
        }
        const auto up = m_up.constFind(e.c);
        if (up != m_up.constEnd()) {
            o.note(Why::Through, e.c, 0, int((e.us - *up) / 1000), e.us);
            m_up.remove(e.c);
            return;
        }
        put(o, e, true);
    }

private:
    int m_ms;
    QHash<Code, qint64> m_up;
};

// ---------------------------------------------------------------------------------------------------- steady clicks
class Clicks : public Plain {
public:
    Clicks(bool second, double fast, const KeyFilter *f) : m_second(second), m_fast(fast), m_f(f) {}

protected:
    void on(const Ev &e, const Out &o) override {
        const bool button = Keys::kind(e.c) == Keys::Mouse && !Keys::isWheel(e.c);
        if (!button) return put(o, e, true);
        if (repeat(e, o)) return;
        if (!e.down) {
            if (!m_eaten.remove(e.c)) put(o, e, true);
            return;
        }
        if (m_second)
            for (auto it = m_out.constBegin(); it != m_out.constEnd(); ++it)
                if (Keys::kind(it.key()) == Keys::Mouse && it.key() != e.c) {
                    m_eaten.insert(e.c);
                    o.note(Why::SecondButton, e.c, it.key(), 0, e.us);
                    return;
                }
        if (m_fast > 0 && m_f->pointerSpeed && m_f->pointerSpeed() > m_fast) {
            m_eaten.insert(e.c);
            o.note(Why::FastClick, e.c, 0, 0, e.us);
            return;
        }
        put(o, e, true);
    }

private:
    bool m_second;
    double m_fast;
    const KeyFilter *m_f;
    QSet<Code> m_eaten;
};

// ---------------------------------------------------------------------------------------------------- same place on every layout
class PlaceStage : public Stage {
protected:
    void on(const Ev &e, const Out &o) override {
        if (Keys::kind(e.c) != Keys::Keyboard) return put(o, e, true);
        Ev x = e;
        if (e.down && !e.repeat) {
            const Code to = e.scan && !(e.scan & 0x100) ? usAt(e.scan) : 0;
            x.c = to ? to : e.c;
            m_sent.insert(e.c, x.c);
            if (x.c != e.c && !m_said.contains(e.c)) {
                m_said.insert(e.c);
                o.note(Why::Place, e.c, x.c, 0, e.us);
            }
        } else x.c = e.down ? m_sent.value(e.c, e.c) : m_sent.take(e.c);
        if (!x.c) x.c = e.c;
        put(o, x, x.c == e.c);
    }

private:
    QHash<Code, Code> m_sent;
    QSet<Code> m_said;
};

// ---------------------------------------------------------------------------------------------------- one-handed keyboard
class OneHand : public Stage {
public:
    OneHand(bool left, const KeyFilter *f) : m_left(left), m_f(f) {}

protected:
    void on(const Ev &e, const Out &o) override {
        if (e.c == Space) {
            if (e.repeat) return;
            if (e.down) {
                m_space = true;
                m_used = false;
                return;
            }
            if (!m_space) return put(o, e, true);  // pressed before this was on
            m_space = false;
            if (!m_used) {
                put(o, {Space, true, e.us});
                put(o, {Space, false, e.us});
            }
            return;
        }
        if (Keys::kind(e.c) != Keys::Keyboard) return put(o, e, true);
        Ev x = e;
        if (e.down && !e.repeat) {
            x.c = e.c;
            const quint32 s = e.scan & 0x100 ? 0 : e.scan;
            if (m_space && s && leftHalf(s) == m_left) {
                if (const quint32 m = mirrored(s)) {
                    const Code to = m_f->keyAt ? m_f->keyAt(m) : usAt(m);
                    if (to) {
                        x.c = to;
                        x.scan = m;
                        m_used = true;
                        o.note(Why::OneHand, e.c, to, 0, e.us);
                    }
                }
            }
            m_sent.insert(e.c, x.c);
        } else x.c = e.down ? m_sent.value(e.c, e.c) : m_sent.take(e.c);
        if (!x.c) x.c = e.c;
        put(o, x, x.c == e.c);
    }

private:
    bool m_left, m_space = false, m_used = false;
    const KeyFilter *m_f;
    QHash<Code, Code> m_sent;
};

// ---------------------------------------------------------------------------------------------------- tap or hold
class TapHold : public Stage {
public:
    TapHold(QHash<Code, Code> mods, int hold, int guard) : m_mod(std::move(mods)), m_hold(hold), m_guard(guard) {}
    qint64 due() const override { return m_p ? m_p->at + m_hold * 1000ll : 0; }
    void tick(qint64 us, const Out &o) override {
        if (m_p && m_p->at + m_hold * 1000ll <= us) hold(us, o);
    }
    void flush(qint64 us, const Out &o) override {
        m_p.reset();
        m_heldAs.clear();
        m_plain.clear();
        Stage::flush(us, o);
    }

protected:
    void on(const Ev &e, const Out &o) override {
        if (m_p) {
            if (e.c == m_p->k) {
                if (e.repeat || e.down) return;
                // a tap: the key, what came meanwhile, and its release
                Pend p = *m_p;
                m_p.reset();
                put(o, {p.k, true, e.us, p.scan});
                for (const Ev &b : std::as_const(p.buf)) put(o, b);
                put(o, {p.k, false, e.us});
                o.note(Why::TapHold, p.k, 0, 0, e.us);
                return;
            }
            if (e.repeat) return;
            m_p->buf.append(e);
            if (!e.down)
                for (const Ev &b : std::as_const(m_p->buf))
                    if (b.c == e.c && b.down) return hold(e.us, o);  // another key pressed and let go while it's held: it's held
            return;
        }
        if (m_mod.contains(e.c)) {
            if (e.repeat) {
                if (m_plain.contains(e.c)) put(o, e, true);
                return;
            }
            if (e.down) {
                if (m_guard && m_lastOther && e.us - m_lastOther < m_guard * 1000ll) {
                    m_plain.insert(e.c);
                    put(o, e, true);
                    return;
                }
                m_p = Pend{e.c, e.us, e.scan, {}};
                return;
            }
            if (m_plain.remove(e.c)) return put(o, e, true);
            const auto h = m_heldAs.constFind(e.c);
            if (h != m_heldAs.constEnd()) {
                const Code m = *h;
                m_heldAs.remove(e.c);
                put(o, {m, false, e.us});
                return;
            }
            return put(o, e, true);  // pressed before this was on
        }
        if (e.down && !e.repeat) m_lastOther = e.us;
        if (e.repeat && !isDown(e.c)) return;
        put(o, e, true);
    }

private:
    struct Pend {
        Code k;
        qint64 at;
        quint32 scan;
        QVector<Ev> buf;
    };
    void hold(qint64 us, const Out &o) {
        Pend p = *m_p;
        m_p.reset();
        const Code m = m_mod.value(p.k);
        m_heldAs.insert(p.k, m);
        put(o, {m, true, us});
        o.note(Why::TapHold, p.k, m, 1, us);
        for (const Ev &b : std::as_const(p.buf)) put(o, b);
    }
    QHash<Code, Code> m_mod;
    int m_hold, m_guard;
    std::optional<Pend> m_p;
    QHash<Code, Code> m_heldAs;
    QSet<Code> m_plain;
    qint64 m_lastOther = 0;
};

// ---------------------------------------------------------------------------------------------------- next key only
class OneShot : public Plain {
public:
    OneShot(QVector<Code> mods, int ms) : m_ms(ms) {
        for (Code c : mods) m_keys.insert(c);
    }
    qint64 due() const override {
        qint64 d = 0;
        for (const qint64 u : m_latched) d = d ? qMin(d, u + m_ms * 1000ll) : u + m_ms * 1000ll;
        return d;
    }
    void tick(qint64 us, const Out &o) override {
        for (auto it = m_latched.begin(); it != m_latched.end();)
            if (it.value() + m_ms * 1000ll <= us) {
                const Code c = it.key();
                it = m_latched.erase(it);
                put(o, {c, false, us});
            } else ++it;
    }
    void flush(qint64 us, const Out &o) override {
        m_latched.clear();
        m_alone.clear();
        m_eatUp.clear();
        Stage::flush(us, o);
    }

protected:
    void on(const Ev &e, const Out &o) override {
        if (repeat(e, o)) return;
        if (m_keys.contains(e.c)) {
            if (e.down) {
                if (m_latched.remove(e.c)) {  // tapped again: off
                    put(o, {e.c, false, e.us});
                    m_eatUp.insert(e.c);
                    return;
                }
                m_alone.insert(e.c, true);
                return put(o, e, true);
            }
            if (m_eatUp.remove(e.c)) return;
            if (m_alone.take(e.c)) {
                m_latched.insert(e.c, e.us);
                o.note(Why::OneShot, e.c, 0, 0, e.us);
                return;
            }
            return put(o, e, true);
        }
        if (!e.down) return put(o, e, true);
        for (auto it = m_alone.begin(); it != m_alone.end(); ++it) it.value() = false;
        put(o, e, true);
        const QList<Code> l = m_latched.keys();
        m_latched.clear();
        for (const Code c : l) put(o, {c, false, e.us});
    }

private:
    int m_ms;
    QHash<Code, bool> m_alone;      // pressed, and no other key since
    QHash<Code, qint64> m_latched;  // counts for the next key
    QSet<Code> m_eatUp;
};

// ---------------------------------------------------------------------------------------------------- capitals for one word
class Caps : public Stage {
public:
    Caps(bool shifts, int ms) : m_shifts(shifts), m_ms(ms) {}
    qint64 due() const override { return m_on ? m_last + m_ms * 1000ll : 0; }
    void tick(qint64 us, const Out &) override {
        if (m_on && m_last + m_ms * 1000ll <= us) m_on = false;
    }

protected:
    void on(const Ev &e, const Out &o) override {
        if (!e.repeat) {
            if (e.down) m_phys.insert(e.c);
            else m_phys.remove(e.c);
        }
        if (!m_shifts && e.c == CapsLock) {
            if (e.down && !e.repeat) {
                m_on = !m_on;
                m_last = e.us;
                m_ate = true;
                if (m_on) o.note(Why::Caps, e.c, 0, 0, e.us);
            }
            if (!e.down && !m_ate) put(o, e, true);  // pressed before this was on
            if (!e.down) m_ate = false;
            return;
        }
        if (m_shifts && e.down && !e.repeat && (e.c == LShift || e.c == RShift) && m_phys.contains(LShift) && m_phys.contains(RShift)) {
            m_on = true;
            m_last = e.us;
            o.note(Why::Caps, e.c, 0, 0, e.us);
            return put(o, e, true);
        }
        if (!m_on || !e.down || Keys::kind(e.c) != Keys::Keyboard) {
            if (e.repeat && !isDown(e.c)) return;
            return put(o, e, true);
        }
        if (isLetter(e.c)) {
            m_last = e.us;
            if (m_phys.contains(LShift) || m_phys.contains(RShift)) return put(o, e, true);
            put(o, {LShift, true, e.us});
            put(o, e, true);
            put(o, {LShift, false, e.us});
            return;
        }
        const quint8 vk = Keys::vk(e.c);
        const bool word = (vk >= '0' && vk <= '9') || vk == 0xBD || vk == 0x08 || isModifier(e.c);
        if (!word) m_on = false;
        else m_last = e.us;
        put(o, e, true);
    }

private:
    bool m_shifts;
    int m_ms;
    bool m_on = false, m_ate = false;
    qint64 m_last = 0;
    QSet<Code> m_phys;
};

// ---------------------------------------------------------------------------------------------------- hold becomes toggle
class Toggle : public Plain {
public:
    Toggle(QVector<Code> keys, int after) : m_after(after) {
        for (Code c : keys) m_keys.insert(c);
    }
    void flush(qint64 us, const Out &o) override {
        m_latched.clear();
        m_eatUp.clear();
        Stage::flush(us, o);
    }

protected:
    void on(const Ev &e, const Out &o) override {
        if (!mine(e.c) || Keys::isWheel(e.c)) return put(o, e, true);
        if (repeat(e, o)) return;
        if (e.down) {
            if (m_latched.remove(e.c)) {
                put(o, {e.c, false, e.us});
                m_eatUp.insert(e.c);
                return;
            }
            return put(o, e, true);
        }
        if (m_eatUp.remove(e.c)) return;
        if (isDown(e.c) && e.us - m_out.value(e.c) >= m_after * 1000ll) {
            m_latched.insert(e.c);
            o.note(Why::Toggle, e.c, 0, 0, e.us);
            return;
        }
        put(o, e, true);
    }

private:
    int m_after;
    QSet<Code> m_latched, m_eatUp;
};

// ---------------------------------------------------------------------------------------------------- toggle becomes hold
class HoldStage : public Stage {
public:
    HoldStage(QVector<Code> keys, int tap) : m_tap(tap) {
        for (Code c : keys) m_keys.insert(c);
    }
    qint64 due() const override {
        qint64 d = 0;
        for (const qint64 u : m_up) d = d ? qMin(d, u) : u;
        return d;
    }
    void tick(qint64 us, const Out &o) override {
        for (auto it = m_up.begin(); it != m_up.end();)
            if (it.value() <= us) {
                const Code c = it.key();
                it = m_up.erase(it);
                put(o, {c, false, us});
            } else ++it;
    }
    void flush(qint64 us, const Out &o) override {
        m_up.clear();
        Stage::flush(us, o);
    }

protected:
    void on(const Ev &e, const Out &o) override {
        if (!mine(e.c)) {
            if (e.repeat && !isDown(e.c)) return;
            return put(o, e, true);
        }
        if (e.repeat) return;
        if (!e.down && !m_seen.remove(e.c)) return put(o, e, true);  // pressed before this was on
        if (e.down) m_seen.insert(e.c);
        if (m_up.remove(e.c)) put(o, {e.c, false, e.us});
        if (e.down) put(o, e, true);
        else {
            put(o, {e.c, true, e.us});
            o.note(Why::Hold, e.c, 0, 0, e.us);
        }
        m_up.insert(e.c, e.us + m_tap * 1000ll);
    }

private:
    int m_tap;
    QHash<Code, qint64> m_up;
    QSet<Code> m_seen;
};

// ---------------------------------------------------------------------------------------------------- pressed together
class Together : public Plain {
public:
    Together(QVector<Code> keys, int ms) : m_ms(ms) {
        for (Code c : keys) m_keys.insert(c);
    }
    qint64 due() const override { return m_p ? m_p->us + m_ms * 1000ll : 0; }
    void tick(qint64 us, const Out &o) override {
        if (m_p && m_p->us + m_ms * 1000ll <= us) {
            Ev p = *m_p;
            m_p.reset();
            p.us = us;
            put(o, p);
        }
    }
    void flush(qint64 us, const Out &o) override {
        m_p.reset();
        Stage::flush(us, o);
    }

protected:
    void on(const Ev &e, const Out &o) override {
        if (e.repeat) {
            if (m_p && m_p->c == e.c) return;
            repeat(e, o);
            return;
        }
        if (!m_keys.contains(e.c)) {
            if (m_p && e.down) {  // in the order they came
                Ev p = *m_p;
                m_p.reset();
                put(o, p);
            }
            return put(o, e, true);
        }
        if (e.down) {
            if (m_p && m_p->c != e.c) {
                Ev p = *m_p;
                m_p.reset();
                o.note(Why::Together, p.c, e.c, int((e.us - p.us) / 1000), e.us);
                put(o, p);
                return put(o, e, true);
            }
            if (!m_p) m_p = e;
            return;
        }
        if (m_p && m_p->c == e.c) {
            Ev p = *m_p;
            m_p.reset();
            put(o, p);
            put(o, e);
            return;
        }
        put(o, e, true);
    }

private:
    int m_ms;
    std::optional<Ev> m_p;
};

// ---------------------------------------------------------------------------------------------------- overlap keys
class Overlap : public Plain {
public:
    Overlap(bool nb, int ms) : m_nb(nb), m_ms(ms) {}

protected:
    void on(const Ev &e, const Out &o) override {
        if (Keys::kind(e.c) != Keys::Keyboard || isModifier(e.c)) return put(o, e, true);
        if (repeat(e, o)) return;
        if (!e.down) {
            if (!m_eaten.remove(e.c)) put(o, e, true);
            return;
        }
        for (auto it = m_out.constBegin(); it != m_out.constEnd(); ++it)
            if (it.key() != e.c && !isModifier(it.key()) && Keys::kind(it.key()) == Keys::Keyboard && e.us - it.value() < m_ms * 1000ll &&
                (!m_nb || neighbours(m_scan.value(it.key()), e.scan))) {
                m_eaten.insert(e.c);
                o.note(Why::Overlap, e.c, it.key(), 0, e.us);
                return;
            }
        m_scan.insert(e.c, e.scan);
        put(o, e, true);
    }

private:
    bool m_nb;
    int m_ms;
    QSet<Code> m_eaten;
    QHash<Code, quint32> m_scan;
};

// ---------------------------------------------------------------------------------------------------- SOCD and groups
class Group : public Plain {
public:
    enum Mode { Last, First, Neutral, A, B, Order };
    Group(QVector<Code> mem, Mode m, bool back, int gap, Why why) : m_mem(std::move(mem)), m_mode(m), m_back(back), m_gap(gap), m_why(why) {}
    qint64 due() const override { return m_pend ? m_pend->us : 0; }
    void tick(qint64 us, const Out &o) override {
        if (m_pend && m_pend->us <= us) {
            Ev p = *m_pend;
            m_pend.reset();
            put(o, p);
        }
    }
    void flush(qint64 us, const Out &o) override {
        m_pend.reset();
        m_spent.clear();
        Stage::flush(us, o);
    }

protected:
    Code wanted() const {
        QVector<Code> p;
        for (const Code c : m_mem)
            if (m_phys.contains(c) && !m_spent.contains(c)) p.append(c);
        if (p.isEmpty()) return 0;
        switch (m_mode) {
        case Last: return *std::max_element(p.begin(), p.end(), [&](Code a, Code b) { return m_phys.value(a) < m_phys.value(b); });
        case First: return *std::min_element(p.begin(), p.end(), [&](Code a, Code b) { return m_phys.value(a) < m_phys.value(b); });
        case Neutral: return p.size() == 1 ? p[0] : 0;
        case A: case Order: return p[0];
        case B: return m_mem.size() > 1 && p.contains(m_mem[1]) ? m_mem[1] : p[0];
        }
        return 0;
    }
    Code current() const {
        for (const Code c : m_mem)
            if (isDown(c) || (m_pend && m_pend->c == c)) return c;
        return 0;
    }
    void on(const Ev &e, const Out &o) override {
        if (!m_mem.contains(e.c)) return put(o, e, true);
        if (repeat(e, o)) return;
        if (!e.down && !m_phys.contains(e.c)) return put(o, e, true);  // pressed before this was on
        const Code was = current();
        if (e.down) m_phys.insert(e.c, e.us);
        else {
            m_phys.remove(e.c);
            m_spent.remove(e.c);
        }
        Code now = wanted();
        if (!m_back && e.down) {  // those that lost don't come back until they're pressed again
            int pressed = 0;
            for (const Code c : m_mem) pressed += m_phys.contains(c);
            for (const Code c : m_mem)
                if (m_phys.contains(c) && c != now && pressed > 1) m_spent.insert(c);
            now = wanted();
        }
        if (now == was) {
            if (e.down && e.c != now) o.note(m_why, e.c, now, 0, e.us);
            return;
        }
        if (m_pend) m_pend.reset();
        if (was && isDown(was)) {
            const bool same = !e.down && e.c == was;
            put(o, {was, false, e.us, same ? e.scan : 0, e.orig}, same);
            if (e.down) o.note(m_why, was, e.c, 0, e.us);
        }
        if (now) {
            const bool same = e.down && e.c == now;
            const Ev d{now, true, e.us, same ? e.scan : 0, e.orig && same};
            if (m_gap > 0 && was && e.down) {
                Ev p = d;
                p.us = e.us + m_gap * 1000ll;
                p.orig = false;
                m_pend = p;
            } else put(o, d, d.orig);
        }
        if (e.down && e.c != now) o.note(m_why, e.c, now, 0, e.us);
    }

private:
    QVector<Code> m_mem;
    Mode m_mode;
    bool m_back;
    int m_gap;
    Why m_why;
    QHash<Code, qint64> m_phys;
    QSet<Code> m_spent;
    std::optional<Ev> m_pend;
};

// ---------------------------------------------------------------------------------------------------- short overlaps cut
class Cut : public Plain {
public:
    Cut(QVector<Code> keys, int within, int gap) : m_within(within), m_gap(gap) {
        for (Code c : keys) m_keys.insert(c);
    }
    qint64 due() const override {
        qint64 d = m_pend ? m_pend->us : 0;
        for (const qint64 u : m_cut) d = d ? qMin(d, u + m_within * 1000ll) : u + m_within * 1000ll;
        return d;
    }
    void tick(qint64 us, const Out &o) override {
        if (m_pend && m_pend->us <= us) {
            Ev p = *m_pend;
            m_pend.reset();
            put(o, p);
        }
        for (auto it = m_cut.begin(); it != m_cut.end();)
            if (it.value() + m_within * 1000ll <= us) {
                const Code c = it.key();
                it = m_cut.erase(it);
                if (m_phys.contains(c) && !isDown(c)) {
                    put(o, {c, true, us});
                    o.note(Why::Cut, c, 0, m_within, us);
                }
            } else ++it;
    }
    void flush(qint64 us, const Out &o) override {
        m_cut.clear();
        m_pend.reset();
        Stage::flush(us, o);
    }

protected:
    void on(const Ev &e, const Out &o) override {
        if (!m_keys.contains(e.c)) return put(o, e, true);
        if (repeat(e, o)) return;
        if (!e.down) {
            if (!m_phys.contains(e.c)) return put(o, e, true);  // pressed before this was on
            m_phys.remove(e.c);
            m_cut.remove(e.c);
            if (m_pend && m_pend->c == e.c) {
                Ev p = *m_pend;
                m_pend.reset();
                put(o, p);
            }
            if (isDown(e.c)) put(o, e, true);
            return;
        }
        m_phys.insert(e.c);
        bool cut = false;
        for (const Code c : m_out.keys())
            if (c != e.c && m_keys.contains(c)) {
                put(o, {c, false, e.us});
                m_cut.insert(c, e.us);
                o.note(Why::Cut, c, e.c, 0, e.us);
                cut = true;
            }
        if (cut && m_gap > 0) {
            Ev p = e;
            p.orig = false;
            p.us = e.us + m_gap * 1000ll;
            m_pend = p;
            return;
        }
        put(o, e, true);
    }

private:
    int m_within, m_gap;
    QSet<Code> m_phys;
    QHash<Code, qint64> m_cut;
    std::optional<Ev> m_pend;
};

// ---------------------------------------------------------------------------------------------------- longer taps
class Longer : public Plain {
public:
    Longer(QVector<Code> keys, int hold, int gap) : m_hold(hold), m_gap(gap) {
        for (Code c : keys) m_keys.insert(c);
    }
    qint64 due() const override {
        qint64 d = 0;
        for (const qint64 u : m_up) d = d ? qMin(d, u) : u;
        for (const Pend &p : m_down) d = d ? qMin(d, p.at) : p.at;
        return d;
    }
    void tick(qint64 us, const Out &o) override {
        for (auto it = m_down.begin(); it != m_down.end();)
            if (it->at <= us) {
                const Code c = it.key();
                const bool up = it->released;
                it = m_down.erase(it);
                put(o, {c, true, us});
                if (up) m_up.insert(c, us + m_hold * 1000ll);
            } else ++it;
        for (auto it = m_up.begin(); it != m_up.end();)
            if (it.value() <= us) {
                const Code c = it.key();
                it = m_up.erase(it);
                put(o, {c, false, us});
                m_lastUp.insert(c, us);
            } else ++it;
    }
    void flush(qint64 us, const Out &o) override {
        m_up.clear();
        m_down.clear();
        Stage::flush(us, o);
    }

protected:
    void on(const Ev &e, const Out &o) override {
        if (!mine(e.c) || Keys::isWheel(e.c)) return put(o, e, true);
        if (repeat(e, o)) return;
        if (e.down) {
            if (m_up.remove(e.c)) {
                put(o, {e.c, false, e.us});
                m_lastUp.insert(e.c, e.us);
            }
            const auto last = m_lastUp.constFind(e.c);
            if (m_gap > 0 && last != m_lastUp.constEnd() && e.us - *last < m_gap * 1000ll) {
                m_down.insert(e.c, {*last + m_gap * 1000ll, false});
                return;
            }
            return put(o, e, true);
        }
        const auto pend = m_down.find(e.c);
        if (pend != m_down.end()) {
            pend->released = true;
            return;
        }
        if (isDown(e.c)) {
            const qint64 held = e.us - m_out.value(e.c);
            if (held < m_hold * 1000ll) {
                m_up.insert(e.c, m_out.value(e.c) + m_hold * 1000ll);
                o.note(Why::Longer, e.c, 0, int((m_hold * 1000ll - held) / 1000), e.us);
                return;
            }
            m_lastUp.insert(e.c, e.us);
        }
        put(o, e, true);
    }

private:
    struct Pend {
        qint64 at;
        bool released;
    };
    int m_hold, m_gap;
    QHash<Code, qint64> m_up, m_lastUp;
    QHash<Code, Pend> m_down;
};

// ---------------------------------------------------------------------------------------------------- repeating
class Repeat : public Stage {
public:
    enum Mode { Own, LastOnly, Off };
    Repeat(Mode m, int delay, int rate, QVector<Code> keep) : m_mode(m), m_delay(delay), m_rate(qMax(1, rate)) {
        for (Code c : keep) m_keep.insert(c);
    }
    qint64 due() const override { return m_mode == Own && m_last && isDown(m_last) ? m_next : 0; }
    void tick(qint64 us, const Out &o) override {
        if (!due() || m_next > us) return;
        Ev r{m_last, true, us};
        r.repeat = true;
        put(o, r);
        m_next = qMax(m_next + 1000000ll / m_rate, us);
    }

protected:
    void on(const Ev &e, const Out &o) override {
        const bool own = Keys::kind(e.c) == Keys::Keyboard && !isModifier(e.c) && !m_keep.contains(e.c);
        if (!own) {
            if (e.repeat && !isDown(e.c)) return;
            return put(o, e, true);
        }
        if (e.repeat) {
            if (m_mode == LastOnly && e.c == m_last && isDown(e.c)) put(o, e, true);
            return;
        }
        put(o, e, true);
        if (e.down) {
            m_last = e.c;
            m_next = e.us + m_delay * 1000ll;
        } else if (e.c == m_last) m_last = 0;
    }

private:
    Mode m_mode;
    int m_delay, m_rate;
    QSet<Code> m_keep;
    Code m_last = 0;
    qint64 m_next = 0;
};

Group::Mode modeOf(const QString &s, bool group) {
    if (s == QLatin1String("first")) return Group::First;
    if (s == QLatin1String("neutral")) return Group::Neutral;
    if (s == QLatin1String("a")) return Group::A;
    if (s == QLatin1String("b")) return Group::B;
    if (s == QLatin1String("order")) return group ? Group::Order : Group::A;
    return Group::Last;
}
}  // namespace

// ---------------------------------------------------------------------------------------------------- the chain
void KeyFilter::at(int i, const Ev &e) {
    if (i >= int(m_st.size())) {
        if (!e.repeat) {
            if (e.down) m_held.insert(e.c);
            else if (!m_held.remove(e.c) && !e.orig) return;  // an extra release of something that never went down
        }
        m_res.append(e);
        return;
    }
    m_st[size_t(i)]->in(e, Out(this, i + 1));
}

QVector<Ev> KeyFilter::feed(const Ev &e) {
    m_res.clear();
    Ev x = e;
    x.orig = true;
    if (m_through && x.c == m_through) {
        if (x.down && !x.repeat && !m_open) {
            m_open = true;
            for (size_t i = 0; i < m_st.size(); ++i) m_st[i]->flush(x.us, Out(this, int(i) + 1));
        } else if (!x.down) m_open = false;
        m_res.append(x);
        return m_res;
    }
    if (m_open) {
        m_res.append(x);
        return m_res;
    }
    at(0, x);
    return m_res;
}

QVector<Ev> KeyFilter::tick(qint64 us) {
    m_res.clear();
    if (m_open) return m_res;
    for (size_t i = 0; i < m_st.size(); ++i) {
        const qint64 d = m_st[i]->due();
        if (d && d <= us) m_st[i]->tick(us, Out(this, int(i) + 1));
    }
    return m_res;
}

QVector<Ev> KeyFilter::flush(qint64 us) {
    m_res.clear();
    for (size_t i = 0; i < m_st.size(); ++i) m_st[i]->flush(us, Out(this, int(i) + 1));
    for (const Code c : std::as_const(m_held)) m_res.append({c, false, us});
    m_held.clear();
    return m_res;
}

qint64 KeyFilter::due() const {
    if (m_open) return 0;
    qint64 d = 0;
    for (const auto &s : m_st)
        if (const qint64 x = s->due(); x && (!d || x < d)) d = x;
    return d;
}

QSet<Code> KeyFilter::downNow() const { return m_held; }

std::unique_ptr<KeyFilter> KeyFilter::make(const Features &f, QStringList *problems) {
    auto k = std::make_unique<KeyFilter>();
    QStringList bad;
    const auto on = [&](const char *id) { return feature(f, id).on(); };
    const auto keys = [&](const Feature &x, const char *p = "keys") { return keyList(x.text(p), &bad); };
    if (on("letthrough")) k->setLetThrough(Keys::fromName(feature(f, "letthrough").text("key")));
    if (on("blocked")) {
        const Feature x = feature(f, "blocked");
        k->add(std::make_unique<Blocked>(comboList(x.text("keys"), &bad), keyList(x.text("while"), &bad)));
    }
    if (on("slow")) k->add(std::make_unique<Slow>(keys(feature(f, "slow")), int(feature(f, "slow").num("ms", 120))));
    if (on("bounce")) k->add(std::make_unique<Bounce>(keys(feature(f, "bounce")), int(feature(f, "bounce").num("ms", 50))));
    if (on("mbounce")) {
        QVector<Code> b = keys(feature(f, "mbounce"));
        if (b.isEmpty()) b = {Keys::mouse(Keys::LButton)};
        k->add(std::make_unique<Bounce>(b, int(feature(f, "mbounce").num("ms", 60))));
    }
    if (on("through")) k->add(std::make_unique<Through>(keys(feature(f, "through")), int(feature(f, "through").num("ms", 25))));
    if (on("clicks")) {
        const Feature x = feature(f, "clicks");
        if (x.check("second", true) || x.num("fast", 0) > 0) k->add(std::make_unique<Clicks>(x.check("second", true), x.num("fast", 0), k.get()));
    }
    if (on("place")) k->add(std::make_unique<PlaceStage>());
    if (on("onehand")) k->add(std::make_unique<OneHand>(feature(f, "onehand").text("hand") != QLatin1String("right"), k.get()));
    if (on("taphold")) {
        const Feature x = feature(f, "taphold");
        QHash<Code, Code> m;
        for (const QVector<Code> &g : keyGroups(x.text("pairs"), &bad))
            if (g.size() == 2) m.insert(g[0], g[1]);
            else bad << QStringLiteral("a key and what it is when held");
        if (!m.isEmpty()) k->add(std::make_unique<TapHold>(m, int(x.num("hold", 200)), int(x.num("guard", 150))));
    }
    if (on("oneshot")) k->add(std::make_unique<OneShot>(keys(feature(f, "oneshot")), int(feature(f, "oneshot").num("ms", 3000))));
    if (on("caps")) k->add(std::make_unique<Caps>(feature(f, "caps").text("how") != QLatin1String("caps"), int(feature(f, "caps").num("ms", 5000))));
    if (on("toggle")) k->add(std::make_unique<Toggle>(keys(feature(f, "toggle")), int(feature(f, "toggle").num("after", 0))));
    if (on("drag")) {
        QVector<Code> b = keys(feature(f, "drag"));
        if (b.isEmpty()) b = {Keys::mouse(Keys::LButton)};
        k->add(std::make_unique<Toggle>(b, int(feature(f, "drag").num("after", 800))));
    }
    if (on("hold")) k->add(std::make_unique<HoldStage>(keys(feature(f, "hold")), int(feature(f, "hold").num("tap", 30))));
    if (on("longer")) {
        const Feature x = feature(f, "longer");
        k->add(std::make_unique<Longer>(keys(x), int(x.num("hold", 30)), int(x.num("gap", 0))));
    }
    if (on("together")) k->add(std::make_unique<Together>(keys(feature(f, "together")), int(feature(f, "together").num("ms", 15))));
    if (on("overlap")) k->add(std::make_unique<Overlap>(feature(f, "overlap").check("neighbours", true), int(feature(f, "overlap").num("ms", 60))));
    if (on("socd")) {
        const Feature x = feature(f, "socd");
        for (const QVector<Code> &g : keyGroups(x.text("pairs"), &bad))
            if (g.size() == 2) k->add(std::make_unique<Group>(g, modeOf(x.text("mode"), false), x.check("back", true), 0, Why::Socd));
            else bad << QStringLiteral("SOCD takes two keys a pair");
    }
    if (on("group")) {
        const Feature x = feature(f, "group");
        for (const QVector<Code> &g : keyGroups(x.text("groups"), &bad))
            if (g.size() >= 2) k->add(std::make_unique<Group>(g, modeOf(x.text("mode"), true), x.check("back", true), int(x.num("gap", 0)), Why::Group));
    }
    if (on("cut")) {
        const Feature x = feature(f, "cut");
        k->add(std::make_unique<Cut>(keys(x), int(x.num("within", 60)), int(x.num("gap", 0))));
    }
    if (on("repeat")) {
        const Feature x = feature(f, "repeat");
        const QString m = x.text("mode");
        k->add(std::make_unique<Repeat>(m == QLatin1String("off") ? Repeat::Off : m == QLatin1String("last") ? Repeat::LastOnly : Repeat::Own, int(x.num("delay", 500)),
                                        int(x.num("rate", 20)), keys(x)));
    }
    if (problems) *problems = bad;
    return k;
}

std::unique_ptr<KeyFilter> KeyFilter::makePad(const Features &f, QStringList *problems) {
    auto k = std::make_unique<KeyFilter>();
    QStringList bad;
    const auto on = [&](const char *id) { return feature(f, id).on(); };
    QVector<Code> all;
    for (int b = 0; b < 32; ++b) all.append(Keys::make(Keys::Pad, quint32(b + 1)));
    if (on("padbounce")) k->add(std::make_unique<Bounce>(all, int(feature(f, "padbounce").num("ms", 30))));
    if (on("padtoggle")) {
        const QVector<Code> t = keyList(feature(f, "padtoggle").text("keys"), &bad);
        if (!t.isEmpty()) k->add(std::make_unique<Toggle>(t, 0));
    }
    if (on("padsocd")) {
        const Feature x = feature(f, "padsocd");
        for (const QVector<Code> &g : keyGroups(x.text("pairs"), &bad))
            if (g.size() == 2) k->add(std::make_unique<Group>(g, modeOf(x.text("mode"), false), x.check("back", true), 0, Why::Socd));
    }
    if (problems) *problems = bad;
    return k;
}
}  // namespace Assist
