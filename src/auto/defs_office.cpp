// Actions for Excel, Word and PowerPoint. They use the programs themselves, in the background, in a copy of their own: what's open
// on the screen isn't touched, unless a flow attaches to it.
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include "auto/autodefs.h"
#include "auto/com.h"
#include "auto/exprlib.h"

using namespace P;
using Com::Args;
using Com::Obj;
using Com::Val;

static const int XLUP = -4162;

// ================================================================================================= sessions
namespace {
struct App : Resource {
    Obj app;
    bool ours = true;
    int open = 0;       // documents of ours
    const char *kind = "";
    ~App() override {
        if (!app || !ours) return;
        try {
            if (open <= 0) app.call("Quit");
            else app.put("Visible", true);  // something was left open for the user
        } catch (const Com::Error &) {
        }
    }
};
struct Doc : Resource {
    std::shared_ptr<App> app;
    Obj doc;
    QString end = QStringLiteral("close");  // close, save, leave
    bool ours = true, closed = false;
    void close(bool save) {
        if (closed) return;
        closed = true;
        --app->open;
        try {
            if (save) doc.call("Save");
        } catch (...) {
            if (ours) try { shut(); } catch (const Com::Error &) {}
            throw;
        }
        shut();
    }
    virtual void shut() = 0;
    ~Doc() override = default;
    void over() {
        if (closed || !ours || end == QLatin1String("leave")) return;
        try {
            close(end == QLatin1String("save"));
        } catch (const Com::Error &) {
        }
    }
};
struct Book : Doc {
    void shut() override { doc.call("Close", {false}); }
    ~Book() override { over(); }
};
struct WordDoc : Doc {
    void shut() override { doc.call("Close", {0}); }
    ~WordDoc() override { over(); }
};
struct Show : Doc {
    void shut() override { doc.call("Close"); }
    ~Show() override { over(); }
};

template <class T>
std::shared_ptr<App> appFor(Run &run, const char *progId, const char *name) {
    Com::ensure(run);
    const QString key = QStringLiteral("app:") + QLatin1String(name);
    if (auto a = run.resource<App>(key)) return a;
    auto a = std::make_shared<App>();
    a->app = Obj::create(progId);
    a->kind = name;
    run.keep(key, a);
    return a;
}

std::shared_ptr<App> excel(Run &run) {
    const bool fresh = !run.resource<App>(QStringLiteral("app:excel"));
    auto a = appFor<Book>(run, "Excel.Application", "excel");
    if (fresh) {
        a->app.put("DisplayAlerts", false);
        a->app.put("ScreenUpdating", true);
    }
    return a;
}
std::shared_ptr<App> word(Run &run) {
    const bool fresh = !run.resource<App>(QStringLiteral("app:word"));
    auto a = appFor<WordDoc>(run, "Word.Application", "word");
    if (fresh) a->app.put("DisplayAlerts", 0);
    return a;
}
std::shared_ptr<App> powerpoint(Run &run) {
    const bool fresh = !run.resource<App>(QStringLiteral("app:powerpoint"));
    // there's only ever one PowerPoint: if it runs already it's the user's
    const bool there = fresh && [&] { Com::ensure(run); return bool(Obj::running("PowerPoint.Application")); }();
    auto a = appFor<Show>(run, "PowerPoint.Application", "powerpoint");
    if (there) a->ours = false;
    return a;
}

template <class T>
std::shared_ptr<T> doc(Run &run, J p, const char *what) {
    const QString name = run.text(p, "doc").trimmed();
    if (auto d = run.resource<T>(name); d && !d->closed) return d;
    throw RunError{name.isEmpty() ? QStringLiteral("no %1 is open yet").arg(QLatin1String(what)) : QStringLiteral("no %1 called “%2” is open").arg(QLatin1String(what), name)};
}
std::shared_ptr<Book> book(Run &run, J p) { return doc<Book>(run, p, "workbook"); }
std::shared_ptr<WordDoc> wdoc(Run &run, J p) { return doc<WordDoc>(run, p, "Word document"); }
std::shared_ptr<Show> show(Run &run, J p) { return doc<Show>(run, p, "presentation"); }

Obj sheetOf(Run &run, const Obj &wb, J p, const char *k = "sheet") {
    const QString s = run.text(p, k).trimmed();
    if (s.isEmpty()) return wb.obj("ActiveSheet");
    bool n;
    const int i = s.toInt(&n);
    const Obj sheets = wb.obj("Worksheets");
    for (const Obj &x : sheets.all())
        if (x.str("Name").compare(s, Qt::CaseInsensitive) == 0) return x;
    if (n && i >= 1 && i <= int(sheets.num("Count"))) return sheets.obj("Item", {i});
    QStringList names;
    for (const Obj &x : sheets.all()) names << x.str("Name");
    throw RunError{QStringLiteral("there's no sheet “%1” (there is: %2)").arg(s, names.join(QStringLiteral(", ")))};
}

// "B2", "A1:D20", "Prices" (a name), "Sheet2!A1"; empty: all that's used
Obj rangeOf(Run &run, const Obj &wb, J p, const char *k = "range") {
    QString r = run.text(p, k).trimmed();
    Obj sh;
    if (r.contains(QLatin1Char('!'))) {
        const QString n = r.section(QLatin1Char('!'), 0, 0).remove(QLatin1Char('\''));
        sh = sheetOf(run, wb, QJsonObject{{"x", n}}, "x");
        r = r.section(QLatin1Char('!'), 1);
    } else sh = sheetOf(run, wb, p);
    if (r.isEmpty()) return sh.obj("UsedRange");
    try {
        return sh.obj("Range", {r});
    } catch (const Com::Error &) {
        // the name of a table
        for (const Obj &t : sh.obj("ListObjects").all())
            if (t.str("Name").compare(r, Qt::CaseInsensitive) == 0) return t.obj("Range");
        throw RunError{QStringLiteral("“%1” isn't a range of cells").arg(r)};
    }
}

int lastRow(const Obj &sheet, bool row = true) {
    const Obj f = sheet.obj("Cells").obj("Find", {"*", Val::none(), -4123, 2, row ? 1 : 2, 2});
    return f ? int(f.num(row ? "Row" : "Column")) : 0;
}

QString columnName(int c) {
    QString s;
    for (; c > 0; c = (c - 1) / 26) s.prepend(QChar('A' + (c - 1) % 26));
    return s;
}

int bgr(const QString &hex) {
    const QString h = QString(hex).remove(QLatin1Char('#'));
    bool ok;
    const int v = h.toInt(&ok, 16);
    if (!ok || h.size() != 6) throw RunError{QStringLiteral("“%1” isn't a colour").arg(hex)};
    return (v & 0xff) << 16 | (v & 0xff00) | v >> 16;
}

// numbers as numbers, but 00123 and long ones stay text
QVariant cellValue(const QVariant &v, bool *text) {
    if (v.typeId() != QMetaType::QString) return v;
    const QString s = v.toString();
    static const QRegularExpression num(QStringLiteral("^-?(0|[1-9]\\d{0,14})(\\.\\d+)?$")), zero(QStringLiteral("^0\\d+$|^\\d{16,}$|^\\+\\d"));
    if (num.match(s).hasMatch()) return s.toDouble();
    if (zero.match(s).hasMatch() && text) *text = true;
    return s;
}

void writeBlock(const Obj &start, const QVariantList &rows, bool asText) {
    const int nr = int(rows.size());
    int nc = 0;
    for (const QVariant &r : rows) nc = qMax(nc, int(r.toList().size()));
    if (!nr || !nc) return;
    QVariantList out;
    QVector<bool> keep(nc, asText);
    for (const QVariant &r : rows) {
        QVariantList l = r.toList();
        for (int c = 0; c < l.size(); ++c) {
            bool t = false;
            const QVariant x = cellValue(l[c], &t);
            if (t) keep[c] = true;
            if (!asText) l[c] = x;
        }
        out.append(QVariant(l));
    }
    const Obj range = start.obj("Resize", {nr, nc});
    for (int c = 0; c < nc; ++c)
        if (keep[c]) range.obj("Columns", {c + 1}).put("NumberFormat", "@");
    for (int c = 0; c < nc; ++c)  // what is kept as text goes in as it was
        if (keep[c] && !asText)
            for (int r = 0; r < nr; ++r) {
                QVariantList l = out[r].toList();
                const QVariantList was = rows[r].toList();
                if (c < l.size()) l[c] = Expr::toStr(was[c]);
                out[r] = l;
            }
    range.put("Value", Val(QVariant(out)));
}

Table readTable(const Obj &range, bool header) {
    const QVariant v = range.get("Value");
    QVariantList rows = v.typeId() == QMetaType::QVariantList ? v.toList() : QVariantList{QVariant(QVariantList{v})};
    // empty rows at the end
    while (!rows.isEmpty()) {
        bool any = false;
        for (const QVariant &x : rows.last().toList()) any |= !Expr::toStr(x).isEmpty();
        if (any) break;
        rows.removeLast();
    }
    return Table::from(QVariant(rows), header);
}

// ---- a template: {{Name}} in a document
QString plain(const QVariant &v) {
    if (v.typeId() == QMetaType::QDateTime || v.typeId() == QMetaType::QDate) return QLocale::system().toString(v.toDate(), QLocale::ShortFormat);
    return Expr::toStr(v);
}

int replaceInStory(const Obj &story, const QString &find, QString with, bool matchCase, bool whole) {
    with.replace(QLatin1String("\r\n"), QLatin1String("\n")).replace(QLatin1Char('\n'), QChar(11));  // a new line, not a new paragraph
    int n = 0;
    Obj rng = story.obj("Duplicate");
    for (; n < 100000; ++n) {
        const Obj f = rng.obj("Find");
        f.call("ClearFormatting");
        const bool hit = f.call("Execute", {find.left(255), matchCase, whole, false, false, false, true, 0}).toBool();
        if (!hit) break;
        rng.put("Text", with);
        rng.call("Collapse", {0});
        const int at = int(rng.num("Start"));
        rng = story.obj("Duplicate");
        if (at >= int(rng.num("End"))) return n + 1;
        rng.put("Start", at);
    }
    return n;
}

int replaceAll(const Obj &d, const QString &find, const QString &with, bool matchCase, bool whole) {
    int n = 0;
    // the text, headers, footers, text boxes…
    for (int k = 1; k <= 11; ++k) {
        Obj story;
        try {
            story = d.obj("StoryRanges", {k});
        } catch (const Com::Error &) {
            continue;
        }
        for (int guard = 0; story && guard < 200; ++guard) {
            n += replaceInStory(story, find, with, matchCase, whole);
            story = story.obj("NextStoryRange");
        }
    }
    return n;
}

const Param book_ = text("doc", "Workbook").hint("The name it was given when it was opened. Empty: the last one");
const Param sheet_ = text("sheet", "Sheet").hint("Name or number. Empty: the one that's in front");
const Param wdoc_ = text("doc", "Document").hint("The name it was given when it was opened. Empty: the last one");
const Param show_ = text("doc", "Presentation").hint("The name it was given when it was opened. Empty: the last one");
const Param end_ = choice("end", "When the flow ends", {{"close", "Close it without saving"}, {"save", "Save and close it"}, {"leave", "Leave it open for me"}});

QString nameFor(Run &run, J p, const QString &file) {
    const QString n = run.text(p, "name").trimmed();
    return n.isEmpty() ? QFileInfo(file).completeBaseName() : n;
}
QString nativePath(const QString &p) { return QDir::toNativeSeparators(QFileInfo(p).absoluteFilePath()); }
}  // namespace

// ================================================================================================= Excel
static void excelActions(Registry &r) {
    Adder add(r, "Excel", "table");
    const auto g = [](const std::function<void(Run &, const Action &)> &f) -> Exec { return [f](Run &run, const Action &a) { Com::guard([&] { f(run, a); }); }; };

    add("xl.open", "Open a workbook", {choice("how", "Which", {{"file", "A file"}, {"new", "A new one"}, {"attach", "One that's open in Excel now"}}), of(PT::File, "file", "File").when("how=file"), text("window", "Part of its name").when("how=attach").hint("Empty: the one in front"),
         check("create", "Make it if it isn't there").when("how=file"), check("visible", "Show Excel").when("how!=attach"), check("readonly", "Only for reading").when("how=file"), text("password", "Password").when("how=file"), end_, text("name", "Call it").hint("For the actions that use it, when several are open")},
        [](J p, LibP) { return A::lit(p, "how", "new") ? QStringLiteral("New workbook") : A::lit(p, "how", "attach") ? QStringLiteral("Workbook that's open: %1").arg(D::str(p, "window", "the one in front")) : QStringLiteral("Open %1").arg(D::file(p, "file")); },
        g([](Run &run, const Action &a) {
            auto b = std::make_shared<Book>();
            if (A::lit(a.p, "how", "attach")) {
                Com::ensure(run);
                auto app = std::make_shared<App>();
                app->app = Obj::running("Excel.Application");
                app->ours = false;
                if (!app->app) throw RunError{QStringLiteral("Excel isn't open")};
                const QString want = run.text(a.p, "window").trimmed();
                if (want.isEmpty()) b->doc = app->app.obj("ActiveWorkbook");
                else
                    for (const Obj &x : app->app.obj("Workbooks").all())
                        if (!b->doc && x.str("Name").contains(want, Qt::CaseInsensitive)) b->doc = x;
                if (!b->doc) throw RunError{want.isEmpty() ? QStringLiteral("no workbook is open in Excel") : QStringLiteral("no workbook called “%1” is open in Excel").arg(want)};
                b->app = app;
                b->ours = false;
                run.keep(nameFor(run, a.p, b->doc.str("Name")), b);
                return;
            }
            b->app = excel(run);
            if (run.flag(a.p, "visible")) b->app->app.put("Visible", true);
            const Obj books = b->app->app.obj("Workbooks");
            QString file;
            if (A::lit(a.p, "how", "new")) b->doc = books.obj("Add");
            else {
                file = nativePath(A::path(run, a.p, "file"));
                if (!QFileInfo::exists(file)) {
                    if (!run.flag(a.p, "create")) throw RunError{QStringLiteral("there's no file %1").arg(file)};
                    A::makeFolderFor(file);
                    b->doc = books.obj("Add");
                    const QString x = QFileInfo(file).suffix().toLower();
                    b->doc.call("SaveAs", {file, x == QLatin1String("xlsm") ? 52 : x == QLatin1String("xlsb") ? 50 : x == QLatin1String("csv") ? 62 : x == QLatin1String("xls") ? 56 : 51});
                } else {
                    const QString pw = run.text(a.p, "password");
                    b->doc = books.obj("Open", {file, 0, run.flag(a.p, "readonly"), Val::none(), pw.isEmpty() ? Val::none() : Val(pw)});
                }
            }
            b->end = run.raw(a.p, "end");
            ++b->app->open;
            run.keep(nameFor(run, a.p, file.isEmpty() ? QStringLiteral("workbook") : file), b);
        }),
        "Excel works in the background, in a copy of its own: what's open on the screen isn't touched. Or use a workbook that's open already");
    add("xl.save", "Save a workbook", {book_, of(PT::SaveFile, "file", "As").hint("Empty: where it is. xlsx, xlsm, xlsb, csv or pdf")}, [](J p, LibP) { return QStringLiteral("Save the workbook%1").arg(A::lit(p, "file", "") ? QString() : QStringLiteral(" as ") + D::file(p, "file")); },
        g([](Run &run, const Action &a) {
            const auto b = book(run, a.p);
            if (run.text(a.p, "file").trimmed().isEmpty()) {
                b->doc.call("Save");
                return;
            }
            const QString f = nativePath(A::path(run, a.p, "file")), x = QFileInfo(f).suffix().toLower();
            A::makeFolderFor(f);
            if (x == QLatin1String("pdf")) b->doc.call("ExportAsFixedFormat", {0, f});
            else b->doc.call("SaveAs", {f, x == QLatin1String("xlsm") ? 52 : x == QLatin1String("xlsb") ? 50 : x == QLatin1String("csv") ? 62 : x == QLatin1String("xls") ? 56 : x == QLatin1String("txt") ? 42 : 51});
        }));
    add("xl.close", "Close a workbook", {book_, check("save", "Save it first")}, [](J p, LibP) { return p.value("save").toBool() ? QStringLiteral("Save and close the workbook") : QStringLiteral("Close the workbook"); },
        g([](Run &run, const Action &a) {
            const auto b = book(run, a.p);
            b->close(run.flag(a.p, "save"));
            run.drop(b);
        }));
    add("xl.read", "Read cells", {book_, sheet_, text("range", "Cells", "").hint("B2, A1:D20, a name, or Sheet2!A1. Empty: everything that's used"),
         choice("as", "As", {{"table", "A table"}, {"value", "One value"}, {"list", "A list"}, {"text", "Text, as it's shown"}, {"formula", "The formula"}}), check("header", "The first row has the names of the columns", true).when("as=table"), A::var("Store it in", "data")},
        [](J p, LibP) { return QStringLiteral("%1 = %2").arg(D::str(p, "var"), D::str(p, "range", "all cells")); },
        g([](Run &run, const Action &a) {
            const auto b = book(run, a.p);
            const Obj rg = rangeOf(run, b->doc, a.p);
            if (A::lit(a.p, "as", "table")) A::store(run, a.p, "var", readTable(rg, run.flag(a.p, "header")).toVariant());
            else if (A::lit(a.p, "as", "text")) A::store(run, a.p, "var", rg.obj("Cells", {1, 1}).get("Text"));
            else if (A::lit(a.p, "as", "formula")) A::store(run, a.p, "var", rg.obj("Cells", {1, 1}).get("Formula"));
            else {
                const QVariant v = rg.get("Value");
                QVariantList l;
                if (v.typeId() == QMetaType::QVariantList)
                    for (const QVariant &x : v.toList()) l += x.toList();
                else l.append(v);
                if (A::lit(a.p, "as", "value")) A::store(run, a.p, "var", l.value(0));
                else {
                    while (!l.isEmpty() && Expr::toStr(l.last()).isEmpty()) l.removeLast();
                    A::store(run, a.p, "var", QVariant(l));
                }
            }
        }),
        "Reads a whole sheet as a table, or one cell");
    add("xl.write", "Write cells", {book_, sheet_, text("range", "From cell", "A1"), choice("what", "Write", {{"value", "A value"}, {"table", "A table or list"}, {"formula", "A formula"}}), text("text", "Value").when("what=value").hint("{braces} for expressions"), A::tableParam().when("what=table"),
         check("header", "With the names of the columns", true).when("what=table"), text("formula", "Formula", "=SUM(B2:B10)").when("what=formula"), check("astext", "Keep it as text").when("what!=formula")},
        [](J p, LibP) { return QStringLiteral("%1: %2").arg(D::str(p, "range"), A::lit(p, "what", "table") ? D::str(p, "table") : A::lit(p, "what", "formula") ? D::str(p, "formula") : D::txt(p, "text")); },
        g([](Run &run, const Action &a) {
            const auto b = book(run, a.p);
            const Obj rg = rangeOf(run, b->doc, a.p);
            if (A::lit(a.p, "what", "formula")) rg.put("Formula", run.text(a.p, "formula"));
            else if (A::lit(a.p, "what", "table")) {
                const Table t = A::table(run, a.p, "table");
                QVariantList rows;
                if (run.flag(a.p, "header")) {
                    QVariantList h;
                    for (const QString &c : t.cols) h << c;
                    rows.append(QVariant(h));
                }
                for (const auto &x : t.rows) rows.append(QVariant(x));
                writeBlock(rg.obj("Cells", {1, 1}), rows, run.flag(a.p, "astext"));
            } else {
                bool text = run.flag(a.p, "astext");
                const QVariant v = cellValue(run.text(a.p, "text"), &text);
                if (text) rg.put("NumberFormat", "@");
                rg.put("Value", text ? Val(run.text(a.p, "text")) : Val(v));
            }
        }));
    add("xl.append", "Add rows at the end", {book_, sheet_, A::tableParam("Rows"), check("match", "Put them under the columns of the same name", true)}, [](J p, LibP) { return QStringLiteral("Add %1").arg(D::str(p, "table")); },
        g([](Run &run, const Action &a) {
            const auto b = book(run, a.p);
            const Obj sh = sheetOf(run, b->doc, a.p);
            const Table t = A::table(run, a.p, "table");
            const int last = lastRow(sh), lastCol = lastRow(sh, false);
            QVariantList rows;
            if (!last) {
                QVariantList h;
                for (const QString &c : t.cols) h << c;
                rows.append(QVariant(h));
                for (const auto &x : t.rows) rows.append(QVariant(x));
            } else if (run.flag(a.p, "match")) {
                QStringList heads;
                for (int c = 1; c <= lastCol; ++c) heads << Expr::toStr(sh.obj("Cells", {1, c}).get("Value"));
                for (int i = 0; i < t.rows.size(); ++i) {
                    QVariantList x;
                    for (const QString &h : std::as_const(heads)) x.append(t.at(i, h.isEmpty() ? -1 : t.col(h)));
                    rows.append(QVariant(x));
                }
            } else
                for (const auto &x : t.rows) rows.append(QVariant(x));
            writeBlock(sh.obj("Cells", {last + 1, 1}), rows, false);
        }),
        "Below what's there already");
    add("xl.size", "How far a sheet is filled", {book_, sheet_, choice("what", "Which", {{"row", "The last row"}, {"free", "The first free row"}, {"col", "The last column (number)"}, {"colname", "The last column (letter)"}}), text("column", "Only in column").when("what=row|free"), A::var("Store it in", "last")},
        [](J p, LibP) { return QStringLiteral("%1 = %2").arg(D::str(p, "var"), D::pick(actionDefs(), "xl.size", p, "what").toLower()); },
        g([](Run &run, const Action &a) {
            const auto b = book(run, a.p);
            const Obj sh = sheetOf(run, b->doc, a.p);
            const QString col = run.text(a.p, "column").trimmed();
            int n;
            if (A::lit(a.p, "what", "row") || A::lit(a.p, "what", "free")) {
                if (col.isEmpty()) n = lastRow(sh);
                else {
                    const Obj c = sh.obj("Cells", {int(sh.obj("Rows").num("Count")), col}).obj("End", {XLUP});
                    n = int(c.num("Row"));
                    if (n == 1 && Expr::toStr(c.get("Value")).isEmpty()) n = 0;
                }
                A::store(run, a.p, "var", double(A::lit(a.p, "what", "free") ? n + 1 : n));
            } else {
                n = lastRow(sh, false);
                A::store(run, a.p, "var", A::lit(a.p, "what", "colname") ? QVariant(columnName(n)) : QVariant(double(n)));
            }
        }));
    add("xl.find", "Find in a sheet", {book_, sheet_, text("text", "Find"), choice("in", "Look at", {{"part", "Part of a cell"}, {"whole", "Whole cells"}}), choice("get", "Give", {{"address", "The cell (B7)"}, {"row", "Its row"}, {"column", "Its column"}, {"all", "Every cell, as a list"}}), A::var("Store it in", "cell")},
        [](J p, LibP) { return QStringLiteral("%1 = where %2 is").arg(D::str(p, "var"), D::txt(p, "text")); },
        g([](Run &run, const Action &a) {
            const auto b = book(run, a.p);
            const Obj used = sheetOf(run, b->doc, a.p).obj("UsedRange");
            Obj f = used.obj("Find", {run.text(a.p, "text"), Val::none(), -4163, A::lit(a.p, "in", "whole") ? 1 : 2, 1, 1, false});
            if (A::lit(a.p, "get", "all")) {
                QVariantList l;
                const QString first = f ? f.get("Address", {false, false}).toString() : QString();
                while (f) {
                    l << f.get("Address", {false, false}).toString();
                    f = used.obj("FindNext", {f});
                    if (f && f.get("Address", {false, false}).toString() == first) break;
                    if (l.size() > 100000) break;
                }
                A::store(run, a.p, "var", l);
                return;
            }
            if (!f) A::store(run, a.p, "var", A::lit(a.p, "get", "address") ? QVariant(QString()) : QVariant(0.0));
            else A::store(run, a.p, "var", A::lit(a.p, "get", "row") ? f.get("Row") : A::lit(a.p, "get", "column") ? f.get("Column") : f.get("Address", {false, false}));
        }),
        "Empty, or 0, when it isn't there");
    add("xl.replace", "Find and replace", {book_, sheet_, text("range", "Cells").hint("Empty: the whole sheet"), text("find", "Find"), text("with", "Replace with"), check("whole", "Whole cells only"), check("matchcase", "Same case")}, [](J p, LibP) { return QStringLiteral("%1 → %2").arg(D::txt(p, "find"), D::txt(p, "with")); },
        g([](Run &run, const Action &a) {
            const auto b = book(run, a.p);
            rangeOf(run, b->doc, a.p).call("Replace", {run.text(a.p, "find"), run.text(a.p, "with"), run.flag(a.p, "whole") ? 1 : 2, 1, run.flag(a.p, "matchcase")});
        }));
    add("xl.sheet", "Sheets", {book_, choice("do", "Do", {{"add", "Add a sheet"}, {"activate", "Bring to the front"}, {"rename", "Rename"}, {"copy", "Copy"}, {"delete", "Delete"}, {"hide", "Hide"}, {"show", "Show"}}), text("sheet", "Sheet").when("do!=add"), text("name", "Name").when("do=add|rename|copy")},
        [](J p, LibP) { return QStringLiteral("%1: %2").arg(D::pick(actionDefs(), "xl.sheet", p, "do"), A::lit(p, "do", "add") ? D::str(p, "name") : D::str(p, "sheet", "the one in front")); },
        g([](Run &run, const Action &a) {
            const auto b = book(run, a.p);
            const QString what = run.raw(a.p, "do"), name = run.text(a.p, "name").trimmed();
            if (what == QLatin1String("add")) {
                const Obj sheets = b->doc.obj("Worksheets");
                if (!name.isEmpty())
                    for (const Obj &x : sheets.all())
                        if (x.str("Name").compare(name, Qt::CaseInsensitive) == 0) {  // there already: that one
                            x.call("Activate");
                            return;
                        }
                const Obj s = sheets.obj("Add", {Val::none(), sheets.obj("Item", {int(sheets.num("Count"))})});
                if (!name.isEmpty()) s.put("Name", name.left(31));
                return;
            }
            const Obj s = sheetOf(run, b->doc, a.p);
            if (what == QLatin1String("activate")) s.call("Activate");
            else if (what == QLatin1String("rename")) s.put("Name", name.left(31));
            else if (what == QLatin1String("delete")) s.call("Delete");
            else if (what == QLatin1String("hide")) s.put("Visible", 0);
            else if (what == QLatin1String("show")) s.put("Visible", -1);
            else {
                s.call("Copy", {Val::none(), s});
                if (!name.isEmpty()) b->doc.obj("ActiveSheet").put("Name", name.left(31));
            }
        }));
    add("xl.sheets", "List the sheets", {book_, A::var("Store it in", "sheets")}, [](J p, LibP) { return QStringLiteral("%1 = the sheets' names").arg(D::str(p, "var")); },
        g([](Run &run, const Action &a) {
            QVariantList l;
            for (const Obj &s : book(run, a.p)->doc.obj("Worksheets").all()) l << s.str("Name");
            A::store(run, a.p, "var", l);
        }));
    add("xl.format", "Format cells", {book_, sheet_, text("range", "Cells", "A1:D1"), choice("bold", "Bold", {{"", "As it is"}, {"on", "Yes"}, {"off", "No"}}), text("color", "Text colour").hint("#RRGGBB"), text("fill", "Background").hint("#RRGGBB"), text("number", "Number format").hint("0.00, #,##0.00 €, dd.mm.yyyy, @ for text"),
         num("size", "Size", 0).hint("0: as it is"), choice("align", "Align", {{"", "As it is"}, {"left", "Left"}, {"center", "Centre"}, {"right", "Right"}}), check("wrap", "Wrap text"), check("border", "With borders"), check("merge", "Merge them")},
        [](J p, LibP) { return QStringLiteral("Format %1").arg(D::str(p, "range")); },
        g([](Run &run, const Action &a) {
            const Obj rg = rangeOf(run, book(run, a.p)->doc, a.p);
            const Obj font = rg.obj("Font");
            if (!A::lit(a.p, "bold", "")) font.put("Bold", A::lit(a.p, "bold", "on"));
            if (const QString c = run.text(a.p, "color").trimmed(); !c.isEmpty()) font.put("Color", bgr(c));
            if (const QString c = run.text(a.p, "fill").trimmed(); !c.isEmpty()) rg.obj("Interior").put("Color", bgr(c));
            if (const QString c = run.text(a.p, "number"); !c.isEmpty()) rg.put("NumberFormat", c);
            if (const double z = run.num(a.p, "size"); z > 0) font.put("Size", z);
            if (!A::lit(a.p, "align", "")) rg.put("HorizontalAlignment", A::lit(a.p, "align", "left") ? -4131 : A::lit(a.p, "align", "center") ? -4108 : -4152);
            if (run.flag(a.p, "wrap")) rg.put("WrapText", true);
            if (run.flag(a.p, "border")) rg.obj("Borders").put("LineStyle", 1);
            if (run.flag(a.p, "merge")) rg.call("Merge");
        }));
    add("xl.fit", "Column widths and row heights", {book_, sheet_, text("range", "Columns", "").hint("A:D. Empty: all that are used"), num("width", "Width", 0).hint("0: as wide as what's in them")}, [](J p, LibP) { return QStringLiteral("Width of %1").arg(D::str(p, "range", "all columns")); },
        g([](Run &run, const Action &a) {
            const Obj rg = rangeOf(run, book(run, a.p)->doc, a.p).obj("EntireColumn");
            if (const double w = run.num(a.p, "width"); w > 0) rg.put("ColumnWidth", w);
            else rg.call("AutoFit");
        }));
    add("xl.rows", "Insert or delete rows and columns", {book_, sheet_, choice("do", "Do", {{"insert", "Insert"}, {"delete", "Delete"}}), choice("what", "", {{"row", "Rows"}, {"col", "Columns"}}), text("at", "At", "2").hint("2, 2:5, B or B:D")},
        [](J p, LibP) { return QStringLiteral("%1 %2 %3").arg(D::pick(actionDefs(), "xl.rows", p, "do"), D::pick(actionDefs(), "xl.rows", p, "what").toLower(), D::str(p, "at")); },
        g([](Run &run, const Action &a) {
            const Obj sh = sheetOf(run, book(run, a.p)->doc, a.p);
            QString at = run.text(a.p, "at").trimmed();
            if (!at.contains(QLatin1Char(':'))) at = at + QLatin1Char(':') + at;
            const Obj rg = sh.obj(A::lit(a.p, "what", "row") ? "Rows" : "Columns", {at});
            rg.call(A::lit(a.p, "do", "insert") ? "Insert" : "Delete");
        }));
    add("xl.clear", "Clear cells", {book_, sheet_, text("range", "Cells").hint("Empty: the whole sheet"), choice("what", "Clear", {{"contents", "What's in them"}, {"all", "Everything, also how they look"}})}, [](J p, LibP) { return QStringLiteral("Clear %1").arg(D::str(p, "range", "the sheet")); },
        g([](Run &run, const Action &a) { rangeOf(run, book(run, a.p)->doc, a.p).call(A::lit(a.p, "what", "all") ? "Clear" : "ClearContents"); }));
    add("xl.sort", "Sort a range", {book_, sheet_, text("range", "Cells").hint("Empty: everything that's used"), text("by", "By column", "A").hint("A letter, or the name in the first row"), check("down", "From high to low"), check("header", "The first row stays on top", true)},
        [](J p, LibP) { return QStringLiteral("Sort by %1").arg(D::str(p, "by")); },
        g([](Run &run, const Action &a) {
            const auto b = book(run, a.p);
            const Obj rg = rangeOf(run, b->doc, a.p);
            const QString by = run.text(a.p, "by").trimmed();
            Obj key;
            const int n = int(rg.obj("Columns").num("Count"));
            for (int c = 1; c <= n && !key; ++c)
                if (Expr::toStr(rg.obj("Cells", {1, c}).get("Value")).compare(by, Qt::CaseInsensitive) == 0) key = rg.obj("Cells", {1, c});
            if (!key) {
                static const QRegularExpression letter(QStringLiteral("^[A-Za-z]{1,3}$"));
                if (!letter.match(by).hasMatch()) throw RunError{QStringLiteral("there's no column “%1”").arg(by)};
                key = sheetOf(run, b->doc, a.p).obj("Range", {by + QStringLiteral("1")});
            }
            rg.call("Sort", {key, run.flag(a.p, "down") ? 2 : 1, Val::none(), Val::none(), 1, Val::none(), 1, run.flag(a.p, "header") ? 1 : 2});
        }));
    add("xl.filter", "Filter a sheet", {book_, sheet_, choice("do", "Do", {{"set", "Show only some rows"}, {"clear", "Show all rows"}}), text("column", "Column", "A").when("do=set"), text("what", "That are", "=Open").when("do=set").hint("=Open, >100, <>, *part*")},
        [](J p, LibP) { return A::lit(p, "do", "clear") ? QStringLiteral("Show all rows") : QStringLiteral("Only %1 %2").arg(D::str(p, "column"), D::str(p, "what")); },
        g([](Run &run, const Action &a) {
            const auto b = book(run, a.p);
            const Obj sh = sheetOf(run, b->doc, a.p);
            if (A::lit(a.p, "do", "clear")) {
                if (sh.get("AutoFilterMode").toBool()) sh.put("AutoFilterMode", false);
                return;
            }
            const Obj used = sh.obj("UsedRange");
            const QString by = run.text(a.p, "column").trimmed();
            const int n = int(used.obj("Columns").num("Count"));
            int f = 0;
            for (int c = 1; c <= n && !f; ++c)
                if (Expr::toStr(used.obj("Cells", {1, c}).get("Value")).compare(by, Qt::CaseInsensitive) == 0) f = c;
            if (!f) f = int(sh.obj("Range", {by + QStringLiteral("1")}).num("Column")) - int(used.num("Column")) + 1;
            used.call("AutoFilter", {f, run.text(a.p, "what")});
        }));
    add("xl.table", "Make it a table", {book_, sheet_, text("range", "Cells").hint("Empty: everything that's used"), text("name", "Name"), choice("style", "Look", {{"TableStyleMedium2", "Blue"}, {"TableStyleMedium7", "Green"}, {"TableStyleMedium3", "Orange"}, {"TableStyleLight1", "Plain"}, {"TableStyleMedium1", "Grey"}})}, [](J p, LibP) { return QStringLiteral("Table %1").arg(D::str(p, "name", "")); },
        g([](Run &run, const Action &a) {
            const auto b = book(run, a.p);
            const Obj rg = rangeOf(run, b->doc, a.p);
            const Obj t = rg.obj("Worksheet").obj("ListObjects").obj("Add", {1, rg, Val::none(), 1});
            if (const QString n = run.text(a.p, "name").trimmed(); !n.isEmpty()) t.put("Name", n);
            t.put("TableStyle", run.raw(a.p, "style"));
        }));
    add("xl.chart", "Make a chart", {book_, sheet_, text("range", "From cells").hint("Empty: everything that's used"), choice("type", "Kind", {{"51", "Columns"}, {"57", "Bars"}, {"4", "Lines"}, {"5", "Pie"}, {"-4120", "Doughnut"}, {"1", "Area"}, {"-4169", "Points"}, {"52", "Stacked columns"}}), text("title", "Title"), text("at", "Put it at", "F2"), num("w", "Width", 480), num("h", "Height", 300),
         of(PT::SaveFile, "file", "Also save it as a picture").hint("chart.png")},
        [](J p, LibP) { return QStringLiteral("Chart: %1").arg(D::str(p, "title", "…")); },
        g([](Run &run, const Action &a) {
            const auto b = book(run, a.p);
            const Obj rg = rangeOf(run, b->doc, a.p), sh = rg.obj("Worksheet"), at = sh.obj("Range", {run.text(a.p, "at").trimmed().isEmpty() ? QStringLiteral("F2") : run.text(a.p, "at").trimmed()});
            const Obj shape = sh.obj("Shapes").obj("AddChart2", {-1, run.raw(a.p, "type").toInt(), at.num("Left"), at.num("Top"), qMax(50.0, run.num(a.p, "w", 480)), qMax(50.0, run.num(a.p, "h", 300))});
            const Obj ch = shape.obj("Chart");
            ch.call("SetSourceData", {rg});
            const QString t = run.text(a.p, "title");
            ch.put("HasTitle", !t.isEmpty());
            if (!t.isEmpty()) ch.obj("ChartTitle").put("Text", t);
            if (!run.text(a.p, "file").trimmed().isEmpty()) {
                const QString f = nativePath(A::path(run, a.p, "file"));
                A::makeFolderFor(f);
                ch.call("Export", {f});
            }
        }));
    add("xl.pivot", "Make a pivot table", {book_, sheet_, text("range", "From cells").hint("Empty: everything that's used"), text("rows", "Rows", "Region").hint("Names of columns, with commas"), text("cols", "Columns"), text("values", "Values", "Amount"), choice("how", "As", {{"-4157", "Sum"}, {"-4112", "Count"}, {"-4106", "Average"}, {"-4136", "Highest"}, {"-4139", "Lowest"}}), text("to", "On a new sheet called", "Summary")},
        [](J p, LibP) { return QStringLiteral("Pivot table of %1 by %2").arg(D::str(p, "values"), D::str(p, "rows")); },
        g([](Run &run, const Action &a) {
            const auto b = book(run, a.p);
            const Obj rg = rangeOf(run, b->doc, a.p);
            const Obj sheets = b->doc.obj("Worksheets");
            const Obj to = sheets.obj("Add", {Val::none(), sheets.obj("Item", {int(sheets.num("Count"))})});
            if (const QString n = run.text(a.p, "to").trimmed(); !n.isEmpty()) to.put("Name", n.left(31));
            const Obj pt = b->doc.obj("PivotCaches").obj("Create", {1, rg}).obj("CreatePivotTable", {to.obj("Range", {"A3"})});
            int pos = 1;
            for (const QString &f : run.text(a.p, "rows").split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                const Obj pf = pt.obj("PivotFields", {f.trimmed()});
                pf.put("Orientation", 1);
                pf.put("Position", pos++);
            }
            for (const QString &f : run.text(a.p, "cols").split(QLatin1Char(','), Qt::SkipEmptyParts)) pt.obj("PivotFields", {f.trimmed()}).put("Orientation", 2);
            for (const QString &f : run.text(a.p, "values").split(QLatin1Char(','), Qt::SkipEmptyParts)) pt.call("AddDataField", {pt.obj("PivotFields", {f.trimmed()}), Val::none(), run.raw(a.p, "how").toInt()});
        }));
    add("xl.colour", "Colour cells by what's in them", {book_, sheet_, text("range", "Cells", "B2:B100"), choice("how", "How", {{"above", "Higher than"}, {"below", "Lower than"}, {"equal", "Equal to"}, {"text", "With this text"}, {"double", "Duplicates"}, {"scale", "Colours from low to high"}, {"bars", "Bars in the cells"}}), text("value", "Value", "100").when("how=above|below|equal|text"), text("color", "Colour", "#F8CBAD").when("how!=scale&how!=bars")},
        [](J p, LibP) { return QStringLiteral("Colour %1: %2").arg(D::str(p, "range"), D::pick(actionDefs(), "xl.colour", p, "how").toLower()); },
        g([](Run &run, const Action &a) {
            const Obj fc = rangeOf(run, book(run, a.p)->doc, a.p).obj("FormatConditions");
            const QString how = run.raw(a.p, "how"), v = run.text(a.p, "value");
            if (how == QLatin1String("scale")) {
                fc.obj("AddColorScale", {3});
                return;
            }
            if (how == QLatin1String("bars")) {
                fc.obj("AddDatabar");
                return;
            }
            Obj c;
            if (how == QLatin1String("double")) {
                c = fc.obj("AddUniqueValues");
                c.put("DupeUnique", 1);
            } else if (how == QLatin1String("text")) c = fc.obj("Add", {9, Val::none(), Val::none(), Val::none(), v, 0});
            else c = fc.obj("Add", {1, how == QLatin1String("above") ? 5 : how == QLatin1String("below") ? 6 : 3, v});
            c.obj("Interior").put("Color", bgr(run.text(a.p, "color")));
        }));
    add("xl.copy", "Copy cells", {book_, sheet_, text("range", "From", "A1:D20"), text("todoc", "To workbook").hint("Empty: the same one"), text("tosheet", "To sheet"), text("to", "To cell", "A1"), choice("what", "Copy", {{"all", "Everything"}, {"values", "Only the values"}})}, [](J p, LibP) { return QStringLiteral("%1 → %2 %3").arg(D::str(p, "range"), D::str(p, "tosheet", ""), D::str(p, "to")).simplified(); },
        g([](Run &run, const Action &a) {
            const auto b = book(run, a.p);
            const auto tb = run.text(a.p, "todoc").trimmed().isEmpty() ? b : book(run, QJsonObject{{"doc", run.text(a.p, "todoc")}});
            const Obj from = rangeOf(run, b->doc, a.p);
            const Obj to = sheetOf(run, tb->doc, a.p, "tosheet").obj("Range", {run.text(a.p, "to").trimmed()});
            if (A::lit(a.p, "what", "values")) to.obj("Resize", {int(from.obj("Rows").num("Count")), int(from.obj("Columns").num("Count"))}).put("Value", Val(from.get("Value")));
            else from.call("Copy", {to});
        }));
    add("xl.fill", "Fill down", {book_, sheet_, text("range", "From", "C2").hint("The cell or cells to carry on"), text("to", "As far as", "C100")}, [](J p, LibP) { return QStringLiteral("Fill %1 down to %2").arg(D::str(p, "range"), D::str(p, "to")); },
        g([](Run &run, const Action &a) {
            const Obj rg = rangeOf(run, book(run, a.p)->doc, a.p);
            const QString to = run.text(a.p, "to").trimmed();
            rg.call("AutoFill", {rg.obj("Worksheet").obj("Range", {rg, rg.obj("Worksheet").obj("Range", {to})})});
        }),
        "Carries on a formula or a series");
    add("xl.macro", "Run a macro in the workbook", {book_, text("macro", "Macro", "Module1.Main"), of(PT::Expr, "arg", "Give it").hint("A value, or a list of values"), A::var("Store its result in", "")}, [](J p, LibP) { return QStringLiteral("Run %1").arg(D::str(p, "macro")); },
        g([](Run &run, const Action &a) {
            const auto b = book(run, a.p);
            Args args{QStringLiteral("'%1'!%2").arg(b->doc.str("Name"), run.text(a.p, "macro"))};
            if (!run.raw(a.p, "arg").trimmed().isEmpty()) {
                const QVariant v = Expr::eval(run.raw(a.p, "arg"), run);
                if (v.typeId() == QMetaType::QVariantList)
                    for (const QVariant &x : v.toList()) args << Val(x);
                else args << Val(v);
            }
            A::store(run, a.p, "var", b->app->app.call("Run", args));
        }));
    add("xl.refresh", "Work out and refresh", {book_, choice("what", "Do", {{"calc", "Work out all formulas"}, {"data", "Refresh connections and pivot tables"}})}, [](J p, LibP) { return D::pick(actionDefs(), "xl.refresh", p, "what"); },
        g([](Run &run, const Action &a) {
            const auto b = book(run, a.p);
            if (A::lit(a.p, "what", "data")) {
                b->doc.call("RefreshAll");
                try {
                    b->app->app.call("CalculateUntilAsyncQueriesDone");
                } catch (const Com::Error &) {
                }
            } else b->app->app.call("CalculateFull");
        }));
    add("xl.pdf", "Save as PDF", {book_, sheet_, of(PT::SaveFile, "file", "File"), check("whole", "The whole workbook"), choice("turn", "Page", {{"", "As it's set"}, {"2", "Landscape"}, {"1", "Portrait"}}), check("fit", "As wide as one page")}, [](J p, LibP) { return QStringLiteral("PDF: %1").arg(D::file(p, "file")); },
        g([](Run &run, const Action &a) {
            const auto b = book(run, a.p);
            const QString f = nativePath(A::path(run, a.p, "file"));
            A::makeFolderFor(f);
            const bool whole = run.flag(a.p, "whole");
            const QVector<Obj> sheets = whole ? b->doc.obj("Worksheets").all() : QVector<Obj>{sheetOf(run, b->doc, a.p)};
            for (const Obj &s : sheets) {
                const Obj page = s.obj("PageSetup");
                try {  // without any printer there's no page to set up
                    if (const QString t = run.raw(a.p, "turn"); !t.isEmpty()) page.put("Orientation", t.toInt());
                    if (run.flag(a.p, "fit")) {
                        page.put("Zoom", false);
                        page.put("FitToPagesWide", 1);
                        page.put("FitToPagesTall", false);
                    }
                } catch (const Com::Error &) {
                }
            }
            if (whole) b->doc.call("ExportAsFixedFormat", {0, f});
            else sheets.first().call("ExportAsFixedFormat", {0, f});
        }));
    add("xl.print", "Print a sheet", {book_, sheet_, num("copies", "Copies", 1).range(1, 999)}, [](J, LibP) { return QStringLiteral("Print"); },
        g([](Run &run, const Action &a) { sheetOf(run, book(run, a.p)->doc, a.p).call("PrintOut", {Val::none(), Val::none(), qMax(1, run.integer(a.p, "copies", 1))}); }));
    add("xl.protect", "Protect a sheet", {book_, sheet_, choice("do", "Do", {{"on", "Protect"}, {"off", "Unprotect"}}), text("password", "Password")}, [](J p, LibP) { return D::pick(actionDefs(), "xl.protect", p, "do"); },
        g([](Run &run, const Action &a) {
            const Obj sh = sheetOf(run, book(run, a.p)->doc, a.p);
            const QString pw = run.text(a.p, "password");
            sh.call(A::lit(a.p, "do", "on") ? "Protect" : "Unprotect", pw.isEmpty() ? Args{} : Args{pw});
        }));
    add("xl.merge", "Put many workbooks together", {of(PT::Folder, "folder", "Folder"), text("pattern", "Files", "*.xlsx"), text("sheet", "Sheet").hint("Empty: the first one"), check("sub", "Folders inside as well"), check("source", "With a column that says the file", true), A::var("Store it in", "data")},
        [](J p, LibP) { return QStringLiteral("%1 = all of %2 in %3").arg(D::str(p, "var"), D::str(p, "pattern"), D::file(p, "folder")); },
        g([](Run &run, const Action &a) {
            const QString folder = A::path(run, a.p, "folder");
            QDir dir(folder);
            if (!dir.exists()) throw RunError{QStringLiteral("there's no folder %1").arg(folder)};
            QStringList files;
            const auto walk = [&](auto &&self, const QDir &d) -> void {
                for (const QFileInfo &f : d.entryInfoList(run.text(a.p, "pattern").split(QLatin1Char(';')), QDir::Files, QDir::Name))
                    if (!f.fileName().startsWith(QLatin1String("~$"))) files << f.absoluteFilePath();
                if (run.flag(a.p, "sub"))
                    for (const QFileInfo &f : d.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) self(self, QDir(f.absoluteFilePath()));
            };
            walk(walk, dir);
            if (files.isEmpty()) throw RunError{QStringLiteral("there's no %1 in %2").arg(run.text(a.p, "pattern"), folder)};
            const auto app = excel(run);
            Table all;
            const bool src = run.flag(a.p, "source");
            for (const QString &f : std::as_const(files)) {
                run.check();
                const Obj wb = app->app.obj("Workbooks").obj("Open", {QDir::toNativeSeparators(f), 0, true});
                Table t;
                try {
                    const Obj sh = run.text(a.p, "sheet").trimmed().isEmpty() ? wb.obj("Worksheets").obj("Item", {1}) : sheetOf(run, wb, a.p);
                    t = readTable(sh.obj("UsedRange"), true);
                } catch (...) {
                    wb.call("Close", {false});
                    throw;
                }
                wb.call("Close", {false});
                for (int i = 0; i < t.rows.size(); ++i) {
                    QVariantMap m = t.row(i);
                    if (all.cols.isEmpty()) {  // the order of the first file
                        if (src) all.cols << QStringLiteral("File");
                        all.cols << t.cols;
                    }
                    if (src) m.insert(QStringLiteral("File"), QFileInfo(f).fileName());
                    all.addRow(m);
                }
            }
            A::store(run, a.p, "var", all.toVariant());
        }),
        "Reads a sheet from every file in a folder into one table");
}

// ================================================================================================= Word
static void wordActions(Registry &r) {
    Adder add(r, "Word", "file");
    const auto g = [](const std::function<void(Run &, const Action &)> &f) -> Exec { return [f](Run &run, const Action &a) { Com::guard([&] { f(run, a); }); }; };

    add("wd.open", "Open a document", {choice("how", "Which", {{"file", "A file"}, {"template", "A new one, from a template"}, {"new", "A new, empty one"}, {"attach", "The one that's open in Word now"}}), of(PT::File, "file", "File").when("how=file|template"), check("visible", "Show Word").when("how!=attach"), check("readonly", "Only for reading").when("how=file"), end_, text("name", "Call it")},
        [](J p, LibP) { return A::lit(p, "how", "new") ? QStringLiteral("New document") : A::lit(p, "how", "attach") ? QStringLiteral("Document that's open") : A::lit(p, "how", "template") ? QStringLiteral("New document from %1").arg(D::file(p, "file")) : QStringLiteral("Open %1").arg(D::file(p, "file")); },
        g([](Run &run, const Action &a) {
            auto d = std::make_shared<WordDoc>();
            if (A::lit(a.p, "how", "attach")) {
                Com::ensure(run);
                auto app = std::make_shared<App>();
                app->app = Obj::running("Word.Application");
                app->ours = false;
                if (!app->app || app->app.obj("Documents").num("Count") < 1) throw RunError{QStringLiteral("no document is open in Word")};
                d->doc = app->app.obj("ActiveDocument");
                d->app = app;
                d->ours = false;
                run.keep(nameFor(run, a.p, d->doc.str("Name")), d);
                return;
            }
            d->app = word(run);
            if (run.flag(a.p, "visible")) d->app->app.put("Visible", true);
            const Obj docs = d->app->app.obj("Documents");
            QString file;
            if (A::lit(a.p, "how", "new")) d->doc = docs.obj("Add");
            else {
                file = nativePath(A::existing(run, a.p, "file"));
                d->doc = A::lit(a.p, "how", "template") ? docs.obj("Add", {file}) : docs.obj("Open", {file, false, run.flag(a.p, "readonly"), false});
            }
            d->end = run.raw(a.p, "end");
            ++d->app->open;
            run.keep(nameFor(run, a.p, file.isEmpty() ? QStringLiteral("document") : file), d);
        }),
        "Word works in the background, in a copy of its own");
    add("wd.fill", "Fill in a template", {wdoc_, of(PT::Expr, "data", "With", QStringLiteral("row")).hint("A record, such as a row of a table: its columns replace {{Name}}, {{Date}} and so on in the document"), check("clear", "Remove what nothing was found for")}, [](J p, LibP) { return QStringLiteral("Fill in with %1").arg(D::str(p, "data")); },
        g([](Run &run, const Action &a) {
            const auto d = wdoc(run, a.p);
            const QVariantMap m = A::record(run, a.p, "data");
            int n = 0;
            for (auto i = m.begin(); i != m.end(); ++i) n += replaceAll(d->doc, QStringLiteral("{{%1}}").arg(i.key()), plain(i.value()), false, false);
            if (run.flag(a.p, "clear")) {
                static const QRegularExpression left(QStringLiteral("\\{\\{[^{}]{1,60}\\}\\}"));
                QSet<QString> gone;
                auto it = left.globalMatch(d->doc.obj("Content").str("Text"));
                while (it.hasNext()) gone.insert(it.next().captured());
                for (const QString &x : std::as_const(gone)) replaceAll(d->doc, x, QString(), true, false);
            }
            if (!n && !m.isEmpty()) run.host.log(QStringLiteral("info"), QStringLiteral("Nothing to fill in was found in the document: it has to contain {{%1}}").arg(m.firstKey()), &run);
        }),
        "Write {{Name}} in a document, and a row of a table fills it in: letters, contracts, certificates");
    add("wd.text", "Read the text", {wdoc_, choice("what", "Which", {{"all", "All of it"}, {"bookmark", "A bookmark"}, {"page", "A page"}, {"paras", "The paragraphs, as a list"}}), text("bookmark", "Bookmark").when("what=bookmark"), num("page", "Page", 1).when("what=page").range(1, 100000), A::var("Store it in", "text")}, [](J p, LibP) { return QStringLiteral("%1 = the document's text").arg(D::str(p, "var")); },
        g([](Run &run, const Action &a) {
            const auto d = wdoc(run, a.p);
            const auto tidy = [](QString s) { return s.replace(QLatin1Char('\r'), QLatin1Char('\n')).replace(QChar(11), QLatin1Char('\n')).remove(QChar(7)).trimmed(); };
            if (A::lit(a.p, "what", "bookmark")) {
                const QString b = run.text(a.p, "bookmark");
                if (!d->doc.obj("Bookmarks").call("Exists", {b}).toBool()) throw RunError{QStringLiteral("there's no bookmark “%1”").arg(b)};
                A::store(run, a.p, "var", tidy(d->doc.obj("Bookmarks").obj("Item", {b}).obj("Range").str("Text")));
            } else if (A::lit(a.p, "what", "page")) {
                const int n = qMax(1, run.integer(a.p, "page", 1));
                const Obj from = d->doc.obj("GoTo", {1, 1, n});
                const int start = int(from.num("Start"));
                int end = int(d->doc.obj("Content").num("End"));
                if (n < int(d->doc.call("ComputeStatistics", {2}).toDouble())) end = int(d->doc.obj("GoTo", {1, 1, n + 1}).num("Start"));
                A::store(run, a.p, "var", tidy(d->doc.obj("Range", {start, end}).str("Text")));
            } else if (A::lit(a.p, "what", "paras")) {
                QVariantList l;
                for (const QString &s : tidy(d->doc.obj("Content").str("Text")).split(QLatin1Char('\n')))
                    if (!s.trimmed().isEmpty()) l << s.trimmed();
                A::store(run, a.p, "var", l);
            } else A::store(run, a.p, "var", tidy(d->doc.obj("Content").str("Text")));
        }));
    add("wd.write", "Write text", {wdoc_, lines("text", "Text"), choice("where", "Where", {{"end", "At the end"}, {"start", "At the start"}, {"bookmark", "At a bookmark"}}), text("bookmark", "Bookmark").when("where=bookmark"), choice("style", "As", {{"-1", "Normal text"}, {"-2", "Heading 1"}, {"-3", "Heading 2"}, {"-4", "Heading 3"}, {"-63", "Title"}, {"-49", "Bullets"}}).when("where=end"), check("bold", "Bold").when("where=end"), check("page", "On a new page").when("where=end")},
        [](J p, LibP) { return D::txt(p, "text"); },
        g([](Run &run, const Action &a) {
            const auto d = wdoc(run, a.p);
            QString t = run.text(a.p, "text");
            t.replace(QLatin1String("\r\n"), QLatin1String("\n")).replace(QLatin1Char('\n'), QLatin1Char('\r'));
            if (A::lit(a.p, "where", "bookmark")) {
                const QString b = run.text(a.p, "bookmark");
                if (!d->doc.obj("Bookmarks").call("Exists", {b}).toBool()) throw RunError{QStringLiteral("there's no bookmark “%1”").arg(b)};
                d->doc.obj("Bookmarks").obj("Item", {b}).obj("Range").put("Text", t);
                return;
            }
            const Obj all = d->doc.obj("Content");
            if (A::lit(a.p, "where", "start")) {
                all.call("InsertBefore", {t + QLatin1Char('\r')});
                return;
            }
            if (run.flag(a.p, "page")) {
                const Obj e = d->doc.obj("Content");
                e.call("Collapse", {0});
                e.call("InsertBreak", {7});
            }
            // an empty last paragraph is used, otherwise a new one is added
            Obj paras = d->doc.obj("Paragraphs");
            Obj last = paras.obj("Item", {int(paras.num("Count"))}).obj("Range");
            if (last.str("Text").size() > 1) {
                d->doc.obj("Content").call("InsertParagraphAfter");
                paras = d->doc.obj("Paragraphs");
                last = paras.obj("Item", {int(paras.num("Count"))}).obj("Range");
            }
            const int start = int(last.num("Start"));
            last.call("InsertBefore", {t});
            const Obj rg = d->doc.obj("Range", {start, int(d->doc.obj("Content").num("End"))});
            rg.put("Style", run.raw(a.p, "style").toInt());
            rg.obj("Font").put("Bold", run.flag(a.p, "bold"));
        }));
    add("wd.replace", "Find and replace", {wdoc_, text("find", "Find"), lines("with", "Replace with"), check("matchcase", "Same case"), check("whole", "Whole words"), A::var("Store how many in", "")}, [](J p, LibP) { return QStringLiteral("%1 → %2").arg(D::txt(p, "find"), D::txt(p, "with")); },
        g([](Run &run, const Action &a) {
            const QString f = run.text(a.p, "find");
            if (f.isEmpty()) throw RunError{QStringLiteral("there's nothing to find")};
            A::store(run, a.p, "var", double(replaceAll(wdoc(run, a.p)->doc, f, run.text(a.p, "with"), run.flag(a.p, "matchcase"), run.flag(a.p, "whole"))));
        }),
        "In the text, headers, footers and text boxes");
    add("wd.table", "Insert a table", {wdoc_, A::tableParam(), choice("where", "Where", {{"end", "At the end"}, {"bookmark", "At a bookmark"}, {"mark", "Instead of a text"}}), text("bookmark", "Bookmark or text", "{{Table}}").when("where!=end")}, [](J p, LibP) { return QStringLiteral("Table %1").arg(D::str(p, "table")); },
        g([](Run &run, const Action &a) {
            const auto d = wdoc(run, a.p);
            const Table t = A::table(run, a.p, "table");
            const auto clean = [](const QVariant &v) { return plain(v).replace(QLatin1Char('\t'), QLatin1Char(' ')).replace(QLatin1Char('\r'), QLatin1Char(' ')).replace(QLatin1Char('\n'), QLatin1Char(' ')); };
            QStringList out;
            QStringList h;
            for (const QString &c : t.cols) h << clean(c);
            out << h.join(QLatin1Char('\t'));
            for (int i = 0; i < t.rows.size(); ++i) {
                QStringList l;
                for (int c = 0; c < t.cols.size(); ++c) l << clean(t.at(i, c));
                out << l.join(QLatin1Char('\t'));
            }
            Obj rg;
            if (A::lit(a.p, "where", "bookmark")) rg = d->doc.obj("Bookmarks").obj("Item", {run.text(a.p, "bookmark")}).obj("Range");
            else if (A::lit(a.p, "where", "mark")) {
                rg = d->doc.obj("Content");
                if (!rg.obj("Find").call("Execute", {run.raw(a.p, "bookmark")}).toBool()) throw RunError{QStringLiteral("“%1” isn't in the document").arg(run.raw(a.p, "bookmark"))};
            } else {
                d->doc.obj("Content").call("InsertParagraphAfter");
                rg = d->doc.obj("Content");
                rg.call("Collapse", {0});
            }
            rg.put("Text", out.join(QLatin1Char('\r')));
            const Obj tb = rg.obj("ConvertToTable", {1, int(out.size()), int(t.cols.size())});
            tb.obj("Borders").put("Enable", true);
            const Obj row = tb.obj("Rows").obj("Item", {1});
            row.obj("Range").obj("Font").put("Bold", true);
            row.obj("Shading").put("BackgroundPatternColor", bgr(QStringLiteral("#E7E6E6")));
            row.put("HeadingFormat", true);
        }));
    add("wd.readtable", "Read a table", {wdoc_, num("n", "Which", 1).range(1, 1000).hint("1 is the first one"), check("header", "The first row has the names of the columns", true), A::var("Store it in", "data")}, [](J p, LibP) { return QStringLiteral("%1 = table %2").arg(D::str(p, "var"), D::n(p, "n")); },
        g([](Run &run, const Action &a) {
            const auto d = wdoc(run, a.p);
            const Obj ts = d->doc.obj("Tables");
            const int n = run.integer(a.p, "n", 1);
            if (n < 1 || n > int(ts.num("Count"))) throw RunError{QStringLiteral("the document has no table %1").arg(n)};
            QVector<QVariantList> rows;
            for (const Obj &c : ts.obj("Item", {n}).obj("Range").obj("Cells").all()) {
                const int r = int(c.num("RowIndex")), k = int(c.num("ColumnIndex"));
                while (rows.size() < r) rows.append(QVariantList());
                while (rows[r - 1].size() < k) rows[r - 1].append(QVariant());
                rows[r - 1][k - 1] = c.obj("Range").str("Text").remove(QChar(7)).replace(QLatin1Char('\r'), QLatin1Char('\n')).trimmed();
            }
            QVariantList l;
            for (const auto &x : std::as_const(rows)) l.append(QVariant(x));
            A::store(run, a.p, "var", Table::from(QVariant(l), run.flag(a.p, "header")).toVariant());
        }));
    add("wd.image", "Insert a picture", {wdoc_, of(PT::File, "file", "Picture"), choice("where", "Where", {{"end", "At the end"}, {"bookmark", "At a bookmark"}, {"mark", "Instead of a text"}}), text("bookmark", "Bookmark or text", "{{Picture}}").when("where!=end"), num("w", "Width", 0).sfx("cm").hint("0: as it is")}, [](J p, LibP) { return QStringLiteral("Picture %1").arg(D::file(p, "file")); },
        g([](Run &run, const Action &a) {
            const auto d = wdoc(run, a.p);
            const QString f = nativePath(A::existing(run, a.p, "file"));
            Obj rg;
            if (A::lit(a.p, "where", "bookmark")) rg = d->doc.obj("Bookmarks").obj("Item", {run.text(a.p, "bookmark")}).obj("Range");
            else if (A::lit(a.p, "where", "mark")) {
                rg = d->doc.obj("Content");
                if (!rg.obj("Find").call("Execute", {run.raw(a.p, "bookmark")}).toBool()) throw RunError{QStringLiteral("“%1” isn't in the document").arg(run.raw(a.p, "bookmark"))};
                rg.put("Text", QString());
            } else {
                d->doc.obj("Content").call("InsertParagraphAfter");
                rg = d->doc.obj("Content");
                rg.call("Collapse", {0});
            }
            const Obj pic = d->doc.obj("InlineShapes").obj("AddPicture", {f, false, true, rg});
            if (const double w = run.num(a.p, "w"); w > 0) {
                pic.put("LockAspectRatio", -1);
                pic.put("Width", w * 28.3465);
            }
        }));
    add("wd.save", "Save a document", {wdoc_, of(PT::SaveFile, "file", "As").hint("docx, pdf, txt, rtf or html. Empty: where it is")}, [](J p, LibP) { return QStringLiteral("Save the document%1").arg(A::lit(p, "file", "") ? QString() : QStringLiteral(" as ") + D::file(p, "file")); },
        g([](Run &run, const Action &a) {
            const auto d = wdoc(run, a.p);
            if (run.text(a.p, "file").trimmed().isEmpty()) {
                d->doc.call("Save");
                return;
            }
            const QString f = nativePath(A::path(run, a.p, "file")), x = QFileInfo(f).suffix().toLower();
            A::makeFolderFor(f);
            if (x == QLatin1String("pdf")) d->doc.call("ExportAsFixedFormat", {f, 17});
            else d->doc.call("SaveAs2", {f, x == QLatin1String("doc") ? 0 : x == QLatin1String("txt") ? 7 : x == QLatin1String("rtf") ? 6 : x == QLatin1String("html") || x == QLatin1String("htm") ? 10 : x == QLatin1String("docm") ? 13 : 16});
        }));
    add("wd.print", "Print a document", {wdoc_, num("copies", "Copies", 1).range(1, 999)}, [](J, LibP) { return QStringLiteral("Print"); },
        g([](Run &run, const Action &a) { wdoc(run, a.p)->doc.call("PrintOut", {false, Val::none(), Val::none(), Val::none(), Val::none(), Val::none(), Val::none(), qMax(1, run.integer(a.p, "copies", 1))}); }));
    add("wd.info", "Pages and words", {wdoc_, choice("what", "Count", {{"2", "Pages"}, {"0", "Words"}, {"4", "Paragraphs"}, {"3", "Characters"}}), A::var("Store it in", "count")}, [](J p, LibP) { return QStringLiteral("%1 = %2").arg(D::str(p, "var"), D::pick(actionDefs(), "wd.info", p, "what").toLower()); },
        g([](Run &run, const Action &a) { A::store(run, a.p, "var", wdoc(run, a.p)->doc.call("ComputeStatistics", {run.raw(a.p, "what").toInt()})); }));
    add("wd.close", "Close a document", {wdoc_, check("save", "Save it first")}, [](J p, LibP) { return p.value("save").toBool() ? QStringLiteral("Save and close the document") : QStringLiteral("Close the document"); },
        g([](Run &run, const Action &a) {
            const auto d = wdoc(run, a.p);
            d->close(run.flag(a.p, "save"));
            run.drop(d);
        }));
    add("wd.convert", "Turn documents into PDF", {of(PT::Folder, "folder", "Folder"), text("pattern", "Files", "*.docx;*.doc"), of(PT::Folder, "to", "Into").hint("Empty: next to them"), A::var("Store how many in", "")}, [](J p, LibP) { return QStringLiteral("PDFs of %1 in %2").arg(D::str(p, "pattern"), D::file(p, "folder")); },
        g([](Run &run, const Action &a) {
            const QString folder = A::path(run, a.p, "folder"), to = run.text(a.p, "to").trimmed();
            if (!QFileInfo::exists(folder)) throw RunError{QStringLiteral("there's no folder %1").arg(folder)};
            const auto app = word(run);
            int n = 0;
            for (const QFileInfo &f : QDir(folder).entryInfoList(run.text(a.p, "pattern").split(QLatin1Char(';')), QDir::Files, QDir::Name)) {
                if (f.fileName().startsWith(QLatin1String("~$"))) continue;
                run.check();
                const QString out = nativePath(QDir(to.isEmpty() ? folder : to).filePath(f.completeBaseName() + QStringLiteral(".pdf")));
                A::makeFolderFor(out);
                const Obj d = app->app.obj("Documents").obj("Open", {nativePath(f.absoluteFilePath()), false, true, false});
                try {
                    d.call("ExportAsFixedFormat", {out, 17});
                } catch (...) {
                    d.call("Close", {0});
                    throw;
                }
                d.call("Close", {0});
                ++n;
            }
            A::store(run, a.p, "var", double(n));
        }));
}

// ============================================================================================ PowerPoint
static void powerpointActions(Registry &r) {
    Adder add(r, "PowerPoint", "slides");
    const auto g = [](const std::function<void(Run &, const Action &)> &f) -> Exec { return [f](Run &run, const Action &a) { Com::guard([&] { f(run, a); }); }; };
    const auto each = [](const Obj &pres, const std::function<void(const Obj &slide, const Obj &shape)> &f) {
        for (const Obj &s : pres.obj("Slides").all())
            for (const Obj &sh : s.obj("Shapes").all()) f(s, sh);
    };
    const auto slideOf = [](Run &run, const Obj &pres, J p) {
        const Obj ss = pres.obj("Slides");
        const int count = int(ss.num("Count"));
        int n = run.integer(p, "slide", 0);
        if (n <= 0) n = count;
        if (n < 1 || n > count) throw RunError{QStringLiteral("there's no slide %1").arg(n)};
        return ss.obj("Item", {n});
    };

    add("pp.open", "Open a presentation", {choice("how", "Which", {{"file", "A file"}, {"template", "A new one, from a file"}, {"new", "A new, empty one"}}), of(PT::File, "file", "File").when("how!=new"), check("visible", "Show PowerPoint"), end_, text("name", "Call it")},
        [](J p, LibP) { return A::lit(p, "how", "new") ? QStringLiteral("New presentation") : QStringLiteral("Open %1").arg(D::file(p, "file")); },
        g([](Run &run, const Action &a) {
            auto d = std::make_shared<Show>();
            d->app = powerpoint(run);
            const bool win = run.flag(a.p, "visible");
            const Obj ps = d->app->app.obj("Presentations");
            QString file;
            if (A::lit(a.p, "how", "new")) d->doc = ps.obj("Add", {win ? -1 : 0});
            else {
                file = nativePath(A::existing(run, a.p, "file"));
                d->doc = ps.obj("Open", {file, 0, A::lit(a.p, "how", "template") ? -1 : 0, win ? -1 : 0});
            }
            d->end = run.raw(a.p, "end");
            ++d->app->open;
            run.keep(nameFor(run, a.p, file.isEmpty() ? QStringLiteral("presentation") : file), d);
        }));
    add("pp.slide", "Add a slide", {show_, choice("layout", "Kind", {{"2", "Title and text"}, {"1", "Title slide"}, {"11", "Title only"}, {"12", "Empty"}}), text("title", "Title").when("layout!=12"), lines("text", "Text").when("layout=1|2"), num("at", "At", 0).hint("0: at the end")}, [](J p, LibP) { return QStringLiteral("Slide %1").arg(D::txt(p, "title")); },
        g([](Run &run, const Action &a) {
            const auto d = show(run, a.p);
            const Obj ss = d->doc.obj("Slides");
            const int n = int(ss.num("Count")), at = run.integer(a.p, "at", 0);
            const Obj s = ss.obj("Add", {at >= 1 && at <= n ? at : n + 1, run.raw(a.p, "layout").toInt()});
            const Obj shapes = s.obj("Shapes");
            const auto put = [&](int i, QString t) {
                if (t.isEmpty() || int(shapes.num("Count")) < i) return;
                shapes.obj("Item", {i}).obj("TextFrame").obj("TextRange").put("Text", t.replace(QLatin1String("\r\n"), QLatin1String("\n")).replace(QLatin1Char('\n'), QLatin1Char('\r')));
            };
            put(1, run.text(a.p, "title"));
            put(2, run.text(a.p, "text"));
        }));
    add("pp.fill", "Fill in a template", {show_, of(PT::Expr, "data", "With", QStringLiteral("row")).hint("A record: its parts replace {{Name}} and so on on every slide")}, [](J p, LibP) { return QStringLiteral("Fill in with %1").arg(D::str(p, "data")); },
        g([each](Run &run, const Action &a) {
            const auto d = show(run, a.p);
            const QVariantMap m = A::record(run, a.p, "data");
            const auto fill = [&](const Obj &range) {
                for (auto i = m.begin(); i != m.end(); ++i)
                    for (int k = 0; k < 200 && range.obj("Replace", {QStringLiteral("{{%1}}").arg(i.key()), plain(i.value()), 0, 0, 0}); ++k) {
                        if (!range.str("Text").contains(QStringLiteral("{{%1}}").arg(i.key()), Qt::CaseInsensitive)) break;
                    }
            };
            each(d->doc, [&](const Obj &, const Obj &sh) {
                if (sh.get("HasTable").toDouble() != 0) {
                    const Obj t = sh.obj("Table");
                    for (int r = 1; r <= int(t.obj("Rows").num("Count")); ++r)
                        for (int c = 1; c <= int(t.obj("Columns").num("Count")); ++c) fill(t.obj("Cell", {r, c}).obj("Shape").obj("TextFrame").obj("TextRange"));
                } else if (sh.get("HasTextFrame").toDouble() != 0) fill(sh.obj("TextFrame").obj("TextRange"));
            });
        }));
    add("pp.text", "Read the text", {show_, A::var("Store it in", "slides")}, [](J p, LibP) { return QStringLiteral("%1 = the slides' text").arg(D::str(p, "var")); },
        g([](Run &run, const Action &a) {
            Table t;
            t.cols = {QStringLiteral("Slide"), QStringLiteral("Text"), QStringLiteral("Notes")};
            int n = 0;
            for (const Obj &s : show(run, a.p)->doc.obj("Slides").all()) {
                QStringList l;
                for (const Obj &sh : s.obj("Shapes").all())
                    if (sh.get("HasTextFrame").toDouble() != 0) {
                        const QString x = sh.obj("TextFrame").obj("TextRange").str("Text").replace(QLatin1Char('\r'), QLatin1Char('\n')).trimmed();
                        if (!x.isEmpty()) l << x;
                    }
                QString notes;
                try {
                    notes = s.obj("NotesPage").obj("Shapes").obj("Placeholders", {2}).obj("TextFrame").obj("TextRange").str("Text").replace(QLatin1Char('\r'), QLatin1Char('\n'));
                } catch (const Com::Error &) {
                }
                t.rows.append({double(++n), l.join(QLatin1Char('\n')), notes});
            }
            A::store(run, a.p, "var", t.toVariant());
        }),
        "A table with one row for each slide");
    add("pp.image", "Put a picture on a slide", {show_, num("slide", "Slide", 0).hint("0: the last one"), of(PT::File, "file", "Picture"), num("x", "Left", 60), num("y", "Top", 120), num("w", "Width", 600).hint("Points: a slide is 960 wide. 0: as it is")}, [](J p, LibP) { return QStringLiteral("Picture %1").arg(D::file(p, "file")); },
        g([slideOf](Run &run, const Action &a) {
            const auto d = show(run, a.p);
            const double w = run.num(a.p, "w");
            slideOf(run, d->doc, a.p).obj("Shapes").obj("AddPicture", {nativePath(A::existing(run, a.p, "file")), 0, -1, run.num(a.p, "x"), run.num(a.p, "y"), w > 0 ? w : -1.0, -1.0});
        }));
    add("pp.table", "Put a table on a slide", {show_, num("slide", "Slide", 0).hint("0: the last one"), A::tableParam(), num("x", "Left", 60), num("y", "Top", 130), num("w", "Width", 840), num("size", "Text size", 14)}, [](J p, LibP) { return QStringLiteral("Table %1").arg(D::str(p, "table")); },
        g([slideOf](Run &run, const Action &a) {
            const auto d = show(run, a.p);
            const Table t = A::table(run, a.p, "table");
            if (t.rows.size() > 60) throw RunError{QStringLiteral("%1 rows don't fit on a slide").arg(t.rows.size())};
            const Obj tb = slideOf(run, d->doc, a.p).obj("Shapes").obj("AddTable", {int(t.rows.size()) + 1, int(t.cols.size()), run.num(a.p, "x"), run.num(a.p, "y"), run.num(a.p, "w", 840)}).obj("Table");
            const double size = run.num(a.p, "size", 14);
            for (int r = 0; r <= t.rows.size(); ++r)
                for (int c = 0; c < t.cols.size(); ++c) {
                    const Obj tr = tb.obj("Cell", {r + 1, c + 1}).obj("Shape").obj("TextFrame").obj("TextRange");
                    tr.put("Text", r ? plain(t.at(r - 1, c)) : t.cols[c]);
                    if (size > 0) tr.obj("Font").put("Size", size);
                }
        }));
    add("pp.save", "Save a presentation", {show_, of(PT::SaveFile, "file", "As").hint("pptx, pdf, or png for a folder of pictures. Empty: where it is")}, [](J p, LibP) { return QStringLiteral("Save the presentation%1").arg(A::lit(p, "file", "") ? QString() : QStringLiteral(" as ") + D::file(p, "file")); },
        g([](Run &run, const Action &a) {
            const auto d = show(run, a.p);
            if (run.text(a.p, "file").trimmed().isEmpty()) {
                d->doc.call("Save");
                return;
            }
            const QString f = nativePath(A::path(run, a.p, "file")), x = QFileInfo(f).suffix().toLower();
            A::makeFolderFor(f);
            d->doc.call("SaveAs", {f, x == QLatin1String("pdf") ? 32 : x == QLatin1String("png") ? 18 : x == QLatin1String("jpg") ? 17 : 24});
        }));
    add("pp.close", "Close a presentation", {show_, check("save", "Save it first")}, [](J p, LibP) { return p.value("save").toBool() ? QStringLiteral("Save and close the presentation") : QStringLiteral("Close the presentation"); },
        g([](Run &run, const Action &a) {
            const auto d = show(run, a.p);
            d->close(run.flag(a.p, "save"));
            run.drop(d);
        }));
}

void D::office(Registry &r) {
    excelActions(r);
    wordActions(r);
    powerpointActions(r);
}
