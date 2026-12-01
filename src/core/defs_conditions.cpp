// What an If, a While, a Wait until or a macro's own conditions can check.
#include <QDate>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QTime>

#include "auto/autodefs.h"
#include "core/defs.h"
#include "engine/run.h"
#include "engine/screen.h"
#include "engine/winutil.h"

using namespace P;

QImage imageParam(const QJsonObject &p, const char *key) {
    const QString v = p.value(QLatin1String(key)).toString();
    QImage img;
    if (v.startsWith(QLatin1String("png:"))) img.loadFromData(QByteArray::fromBase64(v.mid(4).toLatin1()), "PNG");
    else if (!v.isEmpty()) img.load(v);
    if (img.isNull()) throw RunError{v.isEmpty() ? QStringLiteral("no picture was chosen") : QStringLiteral("the picture can't be read")};
    return img;
}

QRect regionParam(Run &r, const QJsonObject &p, const char *key) {
    const QStringList s = r.text(p, key).split(QLatin1Char(','));
    if (s.size() != 4) return Screen::desktop();
    return QRect(s[0].trimmed().toInt(), s[1].trimmed().toInt(), qMax(1, s[2].trimmed().toInt()), qMax(1, s[3].trimmed().toInt()))
        .intersected(Screen::desktop());
}

QRgb colorParam(Run &r, const QJsonObject &p, const char *key) {
    const QColor c(r.text(p, key).trimmed());
    if (!c.isValid()) throw RunError{QStringLiteral("“%1” isn't a colour").arg(r.text(p, key))};
    return c.rgb();
}

static void conditions(Registry &r) {
    auto add = [&](const char *id, const char *name, const char *cat, const Params &ps, const Summary &sum, const std::function<bool(Run &, J)> &test) {
        Def d;
        d.id = QLatin1String(id);
        d.name = QString::fromUtf8(name);
        d.cat = QString::fromUtf8(cat);
        d.params = ps;
        d.summary = sum;
        d.test = test;
        r.add(d);
    };
    add("expr", "Expression is true", "General", {of(PT::Expr, "e", "Expression").hint("For example: count > 5 and contains(name, 'abc')")},
        [](J p, LibP) { return D::code(p, "e"); }, [](Run &run, J p) { return Expr::truthy(Expr::eval(run.raw(p, "e"), run)); });
    add("compare", "Compare two values", "General",
        {text("a", "This"),
         choice("op", "is", {{"==", "equal to"}, {"!=", "not equal to"}, {">", "more than"}, {"<", "less than"}, {">=", "at least"}, {"<=", "at most"}, {"contains", "containing"}, {"matches", "matching (regex)"}}),
         text("b", "that")},
        [](J p, LibP) { return QStringLiteral("%1 %2 %3").arg(D::txt(p, "a"), D::str(p, "op"), D::txt(p, "b")); },
        [](Run &run, J p) {
            struct E : Expr::Env {
                QVariant a, b;
                QVariant var(const QString &n) override { return n == QLatin1String("a") ? a : b; }
            } e;
            e.a = run.text(p, "a");
            e.b = run.text(p, "b");
            return Expr::truthy(Expr::eval(QStringLiteral("a ") + run.raw(p, "op") + QStringLiteral(" b"), e));
        });
    add("chance", "Random chance", "General", {num("pct", "Chance", 50).sfx("%").range(0, 100)},
        [](J p, LibP) { return QStringLiteral("%1 % chance").arg(D::n(p, "pct")); },
        [](Run &run, J p) { return QRandomGenerator::global()->generateDouble() * 100 < run.num(p, "pct"); });

    add("key", "Key or button is held", "Input", {of(PT::Key, "key", "Key")},
        [](J p, LibP) { return QStringLiteral("%1 is held").arg(D::str(p, "key")); },
        [](Run &run, J p) { return run.host.keyDown(Keys::fromName(run.raw(p, "key"))); });
    add("lock", "Caps / Num / Scroll Lock is on", "Input", {choice("key", "Key", {{"CapsLock", "Caps Lock"}, {"NumLock", "Num Lock"}, {"ScrollLock", "Scroll Lock"}})},
        [](J p, LibP) { return QStringLiteral("%1 is on").arg(D::str(p, "key")); },
        [](Run &run, J p) { return Win::toggled(Keys::vk(Keys::fromName(run.raw(p, "key")))); });
    add("idle", "No input for", "Input", {num("s", "At least", 60).sfx("s")},
        [](J p, LibP) { return QStringLiteral("idle for %1 s").arg(D::n(p, "s")); },
        [](Run &run, J p) { return double(Win::idleMs()) >= run.num(p, "s") * 1000; });
    add("mousein", "Pointer is in an area", "Input", {of(PT::Region, "area", "Area")},
        [](J p, LibP) { return QStringLiteral("the pointer is in %1").arg(D::str(p, "area", "the screen")); },
        [](Run &run, J p) { return regionParam(run, p, "area").contains(run.out().cursor()); });

    add("active", "Window is in front", "Windows", {of(PT::Window, "win", "Window")},
        [](J p, LibP) { return QStringLiteral("%1 is in front").arg(D::win(p)); },
        [](Run &run, J p) { return Win::matches(Win::info(Win::active()), run.text(p, "win")); });
    add("exists", "Window is open", "Windows", {of(PT::Window, "win", "Window")},
        [](J p, LibP) { return QStringLiteral("%1 is open").arg(D::win(p)); },
        [](Run &run, J p) { return Win::find(run.text(p, "win")) != 0; });
    add("process", "Program is running", "Windows", {of(PT::Exe, "exe", "Program")},
        [](J p, LibP) { return QStringLiteral("%1 is running").arg(D::str(p, "exe")); },
        [](Run &run, J p) { return Win::running(run.text(p, "exe")); });

    add("pixel", "Pixel has a colour", "Screen",
        {point("", "Position"), choice("rel", "Measured from", {{"screen", "The screen"}, {"window", "The active window"}, {"cursor", "The pointer"}}),
         of(PT::Color, "color", "Colour", QStringLiteral("#FF7A3D")), num("tol", "Tolerance", 10).range(0, 255)},
        [](J p, LibP) { return QStringLiteral("the pixel at %1 is %2").arg(D::pt(p, ""), D::str(p, "color")); },
        [](Run &run, J p) { return Screen::closeTo(Screen::pixel(run.where(p, "", "rel")).rgb(), colorParam(run, p, "color"), run.integer(p, "tol", 10)); });
    add("color", "Colour is on screen", "Screen",
        {of(PT::Color, "color", "Colour", QStringLiteral("#FF7A3D")), of(PT::Region, "area", "Area"), num("tol", "Tolerance", 10).range(0, 255)},
        [](J p, LibP) { return QStringLiteral("%1 is on screen").arg(D::str(p, "color")); },
        [](Run &run, J p) { return Screen::findColor(Screen::grab(regionParam(run, p, "area")), colorParam(run, p, "color"), run.integer(p, "tol", 10), nullptr); });
    add("image", "Picture is on screen", "Screen",
        {of(PT::Image, "img", "Picture"), of(PT::Region, "area", "Area"), num("score", "Match", 90).sfx("%").range(10, 100), num("tol", "Tolerance", 25).range(0, 255)},
        [](J, LibP) { return QStringLiteral("the picture is on screen"); },
        [](Run &run, J p) {
            return Screen::findImage(Screen::grab(regionParam(run, p, "area")), imageParam(p, "img"), run.num(p, "score", 90) / 100, run.integer(p, "tol", 25), false, run.stopFlag()).found();
        });
    add("text", "Text is on screen", "Screen", {text("text", "Text"), of(PT::Region, "area", "Area")},
        [](J p, LibP) { return QStringLiteral("%1 is on screen").arg(D::txt(p, "text")); },
        [](Run &run, J p) {
            const auto o = Screen::ocr(Screen::grab(regionParam(run, p, "area")));
            if (!o.error.isEmpty()) throw RunError{o.error};
            return o.text.contains(run.text(p, "text"), Qt::CaseInsensitive);
        });

    add("clip", "Clipboard contains", "System", {text("text", "Text").hint("Empty: any text")},
        [](J p, LibP) { return QStringLiteral("the clipboard contains %1").arg(D::txt(p, "text")); },
        [](Run &run, J p) {
            const QString c = Win::clipText();
            return !c.isEmpty() && c.contains(run.text(p, "text"), Qt::CaseInsensitive);
        });
    add("file", "File or folder exists", "System", {of(PT::File, "path", "Path")},
        [](J p, LibP) { return QStringLiteral("%1 exists").arg(D::file(p, "path")); },
        [](Run &run, J p) { return QFileInfo::exists(run.text(p, "path")); });
    add("time", "Time of day", "System", {text("from", "From", "09:00"), text("to", "To", "17:00")},
        [](J p, LibP) { return QStringLiteral("it's between %1 and %2").arg(D::str(p, "from"), D::str(p, "to")); },
        [](Run &run, J p) {
            const QTime a = QTime::fromString(run.text(p, "from"), QStringLiteral("H:mm")), b = QTime::fromString(run.text(p, "to"), QStringLiteral("H:mm"));
            const QTime t = QTime::currentTime();
            if (!a.isValid() || !b.isValid()) throw RunError{QStringLiteral("times are written like 9:00")};
            return a <= b ? t >= a && t < b : t >= a || t < b;  // across midnight
        });
    add("day", "Day of the week", "System", {text("days", "Days", "Mon Tue Wed Thu Fri")},
        [](J p, LibP) { return QStringLiteral("it's %1").arg(D::str(p, "days")); },
        [](Run &run, J p) {
            static const char *n[] = {"mon", "tue", "wed", "thu", "fri", "sat", "sun"};
            return run.text(p, "days").toLower().contains(QLatin1String(n[QDate::currentDate().dayOfWeek() - 1]));
        });
    add("device", "Device is connected", "System", {of(PT::Device, "device", "Device")},
        [](J p, LibP l) {
            const QString id = p.value("device").toString();
            return id.isEmpty() ? QStringLiteral("no device was chosen") : QStringLiteral("%1 is connected").arg(l ? l->deviceName(id) : id);
        },
        [](Run &run, J p) { return run.host.command(QStringLiteral("device"), {{"id", run.raw(p, "device")}}, &run).toBool(); });
    add("power", "Plugged in", "System", {}, [](J, LibP) { return QStringLiteral("the PC is plugged in"); }, [](Run &, J) { return Win::pluggedIn(); });

    add("macro", "Macro is running", "Keyrondo", {of(PT::MacroRef, "macro", "Macro")},
        [](J p, LibP l) { return QStringLiteral("%1 is running").arg(D::macro(p, l)); },
        [](Run &run, J p) {
            const auto pr = run.host.program(run.raw(p, "macro"));
            return pr && run.host.isMacroRunning(pr->macroId);
        });
    add("profile", "Profile is active", "Keyrondo", {of(PT::ProfileRef, "profile", "Profile")},
        [](J p, LibP l) { return QStringLiteral("profile %1 is active").arg(D::profile(p, l)); },
        [](Run &run, J p) { return run.host.command(QStringLiteral("profileId"), {}, &run).toString() == run.raw(p, "profile"); });
    add("layer", "Layer is active", "Keyrondo", {text("layer", "Layer name")},
        [](J p, LibP) { return QStringLiteral("layer %1 is active").arg(D::str(p, "layer")); },
        [](Run &run, J p) { return run.host.command(QStringLiteral("layerName"), {}, &run).toString().compare(run.text(p, "layer"), Qt::CaseInsensitive) == 0; });
}

Registry &conditionDefs() {
    static Registry r = [] {
        Registry x;
        conditions(x);
        D::autoConditions(x);
        return x;
    }();
    return r;
}
