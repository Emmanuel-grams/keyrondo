// Actions: timing, flow, variables and Keyrondo itself.
#include <QDate>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTime>

#include "core/defs.h"
#include "engine/run.h"
#include "engine/winutil.h"

using namespace P;
using J = const QJsonObject &;
using LibP = const Library *;

static QString condText(J p, LibP lib, const char *key = "cond") {
    const QJsonObject o = p.value(QLatin1String(key)).toObject();
    if (o.value("kind").toString().isEmpty()) return QStringLiteral("…");
    return (o.value("not").toBool() ? QStringLiteral("not: ") : QString()) + conditionDefs().summary(o.value("kind").toString(), o.value("p").toObject(), lib);
}

static bool lit(J p, const char *k, const char *v) { return p.value(QLatin1String(k)).toString() == QLatin1String(v); }

void D::flow(Registry &r) {
    using Exec = std::function<void(Run &, const Action &)>;
    auto make = [&](const char *id, const char *name, const char *cat, const char *icon, const Params &ps, const Summary &sum, const Exec &run, const char *tip) {
        Def d;
        d.id = QLatin1String(id);
        d.name = QString::fromUtf8(name);
        d.cat = QString::fromUtf8(cat);
        d.icon = QLatin1String(icon);
        d.tip = QString::fromUtf8(tip);
        d.params = ps;
        d.summary = sum;
        d.run = run;
        return d;
    };
    auto add = [&](const char *id, const char *name, const char *cat, const char *icon, const Params &ps, const Summary &sum, const Exec &run, const char *tip = "") {
        r.add(make(id, name, cat, icon, ps, sum, run, tip));
    };
    auto block = [&](const char *id, const char *name, const char *icon, Block b, const char *group, const Params &ps, const Summary &sum, const char *tip = "") {
        Def d = make(id, name, "Flow", icon, ps, sum, nullptr, tip);
        d.block = b;
        d.group = QLatin1String(group);
        r.add(d);
    };

    // ---- timing
    {
        Def d = make("delay", "Delay", "Timing", "clock",
            {num("ms", "Wait", 50).timed().range(0, 1e9),
             num("max", "up to", 0).timed().range(0, 1e9).hint("More than the first number: a random time between the two, new each time")},
            [](J p, LibP) {
                const QString a = D::n(p, "ms"), b = D::n(p, "max");
                if (b.isEmpty() || b == QLatin1String("0") || b == a) return D::isNum(p, "ms") ? D::ms(D::n(p, "ms").toDouble()) : a + QStringLiteral(" ms");
                return QStringLiteral("%1 – %2 ms").arg(a, b);
            },
            [](Run &run, const Action &a) {
                const double lo = run.num(a.p, "ms"), hi = run.num(a.p, "max");
                run.sleep(hi > lo ? lo + QRandomGenerator::global()->generateDouble() * (hi - lo) : lo);
            },
            "Waits. Stays exact however long the macro runs");
        d.duration = [](J p) {
            const double a = p.value("ms").toDouble(), b = p.value("max").toDouble();
            return b > a ? (a + b) / 2 : a;
        };
        r.add(d);
    }
    {
        Def d = make("wait.frame", "Wait for a frame", "Timing", "clock", {num("n", "Frame", 16).range(1, 1e9)},
            [](J p, LibP) { return QStringLiteral("Until frame %1").arg(D::n(p, "n")); },
            [](Run &run, const Action &a) { run.untilFrame(run.num(a.p, "n", 1)); },
            "Waits until this frame of the macro, counted from 1 at its start (and again in every repeat). The frame rate is set under Playback");
        r.add(d);
    }
    add("wait.until", "Wait until", "Timing", "wait",
        {of(PT::Cond, "cond", "Until", QJsonObject()), num("timeout", "Give up after", 10).sfx("s").hint("0: wait for as long as it takes"),
         num("every", "Look every", 100).sfx("ms").range(1, 600000),
         choice("fail", "If it doesn't happen", {{"error", "Stop with an error"}, {"continue", "Carry on"}, {"stop", "Stop quietly"}}),
         of(PT::Var, "var", "Store whether it did in")},
        [](J p, LibP l) { return QStringLiteral("Wait until ") + condText(p, l); },
        [](Run &run, const Action &a) {
            const Condition c = Condition::fromJson(a.p.value("cond").toObject());
            const double t = run.num(a.p, "timeout", 10);
            const bool ok = run.waitUntil(t > 0 ? t * 1000 : -1, run.integer(a.p, "every", 100), [&] { return run.test(c); });
            run.setVar(run.raw(a.p, "var"), ok);
            if (ok) return;
            if (lit(a.p, "fail", "stop")) throw StopRun{};
            if (!lit(a.p, "fail", "continue")) throw RunError{QStringLiteral("gave up waiting")};
        },
        "Waits for a window, a colour, a picture, text, a file, a key…");
    add("wait.key", "Wait for a key", "Timing", "keyboard",
        {of(PT::Key, "key", "Key"), choice("event", "Until it is", {{"down", "Pressed"}, {"up", "Let go"}}),
         num("timeout", "Give up after", 0).sfx("s").hint("0: wait for as long as it takes")},
        [](J p, LibP) { return QStringLiteral("Wait until %1 is %2").arg(D::str(p, "key"), lit(p, "event", "up") ? QStringLiteral("let go") : QStringLiteral("pressed")); },
        [](Run &run, const Action &a) {
            const Keys::Code c = Keys::fromName(run.raw(a.p, "key"));
            if (!c) throw RunError{QStringLiteral("no key was chosen")};
            const bool want = !lit(a.p, "event", "up");
            const double t = run.num(a.p, "timeout");
            if (!run.waitUntil(t > 0 ? t * 1000 : -1, 5, [&] { return run.host.keyDown(c) == want; }))
                throw RunError{QStringLiteral("gave up waiting for %1").arg(Keys::name(c))};
        });

    // ---- flow
    const Param cond = of(PT::Cond, "cond", "Condition", QJsonObject());
    block("flow.if", "If", "branch", Block::Open, "if", {cond}, [](J p, LibP l) { return QStringLiteral("If ") + condText(p, l); }, "Runs what's inside only if a condition is met");
    block("flow.elseif", "Else if", "branch", Block::Mid, "if", {cond}, [](J p, LibP l) { return QStringLiteral("Else if ") + condText(p, l); });
    block("flow.else", "Else", "branch", Block::Mid, "if", {}, [](J, LibP) { return QStringLiteral("Else"); });
    block("flow.repeat", "Repeat", "loop", Block::Open, "repeat",
          {choice("mode", "Repeat", {{"n", "A number of times"}, {"forever", "Until stopped"}}), num("n", "Times", 5).when("mode=n").range(0, 1e12), of(PT::Var, "var", "Count in variable")},
          [](J p, LibP) { return lit(p, "mode", "forever") ? QStringLiteral("Repeat until stopped") : QStringLiteral("Repeat %1 times").arg(D::n(p, "n")); });
    block("flow.while", "While", "loop", Block::Open, "while", {cond}, [](J p, LibP l) { return QStringLiteral("While ") + condText(p, l); }, "Repeats for as long as a condition is met");
    block("flow.foreach", "For each", "list", Block::Open, "foreach",
          {of(PT::Var, "var", "Variable", QStringLiteral("item")),
           of(PT::Expr, "list", "List", QStringLiteral("range(1, 5)")).hint("A list, a table (row by row: item.Name), or text (one item per line): lines(read('C:\\names.txt'))"),
           of(PT::Var, "count", "Count in variable"),
           choice("fail", "If something fails", {{"error", "Stop with an error"}, {"skip", "Go on with the next one"}}).hint("What failed is in the log, and can be stored in a variable"),
           of(PT::Var, "failed", "Store what failed in").when("fail=skip")},
          [](J p, LibP) { return QStringLiteral("For each %1 in %2").arg(D::str(p, "var"), D::str(p, "list")); });
    block("flow.random", "Do one at random", "shuffle", Block::Open, "random", {}, [](J, LibP) { return QStringLiteral("Do one of these at random"); }, "Each action or block directly inside is one choice");
    block("flow.try", "Try", "shield", Block::Open, "try", {}, [](J, LibP) { return QStringLiteral("Try"); }, "If something inside fails, carries on at “If it fails”");
    block("flow.catch", "If it fails", "shield", Block::Mid, "try", {}, [](J, LibP) { return QStringLiteral("If it fails"); }, "The variable “error” says what went wrong");
    block("flow.retry", "Try again if it fails", "loop", Block::Open, "retry",
          {num("n", "At most", 3).sfx("times").range(1, 1000), num("wait", "Wait between", 2).sfx("s").range(0, 86400), check("longer", "Twice as long each time")},
          [](J p, LibP) { return QStringLiteral("Try up to %1 times").arg(D::n(p, "n")); }, "For what doesn't always work at once: a web page, a file that's still open somewhere. The variable “attempt” counts");
    block("flow.group", "Group", "folder", Block::Open, "group", {text("name", "Name", "Group")}, [](J p, LibP) { return D::str(p, "name", "Group"); }, "Keeps actions together; turn the whole group off at once");
    block("flow.end", "End", "end", Block::Close, "", {}, [](J, LibP) { return QStringLiteral("End"); });
    const Param optCond = of(PT::Cond, "cond", "Only if", QJsonObject());
    add("flow.break", "Leave the loop", "Flow", "exit", {optCond},
        [](J p, LibP l) { return p.value("cond").toObject().isEmpty() ? QStringLiteral("Leave the loop") : QStringLiteral("Leave the loop if ") + condText(p, l); }, nullptr);
    add("flow.continue", "Next round of the loop", "Flow", "next", {optCond},
        [](J p, LibP l) { return p.value("cond").toObject().isEmpty() ? QStringLiteral("Next round") : QStringLiteral("Next round if ") + condText(p, l); }, nullptr);
    add("flow.label", "Label", "Flow", "tag", {text("name", "Name", "start")}, [](J p, LibP) { return QStringLiteral("Label %1").arg(D::str(p, "name")); }, [](Run &, const Action &) {});
    add("flow.goto", "Go to label", "Flow", "goto", {text("name", "Label", "start")}, [](J p, LibP) { return QStringLiteral("Go to %1").arg(D::str(p, "name")); }, nullptr);
    add("flow.section", "Section", "Flow", "section",
        {choice("role", "Part of the macro", {{"press", "When pressed"}, {"hold", "While held (repeats)"}, {"release", "When let go"}, {"step", "Next step"}})},
        [](J p, LibP) {
            return lit(p, "role", "hold") ? QStringLiteral("While held") : lit(p, "role", "release") ? QStringLiteral("When let go")
                 : lit(p, "role", "step") ? QStringLiteral("Next step") : QStringLiteral("When pressed");
        },
        [](Run &, const Action &) {}, "Splits the macro for the playback modes “Press / hold / release” and “Next step per press”");
    add("flow.step", "Step", "Flow", "section", {text("name", "Name", "Read the data")}, [](J p, LibP) { return D::str(p, "name"); },
        [](Run &run, const Action &a) { run.stage(run.text(a.p, "name")); }, "Names a part of a flow. The history shows how long each one took, and where a run failed");
    add("flow.comment", "Comment", "Flow", "comment", {lines("text", "Text")}, [](J p, LibP) { return D::str(p, "text").simplified(); }, [](Run &, const Action &) {});
    add("flow.call", "Run a macro", "Flow", "bolt",
        {of(PT::MacroRef, "macro", "Macro or flow"), check("wait", "Wait until it's done", true),
         of(PT::Expr, "arg", "Give it").hint("A value or list; the macro gets it as args[0], args[1]…").when("wait=true"),
         of(PT::Var, "var", "Store its result in").when("wait=true")},
        [](J p, LibP l) { return QStringLiteral("Run %1").arg(D::macro(p, l)); },
        [](Run &run, const Action &a) {
            const auto pr = run.host.program(run.raw(a.p, "macro"));
            if (!pr) throw RunError{QStringLiteral("the macro to run doesn't exist")};
            if (!run.flag(a.p, "wait")) {
                run.host.command(QStringLiteral("start"), {{"macro", pr->macroId}}, &run);
                return;
            }
            QVariantList args;
            if (!run.raw(a.p, "arg").trimmed().isEmpty()) {
                const QVariant v = Expr::eval(run.raw(a.p, "arg"), run);
                args = v.typeId() == QMetaType::QVariantList ? v.toList() : QVariantList{v};
            }
            QVariant res;
            run.runProgram(pr, 0, -1, args, &res);
            if (!run.raw(a.p, "var").isEmpty()) run.setVar(run.raw(a.p, "var"), res);
        });
    add("flow.return", "Return", "Flow", "exit", {of(PT::Expr, "value", "Result")}, [](J p, LibP) { return QStringLiteral("Return %1").arg(D::str(p, "value", "")); }, nullptr,
        "Ends this macro and hands a value to the macro that ran it");
    add("flow.stop", "Stop", "Flow", "stop",
        {choice("what", "Stop", {{"this", "This macro"}, {"one", "Another macro"}, {"others", "All other macros"}, {"all", "All macros"}}), of(PT::MacroRef, "macro", "Macro").when("what=one")},
        [](J p, LibP l) {
            return lit(p, "what", "one") ? QStringLiteral("Stop %1").arg(D::macro(p, l)) : lit(p, "what", "others") ? QStringLiteral("Stop all other macros")
                 : lit(p, "what", "all") ? QStringLiteral("Stop all macros") : QStringLiteral("Stop this macro");
        },
        [](Run &run, const Action &a) {
            if (lit(a.p, "what", "this")) throw StopRun{};
            const auto pr = run.host.program(run.raw(a.p, "macro"));
            run.host.command(QStringLiteral("stop"), {{"what", run.raw(a.p, "what")}, {"macro", pr ? pr->macroId : QString()}}, &run);
            if (lit(a.p, "what", "all")) throw StopRun{};
        });

    // ---- variables
    const Param scope = choice("scope", "Keep it", {{"run", "For this run"}, {"global", "For all macros, also after a restart"}});
    add("var.set", "Set variable", "Variables", "variable",
        {of(PT::Var, "var", "Variable", QStringLiteral("x")), of(PT::Expr, "value", "Value", QStringLiteral("1")).hint("An expression: 5, x + 1, 'text', now('HH:mm'), [1, 2, 3]"), scope},
        [](J p, LibP) { return QStringLiteral("%1 = %2").arg(D::str(p, "var"), D::str(p, "value")); },
        [](Run &run, const Action &a) { run.setVar(run.raw(a.p, "var"), Expr::eval(run.raw(a.p, "value"), run), lit(a.p, "scope", "global")); });
    add("var.text", "Set text variable", "Variables", "variable",
        {of(PT::Var, "var", "Variable", QStringLiteral("text")), lines("value", "Text").hint("Put expressions in {braces}"), scope},
        [](J p, LibP) { return QStringLiteral("%1 = %2").arg(D::str(p, "var"), D::txt(p, "value")); },
        [](Run &run, const Action &a) { run.setVar(run.raw(a.p, "var"), run.text(a.p, "value"), lit(a.p, "scope", "global")); });
    add("var.add", "Add to variable", "Variables", "variable", {of(PT::Var, "var", "Variable", QStringLiteral("x")), num("by", "Add", 1), scope},
        [](J p, LibP) { return QStringLiteral("%1 + %2").arg(D::str(p, "var"), D::n(p, "by")); },
        [](Run &run, const Action &a) {
            double v = 0;
            QVariant out;
            QString err;
            run.call(QStringLiteral("defined"), {run.raw(a.p, "var")}, out, err);
            if (out.toBool()) v = Expr::toNum(run.var(run.raw(a.p, "var")));
            run.setVar(run.raw(a.p, "var"), v + run.num(a.p, "by", 1), lit(a.p, "scope", "global"));
        });
    add("ask.text", "Ask for text", "Variables", "question",
        {text("title", "Question", "Enter a value"), text("def", "Suggestion"), check("hidden", "Hide what's typed"), of(PT::Var, "var", "Store it in", QStringLiteral("answer")), check("stop", "Stop when cancelled", true)},
        [](J p, LibP) { return QStringLiteral("%1 = %2").arg(D::str(p, "var"), D::txt(p, "title")); },
        [](Run &run, const Action &a) {
            const QVariant v = run.host.ask({{"kind", "input"}, {"title", run.text(a.p, "title")}, {"def", run.text(a.p, "def")}, {"hidden", run.flag(a.p, "hidden")}}, run);
            if (!v.isValid() && run.flag(a.p, "stop")) throw StopRun{};
            run.setVar(run.raw(a.p, "var"), v.isValid() ? v : QVariant(QString()));
        });
    add("ask.choice", "Ask to choose", "Variables", "question",
        {text("title", "Question", "Choose"), lines("items", "Choices, one per line", "Yes\nNo"), of(PT::Var, "var", "Store it in", QStringLiteral("choice")), check("stop", "Stop when cancelled", true)},
        [](J p, LibP) { return QStringLiteral("%1 = %2").arg(D::str(p, "var"), D::str(p, "items").replace(QLatin1Char('\n'), QLatin1String(" / "))); },
        [](Run &run, const Action &a) {
            const QVariant v = run.host.ask({{"kind", "choice"}, {"title", run.text(a.p, "title")}, {"items", run.text(a.p, "items")}}, run);
            if (!v.isValid() && run.flag(a.p, "stop")) throw StopRun{};
            run.setVar(run.raw(a.p, "var"), v.isValid() ? v : QVariant(QString()));
        });

    // ---- Keyrondo itself
    add("eg.profile", "Switch profile", "Keyrondo", "profile", {of(PT::ProfileRef, "profile", "Profile").hint("Empty: back to switching by program")},
        [](J p, LibP l) { return p.value("profile").toString().isEmpty() ? QStringLiteral("Profile: automatic") : QStringLiteral("Profile %1").arg(D::profile(p, l)); },
        [](Run &run, const Action &a) { run.host.command(QStringLiteral("profile"), {{"profile", run.raw(a.p, "profile")}}, &run); });
    add("eg.layer", "Switch layer", "Keyrondo", "layers",
        {num("layer", "Layer", 1).range(0, 99).hint("0 is the base layer"), choice("how", "How", {{"set", "Stay on it"}, {"toggle", "Toggle"}, {"once", "For the next key"}})},
        [](J p, LibP) { return QStringLiteral("Layer %1").arg(D::n(p, "layer")); },
        [](Run &run, const Action &a) { run.host.command(QStringLiteral("layer"), {{"layer", run.integer(a.p, "layer")}, {"how", run.raw(a.p, "how")}}, &run); });
    add("eg.enable", "Turn a macro on or off", "Keyrondo", "toggle", {of(PT::MacroRef, "macro", "Macro"), choice("to", "Turn it", {{"on", "On"}, {"off", "Off"}, {"toggle", "The other way"}})},
        [](J p, LibP l) { return QStringLiteral("%1: %2").arg(D::macro(p, l), D::pick(actionDefs(), "eg.enable", p, "to").toLower()); },
        [](Run &run, const Action &a) {
            const auto pr = run.host.program(run.raw(a.p, "macro"));
            if (pr) run.host.command(QStringLiteral("enable"), {{"macro", pr->macroId}, {"to", run.raw(a.p, "to")}}, &run);
        });
    add("eg.suspend", "Suspend hotkeys", "Keyrondo", "pause", {choice("to", "Hotkeys and bindings", {{"off", "Off"}, {"on", "On"}, {"toggle", "The other way"}})},
        [](J p, LibP) { return D::pick(actionDefs(), "eg.suspend", p, "to").toLower(); },
        [](Run &run, const Action &a) { run.host.command(QStringLiteral("hotkeys"), {{"to", run.raw(a.p, "to")}}, &run); });
    add("eg.speed", "Playback speed", "Keyrondo", "speed", {num("pct", "Speed", 100).sfx("%").range(1, 10000)}, [](J p, LibP) { return QStringLiteral("Speed %1 %").arg(D::n(p, "pct")); },
        [](Run &run, const Action &a) { run.speed = qBound(1.0, run.num(a.p, "pct", 100), 10000.0); });
    add("eg.snippet", "Text snippet", "", "text", {}, [](J p, LibP) { return D::txt(p, "text"); },
        [](Run &run, const Action &a) {  // used by the text expander
            run.sleep(10, false);        // the last key typed has to reach the program first
            const Keys::Code bs = Keys::fromName(QStringLiteral("Backspace")), left = Keys::fromName(QStringLiteral("Left"));
            for (int i = run.integer(a.p, "erase"); i > 0; --i) {
                run.out().key(bs, true);
                run.out().key(bs, false);
            }
            const QJsonArray groups = a.p.value("groups").toArray();
            for (int i = 0; i < groups.size(); ++i) run.setVar(QStringLiteral("g%1").arg(i), groups[i].toString());
            const Win::Hwnd front = Win::active();
            static const QRegularExpression token(QStringLiteral("\\{(cursor|date|time|clipboard|(?:date|time|input|choice):[^}]*)\\}"));
            const QString src = run.raw(a.p, "text");
            QString out;
            int cursor = -1, pos = 0;
            auto it = token.globalMatch(src);
            while (it.hasNext()) {
                const auto m = it.next();
                out += Expr::interpolate(src.mid(pos, m.capturedStart() - pos), run);
                pos = int(m.capturedEnd());
                const QString name = m.captured(1).section(QLatin1Char(':'), 0, 0), arg = m.captured(1).section(QLatin1Char(':'), 1);
                if (name == QLatin1String("cursor")) cursor = int(out.size());
                else if (name == QLatin1String("clipboard")) out += Win::clipText();
                else if (name == QLatin1String("date")) out += QDate::currentDate().toString(arg.isEmpty() ? QStringLiteral("yyyy-MM-dd") : arg);
                else if (name == QLatin1String("time")) out += QTime::currentTime().toString(arg.isEmpty() ? QStringLiteral("HH:mm") : arg);
                else {
                    const bool choose = name == QLatin1String("choice");
                    const QVariant v = run.host.ask({{"kind", choose ? "choice" : "input"}, {"title", choose ? QStringLiteral("Choose") : arg}, {"items", QString(arg).replace(QLatin1Char('|'), QLatin1Char('\n'))}}, run);
                    if (!v.isValid()) throw StopRun{};
                    out += v.toString();
                    Win::activate(front);
                    run.sleep(60, false);
                }
            }
            out += Expr::interpolate(src.mid(pos), run);
            out += run.raw(a.p, "ending");
            if (run.flag(a.p, "paste")) run.paste(out);
            else run.type(out, 0);
            if (cursor >= 0)
                for (qsizetype n = out.mid(cursor).toUcs4().size(); n > 0; --n) {
                    run.out().key(left, true);
                    run.out().key(left, false);
                }
        });
    add("eg.log", "Write to the log", "Keyrondo", "list", {text("text", "Text")}, [](J p, LibP) { return D::txt(p, "text"); },
        [](Run &run, const Action &a) { run.host.log(QStringLiteral("log"), run.text(a.p, "text"), &run); });
    add("eg.fail", "Fail with an error", "Keyrondo", "warning", {text("text", "Message", "Something went wrong")}, [](J p, LibP) { return D::txt(p, "text"); },
        [](Run &run, const Action &a) { throw RunError{run.text(a.p, "text")}; });
}
