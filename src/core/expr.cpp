#include "core/expr.h"

#include "auto/exprlib.h"
#include "auto/table.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QUrl>
#include <cmath>

namespace Expr {

double toNum(const QVariant &v, bool *ok) {
    bool good = true;
    double d = 0;
    switch (v.typeId()) {
    case QMetaType::UnknownType: good = false; break;
    case QMetaType::Bool: d = v.toBool() ? 1 : 0; break;
    case QMetaType::QString: {
        const QString s = v.toString().trimmed();
        if (s.startsWith(QLatin1String("0x"), Qt::CaseInsensitive)) d = double(s.mid(2).toLongLong(&good, 16));
        else d = s.toDouble(&good);
        break;
    }
    default: d = v.toDouble(&good);
    }
    if (ok) *ok = good;
    return good ? d : 0;
}

bool truthy(const QVariant &v) {
    switch (v.typeId()) {
    case QMetaType::UnknownType: return false;
    case QMetaType::Bool: return v.toBool();
    case QMetaType::QString: {
        const QString s = v.toString();
        return !s.isEmpty() && s != QLatin1String("0") && s.compare(QLatin1String("false"), Qt::CaseInsensitive) != 0;
    }
    case QMetaType::QVariantList: return !v.toList().isEmpty();
    case QMetaType::QVariantMap: return !v.toMap().isEmpty();
    case QMetaType::QDateTime: return v.toDateTime().isValid();
    default:
        if (v.typeId() == qMetaTypeId<Table>()) return !v.value<Table>().rows.isEmpty();
        return v.toDouble() != 0;
    }
}

QString toStr(const QVariant &v) {
    switch (v.typeId()) {
    case QMetaType::UnknownType: return {};
    case QMetaType::Bool: return v.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    case QMetaType::Double: case QMetaType::Float: {
        const double d = v.toDouble();
        if (std::isfinite(d) && d == std::floor(d) && std::fabs(d) < 1e15) return QString::number(qint64(d));
        return QString::number(d, 'g', 12);
    }
    case QMetaType::QVariantList: {
        QStringList out;
        for (const QVariant &x : v.toList()) out << toStr(x);
        return out.join(QLatin1String(", "));
    }
    case QMetaType::QVariantMap: {
        QStringList out;
        const QVariantMap m = v.toMap();
        for (auto i = m.begin(); i != m.end(); ++i) out << i.key() + QLatin1String(": ") + toStr(i.value());
        return out.join(QLatin1String(", "));
    }
    case QMetaType::QDateTime: return Dates::text(v.toDateTime());
    case QMetaType::QDate: return v.toDate().toString(Qt::ISODate);
    default:
        if (v.typeId() == qMetaTypeId<Table>()) return v.value<Table>().toText().trimmed();
        return v.toString();
    }
}

static bool equal(const QVariant &a, const QVariant &b) {
    bool x, y;
    const double p = toNum(a, &x), q = toNum(b, &y);
    if (x && y) return p == q;
    if (a.typeId() == QMetaType::QVariantList && b.typeId() == QMetaType::QVariantList) {
        const QVariantList l = a.toList(), r = b.toList();
        if (l.size() != r.size()) return false;
        for (int i = 0; i < l.size(); ++i)
            if (!equal(l[i], r[i])) return false;
        return true;
    }
    return toStr(a).compare(toStr(b), Qt::CaseInsensitive) == 0;
}

static int compare(const QVariant &a, const QVariant &b) {
    bool x, y;
    const double p = toNum(a, &x), q = toNum(b, &y);
    if (x && y) return p < q ? -1 : p > q ? 1 : 0;
    return toStr(a).compare(toStr(b), Qt::CaseInsensitive);
}

// ---------------------------------------------------------------------------------------------- functions
using Fn = std::function<QVariant(const QVariantList &)>;
struct Def {
    int min, max;
    const char *help;
    Fn fn;
};

static QString S(const QVariantList &a, int i, const QString &d = {}) { return i < a.size() ? toStr(a[i]) : d; }
static double N(const QVariantList &a, int i, double d = 0) { return i < a.size() ? toNum(a[i]) : d; }

static QString readable(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) throw Error{QStringLiteral("can't read %1").arg(path)};
    return QString::fromUtf8(f.read(64 * 1024 * 1024));
}

static const QHash<QString, Def> &functions() {
    static const QHash<QString, Def> f = {
        {"abs", {1, 1, "abs(n)", [](const QVariantList &a) { return std::fabs(N(a, 0)); }}},
        {"min", {1, 99, "min(a, b, …)", [](const QVariantList &a) {
             QVariant m = a[0];
             for (const auto &x : a) if (compare(x, m) < 0) m = x;
             return m;
         }}},
        {"max", {1, 99, "max(a, b, …)", [](const QVariantList &a) {
             QVariant m = a[0];
             for (const auto &x : a) if (compare(x, m) > 0) m = x;
             return m;
         }}},
        {"round", {1, 2, "round(n, digits)", [](const QVariantList &a) {
             const double k = std::pow(10, N(a, 1));
             return std::round(N(a, 0) * k) / k;
         }}},
        {"floor", {1, 1, "floor(n)", [](const QVariantList &a) { return std::floor(N(a, 0)); }}},
        {"ceil", {1, 1, "ceil(n)", [](const QVariantList &a) { return std::ceil(N(a, 0)); }}},
        {"int", {1, 1, "int(n)", [](const QVariantList &a) { return std::trunc(N(a, 0)); }}},
        {"sqrt", {1, 1, "sqrt(n)", [](const QVariantList &a) { return std::sqrt(N(a, 0)); }}},
        {"sin", {1, 1, "sin(radians)", [](const QVariantList &a) { return std::sin(N(a, 0)); }}},
        {"cos", {1, 1, "cos(radians)", [](const QVariantList &a) { return std::cos(N(a, 0)); }}},
        {"atan2", {2, 2, "atan2(y, x)", [](const QVariantList &a) { return std::atan2(N(a, 0), N(a, 1)); }}},
        {"rand", {0, 2, "rand(a, b): a whole number from a to b; rand(): 0 to 1", [](const QVariantList &a) -> QVariant {
             auto *g = QRandomGenerator::global();
             if (a.isEmpty()) return g->generateDouble();
             const qint64 lo = a.size() > 1 ? qint64(N(a, 0)) : 1, hi = qint64(N(a, a.size() > 1 ? 1 : 0));
             return hi < lo ? double(lo) : double(lo + qint64(g->generateDouble() * double(hi - lo + 1)));
         }}},
        {"pick", {1, 99, "pick(a, b, …) or pick(list): one at random", [](const QVariantList &a) -> QVariant {
             const QVariantList l = a.size() == 1 && a[0].typeId() == QMetaType::QVariantList ? a[0].toList() : a;
             return l.isEmpty() ? QVariant() : l[QRandomGenerator::global()->bounded(int(l.size()))];
         }}},
        {"len", {1, 1, "len(text or list)", [](const QVariantList &a) {
             if (a[0].typeId() == qMetaTypeId<Table>()) return double(a[0].value<Table>().rows.size());
             if (a[0].typeId() == QMetaType::QVariantMap) return double(a[0].toMap().size());
             return double(a[0].typeId() == QMetaType::QVariantList ? a[0].toList().size() : toStr(a[0]).size());
         }}},
        {"upper", {1, 1, "upper(text)", [](const QVariantList &a) { return S(a, 0).toUpper(); }}},
        {"lower", {1, 1, "lower(text)", [](const QVariantList &a) { return S(a, 0).toLower(); }}},
        {"title", {1, 1, "title(text): First Letters Big", [](const QVariantList &a) {
             QString s = S(a, 0).toLower();
             bool start = true;
             for (QChar &c : s) {
                 if (start && c.isLetter()) c = c.toUpper();
                 start = !c.isLetterOrNumber() && c != QLatin1Char('\'');
             }
             return s;
         }}},
        {"trim", {1, 1, "trim(text)", [](const QVariantList &a) { return S(a, 0).trimmed(); }}},
        {"replace", {3, 3, "replace(text, find, with)", [](const QVariantList &a) { return S(a, 0).replace(S(a, 1), S(a, 2)); }}},
        {"left", {2, 2, "left(text, n)", [](const QVariantList &a) { return S(a, 0).left(int(N(a, 1))); }}},
        {"right", {2, 2, "right(text, n)", [](const QVariantList &a) { return S(a, 0).right(int(N(a, 1))); }}},
        {"substr", {2, 3, "substr(text, start, length): start counts from 0", [](const QVariantList &a) {
             return S(a, 0).mid(int(N(a, 1)), a.size() > 2 ? int(N(a, 2)) : -1);
         }}},
        {"find", {2, 2, "find(text, part): position, or -1", [](const QVariantList &a) {
             return double(S(a, 0).indexOf(S(a, 1), 0, Qt::CaseInsensitive));
         }}},
        {"contains", {2, 2, "contains(text or list, part)", [](const QVariantList &a) {
             if (a[0].typeId() == QMetaType::QVariantList) {
                 for (const auto &x : a[0].toList()) if (equal(x, a[1])) return true;
                 return false;
             }
             return S(a, 0).contains(S(a, 1), Qt::CaseInsensitive);
         }}},
        {"startswith", {2, 2, "startswith(text, part)", [](const QVariantList &a) { return S(a, 0).startsWith(S(a, 1), Qt::CaseInsensitive); }}},
        {"endswith", {2, 2, "endswith(text, part)", [](const QVariantList &a) { return S(a, 0).endsWith(S(a, 1), Qt::CaseInsensitive); }}},
        {"split", {2, 2, "split(text, separator)", [](const QVariantList &a) {
             QVariantList l;
             for (const QString &x : S(a, 0).split(S(a, 1))) l << x;
             return l;
         }}},
        {"lines", {1, 1, "lines(text)", [](const QVariantList &a) {
             QVariantList l;
             static const QRegularExpression nl(QStringLiteral("\r\n|\n|\r"));
             for (const QString &x : S(a, 0).split(nl)) l << x;
             return l;
         }}},
        {"join", {2, 2, "join(list, separator)", [](const QVariantList &a) {
             QStringList l;
             for (const auto &x : a[0].toList()) l << toStr(x);
             return l.join(S(a, 1));
         }}},
        {"range", {1, 3, "range(a, b, step): a list of numbers", [](const QVariantList &a) {
             double lo = a.size() > 1 ? N(a, 0) : 1, hi = N(a, a.size() > 1 ? 1 : 0), st = N(a, 2, hi >= lo ? 1 : -1);
             QVariantList l;
             if (st == 0) throw Error{QStringLiteral("range: the step is 0")};
             for (double x = lo; st > 0 ? x <= hi + 1e-9 : x >= hi - 1e-9; x += st) {
                 l << x;
                 if (l.size() > 1000000) throw Error{QStringLiteral("range: too long")};
             }
             return l;
         }}},
        {"append", {2, 2, "append(list, item)", [](const QVariantList &a) {
             QVariantList l = a[0].typeId() == QMetaType::QVariantList ? a[0].toList() : QVariantList();
             l.append(a[1]);  // append, not <<: a list item stays one item
             return l;
         }}},
        {"sort", {1, 1, "sort(list)", [](const QVariantList &a) {
             QVariantList l = a[0].toList();
             std::sort(l.begin(), l.end(), [](const QVariant &x, const QVariant &y) { return compare(x, y) < 0; });
             return l;
         }}},
        {"reverse", {1, 1, "reverse(text or list)", [](const QVariantList &a) -> QVariant {
             if (a[0].typeId() == QMetaType::QVariantList) {
                 QVariantList l = a[0].toList();
                 std::reverse(l.begin(), l.end());
                 return l;
             }
             QString s = S(a, 0);
             std::reverse(s.begin(), s.end());
             return s;
         }}},
        {"regex", {2, 3, "regex(text, pattern, group): what matched, or ''", [](const QVariantList &a) -> QVariant {
             const QRegularExpression re(S(a, 1));
             if (!re.isValid()) throw Error{QStringLiteral("regex: ") + re.errorString()};
             const auto m = re.match(S(a, 0));
             return m.hasMatch() ? m.captured(int(N(a, 2))) : QString();
         }}},
        {"regexreplace", {3, 3, "regexreplace(text, pattern, with)", [](const QVariantList &a) {
             const QRegularExpression re(S(a, 1));
             if (!re.isValid()) throw Error{QStringLiteral("regexreplace: ") + re.errorString()};
             return S(a, 0).replace(re, S(a, 2));
         }}},
        {"num", {1, 1, "num(text)", [](const QVariantList &a) { return N(a, 0); }}},
        {"str", {1, 1, "str(value)", [](const QVariantList &a) { return S(a, 0); }}},
        {"hex", {1, 1, "hex(n)", [](const QVariantList &a) { return QString::number(qint64(N(a, 0)), 16).toUpper(); }}},
        {"chr", {1, 1, "chr(code)", [](const QVariantList &a) {
             const char32_t c = char32_t(N(a, 0));
             return QString::fromUcs4(&c, 1);
         }}},
        {"ord", {1, 1, "ord(text)", [](const QVariantList &a) {
             const auto u = S(a, 0).toUcs4();
             return u.isEmpty() ? 0.0 : double(u[0]);
         }}},
        {"pad", {2, 3, "pad(text, width, fill)", [](const QVariantList &a) {
             return S(a, 0).rightJustified(int(N(a, 1)), S(a, 2, QStringLiteral("0")).left(1).isEmpty() ? QLatin1Char('0') : S(a, 2, QStringLiteral("0"))[0]);
         }}},
        {"repeat", {2, 2, "repeat(text, n)", [](const QVariantList &a) { return S(a, 0).repeated(qBound(0, int(N(a, 1)), 100000)); }}},
        {"if", {3, 3, "if(test, yes, no)", [](const QVariantList &a) { return truthy(a[0]) ? a[1] : a[2]; }}},
        {"now", {0, 1, "now('yyyy-MM-dd HH:mm:ss')", [](const QVariantList &a) {
             return QDateTime::currentDateTime().toString(S(a, 0, QStringLiteral("yyyy-MM-dd HH:mm:ss")));
         }}},
        {"date", {0, 2, "date('yyyy-MM-dd', days from today)", [](const QVariantList &a) {
             return QDate::currentDate().addDays(qint64(N(a, 1))).toString(S(a, 0, QStringLiteral("yyyy-MM-dd")));
         }}},
        {"time", {0, 1, "time('HH:mm')", [](const QVariantList &a) { return QTime::currentTime().toString(S(a, 0, QStringLiteral("HH:mm"))); }}},
        {"epoch", {0, 0, "epoch(): seconds since 1970", [](const QVariantList &) { return double(QDateTime::currentMSecsSinceEpoch()) / 1000; }}},
        {"env", {1, 1, "env('USERNAME')", [](const QVariantList &a) { return qEnvironmentVariable(S(a, 0).toUtf8().constData()); }}},
        {"exists", {1, 1, "exists(path)", [](const QVariantList &a) { return QFileInfo::exists(S(a, 0)); }}},
        {"read", {1, 1, "read(path): a text file's contents", [](const QVariantList &a) { return readable(S(a, 0)); }}},
        {"filename", {1, 1, "filename(path)", [](const QVariantList &a) { return QFileInfo(S(a, 0)).fileName(); }}},
        {"folder", {1, 1, "folder(path)", [](const QVariantList &a) { return QDir::toNativeSeparators(QFileInfo(S(a, 0)).path()); }}},
        {"urlencode", {1, 1, "urlencode(text)", [](const QVariantList &a) { return QString::fromLatin1(QUrl::toPercentEncoding(S(a, 0))); }}},
        {"base64", {1, 1, "base64(text)", [](const QVariantList &a) { return QString::fromLatin1(S(a, 0).toUtf8().toBase64()); }}},
        {"json", {2, 2, "json(text, 'a.b.0.c')", [](const QVariantList &a) -> QVariant {
             QJsonParseError e;
             const auto d = QJsonDocument::fromJson(S(a, 0).toUtf8(), &e);
             if (e.error != QJsonParseError::NoError) throw Error{QStringLiteral("json: ") + e.errorString()};
             QJsonValue v = d.isArray() ? QJsonValue(d.array()) : QJsonValue(d.object());
             for (const QString &k : S(a, 1).split(QLatin1Char('.'), Qt::SkipEmptyParts)) {
                 bool n;
                 const int i = k.toInt(&n);
                 v = v.isArray() && n ? v.toArray().at(i) : v.toObject().value(k);
             }
             if (v.isObject()) return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
             return v.toVariant();
         }}},
    };
    return f;
}

QStringList functionHelp() {
    QStringList l;
    for (const Def &d : functions()) l << QString::fromUtf8(d.help);
    for (const auto &d : ExprLib::functions()) l << QString::fromUtf8(d.help);
    l.sort();
    return l;
}

// ------------------------------------------------------------------------------------------------ parser
class Parser {
public:
    Parser(const QString &src, Env *env) : s(src), env(env) {}

    QVariant run() {
        const QVariant v = ternary();
        ws();
        if (i < s.size()) fail(QStringLiteral("unexpected “%1”").arg(s.mid(i, 12)));
        return v;
    }

private:
    const QString &s;
    Env *env;        // null: only the syntax is checked
    int i = 0;
    int skip = 0;    // > 0: inside a branch that isn't taken
    int depth = 0;

    [[noreturn]] void fail(const QString &m) const { throw Error{m}; }
    bool dead() const { return skip > 0 || !env; }
    void ws() { while (i < s.size() && s[i].isSpace()) ++i; }
    bool lit(const char *t) {
        ws();
        const QLatin1String l(t);
        if (!QStringView(s).mid(i).startsWith(l)) return false;
        i += int(l.size());
        return true;
    }
    bool word(const char *t) {
        ws();
        const QLatin1String l(t);
        if (!QStringView(s).mid(i).startsWith(l, Qt::CaseInsensitive)) return false;
        const int e = i + int(l.size());
        if (e < s.size() && (s[e].isLetterOrNumber() || s[e] == QLatin1Char('_'))) return false;
        i = e;
        return true;
    }
    QChar peek(int k = 0) const { return i + k < s.size() ? s[i + k] : QChar(); }

    struct Guard {
        int &d;
        Guard(int &x) : d(x) { if (++d > 200) throw Error{QStringLiteral("nested too deeply")}; }
        ~Guard() { --d; }
    };

    QVariant ternary() {
        Guard g(depth);
        const QVariant c = orExpr();
        if (!lit("?")) return c;
        const bool t = !dead() && truthy(c);
        if (!t) ++skip;
        const QVariant a = ternary();
        if (!t) --skip;
        if (!lit(":")) fail(QStringLiteral("“:” is missing"));
        if (t) ++skip;
        const QVariant b = ternary();
        if (t) --skip;
        return t ? a : b;
    }
    QVariant orExpr() {
        QVariant a = andExpr();
        while (lit("||") || word("or")) {
            const bool t = truthy(a);
            if (t) ++skip;
            const QVariant b = andExpr();
            if (t) --skip;
            a = t || truthy(b);
        }
        return a;
    }
    QVariant andExpr() {
        QVariant a = notExpr();
        while (lit("&&") || word("and")) {
            const bool t = truthy(a);
            if (!t) ++skip;
            const QVariant b = notExpr();
            if (!t) --skip;
            a = t && truthy(b);
        }
        return a;
    }
    QVariant notExpr() {
        Guard g(depth);
        ws();
        if ((peek() == QLatin1Char('!') && peek(1) != QLatin1Char('='))) {
            ++i;
            return !truthy(notExpr());
        }
        if (word("not")) return !truthy(notExpr());
        return cmp();
    }
    QVariant cmp() {
        QVariant a = add();
        for (;;) {
            if (lit("==")) a = equal(a, add());
            else if (lit("!=") || lit("<>")) a = !equal(a, add());
            else if (lit("<=")) a = compare(a, add()) <= 0;
            else if (lit(">=")) a = compare(a, add()) >= 0;
            else if (lit("<")) a = compare(a, add()) < 0;
            else if (lit(">")) a = compare(a, add()) > 0;
            else if (word("contains")) { const QVariant b = add(); a = dead() ? QVariant(false) : functions()["contains"].fn({a, b}); }
            else if (word("matches")) {
                const QVariant b = add();
                if (dead()) { a = false; continue; }
                const QRegularExpression re(toStr(b), QRegularExpression::CaseInsensitiveOption);
                if (!re.isValid()) fail(re.errorString());
                a = re.match(toStr(a)).hasMatch();
            }
            else return a;
        }
    }
    QVariant add() {
        QVariant a = mul();
        for (;;) {
            if (lit("+")) {
                const QVariant b = mul();
                bool x, y;
                const double p = toNum(a, &x), q = toNum(b, &y);
                // a text with spaces around it is there to be put beside the other one
                const auto loose = [](const QVariant &v) { return v.typeId() == QMetaType::QString && v.toString() != v.toString().trimmed(); };
                if (loose(a) || loose(b)) x = false;
                if (a.typeId() == QMetaType::QVariantList && b.typeId() == QMetaType::QVariantList) a = a.toList() + b.toList();
                else if (x && y) a = p + q;
                else a = toStr(a) + toStr(b);
            } else if (lit("-")) a = num(a) - num(mul());
            else return a;
        }
    }
    double num(const QVariant &v) const {
        if (dead()) return 0;
        bool ok;
        const double d = toNum(v, &ok);
        if (!ok) fail(v.isValid() ? QStringLiteral("“%1” isn't a number").arg(toStr(v)) : QStringLiteral("a value is missing"));
        return d;
    }
    QVariant mul() {
        QVariant a = unary();
        for (;;) {
            if (QStringView(s).mid(skipWs()).startsWith(QLatin1String("**"))) return a;
            if (lit("*")) a = num(a) * num(unary());
            else if (lit("/")) {
                const double d = num(unary());
                if (!dead() && d == 0) fail(QStringLiteral("division by zero"));
                a = dead() ? 0.0 : num(a) / d;
            } else if (lit("%")) {
                const double d = num(unary());
                if (!dead() && d == 0) fail(QStringLiteral("division by zero"));
                a = dead() ? 0.0 : std::fmod(num(a), d);
            } else return a;
        }
    }
    int skipWs() { ws(); return i; }
    QVariant unary() {
        Guard g(depth);
        ws();
        if (lit("-")) return -num(unary());
        if (lit("+")) return num(unary());
        return power();
    }
    QVariant power() {
        QVariant a = postfix();
        if (lit("**")) return std::pow(num(a), num(unary()));
        return a;
    }
    QVariant postfix() {
        QVariant a = primary();
        for (;;) {
            // row.Name: a part of a record, or a column of a table
            if (peek() == QLatin1Char('.') && (peek(1).isLetter() || peek(1) == QLatin1Char('_'))) {
                const int b = ++i;
                while (i < s.size() && (s[i].isLetterOrNumber() || s[i] == QLatin1Char('_'))) ++i;
                a = dead() ? QVariant() : member(a, s.mid(b, i - b));
                continue;
            }
            if (peek() != QLatin1Char('[')) break;
            ++i;
            const QVariant k = ternary();
            if (!lit("]")) fail(QStringLiteral("“]” is missing"));
            if (dead()) { a = QVariant(); continue; }
            bool isNum;
            toNum(k, &isNum);
            if (a.typeId() == QMetaType::QVariantMap || (a.typeId() == qMetaTypeId<Table>() && !isNum)) {
                a = member(a, toStr(k));
                continue;
            }
            int n = int(num(k));
            if (a.typeId() == qMetaTypeId<Table>()) {  // rows count from 0, as in a list
                const Table t = a.value<Table>();
                if (n < 0) n += int(t.rows.size());
                if (n < 0 || n >= t.rows.size()) fail(QStringLiteral("the table has no row %1").arg(toStr(k)));
                a = t.row(n);
                continue;
            }
            if (a.typeId() == QMetaType::QVariantList) {
                const QVariantList l = a.toList();
                if (n < 0) n += int(l.size());
                if (n < 0 || n >= l.size()) fail(QStringLiteral("the list has no item %1").arg(toStr(k)));
                a = l[n];
            } else {
                const QString t = toStr(a);
                if (n < 0) n += int(t.size());
                a = n >= 0 && n < t.size() ? QVariant(QString(t[n])) : QVariant(QString());
            }
        }
        return a;
    }
    QVariant member(const QVariant &a, const QString &name) const {
        if (a.typeId() == QMetaType::QVariantMap) {
            const QVariantMap m = a.toMap();
            for (auto x = m.begin(); x != m.end(); ++x)
                if (x.key().compare(name, Qt::CaseInsensitive) == 0) return x.value();
            for (auto x = m.begin(); x != m.end(); ++x) {  // "Unit price" as Unit_price
                QString k = x.key();
                for (QChar &c : k)
                    if (!c.isLetterOrNumber()) c = QLatin1Char('_');
                if (k.compare(name, Qt::CaseInsensitive) == 0) return x.value();
            }
            fail(QStringLiteral("there's no “%1” in it (there is: %2)").arg(name, QStringList(m.keys()).join(QStringLiteral(", "))));
        }
        if (a.typeId() == qMetaTypeId<Table>()) {
            const Table t = a.value<Table>();
            const int c = t.col(name);
            if (c >= 0) return t.column(c);
            if (name.compare(QLatin1String("rows"), Qt::CaseInsensitive) == 0) return double(t.rows.size());
            if (name.compare(QLatin1String("columns"), Qt::CaseInsensitive) == 0) return QVariant(t.cols);
            fail(QStringLiteral("the table has no column “%1” (it has: %2)").arg(name, t.cols.join(QStringLiteral(", "))));
        }
        if (a.typeId() == QMetaType::QVariantList) {  // of every record in a list
            QVariantList l;
            for (const QVariant &x : a.toList()) l.append(member(x, name));
            return l;
        }
        fail(QStringLiteral("“%1” isn't a record, so it has no “%2”").arg(toStr(a).left(40), name));
    }
    QVariant primary() {
        ws();
        if (i >= s.size()) fail(QStringLiteral("something is missing at the end"));
        const QChar c = s[i];
        if (c == QLatin1Char('(')) {
            ++i;
            const QVariant v = ternary();
            if (!lit(")")) fail(QStringLiteral("“)” is missing"));
            return v;
        }
        if (c == QLatin1Char('[')) {
            ++i;
            QVariantList l;
            if (!lit("]")) {
                do l.append(ternary()); while (lit(","));
                if (!lit("]")) fail(QStringLiteral("“]” is missing"));
            }
            return l;
        }
        if (c == QLatin1Char('"') || c == QLatin1Char('\'')) return string(c);
        if (c.isDigit() || (c == QLatin1Char('.') && peek(1).isDigit())) return number();
        if (c.isLetter() || c == QLatin1Char('_') || c == QLatin1Char('$')) return identifier();
        fail(QStringLiteral("unexpected “%1”").arg(c));
    }
    QVariant string(QChar q) {
        QString out;
        for (++i; i < s.size(); ++i) {
            if (s[i] == q) {
                ++i;
                return out;
            }
            // 'single quotes' are taken literally, so that Windows paths and regexes can be written as they are
            if (q == QLatin1Char('"') && s[i] == QLatin1Char('\\') && i + 1 < s.size()) {
                const QChar e = s[++i];
                if (e == QLatin1Char('n')) out += QLatin1Char('\n');
                else if (e == QLatin1Char('t')) out += QLatin1Char('\t');
                else if (e == q || e == QLatin1Char('\\')) out += e;
                else { out += QLatin1Char('\\'); out += e; }
            } else out += s[i];
        }
        fail(QStringLiteral("the closing quote is missing"));
    }
    QVariant number() {
        const int a = i;
        if (s[i] == QLatin1Char('0') && peek(1).toLower() == QLatin1Char('x')) {
            i += 2;
            while (i < s.size() && (s[i].isDigit() || (s[i].toLower() >= QLatin1Char('a') && s[i].toLower() <= QLatin1Char('f')))) ++i;
            return double(s.mid(a + 2, i - a - 2).toLongLong(nullptr, 16));
        }
        while (i < s.size() && s[i].isDigit()) ++i;
        if (peek() == QLatin1Char('.') && peek(1).isDigit()) {
            ++i;
            while (i < s.size() && s[i].isDigit()) ++i;
        }
        if (peek().toLower() == QLatin1Char('e') && (peek(1).isDigit() || ((peek(1) == QLatin1Char('-') || peek(1) == QLatin1Char('+')) && peek(2).isDigit()))) {
            i += 2;
            while (i < s.size() && s[i].isDigit()) ++i;
        }
        return s.mid(a, i - a).toDouble();
    }
    QVariant identifier() {
        if (s[i] == QLatin1Char('$')) ++i;
        const int a = i;
        while (i < s.size() && (s[i].isLetterOrNumber() || s[i] == QLatin1Char('_'))) ++i;
        const QString id = s.mid(a, i - a);
        const QString low = id.toLower();
        ws();
        if (peek() != QLatin1Char('(')) {
            if (low == QLatin1String("true")) return true;
            if (low == QLatin1String("false")) return false;
            if (dead()) return QVariant();
            return env->var(id);
        }
        ++i;
        QVariantList args;
        // if() only evaluates the side it needs
        const bool lazy = low == QLatin1String("if");
        if (low == QLatin1String("default") && !dead()) {  // of a variable that there may not be yet
            static const QRegularExpression bare(QStringLiteral("\\G\\s*([\\p{L}_][\\p{L}\\p{N}_]*)\\s*,"));
            const auto m = bare.match(s, i);
            if (m.hasMatch()) {
                QVariant v;
                try {
                    v = env->var(m.captured(1));
                } catch (const Error &) {
                }
                args.append(v);
                i = int(m.capturedEnd());
            }
        }
        if (!args.isEmpty() || !lit(")")) {
            do {
                const bool off = lazy && !args.isEmpty() && truthy(args[0]) == (args.size() == 2);
                if (off) ++skip;
                args.append(ternary());
                if (off) --skip;
            } while (lit(","));
            if (!lit(")")) fail(QStringLiteral("“)” is missing after %1(").arg(id));
        }
        const auto it = functions().constFind(low);
        if (it != functions().constEnd()) {
            if (args.size() < it->min || args.size() > it->max) fail(QStringLiteral("use it like %1").arg(QString::fromUtf8(it->help)));
            return dead() ? QVariant() : it->fn(args);
        }
        const auto more = ExprLib::functions().constFind(low);
        if (more != ExprLib::functions().constEnd()) {
            if (args.size() < more->min || args.size() > more->max) fail(QStringLiteral("use it like %1").arg(QString::fromUtf8(more->help)));
            return dead() ? QVariant() : more->fn(args);
        }
        if (dead()) return QVariant();
        QVariant out;
        QString err;
        if (!env->call(low, args, out, err)) fail(QStringLiteral("there is no function %1()").arg(id));
        if (!err.isEmpty()) fail(err);
        return out;
    }
};

QVariant eval(const QString &src, Env &env) { return Parser(src, &env).run(); }

QString check(const QString &src) {
    try {
        Parser(src, nullptr).run();
    } catch (const Error &e) {
        return e.text;
    }
    return {};
}

QString interpolate(const QString &text, Env &env) {
    if (!text.contains(QLatin1Char('{')) && !text.contains(QLatin1String("}}"))) return text;
    QString out;
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (c == QLatin1Char('{') && i + 1 < text.size() && text[i + 1] == QLatin1Char('{')) {
            out += c;
            ++i;
        } else if (c == QLatin1Char('}') && i + 1 < text.size() && text[i + 1] == QLatin1Char('}')) {
            out += c;
            ++i;
        } else if (c == QLatin1Char('{')) {
            int j = i + 1;
            QChar q;
            for (; j < text.size(); ++j) {  // a brace inside a string doesn't end the expression
                if (!q.isNull()) {
                    if (q == QLatin1Char('"') && text[j] == QLatin1Char('\\')) ++j;
                    else if (text[j] == q) q = QChar();
                } else if (text[j] == QLatin1Char('"') || text[j] == QLatin1Char('\'')) q = text[j];
                else if (text[j] == QLatin1Char('}')) break;
            }
            if (j >= text.size()) {  // no closing brace: ordinary text
                out += text.mid(i);
                break;
            }
            const QString inner = text.mid(i + 1, j - i - 1);
            // not an expression (code, JSON…): ordinary text
            if (inner.trimmed().isEmpty() || !check(inner).isEmpty()) out += QLatin1Char('{') + inner + QLatin1Char('}');
            else out += toStr(eval(inner, env));
            i = j;
        } else out += c;
    }
    return out;
}
}  // namespace Expr
