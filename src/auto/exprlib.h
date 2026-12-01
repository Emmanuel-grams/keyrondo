// The functions of the expression language that the Automation side adds, and what they're made of.
#pragma once
#include <QHash>
#include <QJsonValue>
#include <QString>
#include <QVariant>
#include <functional>

namespace ExprLib {
struct Fn {
    int min, max;
    const char *help;
    std::function<QVariant(const QVariantList &)> fn;
};
const QHash<QString, Fn> &functions();

QVariant fromJson(const QJsonValue &v);
QJsonValue toJson(const QVariant &v);             // tables as lists of records
QString jsonText(const QVariant &v, bool pretty = false);
QString htmlText(const QString &html);
QString safeName(const QString &s);               // fit for a file name
double money(const QString &s, bool *ok = nullptr);
QString special(const QString &folder);           // desktop, documents, downloads, pictures…; "" if it isn't known
}  // namespace ExprLib
