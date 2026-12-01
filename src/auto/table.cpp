#include "auto/table.h"

#include <QDateTime>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QTextDocumentFragment>
#include <algorithm>
#include <cmath>

// ------------------------------------------------------------------------------------------------------- Table
int Table::col(const QString &name) const {
    const QString n = name.trimmed();
    for (int i = 0; i < cols.size(); ++i)
        if (cols[i].compare(n, Qt::CaseInsensitive) == 0) return i;
    // "Unit price" can be written Unit_price in an expression
    for (int i = 0; i < cols.size(); ++i) {
        QString c = cols[i];
        for (QChar &x : c)
            if (!x.isLetterOrNumber()) x = QLatin1Char('_');
        if (c.compare(n, Qt::CaseInsensitive) == 0) return i;
    }
    bool ok;
    const int k = n.toInt(&ok);
    return ok && k >= 1 && k <= cols.size() ? k - 1 : -1;
}

QVariant Table::at(int r, int c) const { return r >= 0 && r < rows.size() && c >= 0 && c < rows[r].size() ? rows[r][c] : QVariant(); }

QVariantMap Table::row(int r) const {
    QVariantMap m;
    for (int c = 0; c < cols.size(); ++c) m.insert(cols[c], at(r, c));
    return m;
}

QVariantList Table::column(int c) const {
    QVariantList l;
    l.reserve(rows.size());
    for (int r = 0; r < rows.size(); ++r) l.append(at(r, c));
    return l;
}

int Table::addCol(const QString &name, const QVariant &fill) {
    QString n = name.trimmed().isEmpty() ? QStringLiteral("Column %1").arg(cols.size() + 1) : name.trimmed();
    fit();
    cols << n;
    for (auto &r : rows) r.append(fill);
    return int(cols.size()) - 1;
}

void Table::addRow(const QVariant &v) {
    QVariantList r;
    if (v.typeId() == QMetaType::QVariantMap) {
        const QVariantMap m = v.toMap();
        if (cols.isEmpty())
            for (auto i = m.begin(); i != m.end(); ++i) cols << i.key();
        for (int c = 0; c < cols.size(); ++c) r.append(QVariant());
        for (auto i = m.begin(); i != m.end(); ++i) {
            int c = col(i.key());
            if (c < 0) {
                c = addCol(i.key());
                r.append(QVariant());
            }
            r[c] = i.value();
        }
    } else if (v.typeId() == QMetaType::QVariantList) r = v.toList();
    else if (v.canConvert<Table>() && v.typeId() == qMetaTypeId<Table>()) {
        const Table t = v.value<Table>();
        for (int i = 0; i < t.rows.size(); ++i) addRow(t.row(i));
        return;
    } else r.append(v);
    while (cols.size() < r.size()) addCol(QString());
    while (r.size() < cols.size()) r.append(QVariant());
    rows.append(r);
}

void Table::fit() {
    for (auto &r : rows) {
        while (r.size() < cols.size()) r.append(QVariant());
        if (r.size() > cols.size()) r.resize(cols.size());
    }
}

bool Table::is(const QVariant &v) {
    if (v.typeId() == qMetaTypeId<Table>()) return true;
    if (v.typeId() != QMetaType::QVariantList) return false;
    const QVariantList l = v.toList();
    return !l.isEmpty() && (l[0].typeId() == QMetaType::QVariantMap || l[0].typeId() == QMetaType::QVariantList);
}

static QStringList headerOf(const QVariantList &r) {
    QStringList out;
    for (int i = 0; i < r.size(); ++i) {
        QString n = Expr::toStr(r[i]).simplified();
        if (n.isEmpty()) n = QStringLiteral("Column %1").arg(i + 1);
        QString u = n;
        for (int k = 2; out.contains(u, Qt::CaseInsensitive); ++k) u = QStringLiteral("%1 %2").arg(n).arg(k);
        out << u;
    }
    return out;
}

Table Table::from(const QVariant &v, bool header) {
    if (v.typeId() == qMetaTypeId<Table>()) return v.value<Table>();
    Table t;
    if (v.typeId() == QMetaType::QVariantMap) {
        t.addRow(v);
        return t;
    }
    if (v.typeId() == QMetaType::QString) {
        const QString s = v.toString().trimmed();
        if (s.startsWith(QLatin1Char('[')) || s.startsWith(QLatin1Char('{'))) {
            QJsonParseError e;
            const auto d = QJsonDocument::fromJson(s.toUtf8(), &e);
            if (e.error == QJsonParseError::NoError) return fromJson(d.isArray() ? QJsonValue(d.array()) : QJsonValue(d.object()));
        }
        return fromCsv(v.toString(), {}, header);
    }
    if (v.typeId() != QMetaType::QVariantList) {
        if (v.isValid()) t.addRow(v);
        return t;
    }
    const QVariantList l = v.toList();
    for (int i = 0; i < l.size(); ++i) {
        if (i == 0 && header && l[i].typeId() == QMetaType::QVariantList) {
            t.cols = headerOf(l[i].toList());
            continue;
        }
        if (l[i].typeId() != QMetaType::QVariantMap && l[i].typeId() != QMetaType::QVariantList && t.cols.isEmpty()) t.cols << QStringLiteral("Value");
        t.addRow(l[i]);
    }
    return t;
}

// ---- CSV
QString Table::guessSeparator(const QString &text) {
    const QString head = text.left(20000);
    QString best = QStringLiteral(",");
    int most = 0;
    for (const char *c : {",", ";", "\t", "|"}) {
        const QString s = QLatin1String(c);
        // the one that splits the first lines into the same number of parts, the more the better
        bool quoted = false;
        QVector<int> per;
        int n = 0;
        for (const QChar ch : head) {
            if (ch == QLatin1Char('"')) quoted = !quoted;
            else if (!quoted && ch == s[0]) ++n;
            else if (!quoted && ch == QLatin1Char('\n')) {
                per << n;
                n = 0;
                if (per.size() >= 8) break;
            }
        }
        if (per.isEmpty() || n) per << n;
        int same = 0;
        for (const int k : per) same += k == per[0];
        const int score = per[0] > 0 ? per[0] * 10 + same * 20 : 0;
        if (score > most) most = score, best = s;
    }
    return best;
}

Table Table::fromCsv(const QString &text, const QString &sepIn, bool header) {
    Table t;
    QString src = text;
    if (src.startsWith(QChar(0xFEFF))) src.remove(0, 1);
    if (src.startsWith(QLatin1String("sep="), Qt::CaseInsensitive)) src = src.mid(src.indexOf(QLatin1Char('\n')) + 1);
    const QString s = sepIn.isEmpty() ? guessSeparator(src) : sepIn == QLatin1String("\\t") ? QStringLiteral("\t") : sepIn;
    const QChar sep = s[0];
    QVariantList row;
    QString cell;
    bool quoted = false, was = false, any = false;
    const auto endRow = [&] {
        row.append(cell);
        cell.clear();
        was = false;
        if (row.size() > 1 || !row[0].toString().isEmpty()) {
            if (header && t.cols.isEmpty()) t.cols = headerOf(row);
            else t.rows.append(row);
        }
        row.clear();
        any = false;
    };
    for (int i = 0; i < src.size(); ++i) {
        const QChar c = src[i];
        if (quoted) {
            if (c == QLatin1Char('"')) {
                if (i + 1 < src.size() && src[i + 1] == QLatin1Char('"')) cell += c, ++i;
                else quoted = false;
            } else cell += c;
        } else if (c == QLatin1Char('"') && cell.isEmpty() && !was) quoted = was = true;
        else if (c == sep) {
            row.append(cell);
            cell.clear();
            was = false;
            any = true;
        } else if (c == QLatin1Char('\n')) endRow();
        else if (c != QLatin1Char('\r')) cell += c, any = true;
    }
    if (any || !cell.isEmpty() || !row.isEmpty() || was) endRow();
    int most = int(t.cols.size());
    for (const auto &r : std::as_const(t.rows)) most = qMax(most, int(r.size()));
    while (t.cols.size() < most) t.cols << QStringLiteral("Column %1").arg(t.cols.size() + 1);
    t.fit();
    return t;
}

QString Table::toCsv(const QString &sepIn, bool header) const {
    const QString sep = sepIn == QLatin1String("\\t") ? QStringLiteral("\t") : sepIn.isEmpty() ? QStringLiteral(",") : sepIn;
    const auto q = [&](const QString &s) {
        if (!s.contains(sep) && !s.contains(QLatin1Char('"')) && !s.contains(QLatin1Char('\n')) && !s.contains(QLatin1Char('\r'))) return s;
        return QLatin1Char('"') + QString(s).replace(QLatin1Char('"'), QLatin1String("\"\"")) + QLatin1Char('"');
    };
    QString out;
    if (header) {
        QStringList l;
        for (const QString &c : cols) l << q(c);
        out += l.join(sep) + QLatin1String("\r\n");
    }
    for (const auto &r : rows) {
        QStringList l;
        for (int c = 0; c < cols.size(); ++c) l << q(c < r.size() ? Expr::toStr(r[c]) : QString());
        out += l.join(sep) + QLatin1String("\r\n");
    }
    return out;
}

QString Table::toHtml(const QString &caption) const {
    QString h = QStringLiteral("<table style=\"border-collapse:collapse;font-family:Segoe UI,Arial,sans-serif;font-size:10pt\">");
    if (!caption.isEmpty()) h += QStringLiteral("<caption style=\"text-align:left;font-weight:600;padding:4px 0\">%1</caption>").arg(caption.toHtmlEscaped());
    h += QStringLiteral("<tr>");
    for (const QString &c : cols) h += QStringLiteral("<th style=\"border:1px solid #bbb;padding:4px 8px;background:#eee;text-align:left\">%1</th>").arg(c.toHtmlEscaped());
    h += QStringLiteral("</tr>");
    for (const auto &r : rows) {
        h += QStringLiteral("<tr>");
        for (int c = 0; c < cols.size(); ++c) {
            const QVariant v = c < r.size() ? r[c] : QVariant();
            const bool number = v.typeId() == QMetaType::Double || v.typeId() == QMetaType::Int || v.typeId() == QMetaType::LongLong;
            h += QStringLiteral("<td style=\"border:1px solid #bbb;padding:4px 8px%2\">%1</td>").arg(Expr::toStr(v).toHtmlEscaped(), number ? QStringLiteral(";text-align:right") : QString());
        }
        h += QStringLiteral("</tr>");
    }
    return h + QStringLiteral("</table>");
}

QString Table::toMarkdown() const {
    const auto line = [](const QStringList &l) { return QStringLiteral("| ") + l.join(QStringLiteral(" | ")) + QStringLiteral(" |\n"); };
    const auto q = [](QString s) { return s.replace(QLatin1Char('|'), QLatin1String("\\|")).replace(QLatin1Char('\n'), QLatin1Char(' ')); };
    QStringList head, bar;
    for (const QString &c : cols) head << q(c), bar << QStringLiteral("---");
    QString out = line(head) + line(bar);
    for (const auto &r : rows) {
        QStringList l;
        for (int c = 0; c < cols.size(); ++c) l << q(c < r.size() ? Expr::toStr(r[c]) : QString());
        out += line(l);
    }
    return out;
}

QString Table::toText() const {
    QVector<int> w;
    for (const QString &c : cols) w << int(c.size());
    for (const auto &r : rows)
        for (int c = 0; c < cols.size() && c < r.size(); ++c) w[c] = qMin(60, qMax(w[c], int(Expr::toStr(r[c]).size())));
    const auto line = [&](const QStringList &l) {
        QString s;
        for (int c = 0; c < l.size(); ++c) s += l[c].left(60).leftJustified(w[c] + 2);
        while (s.endsWith(QLatin1Char(' '))) s.chop(1);
        return s + QLatin1Char('\n');
    };
    QString out = line(cols);
    for (const auto &r : rows) {
        QStringList l;
        for (int c = 0; c < cols.size(); ++c) l << (c < r.size() ? Expr::toStr(r[c]).simplified() : QString());
        out += line(l);
    }
    return out;
}

QJsonArray Table::toJson() const {
    QJsonArray a;
    for (int r = 0; r < rows.size(); ++r) {
        QJsonObject o;
        for (int c = 0; c < cols.size(); ++c) o[cols[c]] = QJsonValue::fromVariant(at(r, c));
        a.append(o);
    }
    return a;
}

Table Table::fromJson(const QJsonValue &v) {
    Table t;
    QJsonArray a = v.toArray();
    if (v.isObject()) {
        // {"items": [ … ]} is common
        const QJsonObject o = v.toObject();
        for (auto i = o.begin(); i != o.end() && a.isEmpty(); ++i)
            if (i->isArray() && i->toArray().size() && i->toArray()[0].isObject()) a = i->toArray();
        if (a.isEmpty()) a.append(v);
    }
    // QJsonObject sorts its keys; that's the order the columns get
    for (const auto &x : std::as_const(a)) {
        if (x.isObject()) t.addRow(x.toObject().toVariantMap());
        else if (x.isArray()) t.addRow(x.toArray().toVariantList());
        else {
            if (t.cols.isEmpty()) t.cols << QStringLiteral("Value");
            t.addRow(x.toVariant());
        }
    }
    return t;
}

QVector<Table> Table::fromHtml(const QString &html) {
    QVector<Table> out;
    static const QRegularExpression rt(QStringLiteral("<table\\b[^>]*>(.*?)</table>"), QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression rr(QStringLiteral("<tr\\b[^>]*>(.*?)(?=</tr>|<tr\\b|$)"), QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression rc(QStringLiteral("<t([hd])\\b[^>]*>(.*?)(?=</t[hd]>|<t[hd]\\b|$)"), QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);
    auto it = rt.globalMatch(html);
    while (it.hasNext()) {
        Table t;
        bool heads = false;
        auto ir = rr.globalMatch(it.next().captured(1));
        int n = 0;
        while (ir.hasNext()) {
            QVariantList r;
            bool allHead = true;
            auto ic = rc.globalMatch(ir.next().captured(1));
            while (ic.hasNext()) {
                const auto m = ic.next();
                allHead &= m.captured(1).toLower() == QLatin1String("h");
                r.append(QTextDocumentFragment::fromHtml(m.captured(2)).toPlainText().simplified());
            }
            if (r.isEmpty()) continue;
            if (n++ == 0 && allHead) {
                t.cols = headerOf(r);
                heads = true;
            } else t.rows.append(r);
        }
        if (!heads && !t.rows.isEmpty()) t.cols = headerOf(t.rows.takeFirst());
        int most = int(t.cols.size());
        for (const auto &r : std::as_const(t.rows)) most = qMax(most, int(r.size()));
        while (t.cols.size() < most) t.cols << QStringLiteral("Column %1").arg(t.cols.size() + 1);
        t.fit();
        if (!t.cols.isEmpty()) out.append(t);
    }
    return out;
}

// ------------------------------------------------------------------------------------------------------ RowEnv
QVariant RowEnv::var(const QString &name) {
    const QString n = name.toLower();
    const int c = m_t.col(name);
    if (c >= 0 && !name[0].isDigit()) return m_t.at(r, c);
    if (n == QLatin1String("row")) return m_t.row(r);
    if (n == QLatin1String("n")) return double(r + 1);
    return m_outer.var(name);
}

// ------------------------------------------------------------------------------------------------------ Tables
namespace Tables {
int compare(const QVariant &a, const QVariant &b) {
    bool x, y;
    const double p = Expr::toNum(a, &x), q = Expr::toNum(b, &y);
    if (x && y) return p < q ? -1 : p > q ? 1 : 0;
    if (x != y && !Expr::toStr(a).isEmpty() && !Expr::toStr(b).isEmpty()) return x ? -1 : 1;
    return QString::localeAwareCompare(Expr::toStr(a), Expr::toStr(b));
}

static int need(const Table &t, const QString &name) {
    const int c = t.col(name);
    if (c < 0) throw Expr::Error{QStringLiteral("the table has no column “%1” (it has: %2)").arg(name.trimmed(), t.cols.join(QStringLiteral(", ")))};
    return c;
}

Table sorted(const Table &t, const QString &by, bool down) {
    QVector<QPair<int, bool>> keys;
    for (QString k : by.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        k = k.trimmed();
        bool d = down;
        if (k.startsWith(QLatin1Char('-'))) d = !d, k = k.mid(1);
        keys.append({need(t, k), d});
    }
    Table o = t;
    std::stable_sort(o.rows.begin(), o.rows.end(), [&](const QVariantList &a, const QVariantList &b) {
        for (const auto &k : keys) {
            const int c = compare(a.value(k.first), b.value(k.first));
            if (c) return k.second ? c > 0 : c < 0;
        }
        return false;
    });
    return o;
}

Table filtered(const Table &t, const QString &expr, Expr::Env &env) {
    Table o;
    o.cols = t.cols;
    RowEnv e(t, env);
    for (int i = 0; i < t.rows.size(); ++i) {
        e.r = i;
        if (Expr::truthy(Expr::eval(expr, e))) o.rows.append(t.rows[i]);
    }
    return o;
}

static QString keyOf(const Table &t, int r, const QVector<int> &cs) {
    QString k;
    for (const int c : cs) k += Expr::toStr(t.at(r, c)).trimmed().toLower() + QChar(0x1f);
    return k;
}

static QVector<int> columns(const Table &t, const QStringList &by) {
    QVector<int> cs;
    for (const QString &b : by)
        if (!b.trimmed().isEmpty()) cs << need(t, b);
    return cs;
}

Table unique(const Table &t, const QStringList &by) {
    QVector<int> cs = columns(t, by);
    if (cs.isEmpty())
        for (int i = 0; i < t.cols.size(); ++i) cs << i;
    Table o;
    o.cols = t.cols;
    QSet<QString> seen;
    for (int i = 0; i < t.rows.size(); ++i) {
        const QString k = keyOf(t, i, cs);
        if (seen.contains(k)) continue;
        seen.insert(k);
        o.rows.append(t.rows[i]);
    }
    return o;
}

Table joined(const Table &a, const Table &b, const QString &on, const QString &how) {
    // "Id" or "Id = Customer id"
    const QString l = on.section(QLatin1Char('='), 0, 0).trimmed(), r = on.contains(QLatin1Char('=')) ? on.section(QLatin1Char('='), 1).trimmed() : l;
    const int ca = need(a, l), cb = need(b, r);
    QMultiHash<QString, int> index;
    for (int i = int(b.rows.size()) - 1; i >= 0; --i) index.insert(Expr::toStr(b.at(i, cb)).trimmed().toLower(), i);
    Table o;
    o.cols = a.cols;
    QVector<int> extra;
    if (how != QLatin1String("missing"))
        for (int c = 0; c < b.cols.size(); ++c) {
            if (c == cb) continue;
            QString n = b.cols[c];
            for (int k = 2; o.cols.contains(n, Qt::CaseInsensitive); ++k) n = QStringLiteral("%1 %2").arg(b.cols[c]).arg(k);
            o.cols << n;
            extra << c;
        }
    QSet<int> used;
    for (int i = 0; i < a.rows.size(); ++i) {
        const auto hits = index.values(Expr::toStr(a.at(i, ca)).trimmed().toLower());
        if (how == QLatin1String("missing")) {
            if (hits.isEmpty()) o.rows.append(a.rows[i]);
            continue;
        }
        if (hits.isEmpty() && how == QLatin1String("inner")) continue;
        QVariantList base = a.rows[i];
        while (base.size() < a.cols.size()) base.append(QVariant());
        if (hits.isEmpty()) {
            for (int k = 0; k < extra.size(); ++k) base.append(QVariant());
            o.rows.append(base);
        }
        for (const int h : hits) {
            QVariantList x = base;
            for (const int c : extra) x.append(b.at(h, c));
            o.rows.append(x);
            used.insert(h);
        }
    }
    if (how == QLatin1String("both"))
        for (int i = 0; i < b.rows.size(); ++i) {
            if (used.contains(i)) continue;
            QVariantList x;
            for (int c = 0; c < a.cols.size(); ++c) x.append(c == ca ? b.at(i, cb) : QVariant());
            for (const int c : extra) x.append(b.at(i, c));
            o.rows.append(x);
        }
    return o;
}

Table grouped(const Table &t, const QStringList &by, const QString &what, const QString &how) {
    const QVector<int> cs = columns(t, by);
    const int w = how == QLatin1String("count") && what.trimmed().isEmpty() ? -1 : need(t, what);
    Table o;
    for (const int c : cs) o.cols << t.cols[c];
    o.cols << (w < 0 ? QStringLiteral("Count") : how == QLatin1String("sum") ? t.cols[w] : QStringLiteral("%1 (%2)").arg(t.cols[w], how));
    struct G {
        QVariantList key;
        double sum = 0, lo = 0, hi = 0;
        int n = 0, numbers = 0;
        QStringList texts;
    };
    QHash<QString, int> index;
    QVector<G> gs;
    for (int i = 0; i < t.rows.size(); ++i) {
        const QString k = keyOf(t, i, cs);
        int g = index.value(k, -1);
        if (g < 0) {
            index.insert(k, g = int(gs.size()));
            G x;
            for (const int c : cs) x.key.append(t.at(i, c));
            gs.append(x);
        }
        G &x = gs[g];
        ++x.n;
        if (w < 0) continue;
        bool ok;
        const double d = Expr::toNum(t.at(i, w), &ok);
        if (ok) {
            x.lo = x.numbers ? qMin(x.lo, d) : d;
            x.hi = x.numbers ? qMax(x.hi, d) : d;
            x.sum += d;
            ++x.numbers;
        }
        x.texts << Expr::toStr(t.at(i, w));
    }
    for (const G &g : std::as_const(gs)) {
        QVariantList r = g.key;
        if (how == QLatin1String("count")) r.append(double(g.n));
        else if (how == QLatin1String("avg")) r.append(g.numbers ? g.sum / g.numbers : 0.0);
        else if (how == QLatin1String("min")) r.append(g.lo);
        else if (how == QLatin1String("max")) r.append(g.hi);
        else if (how == QLatin1String("list")) r.append(g.texts.join(QStringLiteral(", ")));
        else r.append(g.sum);
        o.rows.append(r);
    }
    return o;
}

Table difference(const Table &a, const Table &b, const QString &key) {
    const int ka = need(a, key), kb = need(b, key);
    QHash<QString, int> index;
    for (int i = 0; i < b.rows.size(); ++i) index.insert(Expr::toStr(b.at(i, kb)).trimmed().toLower(), i);
    Table o;
    o.cols = {QStringLiteral("Change"), a.cols[ka], QStringLiteral("Column"), QStringLiteral("Before"), QStringLiteral("After")};
    QSet<int> used;
    for (int i = 0; i < a.rows.size(); ++i) {
        const QVariant id = a.at(i, ka);
        const int j = index.value(Expr::toStr(id).trimmed().toLower(), -1);
        if (j < 0) {
            o.rows.append({QStringLiteral("removed"), id, QString(), QString(), QString()});
            continue;
        }
        used.insert(j);
        for (int c = 0; c < a.cols.size(); ++c) {
            const int d = b.col(a.cols[c]);
            if (c == ka || d < 0) continue;
            const QVariant x = a.at(i, c), y = b.at(j, d);
            bool p, q;
            const double m = Expr::toNum(x, &p), n = Expr::toNum(y, &q);
            if (p && q ? std::fabs(m - n) < 1e-9 : Expr::toStr(x).trimmed() == Expr::toStr(y).trimmed()) continue;
            o.rows.append({QStringLiteral("changed"), id, a.cols[c], x, y});
        }
    }
    for (int j = 0; j < b.rows.size(); ++j)
        if (!used.contains(j)) o.rows.append({QStringLiteral("added"), b.at(j, kb), QString(), QString(), QString()});
    return o;
}

Table computed(const Table &t, const QString &name, const QString &expr, Expr::Env &env) {
    Table o = t;
    int c = o.col(name);
    if (c < 0) c = o.addCol(name);
    o.fit();
    RowEnv e(t, env);
    for (int i = 0; i < t.rows.size(); ++i) {
        e.r = i;
        o.rows[i][c] = Expr::eval(expr, e);
    }
    return o;
}

Table transposed(const Table &t) {
    Table o;
    o.cols << (t.cols.isEmpty() ? QStringLiteral("Name") : t.cols[0]);
    for (int r = 0; r < t.rows.size(); ++r) o.cols << Expr::toStr(t.at(r, 0));
    for (int c = 1; c < t.cols.size(); ++c) {
        QVariantList x{t.cols[c]};
        for (int r = 0; r < t.rows.size(); ++r) x.append(t.at(r, c));
        o.rows.append(x);
    }
    return o;
}

Table selected(const Table &t, const QString &what) {
    Table o;
    QVector<int> cs;
    static const QRegularExpression as(QStringLiteral("^(.+?)\\s+as\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption);
    for (const QString &w : what.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const auto m = as.match(w.trimmed());
        const int c = need(t, m.hasMatch() ? m.captured(1) : w);
        cs << c;
        o.cols << (m.hasMatch() ? m.captured(2).trimmed() : t.cols[c]);
    }
    for (int r = 0; r < t.rows.size(); ++r) {
        QVariantList x;
        for (const int c : cs) x.append(t.at(r, c));
        o.rows.append(x);
    }
    return o;
}
}  // namespace Tables

// ------------------------------------------------------------------------------------------------------- Dates
namespace Dates {
QDateTime parse(const QString &in, bool *ok) {
    const QString s = in.simplified();
    if (ok) *ok = true;
    QDateTime d;
    if (s.compare(QLatin1String("now"), Qt::CaseInsensitive) == 0) return QDateTime::currentDateTime();
    if (s.compare(QLatin1String("today"), Qt::CaseInsensitive) == 0) return QDate::currentDate().startOfDay();
    if (s.compare(QLatin1String("tomorrow"), Qt::CaseInsensitive) == 0) return QDate::currentDate().addDays(1).startOfDay();
    if (s.compare(QLatin1String("yesterday"), Qt::CaseInsensitive) == 0) return QDate::currentDate().addDays(-1).startOfDay();
    static const QRegularExpression iso(QStringLiteral("^(\\d{4})-(\\d{1,2})-(\\d{1,2})(?:[T ](\\d{1,2}):(\\d{2})(?::(\\d{2}))?.*)?$"));
    if (const auto m = iso.match(s); m.hasMatch()) {
        d = QDateTime(QDate(m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt()), QTime(m.captured(4).toInt(), m.captured(5).toInt(), m.captured(6).toInt()));
        if (d.isValid()) return d;
    }
    // as Windows is set up, then ways that can't be mistaken
    const QLocale sys = QLocale::system(), c = QLocale::c();
    for (const auto f : {QLocale::ShortFormat, QLocale::LongFormat}) {
        d = sys.toDateTime(s, f);
        if (d.isValid()) break;
        const QDate x = sys.toDate(s, f);
        if (x.isValid()) {
            d = x.startOfDay();
            break;
        }
    }
    if (d.isValid() && d.date().year() < 1950 && !s.contains(QString::number(d.date().year()))) d = d.addYears(100);  // two digits
    if (!d.isValid())
        for (const char *f : {"d MMMM yyyy", "d MMM yyyy", "MMMM d, yyyy", "MMM d, yyyy", "MMMM d yyyy", "MMM d yyyy", "d. MMMM yyyy", "d.M.yyyy", "d.M.yyyy HH:mm", "d.M.yyyy HH:mm:ss", "d.M.yy", "yyyy/M/d", "yyyyMMdd", "d-MMM-yyyy", "d-MMM-yy", "ddd, d MMM yyyy", "dddd, d MMMM yyyy", "dddd, MMMM d, yyyy", "M/d/yyyy", "M/d/yyyy h:mm AP", "M/d/yyyy HH:mm", "M/d/yyyy h:mm:ss AP", "d/M/yyyy", "d/M/yyyy HH:mm", "d-M-yyyy", "MMM yyyy", "MMMM yyyy"}) {
            d = c.toDateTime(s, QLatin1String(f));
            if (!d.isValid()) d = QLocale(QLocale::English, QLocale::UnitedStates).toDateTime(s, QLatin1String(f));
            if (!d.isValid()) d = sys.toDateTime(s, QLatin1String(f));
            if (d.isValid()) {
                if (d.date().year() < 1950 && !s.contains(QString::number(d.date().year()))) d = d.addYears(100);
                break;
            }
        }
    if (!d.isValid()) {
        bool n;
        const double x = s.toDouble(&n);
        if (n && x > 1e9) d = QDateTime::fromSecsSinceEpoch(qint64(x > 1e11 ? x / 1000 : x));  // as computers count
        else if (n && x > 20000 && x < 80000) d = QDateTime(QDate(1899, 12, 30), QTime(0, 0)).addDays(qint64(x)).addSecs(qRound64((x - std::floor(x)) * 86400));  // as Excel counts
    }
    if (ok) *ok = d.isValid();
    return d;
}

QString text(const QDateTime &d, const QString &format) {
    if (!d.isValid()) return {};
    if (!format.isEmpty()) return QLocale::system().toString(d, format);
    return d.time() == QTime(0, 0) ? d.toString(QStringLiteral("yyyy-MM-dd")) : d.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
}

bool workday(const QDate &d) { return d.dayOfWeek() < 6; }
}  // namespace Dates
