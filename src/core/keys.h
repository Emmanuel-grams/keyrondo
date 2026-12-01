// Names and codes for everything that can be pressed: keys, mouse buttons, wheel directions, gamepad buttons.
#pragma once
#include <QString>
#include <QStringList>
#include <QVector>

namespace Keys {

// code = kind << 16 | variant << 8 | virtual key
// variant 1 tells apart keys that share a virtual key: the numpad's Enter, and its arrows when NumLock is off
using Code = quint32;
enum Kind : quint32 { Keyboard = 0, Mouse = 1, Pad = 2 };
enum Mod : quint8 { Ctrl = 1, Shift = 2, Alt = 4, Win = 8 };
enum MouseCode : quint32 { LButton = 1, RButton, MButton, XButton1, XButton2, WheelUp, WheelDown, WheelLeft, WheelRight };

constexpr Code make(quint32 kind, quint32 vk, bool variant = false) { return kind << 16 | quint32(variant) << 8 | (vk & 0xff); }
constexpr Code mouse(quint32 m) { return make(Mouse, m); }
constexpr quint32 kind(Code c) { return c >> 16; }
constexpr quint8 vk(Code c) { return c & 0xff; }
constexpr bool variant(Code c) { return c & 0x100; }
constexpr bool isWheel(Code c) { return kind(c) == Mouse && vk(c) >= WheelUp; }

// From a low-level keyboard hook's virtual key and extended flag.
Code fromHook(quint32 vk, bool extended);
// Whether SendInput needs the extended flag for this key.
bool extended(Code c);

QString name(Code c);             // stable, used in files: "A", "LCtrl", "NumEnter", "WheelUp"
QString label(Code c);            // short, for key caps: "Ctrl", "⏎", "↑"
Code fromName(const QString &n);  // 0 when unknown
quint8 modOf(Code c);             // which modifier this key is, or 0
const QVector<Code> &all();
Code forChar(QChar ch);           // the key that types this character (without modifiers), or 0

struct Combo {
    quint8 mods = 0;
    Code code = 0;
    Code hold = 0;  // "CapsLock & J": another key that has to be held
    bool valid() const { return code != 0; }
    QString toString() const;
    static Combo parse(const QString &s);
    QVector<Code> modCodes() const;
    bool operator==(const Combo &o) const { return mods == o.mods && code == o.code && hold == o.hold; }
};
QString modsText(quint8 mods);
}  // namespace Keys
