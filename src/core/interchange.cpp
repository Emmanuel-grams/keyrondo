#include "core/frames.h"
#include "core/interchange.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QTemporaryDir>
#include <QXmlStreamReader>
#include <QtEndian>

#include "core/defs.h"
#include "core/schema.h"
#include "engine/recorder.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace Interchange {

// ------------------------------------------------------------------------------------------------ Synapse
namespace {
struct Node {  // a small tree: the file's element names are what matter, not their order
    QString name, text;
    QVector<Node> kids;
    const Node *find(const char *n) const {
        for (const Node &k : kids)
            if (k.name.compare(QLatin1String(n), Qt::CaseInsensitive) == 0) return &k;
        return nullptr;
    }
    QString value(const char *n, const QString &def = {}) const {
        const Node *k = find(n);
        return k ? k->text.trimmed() : def;
    }
};

Node readNode(QXmlStreamReader &x, int depth = 0) {
    Node n;
    n.name = x.name().toString();
    while (!x.atEnd()) {
        const auto t = x.readNext();
        if (t == QXmlStreamReader::StartElement) {
            if (depth > 50) {
                x.raiseError(QStringLiteral("nested too deeply"));
                break;
            }
            n.kids.append(readNode(x, depth + 1));
        } else if (t == QXmlStreamReader::Characters) n.text += x.text();
        else if (t == QXmlStreamReader::EndElement) break;
    }
    return n;
}

void collect(const Node &n, const char *name, QVector<const Node *> &out) {
    if (n.name.compare(QLatin1String(name), Qt::CaseInsensitive) == 0) {
        out.append(&n);
        return;
    }
    for (const Node &k : n.kids) collect(k, name, out);
}

// Delays are whole milliseconds in Synapse 3, and seconds with decimals in older exports.
double delayMs(const QString &s) {
    bool ok;
    const double d = s.toDouble(&ok);
    if (!ok || d <= 0) return 0;
    return s.contains(QLatin1Char('.')) ? d * 1000 : d;
}

Keys::Code keyOf(const Node &k) {
    uint make = k.value("Makecode").toUInt();
    bool ext = k.value("IsExtended").compare(QLatin1String("true"), Qt::CaseInsensitive) == 0 || k.value("IsExtended") == QLatin1String("1");
    if (make > 0xff) {  // E0 xx
        ext = true;
        make &= 0xff;
    }
    const UINT vk = MapVirtualKeyW(make | (ext ? 0xE000 : 0), MAPVK_VSC_TO_VK_EX);
    return vk ? Keys::fromHook(vk, ext) : 0;
}
}  // namespace

static Macro synapseMacro(const Node &root) {
    Macro m;
    m.id = newId();
    m.name = root.value("Name", QStringLiteral("Synapse macro"));
    QVector<const Node *> events;
    collect(root, "MacroEvent", events);
    if (events.isEmpty()) collect(root, "Event", events);
    int loops = 0;
    for (const Node *e : std::as_const(events)) {
        if (const Node *k = e->find("KeyEvent")) {
            if (const Keys::Code c = keyOf(*k)) m.actions.append(Action(k->value("State", QStringLiteral("0")) == QLatin1String("0") ? QStringLiteral("key.down") : QStringLiteral("key.up"), {{"key", Keys::name(c)}}));
        }
        if (const Node *b = e->find("MouseEvent")) {
            static const quint32 btn[] = {Keys::LButton, Keys::RButton, Keys::MButton, Keys::XButton1, Keys::XButton2};
            const uint i = b->value("MouseButton").toUInt();
            if (i < 5) m.actions.append(Action(b->value("State", QStringLiteral("0")) == QLatin1String("0") ? QStringLiteral("mouse.down") : QStringLiteral("mouse.up"), {{"button", Keys::name(Keys::mouse(btn[i]))}}));
        }
        if (const Node *mv = e->find("MouseMovement")) {
            QVector<const Node *> pts;
            collect(*mv, "MouseMovementEvent", pts);
            QString path;
            for (const Node *p : std::as_const(pts)) path += QStringLiteral("%1,%2,%3;").arg(delayMs(p->value("Delay"))).arg(p->value("X").toInt()).arg(p->value("Y").toInt());
            if (!path.isEmpty()) m.actions.append(makeAction(QStringLiteral("mouse.path"), {{"rel", "raw"}, {"path", path}}));
        }
        if (const Node *t = e->find("TextEvent") ? e->find("TextEvent") : e->find("Text")) {
            QString s = t->kids.isEmpty() ? t->text : t->value("Text");
            if (!s.trimmed().isEmpty()) m.actions.append(makeAction(QStringLiteral("text.type"), {{"text", s.replace(QLatin1Char('{'), QLatin1String("{{")).replace(QLatin1Char('}'), QLatin1String("}}"))}}));
        }
        if (const Node *c = e->find("CommandEvent") ? e->find("CommandEvent") : e->find("Command")) {
            const QString s = c->kids.isEmpty() ? c->text.trimmed() : c->value("Command");
            if (!s.isEmpty()) m.actions.append(makeAction(QStringLiteral("run.open"), {{"path", s}}));
        }
        if (const Node *l = e->find("LoopEvent") ? e->find("LoopEvent") : e->find("Loop")) {
            if (!l->kids.isEmpty()) {
                if (loops == 0) {
                    m.actions.append(makeAction(QStringLiteral("flow.repeat"), {{"n", qMax(1, l->value("Count", QStringLiteral("1")).toInt())}}));
                    ++loops;
                } else {
                    m.actions.append(Action(QStringLiteral("flow.end")));
                    --loops;
                }
            }
        }
        double d = delayMs(e->value("Delay"));
        if (d <= 0) d = delayMs(e->value("Number"));
        if (d > 0) m.actions.append(makeAction(QStringLiteral("delay"), {{"ms", d}}));
    }
    while (loops-- > 0) m.actions.append(Action(QStringLiteral("flow.end")));
    return m;
}

QVector<Macro> fromSynapse(const QByteArray &xml, QString *err) {
    QVector<Macro> out;
    QXmlStreamReader x(xml);
    if (!x.readNextStartElement()) {
        if (err) *err = QStringLiteral("This isn't an XML file.");
        return out;
    }
    const Node root = readNode(x);
    if (x.hasError()) {
        if (err) *err = x.errorString();
        return out;
    }
    QVector<const Node *> macros;
    collect(root, "Macro", macros);
    for (const Node *n : std::as_const(macros)) {
        const Macro m = synapseMacro(*n);
        if (!m.actions.isEmpty()) out.append(m);
    }
    if (out.isEmpty() && err) *err = QStringLiteral("No Synapse macro was found in this file.");
    return out;
}

QString kindOf(const QString &path, const QByteArray &data) {
    const QString ext = QFileInfo(path).suffix().toLower();
    if (data.startsWith("SQLite format 3")) return QStringLiteral("ghub");
    if (ext == QLatin1String("rec")) return QStringLiteral("tinytask");
    const QByteArray head = data.left(1 << 20);
    if (ext == QLatin1String("cueprofile") || head.contains("MacroActionEvent") || head.contains("polymorphic_name")) return QStringLiteral("icue");
    const QByteArray t = head.trimmed();
    if (t.startsWith('<')) return QStringLiteral("synapse");
    if (t.startsWith('{') && head.contains("\"cards\"")) return QStringLiteral("ghub");
    return {};
}

// ------------------------------------------------------------------------------------- other programs' steps
namespace {
bool plainDelay(const Action &a) { return a.type == QLatin1String("delay") && a.p.value("max").toDouble() <= a.p.value("ms").toDouble(); }
double delayOf(const Action &a) { return a.p.value("ms").toDouble(); }

// Delays one after the other become one; a delay of nothing goes.
void joinDelays(Actions &a) {
    for (int i = int(a.size()) - 1; i > 0; --i)
        if (plainDelay(a[i]) && plainDelay(a[i - 1])) {
            a[i - 1].p["ms"] = delayOf(a[i - 1]) + delayOf(a[i]);
            a.removeAt(i);
        }
    for (int i = int(a.size()) - 1; i >= 0; --i)
        if (plainDelay(a[i]) && delayOf(a[i]) <= 0) a.removeAt(i);
}

// The step after i, past one delay, and how long that delay was.
int after(const Actions &a, int i, double *ms) {
    *ms = 0;
    int k = i + 1;
    if (k < a.size() && plainDelay(a[k])) *ms = delayOf(a[k++]);
    return k;
}

// Other programs keep every key as down, wait, up. Here that's one step: "Press Ctrl+C", "Left click", "Left double click".
void tidy(Actions &a) {
    joinDelays(a);
    const QString keyDown = QStringLiteral("key.down"), keyUp = QStringLiteral("key.up"), tap = QStringLiteral("key.tap"), click = QStringLiteral("mouse.click");
    for (int i = 0; i < a.size(); ++i) {
        const bool key = a[i].type == keyDown;
        if (!key && a[i].type != QLatin1String("mouse.down")) continue;
        const QLatin1String param(key ? "key" : "button");
        double hold;
        const int k = after(a, i, &hold);
        if (k >= a.size() || a[k].type != (key ? keyUp : QStringLiteral("mouse.up")) || a[k].p.value(param) != a[i].p.value(param)) continue;
        a[i] = key ? makeAction(tap, {{"keys", a[i].p.value(param)}, {"hold", hold}}) : makeAction(click, {{"button", a[i].p.value(param)}, {"hold", hold}});
        a.remove(i + 1, k - i);
    }
    auto codeOf = [](const Action &x) { return Keys::fromName(x.p.value("key").toString()); };
    for (int i = 0; i < a.size(); ++i) {  // modifiers held around one press
        quint8 mods = 0;
        QSet<Keys::Code> held;
        int k = i;
        for (; k < a.size(); ++k) {
            const Keys::Code c = a[k].type == keyDown ? codeOf(a[k]) : 0;
            if (c && Keys::modOf(c) && !held.contains(c)) {
                mods |= Keys::modOf(c);
                held.insert(c);
            } else if (held.isEmpty() || !plainDelay(a[k]) || delayOf(a[k]) > 100) break;
        }
        if (held.isEmpty() || k >= a.size() || a[k].type != tap) continue;
        Keys::Combo c = Keys::Combo::parse(a[k].p.value("keys").toString());
        if (!c.code || c.hold) continue;
        int z = k + 1;
        QSet<Keys::Code> left = held;
        for (; z < a.size() && !left.isEmpty(); ++z)
            if (!(a[z].type == keyUp && left.remove(codeOf(a[z]))) && !(plainDelay(a[z]) && delayOf(a[z]) <= 100)) break;
        if (!left.isEmpty()) continue;
        c.mods |= mods;
        a[i] = makeAction(tap, {{"keys", c.toString()}, {"hold", a[k].p.value("hold")}});
        a.remove(i + 1, z - i - 1);
    }
    for (int i = 0; i < a.size(); ++i) {  // two clicks soon after each other
        if (a[i].type != click || a[i].p.value("times").toInt(1) != 1) continue;
        double gap;
        const int k = after(a, i, &gap);
        if (k < a.size() && a[k].type == click && a[k].p.value("button") == a[i].p.value("button") && a[k].p.value("times").toInt(1) == 1 && gap <= 500 &&
            a[i].p.value("at").toString() != QLatin1String("point") && a[k].p.value("at").toString() != QLatin1String("point")) {
            a[i].p["times"] = 2;
            a[i].p["gap"] = gap;
            a.remove(i + 1, k - i);
        }
    }
    joinDelays(a);
}

// A key as other programs name it: "Key_A", "LeftCtrl", "Return", "Numpad 1", "CorsairKey_Escape"
Keys::Code keyNamed(QString s) {
    s = s.trimmed();
    for (const char *p : {"Qt::Key_", "CorsairKey_", "CorsairLedId_", "CLK_", "Key_", "KEY_"})
        if (s.startsWith(QLatin1String(p))) s = s.mid(int(qstrlen(p)));
    if (s.isEmpty()) return 0;
    if (const Keys::Code c = Keys::fromName(s)) return c;
    QString n = s.toLower();
    n.remove(QLatin1Char(' ')).remove(QLatin1Char('_')).remove(QLatin1Char('-'));
    static const QHash<QString, QString> alias = {
        {"control", "LCtrl"}, {"ctrl", "LCtrl"}, {"leftcontrol", "LCtrl"}, {"leftctrl", "LCtrl"}, {"lcontrol", "LCtrl"}, {"rightcontrol", "RCtrl"}, {"rightctrl", "RCtrl"}, {"rcontrol", "RCtrl"},
        {"shift", "LShift"}, {"leftshift", "LShift"}, {"rightshift", "RShift"}, {"alt", "LAlt"}, {"leftalt", "LAlt"}, {"lmenu", "LAlt"}, {"rightalt", "RAlt"}, {"altgr", "RAlt"}, {"rmenu", "RAlt"},
        {"win", "LWin"}, {"windows", "LWin"}, {"leftwin", "LWin"}, {"leftwindows", "LWin"}, {"lgui", "LWin"}, {"leftgui", "LWin"}, {"gui", "LWin"}, {"meta", "LWin"}, {"leftmeta", "LWin"}, {"super", "LWin"},
        {"rightwin", "RWin"}, {"rightwindows", "RWin"}, {"rgui", "RWin"}, {"rightgui", "RWin"}, {"rightmeta", "RWin"},
        {"escape", "Esc"}, {"return", "Enter"}, {"back", "Backspace"}, {"del", "Delete"}, {"ins", "Insert"}, {"pgup", "PageUp"}, {"prior", "PageUp"}, {"pgdn", "PageDown"}, {"next", "PageDown"},
        {"arrowup", "Up"}, {"uparrow", "Up"}, {"arrowdown", "Down"}, {"downarrow", "Down"}, {"arrowleft", "Left"}, {"leftarrow", "Left"}, {"arrowright", "Right"}, {"rightarrow", "Right"},
        {"caps", "CapsLock"}, {"spacebar", "Space"}, {"print", "PrintScreen"}, {"prtsc", "PrintScreen"}, {"sysrq", "PrintScreen"}, {"scroll", "ScrollLock"}, {"break", "Pause"},
        {"application", "Menu"}, {"apps", "Menu"}, {"contextmenu", "Menu"}, {"grave", "Backtick"}, {"graveaccent", "Backtick"}, {"backquote", "Backtick"}, {"tilde", "Backtick"},
        {"hyphen", "Minus"}, {"dash", "Minus"}, {"equal", "Equals"}, {"leftbracket", "LBracket"}, {"bracketleft", "LBracket"}, {"openbracket", "LBracket"},
        {"rightbracket", "RBracket"}, {"bracketright", "RBracket"}, {"closebracket", "RBracket"}, {"colon", "Semicolon"}, {"apostrophe", "Quote"}, {"singlequote", "Quote"},
        {"dot", "Period"}, {"fullstop", "Period"}, {"forwardslash", "Slash"}, {"question", "Slash"}, {"nonusbackslash", "Intl"}, {"oem102", "Intl"}, {"lessthan", "Intl"},
        {"mute", "VolumeMute"}, {"volumemute", "VolumeMute"}, {"playpause", "MediaPlay"}, {"mediaplaypause", "MediaPlay"}, {"play", "MediaPlay"}, {"nexttrack", "MediaNext"},
        {"medianexttrack", "MediaNext"}, {"previoustrack", "MediaPrev"}, {"prevtrack", "MediaPrev"}, {"mediaprevious", "MediaPrev"}, {"mediaprevioustrack", "MediaPrev"}, {"stop", "MediaStop"},
    };
    if (alias.contains(n)) return Keys::fromName(alias.value(n));
    for (const char *p : {"numpad", "keypad", "kp", "num"}) {
        if (!n.startsWith(QLatin1String(p)) || n.size() == int(qstrlen(p))) continue;
        const QString r = n.mid(int(qstrlen(p)));
        static const QHash<QString, QString> pad = {{"enter", "NumEnter"}, {"plus", "NumPlus"}, {"add", "NumPlus"}, {"minus", "NumMinus"}, {"subtract", "NumMinus"},
                                                    {"multiply", "NumMultiply"}, {"asterisk", "NumMultiply"}, {"star", "NumMultiply"}, {"divide", "NumDivide"}, {"slash", "NumDivide"},
                                                    {"period", "NumDot"}, {"decimal", "NumDot"}, {"dot", "NumDot"}, {"lock", "NumLock"}};
        if (r.size() == 1 && r[0].isDigit()) return Keys::fromName(QStringLiteral("Num") + r);
        if (pad.contains(r)) return Keys::fromName(pad.value(r));
    }
    if (n.size() == 2 && n[0] == QLatin1Char('d') && n[1].isDigit()) return Keys::fromName(n.mid(1));  // "D1", as .NET names the 1 key
    if (const Keys::Code c = Keys::fromName(n)) return c;
    return s.size() == 1 ? Keys::forChar(s[0]) : 0;
}

QString textOf(QString s) { return s.replace(QLatin1Char('{'), QLatin1String("{{")).replace(QLatin1Char('}'), QLatin1String("}}")); }

QString skippedNote(int n) {
    return n == 1 ? QStringLiteral("1 step Keyrondo has no equivalent for was left out.") : QStringLiteral("%1 steps Keyrondo has no equivalent for were left out.").arg(n);
}
}  // namespace

// ------------------------------------------------------------------------------------------------ G HUB
namespace {
// A key as USB numbers it (what G HUB keeps). Letters and signs go by their place on the keyboard, as G HUB plays them.
Keys::Code hidKey(int u) {
    static const quint8 scan[] = {0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32, 0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C,  // A-Z
                                  0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B,  // 1-0
                                  0x1C, 0x01, 0x0E, 0x0F, 0x39, 0x0C, 0x0D, 0x1A, 0x1B, 0x2B, 0x2B, 0x27, 0x28, 0x29, 0x33, 0x34, 0x35};  // Enter … /
    if ((u >= 4 && u <= 56) || u == 100) {
        const UINT vk = MapVirtualKeyW(u == 100 ? 0x56 : scan[u - 4], MAPVK_VSC_TO_VK_EX);
        return vk ? Keys::fromHook(vk, false) : 0;
    }
    if (u >= 58 && u <= 69) return Keys::fromHook(VK_F1 + (u - 58), false);
    if (u >= 104 && u <= 115) return Keys::fromHook(VK_F13 + (u - 104), false);
    if (u >= 89 && u <= 97) return Keys::fromHook(VK_NUMPAD1 + (u - 89), false);
    static const QHash<int, QPair<int, bool>> t = {
        {57, {VK_CAPITAL, false}}, {70, {VK_SNAPSHOT, true}}, {71, {VK_SCROLL, false}}, {72, {VK_PAUSE, false}}, {73, {VK_INSERT, true}}, {74, {VK_HOME, true}},
        {75, {VK_PRIOR, true}}, {76, {VK_DELETE, true}}, {77, {VK_END, true}}, {78, {VK_NEXT, true}}, {79, {VK_RIGHT, true}}, {80, {VK_LEFT, true}}, {81, {VK_DOWN, true}},
        {82, {VK_UP, true}}, {83, {VK_NUMLOCK, true}}, {84, {VK_DIVIDE, true}}, {85, {VK_MULTIPLY, false}}, {86, {VK_SUBTRACT, false}}, {87, {VK_ADD, false}},
        {88, {VK_RETURN, true}}, {98, {VK_NUMPAD0, false}}, {99, {VK_DECIMAL, false}}, {101, {VK_APPS, true}}, {127, {VK_VOLUME_MUTE, true}}, {128, {VK_VOLUME_UP, true}},
        {129, {VK_VOLUME_DOWN, true}}, {224, {VK_LCONTROL, false}}, {225, {VK_LSHIFT, false}}, {226, {VK_LMENU, false}}, {227, {VK_LWIN, true}}, {228, {VK_RCONTROL, true}},
        {229, {VK_RSHIFT, false}}, {230, {VK_RMENU, true}}, {231, {VK_RWIN, true}},
    };
    const auto it = t.constFind(u);
    return it == t.cend() ? 0 : Keys::fromHook(it->first, it->second);
}

int number(const QJsonValue &v, int def = 0) { return v.isString() ? v.toString().toInt() : v.toInt(def); }

QString buttonName(int n) {  // 1 left, 2 right, 3 middle, 4 back, 5 forward
    static const quint32 b[] = {Keys::LButton, Keys::RButton, Keys::MButton, Keys::XButton1, Keys::XButton2};
    return n >= 1 && n <= 5 ? Keys::name(Keys::mouse(b[n - 1])) : QString();
}

QJsonArray findArray(const QJsonObject &o, const QString &name, int depth = 0) {
    if (o.value(name).isArray()) return o.value(name).toArray();
    if (depth < 6)
        for (auto it = o.begin(); it != o.end(); ++it)
            if (it->isObject())
                if (const QJsonArray a = findArray(it->toObject(), name, depth + 1); !a.isEmpty()) return a;
    return {};
}

Macro ghubMacro(const QJsonObject &card, int *skipped) {
    Macro m;
    m.id = newId();
    m.name = card.value("name").toString().trimmed();
    if (m.name.isEmpty()) m.name = QStringLiteral("G HUB macro");
    const QJsonObject mo = card.value("macro").toObject();
    const QString type = mo.value("type").toString().toUpper();
    if (type == QLatin1String("KEYSTROKE") || mo.value("keystroke").isObject()) {
        const QJsonObject k = mo.value("keystroke").toObject();
        Keys::Combo c;
        c.code = hidKey(number(k.contains("code") ? k.value("code") : k.value("hidUsage")));
        if (!c.code) c.code = keyNamed(k.value("displayName").toString());
        const QJsonValue mods = k.value("modifiers");
        if (mods.isArray())
            for (const QJsonValue &v : mods.toArray()) c.mods |= Keys::modOf(v.isString() && !v.toString().isEmpty() && !v.toString().front().isDigit() ? keyNamed(v.toString()) : hidKey(number(v)));
        else {
            static const quint8 bit[] = {Keys::Ctrl, Keys::Shift, Keys::Alt, Keys::Win};
            const int bits = number(mods);  // as USB keeps them: left Ctrl, Shift, Alt, Win, then the right ones
            for (int i = 0; i < 8; ++i)
                if (bits & (1 << i)) c.mods |= bit[i % 4];
        }
        if (c.code) m.actions.append(makeAction(QStringLiteral("key.tap"), {{"keys", c.toString()}}));
        else ++*skipped;
        return m;
    }
    const QJsonValue text = mo.value("textBlock").toObject().value("text");
    if (text.isString()) {
        m.actions.append(makeAction(QStringLiteral("text.type"), {{"text", textOf(text.toString())}}));
        return m;
    }
    const QJsonObject seq = mo.value("sequence").toObject();
    QJsonArray comps = seq.value("simpleSequence").toObject().value("components").toArray();
    if (comps.isEmpty()) comps = seq.value("components").toArray();
    if (comps.isEmpty()) comps = findArray(mo, QStringLiteral("components"));
    const int standard = seq.value("useDefaultDelay").toBool() ? number(seq.value("defaultDelay"), 50) : 0;
    for (int i = 0; i < comps.size(); ++i) {
        const QJsonObject o = comps[i].toObject();
        const int before = int(m.actions.size());
        if (o.value("delay").isObject()) {
            m.actions.append(makeAction(QStringLiteral("delay"), {{"ms", number(o.value("delay").toObject().value("durationMs"))}}));
            continue;
        }
        if (o.value("keyboard").isObject()) {
            const QJsonObject k = o.value("keyboard").toObject();
            Keys::Code c = hidKey(number(k.value("hidUsage")));
            if (!c) c = keyNamed(k.value("displayName").toString());
            if (c && k.contains("isDown")) m.actions.append(makeAction(k.value("isDown").toBool() ? QStringLiteral("key.down") : QStringLiteral("key.up"), {{"key", Keys::name(c)}}));
            else if (c) m.actions.append(makeAction(QStringLiteral("key.tap"), {{"keys", Keys::name(c)}}));
        } else if (o.value("mouse").isObject()) {
            const QJsonObject ms = o.value("mouse").toObject(), b = ms.value("button").toObject();
            const QString name = buttonName(number(b.value("hidUsage")));
            const QJsonValue down = b.contains("isDown") ? b.value("isDown") : ms.value("isDown");
            if (!name.isEmpty() && down.isBool()) m.actions.append(makeAction(down.toBool() ? QStringLiteral("mouse.down") : QStringLiteral("mouse.up"), {{"button", name}}));
            else if (!name.isEmpty()) m.actions.append(makeAction(QStringLiteral("mouse.click"), {{"button", name}}));
        } else if (o.value("textBlock").isObject()) {
            const QString t = o.value("textBlock").toObject().value("text").toString();
            if (!t.isEmpty()) m.actions.append(makeAction(QStringLiteral("text.type"), {{"text", textOf(t)}}));
        }
        if (m.actions.size() == before) {
            ++*skipped;
            continue;
        }
        // G HUB's standard delay, between two steps that have none of their own
        if (standard > 0 && before > 0 && m.actions[before - 1].type != QLatin1String("delay"))
            m.actions.insert(before, makeAction(QStringLiteral("delay"), {{"ms", standard}}));
    }
    tidy(m.actions);
    return m;
}

// Windows' own SQLite (winsqlite3.dll, in every Windows 10 and 11), loaded when it's needed.
QByteArray ghubJsonFromDb(const QString &path, QString *err) {
    HMODULE lib = LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!lib) {
        *err = QStringLiteral("Windows' SQLite isn't on this PC, so G HUB's settings can't be read.");
        return {};
    }
    using Open = int(WINAPI *)(const char *, void **, int, const char *);
    using Prepare = int(WINAPI *)(void *, const char *, int, void **, const char **);
    using Step = int(WINAPI *)(void *);
    using Blob = const void *(WINAPI *)(void *, int);
    using Bytes = int(WINAPI *)(void *, int);
    auto open = reinterpret_cast<Open>(reinterpret_cast<void *>(GetProcAddress(lib, "sqlite3_open_v2")));
    auto prepare = reinterpret_cast<Prepare>(reinterpret_cast<void *>(GetProcAddress(lib, "sqlite3_prepare_v2")));
    auto step = reinterpret_cast<Step>(reinterpret_cast<void *>(GetProcAddress(lib, "sqlite3_step")));
    auto blob = reinterpret_cast<Blob>(reinterpret_cast<void *>(GetProcAddress(lib, "sqlite3_column_blob")));
    auto bytes = reinterpret_cast<Bytes>(reinterpret_cast<void *>(GetProcAddress(lib, "sqlite3_column_bytes")));
    auto finalize = reinterpret_cast<Step>(reinterpret_cast<void *>(GetProcAddress(lib, "sqlite3_finalize")));
    auto close = reinterpret_cast<Step>(reinterpret_cast<void *>(GetProcAddress(lib, "sqlite3_close")));
    QByteArray out;
    if (open && prepare && step && blob && bytes && finalize && close) {
        // a copy, so that G HUB can go on using its own while it's read
        QTemporaryDir dir;
        const QString copy = dir.filePath(QStringLiteral("settings.db"));
        if (dir.isValid() && QFile::copy(path, copy)) {
            if (QFile::exists(path + QStringLiteral("-wal"))) QFile::copy(path + QStringLiteral("-wal"), copy + QStringLiteral("-wal"));
            void *db = nullptr, *st = nullptr;
            if (open(QDir::toNativeSeparators(copy).toUtf8().constData(), &db, 2 /* read and write: the copy's own */, nullptr) == 0 &&
                prepare(db, "SELECT FILE FROM DATA ORDER BY _id DESC LIMIT 1", -1, &st, nullptr) == 0) {
                if (step(st) == 100 /* a row */) out = QByteArray(static_cast<const char *>(blob(st, 0)), bytes(st, 0));
                finalize(st);
            }
            if (db) close(db);
        }
        if (out.isEmpty()) *err = QStringLiteral("G HUB's settings couldn't be read. If G HUB was just updated, it may keep them differently now.");
    } else *err = QStringLiteral("Windows' SQLite can't be used here, so G HUB's settings can't be read.");
    FreeLibrary(lib);
    return out;
}
}  // namespace

QVector<Macro> fromGHubJson(const QByteArray &json, QString *err) {
    QJsonParseError pe;
    const QJsonDocument d = QJsonDocument::fromJson(json, &pe);
    if (!d.isObject()) {
        if (err) *err = QStringLiteral("These aren't G HUB's settings (%1).").arg(pe.errorString());
        return {};
    }
    const QJsonValue cv = d.object().value("cards");
    const QJsonArray cards = cv.isArray() ? cv.toArray() : cv.toObject().value("cards").toArray();
    QVector<Macro> out;
    int skipped = 0, empty = 0;
    for (const QJsonValue &v : cards) {
        const QJsonObject c = v.toObject();
        if (c.value("attribute").toString() != QLatin1String("MACRO_PLAYBACK") || !c.value("macro").isObject()) continue;
        const Macro m = ghubMacro(c, &skipped);
        if (m.actions.isEmpty()) ++empty;
        else out.append(m);
    }
    if (err) {
        if (out.isEmpty()) *err = empty ? QStringLiteral("G HUB's macros here are of kinds Keyrondo can't bring over (launching programs, system actions).") : QStringLiteral("No macros were found in G HUB's settings.");
        else {
            QStringList notes;
            if (skipped) notes << skippedNote(skipped);
            if (empty == 1) notes << QStringLiteral("1 G HUB macro of a kind Keyrondo can't bring over was left out.");
            else if (empty) notes << QStringLiteral("%1 G HUB macros of kinds Keyrondo can't bring over were left out.").arg(empty);
            *err = notes.join(QLatin1Char(' '));
        }
    }
    return out;
}

QVector<Macro> fromGHub(const QString &path, QString *err) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (err) *err = f.errorString();
        return {};
    }
    const QByteArray head = f.read(16);
    f.close();
    QString e;
    QByteArray json;
    if (head.startsWith("SQLite format 3")) json = ghubJsonFromDb(path, &e);
    else if (f.open(QIODevice::ReadOnly)) json = f.read(256 << 20);
    if (json.isEmpty()) {
        if (err) *err = e.isEmpty() ? QStringLiteral("This file is empty.") : e;
        return {};
    }
    return fromGHubJson(json, err);
}

QString ghubSettings() {
    for (const char *env : {"LOCALAPPDATA", "APPDATA", "ProgramData"}) {
        const QString dir = qEnvironmentVariable(env);
        if (dir.isEmpty()) continue;
        const QString p = QDir(dir).filePath(QStringLiteral("LGHUB/settings.db"));
        if (QFileInfo::exists(p)) return p;
    }
    return {};
}

// ------------------------------------------------------------------------------------------------ iCUE
namespace {
// iCUE's profiles are written by a library (cereal) that keeps each step as "a step of kind n"; the kind's name is
// written the first time only.
struct Cereal {
    QHash<quint32, QString> types;
    int skipped = 0;
    void learn(const Node &n) {
        const QString name = n.value("polymorphic_name");
        if (!name.isEmpty()) types.insert(n.value("polymorphic_id").toUInt() & 0x7fffffffu, name);
        for (const Node &k : n.kids) learn(k);
    }
    QString type(const Node &n) const { return types.value(n.value("polymorphic_id").toUInt() & 0x7fffffffu); }
};

const Node *dataOf(const Node &n) {
    if (const Node *w = n.find("ptr_wrapper"))
        if (const Node *d = w->find("data")) return d;
    if (const Node *d = n.find("data")) return d;
    return &n;
}

// The first element of this name under n, however deep (not inside another step's list).
const Node *deep(const Node &n, const char *name, int depth = 5) {
    if (const Node *k = n.find(name)) return k;
    if (depth > 0)
        for (const Node &k : n.kids)
            if (k.name.compare(QLatin1String("events"), Qt::CaseInsensitive) != 0)
                if (const Node *f = deep(k, name, depth - 1)) return f;
    return nullptr;
}
QString field(const Node &n, const char *name) {
    const Node *k = deep(n, name);
    return k ? k->text.trimmed() : QString();
}

// The words a step is described with (its kind and its settings), to tell a press from a let-go.
void words(const Node &n, const Cereal &c, QString &out) {
    if (n.name == QLatin1String("keys") || n.name == QLatin1String("name")) return;
    if (n.find("polymorphic_id")) out += c.type(n) + QLatin1Char(' ');
    const QString t = n.text.trimmed();
    bool num;
    t.toDouble(&num);
    if (n.kids.isEmpty() && !t.isEmpty() && !num) out += t + QLatin1Char(' ');
    for (const Node &k : n.kids) words(k, c, out);
}

Keys::Code qtKey(uint v) {  // a key as Qt numbers it (iCUE is made with Qt)
    if ((v >= '0' && v <= '9') || (v >= 'A' && v <= 'Z')) return Keys::fromHook(v, false);
    if (v >= 0x01000030 && v <= 0x01000047) return Keys::fromHook(VK_F1 + (v - 0x01000030), false);
    static const QHash<uint, QString> t = {
        {0x20, "Space"}, {0x2c, "Comma"}, {0x2d, "Minus"}, {0x2e, "Period"}, {0x2f, "Slash"}, {0x3b, "Semicolon"}, {0x3d, "Equals"}, {0x27, "Quote"}, {0x5b, "LBracket"},
        {0x5c, "Backslash"}, {0x5d, "RBracket"}, {0x60, "Backtick"}, {0x01000000, "Esc"}, {0x01000001, "Tab"}, {0x01000003, "Backspace"}, {0x01000004, "Enter"},
        {0x01000005, "NumEnter"}, {0x01000006, "Insert"}, {0x01000007, "Delete"}, {0x01000008, "Pause"}, {0x01000009, "PrintScreen"}, {0x01000010, "Home"},
        {0x01000011, "End"}, {0x01000012, "Left"}, {0x01000013, "Up"}, {0x01000014, "Right"}, {0x01000015, "Down"}, {0x01000016, "PageUp"}, {0x01000017, "PageDown"},
        {0x01000020, "LShift"}, {0x01000021, "LCtrl"}, {0x01000022, "LWin"}, {0x01000023, "LAlt"}, {0x01000024, "CapsLock"}, {0x01000025, "NumLock"},
        {0x01000026, "ScrollLock"}, {0x01000055, "Menu"}, {0x01001103, "RAlt"},
    };
    return t.contains(v) ? Keys::fromName(t.value(v)) : 0;
}

QString icueButton(const QString &s) {
    const QString n = s.toLower();
    bool ok;
    const int v = n.toInt(&ok);
    if (ok) {  // as Qt numbers them: 1 left, 2 right, 4 middle, 8 back, 16 forward
        static const QHash<int, int> qt = {{1, 1}, {2, 2}, {4, 3}, {8, 4}, {16, 5}, {3, 3}, {5, 5}};
        return buttonName(qt.value(v));
    }
    if (n.contains(QLatin1String("left"))) return buttonName(1);
    if (n.contains(QLatin1String("right"))) return buttonName(2);
    if (n.contains(QLatin1String("middle"))) return buttonName(3);
    if (n.contains(QLatin1String("back")) || n.contains(QLatin1String("x1")) || n.contains(QLatin1String("4"))) return buttonName(4);
    if (n.contains(QLatin1String("forward")) || n.contains(QLatin1String("x2")) || n.contains(QLatin1String("5"))) return buttonName(5);
    return {};
}

void icueStep(const QString &type0, const Node &d, Cereal &c, Actions &out) {
    const QString type = type0.toLower();
    QString w;
    words(d, c, w);
    w = w.toLower();
    const bool release = w.contains(QLatin1String("release")), stroke = w.contains(QLatin1String("stroke")) || w.contains(QLatin1String("click")),
               press = !stroke && !release && w.contains(QLatin1String("press"));
    const int before = int(out.size());
    if (type.contains(QLatin1String("delay"))) {
        const bool random = field(d, "useRandom") == QLatin1String("true") || field(d, "useRandom") == QLatin1String("1");
        if (random) out.append(makeAction(QStringLiteral("delay"), {{"ms", field(d, "delayMin").toDouble()}, {"max", field(d, "delayMax").toDouble()}}));
        else out.append(makeAction(QStringLiteral("delay"), {{"ms", field(d, "delay").toDouble()}}));
    } else if (type.contains(QLatin1String("keyboard")) || type.contains(QLatin1String("key"))) {
        QVector<Keys::Code> keys;
        auto take = [&](const QString &s) {
            bool ok;
            const uint v = s.toUInt(&ok);
            if (const Keys::Code k = ok ? qtKey(v) : keyNamed(s)) keys << k;
        };
        if (const Node *ks = deep(d, "keys")) {
            for (const Node &k : ks->kids)
                if (k.kids.isEmpty() && k.name != QLatin1String("size")) take(k.text.trimmed());
                else if (!k.kids.isEmpty()) take(k.kids.first().text.trimmed());
            if (ks->kids.isEmpty()) take(ks->text.trimmed());
        } else if (const Node *k = deep(d, "key")) take(k->text.trimmed());
        if (!keys.isEmpty()) {
            if (press || release)
                for (Keys::Code k : keys) out.append(makeAction(release ? QStringLiteral("key.up") : QStringLiteral("key.down"), {{"key", Keys::name(k)}}));
            else {
                Keys::Combo combo;
                for (Keys::Code k : keys) {
                    if (Keys::modOf(k) && k != keys.last()) combo.mods |= Keys::modOf(k);
                    else combo.code = k;
                }
                out.append(makeAction(QStringLiteral("key.tap"), {{"keys", combo.toString()}}));
            }
        }
    } else if (type.contains(QLatin1String("button"))) {
        const QString b = icueButton(field(d, "button"));
        if (!b.isEmpty()) {
            if (release) out.append(makeAction(QStringLiteral("mouse.up"), {{"button", b}}));
            else if (press) out.append(makeAction(QStringLiteral("mouse.down"), {{"button", b}}));
            else out.append(makeAction(QStringLiteral("mouse.click"), {{"button", b}, {"times", w.contains(QLatin1String("double")) ? 2 : 1}}));
        }
    } else if (type.contains(QLatin1String("move"))) {
        const bool abs = field(d, "isAbsolute") == QLatin1String("true") || field(d, "isAbsolute") == QLatin1String("1");
        out.append(makeAction(QStringLiteral("mouse.move"), {{"x", field(d, "x").toInt()}, {"y", field(d, "y").toInt()}, {"rel", abs ? QStringLiteral("screen") : QStringLiteral("cursor")}}));
    } else if (type.contains(QLatin1String("scroll")) || type.contains(QLatin1String("wheel"))) {
        const int x = field(d, "x").toInt(), y = field(d, "y").toInt();
        const int v = y ? y : x;
        if (v) {
            const int n = qAbs(v) >= 120 ? qRound(qAbs(v) / 120.0) : qAbs(v);
            const QString dir = y ? (y > 0 ? QStringLiteral("up") : QStringLiteral("down")) : (x > 0 ? QStringLiteral("right") : QStringLiteral("left"));
            out.append(makeAction(QStringLiteral("mouse.scroll"), {{"dir", dir}, {"n", n}}));
        }
    } else if (type.contains(QLatin1String("text"))) {
        const QString t = field(d, "text");
        if (!t.isEmpty()) out.append(makeAction(QStringLiteral("text.type"), {{"text", textOf(t)}}));
    }
    if (out.size() == before) ++c.skipped;
}

void steps(const Node &n, QVector<const Node *> &out) {
    if (n.find("polymorphic_id")) {
        out.append(&n);
        return;
    }
    for (const Node &k : n.kids) steps(k, out);
}

QString nameNear(const QVector<const Node *> &path) {
    for (int i = int(path.size()) - 1; i >= 0; --i) {
        if (const Node *n = path[i]->find("name"); n && n->kids.isEmpty() && !n->text.trimmed().isEmpty()) return n->text.trimmed();
        if (const Node *b = path[i]->find("base"))
            if (const Node *n = deep(*b, "name", 2); n && n->kids.isEmpty() && !n->text.trimmed().isEmpty()) return n->text.trimmed();
    }
    return {};
}

void icueWalk(const Node &n, QVector<const Node *> &path, Cereal &c, QVector<Macro> &out) {
    if (n.name.compare(QLatin1String("events"), Qt::CaseInsensitive) == 0) {
        QVector<const Node *> items;
        for (const Node &k : n.kids) steps(k, items);
        Macro m;
        m.id = newId();
        m.name = nameNear(path);
        if (m.name.isEmpty()) m.name = QStringLiteral("iCUE macro %1").arg(out.size() + 1);
        for (const Node *s : std::as_const(items)) icueStep(c.type(*s), *dataOf(*s), c, m.actions);
        tidy(m.actions);
        if (!m.actions.isEmpty()) out.append(m);
        return;
    }
    path.append(&n);
    for (const Node &k : n.kids) icueWalk(k, path, c, out);
    path.removeLast();
}
}  // namespace

QVector<Macro> fromICue(const QByteArray &xml, QString *err) {
    if (xml.startsWith("PK")) {
        if (err) *err = QStringLiteral("This iCUE file is packed, which Keyrondo can't open yet. Export the profile again from iCUE, or send it to Keyrondo's makers.");
        return {};
    }
    QXmlStreamReader x(xml);
    if (!x.readNextStartElement()) {
        if (err) *err = QStringLiteral("This isn't an iCUE profile.");
        return {};
    }
    const Node root = readNode(x);
    if (x.hasError()) {
        if (err) *err = x.errorString();
        return {};
    }
    Cereal c;
    c.learn(root);
    QVector<Macro> out;
    QVector<const Node *> path;
    icueWalk(root, path, c, out);
    if (err) *err = out.isEmpty() ? QStringLiteral("No macro was found in this iCUE profile.") : c.skipped ? skippedNote(c.skipped) : QString();
    return out;
}

// --------------------------------------------------------------------------------------------- TinyTask
QVector<Macro> fromTinyTask(const QByteArray &rec, const QString &name, QString *err) {
    // No header: one record of 20 bytes per thing that happened, as Windows' journal hooks keep them:
    // the message, two numbers, the time (milliseconds since Windows started) and a window.
    const int n = int(rec.size() / 20);
    if (!n || rec.size() % 20) {
        if (err) *err = QStringLiteral("This isn't a TinyTask recording.");
        return {};
    }
    auto at = [&](int i, int f) { return qFromLittleEndian<quint32>(rec.constData() + i * 20 + f * 4); };
    QVector<Recorded> ev;
    QSet<Keys::Code> held;
    QPoint pointer(INT_MIN, INT_MIN);
    qint64 us = 0;
    quint32 prev = at(0, 3);
    int known = 0, wheels = 0;
    for (int i = 0; i < n; ++i) {
        const quint32 msg = at(i, 0), pl = at(i, 1), ph = at(i, 2), t = at(i, 3);
        if (t - prev < 0x7fffffffu) us += qint64(t - prev) * 1000;  // the clock can go round; never backwards
        prev = t;
        Recorded r;
        r.e.type = HookEvent::Key;
        r.e.us = us;
        switch (msg) {
        case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_KEYUP: case WM_SYSKEYUP: {
            ++known;
            const bool down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
            r.e.code = Keys::fromHook(pl & 0xff, (ph & 0x8000) || (pl & 0x10000));
            if (!r.e.code || (down && held.contains(r.e.code))) continue;  // a key held so long it repeats
            if (down) held.insert(r.e.code);
            else held.remove(r.e.code);
            r.e.down = down;
            ev.append(r);
            continue;
        }
        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK: case WM_XBUTTONDOWN: case WM_XBUTTONUP: case WM_XBUTTONDBLCLK: {
            ++known;
            const QPoint p{qint32(pl), qint32(ph)};
            if (msg == WM_MOUSEMOVE || p != pointer) {  // a click is where the pointer was moved to first
                Recorded mv;
                mv.e.type = HookEvent::Move;
                mv.e.us = us;
                mv.e.x = p.x();
                mv.e.y = p.y();
                ev.append(mv);
                pointer = p;
                if (msg == WM_MOUSEMOVE) continue;
            }
            int b = 0;
            bool down = true;
            switch (msg) {
            case WM_LBUTTONUP: down = false; [[fallthrough]];
            case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: b = Keys::LButton; break;
            case WM_RBUTTONUP: down = false; [[fallthrough]];
            case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: b = Keys::RButton; break;
            case WM_MBUTTONUP: down = false; [[fallthrough]];
            case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: b = Keys::MButton; break;
            case WM_XBUTTONUP: down = false; [[fallthrough]];
            default: b = (ph >> 16) == 2 ? Keys::XButton2 : Keys::XButton1; break;
            }
            r.e.code = Keys::mouse(b);
            r.e.down = down;
            r.e.x = p.x();
            r.e.y = p.y();
            ev.append(r);
            continue;
        }
        case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: {
            ++known;
            const qint16 d = qint16(ph >> 16);  // where Windows keeps the wheel's turn, as far as is known
            if (!d) {
                ++wheels;
                continue;
            }
            r.e.code = Keys::mouse(msg == WM_MOUSEWHEEL ? (d > 0 ? Keys::WheelUp : Keys::WheelDown) : (d > 0 ? Keys::WheelRight : Keys::WheelLeft));
            r.e.down = true;
            for (int k = qMax(1, qAbs(int(d)) / 120); k > 0; --k) ev.append(r);
            continue;
        }
        default: continue;
        }
    }
    if (known * 2 < n) {
        if (err) *err = QStringLiteral("This doesn't look like a TinyTask recording.");
        return {};
    }
    RecordOptions o;
    o.moves = RecordOptions::Path;  // the way it was moved, as TinyTask plays it
    o.delays = RecordOptions::Exact;
    o.simplify = true;
    Macro m;
    m.id = newId();
    m.name = name.isEmpty() ? QStringLiteral("TinyTask recording") : name;
    m.actions = Recorder::build(ev, o);
    if (m.actions.isEmpty()) {
        if (err) *err = QStringLiteral("This TinyTask recording is empty.");
        return {};
    }
    if (err) *err = wheels ? QStringLiteral("%1 turns of the mouse wheel couldn't be read and were left out.").arg(wheels) : QString();
    return {m};
}

// --------------------------------------------------------------------------------------------- AutoHotkey
static QString ahkKey(Keys::Code c) {
    static const QHash<QString, QString> n = {
        {"Esc", "Escape"}, {"LCtrl", "LControl"}, {"RCtrl", "RControl"}, {"PageUp", "PgUp"}, {"PageDown", "PgDn"}, {"Menu", "AppsKey"},
        {"NumDivide", "NumpadDiv"}, {"NumMultiply", "NumpadMult"}, {"NumMinus", "NumpadSub"}, {"NumPlus", "NumpadAdd"}, {"NumDot", "NumpadDot"}, {"NumEnter", "NumpadEnter"},
        {"VolumeMute", "Volume_Mute"}, {"VolumeUp", "Volume_Up"}, {"VolumeDown", "Volume_Down"}, {"MediaNext", "Media_Next"}, {"MediaPrev", "Media_Prev"}, {"MediaStop", "Media_Stop"}, {"MediaPlay", "Media_Play_Pause"},
        {"Backtick", "`"}, {"Minus", "-"}, {"Equals", "="}, {"LBracket", "["}, {"RBracket", "]"}, {"Backslash", "\\"}, {"Semicolon", ";"}, {"Quote", "'"}, {"Comma", ","}, {"Period", "."}, {"Slash", "/"},
    };
    const QString k = Keys::name(c);
    if (n.contains(k)) return n[k];
    if (k.size() == 4 && k.startsWith(QLatin1String("Num")) && k[3].isDigit()) return QStringLiteral("Numpad") + k[3];
    if (k.startsWith(QLatin1String("VK_"))) return QStringLiteral("vk") + k.mid(3, 2);
    return k.size() == 1 ? k.toLower() : k;
}

static QString quoted(QString s) {  // an AutoHotkey string
    return QLatin1Char('"') + s.replace(QLatin1Char('`'), QLatin1String("``")).replace(QLatin1Char('"'), QLatin1String("`\"")).replace(QLatin1Char('\n'), QLatin1String("`n")).replace(QLatin1Char('\t'), QLatin1String("`t")) + QLatin1Char('"');
}

static QString ahkButton(const QString &b) {
    return b == QLatin1String("RButton") ? QStringLiteral("Right") : b == QLatin1String("MButton") ? QStringLiteral("Middle") : b == QLatin1String("XButton1") ? QStringLiteral("X1") : b == QLatin1String("XButton2") ? QStringLiteral("X2") : QStringLiteral("Left");
}

static QString ahkCombo(const Keys::Combo &c) {
    QString s;
    if (c.mods & Keys::Ctrl) s += QLatin1Char('^');
    if (c.mods & Keys::Shift) s += QLatin1Char('+');
    if (c.mods & Keys::Alt) s += QLatin1Char('!');
    if (c.mods & Keys::Win) s += QLatin1Char('#');
    return s;
}

QString toAutoHotkey(const Macro &macro, int *skipped) {
    Macro m = macro;
    if (m.play.frames) {
        Frames::convert(m.actions, false, m.play.fps);
        Frames::convert(m.play, false, m.play.fps);
        m.play.frames = false;
    }
    QStringList out{QStringLiteral("#Requires AutoHotkey v2.0"), QStringLiteral("; %1 - exported from Keyrondo").arg(m.name), QStringLiteral("SetMouseDelay -1"), QStringLiteral("CoordMode \"Mouse\", \"Screen\""), QString()};
    int miss = 0;
    QString hot;
    for (const Trigger &t : m.triggers) {
        if (t.kind != QLatin1String("hotkey") || !t.on) continue;
        const Keys::Combo c = Keys::Combo::parse(t.p.value("keys").toString());
        if (!c.valid()) continue;
        hot = (t.p.value("block").toBool(true) ? QString() : QStringLiteral("~")) + ahkCombo(c) + (c.hold ? ahkKey(c.hold) + QStringLiteral(" & ") : QString()) + ahkKey(c.code);
        break;
    }
    out << (hot.isEmpty() ? QStringLiteral("F8::") : hot + QStringLiteral("::")) << QStringLiteral("{");
    const QVector<int> depth = depths(m.actions);
    const bool loop = m.play.mode == PlayMode::Count || m.play.mode == PlayMode::Toggle || m.play.mode == PlayMode::Hold;
    QString base = QStringLiteral("    ");
    if (m.play.mode == PlayMode::Count) out << base + QStringLiteral("Loop %1 {").arg(m.play.count);
    else if (m.play.mode == PlayMode::Hold) out << base + QStringLiteral("while GetKeyState(%1, \"P\") {").arg(quoted(hot.isEmpty() ? QStringLiteral("F8") : ahkKey(Keys::Combo::parse(m.triggers.isEmpty() ? QString() : m.triggers.first().p.value("keys").toString()).code)));
    else if (m.play.mode == PlayMode::Toggle) out << base + QStringLiteral("static on := false") << base + QStringLiteral("on := !on") << base + QStringLiteral("while on {");
    if (loop) base += QStringLiteral("    ");
    for (int i = 0; i < m.actions.size(); ++i) {
        const Action &a = m.actions[i];
        const QString ind = base + QString(depth[i] * 4, QLatin1Char(' '));
        const QJsonObject &p = a.p;
        QString line;
        if (a.type == QLatin1String("delay")) {
            const QString lo = D::n(p, "ms"), hi = D::n(p, "max");
            line = p.value("max").toDouble() > p.value("ms").toDouble() ? QStringLiteral("Sleep Random(%1, %2)").arg(lo, hi) : QStringLiteral("Sleep %1").arg(lo);
        } else if (a.type == QLatin1String("key.down") || a.type == QLatin1String("key.up")) {
            line = QStringLiteral("Send \"{%1 %2}\"").arg(ahkKey(Keys::fromName(p.value("key").toString())), a.type.mid(4));
        } else if (a.type == QLatin1String("key.tap")) {
            const Keys::Combo c = Keys::Combo::parse(p.value("keys").toString());
            const int n = qMax(1, p.value("times").toInt(1));
            line = QStringLiteral("Send \"%1{%2%3}\"").arg(ahkCombo(c), ahkKey(c.code), n > 1 ? QStringLiteral(" %1").arg(n) : QString());
        } else if (a.type == QLatin1String("text.type")) line = QStringLiteral("SendText ") + quoted(p.value("text").toString().replace(QLatin1String("{{"), QLatin1String("{")).replace(QLatin1String("}}"), QLatin1String("}")));
        else if (a.type == QLatin1String("mouse.down") || a.type == QLatin1String("mouse.up")) line = QStringLiteral("Click \"%1 %2\"").arg(ahkButton(p.value("button").toString()), a.type.endsWith(QLatin1String("down")) ? QStringLiteral("Down") : QStringLiteral("Up"));
        else if (a.type == QLatin1String("mouse.click")) {
            const QString at = p.value("at").toString() == QLatin1String("point") ? QStringLiteral("%1 %2 ").arg(D::n(p, "x"), D::n(p, "y")) : QString();
            if (!at.isEmpty() && p.value("rel").toString() == QLatin1String("window")) out << ind + QStringLiteral("CoordMode \"Mouse\", \"Window\"");
            line = QStringLiteral("Click \"%1%2 %3\"").arg(at, ahkButton(p.value("button").toString()), D::n(p, "times"));
        } else if (a.type == QLatin1String("mouse.move")) {
            line = p.value("rel").toString() == QLatin1String("cursor") ? QStringLiteral("MouseMove %1, %2, 0, \"R\"").arg(D::n(p, "x"), D::n(p, "y")) : QStringLiteral("MouseMove %1, %2, 0").arg(D::n(p, "x"), D::n(p, "y"));
        } else if (a.type == QLatin1String("mouse.turn")) line = QStringLiteral("DllCall(\"mouse_event\", \"UInt\", 1, \"Int\", %1, \"Int\", %2, \"UInt\", 0, \"UPtr\", 0)").arg(D::n(p, "x"), D::n(p, "y"));
        else if (a.type == QLatin1String("mouse.scroll")) {
            const QString d = p.value("dir").toString();
            line = QStringLiteral("Click \"Wheel%1 %2\"").arg(d.left(1).toUpper() + d.mid(1), D::n(p, "n"));
        } else if (a.type == QLatin1String("mouse.drag")) line = QStringLiteral("MouseClickDrag \"%1\", %2, %3, %4, %5").arg(ahkButton(p.value("button").toString()), D::n(p, "ax"), D::n(p, "ay"), D::n(p, "bx"), D::n(p, "by"));
        else if (a.type == QLatin1String("flow.repeat")) line = p.value("mode").toString() == QLatin1String("forever") ? QStringLiteral("Loop {") : QStringLiteral("Loop %1 {").arg(D::n(p, "n"));
        else if (a.type == QLatin1String("flow.group")) line = QStringLiteral("{  ; %1").arg(p.value("name").toString());
        else if (a.type == QLatin1String("flow.end")) line = QStringLiteral("}");
        else if (a.type == QLatin1String("flow.break")) line = QStringLiteral("break");
        else if (a.type == QLatin1String("flow.continue")) line = QStringLiteral("continue");
        else if (a.type == QLatin1String("flow.comment")) line = QStringLiteral("; ") + p.value("text").toString().simplified();
        else if (a.type == QLatin1String("run.open")) line = QStringLiteral("Run ") + quoted(p.value("path").toString() + (p.value("args").toString().isEmpty() ? QString() : QLatin1Char(' ') + p.value("args").toString()));
        else if (a.type == QLatin1String("win.focus")) line = QStringLiteral("WinActivate ") + quoted(p.value("win").toString().replace(QLatin1String("exe:"), QLatin1String("ahk_exe ")).replace(QLatin1String("class:"), QLatin1String("ahk_class ")));
        else if (a.type == QLatin1String("clip.set")) line = QStringLiteral("A_Clipboard := ") + quoted(p.value("text").toString());
        else if (a.type == QLatin1String("sys.message")) line = QStringLiteral("MsgBox ") + quoted(p.value("text").toString());
        else {
            const Def *d = actionDefs().find(a.type);
            if (d && d->block == Block::Open) line = QStringLiteral("{  ; not exported: ") + actionDefs().summary(a.type, p, nullptr);
            else line = QStringLiteral("; not exported: %1 - %2").arg(d ? d->name : a.type, actionDefs().summary(a.type, p, nullptr));
            ++miss;
        }
        out << ind + (a.on ? line : QStringLiteral("; ") + line);
    }
    if (loop) out << QStringLiteral("    }");
    out << QStringLiteral("}");
    if (skipped) *skipped = miss;
    return out.join(QLatin1Char('\n')) + QLatin1Char('\n');
}
}  // namespace Interchange
