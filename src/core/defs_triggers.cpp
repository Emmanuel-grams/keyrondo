// What can start a macro, and what a key can do. Only descriptions: the engine does the work.
#include "core/defs.h"

#include "auto/autodefs.h"
#include "core/gesture.h"

using namespace P;

static bool lit(J p, const char *k, const char *v) { return p.value(QLatin1String(k)).toString() == QLatin1String(v); }

static QString gestureText(J p) {
    const QString g = p.value("gesture").toString();
    return g == QLatin1String("release") ? QStringLiteral(" (let go)") : g == QLatin1String("tap") ? QStringLiteral(" (tap)") : g == QLatin1String("double") ? QStringLiteral(" twice")
         : g == QLatin1String("triple") ? QStringLiteral(" three times") : g == QLatin1String("long") ? QStringLiteral(" (long)") : g == QLatin1String("single") ? QStringLiteral(" (once only)") : QString();
}

static void triggers(Registry &r) {
    auto add = [&](const char *id, const char *name, const char *cat, const char *icon, const Params &ps, const Summary &sum, const char *tip = "") {
        Def d;
        d.id = QLatin1String(id);
        d.name = QString::fromUtf8(name);
        d.cat = QString::fromUtf8(cat);
        d.icon = QLatin1String(icon);
        d.tip = QString::fromUtf8(tip);
        d.params = ps;
        d.summary = sum;
        r.add(d);
    };
    const Param gesture = choice("gesture", "When", {{"press", "Pressed"}, {"release", "Let go"}, {"tap", "Tapped (pressed and let go quickly)"}, {"single", "Pressed once, not twice"}, {"double", "Pressed twice"}, {"triple", "Pressed three times"}, {"long", "Held for a while"}});
    const Param ms = num("ms", "Time", 350).sfx("ms").range(50, 10000).when("gesture=tap|single|double|triple|long");
    add("hotkey", "Key or mouse button", "Keyboard and mouse", "keyboard",
        {of(PT::Combo, "keys", "Key").hint("Any key, mouse button or wheel direction, with any modifiers"), gesture, ms, check("block", "Keep the key from doing anything else", true), check("any", "Also with other modifiers held")},
        [](J p, LibP) { return D::str(p, "keys") + gestureText(p); });
    add("sequence", "Keys in a row", "Keyboard and mouse", "list", {text("keys", "Keys", "Ctrl+K Ctrl+M").hint("Separated by spaces"), num("ms", "At most between them", 800).sfx("ms").range(50, 10000)}, [](J p, LibP) { return D::str(p, "keys"); });
    add("typed", "Typed text", "Keyboard and mouse", "text", {text("text", "Text", "/go"), check("erase", "Remove what was typed", true), check("inside", "Also inside a word")}, [](J p, LibP) { return D::txt(p, "text"); }, "Runs as soon as you've typed it");
    add("pad", "Controller button", "Keyboard and mouse", "game", {of(PT::Key, "key", "Button", QStringLiteral("PadA")), gesture, ms}, [](J p, LibP) { return D::str(p, "key") + gestureText(p); }, "Also the triggers and the directions of the sticks, on controllers of Xbox, PlayStation, Nintendo and others. Click the field and press the button");
    add("gesture", "Mouse gesture", "Keyboard and mouse", "gesture",
        {choice("button", "Hold", {{"RButton", "The right button"}, {"MButton", "The middle button"}, {"XButton1", "Back"}, {"XButton2", "Forward"}}),
         of(PT::Gesture, "shape", "Draw", QStringLiteral("L D R")).hint("Directions such as ← ↓ → or L D R; slanting ones UL, UR, DL, DR. Or draw it")},
        [](J p, LibP) {
            const QString b = p.value("button").toString(QStringLiteral("RButton"));
            const QString held = b == QLatin1String("MButton") ? QStringLiteral("middle button") : b == QLatin1String("XButton1") ? QStringLiteral("Back button") : b == QLatin1String("XButton2") ? QStringLiteral("Forward button") : QStringLiteral("right button");
            const QStringList s = Gesture::parse(p.value("shape").toString());
            return QStringLiteral("%1 with the %2").arg(s.isEmpty() ? QStringLiteral("(no gesture)") : Gesture::arrows(s), held);
        },
        "Hold the button and draw a line. A click without a line, or holding still before moving, still works as before. Not while a game hides the pointer");
    add("midi", "MIDI controller", "Keyboard and mouse", "music",
        {of(PT::Midi, "learn", "", QJsonValue()),
         choice("kind", "What", {{"note", "A key or pad (note)"}, {"cc", "A knob, fader or button (control)"}, {"program", "A program change"}}),
         num("number", "Number", 36).range(0, 127),
         num("channel", "Channel", 0).range(0, 16).hint("0: any channel"),
         choice("event", "Run", {{"press", "When it's pressed (and held)"}, {"release", "When it's let go"}}).when("kind=note"),
         choice("cc", "Run when it", {{"up", "Goes up to the value (and stays)"}, {"down", "Goes down below the value"}, {"any", "Moves at all"}}).when("kind=cc"),
         num("value", "Value", 64).range(0, 127).when("kind=cc"),
         text("device", "Only from").hint("Part of the controller's name. Empty: any")},
        [](J p, LibP) {
            const QString k = p.value("kind").toString(QStringLiteral("note"));
            const int n = p.value("number").toVariant().toInt(), ch = p.value("channel").toVariant().toInt();
            QString s = k == QLatin1String("cc") ? QStringLiteral("control %1").arg(n) : k == QLatin1String("program") ? QStringLiteral("program %1").arg(n) : QStringLiteral("note %1").arg(n);
            if (k == QLatin1String("note") && p.value("event").toString() == QLatin1String("release")) s += QStringLiteral(" let go");
            if (k == QLatin1String("cc")) {
                const QString c = p.value("cc").toString(QStringLiteral("up"));
                const int v = p.value("value").toVariant().toInt();
                s += c == QLatin1String("any") ? QStringLiteral(" moves") : c == QLatin1String("down") ? QStringLiteral(" below %1").arg(v) : QStringLiteral(" up to %1").arg(v);
            }
            if (ch > 0) s += QStringLiteral(", channel %1").arg(ch);
            const QString d = p.value("device").toString().trimmed();
            return d.isEmpty() ? s : QStringLiteral("%1 on %2").arg(s, d);
        },
        "Keys, pads, knobs and faders of a MIDI controller, through Windows' own MIDI. Click “Press it on the controller” and press it. A program such as a music program can't use the controller while Keyrondo listens to it");
    add("corner", "Screen corner", "Keyboard and mouse", "cursor", {choice("where", "Corner", {{"tl", "Top left"}, {"tr", "Top right"}, {"bl", "Bottom left"}, {"br", "Bottom right"}}), num("ms", "Stay there for", 150).sfx("ms").range(0, 10000)},
        [](J p, LibP) { return lit(p, "where", "tl") ? QStringLiteral("top left corner") : lit(p, "where", "tr") ? QStringLiteral("top right corner") : lit(p, "where", "bl") ? QStringLiteral("bottom left corner") : QStringLiteral("bottom right corner"); });

    add("time", "Time of day", "Time", "clock", {text("at", "At", "09:00"), text("days", "Days", "Mon Tue Wed Thu Fri Sat Sun")}, [](J p, LibP) { return QStringLiteral("%1, %2").arg(D::str(p, "at"), D::str(p, "days")); });
    add("every", "Every so often", "Time", "loop", {num("n", "Every", 10).range(0.1, 1e6), choice("unit", "", {{"s", "seconds"}, {"m", "minutes"}, {"h", "hours"}})}, [](J p, LibP) { return QStringLiteral("every %1 %2").arg(D::n(p, "n"), lit(p, "unit", "h") ? QStringLiteral("h") : lit(p, "unit", "m") ? QStringLiteral("min") : QStringLiteral("s")); });
    add("date", "Once", "Time", "clock", {text("at", "Date and time").hint("2026-12-31 23:59")}, [](J p, LibP) { return D::str(p, "at"); });
    add("idle", "No input for a while", "Time", "pause", {num("min", "After", 5).sfx("min").range(0.05, 10000), choice("event", "Run", {{"idle", "When it has been that long"}, {"back", "When someone comes back"}})}, [](J p, LibP) { return QStringLiteral("%1 %2 min idle").arg(lit(p, "event", "back") ? QStringLiteral("back after") : QStringLiteral("after"), D::n(p, "min")); });

    add("app", "Program", "Programs and windows", "open", {of(PT::Exe, "exe", "Program"), choice("event", "When it", {{"start", "Starts"}, {"exit", "Ends"}, {"front", "Comes to the front"}, {"leave", "Leaves the front"}})},
        [](J p, LibP) { return QStringLiteral("%1 %2").arg(D::str(p, "exe"), lit(p, "event", "exit") ? QStringLiteral("ends") : lit(p, "event", "front") ? QStringLiteral("in front") : lit(p, "event", "leave") ? QStringLiteral("leaves the front") : QStringLiteral("starts")); });
    add("window", "Window", "Programs and windows", "window", {of(PT::Window, "win", "Window"), choice("event", "When it", {{"open", "Opens"}, {"close", "Closes"}, {"front", "Comes to the front"}})}, [](J p, LibP) { return QStringLiteral("%1 %2").arg(D::win(p), lit(p, "event", "close") ? QStringLiteral("closes") : lit(p, "event", "front") ? QStringLiteral("in front") : QStringLiteral("opens")); });

    add("clip", "Clipboard changes", "System", "copy", {text("match", "Contains").hint("Empty: anything. Or a pattern: re:\\d{5}")}, [](J p, LibP) { return lit(p, "match", "") ? QStringLiteral("clipboard changes") : QStringLiteral("clipboard contains %1").arg(D::txt(p, "match")); });
    add("file", "File or folder changes", "System", "folder", {of(PT::Folder, "path", "Folder or file"), choice("event", "When", {{"any", "Anything changes"}, {"new", "A file is added"}, {"gone", "A file is removed"}}), text("filter", "Names", "*.*")}, [](J p, LibP) { return D::file(p, "path"); }, "The variable “file” is its path");
    add("pixel", "Pixel turns a colour", "System", "color", {point("", "Position"), of(PT::Color, "color", "Colour", QStringLiteral("#FF7A3D")), num("tol", "Tolerance", 10).range(0, 255), num("every", "Look every", 250).sfx("ms").range(50, 600000)}, [](J p, LibP) { return QStringLiteral("%1 at %2").arg(D::str(p, "color"), D::pt(p, "")); });
    add("image", "Picture appears", "System", "image", {of(PT::Image, "img", "Picture"), of(PT::Region, "area", "Area"), num("score", "Match", 90).sfx("%").range(10, 100), num("tol", "Tolerance", 25).range(0, 255), num("every", "Look every", 1000).sfx("ms").range(200, 600000)}, [](J, LibP) { return QStringLiteral("a picture appears"); });
    add("start", "Keyrondo starts", "System", "bolt", {num("s", "Wait", 0).sfx("s").range(0, 3600)}, [](J, LibP) { return QStringLiteral("when Keyrondo starts"); });
    add("session", "Lock, unlock, sleep, wake", "System", "lock", {choice("event", "When the PC", {{"unlock", "Is unlocked"}, {"lock", "Is locked"}, {"wake", "Wakes up"}, {"sleep", "Goes to sleep"}})}, [](J p, LibP) { return D::pick(triggerDefs(), "session", p, "event").toLower(); });
    add("power", "Power", "System", "power", {choice("event", "When", {{"plug", "Plugged in"}, {"unplug", "Unplugged"}, {"low", "The battery falls below"}}), num("pct", "Percent", 20).sfx("%").range(1, 100).when("event=low")}, [](J p, LibP) { return lit(p, "event", "low") ? QStringLiteral("battery below %1 %").arg(D::n(p, "pct")) : D::pick(triggerDefs(), "power", p, "event").toLower(); });
    add("device", "A device is connected or removed", "System", "usb", {of(PT::Device, "device", "Device"), choice("when", "When it's", {{"on", "Connected"}, {"off", "Removed"}, {"any", "Connected or removed"}}).when("device!=")},
        [](J p, LibP l) {
            const QString id = p.value("device").toString();
            if (id.isEmpty()) return QStringLiteral("a device is connected or removed");
            return QStringLiteral("%1 is %2").arg(l ? l->deviceName(id) : id, lit(p, "when", "off") ? QStringLiteral("removed") : lit(p, "when", "any") ? QStringLiteral("connected or removed") : QStringLiteral("connected"));
        });
    add("display", "Screens change", "System", "screen", {}, [](J, LibP) { return QStringLiteral("screens change"); });
    add("voice", "Spoken command", "System", "mic", {lines("say", "Say", "open the map").hint("One a line: any of them starts it. A few words are heard better than one")},
        [](J p, LibP) {
            const QStringList l = p.value("say").toString().split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            return l.isEmpty() ? QStringLiteral("a spoken command") : QStringLiteral("“%1”%2").arg(l.first().simplified(), l.size() > 1 ? QStringLiteral(" or %1 more").arg(l.size() - 1) : QString());
        },
        "Windows' own speech recognition, on this PC: only these words are listened for, and nothing goes to the internet. The microphone is in use while there is a spoken command; Settings can keep it to while a key is held");
}

Registry &triggerDefs() {
    static Registry r = [] {
        Registry x;
        triggers(x);
        D::autoTriggers(x);
        return x;
    }();
    return r;
}

static void functions(Registry &r) {
    auto add = [&](const char *id, const char *name, const char *icon, const Params &ps, const Summary &sum) {
        Def d;
        d.id = QLatin1String(id);
        d.name = QString::fromUtf8(name);
        d.icon = QLatin1String(icon);
        d.params = ps;
        d.summary = sum;
        r.add(d);
    };
    add("", "Default", "keyboard", {}, [](J, LibP) { return QString(); });
    add("macro", "Macro", "bolt",
        {of(PT::MacroRef, "macro", "Macro"), choice("mode", "Playback", {{"", "As set in the macro"}, {"once", "Play once"}, {"count", "Play a number of times"}, {"hold", "Play while pressed"}, {"toggle", "Toggle"}}), num("count", "Times", 2).when("mode=count").range(1, 1e6)},
        [](J p, LibP l) { return D::macro(p, l); });
    add("key", "Keyboard key", "keyboard", {of(PT::Combo, "keys", "Key"), num("turbo", "Turbo", 0).sfx("per second").range(0, 1000).hint("0: no turbo")}, [](J p, LibP) { return D::str(p, "keys") + (p.value("turbo").toDouble() > 0 ? QStringLiteral(" (turbo)") : QString()); });
    add("mouse", "Mouse button", "mouse",
        {choice("button", "Button", {{"LButton", "Left click"}, {"RButton", "Right click"}, {"MButton", "Middle click"}, {"XButton1", "Back"}, {"XButton2", "Forward"}, {"double", "Double click"}, {"WheelUp", "Scroll up"}, {"WheelDown", "Scroll down"}, {"WheelLeft", "Scroll left"}, {"WheelRight", "Scroll right"}}),
         num("turbo", "Turbo", 0).sfx("per second").range(0, 1000).hint("0: no turbo")},
        [](J p, LibP) {
            static const QHash<QString, QString> n = {{"LButton", "Left click"}, {"RButton", "Right click"}, {"MButton", "Middle click"}, {"XButton1", "Back"}, {"XButton2", "Forward"}, {"double", "Double click"}, {"WheelUp", "Scroll up"}, {"WheelDown", "Scroll down"}, {"WheelLeft", "Scroll left"}, {"WheelRight", "Scroll right"}};
            return n.value(p.value("button").toString()) + (p.value("turbo").toDouble() > 0 ? QStringLiteral(" (turbo)") : QString());
        });
    add("text", "Text", "text", {lines("text", "Text"), check("paste", "Paste instead of typing")}, [](J p, LibP) { return D::txt(p, "text"); });
    add("launch", "Open", "open", {of(PT::File, "path", "Program, file or website"), text("args", "Arguments")}, [](J p, LibP) { return D::file(p, "path"); });
    add("media", "Multimedia", "play", {choice("key", "Function", {{"MediaPlay", "Play / pause"}, {"MediaNext", "Next track"}, {"MediaPrev", "Previous track"}, {"MediaStop", "Stop"}, {"VolumeUp", "Volume up"}, {"VolumeDown", "Volume down"}, {"VolumeMute", "Mute"}})}, [](J p, LibP) { return D::pick(functionDefs(), "media", p, "key"); });
    add("windows", "Windows", "window",
        {choice("keys", "Function", {{"Win+D", "Show the desktop"}, {"Win+Tab", "Task view"}, {"Alt+Tab", "Switch window"}, {"Win+E", "Explorer"}, {"Win+R", "Run"}, {"Win+S", "Search"}, {"Win+Shift+S", "Snip the screen"}, {"Win+V", "Clipboard history"}, {"Win+Period", "Emoji"}, {"Win+I", "Settings"}, {"Win+A", "Quick settings"}, {"Win+Up", "Maximise"}, {"Win+Down", "Minimise"}, {"Win+Left", "Snap left"}, {"Win+Right", "Snap right"}, {"Win+Ctrl+Left", "Desktop to the left"}, {"Win+Ctrl+Right", "Desktop to the right"}, {"Alt+F4", "Close the window"}, {"Ctrl+Shift+Esc", "Task Manager"}, {"Ctrl+C", "Copy"}, {"Ctrl+X", "Cut"}, {"Ctrl+V", "Paste"}, {"Ctrl+Z", "Undo"}, {"Ctrl+A", "Select all"}})},
        [](J p, LibP) {
            const Def *d = functionDefs().find(QStringLiteral("windows"));
            for (const auto &o : d->params[0].options)
                if (o.first == p.value("keys").toString()) return o.second;
            return p.value("keys").toString();
        });
    add("layer", "Layer", "layers", {of(PT::LayerRef, "layer", "Layer", 1), choice("how", "How", {{"hold", "While held"}, {"toggle", "Toggle"}, {"once", "For the next key"}})}, [](J p, LibP) { return QStringLiteral("Layer %1%2").arg(D::n(p, "layer"), lit(p, "how", "toggle") ? QStringLiteral(" (toggle)") : lit(p, "how", "once") ? QStringLiteral(" (next key)") : QString()); });
    add("profile", "Profile", "profile", {choice("how", "Switch to", {{"this", "This profile"}, {"next", "The next profile"}, {"prev", "The previous profile"}, {"auto", "Automatic"}}), of(PT::ProfileRef, "profile", "Profile").when("how=this")}, [](J p, LibP l) { return lit(p, "how", "next") ? QStringLiteral("Next profile") : lit(p, "how", "prev") ? QStringLiteral("Previous profile") : lit(p, "how", "auto") ? QStringLiteral("Automatic profile") : QStringLiteral("Profile %1").arg(D::profile(p, l)); });
    add("multi", "Tap / hold / double tap", "branch", {of(PT::Func, "tap", "Tap", QJsonObject()), of(PT::Func, "hold", "Hold", QJsonObject()), of(PT::Func, "double", "Double tap", QJsonObject()), num("ms", "Hold after", 200).sfx("ms").range(50, 5000)},
        [](J p, LibP l) {
            QStringList s;
            for (const char *k : {"tap", "hold", "double"}) {
                const Function f = Function::fromJson(p.value(QLatin1String(k)).toObject());
                if (!f.kind.isEmpty()) s << functionDefs().summary(f.kind, f.p, l);
            }
            return s.join(QStringLiteral(" / "));
        });
    add("disable", "Disabled", "close", {}, [](J, LibP) { return QStringLiteral("Disabled"); });
}

Registry &functionDefs() {
    static Registry r = [] {
        Registry x;
        functions(x);
        return x;
    }();
    return r;
}
