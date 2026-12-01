// Actions for tables, lists, records, JSON, CSV, XML and text, and what all of Automation's actions share.
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLocale>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStringDecoder>
#include <QXmlStreamReader>
#include <algorithm>

#include "auto/autodefs.h"
#include "auto/exprlib.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

using namespace P;

// ================================================================================================ shared
namespace A {
QVariant value(Run &run, J p, const char *k) {
    const QString s = run.raw(p, k).trimmed();
    if (s.isEmpty()) return {};
    return Expr::eval(s, run);
}

Table table(Run &run, J p, const char *k) {
    const QString s = run.raw(p, k).trimmed();
    if (s.isEmpty()) throw RunError{QStringLiteral("no table was chosen")};
    const QVariant v = Expr::eval(s, run);
    if (!v.isValid()) throw RunError{QStringLiteral("“%1” is empty").arg(s)};
    return Table::from(v);
}

void store(Run &run, J p, const char *k, const QVariant &v) {
    if (!run.raw(p, k).trimmed().isEmpty()) run.setVar(run.raw(p, k), v);
}

QString path(Run &run, J p, const char *k) {
    QString s = run.text(p, k).trimmed();
    if (s.size() > 1 && s.startsWith(QLatin1Char('"')) && s.endsWith(QLatin1Char('"'))) s = s.mid(1, s.size() - 2);
    if (s.isEmpty()) throw RunError{QStringLiteral("no file or folder was chosen")};
    static const QRegularExpression env(QStringLiteral("%(\\w+)%"));
    for (int guard = 0; guard < 20; ++guard) {
        const auto m = env.match(s);
        if (!m.hasMatch()) break;
        const QString v = qEnvironmentVariable(m.captured(1).toUtf8().constData());
        if (v.isEmpty()) break;
        s.replace(m.capturedStart(), m.capturedLength(), v);
    }
    if (s.startsWith(QLatin1String("~/")) || s.startsWith(QLatin1String("~\\"))) s = QDir::homePath() + s.mid(1);
    return QDir::toNativeSeparators(QDir::cleanPath(s));
}

QString existing(Run &run, J p, const char *k) {
    const QString f = path(run, p, k);
    if (!QFileInfo::exists(f)) throw RunError{QStringLiteral("there's no file %1").arg(f)};
    return f;
}

void makeFolderFor(const QString &file) {
    const QString d = QFileInfo(file).absolutePath();
    if (!QDir().mkpath(d)) throw RunError{QStringLiteral("the folder %1 can't be made").arg(d)};
}

QVariantMap record(Run &run, J p, const char *k) {
    const QString s = run.raw(p, k).trimmed();
    if (s.isEmpty()) return {};
    QVariant v;
    try {
        v = Expr::eval(s, run);
    } catch (const Expr::Error &) {
        if (!s.contains(QLatin1Char('\n')) && !s.contains(QLatin1Char(':')) && !s.contains(QLatin1Char('='))) throw;
        v = run.text(p, k);
    }
    if (v.typeId() == QMetaType::QVariantMap) return v.toMap();
    if (v.typeId() == qMetaTypeId<Table>()) {
        const Table t = v.value<Table>();
        if (t.rows.isEmpty()) throw RunError{QStringLiteral("the table is empty")};
        return t.row(0);
    }
    QVariantMap m;
    for (const QString &l : Expr::toStr(v).split(QLatin1Char('\n'))) {
        const int a = int(l.indexOf(QLatin1Char(':'))), b = int(l.indexOf(QLatin1Char('='))), i = a < 0 ? b : b < 0 ? a : qMin(a, b);
        if (i > 0) m.insert(l.left(i).trimmed(), l.mid(i + 1).trimmed());
    }
    if (m.isEmpty()) throw RunError{QStringLiteral("“%1” isn't a record").arg(s.left(60))};
    return m;
}

QString quoted(J p, const char *k) { return D::txt(p, k); }
Param var(const char *label, const char *def, const char *id) { return of(PT::Var, id, label, QString::fromUtf8(def)); }
Param tableParam(const char *label, const char *id, const char *def) { return of(PT::Expr, id, label, QString::fromUtf8(def)).hint("A table from another action, or a list of records"); }
}  // namespace A

static QString readText(const QString &f, const QString &enc) {
    QFile x(f);
    if (!x.open(QIODevice::ReadOnly)) throw RunError{QStringLiteral("%1 can't be read: %2").arg(f, x.errorString())};
    const QByteArray b = x.readAll();
    if (enc == QLatin1String("utf16") || b.startsWith("\xFF\xFE")) return QStringDecoder(QStringDecoder::Utf16)(b);
    if (enc != QLatin1String("ansi")) {
        auto utf = QStringDecoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
        const QString s = utf(b);
        if (enc == QLatin1String("utf8") || !utf.hasError()) return s;
    }
    const int n = MultiByteToWideChar(CP_ACP, 0, b.constData(), int(b.size()), nullptr, 0);
    QString w(n, Qt::Uninitialized);
    MultiByteToWideChar(CP_ACP, 0, b.constData(), int(b.size()), reinterpret_cast<wchar_t *>(w.data()), n);
    return w;
}

static void writeText(const QString &f, const QString &s, bool append, bool bom = false) {
    A::makeFolderFor(f);
    if (append) {
        QFile x(f);
        if (!x.open(QIODevice::Append) || x.write(s.toUtf8()) < 0) throw RunError{QStringLiteral("%1 can't be written: %2").arg(f, x.errorString())};
        return;
    }
    QSaveFile x(f);
    if (!x.open(QIODevice::WriteOnly)) throw RunError{QStringLiteral("%1 can't be written: %2").arg(f, x.errorString())};
    if (bom) x.write("\xEF\xBB\xBF");
    x.write(s.toUtf8());
    if (!x.commit()) throw RunError{QStringLiteral("%1 can't be written: %2").arg(f, x.errorString())};
}

static QVariant xmlToMap(QXmlStreamReader &x) {  // the element the reader stands on
    QVariantMap m;
    for (const auto &a : x.attributes()) m.insert(QLatin1Char('@') + a.name().toString(), a.value().toString());
    QString text;
    while (!x.atEnd()) {
        x.readNext();
        if (x.isStartElement()) {
            const QString n = x.name().toString();
            const QVariant v = xmlToMap(x);
            if (m.contains(n)) {
                QVariant &was = m[n];
                if (was.typeId() != QMetaType::QVariantList) was = QVariantList{was};
                QVariantList l = was.toList();
                l.append(v);
                was = l;
            } else m.insert(n, v);
        } else if (x.isCharacters()) text += x.text();
        else if (x.isEndElement()) break;
    }
    text = text.trimmed();
    if (m.isEmpty()) return text;
    if (!text.isEmpty()) m.insert(QStringLiteral("text"), text);
    return m;
}

// ================================================================================================ tables
void D::data(Registry &r) {
    Adder add(r, "Tables and lists", "table");
    const auto var = [](const char *label = "Store it in", const char *def = "data") { return A::var(label, def); };

    add("tb.make", "Make a table", {text("cols", "Columns", "Name, Amount"), lines("rows", "Rows").hint("One per line, parts with commas. May stay empty"), var()}, [](J p, LibP) { return QStringLiteral("%1 = table: %2").arg(D::str(p, "var"), D::str(p, "cols")); },
        [](Run &run, const Action &a) {
            const QString rows = run.text(a.p, "rows").trimmed();
            Table t = Table::fromCsv(run.text(a.p, "cols") + QLatin1Char('\n') + rows, QStringLiteral(","), true);
            for (QString &c : t.cols) c = c.trimmed();
            for (auto &x : t.rows)
                for (QVariant &v : x)
                    if (v.typeId() == QMetaType::QString) v = v.toString().trimmed();
            A::store(run, a.p, "var", t.toVariant());
        });
    add("tb.addrow", "Add a row", {A::var("To the table", "data", "table"), lines("row", "Row", "Name: {name}\nAmount: {amount}").hint("One part per line: Column: value. {braces} for expressions"), of(PT::Expr, "record", "Or a record").hint("For example item, or map('Name', 'Ann')")},
        [](J p, LibP) { return QStringLiteral("%1 + a row").arg(D::str(p, "table")); },
        [](Run &run, const Action &a) {
            Table t;
            QVariant v;
            QString err;
            run.call(QStringLiteral("defined"), {run.raw(a.p, "table")}, v, err);
            if (v.toBool()) t = Table::from(run.var(run.raw(a.p, "table")));
            if (!run.raw(a.p, "record").trimmed().isEmpty()) t.addRow(Expr::eval(run.raw(a.p, "record"), run));
            else {
                QVariantMap m;
                for (const QString &l : run.raw(a.p, "row").split(QLatin1Char('\n'))) {  // the columns in the order they're written
                    const int i = int(l.indexOf(QLatin1Char(':')));
                    if (i <= 0) continue;
                    const QString k = Expr::interpolate(l.left(i).trimmed(), run), x = Expr::interpolate(l.mid(i + 1).trimmed(), run);
                    if (t.rows.isEmpty() && t.col(k) < 0) t.cols << k;
                    m.insert(k, x);
                }
                if (m.isEmpty()) throw RunError{QStringLiteral("the row is empty")};
                t.addRow(m);
            }
            run.setVar(run.raw(a.p, "table"), t.toVariant());
        },
        "Makes the table when there is none yet");
    add("tb.set", "Change a cell", {A::var("In the table", "data", "table"), num("row", "Row", 1).hint("1 is the first one. -1: the last"), text("col", "Column"), of(PT::Expr, "value", "Value")}, [](J p, LibP) { return QStringLiteral("%1: row %2, %3 = %4").arg(D::str(p, "table"), D::n(p, "row"), D::str(p, "col"), D::str(p, "value")); },
        [](Run &run, const Action &a) {
            Table t = Table::from(run.var(run.raw(a.p, "table")));
            int n = run.integer(a.p, "row", 1);
            if (n < 0) n += int(t.rows.size()) + 1;
            if (n < 1 || n > t.rows.size()) throw RunError{QStringLiteral("the table has no row %1").arg(n)};
            int c = t.col(run.text(a.p, "col"));
            if (c < 0) c = t.addCol(run.text(a.p, "col"));
            t.fit();
            t.rows[n - 1][c] = A::value(run, a.p, "value");
            run.setVar(run.raw(a.p, "table"), t.toVariant());
        });
    add("tb.filter", "Keep some rows", {A::tableParam(), of(PT::Expr, "where", "Where", QStringLiteral("Amount > 100")).hint("About each row: its columns are variables. Status == 'Open' and Amount >= 50. [Unit price] is Unit_price"), var()}, [](J p, LibP) { return QStringLiteral("%1 = %2 where %3").arg(D::str(p, "var"), D::str(p, "table"), D::str(p, "where")); },
        [](Run &run, const Action &a) { A::store(run, a.p, "var", Tables::filtered(A::table(run, a.p, "table"), run.raw(a.p, "where"), run).toVariant()); });
    add("tb.sort", "Sort", {A::tableParam("Table or list"), text("by", "By").hint("Region, -Amount: first by region, then by amount from high to low. Empty for a list"), check("down", "From high to low"), var()}, [](J p, LibP) { return QStringLiteral("%1 = %2 by %3").arg(D::str(p, "var"), D::str(p, "table"), D::str(p, "by", "value")); },
        [](Run &run, const Action &a) {
            const QVariant v = A::value(run, a.p, "table");
            const bool down = run.flag(a.p, "down");
            if (v.typeId() == QMetaType::QVariantList && !Table::is(v)) {
                QVariantList l = v.toList();
                std::stable_sort(l.begin(), l.end(), [&](const QVariant &x, const QVariant &y) { return down ? Tables::compare(x, y) > 0 : Tables::compare(x, y) < 0; });
                A::store(run, a.p, "var", l);
                return;
            }
            const Table t = Table::from(v);
            A::store(run, a.p, "var", Tables::sorted(t, run.text(a.p, "by").trimmed().isEmpty() ? t.cols.value(0) : run.text(a.p, "by"), down).toVariant());
        });
    add("tb.group", "Group and add up", {A::tableParam(), text("by", "For each", "Region"), choice("how", "Take the", {{"sum", "Sum"}, {"count", "Count"}, {"avg", "Average"}, {"min", "Lowest"}, {"max", "Highest"}, {"list", "List of all"}}), text("what", "Of", "Amount"), var()}, [](J p, LibP) { return QStringLiteral("%1 = %2 of %3 for each %4").arg(D::str(p, "var"), D::pick(actionDefs(), "tb.group", p, "how").toLower(), D::str(p, "what", "rows"), D::str(p, "by")); },
        [](Run &run, const Action &a) { A::store(run, a.p, "var", Tables::grouped(A::table(run, a.p, "table"), run.text(a.p, "by").split(QLatin1Char(',')), run.text(a.p, "what"), run.raw(a.p, "how")).toVariant()); });
    add("tb.join", "Join two tables", {A::tableParam("Table"), A::tableParam("With", "other", "other"), text("on", "Where the same", "Id").hint("A column of both, or: Id = Customer id"), choice("how", "Keep", {{"left", "All of the first one"}, {"inner", "What is in both"}, {"missing", "What is only in the first one"}, {"both", "Everything"}}), var()}, [](J p, LibP) { return QStringLiteral("%1 = %2 with %3 on %4").arg(D::str(p, "var"), D::str(p, "table"), D::str(p, "other"), D::str(p, "on")); },
        [](Run &run, const Action &a) { A::store(run, a.p, "var", Tables::joined(A::table(run, a.p, "table"), A::table(run, a.p, "other"), run.text(a.p, "on"), run.raw(a.p, "how")).toVariant()); },
        "Looks up every row's partner in another table, as VLOOKUP does");
    add("tb.compare", "Compare two tables", {A::tableParam("Before", "table", "before"), A::tableParam("After", "other", "after"), text("key", "Rows are the same by", "Id"), var("Store the differences in", "changes")}, [](J p, LibP) { return QStringLiteral("%1 = what changed between %2 and %3").arg(D::str(p, "var"), D::str(p, "table"), D::str(p, "other")); },
        [](Run &run, const Action &a) { A::store(run, a.p, "var", Tables::difference(A::table(run, a.p, "table"), A::table(run, a.p, "other"), run.text(a.p, "key")).toVariant()); },
        "What was added, removed or changed");
    add("tb.compute", "Add a worked-out column", {A::tableParam(), text("name", "Column", "Total"), of(PT::Expr, "value", "Value", QStringLiteral("Amount * 1.2")).hint("About each row: its columns are variables, n is its number"), var()}, [](J p, LibP) { return QStringLiteral("%1.%2 = %3").arg(D::str(p, "var"), D::str(p, "name"), D::str(p, "value")); },
        [](Run &run, const Action &a) { A::store(run, a.p, "var", Tables::computed(A::table(run, a.p, "table"), run.text(a.p, "name"), run.raw(a.p, "value"), run).toVariant()); });
    add("tb.columns", "Choose and rename columns", {A::tableParam(), text("cols", "Columns", "Name, Amount as Total"), var()}, [](J p, LibP) { return QStringLiteral("%1 = %2: %3").arg(D::str(p, "var"), D::str(p, "table"), D::str(p, "cols")); },
        [](Run &run, const Action &a) { A::store(run, a.p, "var", Tables::selected(A::table(run, a.p, "table"), run.text(a.p, "cols")).toVariant()); });
    add("tb.unique", "Remove duplicates", {A::tableParam("Table or list"), text("by", "The same by").hint("Columns with commas. Empty: all of them"), var()}, [](J p, LibP) { return QStringLiteral("%1 = %2, each once").arg(D::str(p, "var"), D::str(p, "table")); },
        [](Run &run, const Action &a) {
            const QVariant v = A::value(run, a.p, "table");
            if (v.typeId() == QMetaType::QVariantList && !Table::is(v)) A::store(run, a.p, "var", ExprLib::functions()[QStringLiteral("unique")].fn({v}));
            else A::store(run, a.p, "var", Tables::unique(Table::from(v), run.text(a.p, "by").split(QLatin1Char(','), Qt::SkipEmptyParts)).toVariant());
        });
    add("tb.append", "Put tables together", {A::tableParam("Table"), A::tableParam("And", "other", "other"), var()}, [](J p, LibP) { return QStringLiteral("%1 = %2 and %3").arg(D::str(p, "var"), D::str(p, "table"), D::str(p, "other")); },
        [](Run &run, const Action &a) {
            Table t = A::table(run, a.p, "table");
            t.addRow(A::table(run, a.p, "other").toVariant());
            A::store(run, a.p, "var", t.toVariant());
        },
        "One below the other, by the names of their columns");
    add("tb.clean", "Tidy a table", {A::tableParam(), check("trim", "Remove spaces at the ends", true), check("empty", "Remove empty rows", true), check("numbers", "Turn numbers in text into numbers"), text("fill", "Put into empty cells"), var()}, [](J p, LibP) { return QStringLiteral("%1 = %2, tidied").arg(D::str(p, "var"), D::str(p, "table")); },
        [](Run &run, const Action &a) {
            Table t = A::table(run, a.p, "table"), o;
            o.cols = t.cols;
            t.fit();
            const bool trim = run.flag(a.p, "trim"), empty = run.flag(a.p, "empty"), numbers = run.flag(a.p, "numbers");
            const QString fill = run.text(a.p, "fill");
            for (auto x : std::as_const(t.rows)) {
                bool any = false;
                for (QVariant &v : x) {
                    if (v.typeId() == QMetaType::QString) {
                        QString s = v.toString();
                        if (trim) s = s.replace(QChar(0xA0), QLatin1Char(' ')).trimmed();
                        v = s;
                        bool ok = false;
                        if (numbers && !s.isEmpty()) {
                            const double d = ExprLib::money(s, &ok);
                            static const QRegularExpression like(QStringLiteral("^[\\s\\d.,'()€$£¥+-]*\\d[\\s\\d.,'()€$£¥%-]*$"));
                            if (ok && like.match(s).hasMatch() && !(s.size() > 1 && s[0] == QLatin1Char('0') && s[1].isDigit())) v = d;
                        }
                    }
                    const bool is = !Expr::toStr(v).isEmpty();
                    any |= is;
                    if (!is && !fill.isEmpty()) v = fill;
                }
                if (any || !empty) o.rows.append(x);
            }
            A::store(run, a.p, "var", o.toVariant());
        });
    add("tb.turn", "Swap rows and columns", {A::tableParam(), var()}, [](J p, LibP) { return QStringLiteral("%1 = %2, turned").arg(D::str(p, "var"), D::str(p, "table")); }, [](Run &run, const Action &a) { A::store(run, a.p, "var", Tables::transposed(A::table(run, a.p, "table")).toVariant()); });
    add("tb.text", "Turn a table into text", {A::tableParam(), choice("as", "As", {{"text", "Text in columns"}, {"csv", "CSV"}, {"html", "HTML, for a mail"}, {"md", "Markdown"}, {"json", "JSON"}, {"tsv", "Tabs, to paste into Excel"}}), var("Store it in", "text")}, [](J p, LibP) { return QStringLiteral("%1 = %2 as %3").arg(D::str(p, "var"), D::str(p, "table"), D::pick(actionDefs(), "tb.text", p, "as")); },
        [](Run &run, const Action &a) {
            const Table t = A::table(run, a.p, "table");
            const QString k = run.raw(a.p, "as");
            A::store(run, a.p, "var", k == QLatin1String("csv") ? t.toCsv() : k == QLatin1String("html") ? t.toHtml() : k == QLatin1String("md") ? t.toMarkdown() : k == QLatin1String("json") ? ExprLib::jsonText(t.toVariant(), true) : k == QLatin1String("tsv") ? t.toCsv(QStringLiteral("\t")) : t.toText());
        });
    add("tb.parse", "Read a table from text", {lines("text", "Text", "{clipboard()}"), choice("as", "It is", {{"auto", "CSV, or copied from Excel"}, {"json", "JSON"}, {"html", "HTML: its first table"}}), check("header", "The first row has the names of the columns", true).when("as=auto"), num("n", "Which table", 1).when("as=html"), var()}, [](J p, LibP) { return QStringLiteral("%1 = table in %2").arg(D::str(p, "var"), D::txt(p, "text")); },
        [](Run &run, const Action &a) {
            const QString s = run.text(a.p, "text");
            if (A::lit(a.p, "as", "html")) {
                const auto l = Table::fromHtml(s);
                const int n = run.integer(a.p, "n", 1);
                if (n < 1 || n > l.size()) throw RunError{QStringLiteral("there's no table %1 in it").arg(n)};
                A::store(run, a.p, "var", l[n - 1].toVariant());
            } else if (A::lit(a.p, "as", "json")) {
                QJsonParseError e;
                const auto d = QJsonDocument::fromJson(s.toUtf8(), &e);
                if (e.error != QJsonParseError::NoError) throw RunError{QStringLiteral("JSON: ") + e.errorString()};
                A::store(run, a.p, "var", Table::fromJson(d.isArray() ? QJsonValue(d.array()) : QJsonValue(d.object())).toVariant());
            } else A::store(run, a.p, "var", Table::fromCsv(s, {}, run.flag(a.p, "header")).toVariant());
        });
    add("tb.show", "Look at a table", {A::tableParam(), text("title", "Title", "Table"), check("wait", "Wait until it's closed", true)}, [](J p, LibP) { return QStringLiteral("Show %1").arg(D::str(p, "table")); },
        [](Run &run, const Action &a) {
            const Table t = A::table(run, a.p, "table");
            const QJsonObject q{{"kind", "table"}, {"title", run.text(a.p, "title")}, {"cols", QJsonArray::fromStringList(t.cols)}, {"csv", t.toCsv()}};
            if (run.flag(a.p, "wait")) run.host.ask(q, run);
            else run.host.show(q);
        });
    add("ls.add", "Add to a list", {A::var("List", "list"), of(PT::Expr, "value", "Value"), choice("where", "Where", {{"end", "At the end"}, {"start", "At the start"}})}, [](J p, LibP) { return QStringLiteral("%1 + %2").arg(D::str(p, "var"), D::str(p, "value")); },
        [](Run &run, const Action &a) {
            QVariantList l;
            QVariant v;
            QString err;
            run.call(QStringLiteral("defined"), {run.raw(a.p, "var")}, v, err);
            if (v.toBool()) {
                v = run.var(run.raw(a.p, "var"));
                l = v.typeId() == QMetaType::QVariantList ? v.toList() : QVariantList{v};
            }
            const QVariant x = A::value(run, a.p, "value");
            if (A::lit(a.p, "where", "start")) l.prepend(x);
            else l.append(x);
            run.setVar(run.raw(a.p, "var"), l);
        },
        "Makes the list when there is none yet");
    add("ls.edit", "Change a list", {A::var("List", "list"), choice("do", "Do", {{"shuffle", "Shuffle it"}, {"reverse", "Turn it round"}, {"removeat", "Remove an item by number"}, {"remove", "Remove a value"}, {"clear", "Empty it"}, {"empties", "Remove empty items"}}), of(PT::Expr, "value", "Which").when("do=removeat|remove")}, [](J p, LibP) { return QStringLiteral("%1: %2").arg(D::str(p, "var"), D::pick(actionDefs(), "ls.edit", p, "do").toLower()); },
        [](Run &run, const Action &a) {
            QVariantList l = run.var(run.raw(a.p, "var")).toList();
            const QString k = run.raw(a.p, "do");
            if (k == QLatin1String("shuffle")) std::shuffle(l.begin(), l.end(), *QRandomGenerator::global());
            else if (k == QLatin1String("reverse")) std::reverse(l.begin(), l.end());
            else if (k == QLatin1String("clear")) l.clear();
            else if (k == QLatin1String("empties")) l.removeIf([](const QVariant &v) { return Expr::toStr(v).trimmed().isEmpty(); });
            else if (k == QLatin1String("remove")) l = ExprLib::functions()[QStringLiteral("remove")].fn({l, A::value(run, a.p, "value")}).toList();
            else {
                int n = int(Expr::toNum(A::value(run, a.p, "value")));
                if (n < 0) n += int(l.size()) + 1;
                if (n < 1 || n > l.size()) throw RunError{QStringLiteral("the list has no item %1").arg(n)};
                l.removeAt(n - 1);
            }
            run.setVar(run.raw(a.p, "var"), l);
        });
    add("rec.make", "Make a record", {A::var("Store it in", "record"), lines("parts", "Parts", "Name: Ann\nCity: {city}").hint("One per line: Name: value")}, [](J p, LibP) { return QStringLiteral("%1 = record").arg(D::str(p, "var")); },
        [](Run &run, const Action &a) {
            QVariantMap m;
            for (const QString &l : run.raw(a.p, "parts").split(QLatin1Char('\n'))) {
                const int i = int(l.indexOf(QLatin1Char(':')));
                if (i > 0) m.insert(l.left(i).trimmed(), Expr::interpolate(l.mid(i + 1).trimmed(), run));
            }
            A::store(run, a.p, "var", m);
        });
    add("rec.set", "Change a record", {A::var("Record", "record"), text("name", "Part"), of(PT::Expr, "value", "Value")}, [](J p, LibP) { return QStringLiteral("%1.%2 = %3").arg(D::str(p, "var"), D::str(p, "name"), D::str(p, "value")); },
        [](Run &run, const Action &a) { run.setVar(run.raw(a.p, "var"), ExprLib::functions()[QStringLiteral("with")].fn({run.var(run.raw(a.p, "var")), run.text(a.p, "name"), A::value(run, a.p, "value")})); });

    // ---- files with data in them
    Adder file(r, "Data files", "folder");
    file("csv.read", "Read a CSV file", {of(PT::File, "file", "File"), choice("sep", "Parts are separated by", {{"", "Find out"}, {",", "Commas"}, {";", "Semicolons"}, {"\\t", "Tabs"}, {"|", "Bars |"}}), check("header", "The first row has the names of the columns", true), choice("enc", "Written in", {{"", "Find out"}, {"utf8", "UTF-8"}, {"ansi", "Windows' own (ANSI)"}, {"utf16", "UTF-16"}}), var()}, [](J p, LibP) { return QStringLiteral("%1 = %2").arg(D::str(p, "var"), D::file(p, "file")); },
        [](Run &run, const Action &a) { A::store(run, a.p, "var", Table::fromCsv(readText(A::existing(run, a.p, "file"), run.raw(a.p, "enc")), run.raw(a.p, "sep"), run.flag(a.p, "header")).toVariant()); });
    file("csv.write", "Write a CSV file", {A::tableParam(), of(PT::SaveFile, "file", "File"), choice("sep", "Separate by", {{",", "Commas"}, {";", "Semicolons"}, {"\\t", "Tabs"}}), choice("how", "If it's there", {{"replace", "Replace it"}, {"append", "Add to it"}}), check("bom", "So that Excel reads accents", true)}, [](J p, LibP) { return QStringLiteral("%1 → %2").arg(D::str(p, "table"), D::file(p, "file")); },
        [](Run &run, const Action &a) {
            const QString f = A::path(run, a.p, "file");
            const bool add = A::lit(a.p, "how", "append") && QFileInfo::exists(f) && QFileInfo(f).size() > 0;
            writeText(f, A::table(run, a.p, "table").toCsv(run.raw(a.p, "sep"), !add), add, run.flag(a.p, "bom"));
        });
    file("json.read", "Read JSON", {choice("from", "From", {{"file", "A file"}, {"text", "Text"}}), of(PT::File, "file", "File").when("from=file"), lines("text", "Text").when("from=text"), text("path", "Only this part").hint("customer.address.0.city"), var("Store it in", "json")}, [](J p, LibP) { return QStringLiteral("%1 = JSON %2").arg(D::str(p, "var"), A::lit(p, "from", "file") ? D::file(p, "file") : D::txt(p, "text")); },
        [](Run &run, const Action &a) {
            const QString s = A::lit(a.p, "from", "file") ? readText(A::existing(run, a.p, "file"), QStringLiteral("utf8")) : run.text(a.p, "text");
            QJsonParseError e;
            const auto d = QJsonDocument::fromJson(s.trimmed().toUtf8(), &e);
            if (e.error != QJsonParseError::NoError) throw RunError{QStringLiteral("JSON: ") + e.errorString()};
            QJsonValue v = d.isArray() ? QJsonValue(d.array()) : QJsonValue(d.object());
            for (const QString &k : run.text(a.p, "path").split(QLatin1Char('.'), Qt::SkipEmptyParts)) {
                bool n;
                const int i = k.toInt(&n);
                v = v.isArray() && n ? v.toArray().at(i) : v.toObject().value(k);
            }
            if (v.isUndefined()) throw RunError{QStringLiteral("there's no “%1” in it").arg(run.text(a.p, "path"))};
            A::store(run, a.p, "var", ExprLib::fromJson(v));
        },
        "Records and lists: use json.name, json.items[0].price, or For each");
    file("json.write", "Write JSON", {of(PT::Expr, "value", "Value", QStringLiteral("data")), of(PT::SaveFile, "file", "File"), check("pretty", "Easy to read", true)}, [](J p, LibP) { return QStringLiteral("%1 → %2").arg(D::str(p, "value"), D::file(p, "file")); },
        [](Run &run, const Action &a) { writeText(A::path(run, a.p, "file"), ExprLib::jsonText(A::value(run, a.p, "value"), run.flag(a.p, "pretty")) + QLatin1Char('\n'), false); });
    file("xml.read", "Read XML", {choice("from", "From", {{"file", "A file"}, {"text", "Text"}}), of(PT::File, "file", "File").when("from=file"), lines("text", "Text").when("from=text"), var("Store it in", "xml")}, [](J p, LibP) { return QStringLiteral("%1 = XML").arg(D::str(p, "var")); },
        [](Run &run, const Action &a) {
            QXmlStreamReader x(A::lit(a.p, "from", "file") ? readText(A::existing(run, a.p, "file"), QString()) : run.text(a.p, "text"));
            QVariant v;
            while (!x.atEnd() && !v.isValid()) {
                x.readNext();
                if (x.isStartElement()) {
                    QVariantMap m;
                    const QString n = x.name().toString();
                    m.insert(n, xmlToMap(x));
                    v = m;
                }
            }
            if (x.hasError()) throw RunError{QStringLiteral("XML, line %1: %2").arg(x.lineNumber()).arg(x.errorString())};
            A::store(run, a.p, "var", v);
        },
        "Records: xml.order.customer, attributes as @id");
    file("ini.read", "Read a setting", {of(PT::File, "file", "File").hint("An .ini file"), text("section", "Section"), text("key", "Name"), text("def", "Otherwise"), var("Store it in", "value")}, [](J p, LibP) { return QStringLiteral("%1 = [%2] %3").arg(D::str(p, "var"), D::str(p, "section"), D::str(p, "key")); },
        [](Run &run, const Action &a) {
            QString out = run.text(a.p, "def"), sec;
            const QString ws = run.text(a.p, "section").trimmed(), wk = run.text(a.p, "key").trimmed();
            for (QString l : readText(A::existing(run, a.p, "file"), QString()).split(QLatin1Char('\n'))) {
                l = l.trimmed();
                if (l.startsWith(QLatin1Char('[')) && l.endsWith(QLatin1Char(']'))) sec = l.mid(1, l.size() - 2);
                else if (const int i = int(l.indexOf(QLatin1Char('='))); i > 0 && sec.compare(ws, Qt::CaseInsensitive) == 0 && l.left(i).trimmed().compare(wk, Qt::CaseInsensitive) == 0) out = l.mid(i + 1).trimmed();
            }
            A::store(run, a.p, "var", out);
        });
    file("ini.write", "Write a setting", {of(PT::SaveFile, "file", "File"), text("section", "Section"), text("key", "Name"), text("value", "Value")}, [](J p, LibP) { return QStringLiteral("[%1] %2 = %3").arg(D::str(p, "section"), D::str(p, "key"), D::str(p, "value")); },
        [](Run &run, const Action &a) {
            const QString f = A::path(run, a.p, "file"), ws = run.text(a.p, "section").trimmed(), wk = run.text(a.p, "key").trimmed(), line = wk + QLatin1Char('=') + run.text(a.p, "value");
            QStringList ls = QFileInfo::exists(f) ? readText(f, QString()).remove(QLatin1Char('\r')).split(QLatin1Char('\n')) : QStringList();
            QString sec;
            int end = ws.isEmpty() ? 0 : -1;
            bool done = false;
            for (int i = 0; i < ls.size() && !done; ++i) {
                const QString l = ls[i].trimmed();
                if (l.startsWith(QLatin1Char('[')) && l.endsWith(QLatin1Char(']'))) sec = l.mid(1, l.size() - 2);
                const bool here = sec.compare(ws, Qt::CaseInsensitive) == 0;
                if (here && !l.isEmpty()) end = i + 1;
                if (const int e = int(l.indexOf(QLatin1Char('='))); here && e > 0 && l.left(e).trimmed().compare(wk, Qt::CaseInsensitive) == 0) {
                    ls[i] = line;
                    done = true;
                }
            }
            if (!done && end >= 0) ls.insert(end, line);
            else if (!done) ls << QLatin1Char('[') + ws + QLatin1Char(']') << line;
            writeText(f, ls.join(QStringLiteral("\r\n")), false);
        });
}

// ================================================================================================= text
void D::texts(Registry &r) {
    Adder add(r, "Text", "text");
    const Param out = A::var("Store it in", "text");

    add("tx.replace", "Replace in a text", {lines("text", "Text", "{text}"), text("find", "Find"), text("with", "Replace with"), choice("how", "How", {{"text", "As it's written"}, {"nocase", "In any case"}, {"regex", "A pattern"}}), out}, [](J p, LibP) { return QStringLiteral("%1 → %2").arg(D::txt(p, "find"), D::txt(p, "with")); },
        [](Run &run, const Action &a) {
            QString s = run.text(a.p, "text");
            const QString f = A::lit(a.p, "how", "regex") ? run.raw(a.p, "find") : run.text(a.p, "find"), w = run.text(a.p, "with");
            if (A::lit(a.p, "how", "regex")) {
                const QRegularExpression re(f, QRegularExpression::MultilineOption | QRegularExpression::UseUnicodePropertiesOption);
                if (!re.isValid()) throw RunError{QStringLiteral("pattern: ") + re.errorString()};
                s.replace(re, w);
            } else if (!f.isEmpty()) s.replace(f, w, A::lit(a.p, "how", "nocase") ? Qt::CaseInsensitive : Qt::CaseSensitive);
            A::store(run, a.p, "var", s);
        });
    add("tx.extract", "Find in a text", {lines("text", "Text", "{text}"), choice("what", "Find", {{"email", "E-mail addresses"}, {"url", "Web addresses"}, {"date", "Dates"}, {"amount", "Amounts of money"}, {"number", "Numbers"}, {"phone", "Phone numbers"}, {"iban", "Bank accounts (IBAN)"}, {"percent", "Percentages"}, {"after", "What comes after a word"}, {"between", "What is between two marks"}, {"regex", "A pattern"}}),
         text("mark", "Word or mark", "Total:").when("what=after|between"), text("mark2", "Up to").when("what=between").hint("Empty: the end of the line"), text("pattern", "Pattern", "INV-(\\d+)").when("what=regex").hint("What is in the first ( ) is taken"), choice("which", "Take", {{"first", "The first one"}, {"last", "The last one"}, {"all", "All, as a list"}}), choice("fail", "If there's none", {{"empty", "Carry on with nothing"}, {"error", "Stop with an error"}}), out},
        [](J p, LibP) { return QStringLiteral("%1 = %2 in the text").arg(D::str(p, "var"), A::lit(p, "what", "after") || A::lit(p, "what", "between") ? QStringLiteral("after ") + D::txt(p, "mark") : A::lit(p, "what", "regex") ? D::txt(p, "pattern") : D::pick(actionDefs(), "tx.extract", p, "what").toLower()); },
        [](Run &run, const Action &a) {
            const QString s = run.text(a.p, "text"), k = run.raw(a.p, "what");
            QVariantList l;
            if (k == QLatin1String("regex")) {
                const QRegularExpression re(run.raw(a.p, "pattern"), QRegularExpression::MultilineOption | QRegularExpression::UseUnicodePropertiesOption);
                if (!re.isValid()) throw RunError{QStringLiteral("pattern: ") + re.errorString()};
                auto it = re.globalMatch(s);
                while (it.hasNext()) {
                    const auto m = it.next();
                    l << m.captured(m.lastCapturedIndex() >= 1 ? 1 : 0);
                }
            } else if (k == QLatin1String("after") || k == QLatin1String("between")) {
                const QString m = run.text(a.p, "mark"), e = k == QLatin1String("between") ? run.text(a.p, "mark2") : QString();
                if (m.isEmpty()) throw RunError{QStringLiteral("no word was given")};
                for (int i = int(s.indexOf(m, 0, Qt::CaseInsensitive)); i >= 0;) {
                    const int b = i + int(m.size());
                    int to = int(e.isEmpty() ? s.indexOf(QLatin1Char('\n'), b) : s.indexOf(e, b, Qt::CaseInsensitive));
                    if (to < 0 && !e.isEmpty()) break;
                    if (to < 0) to = int(s.size());
                    l << s.mid(b, to - b).trimmed();
                    i = int(s.indexOf(m, to, Qt::CaseInsensitive));
                }
            } else l = ExprLib::functions()[QStringLiteral("extract")].fn({s, k}).toList();
            if (l.isEmpty() && A::lit(a.p, "fail", "error")) throw RunError{QStringLiteral("it isn't in the text")};
            A::store(run, a.p, "var", A::lit(a.p, "which", "all") ? QVariant(l) : l.isEmpty() ? QVariant(QString()) : A::lit(a.p, "which", "last") ? l.last() : l.first());
        },
        "Invoice numbers, totals, dates, addresses: out of a mail, a PDF or a page");
    add("tx.change", "Change a text", {lines("text", "Text", "{text}"), choice("how", "How", {{"upper", "CAPITALS"}, {"lower", "small letters"}, {"title", "Every Word Big"}, {"sentence", "First word of a sentence big"}, {"trim", "Without spaces at the ends"}, {"simplify", "Without double spaces"}, {"ascii", "Without accents"}, {"reverse", "Backwards"}, {"html", "Without HTML"}, {"safe", "Fit for a file name"}, {"snake", "with_underscores"}, {"quote", "\"In quotes\""}}), out}, [](J p, LibP) { return QStringLiteral("%1: %2").arg(D::str(p, "var"), D::pick(actionDefs(), "tx.change", p, "how")); },
        [](Run &run, const Action &a) {
            QString s = run.text(a.p, "text");
            const QString k = run.raw(a.p, "how");
            const auto fn = [&](const char *f) { return ExprLib::functions()[QLatin1String(f)].fn({s}).toString(); };
            if (k == QLatin1String("upper")) s = s.toUpper();
            else if (k == QLatin1String("lower")) s = s.toLower();
            else if (k == QLatin1String("title")) {
                s = s.toLower();
                bool start = true;
                for (QChar &c : s) {
                    if (start && c.isLetter()) c = c.toUpper();
                    start = !c.isLetterOrNumber() && c != QLatin1Char('\'');
                }
            } else if (k == QLatin1String("sentence")) {
                s = s.toLower();
                bool start = true;
                for (QChar &c : s) {
                    if (start && c.isLetter()) c = c.toUpper(), start = false;
                    if (c == QLatin1Char('.') || c == QLatin1Char('!') || c == QLatin1Char('?') || c == QLatin1Char('\n')) start = true;
                }
            } else if (k == QLatin1String("trim")) s = s.trimmed();
            else if (k == QLatin1String("simplify")) s = s.simplified();
            else if (k == QLatin1String("ascii")) s = fn("ascii");
            else if (k == QLatin1String("reverse")) std::reverse(s.begin(), s.end());
            else if (k == QLatin1String("html")) s = ExprLib::htmlText(s);
            else if (k == QLatin1String("safe")) s = ExprLib::safeName(s);
            else if (k == QLatin1String("snake")) s = fn("ascii").toLower().replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("_"));
            else if (k == QLatin1String("quote")) s = QLatin1Char('"') + s.replace(QLatin1Char('"'), QLatin1String("\\\"")) + QLatin1Char('"');
            A::store(run, a.p, "var", s);
        });
    add("tx.lines", "Work on the lines of a text", {lines("text", "Text", "{clipboard()}"), choice("how", "Do", {{"sort", "Sort them"}, {"unique", "Remove duplicates"}, {"empties", "Remove empty ones"}, {"number", "Number them"}, {"reverse", "Turn them round"}, {"shuffle", "Shuffle them"}, {"join", "Join them"}, {"with", "Put something before and after each"}, {"keep", "Keep those with a text"}, {"drop", "Remove those with a text"}, {"first", "Only the first few"}}), text("mark", "Text", ", ").when("how=join|keep|drop"), text("before", "Before", "'").when("how=with"), text("after", "After", "',").when("how=with"), num("n", "How many", 10).when("how=first"), out},
        [](J p, LibP) { return QStringLiteral("%1 = lines: %2").arg(D::str(p, "var"), D::pick(actionDefs(), "tx.lines", p, "how").toLower()); },
        [](Run &run, const Action &a) {
            QStringList l = run.text(a.p, "text").remove(QLatin1Char('\r')).split(QLatin1Char('\n'));
            const QString k = run.raw(a.p, "how"), m = run.text(a.p, "mark");
            if (k == QLatin1String("sort")) std::stable_sort(l.begin(), l.end(), [](const QString &x, const QString &y) { return Tables::compare(x, y) < 0; });
            else if (k == QLatin1String("unique")) l.removeDuplicates();
            else if (k == QLatin1String("empties")) l.removeIf([](const QString &x) { return x.trimmed().isEmpty(); });
            else if (k == QLatin1String("number"))
                for (int i = 0; i < l.size(); ++i) l[i] = QStringLiteral("%1. %2").arg(i + 1).arg(l[i]);
            else if (k == QLatin1String("reverse")) std::reverse(l.begin(), l.end());
            else if (k == QLatin1String("shuffle")) std::shuffle(l.begin(), l.end(), *QRandomGenerator::global());
            else if (k == QLatin1String("with"))
                for (QString &x : l) x = run.text(a.p, "before") + x + run.text(a.p, "after");
            else if (k == QLatin1String("keep")) l.removeIf([&](const QString &x) { return !x.contains(m, Qt::CaseInsensitive); });
            else if (k == QLatin1String("drop")) l.removeIf([&](const QString &x) { return x.contains(m, Qt::CaseInsensitive); });
            else if (k == QLatin1String("first")) l = l.mid(0, qMax(0, run.integer(a.p, "n", 10)));
            if (k == QLatin1String("join")) {
                l.removeIf([](const QString &x) { return x.trimmed().isEmpty(); });
                A::store(run, a.p, "var", l.join(m));
            } else A::store(run, a.p, "var", l.join(QLatin1Char('\n')));
        },
        "A column copied from Excel into a list for a program, for example");
    add("tx.split", "Split a text", {lines("text", "Text", "{text}"), text("by", "At", ",").hint("Empty: at every line. \\t is a tab"), check("trim", "Without spaces at the ends", true), A::var("Store the list in", "parts")}, [](J p, LibP) { return QStringLiteral("%1 = text split at %2").arg(D::str(p, "var"), D::txt(p, "by")); },
        [](Run &run, const Action &a) {
            QString by = run.text(a.p, "by");
            by.replace(QLatin1String("\\t"), QLatin1String("\t")).replace(QLatin1String("\\n"), QLatin1String("\n"));
            QVariantList l;
            for (const QString &x : run.text(a.p, "text").remove(QLatin1Char('\r')).split(by.isEmpty() ? QStringLiteral("\n") : by)) l << (run.flag(a.p, "trim") ? x.trimmed() : x);
            A::store(run, a.p, "var", l);
        });
    add("tx.join", "Join a list", {of(PT::Expr, "list", "List", QStringLiteral("list")), text("by", "With", ", ").hint("\\n is a new line"), out}, [](J p, LibP) { return QStringLiteral("%1 = %2 joined").arg(D::str(p, "var"), D::str(p, "list")); },
        [](Run &run, const Action &a) {
            QString by = run.text(a.p, "by");
            by.replace(QLatin1String("\\t"), QLatin1String("\t")).replace(QLatin1String("\\n"), QLatin1String("\n"));
            QStringList l;
            for (const QVariant &v : A::value(run, a.p, "list").toList()) l << Expr::toStr(v);
            A::store(run, a.p, "var", l.join(by));
        });
    add("tx.fill", "Fill in a text template", {lines("text", "Template", "Dear {{Name}},\n\nyour order {{Order}} is on its way."), of(PT::Expr, "data", "With", QStringLiteral("row")).hint("A record: {{Name}} becomes its Name"), out}, [](J p, LibP) { return QStringLiteral("%1 = template with %2").arg(D::str(p, "var"), D::str(p, "data")); },
        [](Run &run, const Action &a) {
            QString s = run.raw(a.p, "text");
            const QVariantMap m = A::record(run, a.p, "data");
            for (auto i = m.begin(); i != m.end(); ++i) s.replace(QStringLiteral("{{%1}}").arg(i.key()), Expr::toStr(i.value()), Qt::CaseInsensitive);
            A::store(run, a.p, "var", s);
        });
    add("tx.random", "Make a random text", {choice("what", "Make", {{"password", "A password"}, {"uuid", "A unique ID"}, {"digits", "Digits"}, {"letters", "Letters"}}), num("n", "Length", 16).range(1, 500).when("what!=uuid"), out}, [](J p, LibP) { return QStringLiteral("%1 = random").arg(D::str(p, "var")); },
        [](Run &run, const Action &a) {
            const QString k = run.raw(a.p, "what");
            if (k == QLatin1String("uuid")) {
                A::store(run, a.p, "var", ExprLib::functions()[QStringLiteral("uuid")].fn({}));
                return;
            }
            const QString set = k == QLatin1String("digits") ? QStringLiteral("0123456789") : k == QLatin1String("letters") ? QStringLiteral("abcdefghijklmnopqrstuvwxyz") : QStringLiteral("abcdefghijkmnpqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ23456789!#%+-=?@");
            QString s;
            for (int i = qBound(1, run.integer(a.p, "n", 16), 500); i > 0; --i) s += set[QRandomGenerator::system()->bounded(int(set.size()))];
            A::store(run, a.p, "var", s);
        });
    Adder date(r, "Date and time", "clock");
    date("dt.add", "Work out a date", {text("date", "From", "today").hint("today, now, 2026-12-31, or an {expression}"), num("n", "Add", 7), choice("unit", "", {{"days", "Days"}, {"workdays", "Working days"}, {"weeks", "Weeks"}, {"months", "Months"}, {"years", "Years"}, {"hours", "Hours"}, {"minutes", "Minutes"}}), text("format", "Written as", "yyyy-MM-dd").hint("dd.MM.yyyy, dddd, d MMMM yyyy, HH:mm"), A::var("Store it in", "date")}, [](J p, LibP) { return QStringLiteral("%1 = %2 + %3 %4").arg(D::str(p, "var"), D::str(p, "date"), D::n(p, "n"), D::str(p, "unit")); },
        [](Run &run, const Action &a) {
            const QVariant v = ExprLib::functions()[QStringLiteral("dateadd")].fn({run.text(a.p, "date"), run.num(a.p, "n"), run.raw(a.p, "unit")});
            A::store(run, a.p, "var", Dates::text(Dates::parse(v.toString()), run.text(a.p, "format")));
        });
    date("dt.diff", "Time between two dates", {text("from", "From", "today"), text("to", "To", "2026-12-31"), choice("unit", "In", {{"days", "Days"}, {"workdays", "Working days"}, {"hours", "Hours"}, {"minutes", "Minutes"}, {"weeks", "Weeks"}, {"months", "Months"}, {"years", "Years"}}), A::var("Store it in", "days")}, [](J p, LibP) { return QStringLiteral("%1 = %2 to %3").arg(D::str(p, "var"), D::str(p, "from"), D::str(p, "to")); },
        [](Run &run, const Action &a) { A::store(run, a.p, "var", ExprLib::functions()[QStringLiteral("datediff")].fn({run.text(a.p, "from"), run.text(a.p, "to"), run.raw(a.p, "unit")})); });
    date("dt.format", "Write a date another way", {text("date", "Date", "{date}"), text("format", "As", "dd.MM.yyyy"), A::var("Store it in", "date")}, [](J p, LibP) { return QStringLiteral("%1 as %2").arg(D::str(p, "date"), D::str(p, "format")); },
        [](Run &run, const Action &a) { A::store(run, a.p, "var", ExprLib::functions()[QStringLiteral("dateformat")].fn({run.text(a.p, "date"), run.text(a.p, "format")})); });
}
