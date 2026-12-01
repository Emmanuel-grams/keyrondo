// Actions: keyboard and mouse.
#include <QRandomGenerator>

#include "core/defs.h"
#include "engine/run.h"
#include "engine/winutil.h"

using namespace P;
using J = const QJsonObject &;
using LibP = const Library *;

static bool lit(J p, const char *k, const char *v) { return p.value(QLatin1String(k)).toString() == QLatin1String(v); }

static Keys::Code keyParam(Run &run, J p, const char *k = "key") {
    const Keys::Code c = Keys::fromName(run.raw(p, k));
    if (!c) throw RunError{QStringLiteral("no key was chosen")};
    return c;
}

static QString buttonName(J p, const char *k = "button") {
    const QString b = p.value(QLatin1String(k)).toString();
    return b == QLatin1String("RButton") ? QStringLiteral("Right") : b == QLatin1String("MButton") ? QStringLiteral("Middle")
         : b == QLatin1String("XButton1") ? QStringLiteral("Back") : b == QLatin1String("XButton2") ? QStringLiteral("Forward") : QStringLiteral("Left");
}

void D::input(Registry &r) {
    using Exec = std::function<void(Run &, const Action &)>;
    auto add = [&](const char *id, const char *name, const char *cat, const char *icon, const Params &ps, const Summary &sum, const Exec &run,
                   const std::function<double(J)> &dur = nullptr, const char *tip = "") {
        Def d;
        d.id = QLatin1String(id);
        d.name = QString::fromUtf8(name);
        d.cat = QString::fromUtf8(cat);
        d.icon = QLatin1String(icon);
        d.tip = QString::fromUtf8(tip);
        d.params = ps;
        d.summary = sum;
        d.run = run;
        d.duration = dur;
        r.add(d);
    };

    // ---- keyboard
    add("key.tap", "Press a key", "Keyboard", "keyboard",
        {of(PT::Combo, "keys", "Key"), num("hold", "Hold for", 30).timed().range(0, 1e7), num("times", "Times", 1).range(1, 1e6), num("gap", "Between", 50).timed().range(0, 1e7).when("times!=1")},
        [](J p, LibP) {
            const QString t = D::n(p, "times");
            return D::str(p, "keys") + (t.isEmpty() || t == QLatin1String("1") ? QString() : QStringLiteral("  ×%1").arg(t));
        },
        [](Run &run, const Action &a) {
            const Keys::Combo c = Keys::Combo::parse(run.raw(a.p, "keys"));
            const int n = run.integer(a.p, "times", 1);
            for (int i = 0; i < n; ++i) {
                if (i) run.sleep(run.num(a.p, "gap"));
                run.tap(c, run.num(a.p, "hold"));
            }
        },
        [](J p) {
            const double n = qMax(1.0, p.value("times").toDouble(1));
            return p.value("hold").toDouble() * n + p.value("gap").toDouble() * (n - 1);
        }, "A key, with Ctrl, Shift, Alt or Win if you like");
    add("key.down", "Hold a key down", "Keyboard", "keydown", {of(PT::Key, "key", "Key")}, [](J p, LibP) { return D::str(p, "key"); },
        [](Run &run, const Action &a) { run.press(keyParam(run, a.p), true); });
    add("key.up", "Let a key go", "Keyboard", "keyup", {of(PT::Key, "key", "Key")}, [](J p, LibP) { return D::str(p, "key"); },
        [](Run &run, const Action &a) { run.press(keyParam(run, a.p), false); });
    add("text.type", "Type text", "Keyboard", "text",
        {lines("text", "Text").hint("Put expressions in {braces}. {{ is a brace"), choice("how", "How", {{"type", "Type it"}, {"paste", "Paste it (the clipboard is put back)"}}),
         num("gap", "Per letter", 0).timed().range(0, 10000).when("how=type").hint("0: all at once. Some programs and games need 10 ms or more")},
        [](J p, LibP) { return D::txt(p, "text"); },
        [](Run &run, const Action &a) {
            const QString s = run.text(a.p, "text");
            if (lit(a.p, "how", "paste")) run.paste(s);
            else run.type(s, run.num(a.p, "gap"));
        },
        [](J p) { return p.value("gap").toDouble() * double(p.value("text").toString().size()); });
    add("key.lock", "Set Caps / Num / Scroll Lock", "Keyboard", "lock",
        {choice("key", "Key", {{"CapsLock", "Caps Lock"}, {"NumLock", "Num Lock"}, {"ScrollLock", "Scroll Lock"}}), choice("to", "Turn it", {{"on", "On"}, {"off", "Off"}, {"toggle", "The other way"}})},
        [](J p, LibP) { return QStringLiteral("%1: %2").arg(D::pick(actionDefs(), "key.lock", p, "key"), D::pick(actionDefs(), "key.lock", p, "to").toLower()); },
        [](Run &run, const Action &a) {
            const Keys::Code c = keyParam(run, a.p);
            const bool on = Win::toggled(Keys::vk(c));
            if (!lit(a.p, "to", "toggle") && on == lit(a.p, "to", "on")) return;
            run.out().key(c, true);
            run.out().key(c, false);
        });

    // ---- mouse
    const Param button = choice("button", "Button", {{"LButton", "Left"}, {"RButton", "Right"}, {"MButton", "Middle"}, {"XButton1", "Back"}, {"XButton2", "Forward"}});
    const Param rel = choice("rel", "Measured from", {{"screen", "The screen"}, {"window", "The active window"}, {"cursor", "The pointer"}});
    const Param style = choice("style", "Movement", {{"smooth", "Smooth"}, {"curve", "Curved, like a hand"}, {"linear", "Straight"}});
    add("mouse.click", "Click", "Mouse", "mouse",
        {button, choice("at", "Where", {{"here", "Where the pointer is"}, {"point", "At a position"}}), point("", "Position").when("at=point"), Param(rel).when("at=point"), num("jitter", "Vary by", 0).sfx("px").range(0, 1000).when("at=point"),
         num("times", "Clicks", 1).range(1, 1e6).hint("2: a double click"), num("gap", "Between", 60).timed().range(0, 1e7).when("times!=1"), num("hold", "Hold for", 20).timed().range(0, 1e7), check("back", "Put the pointer back afterwards").when("at=point")},
        [](J p, LibP) {
            const QString t = D::n(p, "times");
            QString s = buttonName(p) + (t == QLatin1String("2") ? QStringLiteral(" double click") : t == QLatin1String("1") ? QStringLiteral(" click") : QStringLiteral(" click ×%1").arg(t));
            if (lit(p, "at", "point")) s += QStringLiteral("  at %1").arg(D::pt(p, ""));
            if (lit(p, "at", "point") && lit(p, "rel", "window")) s += QStringLiteral(" in the window");
            return s;
        },
        [](Run &run, const Action &a) {
            const QPoint was = run.out().cursor();
            if (lit(a.p, "at", "point")) {
                QPoint t = run.where(a.p, "", "rel");
                const int j = run.integer(a.p, "jitter");
                if (j > 0) t += QPoint(QRandomGenerator::global()->bounded(-j, j + 1), QRandomGenerator::global()->bounded(-j, j + 1));
                run.out().moveTo(t.x(), t.y());
                run.settle(8);  // lets the window under the pointer notice
            }
            const Keys::Code b = keyParam(run, a.p, "button");
            const int n = run.integer(a.p, "times", 1);
            for (int i = 0; i < n; ++i) {
                if (i) run.sleep(run.num(a.p, "gap"));
                run.press(b, true);
                run.sleep(run.num(a.p, "hold"));
                run.press(b, false);
            }
            if (lit(a.p, "at", "point") && run.flag(a.p, "back")) {
                run.settle(8);
                run.out().moveTo(was.x(), was.y());
            }
        },
        [](J p) {
            const double n = qMax(1.0, p.value("times").toDouble(1));
            return p.value("hold").toDouble() * n + p.value("gap").toDouble() * (n - 1);
        });
    add("mouse.down", "Hold a button down", "Mouse", "mousedown", {button}, [](J p, LibP) { return buttonName(p); }, [](Run &run, const Action &a) { run.press(keyParam(run, a.p, "button"), true); });
    add("mouse.up", "Let a button go", "Mouse", "mouseup", {button}, [](J p, LibP) { return buttonName(p); }, [](Run &run, const Action &a) { run.press(keyParam(run, a.p, "button"), false); });
    add("mouse.move", "Move the pointer", "Mouse", "cursor",
        {point("", "Position"), rel, num("ms", "Takes", 0).timed().range(0, 1e7), Param(style).when("ms!=0"), num("jitter", "Vary by", 0).sfx("px").range(0, 1000)},
        [](J p, LibP) {
            if (lit(p, "rel", "cursor")) return QStringLiteral("by %1").arg(D::pt(p, ""));
            return QStringLiteral("to %1%2").arg(D::pt(p, ""), lit(p, "rel", "window") ? QStringLiteral(" in the window") : QString());
        },
        [](Run &run, const Action &a) {
            QPoint t = run.where(a.p, "", "rel");
            const int j = run.integer(a.p, "jitter");
            if (j > 0) t += QPoint(QRandomGenerator::global()->bounded(-j, j + 1), QRandomGenerator::global()->bounded(-j, j + 1));
            run.moveTo(t, run.num(a.p, "ms"), run.raw(a.p, "style"));
        },
        [](J p) { return p.value("ms").toDouble(); });
    add("mouse.turn", "Turn (for games)", "Mouse", "cursor",
        {num("x", "Right", 100).sfx("counts").hint("Less than 0: left. For games that hide the pointer"), num("y", "Down", 0).sfx("counts"), num("ms", "Takes", 0).timed().range(0, 1e7)},
        [](J p, LibP) { return QStringLiteral("%1 right, %2 down").arg(D::n(p, "x"), D::n(p, "y")); },
        [](Run &run, const Action &a) {
            const int x = run.integer(a.p, "x"), y = run.integer(a.p, "y");
            const double ms = run.max() ? 0 : run.real(run.num(a.p, "ms"));
            const int steps = qBound(1, int(ms / 4), 10000);
            int sx = 0, sy = 0;
            for (int i = 1; i <= steps; ++i) {
                const int tx = int(qint64(x) * i / steps), ty = int(qint64(y) * i / steps);
                run.out().moveBy(tx - sx, ty - sy);
                sx = tx, sy = ty;
                if (ms > 0) run.sleep(ms / steps, false);
            }
        },
        [](J p) { return p.value("ms").toDouble(); }, "Relative movement that games read as mouse look");
    add("mouse.path", "Recorded movement", "Mouse", "path",
        {choice("rel", "Measured from", {{"screen", "The screen"}, {"window", "The active window"}, {"cursor", "The pointer"}, {"raw", "Raw movement (for games)"}}), of(PT::Code, "path", "Points (ms,x,y;…)")},
        [](J p, LibP) {
            const QStringList pts = p.value("path").toString().split(QLatin1Char(';'), Qt::SkipEmptyParts);
            double ms = 0;
            for (const QString &s : pts) ms += s.section(QLatin1Char(','), 0, 0).toDouble();
            return QStringLiteral("%1 points, %2").arg(pts.size()).arg(D::ms(qRound(ms)));
        },
        [](Run &run, const Action &a) {
            const bool raw = lit(a.p, "rel", "raw");
            QPoint base;
            if (lit(a.p, "rel", "window")) base = Win::info(Win::active()).rect.topLeft();
            if (lit(a.p, "rel", "cursor")) base = run.out().cursor();
            const QString path = run.raw(a.p, "path");
            for (const auto &s : QStringView(path).split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
                const auto v = s.split(QLatin1Char(','));
                if (v.size() != 3) continue;
                const double ms = v[0].toDouble();
                const int x = v[1].toInt(), y = v[2].toInt();
                if (ms > 0) run.sleepMs(ms);
                else run.check();
                if (raw) run.out().moveBy(x, y);
                else run.out().moveTo(base.x() + x, base.y() + y);
            }
        },
        [](J p) {
            double ms = 0;
            const QString path = p.value("path").toString();
            for (const auto &s : QStringView(path).split(QLatin1Char(';'), Qt::SkipEmptyParts)) ms += s.left(s.indexOf(QLatin1Char(','))).toDouble();
            return ms;
        });
    add("mouse.drag", "Drag", "Mouse", "drag",
        {button, point("a", "From"), point("b", "To"), rel, num("ms", "Takes", 400).timed().range(0, 1e7), style},
        [](J p, LibP) { return QStringLiteral("%1 → %2").arg(D::pt(p, "a"), D::pt(p, "b")); },
        [](Run &run, const Action &a) {
            const QPoint f = run.where(a.p, "a", "rel"), t = run.where(a.p, "b", "rel");
            const Keys::Code b = keyParam(run, a.p, "button");
            run.out().moveTo(f.x(), f.y());
            run.settle(30);
            run.press(b, true);
            run.settle(30);
            run.moveTo(t, run.num(a.p, "ms"), run.raw(a.p, "style"));
            run.settle(30);
            run.press(b, false);
        },
        [](J p) { return p.value("ms").toDouble() + 90; });
    add("mouse.scroll", "Scroll", "Mouse", "scroll",
        {choice("dir", "Direction", {{"down", "Down"}, {"up", "Up"}, {"left", "Left"}, {"right", "Right"}}), num("n", "Notches", 3).range(0, 100000), num("gap", "Between", 15).timed().range(0, 10000)},
        [](J p, LibP) { return QStringLiteral("%1 %2").arg(D::pick(actionDefs(), "mouse.scroll", p, "dir").toLower(), D::n(p, "n")); },
        [](Run &run, const Action &a) {
            const double n = run.num(a.p, "n", 1);
            const bool hor = lit(a.p, "dir", "left") || lit(a.p, "dir", "right");
            const int sign = lit(a.p, "dir", "up") || lit(a.p, "dir", "right") ? 1 : -1;
            for (double left = n; left > 1e-6; left -= 1) {  // half notches too
                const int d = qRound(120 * qMin(1.0, left)) * sign;
                run.out().wheel(hor ? d : 0, hor ? 0 : d);
                if (left > 1) run.sleep(run.num(a.p, "gap"));
            }
        },
        [](J p) { return qMax(0.0, p.value("n").toDouble() - 1) * p.value("gap").toDouble(); });
    add("mouse.pos", "Remember the position", "Mouse", "tag",
        {choice("do", "Do", {{"save", "Remember where the pointer is"}, {"restore", "Go back there"}})},
        [](J p, LibP) { return lit(p, "do", "restore") ? QStringLiteral("Go back to the remembered position") : QStringLiteral("Remember the position"); },
        [](Run &run, const Action &a) {
            if (lit(a.p, "do", "restore")) {
                run.out().moveTo(int(Expr::toNum(run.var(QStringLiteral("saved_x")))), int(Expr::toNum(run.var(QStringLiteral("saved_y")))));
            } else {
                const QPoint p = run.out().cursor();
                run.setVar(QStringLiteral("saved_x"), double(p.x()));
                run.setVar(QStringLiteral("saved_y"), double(p.y()));
            }
        });
}
