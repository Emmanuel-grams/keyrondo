// Actions for web pages, in Edge or Chrome.
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

#include "auto/autodefs.h"
#include "auto/cdp.h"
#include "auto/exprlib.h"

using namespace P;

namespace Cdp {
QString script();
}

static std::shared_ptr<Cdp::Browser> browserOf(Run &run) {
    if (auto b = run.resource<Cdp::Browser>(QString())) return b;
    throw RunError{QStringLiteral("no browser is open yet: “Open a browser” comes first")};
}

static Exec guarded(const std::function<void(Run &, const Action &)> &f) {
    return [f](Run &run, const Action &a) {
        try {
            f(run, a);
        } catch (const Cdp::Error &e) {
            throw RunError{e.text};
        }
    };
}

static QString q(const QString &s) {
    const QString j = QString::fromUtf8(QJsonDocument(QJsonArray{s}).toJson(QJsonDocument::Compact));
    return j.mid(1, j.size() - 2);
}

static void waitLoaded(Cdp::Page &p, double seconds) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < qint64(seconds * 1000)) {
        if (p.js(QStringLiteral("document.readyState")).toString() == QLatin1String("complete")) return;
        p.pump(100);
    }
    // what is there by now may be enough
}

static void mouse(Cdp::Page &p, const QJsonObject &at, const QString &button, int clicks) {
    const double x = at["x"].toDouble(), y = at["y"].toDouble();
    p.call(QStringLiteral("Input.dispatchMouseEvent"), {{"type", "mouseMoved"}, {"x", x}, {"y", y}});
    for (int k = 1; k <= clicks; ++k) {
        p.call(QStringLiteral("Input.dispatchMouseEvent"), {{"type", "mousePressed"}, {"x", x}, {"y", y}, {"button", button}, {"buttons", button == QLatin1String("right") ? 2 : 1}, {"clickCount", k}});
        p.call(QStringLiteral("Input.dispatchMouseEvent"), {{"type", "mouseReleased"}, {"x", x}, {"y", y}, {"button", button}, {"clickCount", k}});
    }
}

static void key(Cdp::Page &p, const QString &name) {
    struct K {
        const char *name, *key, *code;
        int vk;
    };
    static const K ks[] = {{"Enter", "Enter", "Enter", 13}, {"Tab", "Tab", "Tab", 9}, {"Esc", "Escape", "Escape", 27}, {"Backspace", "Backspace", "Backspace", 8}, {"Delete", "Delete", "Delete", 46}, {"Up", "ArrowUp", "ArrowUp", 38}, {"Down", "ArrowDown", "ArrowDown", 40}, {"Left", "ArrowLeft", "ArrowLeft", 37}, {"Right", "ArrowRight", "ArrowRight", 39},
                           {"Home", "Home", "Home", 36}, {"End", "End", "End", 35}, {"PageUp", "PageUp", "PageUp", 33}, {"PageDown", "PageDown", "PageDown", 34}, {"Space", " ", "Space", 32}, {"F5", "F5", "F5", 116}};
    QString last = name.section(QLatin1Char('+'), -1).trimmed();
    int mods = 0;
    if (name.contains(QLatin1String("Alt+"), Qt::CaseInsensitive)) mods |= 1;
    if (name.contains(QLatin1String("Ctrl+"), Qt::CaseInsensitive)) mods |= 2;
    if (name.contains(QLatin1String("Shift+"), Qt::CaseInsensitive)) mods |= 8;
    QJsonObject o{{"modifiers", mods}};
    bool known = false;
    for (const K &k : ks)
        if (last.compare(QLatin1String(k.name), Qt::CaseInsensitive) == 0) {
            o["key"] = QLatin1String(k.key), o["code"] = QLatin1String(k.code), o["windowsVirtualKeyCode"] = k.vk;
            if (k.vk == 13) o["text"] = QStringLiteral("\r");
            known = true;
        }
    if (!known) {
        if (last.size() != 1) throw RunError{QStringLiteral("“%1” isn't a key for web pages").arg(name)};
        o["key"] = last.toLower();
        o["windowsVirtualKeyCode"] = last.toUpper()[0].unicode();
        if (!(mods & 3)) o["text"] = last;
    }
    QJsonObject d = o;
    d["type"] = o.contains("text") ? QStringLiteral("keyDown") : QStringLiteral("rawKeyDown");
    p.call(QStringLiteral("Input.dispatchKeyEvent"), d);
    o.remove(QStringLiteral("text"));
    o["type"] = QStringLiteral("keyUp");
    p.call(QStringLiteral("Input.dispatchKeyEvent"), o);
}

void D::browser(Registry &r) {
    Adder add(r, "Browser", "window");
    const Param el = of(PT::WebEl, "el", "Element", QStringLiteral("text=Sign in")).hint("text=what it says, label=the name of a field, or a CSS selector such as #total. “Pick” finds it on the page");
    const Param give = num("timeout", "Give up after", 10).sfx("s");

    add("br.open", "Open a browser", {text("url", "Page", "https://"), choice("kind", "Browser", {{"", "Edge, or Chrome"}, {"edge", "Edge"}, {"chrome", "Chrome"}}), check("hidden", "Without a window"), text("profile", "Profile", "default").hint("Keeps you signed in between runs. It's Keyrondo's own: your everyday browser isn't touched"), choice("end", "When the flow ends", {{"close", "Close it"}, {"leave", "Leave it open"}})},
        [](J p, LibP) { return QStringLiteral("Browser: %1").arg(D::str(p, "url")); },
        guarded([](Run &run, const Action &a) {
            auto b = Cdp::Browser::open(run, run.raw(a.p, "kind"), run.text(a.p, "profile").trimmed(), run.flag(a.p, "hidden"), run.host.command(QStringLiteral("dataDir"), {}, &run).toString());
            b->leave = A::lit(a.p, "end", "leave");
            run.keep(QStringLiteral("browser"), b);
            QString u = run.text(a.p, "url").trimmed();
            if (u.isEmpty() || u == QLatin1String("https://")) return;
            if (QFileInfo::exists(u)) u = QUrl::fromLocalFile(u).toString();
            else if (!u.contains(QLatin1String("://")) && !u.startsWith(QLatin1String("data:")) && !u.startsWith(QLatin1String("about:"))) u = QStringLiteral("https://") + u;
            const QJsonObject res = b->page().call(QStringLiteral("Page.navigate"), {{"url", u}});
            if (const QString e = res["errorText"].toString(); !e.isEmpty()) throw RunError{QStringLiteral("%1 can't be opened: %2").arg(u, e)};
            waitLoaded(b->page(), 30);
        }),
        "Edge or Chrome with a profile of its own. Sign in once by hand; it stays signed in");
    add("br.go", "Go to a page", {choice("how", "Go", {{"url", "To an address"}, {"back", "Back"}, {"forward", "Forward"}, {"reload", "Load it again"}}), text("url", "Address").when("how=url"), num("timeout", "Wait for it at most", 30).sfx("s")}, [](J p, LibP) { return A::lit(p, "how", "url") ? QStringLiteral("Go to %1").arg(D::str(p, "url")) : D::pick(actionDefs(), "br.go", p, "how"); },
        guarded([](Run &run, const Action &a) {
            Cdp::Page &p = browserOf(run)->page();
            const QString how = run.raw(a.p, "how");
            if (how == QLatin1String("url")) {
                QString u = run.text(a.p, "url").trimmed();
                if (QFileInfo::exists(u)) u = QUrl::fromLocalFile(u).toString();
                else if (!u.contains(QLatin1String("://")) && !u.startsWith(QLatin1String("data:")) && !u.startsWith(QLatin1String("about:"))) u = QStringLiteral("https://") + u;
                const QJsonObject res = p.call(QStringLiteral("Page.navigate"), {{"url", u}});
                if (const QString e = res["errorText"].toString(); !e.isEmpty()) throw RunError{QStringLiteral("%1 can't be opened: %2").arg(u, e)};
            } else if (how == QLatin1String("reload")) p.call(QStringLiteral("Page.reload"));
            else p.js(how == QLatin1String("back") ? QStringLiteral("history.back()") : QStringLiteral("history.forward()"));
            p.pump(150);
            waitLoaded(p, run.num(a.p, "timeout", 30));
        }));
    add("br.tab", "Tabs", {choice("do", "Do", {{"new", "Open a new one"}, {"use", "Change to one"}, {"close", "Close this one"}, {"list", "List them"}}), text("url", "Page").when("do=new"), text("which", "Title or address contains").when("do=use").hint("Empty: the newest one"), A::var("Store it in", "tabs").when("do=list")}, [](J p, LibP) { return QStringLiteral("Tab: %1").arg(D::pick(actionDefs(), "br.tab", p, "do").toLower()); },
        guarded([](Run &run, const Action &a) {
            auto b = browserOf(run);
            if (A::lit(a.p, "do", "new")) {
                b->newTab(run.text(a.p, "url").trimmed().isEmpty() ? QStringLiteral("about:blank") : run.text(a.p, "url").trimmed());
                waitLoaded(b->page(), 30);
            } else if (A::lit(a.p, "do", "close")) b->closeTab();
            else if (A::lit(a.p, "do", "use")) {
                const QString w = run.text(a.p, "which").trimmed();
                QElapsedTimer t;
                t.start();
                for (;;) {
                    for (const auto &x : b->tabs()) {
                        const QJsonObject o = x.toObject();
                        if (w.isEmpty() || o["title"].toString().contains(w, Qt::CaseInsensitive) || o["url"].toString().contains(w, Qt::CaseInsensitive)) {
                            b->use(o["id"].toString());
                            waitLoaded(b->page(), 30);
                            return;
                        }
                    }
                    if (t.elapsed() > 8000) throw RunError{QStringLiteral("there's no tab with “%1”").arg(w)};
                    run.sleep(200, false);
                }
            } else {
                Table t;
                t.cols = {QStringLiteral("Title"), QStringLiteral("Address")};
                for (const auto &x : b->tabs()) t.rows.append({x.toObject()["title"].toString(), x.toObject()["url"].toString()});
                A::store(run, a.p, "var", t.toVariant());
            }
        }));
    add("br.click", "Click on a page", {el, choice("how", "How", {{"click", "Click"}, {"double", "Double click"}, {"right", "Right click"}, {"press", "Press it without the mouse"}, {"hover", "Only point at it"}}), check("load", "Then wait until the page has loaded"), give}, [](J p, LibP) { return QStringLiteral("Click %1").arg(D::str(p, "el")); },
        guarded([](Run &run, const Action &a) {
            Cdp::Page &p = browserOf(run)->page();
            const QString e = run.text(a.p, "el"), how = run.raw(a.p, "how");
            const double t = run.num(a.p, "timeout", 10);
            const int loads = p.loads;
            if (how == QLatin1String("press")) p.on(e, QStringLiteral("press"), {}, t);
            else {
                const QJsonObject at = p.on(e, QStringLiteral("point"), {}, t).toObject();
                if (how == QLatin1String("hover")) p.call(QStringLiteral("Input.dispatchMouseEvent"), {{"type", "mouseMoved"}, {"x", at["x"]}, {"y", at["y"]}});
                else mouse(p, at, how == QLatin1String("right") ? QStringLiteral("right") : QStringLiteral("left"), how == QLatin1String("double") ? 2 : 1);
            }
            if (run.flag(a.p, "load")) {
                QElapsedTimer w;
                w.start();
                while (p.loads == loads && w.elapsed() < 4000) p.pump(100);
                waitLoaded(p, 30);
            }
        }),
        "Waits until it's there");
    add("br.fill", "Fill in a field", {el, text("text", "Text"), choice("how", "How", {{"set", "All at once"}, {"type", "Typed, key by key"}}), check("enter", "Then press Enter"), give}, [](J p, LibP) { return QStringLiteral("%1: %2").arg(D::str(p, "el"), D::txt(p, "text")); },
        guarded([](Run &run, const Action &a) {
            Cdp::Page &p = browserOf(run)->page();
            const QString e = run.text(a.p, "el"), s = run.text(a.p, "text");
            const double t = run.num(a.p, "timeout", 10);
            if (A::lit(a.p, "how", "type")) {
                p.on(e, QStringLiteral("focus"), {true}, t);
                p.js(QStringLiteral("(() => { const e = document.activeElement; if (e && e.select) e.select(); })()"));
                key(p, QStringLiteral("Delete"));
                for (const QChar c : s) {
                    p.call(QStringLiteral("Input.insertText"), {{"text", QString(c)}});
                    run.sleep(15, false);
                }
            } else p.on(e, QStringLiteral("set"), {s}, t);
            if (run.flag(a.p, "enter")) {
                p.on(e, QStringLiteral("focus"), {false}, t);
                key(p, QStringLiteral("Enter"));
                p.pump(200);
                waitLoaded(p, 20);
            }
        }));
    add("br.form", "Fill in a whole form", {of(PT::Expr, "data", "With", QStringLiteral("row")).hint("A record, such as a row of a table. Its names are found on the page: the labels of the fields, their names, or selectors"), text("in", "Only inside").hint("A selector. Empty: the whole page"), choice("fail", "If a field isn't there", {{"error", "Stop with an error"}, {"skip", "Leave it out"}}), text("send", "Then click", "").hint("text=Save. Empty: nothing")}, [](J p, LibP) { return QStringLiteral("Fill in the form with %1").arg(D::str(p, "data")); },
        guarded([](Run &run, const Action &a) {
            Cdp::Page &p = browserOf(run)->page();
            QJsonObject rec;
            const QVariantMap m = A::record(run, a.p, "data");
            for (auto i = m.begin(); i != m.end(); ++i) rec[i.key()] = Expr::toStr(i.value());
            const QString in = run.text(a.p, "in").trimmed();
            QJsonObject res;
            QElapsedTimer t;
            t.start();
            do {
                res = p.js(QStringLiteral("(%1).form(%2, %3)").arg(Cdp::script(), in.isEmpty() ? QStringLiteral("null") : q(in), QString::fromUtf8(QJsonDocument(rec).toJson(QJsonDocument::Compact)))).toObject();
                if (res["done"].toArray().size() || t.elapsed() > 8000) break;
                p.pump(200);
            } while (true);
            QStringList miss;
            for (const auto &x : res["missing"].toArray()) miss << x.toString();
            if (!miss.isEmpty() && A::lit(a.p, "fail", "error")) throw RunError{QStringLiteral("not found in the form: %1").arg(miss.join(QStringLiteral(", ")))};
            if (const QString s = run.text(a.p, "send").trimmed(); !s.isEmpty()) {
                mouse(p, p.on(s, QStringLiteral("point"), {}, 10).toObject(), QStringLiteral("left"), 1);
                p.pump(250);
                waitLoaded(p, 30);
            }
        }),
        "One row of a table into a web form: the fields are found by their labels");
    add("br.choose", "Choose or tick", {el, choice("what", "What", {{"choose", "Choose in a drop-down list"}, {"on", "Tick"}, {"off", "Untick"}}), text("text", "Choose").when("what=choose"), give}, [](J p, LibP) { return QStringLiteral("%1: %2").arg(D::str(p, "el"), A::lit(p, "what", "choose") ? D::txt(p, "text") : D::pick(actionDefs(), "br.choose", p, "what").toLower()); },
        guarded([](Run &run, const Action &a) {
            Cdp::Page &p = browserOf(run)->page();
            if (A::lit(a.p, "what", "choose")) p.on(run.text(a.p, "el"), QStringLiteral("choose"), {run.text(a.p, "text")}, run.num(a.p, "timeout", 10));
            else p.on(run.text(a.p, "el"), QStringLiteral("check"), {A::lit(a.p, "what", "on")}, run.num(a.p, "timeout", 10));
        }));
    add("br.key", "Press a key on a page", {text("key", "Key", "Enter").hint("Enter, Tab, Esc, Down, Ctrl+A"), num("n", "Times", 1).range(1, 1000)}, [](J p, LibP) { return QStringLiteral("Press %1").arg(D::str(p, "key")); },
        guarded([](Run &run, const Action &a) {
            Cdp::Page &p = browserOf(run)->page();
            for (int i = qMax(1, run.integer(a.p, "n", 1)); i > 0; --i) {
                key(p, run.text(a.p, "key"));
                run.check();
            }
        }));
    add("br.wait", "Wait for something on a page", {choice("for", "Until", {{"el", "An element is there"}, {"gone", "An element is gone"}, {"text", "The page says"}, {"url", "The address contains"}, {"load", "It has loaded"}}), of(PT::WebEl, "el", "Element").when("for=el|gone"), text("text", "Text").when("for=text|url"), num("timeout", "Give up after", 20).sfx("s"), choice("fail", "If it doesn't happen", {{"error", "Stop with an error"}, {"go", "Carry on"}}), A::var("Store whether it did in", "")},
        [](J p, LibP) { return QStringLiteral("Wait: %1 %2").arg(D::pick(actionDefs(), "br.wait", p, "for").toLower(), A::lit(p, "for", "el") || A::lit(p, "for", "gone") ? D::str(p, "el") : A::lit(p, "for", "load") ? QString() : D::txt(p, "text")); },
        guarded([](Run &run, const Action &a) {
            Cdp::Page &p = browserOf(run)->page();
            const QString k = run.raw(a.p, "for");
            QString e = QStringLiteral("document.readyState === 'complete'");
            if (k == QLatin1String("el")) e = QStringLiteral("(%1).there(%2)").arg(Cdp::script(), q(run.text(a.p, "el")));
            else if (k == QLatin1String("gone")) e = QStringLiteral("!(%1).there(%2)").arg(Cdp::script(), q(run.text(a.p, "el")));
            else if (k == QLatin1String("text")) e = QStringLiteral("(document.body ? document.body.innerText : '').toLowerCase().includes(%1.toLowerCase())").arg(q(run.text(a.p, "text")));
            else if (k == QLatin1String("url")) e = QStringLiteral("location.href.toLowerCase().includes(%1.toLowerCase())").arg(q(run.text(a.p, "text")));
            QElapsedTimer t;
            t.start();
            bool ok = false;
            while (!(ok = p.js(e).toBool()) && t.elapsed() < qint64(run.num(a.p, "timeout", 20) * 1000)) p.pump(150);
            A::store(run, a.p, "var", ok);
            if (!ok && A::lit(a.p, "fail", "error")) throw RunError{QStringLiteral("gave up waiting for the page")};
        }));
    add("br.read", "Read from a page", {choice("what", "Read", {{"text", "What an element says"}, {"all", "What all such elements say, as a list"}, {"attr", "Something about an element"}, {"page", "All the text of the page"}, {"title", "The page's title"}, {"url", "The page's address"}, {"html", "The page's HTML"}, {"count", "How many such elements there are"}}), of(PT::WebEl, "el", "Element").when("what=text|all|attr|count"), text("attr", "What", "href").when("what=attr").hint("href, src, value, title…"), num("timeout", "Give up after", 10).sfx("s").when("what=text|attr"), A::var("Store it in", "text")},
        [](J p, LibP) { return QStringLiteral("%1 = %2").arg(D::str(p, "var"), A::lit(p, "what", "page") || A::lit(p, "what", "title") || A::lit(p, "what", "url") || A::lit(p, "what", "html") ? D::pick(actionDefs(), "br.read", p, "what").toLower() : D::str(p, "el")); },
        guarded([](Run &run, const Action &a) {
            Cdp::Page &p = browserOf(run)->page();
            const QString k = run.raw(a.p, "what"), e = run.text(a.p, "el");
            QVariant v;
            if (k == QLatin1String("text")) v = p.on(e, QStringLiteral("value"), {QStringLiteral("text")}, run.num(a.p, "timeout", 10)).toObject()["v"].toVariant();
            else if (k == QLatin1String("attr")) v = p.on(e, QStringLiteral("value"), {run.text(a.p, "attr")}, run.num(a.p, "timeout", 10)).toObject()["v"].toVariant();
            else if (k == QLatin1String("all")) v = p.js(QStringLiteral("(() => { const r = (%1).act(%2, 'values', ['text']); return r.v || []; })()").arg(Cdp::script(), q(e))).toVariant();
            else if (k == QLatin1String("count")) v = p.js(QStringLiteral("(%1).count(%2)").arg(Cdp::script(), q(e))).toVariant();
            else v = p.js(k == QLatin1String("page") ? QStringLiteral("document.body ? document.body.innerText : ''") : k == QLatin1String("title") ? QStringLiteral("document.title") : k == QLatin1String("url") ? QStringLiteral("location.href") : QStringLiteral("document.documentElement.outerHTML")).toVariant();
            A::store(run, a.p, "var", v);
        }));
    add("br.table", "Read a table from a page", {of(PT::WebEl, "el", "Table", QStringLiteral("table")).hint("Its selector, or a text in it: text=Price. Or its number on the page: 1"), check("header", "The first row has the names of the columns", true), text("next", "Then click, for more rows").hint("text=Next. Empty: only this page"), num("pages", "At most", 20).sfx("pages").when("next!="), A::var("Store it in", "data")}, [](J p, LibP) { return QStringLiteral("%1 = table %2").arg(D::str(p, "var"), D::str(p, "el")); },
        guarded([](Run &run, const Action &a) {
            Cdp::Page &p = browserOf(run)->page();
            const QString e = run.text(a.p, "el").trimmed(), next = run.text(a.p, "next").trimmed();
            bool isN;
            const int n = e.toInt(&isN);
            Table all;
            const int most = next.isEmpty() ? 1 : qMax(1, run.integer(a.p, "pages", 20));
            QString before;
            for (int page = 0; page < most; ++page) {
                QJsonArray rows;
                if (isN) {
                    const QJsonArray ts = p.js(QStringLiteral("(%1).tables()").arg(Cdp::script())).toArray();
                    if (n < 1 || n > ts.size()) throw RunError{QStringLiteral("there's no table %1 on the page (it has %2)").arg(n).arg(ts.size())};
                    rows = ts[n - 1].toArray();
                } else rows = p.on(e, QStringLiteral("table"), {}, 10).toObject()["v"].toArray();
                const QString now = QString::fromUtf8(QJsonDocument(rows).toJson(QJsonDocument::Compact));
                if (now == before) break;  // the same page again: that was the last one
                before = now;
                QVariantList l;
                for (const auto &x : rows)
                    if (!x.toArray().isEmpty()) l.append(QVariant(x.toArray().toVariantList()));
                const Table t = Table::from(QVariant(l), run.flag(a.p, "header"));
                if (all.cols.isEmpty()) all = t;
                else
                    for (const auto &x : t.rows) all.addRow(QVariant(x));
                if (page + 1 >= most) break;
                if (!p.js(QStringLiteral("(() => { const K = (%1), e = K.one(%2); return !!e && !e.disabled && e.getAttribute('aria-disabled') !== 'true' && !/disabled/.test(e.className); })()").arg(Cdp::script(), q(next))).toBool()) break;
                const int loads = p.loads;
                mouse(p, p.on(next, QStringLiteral("point"), {}, 5).toObject(), QStringLiteral("left"), 1);
                p.pump(600);
                if (p.loads != loads) waitLoaded(p, 20);
            }
            A::store(run, a.p, "var", all.toVariant());
        }),
        "Also over several pages");
    add("br.list", "Collect a list from a page", {of(PT::WebEl, "el", "Each item is", QStringLiteral(".product")).hint("A selector that fits every one"), lines("cols", "Columns", "Title: h2\nPrice: .price\nLink: a@href").hint("One per line: Name: selector inside the item. @href takes the address. A dot alone is the item itself"), A::var("Store it in", "data")}, [](J p, LibP) { return QStringLiteral("%1 = every %2").arg(D::str(p, "var"), D::str(p, "el")); },
        guarded([](Run &run, const Action &a) {
            Cdp::Page &p = browserOf(run)->page();
            Table t;
            QJsonArray sels;
            for (const QString &l : run.text(a.p, "cols").split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
                const int i = int(l.indexOf(QLatin1Char(':')));
                if (i <= 0) continue;
                t.cols << l.left(i).trimmed();
                sels.append(l.mid(i + 1).trimmed());
            }
            if (t.cols.isEmpty()) throw RunError{QStringLiteral("no columns were given")};
            QJsonArray args;
            args.append(sels);  // a list in the list
            for (const auto &x : p.on(run.text(a.p, "el"), QStringLiteral("list"), args, 10).toObject()["v"].toArray()) t.rows.append(x.toArray().toVariantList());
            A::store(run, a.p, "var", t.toVariant());
        }),
        "Products, search results, headlines: one row for each");
    add("br.js", "Run JavaScript", {of(PT::Code, "code", "Code", QStringLiteral("return document.title;")).hint("return gives a value back"), A::var("Store its result in", "result")}, [](J p, LibP) { return D::code(p, "code"); },
        guarded([](Run &run, const Action &a) { A::store(run, a.p, "var", ExprLib::fromJson(browserOf(run)->page().js(QStringLiteral("(async () => { %1\n })()").arg(run.raw(a.p, "code"))))); }));
    add("br.shot", "Save a page as a picture or PDF", {of(PT::SaveFile, "file", "File", QStringLiteral("page.pdf")).hint(".pdf or .png"), of(PT::WebEl, "el", "Only this element").hint("For a picture. Empty: the page"), check("full", "All of it, not only what's seen", true)}, [](J p, LibP) { return QStringLiteral("Page → %1").arg(D::file(p, "file")); },
        guarded([](Run &run, const Action &a) {
            Cdp::Page &p = browserOf(run)->page();
            const QString f = A::path(run, a.p, "file"), e = run.text(a.p, "el").trimmed();
            A::makeFolderFor(f);
            QByteArray b;
            if (QFileInfo(f).suffix().toLower() == QLatin1String("pdf")) b = QByteArray::fromBase64(p.call(QStringLiteral("Page.printToPDF"), {{"printBackground", true}, {"preferCSSPageSize", true}}, 60000)["data"].toString().toLatin1());
            else {
                QJsonObject o{{"format", QFileInfo(f).suffix().toLower() == QLatin1String("jpg") ? "jpeg" : "png"}};
                if (!e.isEmpty()) {
                    const QJsonObject box = p.on(e, QStringLiteral("box"), {}, 10).toObject();
                    o["clip"] = QJsonObject{{"x", box["l"]}, {"y", box["t"]}, {"width", box["w"]}, {"height", box["h"]}, {"scale", 1}};
                    o["captureBeyondViewport"] = true;
                } else if (run.flag(a.p, "full")) {
                    const QJsonObject m = p.call(QStringLiteral("Page.getLayoutMetrics"))["cssContentSize"].toObject();
                    o["clip"] = QJsonObject{{"x", 0}, {"y", 0}, {"width", m["width"]}, {"height", qMin(16000.0, m["height"].toDouble())}, {"scale", 1}};
                    o["captureBeyondViewport"] = true;
                }
                b = QByteArray::fromBase64(p.call(QStringLiteral("Page.captureScreenshot"), o, 60000)["data"].toString().toLatin1());
            }
            QFile x(f);
            if (b.isEmpty() || !x.open(QIODevice::WriteOnly) || x.write(b) != b.size()) throw RunError{QStringLiteral("%1 can't be written").arg(f)};
        }));
    add("br.download", "Download by a click", {el, of(PT::Folder, "dir", "Into", QStringLiteral("{downloads()}")), num("timeout", "Give up after", 120).sfx("s"), A::var("Store its path in", "file")}, [](J p, LibP) { return QStringLiteral("Download: %1").arg(D::str(p, "el")); },
        guarded([](Run &run, const Action &a) {
            Cdp::Page &p = browserOf(run)->page();
            const QString dir = A::path(run, a.p, "dir");
            QDir().mkpath(dir);
            p.call(QStringLiteral("Browser.setDownloadBehavior"), {{"behavior", "allow"}, {"downloadPath", QDir::toNativeSeparators(dir)}, {"eventsEnabled", true}});
            const auto files = [&] {
                QHash<QString, QDateTime> h;
                for (const QFileInfo &f : QDir(dir).entryInfoList(QDir::Files)) h.insert(f.fileName(), f.lastModified());
                return h;
            };
            const auto was = files();
            mouse(p, p.on(run.text(a.p, "el"), QStringLiteral("point"), {}, 10).toObject(), QStringLiteral("left"), 1);
            QElapsedTimer t;
            t.start();
            for (;;) {
                p.pump(250);
                bool going = false;
                QString done;
                const auto now = files();
                for (auto i = now.begin(); i != now.end(); ++i) {
                    if (i.key().endsWith(QLatin1String(".crdownload")) || i.key().endsWith(QLatin1String(".tmp"))) going = true;
                    else if (!was.contains(i.key()) || was[i.key()] != i.value()) done = i.key();
                }
                if (!done.isEmpty() && !going) {
                    A::store(run, a.p, "var", QDir::toNativeSeparators(QDir(dir).filePath(done)));
                    return;
                }
                if (t.elapsed() > qint64(run.num(a.p, "timeout", 120) * 1000)) throw RunError{QStringLiteral("nothing was downloaded")};
            }
        }));
    add("br.upload", "Choose a file on a page", {of(PT::WebEl, "el", "Field", QStringLiteral("input[type=file]")), of(PT::File, "file", "File").hint("Several: one per line")}, [](J p, LibP) { return QStringLiteral("Upload %1").arg(D::file(p, "file")); },
        guarded([](Run &run, const Action &a) {
            Cdp::Page &p = browserOf(run)->page();
            QJsonArray files;
            for (const QString &f : run.text(a.p, "file").split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
                if (!QFileInfo::exists(f.trimmed())) throw RunError{QStringLiteral("there's no file %1").arg(f.trimmed())};
                files.append(QDir::toNativeSeparators(QFileInfo(f.trimmed()).absoluteFilePath()));
            }
            p.on(run.text(a.p, "el"), QStringLiteral("scroll"), {}, 10);
            const QJsonObject o = p.call(QStringLiteral("Runtime.evaluate"), {{"expression", QStringLiteral("(%1).one(%2)").arg(Cdp::script(), q(run.text(a.p, "el")))}});
            p.call(QStringLiteral("DOM.setFileInputFiles"), {{"files", files}, {"objectId", o["result"].toObject()["objectId"]}});
        }));
    add("br.scroll", "Scroll a page", {choice("to", "To", {{"end", "The end"}, {"top", "The top"}, {"down", "One screen down"}, {"el", "An element"}, {"all", "The end, until nothing more comes"}}), of(PT::WebEl, "el", "Element").when("to=el")}, [](J p, LibP) { return QStringLiteral("Scroll to %1").arg(D::pick(actionDefs(), "br.scroll", p, "to").toLower()); },
        guarded([](Run &run, const Action &a) {
            Cdp::Page &p = browserOf(run)->page();
            const QString k = run.raw(a.p, "to");
            if (k == QLatin1String("el")) p.on(run.text(a.p, "el"), QStringLiteral("scroll"), {}, 10);
            else if (k == QLatin1String("top")) p.js(QStringLiteral("scrollTo(0, 0)"));
            else if (k == QLatin1String("down")) p.js(QStringLiteral("scrollBy(0, innerHeight * 0.9)"));
            else {
                double was = -1;
                for (int i = 0; i < (k == QLatin1String("all") ? 200 : 1); ++i) {
                    const double h = p.js(QStringLiteral("(() => { scrollTo(0, document.documentElement.scrollHeight); return document.documentElement.scrollHeight; })()")).toDouble();
                    if (h == was) break;
                    was = h;
                    p.pump(k == QLatin1String("all") ? 900 : 100);
                }
            }
        }));
    add("br.pick", "Pick an element", {A::var("Store it in", "found")}, [](J, LibP) { return QStringLiteral("Pick an element"); },
        guarded([](Run &run, const Action &a) {
            const QJsonObject o = browserOf(run)->page().js(QStringLiteral("(%1).pick()").arg(Cdp::script()), 600000).toObject();
            A::store(run, a.p, "var", o["sel"].toString());
        }));
    add("br.close", "Close the browser", {}, [](J, LibP) { return QStringLiteral("Close the browser"); },
        guarded([](Run &run, const Action &) {
            auto b = browserOf(run);
            b->leave = false;
            b->force = true;
            b->close();
            run.drop(b);
        }));
}
