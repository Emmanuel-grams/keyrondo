#include "core/frames.h"
#include "core/interchange.h"

#include <QXmlStreamReader>

#include "core/defs.h"
#include "core/schema.h"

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
