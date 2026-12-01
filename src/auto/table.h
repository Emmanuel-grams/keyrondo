// A table: named columns and rows, as it comes from a spreadsheet, a CSV file, a web page or a database.
#pragma once
#include <QJsonArray>
#include <QMetaType>
#include <QStringList>
#include <QVariant>
#include <QVector>

#include "core/expr.h"

struct Table {
    QStringList cols;
    QVector<QVariantList> rows;

    int col(const QString &name) const;                    // by name, in any case, or by number from 1; -1: none
    QVariant at(int row, int column) const;
    QVariantMap row(int r) const;
    QVariantList column(int c) const;
    int addCol(const QString &name, const QVariant &fill = {});
    void addRow(const QVariant &v);                        // a list, a map, or one value
    void fit();                                            // every row as long as the header
    bool isEmpty() const { return rows.isEmpty() && cols.isEmpty(); }

    static bool is(const QVariant &v);                     // a table, or something that can be one
    static Table from(const QVariant &v, bool header = true);  // a list of maps or lists, text (CSV or JSON), one row
    static Table fromCsv(const QString &text, const QString &sep = {}, bool header = true);
    static QString guessSeparator(const QString &text);
    static Table fromJson(const QJsonValue &v);
    static QVector<Table> fromHtml(const QString &html);   // every <table> in it
    QString toCsv(const QString &sep = QStringLiteral(","), bool header = true) const;
    QString toHtml(const QString &caption = {}) const;
    QString toMarkdown() const;
    QString toText() const;                                // in columns, to be read
    QJsonArray toJson() const;
    QVariant toVariant() const { return QVariant::fromValue(*this); }
};
Q_DECLARE_METATYPE(Table)

// An expression about one row: its columns are variables ("Amount > 100", "row.Name", "n").
class RowEnv : public Expr::Env {
public:
    RowEnv(const Table &t, Expr::Env &outer) : m_t(t), m_outer(outer) {}
    int r = 0;
    QVariant var(const QString &name) override;
    bool call(const QString &name, const QVariantList &args, QVariant &out, QString &err) override { return m_outer.call(name, args, out, err); }

private:
    const Table &m_t;
    Expr::Env &m_outer;
};

namespace Tables {
Table sorted(const Table &t, const QString &by, bool down);          // "Name, -Amount" is fine as well
Table filtered(const Table &t, const QString &expr, Expr::Env &env);
Table unique(const Table &t, const QStringList &by);
Table joined(const Table &a, const Table &b, const QString &on, const QString &how);  // inner, left, missing, both
Table grouped(const Table &t, const QStringList &by, const QString &what, const QString &how);
Table difference(const Table &a, const Table &b, const QString &key);  // what was added, removed or changed
Table computed(const Table &t, const QString &name, const QString &expr, Expr::Env &env);
Table transposed(const Table &t);
// the columns in another order, or under other names: "Name, Amount as Total"
Table selected(const Table &t, const QString &what);
int compare(const QVariant &a, const QVariant &b);
}  // namespace Tables

namespace Dates {
QDateTime parse(const QString &s, bool *ok = nullptr);   // many ways of writing one; ISO, as Windows writes it, "3 May 2026", Excel's numbers
QString text(const QDateTime &d, const QString &format = {});
bool workday(const QDate &d);
}  // namespace Dates
