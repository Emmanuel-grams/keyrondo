// Functions for the expression language that deal with lists, records, tables, dates, text and files.
#include "auto/exprlib.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTextDocumentFragment>
#include <QUrl>
#include <QUuid>
#include <algorithm>
#include <cmath>

#include "auto/table.h"

namespace ExprLib {
using Expr::Error;
using Expr::toNum;
using Expr::toStr;

static QString S(const QVariantList &a, int i, const QString &d = {}) { return i < a.size() ? toStr(a[i]) : d; }
static double N(const QVariantList &a, int i, double d = 0) { return i < a.size() ? toNum(a[i]) : d; }

static QVariantList L(const QVariant &v) {
    if (v.typeId() == QMetaType::QVariantList) return v.toList();
    if (v.typeId() == qMetaTypeId<Table>()) {
        const Table t = v.value<Table>();
        QVariantList l;
        for (int i = 0; i < t.rows.size(); ++i) l.append(t.row(i));
        return l;
    }
    if (v.typeId() == QMetaType::QVariantMap) return v.toMap().values();
    if (!v.isValid()) return {};
    return {v};
}

static QDateTime D(const QVariantList &a, int i) {
    if (i >= a.size()) return QDateTime::currentDateTime();
    bool ok;
    const QDateTime d = a[i].typeId() == QMetaType::QDateTime ? a[i].toDateTime() : Dates::parse(toStr(a[i]), &ok);
    if (!d.isValid()) throw Error{QStringLiteral("“%1” isn't a date").arg(toStr(a[i]))};
    return d;
}

static bool same(const QVariant &a, const QVariant &b) {
    bool x, y;
    const double p = toNum(a, &x), q = toNum(b, &y);
    if (x && y) return p == q;
    return toStr(a).compare(toStr(b), Qt::CaseInsensitive) == 0;
}

static QRegularExpression R(const QString &p) {
    const QRegularExpression re(p, QRegularExpression::UseUnicodePropertiesOption);
    if (!re.isValid()) throw Error{QStringLiteral("pattern: ") + re.errorString()};
    return re;
}

QVariant fromJson(const QJsonValue &v) {
    if (v.isObject()) {
        QVariantMap m;
        const QJsonObject o = v.toObject();
        for (auto i = o.begin(); i != o.end(); ++i) m.insert(i.key(), fromJson(i.value()));
        return m;
    }
    if (v.isArray()) {
        QVariantList l;
        for (const auto &x : v.toArray()) l.append(fromJson(x));
        return l;
    }
    return v.isNull() || v.isUndefined() ? QVariant() : v.toVariant();
}

QJsonValue toJson(const QVariant &v) {
    if (v.typeId() == qMetaTypeId<Table>()) return v.value<Table>().toJson();
    if (v.typeId() == QMetaType::QVariantMap) {
        QJsonObject o;
        const QVariantMap m = v.toMap();
        for (auto i = m.begin(); i != m.end(); ++i) o[i.key()] = toJson(i.value());
        return o;
    }
    if (v.typeId() == QMetaType::QVariantList) {
        QJsonArray a;
        for (const auto &x : v.toList()) a.append(toJson(x));
        return a;
    }
    if (v.typeId() == QMetaType::QDateTime) return Dates::text(v.toDateTime());
    return QJsonValue::fromVariant(v);
}

QString jsonText(const QVariant &v, bool pretty) {
    const QJsonValue j = toJson(v);
    const auto f = pretty ? QJsonDocument::Indented : QJsonDocument::Compact;
    if (j.isObject()) return QString::fromUtf8(QJsonDocument(j.toObject()).toJson(f)).trimmed();
    if (j.isArray()) return QString::fromUtf8(QJsonDocument(j.toArray()).toJson(f)).trimmed();
    const QString s = QString::fromUtf8(QJsonDocument(QJsonArray{j}).toJson(QJsonDocument::Compact));
    return s.mid(1, s.size() - 2);
}

QString htmlText(const QString &h) { return QTextDocumentFragment::fromHtml(h).toPlainText().trimmed(); }

QString safeName(const QString &s) {
    QString o;
    for (const QChar c : s) o += QStringLiteral("<>:\"/\\|?*").contains(c) || c < QLatin1Char(' ') ? QLatin1Char('-') : c;
    o = o.simplified();
    while (o.endsWith(QLatin1Char('.')) || o.endsWith(QLatin1Char(' '))) o.chop(1);
    return o.isEmpty() ? QStringLiteral("file") : o.left(150);
}

double money(const QString &in, bool *ok) {
    QString s;
    for (const QChar c : in)
        if (c.isDigit() || c == QLatin1Char('.') || c == QLatin1Char(',') || c == QLatin1Char('-')) s += c;
    // the last of , and . is the decimal sign, when one or two digits follow it
    const int p = int(s.lastIndexOf(QLatin1Char('.'))), k = int(s.lastIndexOf(QLatin1Char(',')));
    const int dec = qMax(p, k);
    if (dec >= 0) {
        const bool both = p >= 0 && k >= 0, thousands = !both && s.size() - dec - 1 == 3 && s.count(s[dec]) >= 1 && s[0] != QLatin1Char('0');
        if (thousands) s.remove(QLatin1Char(',')), s.remove(QLatin1Char('.'));
        else {
            const QString whole = QString(s.left(dec)).remove(QLatin1Char(',')).remove(QLatin1Char('.'));
            s = whole + QLatin1Char('.') + s.mid(dec + 1);
        }
    }
    bool good;
    double d = s.toDouble(&good);
    if (in.contains(QLatin1Char('(')) && in.contains(QLatin1Char(')')) && d > 0) d = -d;
    if (ok) *ok = good;
    return good ? d : 0;
}

QString special(const QString &f) {
    static const QHash<QString, QStandardPaths::StandardLocation> all{{"desktop", QStandardPaths::DesktopLocation}, {"documents", QStandardPaths::DocumentsLocation}, {"downloads", QStandardPaths::DownloadLocation}, {"pictures", QStandardPaths::PicturesLocation},
                                                                      {"music", QStandardPaths::MusicLocation}, {"videos", QStandardPaths::MoviesLocation}, {"home", QStandardPaths::HomeLocation}, {"temp", QStandardPaths::TempLocation}, {"appdata", QStandardPaths::GenericConfigLocation}};
    const auto i = all.constFind(f.toLower());
    return i == all.constEnd() ? QString() : QDir::toNativeSeparators(QStandardPaths::writableLocation(*i));
}

static QVariantList entities(const QString &text, const QString &kind) {
    static const QHash<QString, QString> patterns{
        {"email", "[\\w.+-]+@[\\w-]+(?:\\.[\\w-]+)+"},
        {"url", "https?://[^\\s<>\"')\\]]+"},
        {"phone", "(?<![\\d.])(?:\\+|00)?\\d[\\d ()/.-]{6,}\\d(?![\\d.])"},
        {"date", "\\b\\d{4}-\\d{1,2}-\\d{1,2}\\b|\\b\\d{1,2}[./]\\d{1,2}[./]\\d{2,4}\\b|\\b\\d{1,2}\\.? (?:Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec)[a-z]* \\d{4}\\b|\\b(?:Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec)[a-z]* \\d{1,2}, \\d{4}\\b"},
        {"amount", "(?:[$€£¥]|USD|EUR|GBP|CHF)\\s?-?\\d[\\d.,' ]*\\d|-?\\d[\\d.,' ]*\\d\\s?(?:[$€£¥]|USD|EUR|GBP|CHF)"},
        {"number", "-?\\d+(?:[.,]\\d+)*"},
        {"iban", "\\b[A-Z]{2}\\d{2}(?: ?[A-Z0-9]{4}){2,7}(?: ?[A-Z0-9]{1,4})?\\b"},
        {"ip", "\\b(?:\\d{1,3}\\.){3}\\d{1,3}\\b"},
        {"percent", "-?\\d+(?:[.,]\\d+)?\\s?%"},
        {"hashtag", "#\\w+"},
    };
    const QString p = patterns.value(kind.toLower());
    if (p.isEmpty()) throw Error{QStringLiteral("extract: “%1” isn't known; use %2").arg(kind, QStringList(patterns.keys()).join(QStringLiteral(", ")))};
    QVariantList l;
    auto it = QRegularExpression(p, QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption).globalMatch(text);
    while (it.hasNext()) {
        QString s = it.next().captured().trimmed();
        while (kind == QLatin1String("url") && QStringLiteral(".,;:!?").contains(s.back())) s.chop(1);
        l.append(s);
    }
    return l;
}

const QHash<QString, Fn> &functions() {
    static const QHash<QString, Fn> f = {
        // ---- lists
        {"first", {1, 1, "first(list)", [](const QVariantList &a) { const auto l = L(a[0]); return l.isEmpty() ? QVariant() : l.first(); }}},
        {"last", {1, 1, "last(list)", [](const QVariantList &a) { const auto l = L(a[0]); return l.isEmpty() ? QVariant() : l.last(); }}},
        {"slice", {2, 3, "slice(list, from, how many): from counts from 0", [](const QVariantList &a) -> QVariant { return L(a[0]).mid(int(N(a, 1)), a.size() > 2 ? int(N(a, 2)) : -1); }}},
        {"unique", {1, 1, "unique(list): each once", [](const QVariantList &a) -> QVariant {
             QVariantList o;
             QSet<QString> seen;
             for (const auto &x : L(a[0])) {
                 const QString k = toStr(x).toLower();
                 if (seen.contains(k)) continue;
                 seen.insert(k);
                 o.append(x);
             }
             return o;
         }}},
        {"count", {1, 2, "count(list, table or text[, value])", [](const QVariantList &a) -> QVariant {
             if (a.size() < 2) {
                 if (a[0].typeId() == qMetaTypeId<Table>()) return double(a[0].value<Table>().rows.size());
                 if (a[0].typeId() == QMetaType::QVariantMap) return double(a[0].toMap().size());
                 return double(a[0].typeId() == QMetaType::QString ? a[0].toString().size() : L(a[0]).size());
             }
             if (a[0].typeId() == QMetaType::QString) return double(S(a, 0).count(S(a, 1), Qt::CaseInsensitive));
             double n = 0;
             for (const auto &x : L(a[0])) n += same(x, a[1]);
             return n;
         }}},
        {"sum", {1, 2, "sum(list) or sum(table, 'Column')", [](const QVariantList &a) -> QVariant {
             double n = 0;
             QVariantList l = L(a[0]);
             if (a.size() > 1) {
                 const Table t = Table::from(a[0]);
                 const int c = t.col(S(a, 1));
                 if (c < 0) throw Error{QStringLiteral("the table has no column “%1”").arg(S(a, 1))};
                 l = t.column(c);
             }
             for (const auto &x : std::as_const(l)) n += toNum(x);
             return n;
         }}},
        {"avg", {1, 2, "avg(list) or avg(table, 'Column')", [](const QVariantList &a) -> QVariant {
             QVariantList l = L(a[0]);
             if (a.size() > 1) {
                 const Table t = Table::from(a[0]);
                 l = t.column(t.col(S(a, 1)));
             }
             double n = 0, k = 0;
             for (const auto &x : std::as_const(l)) {
                 bool ok;
                 const double d = toNum(x, &ok);
                 if (ok) n += d, ++k;
             }
             return k ? n / k : 0.0;
         }}},
        {"indexof", {2, 2, "indexof(list, value): from 0, or -1", [](const QVariantList &a) -> QVariant {
             const auto l = L(a[0]);
             for (int i = 0; i < l.size(); ++i) if (same(l[i], a[1])) return double(i);
             return -1.0;
         }}},
        {"remove", {2, 2, "remove(list, value)", [](const QVariantList &a) -> QVariant {
             QVariantList o;
             for (const auto &x : L(a[0])) if (!same(x, a[1])) o.append(x);
             return o;
         }}},
        {"without", {2, 2, "without(list, list): what isn't in the second", [](const QVariantList &a) -> QVariant {
             QVariantList o;
             const auto b = L(a[1]);
             for (const auto &x : L(a[0])) if (std::none_of(b.begin(), b.end(), [&](const QVariant &y) { return same(x, y); })) o.append(x);
             return o;
         }}},
        {"common", {2, 2, "common(list, list): what is in both", [](const QVariantList &a) -> QVariant {
             QVariantList o;
             const auto b = L(a[1]);
             for (const auto &x : L(a[0])) if (std::any_of(b.begin(), b.end(), [&](const QVariant &y) { return same(x, y); })) o.append(x);
             return o;
         }}},
        {"list", {0, 99, "list(a, b, …)", [](const QVariantList &a) -> QVariant { return a; }}},
        // ---- records
        {"map", {0, 98, "map('name', value, …): a record", [](const QVariantList &a) -> QVariant {
             if (a.size() % 2) throw Error{QStringLiteral("map: a name without a value")};
             QVariantMap m;
             for (int i = 0; i + 1 < a.size(); i += 2) m.insert(toStr(a[i]), a[i + 1]);
             return m;
         }}},
        {"keys", {1, 1, "keys(record)", [](const QVariantList &a) -> QVariant {
             QVariantList l;
             if (a[0].typeId() == qMetaTypeId<Table>()) for (const QString &c : a[0].value<Table>().cols) l << c;
             else for (const QString &k : a[0].toMap().keys()) l << k;
             return l;
         }}},
        {"values", {1, 1, "values(record)", [](const QVariantList &a) -> QVariant { return QVariant(a[0].toMap().values()); }}},
        {"get", {2, 3, "get(record, 'name', otherwise)", [](const QVariantList &a) -> QVariant {
             const QVariantMap m = a[0].toMap();
             for (auto i = m.begin(); i != m.end(); ++i) if (i.key().compare(S(a, 1), Qt::CaseInsensitive) == 0) return i.value();
             return a.size() > 2 ? a[2] : QVariant();
         }}},
        {"with", {3, 3, "with(record, 'name', value): the record with that changed", [](const QVariantList &a) -> QVariant {
             QVariantMap m = a[0].toMap();
             for (auto i = m.begin(); i != m.end(); ++i) if (i.key().compare(S(a, 1), Qt::CaseInsensitive) == 0) { i.value() = a[2]; return m; }
             m.insert(S(a, 1), a[2]);
             return m;
         }}},
        // ---- tables
        {"table", {1, 1, "table(list or CSV text)", [](const QVariantList &a) -> QVariant { return Table::from(a[0]).toVariant(); }}},
        {"rows", {1, 1, "rows(table): how many", [](const QVariantList &a) -> QVariant { return double(Table::from(a[0]).rows.size()); }}},
        {"columns", {1, 1, "columns(table): their names", [](const QVariantList &a) -> QVariant {
             QVariantList l;
             for (const QString &c : Table::from(a[0]).cols) l << c;
             return l;
         }}},
        {"column", {2, 2, "column(table, 'Name'): a list", [](const QVariantList &a) -> QVariant {
             const Table t = Table::from(a[0]);
             const int c = t.col(S(a, 1));
             if (c < 0) throw Error{QStringLiteral("the table has no column “%1”").arg(S(a, 1))};
             return t.column(c);
         }}},
        {"cell", {3, 3, "cell(table, row, 'Column'): rows count from 1", [](const QVariantList &a) -> QVariant {
             const Table t = Table::from(a[0]);
             return t.at(int(N(a, 1)) - 1, t.col(S(a, 2)));
         }}},
        {"lookup", {4, 5, "lookup(table, 'Key column', value, 'Result column', otherwise)", [](const QVariantList &a) -> QVariant {
             const Table t = Table::from(a[0]);
             const int k = t.col(S(a, 1)), r = t.col(S(a, 3));
             if (k < 0 || r < 0) throw Error{QStringLiteral("the table has no column “%1”").arg(k < 0 ? S(a, 1) : S(a, 3))};
             for (int i = 0; i < t.rows.size(); ++i) if (same(t.at(i, k), a[2])) return t.at(i, r);
             return a.size() > 4 ? a[4] : QVariant(QString());
         }}},
        {"csv", {1, 2, "csv(table, separator)", [](const QVariantList &a) -> QVariant { return Table::from(a[0]).toCsv(S(a, 1, QStringLiteral(","))); }}},
        {"htmltable", {1, 1, "htmltable(table): for a mail", [](const QVariantList &a) -> QVariant { return Table::from(a[0]).toHtml(); }}},
        // ---- JSON
        {"fromjson", {1, 1, "fromjson(text): records and lists", [](const QVariantList &a) -> QVariant {
             QJsonParseError e;
             const auto d = QJsonDocument::fromJson(S(a, 0).toUtf8(), &e);
             if (e.error != QJsonParseError::NoError) throw Error{QStringLiteral("JSON: ") + e.errorString()};
             return fromJson(d.isArray() ? QJsonValue(d.array()) : QJsonValue(d.object()));
         }}},
        {"tojson", {1, 2, "tojson(value, pretty)", [](const QVariantList &a) -> QVariant { return jsonText(a[0], a.size() > 1 && Expr::truthy(a[1])); }}},
        // ---- text
        {"before", {2, 2, "before(text, mark)", [](const QVariantList &a) -> QVariant { const int i = int(S(a, 0).indexOf(S(a, 1), 0, Qt::CaseInsensitive)); return i < 0 ? S(a, 0) : S(a, 0).left(i); }}},
        {"after", {2, 2, "after(text, mark)", [](const QVariantList &a) -> QVariant { const int i = int(S(a, 0).indexOf(S(a, 1), 0, Qt::CaseInsensitive)); return i < 0 ? QString() : S(a, 0).mid(i + S(a, 1).size()); }}},
        {"between", {3, 3, "between(text, from, to)", [](const QVariantList &a) -> QVariant {
             const QString s = S(a, 0);
             const int i = int(s.indexOf(S(a, 1), 0, Qt::CaseInsensitive));
             if (i < 0) return QString();
             const int b = i + int(S(a, 1).size()), e = int(s.indexOf(S(a, 2), b, Qt::CaseInsensitive));
             return e < 0 ? QString() : s.mid(b, e - b).trimmed();
         }}},
        {"matches", {2, 3, "matches(text, pattern, group): every match, as a list", [](const QVariantList &a) -> QVariant {
             QVariantList l;
             auto it = R(S(a, 1)).globalMatch(S(a, 0));
             while (it.hasNext()) l.append(it.next().captured(int(N(a, 2))));
             return l;
         }}},
        {"extract", {2, 2, "extract(text, 'email'): also url, phone, date, amount, number, iban, percent", [](const QVariantList &a) -> QVariant { return entities(S(a, 0), S(a, 1)); }}},
        {"words", {1, 1, "words(text): a list", [](const QVariantList &a) -> QVariant {
             QVariantList l;
             for (const QString &w : S(a, 0).simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts)) l << w;
             return l;
         }}},
        {"simplify", {1, 1, "simplify(text): without spaces at the ends and double ones", [](const QVariantList &a) -> QVariant { return S(a, 0).simplified(); }}},
        {"ascii", {1, 1, "ascii(text): without accents", [](const QVariantList &a) -> QVariant {
             QString o;
             const QString d = S(a, 0).normalized(QString::NormalizationForm_KD);
             for (const QChar c : d) if (c.category() != QChar::Mark_NonSpacing) o += c == QChar(0xDF) ? QStringLiteral("ss") : QString(c);
             return o;
         }}},
        {"padright", {2, 3, "padright(text, width, fill)", [](const QVariantList &a) -> QVariant { return S(a, 0).leftJustified(int(N(a, 1)), S(a, 2, QStringLiteral(" ")).isEmpty() ? QLatin1Char(' ') : S(a, 2, QStringLiteral(" "))[0]); }}},
        {"format", {1, 2, "format(number, digits): 1,234.50 as Windows writes it", [](const QVariantList &a) -> QVariant { return QLocale::system().toString(N(a, 0), 'f', int(N(a, 1, 2))); }}},
        {"money", {1, 1, "money(text): the number in “€ 1.234,50”", [](const QVariantList &a) -> QVariant {
             bool ok;
             const double d = money(S(a, 0), &ok);
             if (!ok) throw Error{QStringLiteral("“%1” isn't an amount").arg(S(a, 0))};
             return d;
         }}},
        {"htmltext", {1, 1, "htmltext(html): just the text", [](const QVariantList &a) -> QVariant { return htmlText(S(a, 0)); }}},
        {"escapehtml", {1, 1, "escapehtml(text)", [](const QVariantList &a) -> QVariant { return S(a, 0).toHtmlEscaped(); }}},
        {"frombase64", {1, 1, "frombase64(text)", [](const QVariantList &a) -> QVariant { return QString::fromUtf8(QByteArray::fromBase64(S(a, 0).toLatin1())); }}},
        {"urldecode", {1, 1, "urldecode(text)", [](const QVariantList &a) -> QVariant { return QUrl::fromPercentEncoding(S(a, 0).toUtf8()); }}},
        {"hash", {1, 2, "hash(text, 'sha256'): also md5, sha1", [](const QVariantList &a) -> QVariant {
             const QString k = S(a, 1, QStringLiteral("sha256")).toLower();
             const auto m = k == QLatin1String("md5") ? QCryptographicHash::Md5 : k == QLatin1String("sha1") ? QCryptographicHash::Sha1 : QCryptographicHash::Sha256;
             return QString::fromLatin1(QCryptographicHash::hash(S(a, 0).toUtf8(), m).toHex());
         }}},
        {"uuid", {0, 0, "uuid(): a new unique ID", [](const QVariantList &) -> QVariant { return QUuid::createUuid().toString(QUuid::WithoutBraces); }}},
        {"safename", {1, 1, "safename(text): fit for a file name", [](const QVariantList &a) -> QVariant { return safeName(S(a, 0)); }}},
        // ---- dates
        {"dateadd", {2, 3, "dateadd(date, n, 'days'): also minutes, hours, weeks, months, years, workdays", [](const QVariantList &a) -> QVariant {
             const QDateTime d = D(a, 0);
             const QString u = S(a, 2, QStringLiteral("days")).toLower();
             const double n = N(a, 1);
             QDateTime o = d;
             if (u.startsWith(QLatin1String("min"))) o = d.addSecs(qint64(n * 60));
             else if (u.startsWith(QLatin1String("h"))) o = d.addSecs(qint64(n * 3600));
             else if (u.startsWith(QLatin1String("sec"))) o = d.addSecs(qint64(n));
             else if (u.startsWith(QLatin1String("week"))) o = d.addDays(qint64(n * 7));
             else if (u.startsWith(QLatin1String("month"))) o = d.addMonths(int(n));
             else if (u.startsWith(QLatin1String("year"))) o = d.addYears(int(n));
             else if (u.startsWith(QLatin1String("work"))) {
                 for (int k = int(std::fabs(n)); k > 0;) {
                     o = o.addDays(n < 0 ? -1 : 1);
                     if (Dates::workday(o.date())) --k;
                 }
             } else o = d.addDays(qint64(n));
             return Dates::text(o);
         }}},
        {"datediff", {2, 3, "datediff(from, to, 'days'): also minutes, hours, weeks, months, years, workdays", [](const QVariantList &a) -> QVariant {
             const QDateTime x = D(a, 0), y = D(a, 1);
             const QString u = S(a, 2, QStringLiteral("days")).toLower();
             const double s = double(x.secsTo(y));
             if (u.startsWith(QLatin1String("sec"))) return s;
             if (u.startsWith(QLatin1String("min"))) return s / 60;
             if (u.startsWith(QLatin1String("h"))) return s / 3600;
             if (u.startsWith(QLatin1String("week"))) return double(x.date().daysTo(y.date())) / 7;
             if (u.startsWith(QLatin1String("month"))) {
                 int m = (y.date().year() - x.date().year()) * 12 + y.date().month() - x.date().month();
                 if (m > 0 && y.date().day() < x.date().day()) --m;
                 if (m < 0 && y.date().day() > x.date().day()) ++m;
                 return double(m);
             }
             if (u.startsWith(QLatin1String("year"))) return double(x.date().daysTo(y.date())) / 365.2425;
             if (u.startsWith(QLatin1String("work"))) {
                 int n = 0;
                 const bool back = y < x;
                 for (QDate d = qMin(x.date(), y.date()); d < qMax(x.date(), y.date()); d = d.addDays(1)) n += Dates::workday(d);
                 return double(back ? -n : n);
             }
             return double(x.date().daysTo(y.date()));
         }}},
        {"dateformat", {2, 2, "dateformat(date, 'dd.MM.yyyy')", [](const QVariantList &a) -> QVariant { return Dates::text(D(a, 0), S(a, 1)); }}},
        {"parsedate", {1, 1, "parsedate(text): 2026-12-31", [](const QVariantList &a) -> QVariant { return Dates::text(D(a, 0)); }}},
        {"isdate", {1, 1, "isdate(text)", [](const QVariantList &a) -> QVariant { bool ok; Dates::parse(S(a, 0), &ok); return ok; }}},
        {"weekday", {0, 1, "weekday(date): 1 is Monday", [](const QVariantList &a) -> QVariant { return double(D(a, 0).date().dayOfWeek()); }}},
        {"week", {0, 1, "week(date): its number in the year", [](const QVariantList &a) -> QVariant { return double(D(a, 0).date().weekNumber()); }}},
        {"year", {0, 1, "year(date)", [](const QVariantList &a) -> QVariant { return double(D(a, 0).date().year()); }}},
        {"month", {0, 1, "month(date)", [](const QVariantList &a) -> QVariant { return double(D(a, 0).date().month()); }}},
        {"day", {0, 1, "day(date)", [](const QVariantList &a) -> QVariant { return double(D(a, 0).date().day()); }}},
        {"monthstart", {0, 1, "monthstart(date)", [](const QVariantList &a) -> QVariant { const QDate d = D(a, 0).date(); return QDate(d.year(), d.month(), 1).toString(QStringLiteral("yyyy-MM-dd")); }}},
        {"monthend", {0, 1, "monthend(date)", [](const QVariantList &a) -> QVariant { const QDate d = D(a, 0).date(); return QDate(d.year(), d.month(), d.daysInMonth()).toString(QStringLiteral("yyyy-MM-dd")); }}},
        // ---- files
        {"ext", {1, 1, "ext(path): pdf", [](const QVariantList &a) -> QVariant { return QFileInfo(S(a, 0)).suffix().toLower(); }}},
        {"basename", {1, 1, "basename(path): the name without .pdf", [](const QVariantList &a) -> QVariant { return QFileInfo(S(a, 0)).completeBaseName(); }}},
        {"path", {1, 9, "path(folder, name, …)", [](const QVariantList &a) -> QVariant {
             QString p = S(a, 0);
             for (int i = 1; i < a.size(); ++i) p = QDir(p).filePath(S(a, i));
             return QDir::toNativeSeparators(QDir::cleanPath(p));
         }}},
        {"filesize", {1, 1, "filesize(path): bytes", [](const QVariantList &a) -> QVariant { return double(QFileInfo(S(a, 0)).size()); }}},
        {"filedate", {1, 1, "filedate(path): when it was changed", [](const QVariantList &a) -> QVariant { return Dates::text(QFileInfo(S(a, 0)).lastModified()); }}},
        {"desktop", {0, 0, "desktop(): its folder", [](const QVariantList &) -> QVariant { return special(QStringLiteral("desktop")); }}},
        {"documents", {0, 0, "documents(): the folder", [](const QVariantList &) -> QVariant { return special(QStringLiteral("documents")); }}},
        {"downloads", {0, 0, "downloads(): the folder", [](const QVariantList &) -> QVariant { return special(QStringLiteral("downloads")); }}},
        {"tempfolder", {0, 0, "tempfolder()", [](const QVariantList &) -> QVariant { return QDir::toNativeSeparators(QDir::tempPath()); }}},
        // ---- what something is
        {"isnumber", {1, 1, "isnumber(value)", [](const QVariantList &a) -> QVariant { bool ok; toNum(a[0], &ok); return ok; }}},
        {"isempty", {1, 1, "isempty(value)", [](const QVariantList &a) -> QVariant {
             if (a[0].typeId() == QMetaType::QVariantList) return a[0].toList().isEmpty();
             if (a[0].typeId() == QMetaType::QVariantMap) return a[0].toMap().isEmpty();
             if (a[0].typeId() == qMetaTypeId<Table>()) return a[0].value<Table>().rows.isEmpty();
             return S(a, 0).trimmed().isEmpty();
         }}},
        {"default", {2, 2, "default(value, otherwise): when it's empty, or a variable that isn't set yet", [](const QVariantList &a) -> QVariant { return S(a, 0).trimmed().isEmpty() && a[0].typeId() != QMetaType::QVariantList ? a[1] : a[0]; }}},
    };
    return f;
}
}  // namespace ExprLib
