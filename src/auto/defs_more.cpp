// Actions for window elements, scripts, passwords, work lists, dialogs, the system and databases; and Automation's conditions.
#include <QBuffer>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHostInfo>
#include <QImage>
#include <QNetworkInterface>
#include <QPixmap>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QStorageInfo>
#include <QTcpSocket>

#include "auto/autodefs.h"
#include "auto/cdp.h"
#include "auto/com.h"
#include "auto/exprlib.h"
#include "auto/script.h"
#include "auto/store.h"
#include "auto/uia.h"
#include "engine/screen.h"
#include "engine/winutil.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <winspool.h>
#include <winsvc.h>

using namespace P;

static QRect workArea(Win::Hwnd h) {
    MONITORINFO m{};
    m.cbSize = sizeof m;
    GetMonitorInfoW(MonitorFromWindow(reinterpret_cast<HWND>(h), MONITOR_DEFAULTTONEAREST), &m);
    return QRect(QPoint(m.rcWork.left, m.rcWork.top), QSize(m.rcWork.right - m.rcWork.left, m.rcWork.bottom - m.rcWork.top));
}

static QString dataDir(Run &run) { return run.host.command(QStringLiteral("dataDir"), {}, &run).toString(); }

// ======================================================================================== window elements
static Uia::Find finder(Run &run, J p) {
    Uia::Find f;
    const QString spec = run.text(p, "win");
    f.window = Win::find(spec);
    if (!f.window) throw RunError{QStringLiteral("there's no window “%1”").arg(spec)};
    f.name = run.text(p, "name").trimmed();
    f.type = run.raw(p, "type");
    f.id = run.text(p, "id").trimmed();
    f.in = run.text(p, "in").trimmed();
    f.n = qMax(1, run.integer(p, "n", 1));
    return f;
}

static Exec guardUia(const std::function<void(Run &, const Action &)> &f) {
    return [f](Run &run, const Action &a) {
        try {
            f(run, a);
        } catch (const Uia::Error &e) {
            throw RunError{e.text};
        }
    };
}

// until it's there
static Uia::Find wait(Run &run, J p) {
    Uia::Find f;
    const double t = run.num(p, "timeout", 5);
    QString why;
    if (!run.waitUntil(qMax(0.0, t) * 1000 + 1, 120, [&] {
            try {
                f = finder(run, p);
                return Uia::exists(f);
            } catch (const RunError &e) {
                why = e.text;
                return false;
            }
        }))
        throw RunError{f.window ? QStringLiteral("there's no %1 in the window").arg(f.text()) : why};
    return f;
}

void D::elements(Registry &r) {
    Adder add(r, "Window elements", "target");
    const Param win = of(PT::Window, "win", "Window").hint("Part of its title, exe:name.exe, class:Name or re:pattern. Empty: the window in front");
    Param type = choice("type", "Kind", {{"", "Any"}});
    for (const QString &t : Uia::types()) type.options.append({t, t});
    const Param name = text("name", "Name").hint("What it says, or is called. “Pick” finds it"), id = text("id", "Automation ID"), in = text("in", "Inside").hint("The name of what it's in"), n = num("n", "Which", 1).hint("When several fit: 1 is the first"), give = num("timeout", "Give up after", 5).sfx("s");
    const Params which{of(PT::Pick, "pick", "", QJsonValue()), win, name, type, id, in, n};
    const auto with = [&](std::initializer_list<Param> more) {
        Params ps = which;
        for (const Param &x : more) ps.append(x);
        return ps;
    };
    const auto what = [](J p) {
        const QString nm = p.value("name").toString(), i = p.value("id").toString(), t = p.value("type").toString();
        return !nm.isEmpty() ? QStringLiteral("“%1”").arg(nm) : !i.isEmpty() ? i : t.isEmpty() ? QStringLiteral("…") : t;
    };

    add("el.set", "Fill in a box", with({lines("text", "Text"), give}), [what](J p, LibP) { return QStringLiteral("%1: %2").arg(what(p), D::txt(p, "text")); }, guardUia([](Run &run, const Action &a) { Uia::setText(wait(run, a.p), run.text(a.p, "text")); }), "Directly, without the keyboard: also in a window behind others");
    add("el.check", "Tick or untick", with({choice("to", "To", {{"on", "Ticked"}, {"off", "Not ticked"}}), give}), [what](J p, LibP) { return QStringLiteral("%1 %2").arg(A::lit(p, "to", "on") ? QStringLiteral("Tick") : QStringLiteral("Untick"), what(p)); }, guardUia([](Run &run, const Action &a) { Uia::check(wait(run, a.p), A::lit(a.p, "to", "on")); }));
    add("el.choose", "Choose in a list", with({text("item", "Item"), give}), [what](J p, LibP) { return QStringLiteral("%1: %2").arg(what(p), D::txt(p, "item")); }, guardUia([](Run &run, const Action &a) { Uia::choose(wait(run, a.p), run.text(a.p, "item")); }), "In a list, a drop-down list, tabs, a tree or radio buttons");
    add("el.menu", "Choose in a menu", {win, text("path", "Menu", "File > Save as")}, [](J p, LibP) { return QStringLiteral("Menu %1").arg(D::str(p, "path")); },
        guardUia([](Run &run, const Action &a) {
            const Win::Hwnd h = Win::find(run.text(a.p, "win"));
            if (!h) throw RunError{QStringLiteral("there's no window “%1”").arg(run.text(a.p, "win"))};
            Uia::menu(h, run.text(a.p, "path").split(QLatin1Char('>'), Qt::SkipEmptyParts));
        }));
    add("el.expand", "Open or close a branch", with({choice("to", "To", {{"open", "Open"}, {"close", "Closed"}}), give}), [what](J p, LibP) { return QStringLiteral("%1 %2").arg(A::lit(p, "to", "open") ? QStringLiteral("Open") : QStringLiteral("Close"), what(p)); }, guardUia([](Run &run, const Action &a) { Uia::expand(wait(run, a.p), A::lit(a.p, "to", "open")); }));
    add("el.focus", "Put the focus on it", with({give}), [what](J p, LibP) { return QStringLiteral("Focus %1").arg(what(p)); }, guardUia([](Run &run, const Action &a) { Uia::focus(wait(run, a.p)); }));
    add("el.wait", "Wait for an element", with({choice("for", "Until it", {{"exists", "Is there"}, {"gone", "Is gone"}, {"enabled", "Can be used"}, {"text", "Says"}}), text("text", "Text").when("for=text"), num("timeout", "Give up after", 20).sfx("s"), choice("fail", "If it doesn't happen", {{"error", "Stop with an error"}, {"go", "Carry on"}}), A::var("Store whether it did in", "")}),
        [what](J p, LibP) { return QStringLiteral("Wait until %1 %2").arg(what(p), D::pick(actionDefs(), "el.wait", p, "for").toLower()); },
        guardUia([](Run &run, const Action &a) {
            const QString k = run.raw(a.p, "for");
            const double t = run.num(a.p, "timeout", 20);
            const bool ok = run.waitUntil(t > 0 ? t * 1000 : -1, 150, [&] {
                Uia::Info i;
                bool there = false;
                try {
                    there = Uia::exists(finder(run, a.p), &i);
                } catch (const RunError &) {
                }
                if (k == QLatin1String("gone")) return !there;
                if (k == QLatin1String("enabled")) return there && i.enabled;
                if (k == QLatin1String("text")) return there && (i.value + QLatin1Char('\n') + i.name).contains(run.text(a.p, "text"), Qt::CaseInsensitive);
                return there;
            });
            A::store(run, a.p, "var", ok);
            if (!ok && A::lit(a.p, "fail", "error")) throw RunError{QStringLiteral("gave up waiting")};
        }));
    add("el.read", "Read an element", with({choice("what", "Its", {{"value", "Text or value"}, {"name", "Name"}, {"checked", "Tick: true or false"}, {"enabled", "Whether it can be used"}, {"items", "Items, as a list"}, {"all", "All of it, as a record"}}), give, A::var("Store it in", "text")}), [what](J p, LibP) { return QStringLiteral("%1 = %2").arg(D::str(p, "var"), what(p)); },
        guardUia([](Run &run, const Action &a) {
            const auto f = wait(run, a.p);
            const QString k = run.raw(a.p, "what");
            if (k == QLatin1String("items")) {
                QVariantList l;
                for (const QString &s : Uia::items(f)) l << s;
                A::store(run, a.p, "var", l);
                return;
            }
            const Uia::Info i = Uia::info(f);
            QVariant v = i.value.isEmpty() ? i.name : i.value;
            if (k == QLatin1String("name")) v = i.name;
            else if (k == QLatin1String("checked")) v = i.checked || i.selected;
            else if (k == QLatin1String("enabled")) v = i.enabled;
            else if (k == QLatin1String("all")) v = QVariantMap{{"Name", i.name}, {"Value", i.value}, {"Type", i.type}, {"Id", i.id}, {"Class", i.cls}, {"Enabled", i.enabled}, {"Checked", i.checked}, {"X", double(i.rect.x())}, {"Y", double(i.rect.y())}, {"W", double(i.rect.width())}, {"H", double(i.rect.height())}};
            A::store(run, a.p, "var", v);
        }));
    add("el.table", "Read a table from a window", with({check("header", "The first row has the names of the columns").hint("Only when the table itself doesn't say them"), give, A::var("Store it in", "data")}), [what](J p, LibP) { return QStringLiteral("%1 = table %2").arg(D::str(p, "var"), what(p)); }, guardUia([](Run &run, const Action &a) { A::store(run, a.p, "var", Uia::table(wait(run, a.p), run.flag(a.p, "header")).toVariant()); }), "Lists and grids of other programs");
    add("el.shot", "Picture of an element", with({of(PT::SaveFile, "file", "File", QStringLiteral("element.png")), give}), [what](J p, LibP) { return QStringLiteral("%1 → %2").arg(what(p), D::file(p, "file")); },
        guardUia([](Run &run, const Action &a) {
            const Uia::Info i = Uia::info(wait(run, a.p));
            const QString f = A::path(run, a.p, "file");
            A::makeFolderFor(f);
            if (i.rect.isEmpty() || !Screen::grab(i.rect).save(f)) throw RunError{QStringLiteral("%1 can't be written").arg(f)};
        }));
    add("win.arrange", "Arrange windows", {lines("list", "Windows", "exe:chrome.exe = left\nexe:code.exe = right").hint("One per line: window = left, right, top, bottom, full, center, topleft, topright, bottomleft, bottomright, or x, y, w, h. After a bar what to start when it isn't open: exe:notepad.exe = left | notepad.exe"), num("wait", "Wait for what's started", 10).sfx("s")}, [](J p, LibP) { return QStringLiteral("Arrange: %1").arg(D::str(p, "list").replace(QLatin1Char('\n'), QLatin1String("; "))); },
        [](Run &run, const Action &a) {
            for (const QString &l : run.text(a.p, "list").split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
                const QString left = l.section(QLatin1Char('|'), 0, 0), start = l.section(QLatin1Char('|'), 1).trimmed();
                const int e = int(left.lastIndexOf(QLatin1Char('=')));
                if (e <= 0) continue;
                const QString spec = left.left(e).trimmed(), where = left.mid(e + 1).trimmed().toLower().remove(QLatin1Char(' '));
                Win::Hwnd h = Win::find(spec);
                if (!h && !start.isEmpty()) {
                    ShellExecuteW(nullptr, nullptr, reinterpret_cast<const wchar_t *>(start.utf16()), nullptr, nullptr, SW_SHOWNORMAL);
                    run.waitUntil(run.num(a.p, "wait", 10) * 1000, 150, [&] { return (h = Win::find(spec)) != 0; });
                }
                if (!h) {
                    if (!start.isEmpty()) throw RunError{QStringLiteral("“%1” didn't open").arg(start)};
                    run.host.log(QStringLiteral("info"), QStringLiteral("There's no window “%1” to arrange").arg(spec), &run);
                    continue;
                }
                const QRect s = workArea(h);
                const int hw = s.width() / 2, hh = s.height() / 2;
                QRect r = s;
                static const QRegularExpression nums(QStringLiteral("^(-?\\d+),(-?\\d+),(\\d+),(\\d+)$"));
                if (const auto m = nums.match(where); m.hasMatch()) r = QRect(m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt(), m.captured(4).toInt());
                else if (where == QLatin1String("left")) r.setWidth(hw);
                else if (where == QLatin1String("right")) r.setLeft(s.left() + hw);
                else if (where == QLatin1String("top")) r.setHeight(hh);
                else if (where == QLatin1String("bottom")) r.setTop(s.top() + hh);
                else if (where == QLatin1String("topleft")) r = QRect(s.left(), s.top(), hw, hh);
                else if (where == QLatin1String("topright")) r = QRect(s.left() + hw, s.top(), hw, hh);
                else if (where == QLatin1String("bottomleft")) r = QRect(s.left(), s.top() + hh, hw, hh);
                else if (where == QLatin1String("bottomright")) r = QRect(s.left() + hw, s.top() + hh, hw, hh);
                else if (where == QLatin1String("center")) r = QRect(s.left() + s.width() / 6, s.top() + s.height() / 6, s.width() * 2 / 3, s.height() * 2 / 3);
                else if (where == QLatin1String("min")) {
                    Win::setState(h, QStringLiteral("minimize"));
                    continue;
                } else if (where != QLatin1String("full")) throw RunError{QStringLiteral("“%1” isn't a place").arg(where)};
                Win::setState(h, QStringLiteral("restore"));
                Win::moveTo(h, r, true, true);
            }
        },
        "A whole workspace at once, and starts what isn't open", "resize");
}

// =============================================================================================== scripts
static QVariantMap scriptVars(Run &run, J p) {
    QVariantMap m;
    for (QString v : run.raw(p, "give").split(QRegularExpression(QStringLiteral("[,;\\s]+")), Qt::SkipEmptyParts)) {
        // name, or name=expression
        const int e = int(v.indexOf(QLatin1Char('=')));
        if (e > 0) m.insert(v.left(e).trimmed(), Expr::eval(v.mid(e + 1), run));
        else m.insert(v, run.var(v));
    }
    return m;
}

static void finishScript(Run &run, J p, const Scripts::Result &res, const QString &name) {
    if (!res.error.isEmpty()) throw RunError{name + QStringLiteral(": ") + res.error};
    for (auto i = res.vars.begin(); i != res.vars.end(); ++i) run.setVar(i.key(), i.value());
    A::store(run, p, "var", res.out);
    A::store(run, p, "code", double(res.code));
    if (res.code && run.raw(p, "fail") == QLatin1String("error")) throw RunError{QStringLiteral("%1 ended with %2%3").arg(name).arg(res.code).arg(res.out.isEmpty() ? QString() : QStringLiteral(": ") + res.out.right(400).simplified())};
}

void D::scripts(Registry &r) {
    Adder add(r, "Scripts", "terminal");
    Param lang = choice("lang", "Language", {{"ahk2", "AutoHotkey v2"}});
    lang.options.clear();
    for (const auto &l : Scripts::langs()) lang.options.append({l.id, l.program.isEmpty() ? l.name + QStringLiteral(" (not installed)") : l.name});
    lang.def = QStringLiteral("ahk2");
    const Param give = text("give", "Give it variables").hint("Names, with commas: the script has them as its own. total=sum(data, 'Amount') for an expression"), fail = choice("fail", "If it ends with an error", {{"error", "Stop with an error"}, {"go", "Carry on"}}), timeout = num("timeout", "Give up after", 120).sfx("s").hint("0: never"), out = A::var("Store its output in", "output"), code = of(PT::Var, "code", "Store its exit code in");

    add("sc.run", "Run a script", {lang, of(PT::Code, "src", "Script").hint("Out(text) writes to the output; Give(\"name\", value) sets a variable of the flow"), give, text("args", "Arguments"), of(PT::Folder, "dir", "Start in"), timeout, fail, out, code}, [](J p, LibP) { return QStringLiteral("%1: %2").arg(Scripts::lang(p.value("lang").toString()).name, D::code(p, "src")); },
        [](Run &run, const Action &a) {
            const QString l = run.raw(a.p, "lang");
            const auto res = Scripts::run(l, run.raw(a.p, "src"), scriptVars(run, a.p), QProcess::splitCommand(run.text(a.p, "args")), run.text(a.p, "dir").trimmed(), run.num(a.p, "timeout", 120), [&] { return !run.stopped(); });
            run.check();
            finishScript(run, a.p, res, Scripts::lang(l).name);
        },
        "AutoHotkey, PowerShell, Python, batch, VBScript or JavaScript: with the flow's variables, and its output back");
    add("sc.saved", "Run a saved script", {of(PT::ScriptRef, "script", "Script"), give, text("args", "Arguments"), timeout, fail, out, code}, [](J p, LibP l) { return QStringLiteral("Script %1").arg(l ? l->scriptName(p.value("script").toString()) : QString()); },
        [](Run &run, const Action &a) {
            const QJsonObject o = run.host.command(QStringLiteral("script"), {{"id", run.raw(a.p, "script")}}, &run).toJsonObject();
            if (o.isEmpty()) throw RunError{QStringLiteral("the script doesn't exist")};
            const Script s = Script::fromJson(o);
            const auto res = Scripts::run(s.lang, s.code, scriptVars(run, a.p), QProcess::splitCommand(run.text(a.p, "args")), {}, run.num(a.p, "timeout", 120), [&] { return !run.stopped(); });
            run.check();
            finishScript(run, a.p, res, s.name);
        });
    add("sc.host", "Start or stop a script that stays on", {of(PT::ScriptRef, "script", "Script"), choice("to", "Do", {{"start", "Start it"}, {"stop", "Stop it"}, {"toggle", "The other way"}})}, [](J p, LibP l) { return QStringLiteral("%1 %2").arg(D::pick(actionDefs(), "sc.host", p, "to"), l ? l->scriptName(p.value("script").toString()) : QString()); },
        [](Run &run, const Action &a) {
            const QString err = run.host.command(QStringLiteral("scriptHost"), {{"id", run.raw(a.p, "script")}, {"to", run.raw(a.p, "to")}}, &run).toString();
            if (!err.isEmpty()) throw RunError{err};
        },
        "Such as an AutoHotkey script with hotkeys of its own");

    // ---- passwords
    Adder vault(r, "Passwords", "lock");
    const Param entry = of(PT::VaultRef, "entry", "Password").hint("Kept by Windows, for you only. Data page, Passwords");
    vault("va.type", "Type a password", {entry, choice("what", "Type", {{"secret", "The password"}, {"user", "The user name"}, {"both", "User name, Tab, password"}}), check("enter", "Then press Enter")}, [](J p, LibP) { return QStringLiteral("Type the password %1").arg(D::str(p, "entry")); },
        [](Run &run, const Action &a) {
            Vault::Entry e;
            if (!Vault::get(run.raw(a.p, "entry"), &e)) throw RunError{QStringLiteral("there's no password “%1” (Data page, Passwords)").arg(run.raw(a.p, "entry"))};
            const QString w = run.raw(a.p, "what");
            const auto tap = [&](const char *k) {
                run.tap(Keys::Combo::parse(QString::fromLatin1(k)), 0);
                run.sleep(60, false);
            };
            if (w != QLatin1String("secret")) run.type(e.user, 5);
            if (w == QLatin1String("both")) tap("Tab");
            if (w != QLatin1String("user")) run.type(e.secret, 5);
            if (run.flag(a.p, "enter")) tap("Enter");
        },
        "Into the window in front. It never shows up in the flow, the log or the variables");
    vault("va.web", "Fill in a password on a page", {entry, of(PT::WebEl, "user", "Field for the user name", QStringLiteral("input[type=email]")).hint("Empty: not filled in"), of(PT::WebEl, "pass", "Field for the password", QStringLiteral("input[type=password]")), of(PT::WebEl, "send", "Then click").hint("text=Sign in")}, [](J p, LibP) { return QStringLiteral("Password %1 on the page").arg(D::str(p, "entry")); },
        [](Run &run, const Action &a) {
            Vault::Entry e;
            if (!Vault::get(run.raw(a.p, "entry"), &e)) throw RunError{QStringLiteral("there's no password “%1” (Data page, Passwords)").arg(run.raw(a.p, "entry"))};
            auto b = run.resource<Cdp::Browser>(QString());
            if (!b) throw RunError{QStringLiteral("no browser is open yet")};
            try {
                if (const QString u = run.text(a.p, "user").trimmed(); !u.isEmpty()) b->page().on(u, QStringLiteral("set"), {e.user}, 10);
                if (const QString p = run.text(a.p, "pass").trimmed(); !p.isEmpty()) b->page().on(p, QStringLiteral("set"), {e.secret}, 10);
                if (const QString s = run.text(a.p, "send").trimmed(); !s.isEmpty()) b->page().on(s, QStringLiteral("press"), {}, 10);
            } catch (const Cdp::Error &x) {
                throw RunError{x.text};
            }
        });
    vault("va.get", "Get a password into a variable", {entry, choice("what", "Get", {{"secret", "The password"}, {"user", "The user name"}}), A::var("Store it in", "password")}, [](J p, LibP) { return QStringLiteral("%1 = password %2").arg(D::str(p, "var"), D::str(p, "entry")); },
        [](Run &run, const Action &a) {
            Vault::Entry e;
            if (!Vault::get(run.raw(a.p, "entry"), &e)) throw RunError{QStringLiteral("there's no password “%1” (Data page, Passwords)").arg(run.raw(a.p, "entry"))};
            if (A::lit(a.p, "what", "user")) A::store(run, a.p, "var", e.user);
            else run.setSecret(run.raw(a.p, "var"), e.secret);
        },
        "For a script or a web request. The variable is hidden wherever variables are shown");

    // ---- work lists
    Adder qu(r, "Work lists", "list");
    const Param list = text("list", "Work list", "work");
    qu("wq.add", "Put on a work list", {list, A::tableParam("Rows"), text("key", "Not twice the same").hint("A column: what's on the list already isn't added again"), A::var("Store how many were new in", "")}, [](J p, LibP) { return QStringLiteral("%1 → work list %2").arg(D::str(p, "table"), D::str(p, "list")); },
        [](Run &run, const Action &a) { A::store(run, a.p, "var", double(Queue(dataDir(run), run.text(a.p, "list")).add(A::table(run, a.p, "table").toVariant(), run.text(a.p, "key")))); },
        "It is kept: what a run didn't get done, the next one does");
    qu("wq.next", "Next from a work list", {list, A::var("Store it in", "item"), choice("empty", "If there's nothing left", {{"stop", "End the flow"}, {"break", "Leave the loop"}, {"none", "Carry on with nothing"}})}, [](J p, LibP) { return QStringLiteral("%1 = next of %2").arg(D::str(p, "var"), D::str(p, "list")); },
        [](Run &run, const Action &a) {
            Queue q(dataDir(run), run.text(a.p, "list"));
            Queue::Item i;
            if (q.next(&i)) {
                QVariantMap m = i.data;
                run.setVar(QStringLiteral("_work_") + QString(run.text(a.p, "list")).toLower().replace(QRegularExpression(QStringLiteral("\\W")), QStringLiteral("_")), i.id);
                A::store(run, a.p, "var", m);
                return;
            }
            if (A::lit(a.p, "empty", "stop")) throw StopRun{};
            A::store(run, a.p, "var", QVariantMap());
            if (A::lit(a.p, "empty", "break")) throw LeaveLoop{};
        });
    qu("wq.mark", "Done or failed", {list, choice("to", "It is", {{"done", "Done"}, {"failed", "Failed"}}), text("note", "Note"), num("tries", "Try it at most", 3).sfx("times").when("to=failed")}, [](J p, LibP) { return QStringLiteral("%1: %2").arg(D::str(p, "list"), D::pick(actionDefs(), "wq.mark", p, "to").toLower()); },
        [](Run &run, const Action &a) {
            const QString v = QStringLiteral("_work_") + QString(run.text(a.p, "list")).toLower().replace(QRegularExpression(QStringLiteral("\\W")), QStringLiteral("_"));
            QVariant d;
            QString err;
            run.call(QStringLiteral("defined"), {v}, d, err);
            if (!d.toBool()) throw RunError{QStringLiteral("nothing was taken from this work list yet")};
            Queue(dataDir(run), run.text(a.p, "list")).mark(run.var(v).toString(), run.raw(a.p, "to"), run.text(a.p, "note"), qMax(1, run.integer(a.p, "tries", 3)));
        });
    qu("wq.info", "About a work list", {list, choice("what", "Get", {{"new", "How many are to do"}, {"done", "How many are done"}, {"failed", "How many failed"}, {"table", "All of it, as a table"}}), A::var("Store it in", "left")}, [](J p, LibP) { return QStringLiteral("%1 = %2 of %3").arg(D::str(p, "var"), D::pick(actionDefs(), "wq.info", p, "what").toLower(), D::str(p, "list")); },
        [](Run &run, const Action &a) {
            const Queue q(dataDir(run), run.text(a.p, "list"));
            A::store(run, a.p, "var", A::lit(a.p, "what", "table") ? q.table().toVariant() : QVariant(double(q.count(run.raw(a.p, "what")))));
        });
    qu("wq.clear", "Clear a work list", {list, choice("what", "Do", {{"done", "Remove what is done"}, {"all", "Remove everything"}, {"retry", "What failed is to do again"}})}, [](J p, LibP) { return QStringLiteral("%1: %2").arg(D::str(p, "list"), D::pick(actionDefs(), "wq.clear", p, "what").toLower()); },
        [](Run &run, const Action &a) {
            Queue q(dataDir(run), run.text(a.p, "list"));
            if (A::lit(a.p, "what", "retry")) q.reset(QStringLiteral("failed"));
            else q.clear(A::lit(a.p, "what", "done") ? QStringLiteral("done") : QString());
        });
}

// =============================================================================================== dialogs
void D::dialogs(Registry &r) {
    Adder add(r, "Dialogs", "question", "");
    add("dl.form", "Ask with a form", {text("title", "Title", "Please fill in"), lines("fields", "Fields", "Name\nDate: date\nKind: choice Invoice|Offer|Reminder\nAmount: number = 100\nPaid: check").hint("One per line: Name: kind = suggestion. Kinds: text, long, number, date, choice A|B|C, check, file, folder, password"), A::var("Store it in", "form"), check("stop", "Stop when cancelled", true)}, [](J p, LibP) { return QStringLiteral("%1 = form: %2").arg(D::str(p, "var"), D::str(p, "title")); },
        [](Run &run, const Action &a) {
            const QVariant v = run.host.ask({{"kind", "form"}, {"title", run.text(a.p, "title")}, {"fields", run.text(a.p, "fields")}}, run);
            if (!v.isValid() && run.flag(a.p, "stop")) throw StopRun{};
            A::store(run, a.p, "var", v.isValid() ? v : QVariant(QVariantMap()));
        },
        "One window with several fields; the answers are a record: form.Name");
    add("dl.file", "Ask for a file or folder", {choice("what", "Ask for", {{"open", "A file"}, {"many", "Several files"}, {"save", "Where to save"}, {"folder", "A folder"}}), text("title", "Title", "Choose a file"), text("filter", "Kinds", "Excel (*.xlsx);;All files (*.*)").when("what!=folder"), A::var("Store it in", "file"), check("stop", "Stop when cancelled", true)}, [](J p, LibP) { return QStringLiteral("%1 = %2").arg(D::str(p, "var"), D::txt(p, "title")); },
        [](Run &run, const Action &a) {
            const QVariant v = run.host.ask({{"kind", "file"}, {"what", run.raw(a.p, "what")}, {"title", run.text(a.p, "title")}, {"filter", run.text(a.p, "filter")}}, run);
            if ((!v.isValid() || (v.typeId() == QMetaType::QVariantList && v.toList().isEmpty())) && run.flag(a.p, "stop")) throw StopRun{};
            A::store(run, a.p, "var", v);
        });
    add("dl.pick", "Choose rows of a table", {A::tableParam(), text("title", "Title", "Choose"), check("many", "Several", true), A::var("Store them in", "chosen"), check("stop", "Stop when cancelled", true)}, [](J p, LibP) { return QStringLiteral("%1 = choose from %2").arg(D::str(p, "var"), D::str(p, "table")); },
        [](Run &run, const Action &a) {
            const Table t = A::table(run, a.p, "table");
            const QVariant v = run.host.ask({{"kind", "table"}, {"title", run.text(a.p, "title")}, {"cols", QJsonArray::fromStringList(t.cols)}, {"csv", t.toCsv()}, {"choose", true}, {"many", run.flag(a.p, "many")}}, run);
            if (!v.isValid() && run.flag(a.p, "stop")) throw StopRun{};
            Table o;
            o.cols = t.cols;
            for (const QVariant &x : v.toList())
                if (x.toInt() >= 0 && x.toInt() < t.rows.size()) o.rows.append(t.rows[x.toInt()]);
            if (run.flag(a.p, "many")) A::store(run, a.p, "var", o.toVariant());
            else A::store(run, a.p, "var", o.rows.isEmpty() ? QVariantMap() : o.row(0));
        });
    add("dl.progress", "Show progress", {text("text", "Text", "Working…"), num("done", "Done", 0), num("of", "Of", 100).hint("0: end it")}, [](J p, LibP) { return QStringLiteral("Progress: %1").arg(D::txt(p, "text")); },
        [](Run &run, const Action &a) { run.host.show({{"kind", "progress"}, {"text", run.text(a.p, "text")}, {"done", run.num(a.p, "done")}, {"of", run.num(a.p, "of", 100)}, {"run", double(run.id)}}); },
        "A small window with a bar. It goes by itself when the flow ends");
}

// ================================================================================================ system
namespace {
QString lastError() {
    wchar_t *b = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, GetLastError(), 0, reinterpret_cast<wchar_t *>(&b), 0, nullptr);
    const QString s = b ? QString::fromWCharArray(b).simplified() : QString();
    if (b) LocalFree(b);
    return s;
}

QString serviceState(const QString &name) {
    const SC_HANDLE m = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!m) return {};
    const SC_HANDLE s = OpenServiceW(m, reinterpret_cast<const wchar_t *>(name.utf16()), SERVICE_QUERY_STATUS);
    QString out;
    SERVICE_STATUS st{};
    if (s && QueryServiceStatus(s, &st)) out = st.dwCurrentState == SERVICE_RUNNING ? QStringLiteral("running") : st.dwCurrentState == SERVICE_STOPPED ? QStringLiteral("stopped") : QStringLiteral("changing");
    if (s) CloseServiceHandle(s);
    CloseServiceHandle(m);
    return out;
}

bool online(const QString &host, quint16 port, int ms) {
    QTcpSocket s;
    s.connectToHost(host, port);
    return s.waitForConnected(ms);
}

struct Db : Resource {
    Com::Obj c;
    ~Db() override {
        try {
            if (c) c.call("Close");
        } catch (const Com::Error &) {
        }
    }
};
}  // namespace

void D::systemMore(Registry &r) {
    Adder add(r, "System", "system", "");
    add("sy.service", "Windows service", {text("name", "Service", "Spooler"), choice("do", "Do", {{"start", "Start"}, {"stop", "Stop"}, {"restart", "Restart"}, {"state", "Say whether it runs"}}), A::var("Store it in", "state").when("do=state")}, [](J p, LibP) { return QStringLiteral("%1: %2").arg(D::pick(actionDefs(), "sy.service", p, "do"), D::str(p, "name")); },
        [](Run &run, const Action &a) {
            const QString n = run.text(a.p, "name").trimmed(), k = run.raw(a.p, "do");
            if (serviceState(n).isEmpty()) throw RunError{QStringLiteral("there's no service “%1”").arg(n)};
            if (k == QLatin1String("state")) {
                A::store(run, a.p, "var", serviceState(n));
                return;
            }
            const SC_HANDLE m = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
            const SC_HANDLE s = OpenServiceW(m, reinterpret_cast<const wchar_t *>(n.utf16()), SERVICE_START | SERVICE_STOP | SERVICE_QUERY_STATUS);
            QString err = s ? QString() : lastError();
            if (s && k != QLatin1String("start") && serviceState(n) != QLatin1String("stopped")) {
                SERVICE_STATUS st{};
                if (!ControlService(s, SERVICE_CONTROL_STOP, &st)) err = lastError();
                else run.waitUntil(30000, 200, [&] { return serviceState(n) == QLatin1String("stopped"); });
            }
            if (s && err.isEmpty() && k != QLatin1String("stop") && serviceState(n) != QLatin1String("running")) {
                if (!StartServiceW(s, 0, nullptr)) err = lastError();
                else run.waitUntil(30000, 200, [&] { return serviceState(n) == QLatin1String("running"); });
            }
            if (s) CloseServiceHandle(s);
            if (m) CloseServiceHandle(m);
            if (!err.isEmpty()) throw RunError{QStringLiteral("%1: %2").arg(n, err)};
        },
        "Starting and stopping needs Keyrondo as administrator");
    add("sy.reg", "Registry", {choice("do", "Do", {{"read", "Read a value"}, {"write", "Write a value"}, {"delete", "Delete a value"}}), text("key", "Key", "HKEY_CURRENT_USER\\Software\\…"), text("name", "Value").hint("Empty: the default one"), text("value", "Data").when("do=write"), choice("type", "As", {{"text", "Text"}, {"number", "Number"}}).when("do=write"), text("def", "Otherwise").when("do=read"), A::var("Store it in", "value").when("do=read")}, [](J p, LibP) { return QStringLiteral("%1: %2").arg(D::pick(actionDefs(), "sy.reg", p, "do"), D::str(p, "key")); },
        [](Run &run, const Action &a) {
            QString k = run.text(a.p, "key").trimmed();
            k.replace(QLatin1String("HKCU\\"), QLatin1String("HKEY_CURRENT_USER\\")).replace(QLatin1String("HKLM\\"), QLatin1String("HKEY_LOCAL_MACHINE\\"));
            if (!k.startsWith(QLatin1String("HKEY_")) || !k.contains(QLatin1Char('\\'))) throw RunError{QStringLiteral("“%1” isn't a registry key").arg(k)};
            QSettings s(k, QSettings::NativeFormat);
            const QString n = run.text(a.p, "name").trimmed().isEmpty() ? QStringLiteral(".") : run.text(a.p, "name").trimmed();
            if (A::lit(a.p, "do", "read")) A::store(run, a.p, "var", s.value(n, run.text(a.p, "def")));
            else {
                if (A::lit(a.p, "do", "delete")) s.remove(n);
                else if (A::lit(a.p, "type", "number")) s.setValue(n, int(run.num(a.p, "value")));
                else s.setValue(n, run.text(a.p, "value"));
                s.sync();
                if (s.status() != QSettings::NoError) throw RunError{QStringLiteral("the registry can't be changed there")};
            }
        });
    add("sy.env", "Environment variable", {choice("do", "Do", {{"get", "Read it"}, {"set", "Set it, for good"}, {"run", "Set it, for programs this flow starts"}}), text("name", "Name", "PATH"), text("value", "Value").when("do!=get"), A::var("Store it in", "value").when("do=get")}, [](J p, LibP) { return QStringLiteral("%1: %2").arg(D::pick(actionDefs(), "sy.env", p, "do"), D::str(p, "name")); },
        [](Run &run, const Action &a) {
            const QString n = run.text(a.p, "name").trimmed();
            if (A::lit(a.p, "do", "get")) A::store(run, a.p, "var", qEnvironmentVariable(n.toUtf8().constData()));
            else {
                qputenv(n.toUtf8().constData(), run.text(a.p, "value").toUtf8());
                if (A::lit(a.p, "do", "set")) {
                    QSettings(QStringLiteral("HKEY_CURRENT_USER\\Environment"), QSettings::NativeFormat).setValue(n, run.text(a.p, "value"));
                    DWORD_PTR res;
                    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"Environment"), SMTO_ABORTIFHUNG, 2000, &res);
                }
            }
        });
    add("sy.list", "List programs, windows or drives", {choice("what", "List", {{"process", "Programs that run"}, {"window", "Windows"}, {"drive", "Drives"}, {"printer", "Printers"}, {"net", "Network connections"}}), A::var("Store it in", "list")}, [](J p, LibP) { return QStringLiteral("%1 = %2").arg(D::str(p, "var"), D::pick(actionDefs(), "sy.list", p, "what").toLower()); },
        [](Run &run, const Action &a) {
            const QString k = run.raw(a.p, "what");
            Table t;
            if (k == QLatin1String("process")) {
                t.cols = {QStringLiteral("Name"), QStringLiteral("Id"), QStringLiteral("Threads")};
                const HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
                PROCESSENTRY32W e{};
                e.dwSize = sizeof e;
                for (BOOL ok = Process32FirstW(s, &e); ok; ok = Process32NextW(s, &e)) t.rows.append({QString::fromWCharArray(e.szExeFile), double(e.th32ProcessID), double(e.cntThreads)});
                CloseHandle(s);
            } else if (k == QLatin1String("window")) {
                t.cols = {QStringLiteral("Title"), QStringLiteral("Program"), QStringLiteral("Class"), QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("W"), QStringLiteral("H")};
                for (const Win::Info &w : Win::list()) t.rows.append({w.title, w.exe, w.cls, double(w.rect.x()), double(w.rect.y()), double(w.rect.width()), double(w.rect.height())});
            } else if (k == QLatin1String("drive")) {
                t.cols = {QStringLiteral("Drive"), QStringLiteral("Name"), QStringLiteral("Free GB"), QStringLiteral("Size GB"), QStringLiteral("Free percent")};
                for (const QStorageInfo &s : QStorageInfo::mountedVolumes())
                    if (s.isReady() && s.bytesTotal() > 0) t.rows.append({QDir::toNativeSeparators(s.rootPath()), s.name(), qRound(double(s.bytesAvailable()) / 1073741824 * 10) / 10.0, qRound(double(s.bytesTotal()) / 1073741824 * 10) / 10.0, double(qRound(100.0 * double(s.bytesAvailable()) / double(s.bytesTotal())))});
            } else if (k == QLatin1String("printer")) {
                t.cols = {QStringLiteral("Name"), QStringLiteral("Default")};
                wchar_t def[512] = {};
                DWORD dn = 512;
                GetDefaultPrinterW(def, &dn);
                DWORD need = 0, n = 0;
                EnumPrintersW(PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS, nullptr, 4, nullptr, 0, &need, &n);
                QByteArray b(int(need), 0);
                if (EnumPrintersW(PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS, nullptr, 4, reinterpret_cast<BYTE *>(b.data()), need, &need, &n))
                    for (DWORD i = 0; i < n; ++i) {
                        const QString nm = QString::fromWCharArray(reinterpret_cast<PRINTER_INFO_4W *>(b.data())[i].pPrinterName);
                        t.rows.append({nm, nm == QString::fromWCharArray(def)});
                    }
            } else {
                t.cols = {QStringLiteral("Name"), QStringLiteral("Address"), QStringLiteral("Up")};
                for (const QNetworkInterface &i : QNetworkInterface::allInterfaces())
                    for (const QNetworkAddressEntry &e : i.addressEntries())
                        if (e.ip().protocol() == QAbstractSocket::IPv4Protocol && !e.ip().isLoopback()) t.rows.append({i.humanReadableName(), e.ip().toString(), bool(i.flags() & QNetworkInterface::IsUp)});
            }
            A::store(run, a.p, "var", t.toVariant());
        });
    add("sy.print", "Print a file", {of(PT::File, "file", "File").hint("Its own program prints it: PDF, Word, pictures, text"), of(PT::PrinterRef, "printer", "Printer").hint("Empty: the default one")}, [](J p, LibP) { return QStringLiteral("Print %1").arg(D::file(p, "file")); },
        [](Run &run, const Action &a) {
            const QString f = A::existing(run, a.p, "file"), pr = run.text(a.p, "printer").trimmed(), args = pr.isEmpty() ? QString() : QLatin1Char('"') + pr + QLatin1Char('"');
            const auto rc = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, pr.isEmpty() ? L"print" : L"printto", reinterpret_cast<const wchar_t *>(f.utf16()), args.isEmpty() ? nullptr : reinterpret_cast<const wchar_t *>(args.utf16()), nullptr, SW_HIDE));
            if (rc <= 32) throw RunError{QStringLiteral("no program prints %1").arg(QFileInfo(f).fileName())};
        });
    add("sy.net", "Is it reachable?", {text("host", "Computer or website", "www.microsoft.com"), num("port", "Port", 443).range(1, 65535), num("timeout", "Give up after", 5).sfx("s"), A::var("Store true or false in", "online")}, [](J p, LibP) { return QStringLiteral("%1 = is %2 reachable").arg(D::str(p, "var"), D::str(p, "host")); },
        [](Run &run, const Action &a) {
            QString h = run.text(a.p, "host").trimmed();
            if (h.contains(QLatin1String("://"))) h = QUrl(h).host();
            A::store(run, a.p, "var", online(h, quint16(qBound(1, run.integer(a.p, "port", 443), 65535)), qMax(1, int(run.num(a.p, "timeout", 5) * 1000))));
        });

    Adder db(r, "Databases", "database");
    const auto g = [](const std::function<void(Run &, const Action &)> &f) -> Exec { return [f](Run &run, const Action &a) { Com::guard([&] { f(run, a); }); }; };
    db("db.open", "Open a database", {choice("kind", "Which", {{"access", "An Access file"}, {"sqlserver", "SQL Server"}, {"odbc", "An ODBC source"}, {"other", "A connection text"}}), of(PT::File, "file", "File").when("kind=access"), text("server", "Server", "localhost").when("kind=sqlserver"), text("db", "Database").when("kind=sqlserver"), text("dsn", "Source").when("kind=odbc"), lines("conn", "Connection").when("kind=other"), of(PT::VaultRef, "entry", "Password").when("kind=sqlserver|odbc").hint("Empty: as your Windows user"), text("name", "Call it", "db")}, [](J p, LibP) { return QStringLiteral("Open the database %1").arg(D::str(p, "name")); },
        g([](Run &run, const Action &a) {
            Com::ensure(run);
            const QString k = run.raw(a.p, "kind");
            QString c = run.text(a.p, "conn");
            Vault::Entry e;
            const bool pw = !run.raw(a.p, "entry").isEmpty() && Vault::get(run.raw(a.p, "entry"), &e);
            if (k == QLatin1String("access")) c = QStringLiteral("Provider=Microsoft.ACE.OLEDB.12.0;Data Source=%1").arg(A::existing(run, a.p, "file"));
            else if (k == QLatin1String("sqlserver")) c = QStringLiteral("Provider=MSOLEDBSQL;Data Source=%1;Initial Catalog=%2;%3").arg(run.text(a.p, "server"), run.text(a.p, "db"), pw ? QStringLiteral("User ID=%1;Password=%2").arg(e.user, e.secret) : QStringLiteral("Integrated Security=SSPI"));
            else if (k == QLatin1String("odbc")) c = QStringLiteral("DSN=%1;%2").arg(run.text(a.p, "dsn"), pw ? QStringLiteral("UID=%1;PWD=%2").arg(e.user, e.secret) : QString());
            auto d = std::make_shared<Db>();
            d->c = Com::Obj::create("ADODB.Connection");
            d->c.call("Open", {c});
            run.keep(QStringLiteral("db:") + run.text(a.p, "name").trimmed(), d);
        }));
    db("db.query", "Read from a database", {text("name", "Database", "db"), of(PT::Code, "sql", "SQL", QStringLiteral("SELECT * FROM Customers")).hint("{braces} aren't expressions here: use ? and the values below, so that nothing can be slipped in"), of(PT::Expr, "args", "Values for ?").hint("[name, 5]"), A::var("Store it in", "data")}, [](J p, LibP) { return QStringLiteral("%1 = %2").arg(D::str(p, "var"), D::code(p, "sql")); },
        g([](Run &run, const Action &a) {
            const auto d = run.resource<Db>(QStringLiteral("db:") + run.text(a.p, "name").trimmed());
            if (!d) throw RunError{QStringLiteral("the database isn't open")};
            const Com::Obj cmd = Com::Obj::create("ADODB.Command");
            cmd.put("ActiveConnection", Com::Val(d->c));
            cmd.put("CommandText", run.raw(a.p, "sql"));
            QVariantList args = A::value(run, a.p, "args").toList();
            const Com::Obj rs = args.isEmpty() ? cmd.obj("Execute") : cmd.obj("Execute", {Com::Val::none(), Com::Val(QVariant(args))});
            Table t;
            if (rs && rs.num("State") != 0) {
                for (int i = 0; i < int(rs.obj("Fields").num("Count")); ++i) t.cols << rs.obj("Fields").obj("Item", {i}).str("Name");
                if (!rs.get("EOF").toBool()) {
                    const QVariantList cols = rs.call("GetRows").toList();  // by columns
                    for (int c = 0; c < cols.size(); ++c) {
                        const QVariantList v = cols[c].toList();
                        while (t.rows.size() < v.size()) t.rows.append(QVariantList());
                        for (int x = 0; x < v.size(); ++x) t.rows[x].append(v[x]);
                    }
                }
            }
            A::store(run, a.p, "var", t.toVariant());
        }));
    db("db.run", "Change a database", {text("name", "Database", "db"), of(PT::Code, "sql", "SQL", QStringLiteral("UPDATE Customers SET City = ? WHERE Id = ?")), of(PT::Expr, "args", "Values for ?")}, [](J p, LibP) { return D::code(p, "sql"); },
        g([](Run &run, const Action &a) {
            const auto d = run.resource<Db>(QStringLiteral("db:") + run.text(a.p, "name").trimmed());
            if (!d) throw RunError{QStringLiteral("the database isn't open")};
            const Com::Obj cmd = Com::Obj::create("ADODB.Command");
            cmd.put("ActiveConnection", Com::Val(d->c));
            cmd.put("CommandText", run.raw(a.p, "sql"));
            const QVariantList args = A::value(run, a.p, "args").toList();
            if (args.isEmpty()) cmd.call("Execute");
            else cmd.call("Execute", {Com::Val::none(), Com::Val(QVariant(args))});
        }));
}

// ============================================================================================ conditions
void D::autoConditions(Registry &r) {
    const auto add = [&](const char *id, const char *name, const char *cat, const Params &ps, const Summary &sum, const std::function<bool(Run &, J)> &test) {
        Def d;
        d.id = QLatin1String(id);
        d.name = QString::fromUtf8(name);
        d.cat = QString::fromUtf8(cat);
        d.params = ps;
        d.summary = sum;
        d.test = test;
        d.side = QStringLiteral("auto");
        r.add(d);
    };
    add("empty", "Is empty", "Data", {of(PT::Expr, "value", "Value", QStringLiteral("data"))}, [](J p, LibP) { return QStringLiteral("%1 is empty").arg(D::str(p, "value")); },
        [](Run &run, J p) { return ExprLib::functions()[QStringLiteral("isempty")].fn({A::value(run, p, "value")}).toBool(); });
    add("rows", "Number of rows", "Data", {A::tableParam(), choice("op", "Has", {{">", "More than"}, {"<", "Less than"}, {"=", "Exactly"}}), num("n", "Rows", 0)}, [](J p, LibP) { return QStringLiteral("%1 has %2 %3 rows").arg(D::str(p, "table"), D::pick(conditionDefs(), "rows", p, "op").toLower(), D::n(p, "n")); },
        [](Run &run, J p) {
            const double n = double(A::table(run, p, "table").rows.size()), m = run.num(p, "n");
            return A::lit(p, "op", "<") ? n < m : A::lit(p, "op", "=") ? n == m : n > m;
        });
    add("matches", "Text fits a pattern", "Data", {text("text", "Text", "{text}"), text("pattern", "Pattern", "^INV-\\d+$")}, [](J p, LibP) { return QStringLiteral("%1 fits %2").arg(D::str(p, "text"), D::str(p, "pattern")); },
        [](Run &run, J p) {
            const QRegularExpression re(run.raw(p, "pattern"), QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption);
            if (!re.isValid()) throw RunError{QStringLiteral("pattern: ") + re.errorString()};
            return re.match(run.text(p, "text")).hasMatch();
        });
    add("element", "Element is in a window", "Windows", {of(PT::Pick, "pick", "", QJsonValue()), of(PT::Window, "win", "Window"), text("name", "Name"), [] {
             Param t = choice("type", "Kind", {{"", "Any"}});
             for (const QString &x : Uia::types()) t.options.append({x, x});
             return t;
         }(), text("id", "Automation ID")},
        [](J p, LibP) { return QStringLiteral("“%1” is in the window").arg(D::str(p, "name")); },
        [](Run &run, J p) {
            try {
                return Uia::exists(finder(run, p));
            } catch (const RunError &) {
                return false;
            }
        });
    add("page", "Element is on the web page", "Browser", {of(PT::WebEl, "el", "Element", QStringLiteral("text=Sign in"))}, [](J p, LibP) { return QStringLiteral("%1 is on the page").arg(D::str(p, "el")); },
        [](Run &run, J p) {
            auto b = run.resource<Cdp::Browser>(QString());
            if (!b) return false;
            try {
                return b->page().on(run.text(p, "el"), QStringLiteral("box"), {}, 0).isObject();
            } catch (const Cdp::Error &) {
                return false;
            }
        });
    add("fileage", "File is older or newer", "System", {of(PT::File, "path", "File"), choice("op", "Is", {{"newer", "Newer than"}, {"older", "Older than"}}), num("n", "", 1), choice("unit", "", {{"d", "Days"}, {"h", "Hours"}, {"m", "Minutes"}})}, [](J p, LibP) { return QStringLiteral("%1 is %2 %3 %4").arg(D::file(p, "path"), D::pick(conditionDefs(), "fileage", p, "op").toLower(), D::n(p, "n"), D::pick(conditionDefs(), "fileage", p, "unit").toLower()); },
        [](Run &run, J p) {
            const QFileInfo f(A::path(run, p, "path"));
            if (!f.exists()) return false;
            const qint64 s = qint64(run.num(p, "n") * (A::lit(p, "unit", "d") ? 86400 : A::lit(p, "unit", "h") ? 3600 : 60));
            return (f.lastModified().secsTo(QDateTime::currentDateTime()) > s) == A::lit(p, "op", "older");
        });
    add("online", "Internet is there", "System", {text("host", "Reach", "www.microsoft.com")}, [](J p, LibP) { return QStringLiteral("%1 can be reached").arg(D::str(p, "host")); }, [](Run &run, J p) { return online(run.text(p, "host").trimmed(), 443, 3000); });
    add("service", "Service runs", "System", {text("name", "Service", "Spooler")}, [](J p, LibP) { return QStringLiteral("%1 runs").arg(D::str(p, "name")); }, [](Run &run, J p) { return serviceState(run.text(p, "name").trimmed()) == QLatin1String("running"); });
    add("space", "Free space on a drive", "System", {text("drive", "Drive", "C:\\"), choice("op", "Is", {{"<", "Less than"}, {">", "More than"}}), num("gb", "", 20).sfx("GB")}, [](J p, LibP) { return QStringLiteral("%1 has %2 %3 GB free").arg(D::str(p, "drive"), D::pick(conditionDefs(), "space", p, "op").toLower(), D::n(p, "gb")); },
        [](Run &run, J p) {
            const QStorageInfo s(run.text(p, "drive").trimmed());
            return s.isReady() && (double(s.bytesAvailable()) / 1073741824 < run.num(p, "gb")) == A::lit(p, "op", "<");
        });
    add("workday", "It's a working day", "System", {}, [](J, LibP) { return QStringLiteral("it's a working day"); }, [](Run &, J) { return Dates::workday(QDate::currentDate()); });
    add("work", "Work list has something to do", "Keyrondo", {text("list", "Work list", "work")}, [](J p, LibP) { return QStringLiteral("there's work on %1").arg(D::str(p, "list")); }, [](Run &run, J p) { return Queue(dataDir(run), run.text(p, "list")).count(QStringLiteral("new")) > 0; });
    add("installed", "Program is installed", "System", {choice("what", "Program", {{"Excel.Application", "Excel"}, {"Word.Application", "Word"}, {"PowerPoint.Application", "PowerPoint"}, {"Outlook.Application", "Outlook"}, {"ahk2", "AutoHotkey v2"}, {"python", "Python"}, {"edge", "Edge or Chrome"}})}, [](J p, LibP) { return QStringLiteral("%1 is installed").arg(D::pick(conditionDefs(), "installed", p, "what")); },
        [](Run &run, J p) {
            const QString w = run.raw(p, "what");
            if (w == QLatin1String("edge")) return !Cdp::Browser::find({}).isEmpty();
            if (!w.contains(QLatin1Char('.'))) return !Scripts::lang(w).program.isEmpty();
            return Com::installed(w.toLatin1().constData());
        });
}

// =============================================================================================== triggers
void D::autoTriggers(Registry &r) {
    const auto add = [&](const char *id, const char *name, const char *cat, const char *icon, const Params &ps, const Summary &sum, const char *tip = "") {
        Def d;
        d.id = QLatin1String(id);
        d.name = QString::fromUtf8(name);
        d.cat = QString::fromUtf8(cat);
        d.icon = QLatin1String(icon);
        d.params = ps;
        d.summary = sum;
        d.tip = QString::fromUtf8(tip);
        d.side = QStringLiteral("auto");
        r.add(d);
    };
    add("schedule", "Every week or month", "Time", "clock",
        {choice("when", "When", {{"workdays", "On working days"}, {"week", "Every week"}, {"month", "On a day of the month"}, {"last", "On the last day of the month"}, {"lastwork", "On the last working day of the month"}, {"firstwork", "On the first working day of the month"}, {"quarter", "On the first day of a quarter"}}), choice("day", "On", {{"1", "Monday"}, {"2", "Tuesday"}, {"3", "Wednesday"}, {"4", "Thursday"}, {"5", "Friday"}, {"6", "Saturday"}, {"7", "Sunday"}}).when("when=week"), num("n", "Every", 1).sfx("weeks").range(1, 52).when("when=week"), num("dom", "Day", 1).range(1, 31).when("when=month"), text("at", "At", "09:00").hint("Several with commas"), check("late", "Make up for it when the PC was off", true)},
        [](J p, LibP) {
            const QString w = p.value("when").toString(), at = D::str(p, "at");
            if (w == QLatin1String("week")) return QStringLiteral("%1 at %2").arg(D::pick(triggerDefs(), "schedule", p, "day"), at);
            if (w == QLatin1String("month")) return QStringLiteral("day %1 of the month at %2").arg(D::n(p, "dom"), at);
            return QStringLiteral("%1 at %2").arg(D::pick(triggerDefs(), "schedule", p, "when").toLower(), at);
        });
    add("mail", "A mail arrives in Outlook", "Programs and windows", "mail", {text("from", "From contains"), text("subject", "Subject contains"), check("attach", "Only with attachments"), num("every", "Look every", 60).sfx("s").range(15, 86400)}, [](J p, LibP) { return QStringLiteral("mail %1 %2").arg(A::lit(p, "from", "") ? QString() : QStringLiteral("from ") + D::str(p, "from"), A::lit(p, "subject", "") ? QString() : D::txt(p, "subject")).simplified(); }, "Only while Outlook is open. The flow has it as mail.Subject, mail.From, mail.Body, mail.Id");
    add("imap", "A mail arrives on a mail server", "Programs and windows", "mail",
        A::imapServer() + Params{text("folder", "Folder", "Inbox"), text("from", "From contains"), text("subject", "Subject contains"), check("attach", "Only with attachments"), num("every", "Look every", 120).sfx("s").range(30, 86400)},
        [](J p, LibP) { return QStringLiteral("mail on %1 %2 %3").arg(D::str(p, "host"), A::lit(p, "from", "") ? QString() : QStringLiteral("from ") + D::str(p, "from"), A::lit(p, "subject", "") ? QString() : D::txt(p, "subject")).simplified(); },
        "Without Outlook, from any mail server (IMAP); the password comes from the vault. The flow has it as mail.Subject, mail.From, mail.Body, mail.Files, mail.Id");
    add("hook", "A web address is called", "Programs and windows", "web", {text("name", "Name", "my-flow").hint("http://127.0.0.1:48651/run/my-flow?key=… — only from this PC. The exact address is on the flow's page")}, [](J p, LibP) { return QStringLiteral("call of /run/%1").arg(D::str(p, "name")); }, "Other programs and scripts can start the flow. What they send is in query and body");
    add("after", "Another flow has ended", "Keyrondo", "bolt", {of(PT::MacroRef, "macro", "Flow"), choice("how", "When it", {{"done", "Is done"}, {"failed", "Failed"}, {"any", "Ended"}})}, [](J p, LibP l) { return QStringLiteral("after %1 (%2)").arg(D::macro(p, l), D::pick(triggerDefs(), "after", p, "how").toLower()); }, "The flow has its error as “error” and its result as “result”");
}
