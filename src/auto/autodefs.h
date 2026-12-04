// What the files that define Automation's actions share.
#pragma once
#include "auto/table.h"
#include "core/defs.h"
#include "engine/run.h"

using J = const QJsonObject &;
using LibP = const Library *;
using Exec = std::function<void(Run &, const Action &)>;

// Adds actions of one category. They belong to the Automation side.
class Adder {
public:
    Adder(Registry &r, const char *cat, const char *icon, const char *side = "auto") : m_r(r), m_cat(QString::fromUtf8(cat)), m_icon(QLatin1String(icon)), m_side(QLatin1String(side)) {}
    Def &operator()(const char *id, const char *name, const Params &ps, const Summary &sum, const Exec &run, const char *tip = "", const char *icon = nullptr) {
        m_d = Def();
        m_d.id = QLatin1String(id);
        m_d.name = QString::fromUtf8(name);
        m_d.cat = m_cat;
        m_d.icon = icon ? QLatin1String(icon) : m_icon;
        m_d.tip = QString::fromUtf8(tip);
        m_d.params = ps;
        m_d.summary = sum;
        m_d.run = run;
        m_d.side = m_side;
        m_r.add(m_d);
        return m_d;
    }

private:
    Registry &m_r;
    QString m_cat;
    QLatin1String m_icon, m_side;
    Def m_d;
};

namespace A {
inline bool lit(J p, const char *k, const char *v) { return p.value(QLatin1String(k)).toString() == QLatin1String(v); }
inline QString s(J p, const char *k) { return D::str(p, k); }
// an expression's value; a text that isn't one stands for itself
QVariant value(Run &run, J p, const char *k);
Table table(Run &run, J p, const char *k);            // throws when it isn't one
void store(Run &run, J p, const char *k, const QVariant &v);
QString path(Run &run, J p, const char *k);           // a file, with C:\ and without quotes; throws when it's empty
QString existing(Run &run, J p, const char *k);       // …that has to be there
void makeFolderFor(const QString &file);
QVariantMap record(Run &run, J p, const char *k);     // a record: a map, or lines "Name: value" or "Name = value"
QString quoted(J p, const char *k);
Param var(const char *label = "Store it in", const char *def = "result", const char *id = "var");
Param tableParam(const char *label = "Table", const char *id = "table", const char *def = "data");
Params imapServer();                                   // a mail server to read from: name, port, encryption, password
}  // namespace A

namespace D {
void office(Registry &r);
void mailActions(Registry &r);
void browser(Registry &r);
void elements(Registry &r);
void data(Registry &r);
void texts(Registry &r);
void filesMore(Registry &r);
void scripts(Registry &r);
void dialogs(Registry &r);
void systemMore(Registry &r);
void autoConditions(Registry &r);
void autoTriggers(Registry &r);
}  // namespace D
