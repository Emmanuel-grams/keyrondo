#include "core/keys.h"

#include <QHash>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace Keys {

struct Row {
    Code code;
    const char *name;
    const char *label;  // UTF-8; null: the same as the name
};

static constexpr Code K(quint32 v, bool var = false) { return make(Keyboard, v, var); }
static constexpr Code M(quint32 v) { return make(Mouse, v); }
static constexpr Code P(quint32 v) { return make(Pad, v); }

static const Row rows[] = {
    {K(VK_ESCAPE), "Esc", nullptr}, {K(VK_F1), "F1", nullptr}, {K(VK_F2), "F2", nullptr}, {K(VK_F3), "F3", nullptr},
    {K(VK_F4), "F4", nullptr}, {K(VK_F5), "F5", nullptr}, {K(VK_F6), "F6", nullptr}, {K(VK_F7), "F7", nullptr},
    {K(VK_F8), "F8", nullptr}, {K(VK_F9), "F9", nullptr}, {K(VK_F10), "F10", nullptr}, {K(VK_F11), "F11", nullptr},
    {K(VK_F12), "F12", nullptr}, {K(VK_F13), "F13", nullptr}, {K(VK_F14), "F14", nullptr}, {K(VK_F15), "F15", nullptr},
    {K(VK_F16), "F16", nullptr}, {K(VK_F17), "F17", nullptr}, {K(VK_F18), "F18", nullptr}, {K(VK_F19), "F19", nullptr},
    {K(VK_F20), "F20", nullptr}, {K(VK_F21), "F21", nullptr}, {K(VK_F22), "F22", nullptr}, {K(VK_F23), "F23", nullptr},
    {K(VK_F24), "F24", nullptr},
    {K(VK_SNAPSHOT), "PrintScreen", "PrtSc"}, {K(VK_SCROLL), "ScrollLock", "ScrLk"}, {K(VK_PAUSE), "Pause", nullptr},
    {K('1'), "1", nullptr}, {K('2'), "2", nullptr}, {K('3'), "3", nullptr}, {K('4'), "4", nullptr}, {K('5'), "5", nullptr},
    {K('6'), "6", nullptr}, {K('7'), "7", nullptr}, {K('8'), "8", nullptr}, {K('9'), "9", nullptr}, {K('0'), "0", nullptr},
    {K('A'), "A", nullptr}, {K('B'), "B", nullptr}, {K('C'), "C", nullptr}, {K('D'), "D", nullptr}, {K('E'), "E", nullptr},
    {K('F'), "F", nullptr}, {K('G'), "G", nullptr}, {K('H'), "H", nullptr}, {K('I'), "I", nullptr}, {K('J'), "J", nullptr},
    {K('K'), "K", nullptr}, {K('L'), "L", nullptr}, {K('M'), "M", nullptr}, {K('N'), "N", nullptr}, {K('O'), "O", nullptr},
    {K('P'), "P", nullptr}, {K('Q'), "Q", nullptr}, {K('R'), "R", nullptr}, {K('S'), "S", nullptr}, {K('T'), "T", nullptr},
    {K('U'), "U", nullptr}, {K('V'), "V", nullptr}, {K('W'), "W", nullptr}, {K('X'), "X", nullptr}, {K('Y'), "Y", nullptr},
    {K('Z'), "Z", nullptr},
    {K(VK_OEM_3), "Backtick", "`"}, {K(VK_OEM_MINUS), "Minus", "-"}, {K(VK_OEM_PLUS), "Equals", "="},
    {K(VK_BACK), "Backspace", "⌫"}, {K(VK_TAB), "Tab", nullptr}, {K(VK_OEM_4), "LBracket", "["},
    {K(VK_OEM_6), "RBracket", "]"}, {K(VK_OEM_5), "Backslash", "\\"}, {K(VK_CAPITAL), "CapsLock", "Caps"},
    {K(VK_OEM_1), "Semicolon", ";"}, {K(VK_OEM_7), "Quote", "'"}, {K(VK_RETURN), "Enter", "⏎"},
    {K(VK_OEM_COMMA), "Comma", ","}, {K(VK_OEM_PERIOD), "Period", "."}, {K(VK_OEM_2), "Slash", "/"},
    {K(VK_OEM_102), "Intl", "<>"}, {K(VK_SPACE), "Space", nullptr},
    {K(VK_LSHIFT), "LShift", "Shift"}, {K(VK_RSHIFT), "RShift", "Shift"}, {K(VK_LCONTROL), "LCtrl", "Ctrl"},
    {K(VK_RCONTROL), "RCtrl", "Ctrl"}, {K(VK_LMENU), "LAlt", "Alt"}, {K(VK_RMENU), "RAlt", "Alt"},
    {K(VK_LWIN), "LWin", "Win"}, {K(VK_RWIN), "RWin", "Win"}, {K(VK_APPS), "Menu", nullptr},
    {K(VK_INSERT), "Insert", "Ins"}, {K(VK_DELETE), "Delete", "Del"}, {K(VK_HOME), "Home", nullptr}, {K(VK_END), "End", nullptr},
    {K(VK_PRIOR), "PageUp", "PgUp"}, {K(VK_NEXT), "PageDown", "PgDn"}, {K(VK_UP), "Up", "↑"}, {K(VK_DOWN), "Down", "↓"},
    {K(VK_LEFT), "Left", "←"}, {K(VK_RIGHT), "Right", "→"},
    {K(VK_NUMLOCK), "NumLock", "Num"}, {K(VK_DIVIDE), "NumDivide", "/"}, {K(VK_MULTIPLY), "NumMultiply", "*"},
    {K(VK_SUBTRACT), "NumMinus", "-"}, {K(VK_ADD), "NumPlus", "+"}, {K(VK_DECIMAL), "NumDot", "."},
    {K(VK_RETURN, true), "NumEnter", "⏎"}, {K(VK_NUMPAD0), "Num0", "0"}, {K(VK_NUMPAD1), "Num1", "1"},
    {K(VK_NUMPAD2), "Num2", "2"}, {K(VK_NUMPAD3), "Num3", "3"}, {K(VK_NUMPAD4), "Num4", "4"}, {K(VK_NUMPAD5), "Num5", "5"},
    {K(VK_NUMPAD6), "Num6", "6"}, {K(VK_NUMPAD7), "Num7", "7"}, {K(VK_NUMPAD8), "Num8", "8"}, {K(VK_NUMPAD9), "Num9", "9"},
    {K(VK_INSERT, true), "NumInsert", "Ins"}, {K(VK_DELETE, true), "NumDelete", "Del"}, {K(VK_HOME, true), "NumHome", "Home"},
    {K(VK_END, true), "NumEnd", "End"}, {K(VK_PRIOR, true), "NumPageUp", "PgUp"}, {K(VK_NEXT, true), "NumPageDown", "PgDn"},
    {K(VK_UP, true), "NumUp", "↑"}, {K(VK_DOWN, true), "NumDown", "↓"}, {K(VK_LEFT, true), "NumLeft", "←"},
    {K(VK_RIGHT, true), "NumRight", "→"}, {K(VK_CLEAR), "NumClear", "Clear"},
    {K(VK_VOLUME_MUTE), "VolumeMute", "Mute"}, {K(VK_VOLUME_DOWN), "VolumeDown", "Vol-"}, {K(VK_VOLUME_UP), "VolumeUp", "Vol+"},
    {K(VK_MEDIA_NEXT_TRACK), "MediaNext", "Next"}, {K(VK_MEDIA_PREV_TRACK), "MediaPrev", "Prev"},
    {K(VK_MEDIA_STOP), "MediaStop", "Stop"}, {K(VK_MEDIA_PLAY_PAUSE), "MediaPlay", "Play"},
    {K(VK_BROWSER_BACK), "BrowserBack", nullptr}, {K(VK_BROWSER_FORWARD), "BrowserForward", nullptr},
    {K(VK_BROWSER_REFRESH), "BrowserRefresh", nullptr}, {K(VK_BROWSER_STOP), "BrowserStop", nullptr},
    {K(VK_BROWSER_SEARCH), "BrowserSearch", nullptr}, {K(VK_BROWSER_FAVORITES), "BrowserFavorites", nullptr},
    {K(VK_BROWSER_HOME), "BrowserHome", nullptr}, {K(VK_LAUNCH_MAIL), "LaunchMail", nullptr},
    {K(VK_LAUNCH_MEDIA_SELECT), "LaunchMedia", nullptr}, {K(VK_LAUNCH_APP1), "LaunchApp1", nullptr},
    {K(VK_LAUNCH_APP2), "LaunchApp2", nullptr}, {K(VK_SLEEP), "Sleep", nullptr},
    {M(LButton), "LButton", "LMB"}, {M(RButton), "RButton", "RMB"}, {M(MButton), "MButton", "MMB"},
    {M(XButton1), "XButton1", "M4"}, {M(XButton2), "XButton2", "M5"}, {M(WheelUp), "WheelUp", "Whl↑"},
    {M(WheelDown), "WheelDown", "Whl↓"}, {M(WheelLeft), "WheelLeft", "Whl←"}, {M(WheelRight), "WheelRight", "Whl→"},
    // the pad codes are 1 + Pads::Bit: XInput's button mask, then the triggers, what only some have, and the sticks' directions
    {P(1), "PadUp", "D↑"}, {P(2), "PadDown", "D↓"}, {P(3), "PadLeft", "D←"}, {P(4), "PadRight", "D→"},
    {P(5), "PadStart", "Start"}, {P(6), "PadBack", "Back"}, {P(7), "PadLS", "LS"}, {P(8), "PadRS", "RS"},
    {P(9), "PadLB", "LB"}, {P(10), "PadRB", "RB"}, {P(13), "PadA", "A"}, {P(14), "PadB", "B"}, {P(15), "PadX", "X"},
    {P(16), "PadY", "Y"}, {P(17), "PadLT", "LT"}, {P(18), "PadRT", "RT"},
    {P(11), "PadGuide", "Guide"}, {P(12), "PadShare", "Share"}, {P(19), "PadTouch", "Touchpad"}, {P(20), "PadMute", "Mute"},
    {P(21), "PadP1", "P1"}, {P(22), "PadP2", "P2"}, {P(23), "PadP3", "P3"}, {P(24), "PadP4", "P4"},
    {P(25), "PadLSUp", "LS↑"}, {P(26), "PadLSDown", "LS↓"}, {P(27), "PadLSLeft", "LS←"}, {P(28), "PadLSRight", "LS→"},
    {P(29), "PadRSUp", "RS↑"}, {P(30), "PadRSDown", "RS↓"}, {P(31), "PadRSLeft", "RS←"}, {P(32), "PadRSRight", "RS→"},
};

struct Tables {
    QHash<Code, const Row *> byCode;
    QHash<QString, Code> byName;
    QVector<Code> all;
    Tables() {
        for (const Row &r : rows) {
            byCode.insert(r.code, &r);
            byName.insert(QString::fromLatin1(r.name).toLower(), r.code);
            all.append(r.code);
        }
        const QPair<const char *, Code> alias[] = {
            {"ctrl", K(VK_LCONTROL)}, {"control", K(VK_LCONTROL)}, {"shift", K(VK_LSHIFT)}, {"alt", K(VK_LMENU)},
            {"win", K(VK_LWIN)}, {"altgr", K(VK_RMENU)}, {"escape", K(VK_ESCAPE)}, {"return", K(VK_RETURN)},
            {"del", K(VK_DELETE)}, {"ins", K(VK_INSERT)}, {"pgup", K(VK_PRIOR)}, {"pgdn", K(VK_NEXT)},
            {"lmb", M(LButton)}, {"rmb", M(RButton)}, {"mmb", M(MButton)}, {"left click", M(LButton)},
            {"-", K(VK_OEM_MINUS)}, {"=", K(VK_OEM_PLUS)}, {"`", K(VK_OEM_3)}, {"[", K(VK_OEM_4)}, {"]", K(VK_OEM_6)},
            {"\\", K(VK_OEM_5)}, {";", K(VK_OEM_1)}, {"'", K(VK_OEM_7)}, {",", K(VK_OEM_COMMA)}, {".", K(VK_OEM_PERIOD)},
            {"/", K(VK_OEM_2)}, {" ", K(VK_SPACE)},
        };
        for (const auto &a : alias) byName.insert(QString::fromLatin1(a.first), a.second);
    }
};
static const Tables &T() {
    static const Tables t;
    return t;
}

// keys whose extended flag tells the main block from the numpad
static bool isNav(quint32 v) {
    switch (v) {
    case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
    case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT: return true;
    default: return false;
    }
}

Code fromHook(quint32 v, bool ext) {
    if (v == VK_RETURN) return K(v, ext);
    if (isNav(v)) return K(v, !ext);
    if (v == VK_SHIFT) return K(VK_LSHIFT);
    if (v == VK_CONTROL) return K(ext ? VK_RCONTROL : VK_LCONTROL);
    if (v == VK_MENU) return K(ext ? VK_RMENU : VK_LMENU);
    return K(v);
}

bool extended(Code c) {
    if (kind(c) != Keyboard) return false;
    const quint32 v = vk(c);
    if (v == VK_RETURN) return variant(c);
    if (isNav(v)) return !variant(c);
    switch (v) {
    case VK_RCONTROL: case VK_RMENU: case VK_LWIN: case VK_RWIN: case VK_APPS: case VK_NUMLOCK: case VK_DIVIDE:
    case VK_SNAPSHOT: case VK_SLEEP: return true;
    default: return v >= VK_BROWSER_BACK && v <= VK_LAUNCH_APP2;
    }
}

QString name(Code c) {
    if (!c) return {};
    if (const Row *r = T().byCode.value(c)) return QString::fromLatin1(r->name);
    return QStringLiteral("VK_%1").arg(vk(c), 2, 16, QLatin1Char('0')).toUpper() + (variant(c) ? QStringLiteral("x") : QString());
}

QString label(Code c) {
    if (const Row *r = T().byCode.value(c)) return QString::fromUtf8(r->label ? r->label : r->name);
    return name(c);
}

Code fromName(const QString &n0) {
    const QString n = n0.size() > 1 ? n0.trimmed().toLower() : n0.toLower();
    if (const Code c = T().byName.value(n)) return c;
    if (n.startsWith(QLatin1String("vk_"))) {
        const bool var = n.endsWith(QLatin1Char('x'));
        bool ok = false;
        const uint v = n.mid(3, 2).toUInt(&ok, 16);
        if (ok && v) return K(v, var);
    }
    return 0;
}

quint8 modOf(Code c) {
    if (kind(c) != Keyboard) return 0;
    switch (vk(c)) {
    case VK_LCONTROL: case VK_RCONTROL: case VK_CONTROL: return Ctrl;
    case VK_LSHIFT: case VK_RSHIFT: case VK_SHIFT: return Shift;
    case VK_LMENU: case VK_RMENU: case VK_MENU: return Alt;
    case VK_LWIN: case VK_RWIN: return Win;
    default: return 0;
    }
}

const QVector<Code> &all() { return T().all; }

Code forChar(QChar ch) {
    const SHORT r = VkKeyScanW(ch.unicode());
    return r == -1 ? 0 : K(r & 0xff);
}

QString modsText(quint8 m) {
    QString s;
    if (m & Ctrl) s += QLatin1String("Ctrl+");
    if (m & Shift) s += QLatin1String("Shift+");
    if (m & Alt) s += QLatin1String("Alt+");
    if (m & Win) s += QLatin1String("Win+");
    return s;
}

QString Combo::toString() const {
    if (!code) return {};
    QString s = modsText(mods);
    if (hold) s += name(hold) + QLatin1String(" & ");
    return s + name(code);
}

Combo Combo::parse(const QString &in) {
    Combo c;
    QString s = in.trimmed();
    for (;;) {  // modifiers first; a lone "+" at the end can't be mistaken for one
        static const QPair<QLatin1String, quint8> m[] = {{QLatin1String("ctrl+"), Ctrl}, {QLatin1String("shift+"), Shift},
                                                         {QLatin1String("alt+"), Alt}, {QLatin1String("win+"), Win}};
        bool hit = false;
        for (const auto &x : m)
            if (s.startsWith(x.first, Qt::CaseInsensitive)) {
                c.mods |= x.second;
                s = s.mid(x.first.size()).trimmed();
                hit = true;
            }
        if (!hit) break;
    }
    const int amp = s.indexOf(QLatin1String(" & "));
    if (amp > 0) {
        c.hold = fromName(s.left(amp));
        s = s.mid(amp + 3);
    }
    c.code = fromName(s.trimmed());
    if (!c.code) c.mods = 0, c.hold = 0;
    return c;
}

QVector<Code> Combo::modCodes() const {
    QVector<Code> v;
    if (mods & Ctrl) v << K(VK_LCONTROL);
    if (mods & Shift) v << K(VK_LSHIFT);
    if (mods & Alt) v << K(VK_LMENU);
    if (mods & Win) v << K(VK_LWIN);
    return v;
}
}  // namespace Keys
