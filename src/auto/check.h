// Looks a flow over for mistakes and weak spots before it runs, and writes down what it does.
#pragma once
#include <QString>
#include <QVector>

#include "auto/store.h"
#include "core/model.h"

struct Finding {
    enum Level { Error, Warning, Hint } level;
    quint32 uid;        // the action; 0: the flow as a whole
    QString text, why;
};

namespace FlowCheck {
QVector<Finding> check(const Macro &m, const Library *lib);
QStringList used(const Macro &m, const QString &what);    // variables, files, programs, sites
// A page about it: what starts it, what it does step by step, what it needs.
QString document(const Macro &m, const Library *lib, const QVector<Past> &runs = {});
}  // namespace FlowCheck
