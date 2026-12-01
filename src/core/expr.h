// The expression language used in any field: "1 + count", "{now('HH:mm')}", "pixel(10,20) == '#FF0000'".
#pragma once
#include <QString>
#include <QVariant>
#include <functional>

namespace Expr {

struct Env {
    virtual ~Env() = default;
    virtual QVariant var(const QString &name) = 0;  // invalid: no such variable
    // Functions the host adds. Returns false when it has no function of that name.
    virtual bool call(const QString &name, const QVariantList &args, QVariant &out, QString &err) {
        Q_UNUSED(name) Q_UNUSED(args) Q_UNUSED(out) Q_UNUSED(err)
        return false;
    }
};

struct Error {
    QString text;
};

QVariant eval(const QString &src, Env &env);             // throws Error
QString interpolate(const QString &text, Env &env);      // replaces {expr}; "{{" is a literal brace. Throws Error
QString check(const QString &src);                       // "" when the syntax is fine, else what's wrong

double toNum(const QVariant &v, bool *ok = nullptr);
bool truthy(const QVariant &v);
QString toStr(const QVariant &v);
QStringList functionHelp();                              // "name(args) - what it does"
}  // namespace Expr
