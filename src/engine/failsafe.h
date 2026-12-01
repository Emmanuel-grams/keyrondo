// The emergency stop: a key, or several together, that stops everything when it's pressed or held long enough.
#pragma once
#include <QtGlobal>

struct FailSafe {
    bool on = true;
    bool press = false;          // as soon as it's pressed; else when it has been held
    qint64 holdUs = 15000000;
    enum Act { Nothing, Say, Stop };
    qint64 left = 0;             // us, with Say

    // down: all of it is held now. busy: something runs that could be stopped.
    Act tick(qint64 now, bool down, bool busy) {
        if (!on || !down) {
            m_since = m_said = 0;
            m_done = false;
            return Nothing;
        }
        if (!m_since) m_since = now;
        if (m_done || !busy) return Nothing;
        const qint64 held = now - m_since;
        if (press || held >= holdUs) {
            m_done = true;       // once; it has to be let go before it counts again
            return Stop;
        }
        left = holdUs - held;
        // on the way there it says how much longer: after a moment, then every second near the end
        const bool soon = left <= 5000000;
        if (holdUs >= 2000000 && held >= 1200000 && (!m_said || now - m_said >= (soon ? 1000000 : 4000000))) {
            m_said = now;
            return Say;
        }
        return Nothing;
    }

private:
    qint64 m_since = 0, m_said = 0;
    bool m_done = false;
};
