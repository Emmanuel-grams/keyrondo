#include "auto/check.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include "auto/cdp.h"
#include "auto/com.h"
#include "auto/exprlib.h"
#include "auto/script.h"
#include "core/defs.h"
#include "core/expr.h"

namespace FlowCheck {
// What stands in braces in a text.
static QStringList inBraces(const QString &t) {
    QStringList l;
    for (int i = 0; i < t.size(); ++i) {
        if (t[i] != QLatin1Char('{')) continue;
        if (i + 1 < t.size() && t[i + 1] == QLatin1Char('{')) {
            ++i;
            continue;
        }
        int j = i + 1;
        QChar q;
        for (; j < t.size(); ++j) {
            if (!q.isNull()) {
                if (t[j] == q) q = QChar();
            } else if (t[j] == QLatin1Char('"') || t[j] == QLatin1Char('\'')) q = t[j];
            else if (t[j] == QLatin1Char('}')) break;
        }
        if (j >= t.size()) break;
        const QString e = t.mid(i + 1, j - i - 1);
        if (!e.trimmed().isEmpty() && Expr::check(e).isEmpty()) l << e;
        i = j;
    }
    return l;
}

// The variables in an expression.
static QStringList names(const QString &e) {
    QString s = e;
    static const QRegularExpression text(QStringLiteral("'[^']*'|\"(?:[^\"\\\\]|\\\\.)*\""));
    s.replace(text, QStringLiteral(" "));
    static const QRegularExpression id(QStringLiteral("(?<![\\w.])([\\p{L}_]\\w*+)(?!\\s*\\()"));
    static const QSet<QString> words{"and", "or", "not", "true", "false", "null", "in", "mod", "pi", "e", "is"};
    QStringList l;
    auto it = id.globalMatch(s);
    while (it.hasNext()) {
        const QString n = it.next().captured(1).toLower();
        if (!words.contains(n) && !l.contains(n)) l << n;
    }
    return l;
}

// Every expression of an action: alone, or inside a text.
static void expressions(const Action &a, const std::function<void(const Param &, const QString &, bool whole)> &f) {
    const Def *d = actionDefs().find(a.type);
    if (!d) return;
    for (const Param &p : d->params) {
        if (!paramVisible(p, a.p)) continue;
        const QJsonValue v = a.p.value(p.id);
        if (p.type == PT::Expr) {
            if (!v.toString().trimmed().isEmpty()) f(p, v.toString(), true);
        } else if (p.type == PT::Text || p.type == PT::Lines || p.type == PT::File || p.type == PT::SaveFile || p.type == PT::Folder || p.type == PT::Window || p.type == PT::WebEl) {
            for (const QString &e : inBraces(v.toString())) f(p, e, false);
        } else if (p.type == PT::Num && v.isString() && !v.toString().trimmed().isEmpty()) {
            bool ok;
            QString e = v.toString().trimmed();
            e.toDouble(&ok);
            if (e.startsWith(QLatin1Char('{')) && e.endsWith(QLatin1Char('}'))) e = e.mid(1, e.size() - 2);
            if (!ok) f(p, e, true);
        } else if (p.type == PT::Cond && v.isObject()) {
            const Condition c = Condition::fromJson(v.toObject());
            if (const Def *cd = conditionDefs().find(c.kind))
                for (const Param &q : cd->params) {
                    const QString s = c.p.value(q.id).toString();
                    if (q.type == PT::Expr && !s.trimmed().isEmpty()) f(q, s, true);
                    else if (q.type == PT::Text || q.type == PT::File)
                        for (const QString &e : inBraces(s)) f(q, e, false);
                }
        }
    }
}

// Some actions name columns in their expressions: those aren't variables.
static bool aboutRows(const Action &a, const Param &p) { return (a.type == QLatin1String("tb.filter") && p.id == QLatin1String("where")) || (a.type == QLatin1String("tb.compute") && p.id == QLatin1String("value")); }

static void sets(const Action &a, QSet<QString> *out) {
    const Def *d = actionDefs().find(a.type);
    if (!d) return;
    for (const Param &p : d->params)
        if (p.type == PT::Var) {
            const QString v = a.p.value(p.id).toString().trimmed().toLower();
            if (!v.isEmpty()) out->insert(v);
        }
    if (a.type == QLatin1String("flow.foreach") || a.type == QLatin1String("flow.repeat")) out->insert(a.p.value("var").toString().toLower());
    if (a.type == QLatin1String("flow.retry")) out->insert(QStringLiteral("attempt"));
    if (a.type == QLatin1String("flow.try")) out->insert(QStringLiteral("error"));
    if (a.type == QLatin1String("win.info")) *out += {"win_title", "win_exe", "win_class", "win_x", "win_y", "win_w", "win_h"};
    if (a.type.startsWith(QLatin1String("screen."))) *out += {"found", "found_x", "found_y"};
    if (a.type == QLatin1String("sc.run") || a.type == QLatin1String("sc.saved")) {  // what a script gives back
        static const QRegularExpression give(QStringLiteral("Give[\\s(]+[\"']([A-Za-z_]\\w*)[\"']|KEYRONDO:([A-Za-z_]\\w*)="));
        auto it = give.globalMatch(a.p.value("src").toString());
        while (it.hasNext()) {
            const auto m = it.next();
            out->insert((m.captured(1).isEmpty() ? m.captured(2) : m.captured(1)).toLower());
        }
    }
}

QVector<Finding> check(const Macro &m, const Library *lib) {
    QVector<Finding> l;
    const auto say = [&](Finding::Level v, const Action *a, const QString &t, const QString &why = {}) { l.append({v, a ? a->uid : 0, t, why}); };
    int at = -1;
    if (const QString e = structureError(m.actions, &at); !e.isEmpty()) say(Finding::Error, at >= 0 ? &m.actions[at] : nullptr, e);
    if (m.actions.isEmpty()) {
        say(Finding::Hint, nullptr, QStringLiteral("There's nothing in it yet"));
        return l;
    }

    QSet<QString> have{"clipboard", "mousex", "mousey", "window", "app", "pass", "frame", "fps", "macro", "args"};
    if (lib)
        for (auto i = lib->globals.begin(); i != lib->globals.end(); ++i) have.insert(i.key().toLower());
    for (const Trigger &t : m.triggers) {
        if (t.kind == QLatin1String("hook")) have += {"query", "body"};
        if (t.kind == QLatin1String("mail")) have.insert(QStringLiteral("mail"));
        if (t.kind == QLatin1String("file")) have.insert(QStringLiteral("file"));
        if (t.kind == QLatin1String("clip")) have.insert(QStringLiteral("text"));
        if (t.kind == QLatin1String("window")) have.insert(QStringLiteral("win_title"));
        if (t.kind == QLatin1String("after")) have += {"flow", "error", "failed_at", "picture", "result"};
    }
    if (lib)  // it's run when another one fails
        for (const Macro &x : lib->macros)
            if (x.onFail == m.id) have += {"flow", "error", "failed_at", "picture", "result"};
    bool calls = false, anyStep = false, tries = !m.onFail.isEmpty(), unknown = false;
    int on = 0, offs = 0, loops = 0, loopDepth = 0;
    QVector<QPair<QString, bool>> blocks;   // type, and whether it skips what fails
    bool opened = false, wrote = false, saved = true;
    const Action *lastWrite = nullptr;
    for (const Action &a : m.actions) {
        const Def *d = actionDefs().find(a.type);
        if (!d) {
            say(Finding::Error, &a, QStringLiteral("“%1” is an unknown action").arg(a.type), QStringLiteral("It may come from a newer version of Keyrondo"));
            continue;
        }
        if (!a.on) {
            ++offs;
            if (d->block != Block::Close) continue;
        }
        ++on;
        if (a.bp) say(Finding::Hint, &a, QStringLiteral("There's a breakpoint on it"), QStringLiteral("It only counts when it's played from here"));
        // what the action fills in by itself
        if (a.type == QLatin1String("ol.files")) have += {"name", "date", "from"};
        if (a.type == QLatin1String("fs.rename")) have += {"base", "name", "n", "ext", "date", "time", "folder"};
        // ---- expressions
        expressions(a, [&](const Param &p, const QString &e, bool whole) {
            if (whole)
                if (const QString bad = Expr::check(e); !bad.isEmpty()) {
                    say(Finding::Error, &a, QStringLiteral("%1: %2").arg(p.label.isEmpty() ? d->name : p.label, bad), e);
                    return;
                }
            if (aboutRows(a, p)) return;
            static const QRegularExpression maybe(QStringLiteral("\\bdefault\\(\\s*([\\p{L}_]\\w*)\\s*,"));
            for (auto it = maybe.globalMatch(e); it.hasNext();) have.insert(it.next().captured(1).toLower());  // may be missing
            for (const QString &n : names(e))
                if (!have.contains(n) && !calls && !unknown) say(Finding::Warning, &a, QStringLiteral("“%1” hasn't been set before this").arg(n), QStringLiteral("If it's meant to be a text, put it in quotes: '%1'").arg(n));
        });
        sets(a, &have);
        if (a.type == QLatin1String("flow.call")) calls = true;
        if (a.type == QLatin1String("flow.goto")) unknown = true;
        if (a.type == QLatin1String("flow.step") || a.type == QLatin1String("flow.group")) anyStep = true;
        // ---- blocks
        if (d->block == Block::Open) {
            blocks.append({a.type, a.p.value("fail").toString() == QLatin1String("skip")});
            if (a.type == QLatin1String("flow.try") || a.type == QLatin1String("flow.retry")) tries = true;
            if (a.type == QLatin1String("flow.foreach") || a.type == QLatin1String("flow.while") || a.type == QLatin1String("flow.repeat")) ++loopDepth, ++loops;
            if (a.type == QLatin1String("flow.foreach") && a.p.value("fail").toString() == QLatin1String("skip")) tries = true;
        } else if (d->block == Block::Close && !blocks.isEmpty()) {
            const QString t = blocks.takeLast().first;
            if (t == QLatin1String("flow.foreach") || t == QLatin1String("flow.while") || t == QLatin1String("flow.repeat")) --loopDepth;
        }
        // ---- things that have to be there
        for (const Param &p : d->params) {
            if (!paramVisible(p, a.p)) continue;
            const QString v = a.p.value(p.id).toString();
            if (p.type == PT::MacroRef && lib) {
                if (v.isEmpty() && a.type != QLatin1String("flow.stop")) say(Finding::Error, &a, QStringLiteral("No macro or flow is chosen"));
                else if (!v.isEmpty() && std::none_of(lib->macros.begin(), lib->macros.end(), [&](const Macro &x) { return x.id == v; })) say(Finding::Error, &a, QStringLiteral("The macro or flow it calls doesn't exist any more"));
            } else if (p.type == PT::ScriptRef && lib) {
                if (std::none_of(lib->scripts.begin(), lib->scripts.end(), [&](const Script &x) { return x.id == v; })) say(Finding::Error, &a, v.isEmpty() ? QStringLiteral("No script is chosen") : QStringLiteral("The script doesn't exist any more"));
            } else if (p.type == PT::VaultRef && (a.type.startsWith(QLatin1String("va.")) || !v.isEmpty())) {
                Vault::Entry e;
                if (v.isEmpty()) say(Finding::Error, &a, QStringLiteral("No password is chosen"), QStringLiteral("Add one under Data › Passwords"));
                else if (!Vault::get(v, &e)) say(Finding::Error, &a, QStringLiteral("The password “%1” isn't on this PC").arg(v), QStringLiteral("Add it under Data › Passwords"));
            } else if (p.type == PT::File && !v.isEmpty() && !v.contains(QLatin1Char('{')) && !v.contains(QLatin1Char('%')) && !v.contains(QLatin1String("://")) && QDir::isAbsolutePath(v) && !v.contains(QLatin1Char('*')) && !QFileInfo::exists(v) && a.type != QLatin1String("file.write") && a.type != QLatin1String("fs.wait")) {
                say(Finding::Warning, &a, QStringLiteral("%1 isn't there").arg(QDir::toNativeSeparators(v)), QStringLiteral("Fine when an earlier step makes it"));
            }
        }
        if (a.type == QLatin1String("sc.run") && Scripts::lang(a.p.value("lang").toString()).program.isEmpty()) say(Finding::Error, &a, QStringLiteral("%1 isn't installed on this PC").arg(Scripts::lang(a.p.value("lang").toString()).name));
        // ---- passwords in the open
        static const QRegularExpression secret(QStringLiteral("(?:^|[_\\W])(?:pass(?:word|wort)?|pwd|secret|token|api_?key)(?:$|[_\\W])"), QRegularExpression::CaseInsensitiveOption);
        if ((a.type == QLatin1String("var.text") || a.type == QLatin1String("var.set")) && secret.match(a.p.value("var").toString()).hasMatch() && !a.p.value("value").toString().trimmed().isEmpty() && inBraces(a.p.value("value").toString()).isEmpty() && a.p.value("value").toString() != QLatin1String("''")) say(Finding::Warning, &a, QStringLiteral("A password stands in the flow"), QStringLiteral("Anyone who opens or gets the flow can read it. Keep it under Data › Passwords and use “Get a password”"));
        for (const char *k : {"password", "conn", "headers"}) {
            const QString v = a.p.value(QLatin1String(k)).toString();
            static const QRegularExpression inText(QStringLiteral("(?:password|pwd|authorization)\\s*[=:]\\s*(?!\\{)\\S+"), QRegularExpression::CaseInsensitiveOption);
            if (!v.isEmpty() && ((QLatin1String(k) == QLatin1String("password") && !v.contains(QLatin1Char('{'))) || (QLatin1String(k) != QLatin1String("password") && inText.match(v).hasMatch()))) say(Finding::Warning, &a, QStringLiteral("A password stands in the flow"), QStringLiteral("Keep it under Data › Passwords, get it into a variable and write {password} here"));
        }
        // ---- habits
        const bool inLoop = loopDepth > 0;
        if (a.type == QLatin1String("ol.send") && a.p.value("how").toString() == QLatin1String("send")) say(inLoop ? Finding::Warning : Finding::Hint, &a, inLoop ? QStringLiteral("Sends a mail for every round, without asking") : QStringLiteral("Sends a mail without asking"), QStringLiteral("Try it with “Show it” first"));
        if (a.type == QLatin1String("file.delete") || (a.type == QLatin1String("fs.many") && a.p.value("do").toString() == QLatin1String("delete"))) say(Finding::Hint, &a, QStringLiteral("Deletes files"), QStringLiteral("Look over once more which ones"));
        if (a.type == QLatin1String("delay") && a.p.value("ms").toDouble() >= 1500) {
            bool beside = false;
            for (const Action &b : m.actions) beside |= b.type.startsWith(QLatin1String("el.")) || b.type.startsWith(QLatin1String("br.")) || b.type.startsWith(QLatin1String("win."));
            if (beside) say(Finding::Hint, &a, QStringLiteral("Waits for a fixed time"), QStringLiteral("“Wait for an element”, a window or a file is quicker and surer"));
        }
        if (a.type == QLatin1String("flow.repeat") && a.p.value("mode").toString() == QLatin1String("forever")) {
            bool way = false;
            for (const Action &b : m.actions) way |= b.type == QLatin1String("flow.break") || b.type == QLatin1String("flow.stop") || b.type == QLatin1String("flow.return") || (b.type == QLatin1String("wq.next") && b.p.value("empty").toString() != QLatin1String("none"));
            if (!way && m.limit <= 0) say(Finding::Warning, &a, QStringLiteral("Nothing ends this loop"), QStringLiteral("Add “Leave the loop”, or a time limit for the flow"));
        }
        if (a.type == QLatin1String("flow.foreach") && a.p.value("fail").toString() != QLatin1String("skip")) {
            const int i = int(&a - m.actions.constData());
            bool big = false;
            for (int k = i + 1, depth = 1; k < m.actions.size() && depth; ++k) {
                const Def *x = actionDefs().find(m.actions[k].type);
                if (x && x->block == Block::Open) ++depth;
                if (x && x->block == Block::Close) --depth;
                const QString &t = m.actions[k].type;
                if (t == QLatin1String("flow.try")) break;
                big |= t.startsWith(QLatin1String("br.")) || t.startsWith(QLatin1String("wd.")) || t.startsWith(QLatin1String("ol.")) || t.startsWith(QLatin1String("pdf.")) || t == QLatin1String("sm.send") || t == QLatin1String("web.request");
            }
            if (big) say(Finding::Hint, &a, QStringLiteral("One item that fails ends the whole loop"), QStringLiteral("“If an item fails: go on with the next” keeps going and collects what failed"));
        }
        if (a.type == QLatin1String("db.query") || a.type == QLatin1String("db.run"))
            if (a.p.value("sql").toString().contains(QLatin1Char('{'))) say(Finding::Warning, &a, QStringLiteral("Braces aren't filled in here"), QStringLiteral("Write ? in the SQL and the values below"));
        if (a.type == QLatin1String("xl.open")) opened = true, saved = a.p.value("end").toString() == QLatin1String("save");
        if (opened && d->cat == QLatin1String("Excel") && (a.type == QLatin1String("xl.write") || a.type == QLatin1String("xl.append") || a.type == QLatin1String("xl.format"))) wrote = true, lastWrite = &a;
        if (a.type == QLatin1String("xl.save") || a.type == QLatin1String("xl.pdf") || (a.type == QLatin1String("xl.chart") && !a.p.value("file").toString().isEmpty()) || (a.type == QLatin1String("xl.close") && a.p.value("save").toBool())) saved = true;
    }
    if (wrote && !saved) say(Finding::Warning, lastWrite, QStringLiteral("The workbook isn't saved"), QStringLiteral("Add “Save a workbook”, or let it be saved when the flow ends"));
    // ---- programs
    const QPair<const char *, const char *> office[] = {{"xl.", "Excel"}, {"wd.", "Word"}, {"pp.", "PowerPoint"}, {"ol.", "Outlook"}};
    for (const auto &o : office)
        for (const Action &a : m.actions)
            if (a.on && a.type.startsWith(QLatin1String(o.first))) {
                if (!Com::installed((QByteArray(o.second) + ".Application").constData())) say(Finding::Error, &a, QStringLiteral("%1 isn't installed on this PC").arg(QLatin1String(o.second)));
                break;
            }
    for (const Action &a : m.actions)
        if (a.on && a.type == QLatin1String("br.open")) {
            if (Cdp::Browser::find(a.p.value("kind").toString()).isEmpty()) say(Finding::Error, &a, QStringLiteral("The browser isn't installed on this PC"));
            break;
        }
    // ---- as a whole
    bool risky = false;
    for (const Action &a : m.actions) risky |= a.on && (a.type.startsWith(QLatin1String("xl.")) || a.type.startsWith(QLatin1String("wd.")) || a.type.startsWith(QLatin1String("br.")) || a.type.startsWith(QLatin1String("ol.")) || a.type.startsWith(QLatin1String("el.")) || a.type.startsWith(QLatin1String("file.")) || a.type == QLatin1String("web.request"));
    if (risky && on > 8 && !tries) say(Finding::Hint, nullptr, QStringLiteral("Nothing happens when it fails"), QStringLiteral("Choose a flow that's run then (Flow › When it fails), or use Try"));
    if (on > 40 && !anyStep) say(Finding::Hint, nullptr, QStringLiteral("It's long and has no steps"), QStringLiteral("“Step” names its parts: the run history then shows where time goes and where it failed"));
    if (on > 120) say(Finding::Hint, nullptr, QStringLiteral("%1 actions in one flow").arg(on), QStringLiteral("Smaller flows that call each other are easier to test and to use again"));
    if (offs > 3) say(Finding::Hint, nullptr, QStringLiteral("%1 actions are off").arg(offs), QStringLiteral("If they aren't needed any more, remove them"));
    for (const Trigger &t : m.triggers)
        if (t.kind == QLatin1String("mail") && !Com::installed("Outlook.Application")) say(Finding::Error, nullptr, QStringLiteral("Its trigger needs Outlook, which isn't installed"));
    std::stable_sort(l.begin(), l.end(), [](const Finding &a, const Finding &b) { return a.level < b.level; });
    return l;
}

QStringList used(const Macro &m, const QString &what) {
    QStringList l;
    const auto put = [&](const QString &s) {
        if (!s.trimmed().isEmpty() && !l.contains(s)) l << s;
    };
    if (what == QLatin1String("variables")) {
        QSet<QString> s;
        for (const Action &a : m.actions) sets(a, &s);
        l = QStringList(s.begin(), s.end());
        l.removeAll(QString());
        l.sort();
        return l;
    }
    for (const Action &a : m.actions) {
        const Def *d = actionDefs().find(a.type);
        if (!d || !a.on) continue;
        if (what == QLatin1String("programs")) {
            static const QHash<QString, QString> p{{"Excel", "Excel"}, {"Word", "Word"}, {"PowerPoint", "PowerPoint"}, {"Outlook", "Outlook"}, {"Browser", "Edge or Chrome"}, {"Databases", "a database"}};
            if (p.contains(d->cat)) put(p.value(d->cat));
            if (a.type == QLatin1String("sc.run")) put(Scripts::lang(a.p.value("lang").toString()).name);
            if (a.type == QLatin1String("run.open") && a.p.value("path").toString().endsWith(QLatin1String(".exe"))) put(QFileInfo(a.p.value("path").toString()).fileName());
        } else if (what == QLatin1String("files")) {
            for (const Param &p : d->params)
                if ((p.type == PT::File || p.type == PT::SaveFile || p.type == PT::Folder) && paramVisible(p, a.p)) put(a.p.value(p.id).toString());
        } else if (what == QLatin1String("sites")) {
            const QString u = a.p.value("url").toString();
            if (u.contains(QLatin1String("://")) && u != QLatin1String("https://")) put(u);
        } else if (what == QLatin1String("passwords")) {
            for (const Param &p : d->params)
                if (p.type == PT::VaultRef) put(a.p.value(p.id).toString());
        }
    }
    return l;
}

QString document(const Macro &m, const Library *lib, const QVector<Past> &runs) {
    const auto h = [](const QString &s) { return s.toHtmlEscaped().replace(QLatin1Char('\n'), QLatin1String("<br>")); };
    QString o = QStringLiteral("<!doctype html><html><head><meta charset=\"utf-8\"><title>%1</title><style>body{font:15px/1.5 'Segoe UI',sans-serif;max-width:900px;margin:40px auto;padding:0 20px;color:#222}h1{margin-bottom:4px}h2{margin-top:34px;border-bottom:2px solid #ff7a3d;padding-bottom:4px}table{border-collapse:collapse;width:100%}td,th{padding:5px 10px;border-bottom:1px solid #e2e2e6;text-align:left;vertical-align:top}.n{color:#999;width:34px}.c{color:#777;font-size:13px}.off{opacity:.45;text-decoration:line-through}.s{font-weight:600;color:#c2541f;padding-top:16px}code{background:#f3f3f6;padding:1px 5px;border-radius:3px}ul{margin:6px 0}</style></head><body>").arg(h(m.name));
    o += QStringLiteral("<h1>%1</h1>").arg(h(m.name));
    o += QStringLiteral("<div class=\"c\">%1%2 actions, written down by Keyrondo on %3</div>").arg(m.folder.isEmpty() ? QString() : h(m.folder) + QStringLiteral(" · ")).arg(m.actions.size()).arg(QDateTime::currentDateTime().toString(QStringLiteral("d MMMM yyyy")));
    if (!m.note.isEmpty()) o += QStringLiteral("<p>%1</p>").arg(h(m.note));
    o += QStringLiteral("<h2>When it runs</h2><ul>");
    if (m.triggers.isEmpty()) o += QStringLiteral("<li>By hand</li>");
    for (const Trigger &t : m.triggers) o += QStringLiteral("<li%1>%2</li>").arg(t.on ? QString() : QStringLiteral(" class=\"off\""), h(triggerDefs().summary(t.kind, t.p, lib)));
    for (const Condition &c : m.constraints) o += QStringLiteral("<li>Only if %1%2</li>").arg(c.negate ? QStringLiteral("not: ") : QString(), h(conditionDefs().summary(c.kind, c.p, lib)));
    if (m.limit > 0) o += QStringLiteral("<li>At most %1 s</li>").arg(m.limit);
    if (!m.onFail.isEmpty()) o += QStringLiteral("<li>When it fails: %1</li>").arg(h(D::macro({{"macro", m.onFail}}, lib)));
    o += QStringLiteral("</ul><h2>What it does</h2><table>");
    const QVector<int> depth = depths(m.actions);
    int n = 0;
    for (int i = 0; i < m.actions.size(); ++i) {
        const Action &a = m.actions[i];
        const Def *d = actionDefs().find(a.type);
        ++n;
        if (a.type == QLatin1String("flow.end")) continue;
        if (a.type == QLatin1String("flow.step")) {
            o += QStringLiteral("<tr><td colspan=\"2\" class=\"s\">%1</td></tr>").arg(h(a.p.value("name").toString()));
            continue;
        }
        const QString sum = actionDefs().summary(a.type, a.p, lib);
        o += QStringLiteral("<tr%1><td class=\"n\">%2</td><td style=\"padding-left:%3px\">%4%5%6</td></tr>").arg(a.on ? QString() : QStringLiteral(" class=\"off\"")).arg(n).arg(10 + depth.value(i) * 24).arg(d && d->block == Block::None ? QStringLiteral("<b>%1</b> <span class=\"c\">%2</span><br>").arg(h(d->name), h(d->cat)) : QString(), h(sum), a.note.isEmpty() ? QString() : QStringLiteral("<br><i>%1</i>").arg(h(a.note)));
    }
    o += QStringLiteral("</table>");
    const auto list = [&](const char *title, const QStringList &l, bool code = true) {
        if (l.isEmpty()) return;
        o += QStringLiteral("<h2>%1</h2><ul>").arg(QLatin1String(title));
        for (const QString &s : l) o += code ? QStringLiteral("<li><code>%1</code></li>").arg(h(s)) : QStringLiteral("<li>%1</li>").arg(h(s));
        o += QStringLiteral("</ul>");
    };
    list("Programs it uses", used(m, QStringLiteral("programs")), false);
    list("Files and folders", used(m, QStringLiteral("files")));
    list("Websites", used(m, QStringLiteral("sites")));
    list("Passwords (only their names)", used(m, QStringLiteral("passwords")));
    list("Variables", used(m, QStringLiteral("variables")));
    const auto found = check(m, lib);
    if (!found.isEmpty()) {
        QStringList l;
        for (const Finding &f : found) l << QStringLiteral("%1: %2").arg(f.level == Finding::Error ? QStringLiteral("Error") : f.level == Finding::Warning ? QStringLiteral("Warning") : QStringLiteral("Hint"), f.text + (f.why.isEmpty() ? QString() : QStringLiteral(". ") + f.why));
        list("What the check says", l, false);
    }
    if (!runs.isEmpty()) {
        o += QStringLiteral("<h2>The last runs</h2><table><tr><th>When</th><th>Result</th><th>Took</th><th></th></tr>");
        for (const Past &p : runs.mid(0, 10)) o += QStringLiteral("<tr><td>%1</td><td>%2</td><td>%3 s</td><td>%4</td></tr>").arg(p.at.toString(QStringLiteral("yyyy-MM-dd HH:mm")), h(p.result), QString::number(p.seconds, 'f', 1), h(p.error));
        o += QStringLiteral("</table>");
    }
    return o + QStringLiteral("</body></html>");
}
}  // namespace FlowCheck
