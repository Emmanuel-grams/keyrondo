#include "assist/defs.h"

#include <QHash>

using namespace P;

namespace Assist {
namespace {
struct Builder {
    QVector<Def> v;
    Def &add(const char *page, const char *id, const char *name, const char *reach, const char *tip, Params ps = {}) {
        Def d;
        d.cat = QLatin1String(page);
        d.id = QLatin1String(id);
        d.name = QString::fromUtf8(name);
        d.group = QLatin1String(reach);
        d.tip = QString::fromUtf8(tip);
        d.params = std::move(ps);
        v.append(d);
        return v.last();
    }
};

const auto socdModes = QVector<QPair<const char *, const char *>>{
    {"last", "The last one pressed"}, {"first", "The first one pressed"}, {"neutral", "Neither"}, {"a", "Always the first named"}, {"b", "Always the second named"}};

QVector<Def> build() {
    Builder b;
    // ---------------------------------------------------------------------------------------------------- keyboard
    b.add("keys", "socd", "SOCD", "games",
          "Two opposite keys held at once, such as A and D: one of them wins, the game never sees both. For any keyboard.",
          {text("pairs", "Pairs", "A D").hint("Two keys a pair; pairs apart with ;  e.g. A D; W S"),
           choice("mode", "Who wins", socdModes, "last"),
           check("back", "The other one comes back when the winner is let go", true)});
    b.add("keys", "group", "One at a time", "games",
          "Of a group of keys only one is down at a time, such as the weapon keys 1 to 4.",
          {text("groups", "Groups", "1 2 3 4").hint("Keys of a group apart with spaces; groups apart with ;"),
           choice("mode", "Who wins", {{"last", "The last one pressed"}, {"first", "The first one pressed"}, {"neutral", "None while several are down"}, {"order", "The one named first"}}, "last"),
           check("back", "One that was held back comes back when the other is let go", true),
           num("gap", "Gap between one and the next", 0).sfx("ms").range(0, 200)});
    b.add("keys", "cut", "Cut short overlaps", "games",
          "When the next key of these is pressed, the last one is let go at once. If it's still held a moment later, it was meant: it comes back.",
          {text("keys", "Keys", "W A S D"), num("within", "Comes back when held longer than", 60).sfx("ms").range(10, 1000),
           num("gap", "Gap between one and the next", 0).sfx("ms").range(0, 100)});
    b.add("keys", "together", "Pressed together", "games",
          "Two of these keys pressed within a few milliseconds arrive together: clean diagonals and combinations. Costs that time.",
          {text("keys", "Keys", "W A S D"), num("ms", "Waits for the other at most", 15).sfx("ms").range(1, 60)});
    b.add("keys", "longer", "Longer taps", "games",
          "A very short tap is held a little longer, so that a game at few frames a second doesn't miss it.",
          {text("keys", "Keys", "").hint("Empty: every key"), num("hold", "Held at least", 30).sfx("ms").range(1, 200),
           num("gap", "Up at least, between two taps", 0).sfx("ms").range(0, 200)});
    b.add("keys", "through", "Held through gaps", "games",
          "A short let-go while holding doesn't count: for worn switches and shaking hands. Letting go takes that much longer.",
          {text("keys", "Keys", "").hint("Empty: every key"), num("ms", "Gaps up to", 25).sfx("ms").range(1, 150)});
    b.add("keys", "bounce", "Double presses", "typing",
          "A key that comes again right after it was let go is left out: a worn key or a shaking hand.",
          {text("keys", "Keys", "").hint("Empty: every key"), num("ms", "Again within", 50).sfx("ms").range(5, 500)});
    b.add("keys", "slow", "Brushes", "typing",
          "A key only counts when it's held a moment. Keys that are only brushed are left out.",
          {text("keys", "Keys", "").hint("Empty: every key"), num("ms", "Held at least", 120).sfx("ms").range(20, 2000)});
    b.add("keys", "overlap", "Overlap keys", "typing",
          "A key hit while a neighbouring one is still going down is left out: what research on typing with a motor impairment proposes where Windows' slow keys help little.",
          {check("neighbours", "Only keys next to each other", true), num("ms", "Within", 60).sfx("ms").range(5, 400)});
    b.add("keys", "toggle", "Hold becomes toggle", "games",
          "One press holds the key, the next one lets it go. No more holding Shift to run.",
          {text("keys", "Keys", "LShift"), num("after", "Only when held at least", 0).sfx("ms").range(0, 3000).hint("0: every press")});
    b.add("keys", "hold", "Toggle becomes hold", "games",
          "For games where a key toggles: the key is pressed when you press it, and once more when you let go.",
          {text("keys", "Keys", "C"), num("tap", "Each press lasts", 30).sfx("ms").range(5, 200)});
    b.add("keys", "oneshot", "Next key only", "typing",
          "A tapped Shift, Ctrl or Alt counts for the next key: no need to hold two keys at once.",
          {text("keys", "Keys", "LShift RShift LCtrl RCtrl LAlt"), num("ms", "Waits for the next key", 3000).sfx("ms").range(500, 20000)});
    b.add("keys", "caps", "Capitals for one word", "typing",
          "Capitals until the word ends, without Caps Lock staying on.",
          {choice("how", "Starts with", {{"shifts", "Both Shift keys together"}, {"caps", "A tap on Caps Lock"}}, "shifts"),
           num("ms", "Ends after a pause of", 5000).sfx("ms").range(500, 60000)});
    b.add("keys", "taphold", "Tap or hold", "typing",
          "A key types itself when tapped and is a modifier while held. Never counts as held in the middle of fast typing.",
          {text("pairs", "Keys", "F LCtrl; J RCtrl").hint("The key, then what it is while held; apart with ;"),
           num("hold", "Held when longer than", 200).sfx("ms").range(80, 1000),
           num("guard", "A tap when another key came within", 150).sfx("ms").range(0, 600)});
    b.add("keys", "onehand", "One-handed keyboard", "typing",
          "Half the keyboard; while the space bar is held, its keys are those of the other half, mirrored. A tap of the space bar is a space.",
          {choice("hand", "The hand that types", {{"left", "Left"}, {"right", "Right"}}, "left")});
    b.add("keys", "repeat", "Repeating", "typing",
          "How a held key repeats, in this program.",
          {choice("mode", "Repeats", {{"own", "With this delay and speed"}, {"last", "Only the last key pressed"}, {"off", "Not at all"}}, "own"),
           num("delay", "First repeat after", 500).sfx("ms").range(100, 2000).when("mode=own"),
           num("rate", "Then each second", 20).range(1, 60).when("mode=own"),
           text("keys", "Left as they are", "").hint("Keys that keep Windows' own repeat")});
    b.add("keys", "place", "Same place on every layout", "games",
          "A game's W A S D stays where it is on AZERTY, QWERTZ or Dvorak: keys are sent as the key at that place on a US keyboard.");
    b.add("keys", "blocked", "Keys off", "all",
          "Keys that do nothing here: the Windows key, Alt+Tab, Alt+F4 … for a game.",
          {text("keys", "Keys", "LWin RWin Alt+Tab Alt+F4 Ctrl+W Menu"),
           text("while", "Only while one of these is held", "").hint("Empty: always")});
    b.add("keys", "stuck", "Stuck keys", "all",
          "Keys that are still down as far as Windows goes, when nobody holds them, are let go: when the program in front changes, and when a keyboard is taken out.");

    // ---------------------------------------------------------------------------------------------------- mouse
    b.add("mouse", "steady", "Steadiness", "pointer",
          "Takes the shake out of the pointer.",
          {choice("kind", "How", {{"euro", "Steady when slow, quick when fast"}, {"average", "Moving average"}, {"string", "Pulled string, for drawing"}, {"tremor", "Tremor filter"}}, "euro"),
           num("strength", "Strength", 50).sfx("%").range(1, 100), num("length", "Length of the string", 20).sfx("px").range(2, 200).when("kind=string")});
    b.add("mouse", "snap", "Angle snapping", "pointer",
          "Movements close to straight become straight.",
          {choice("angles", "To", {{"90", "Across and up or down"}, {"45", "Also the diagonals"}, {"own", "These angles"}}, "90"),
           text("own", "Angles", "0 90").when("angles=own").hint("Degrees, apart with spaces: 0 is to the right, 90 up"),
           num("strength", "Strength", 100).sfx("%").range(1, 100), num("within", "When closer than", 20).sfx("°").range(1, 44),
           num("speed", "From a speed of", 0).sfx("px/ms").range(0, 50), text("key", "Only while held", "").hint("A key or button; empty: always")});
    b.add("mouse", "axis", "Axis lock", "pointer", "While the key is held, the pointer only goes the way it started: across or up and down.",
          {text("key", "Key", "XButton2")});
    b.add("mouse", "hand", "Hand angle", "pointer", "Turns every movement, for a mouse that's held at a slant.",
          {num("degrees", "Turned by", 0).sfx("°").range(-45, 45)});
    b.add("mouse", "wobble", "Slower when the path wobbles", "pointer",
          "The pointer gets slower as the direction keeps changing, which makes small targets easier to hit (Angle Mouse); it knows nothing of targets.",
          {num("strength", "Strength", 50).sfx("%").range(1, 90)});
    b.add("mouse", "precision", "Slower while held", "pointer", "Slower while a key or button is held.",
          {text("key", "Key", "XButton1"), num("percent", "Speed", 40).sfx("%").range(5, 95)});
    b.add("mouse", "landing", "Soft landing", "pointer", "Slower at the end of a quick movement, where the target is.",
          {num("strength", "Strength", 40).sfx("%").range(1, 90)});
    b.add("mouse", "paths", "Pointer paths", "pointer", "Leaves out jumps and doubled reports of a faulty mouse or sensor.",
          {num("jump", "Jumps larger than", 150).sfx("px").range(20, 2000), check("doubled", "Doubled reports", true)});
    b.add("mouse", "clicks", "Steady clicks", "pointer",
          "The pointer stays still while a button goes down; no second button by mistake; no clicks while moving fast. In a study 9 of 11 people with motor impairments preferred it.",
          {num("freeze", "Still for at most", 250).sfx("ms").range(0, 2000), num("px", "Unless moved more than", 10).sfx("px").range(1, 100),
           check("second", "No second button while one is down", true), num("fast", "No clicks faster than", 0).sfx("px/ms").range(0, 50).hint("0: off")});
    b.add("mouse", "bumps", "Bumps", "pointer", "A small movement after a rest doesn't count.",
          {num("rest", "After resting", 400).sfx("ms").range(50, 5000), num("px", "Movements up to", 3).sfx("px").range(1, 50),
           num("typing", "Still while typing, for", 0).sfx("ms").range(0, 3000).hint("0: off")});
    b.add("mouse", "wheel", "Wheel", "games",
          "A wheel that jumps the wrong way, notches that come twice, speed and sideways scrolling.",
          {num("reverse", "Wrong direction within", 80).sfx("ms").range(0, 500).hint("0: off"),
           num("notch", "A second notch within", 0).sfx("ms").range(0, 100).hint("0: off"), num("speed", "Speed", 100).sfx("%").range(10, 1000),
           num("accel", "Faster when quick", 0).sfx("%").range(0, 400), text("sideways", "Sideways while held", "").hint("e.g. LShift")});
    b.add("mouse", "mbounce", "Double clicks of a worn mouse", "games", "A button that comes again right after it was let go is left out.",
          {text("keys", "Buttons", "LButton"), num("ms", "Again within", 60).sfx("ms").range(5, 300)});
    b.add("mouse", "drag", "Holding a button", "pointer", "Held long enough, the button stays down for dragging; the next press lets it go.",
          {text("keys", "Buttons", "LButton"), num("after", "Held at least", 800).sfx("ms").range(100, 5000)});
    b.add("mouse", "edges", "Monitors", "desktop", "Edges between monitors, and going round.",
          {num("sticky", "Push across an edge by", 0).sfx("px").range(0, 200).hint("0: off"), check("wrap", "Round the outer edge to the other side", false),
           check("dpi", "Same speed on monitors of different sizes", false)});
    b.add("mouse", "keepin", "Pointer stays in the game", "all", "The pointer can't leave the game's window for another monitor. Alt+Tab lets it go.");
    b.add("mouse", "speed", "Pointer speed", "pointer", "Windows' pointer speed while this program is in front; put back afterwards.",
          {num("speed", "Speed", 10).range(1, 20), choice("epp", "Enhance pointer precision", {{"keep", "As it is"}, {"off", "Off"}, {"on", "On"}}, "keep")});
    b.add("mouse", "dwell", "Dwell click", "desktop", "Holding the pointer still clicks. It presses by itself, so only on the desktop, never in a game.",
          {num("ms", "Still for", 800).sfx("ms").range(300, 5000), num("px", "Within", 6).sfx("px").range(1, 40),
           choice("kind", "Click", {{"left", "Left"}, {"right", "Right"}, {"double", "Double"}}, "left")});
    b.add("mouse", "glide", "One-button pointer", "desktop", "Lines run across the screen; a press stops one, the second press clicks where they cross.",
          {of(PT::Combo, "key", "Key", QStringLiteral("Ctrl+Alt+G")), num("speed", "Speed", 300).sfx("px/s").range(50, 2000)});
    b.add("mouse", "aim", "Aim help", "pointer", "Helps your own aim without knowing any targets: slower while aiming, at the end of a movement and when the hand wobbles.",
          {text("key", "While held", "RButton").hint("Empty: always"), num("slow", "Speed while aiming", 70).sfx("%").range(10, 100),
           num("landing", "Soft landing", 30).sfx("%").range(0, 90), num("wobble", "Slower on wobble", 30).sfx("%").range(0, 90)});
    b.add("mouse", "target", "Slowdown over targets", "single",
          "Aim assist as consoles have it, without the pull: slower while the crosshair shows it's over an enemy. Only the colour of the crosshair is looked at. Only for games you play alone or with friends.",
          {of(PT::Color, "normal", "Crosshair colour", QStringLiteral("#FFFFFF")), of(PT::Color, "over", "Over an enemy", QStringLiteral("#FF0000")),
           num("tol", "Colour tolerance", 40).range(0, 120), num("size", "Looked at", 12).sfx("px").range(4, 40),
           num("strength", "Slower by", 35).sfx("%").range(5, 60), num("fade", "Fades in and out over", 60).sfx("ms").range(0, 500),
           text("key", "Only while held", "RButton").hint("Empty: always"),
           check("single", "I play this game alone or with friends, not against others", false)});
    b.add("mouse", "oneone", "Raw input for old games", "pointer",
          "For an old game that reads the pointer instead of the mouse: while it's in front, Windows' pointer speed is 6 of 11 and Enhance pointer "
          "precision is off, so one count of the mouse is one pixel: the numbers raw input would give. Put back afterwards.",
          {num("speed", "Slower still", 100).sfx("%").range(5, 100).hint("Below 100: divided exactly, with nothing lost; for a game that's too fast even at its lowest setting")});
    b.add("mouse", "rawfix", "In games that read the mouse directly", "games",
          "What Assistance does to the pointer is added to the movement those games read, as a correction from software. Some games ignore that.");

    // ---------------------------------------------------------------------------------------------------- controller
    b.add("pad", "padmap", "Controller as keyboard and mouse", "games",
          "The controller plays keyboard and mouse: for games that don't take one, and so that everything below works.",
          {choice("left", "Left stick", {{"wasd", "W A S D"}, {"arrows", "Arrow keys"}, {"pointer", "Pointer"}, {"wheel", "Wheel"}, {"none", "Nothing"}}, "wasd"),
           choice("right", "Right stick", {{"pointer", "Pointer"}, {"wheel", "Wheel"}, {"wasd", "W A S D"}, {"arrows", "Arrow keys"}, {"none", "Nothing"}}, "pointer"),
           num("speed", "Pointer speed", 1200).sfx("px/s").range(100, 6000), num("curve", "Curve", 2).range(1, 4),
           num("dirs", "A stick's direction counts from", 50).sfx("%").range(10, 95),
           text("buttons", "Buttons", "A=Space B=LCtrl X=R Y=F LB=Q RB=E LT=RButton RT=LButton Start=Esc Back=Tab Up=1 Right=2 Down=3 Left=4 LS=LShift RS=V")
               .hint("Button=key, apart with spaces")});
    b.add("pad", "stick", "Shape of the stick", "games",
          "Dead zone, circle put right, square, 4 or 8 directions, and the snap-back of a stick that's let go.",
          {num("dead", "Dead zone", 8).sfx("%").range(0, 50), num("outer", "Full from", 95).sfx("%").range(50, 100),
           choice("shape", "Dead zone shape", {{"radial", "Round"}, {"axial", "Each axis"}}, "radial"), num("curve", "Curve", 1).range(1, 4),
           check("circle", "Put the edge right where it's not round", true), check("square", "Corners reach full", false),
           choice("gate", "Directions", {{"0", "Any"}, {"8", "8"}, {"4", "4"}}, "0"), check("snapback", "No snap-back when let go", true),
           num("smooth", "Smoothing", 0).sfx("%").range(0, 100)});
    b.add("pad", "trigger", "Triggers", "games", "Where a trigger counts as pressed, letting go early, and a second stage.",
          {num("point", "Pressed from", 30).sfx("%").range(1, 99), check("hair", "Let go as soon as it eases off", true),
           text("second", "Second stage, at the end", "").hint("A key; empty: none"), num("secondAt", "Second stage from", 90).sfx("%").range(50, 100)});
    b.add("pad", "padsocd", "SOCD for buttons and triggers", "games", "Opposite directions and both triggers: one wins.",
          {text("pairs", "Pairs", "PadLeft PadRight; PadUp PadDown"), choice("mode", "Who wins", socdModes, "last"),
           check("back", "The other one comes back when the winner is let go", true)});
    b.add("pad", "padtoggle", "Hold becomes toggle", "games", "One press holds the button, the next one lets it go.",
          {text("keys", "Buttons", "PadLT")});
    b.add("pad", "padbounce", "Double presses", "games", "A button that comes again right after it was let go is left out.",
          {num("ms", "Again within", 30).sfx("ms").range(5, 300)});
    b.add("pad", "copilot", "Two controllers as one", "games", "Two controllers play as one: a helper's, or one for each hand. What either does counts.");
    b.add("pad", "padhand", "One-handed", "games", "Sticks and buttons moved to one hand.",
          {choice("how", "How", {{"swap", "Sticks swapped"}, {"left", "Right stick on the left one while LB is held"}, {"right", "Left stick on the right one while RB is held"}}, "swap")});
    b.add("pad", "gyro", "Gyro pointer", "games", "Turning the controller moves the pointer. DualSense, DualShock 4 and Switch Pro.",
          {num("speed", "Speed", 20).sfx("px per °").range(1, 200), num("steady", "Steadiness", 30).sfx("%").range(0, 100),
           text("key", "Only while held", "").hint("A button, e.g. PadLT; empty: always")});

    // ---------------------------------------------------------------------------------------------------- everywhere
    b.add("all", "letthrough", "Let through", "all", "Everything goes through unchanged while this key is held.",
          {text("key", "Key", "ScrollLock")});
    b.add("all", "strain", "Strain", "all", "Counts presses and clicks for each hand and says when it's time for a break.",
          {num("minutes", "A break after", 50).sfx("min").range(5, 240)});

    // the key settings can be chosen on a drawn keyboard, mouse or controller as well: what each one takes
    static const QHash<QString, const char *> picks = {
        {"socd.pairs", "pairs"},     {"group.groups", "groups"},   {"cut.keys", "keys"},        {"together.keys", "keys"}, {"longer.keys", "keys"},
        {"through.keys", "keys"},    {"bounce.keys", "keys"},      {"slow.keys", "keys"},       {"toggle.keys", "keys"},   {"hold.keys", "keys"},
        {"oneshot.keys", "keys"},    {"taphold.pairs", "pairs"},   {"repeat.keys", "keys"},     {"blocked.keys", "combos"}, {"blocked.while", "keys"},
        {"snap.key", "key"},         {"axis.key", "key"},          {"precision.key", "key"},    {"wheel.sideways", "key"}, {"mbounce.keys", "keys"},
        {"drag.keys", "keys"},       {"aim.key", "key"},           {"target.key", "key"},       {"trigger.second", "key"}, {"padsocd.pairs", "padpairs"},
        {"padtoggle.keys", "padkeys"}, {"gyro.key", "padkey"},     {"letthrough.key", "key"}};
    for (Def &d : b.v)
        for (Param &p : d.params)
            if (const char *k = picks.value(d.id + QLatin1Char('.') + p.id)) p.picks(k);
    return b.v;
}
}  // namespace

const QVector<Def> &defs() {
    static const QVector<Def> d = build();
    return d;
}

const Def *def(const QString &id) {
    static const QHash<QString, int> index = [] {
        QHash<QString, int> h;
        for (int i = 0; i < defs().size(); ++i) h.insert(defs()[i].id, i);
        return h;
    }();
    const int i = index.value(id, -1);
    return i < 0 ? nullptr : &defs()[i];
}

QJsonObject defaults(const QString &id) {
    QJsonObject o{{"on", false}};
    if (const Def *d = def(id))
        for (const Param &p : d->params) o[p.id] = p.def;
    return o;
}

QString reach(const Def &d) {
    if (d.group == QLatin1String("games")) return QStringLiteral("Most games, and every program");
    if (d.group == QLatin1String("pointer")) return QStringLiteral("Where the pointer is used; in games that read the mouse directly only with the correction");
    if (d.group == QLatin1String("typing")) return QStringLiteral("Typing and menus");
    if (d.group == QLatin1String("desktop")) return QStringLiteral("The desktop and programs, not games");
    if (d.group == QLatin1String("single")) return QStringLiteral("Only games you add, and only alone or with friends");
    return QStringLiteral("Every program and game");
}

bool gameOnly(const QString &id) { return id == QLatin1String("target"); }
}  // namespace Assist
