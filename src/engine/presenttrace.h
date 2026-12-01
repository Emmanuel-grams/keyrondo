// Windows' own report of every picture a program hands over to be shown, as performance tools read it. Needs administrator
// rights, so it's only used when someone turns it on.
#pragma once
#include <QString>
#include <functional>

class PresentTrace {
public:
    ~PresentTrace() { stop(); }
    using Seen = std::function<void(quint32 pid, qint64 us)>;  // on a thread of its own
    bool start(const Seen &fn, QString *why);                  // false: not allowed, or Windows can't
    void stop();
    bool running() const { return m_s; }
    // Which of a program's reports count: the most direct one it makes. Pure, for tests.
    struct Choice {
        int best = 9;
        bool take(int kind) {
            if (kind < best) best = kind;
            return kind == best;
        }
    };

private:
    struct State;
    State *m_s = nullptr;
};
