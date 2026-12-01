// Talking to programs that can be automated (Excel, Word, Outlook…): objects, properties and methods by name.
#pragma once
#include <QString>
#include <QVariant>
#include <QVector>
#include <functional>
#include <memory>

#include "engine/run.h"

struct IDispatch;

namespace Com {
// What went wrong, in words.
struct Error {
    QString text;
    long code = 0;
};

class Obj;
// A value on its way to or from a program. Lists of lists are ranges of cells.
struct Val {
    QVariant v;
    IDispatch *obj = nullptr;   // not owned
    bool missing = false;       // an optional argument that's left out
    Val() = default;
    Val(const QVariant &x) : v(x) {}
    Val(const QString &x) : v(x) {}
    Val(const char *x) : v(QString::fromUtf8(x)) {}
    Val(double x) : v(x) {}
    Val(int x) : v(x) {}
    Val(bool x) : v(x) {}
    Val(const Obj &o);
    static Val none() {
        Val x;
        x.missing = true;
        return x;
    }
};
using Args = QVector<Val>;

class Obj {
public:
    Obj() = default;
    explicit Obj(IDispatch *take) : m_p(take) {}   // takes over the reference
    Obj(const Obj &o);
    Obj(Obj &&o) noexcept : m_p(o.m_p) { o.m_p = nullptr; }
    Obj &operator=(Obj o) noexcept {
        std::swap(m_p, o.m_p);
        return *this;
    }
    ~Obj();
    explicit operator bool() const { return m_p != nullptr; }
    IDispatch *ptr() const { return m_p; }

    QVariant get(const char *name, const Args &a = {}) const;
    Obj obj(const char *name, const Args &a = {}) const;      // a property or method that gives an object
    void put(const char *name, const Val &v, const Args &index = {}) const;
    QVariant call(const char *name, const Args &a = {}) const;
    bool has(const char *name) const;
    QVector<Obj> all() const;                                 // the items of a collection
    QString str(const char *name) const { return get(name).toString(); }
    double num(const char *name) const { return get(name).toDouble(); }

    static Obj create(const char *progId);                    // a new one; throws Error
    static Obj running(const char *progId);                   // the one that's already there, or nothing

private:
    IDispatch *m_p = nullptr;
};

bool installed(const char *progId);

// COM on the run's thread, for as long as the run lasts. Call before the first object is made.
void ensure(Run &run);

// Runs an action that talks to a program; says what went wrong as a run error.
void guard(const std::function<void()> &f);
}  // namespace Com
