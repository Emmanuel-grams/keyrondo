#include "core/pad.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Pads {

Type typeOf(quint16 vid, quint16 pid) {
    if (vid == 0x045E) {
        switch (pid) {
        case 0x028E: case 0x028F: case 0x0719: case 0x0291: case 0x02A1: return Type::Xbox360;
        case 0x02E3: case 0x0B00: case 0x0B05: case 0x0B22: return Type::XboxElite;
        case 0x0B12: case 0x0B13: return Type::XboxSeries;
        case 0x02D1: case 0x02DD: case 0x02E0: case 0x02EA: case 0x02FD: case 0x02FF: case 0x0B20: case 0x0B0A: case 0x0B0C: return Type::XboxOne;
        default: return Type::Generic;
        }
    }
    if (vid == 0x054C) {
        switch (pid) {
        case 0x0268: return Type::Ps3;
        case 0x05C4: case 0x09CC: case 0x0BA0: return Type::Ps4;  // the last one is Sony's wireless adapter
        case 0x0CE6: return Type::Ps5;
        case 0x0DF2: return Type::Ps5Edge;
        default: return Type::Generic;
        }
    }
    if (vid == 0x057E) {
        switch (pid) {
        case 0x2006: return Type::JoyConL;
        case 0x2007: return Type::JoyConR;
        case 0x2009: return Type::SwitchPro;
        case 0x0337: return Type::GameCube;        // Nintendo's adapter
        case 0x2073: return Type::GameCubeSwitch;  // the one for the Switch 2
        default: return Type::Generic;
        }
    }
    if (vid == 0x0079 && (pid == 0x1843 || pid == 0x1844 || pid == 0x1846)) return Type::GameCube;  // Mayflash's adapter and others
    if (vid == 0x1A34 && pid == 0xF705) return Type::GameCube;                                      // HuiJia's
    if (vid == 0x18D1 && pid == 0x9400) return Type::Stadia;
    return Type::Generic;
}

Type typeOfName(const QString &name) {
    const QString n = name.toLower();
    const auto says = [&](const char *w) { return n.contains(QLatin1String(w)); };
    if (says("gamecube") || says("game cube") || says("wavebird")) return says("switch") || says("powera") || says("power a") || says("hori") ? Type::GameCubeSwitch : Type::GameCube;
    const std::pair<const char *, Type> words[] = {{"dualsense edge", Type::Ps5Edge}, {"dualsense", Type::Ps5}, {"playstation 5", Type::Ps5}, {"ps5", Type::Ps5}, {"dualshock 4", Type::Ps4}, {"dualshock4", Type::Ps4}, {"playstation 4", Type::Ps4}, {"ps4", Type::Ps4},
                                                   {"dualshock 3", Type::Ps3}, {"sixaxis", Type::Ps3}, {"playstation(r)3", Type::Ps3}, {"playstation 3", Type::Ps3}, {"ps3", Type::Ps3}, {"joy-con (l", Type::JoyConL}, {"joy-con (r", Type::JoyConR},
                                                   {"joy-con l", Type::JoyConL}, {"joy-con r", Type::JoyConR}, {"pro controller", Type::SwitchPro}, {"switch", Type::SwitchPro}, {"stadia", Type::Stadia}, {"xbox 360", Type::Xbox360}, {"xbox360", Type::Xbox360},
                                                   {"xbox elite", Type::XboxElite}, {"elite series", Type::XboxElite}, {"xbox series", Type::XboxSeries}, {"series x", Type::XboxSeries}, {"xbox", Type::XboxOne}};
    for (const auto &w : words)
        if (n.contains(QLatin1String(w.first))) return w.second;
    return Type::Unknown;
}

static const std::pair<Type, const char *> KEYS[] = {{Type::Xbox360, "xbox360"}, {Type::XboxOne, "xboxone"}, {Type::XboxSeries, "xboxseries"}, {Type::XboxElite, "xboxelite"}, {Type::Ps3, "ps3"}, {Type::Ps4, "ps4"}, {Type::Ps5, "ps5"}, {Type::Ps5Edge, "ps5edge"},
                                                     {Type::SwitchPro, "switchpro"}, {Type::JoyConL, "joyconl"}, {Type::JoyConR, "joyconr"}, {Type::GameCube, "gamecube"}, {Type::GameCubeSwitch, "gamecubeswitch"}, {Type::Stadia, "stadia"}, {Type::Generic, "plain"}};

QString typeKey(Type t) {
    for (const auto &k : KEYS)
        if (k.first == t) return QLatin1String(k.second);
    return {};
}

Type typeFromKey(const QString &key) {
    for (const auto &k : KEYS)
        if (key == QLatin1String(k.second)) return k.first;
    return Type::Unknown;
}

QString typeName(Type t) {
    switch (t) {
    case Type::Xbox360: return QStringLiteral("Xbox 360 controller");
    case Type::XboxOne: return QStringLiteral("Xbox One controller");
    case Type::XboxSeries: return QStringLiteral("Xbox Series X|S controller");
    case Type::XboxElite: return QStringLiteral("Xbox Elite controller");
    case Type::Ps3: return QStringLiteral("PlayStation 3 controller");
    case Type::Ps4: return QStringLiteral("PlayStation 4 controller");
    case Type::Ps5: return QStringLiteral("PlayStation 5 controller");
    case Type::Ps5Edge: return QStringLiteral("PlayStation 5 Edge controller");
    case Type::SwitchPro: return QStringLiteral("Switch Pro controller");
    case Type::JoyConL: return QStringLiteral("Joy-Con (left)");
    case Type::JoyConR: return QStringLiteral("Joy-Con (right)");
    case Type::GameCube: return QStringLiteral("GameCube controller");
    case Type::GameCubeSwitch: return QStringLiteral("GameCube controller for Switch");
    case Type::Stadia: return QStringLiteral("Stadia controller");
    default: return QStringLiteral("Controller");
    }
}

bool playstation(Type t) { return t == Type::Ps3 || t == Type::Ps4 || t == Type::Ps5 || t == Type::Ps5Edge; }
bool nintendo(Type t) { return t == Type::SwitchPro || t == Type::JoyConL || t == Type::JoyConR; }
bool digitalTriggers(Type t) { return nintendo(t) || t == Type::GameCubeSwitch; }
bool gameCube(Type t) { return t == Type::GameCube || t == Type::GameCubeSwitch; }

quint32 asShown(Type read, bool xinput, Type as, quint32 bits) {
    // a Switch controller's buttons are named by where they are, these by what they say
    if (!gameCube(as) || xinput || !(nintendo(read) || read == Type::Generic || read == Type::Unknown)) return bits;
    const auto swapped = [](quint32 v, int a, int b) {
        const quint32 x = (v >> a ^ v >> b) & 1;
        return v ^ (x << a | x << b);
    };
    return swapped(swapped(bits, A, B), X, Y);
}

QString label(Type t, int b) {
    const bool ps = playstation(t), n = nintendo(t);
    if (t == Type::JoyConL)
        switch (b) {  // only its own half
        case A: case B: case X: case Y: case RB: case RT: case RS: case Start: case Guide: case RSUp: case RSDown: case RSLeft: case RSRight: return {};
        default: break;
        }
    if (t == Type::JoyConR)
        switch (b) {
        case Up: case Down: case Left: case Right: case LB: case LT: case LS: case Back: case Share: case LSUp: case LSDown: case LSLeft: case LSRight: return {};
        default: break;
        }
    if (gameCube(t)) {
        const bool sw = t == Type::GameCubeSwitch;
        switch (b) {
        case A: return QStringLiteral("A");
        case B: return QStringLiteral("B");
        case X: return QStringLiteral("X");
        case Y: return QStringLiteral("Y");
        case LB: return sw ? QStringLiteral("L") : QString();
        case RB: return sw ? QStringLiteral("R") : QStringLiteral("Z");
        case LT: return sw ? QStringLiteral("ZL") : QStringLiteral("L");
        case RT: return sw ? QStringLiteral("ZR") : QStringLiteral("R");
        case LS: case RS: return sw ? (b == LS ? QStringLiteral("LS") : QStringLiteral("RS")) : QString();
        case Start: return sw ? QStringLiteral("+") : QStringLiteral("Start");
        case Back: return sw ? QStringLiteral("−") : QString();
        case Guide: return sw ? QStringLiteral("Home") : QString();
        case Share: return sw ? QStringLiteral("Capture") : QString();
        case RSUp: return QStringLiteral("C-stick ↑");
        case RSDown: return QStringLiteral("C-stick ↓");
        case RSLeft: return QStringLiteral("C-stick ←");
        case RSRight: return QStringLiteral("C-stick →");
        default: break;
        }
    }
    switch (b) {
    case Up: return QStringLiteral("↑");
    case Down: return QStringLiteral("↓");
    case Left: return QStringLiteral("←");
    case Right: return QStringLiteral("→");
    case A: return ps ? QStringLiteral("✕") : n ? QStringLiteral("B") : QStringLiteral("A");
    case B: return ps ? QStringLiteral("○") : n ? QStringLiteral("A") : QStringLiteral("B");
    case X: return ps ? QStringLiteral("□") : n ? QStringLiteral("Y") : QStringLiteral("X");
    case Y: return ps ? QStringLiteral("△") : n ? QStringLiteral("X") : QStringLiteral("Y");
    case LB: return ps ? QStringLiteral("L1") : n ? QStringLiteral("L") : QStringLiteral("LB");
    case RB: return ps ? QStringLiteral("R1") : n ? QStringLiteral("R") : QStringLiteral("RB");
    case LT: return ps ? QStringLiteral("L2") : n ? QStringLiteral("ZL") : QStringLiteral("LT");
    case RT: return ps ? QStringLiteral("R2") : n ? QStringLiteral("ZR") : QStringLiteral("RT");
    case LS: return ps ? QStringLiteral("L3") : QStringLiteral("LS");
    case RS: return ps ? QStringLiteral("R3") : QStringLiteral("RS");
    case Start: return t == Type::Ps3 || t == Type::Xbox360 ? QStringLiteral("Start") : ps ? QStringLiteral("Options") : n ? QStringLiteral("+") : t == Type::Generic || t == Type::Unknown ? QStringLiteral("Start") : QStringLiteral("Menu");
    case Back:
        switch (t) {
        case Type::Ps3: return QStringLiteral("Select");
        case Type::Ps4: return QStringLiteral("Share");
        case Type::Ps5: case Type::Ps5Edge: return QStringLiteral("Create");
        case Type::Xbox360: case Type::Generic: case Type::Unknown: return QStringLiteral("Back");
        case Type::Stadia: return QStringLiteral("Options");
        default: return n ? QStringLiteral("−") : QStringLiteral("View");
        }
    case Guide: return ps ? QStringLiteral("PS") : n ? QStringLiteral("Home") : t == Type::Stadia ? QStringLiteral("Stadia") : t == Type::Generic || t == Type::Unknown ? QStringLiteral("Guide") : QStringLiteral("Xbox");
    case Share: return n ? QStringLiteral("Capture") : t == Type::Stadia ? QStringLiteral("Capture") : QString();  // XInput doesn't tell about Xbox's
    case Touch: return t == Type::Ps4 || t == Type::Ps5 || t == Type::Ps5Edge ? QStringLiteral("Touchpad") : QString();
    case Mute: return t == Type::Ps5 || t == Type::Ps5Edge ? QStringLiteral("Mute") : QString();
    case P1: return t == Type::Ps5Edge ? QStringLiteral("Fn left") : t == Type::JoyConL || t == Type::JoyConR ? QStringLiteral("SL") : QString();
    case P2: return t == Type::Ps5Edge ? QStringLiteral("Fn right") : t == Type::JoyConL || t == Type::JoyConR ? QStringLiteral("SR") : QString();
    case P3: return t == Type::Ps5Edge ? QStringLiteral("Back left") : QString();
    case P4: return t == Type::Ps5Edge ? QStringLiteral("Back right") : QString();
    case LSUp: return QStringLiteral("Left stick ↑");
    case LSDown: return QStringLiteral("Left stick ↓");
    case LSLeft: return QStringLiteral("Left stick ←");
    case LSRight: return QStringLiteral("Left stick →");
    case RSUp: return QStringLiteral("Right stick ↑");
    case RSDown: return QStringLiteral("Right stick ↓");
    case RSLeft: return QStringLiteral("Right stick ←");
    case RSRight: return QStringLiteral("Right stick →");
    default: return {};
    }
}

quint32 hatBits(int h) {
    static const quint32 v[] = {bit(Up), bit(Up) | bit(Right), bit(Right), bit(Down) | bit(Right), bit(Down), bit(Down) | bit(Left), bit(Left), bit(Up) | bit(Left)};
    return h >= 0 && h < 8 ? v[h] : 0;
}

static double stick8(quint8 v) { return v >= 128 ? (v - 128) / 127.0 : (v - 128) / 128.0; }

static quint32 pick(quint32 v, std::initializer_list<std::pair<quint32, int>> m) {
    quint32 r = 0;
    for (const auto &x : m)
        if (v & x.first) r |= bit(x.second);
    return r;
}

static constexpr std::initializer_list<std::pair<quint32, int>> psFace = {{0x10, X}, {0x20, A}, {0x40, B}, {0x80, Y}};
static constexpr std::initializer_list<std::pair<quint32, int>> psMore = {{0x01, LB}, {0x02, RB}, {0x04, LT}, {0x08, RT}, {0x10, Back}, {0x20, Start}, {0x40, LS}, {0x80, RS}};

bool parsePs3(const quint8 *d, int n, State *s) {
    if (n < 20 || d[0] != 0x01 || d[1] == 0xFF) return false;
    State x;
    x.buttons = pick(d[2], {{0x01, Back}, {0x02, LS}, {0x04, RS}, {0x08, Start}, {0x10, Up}, {0x20, Right}, {0x40, Down}, {0x80, Left}}) |
                pick(d[3], {{0x01, LT}, {0x02, RT}, {0x04, LB}, {0x08, RB}, {0x10, Y}, {0x20, B}, {0x40, A}, {0x80, X}}) | pick(d[4], {{0x01, Guide}});
    x.buttons &= ~(bit(LT) | bit(RT));
    x.lx = stick8(d[6]), x.ly = -stick8(d[7]), x.rx = stick8(d[8]), x.ry = -stick8(d[9]);
    x.lt = d[18] / 255.0, x.rt = d[19] / 255.0;
    if (n > 30) {
        static const int level[] = {0, 1, 25, 50, 75, 100};
        x.battery = level[qMin<int>(d[30], 5)];
        x.charging = d[30] == 0xEE;
    }
    *s = x;
    return true;
}

// From the left stick on; shared by the PlayStation 4's reports and the short one of the 5 over Bluetooth.
// Not tried with a real controller: the sizes are those others use for these controllers.
static double i16(const quint8 *d) { return double(qint16(quint16(d[0] | d[1] << 8))); }
static void gyroPs(const quint8 *g, State *x) {
    constexpr double perDegree = 16.0;
    x->gyro = true;
    x->pitch = i16(g) / perDegree, x->yaw = i16(g + 2) / perDegree, x->roll = i16(g + 4) / perDegree;
}

static State ps4Body(const quint8 *d) {
    State x;
    x.lx = stick8(d[0]), x.ly = -stick8(d[1]), x.rx = stick8(d[2]), x.ry = -stick8(d[3]);
    x.buttons = hatBits(d[4] & 15) | pick(d[4], psFace) | pick(d[5], psMore) | pick(d[6], {{0x01, Guide}, {0x02, Touch}});
    x.buttons &= ~(bit(LT) | bit(RT));
    x.lt = d[7] / 255.0, x.rt = d[8] / 255.0;
    return x;
}

bool parsePs4(const quint8 *d, int n, State *s) {
    int at = 1;  // of the left stick
    if (n >= 10 && d[0] == 0x01) at = 1;
    else if (n >= 34 && d[0] == 0x11) at = 3;
    else return false;
    State x = ps4Body(d + at);
    if (n >= at + 18) gyroPs(d + at + 12, &x);
    if (n > at + 29 && (at == 3 || n >= 32)) {
        const quint8 p = d[at + 29];
        x.charging = p & 0x10;
        x.battery = qBound(0, (p & 15) * (p & 0x10 ? 9 : 12), 100);
    }
    *s = x;
    return true;
}

bool parsePs5(const quint8 *d, int n, int len, State *s) {
    int at = 0;
    if (n >= 10 && d[0] == 0x01 && (n < 50 || len == 78)) {  // over Bluetooth, until a program asks for more
        *s = ps4Body(d + 1);
        return true;
    }
    if (n >= 54 && d[0] == 0x01) at = 1;
    else if (n >= 55 && d[0] == 0x31) at = 2;
    else return false;
    const quint8 *p = d + at;
    State x;
    x.lx = stick8(p[0]), x.ly = -stick8(p[1]), x.rx = stick8(p[2]), x.ry = -stick8(p[3]);
    x.lt = p[4] / 255.0, x.rt = p[5] / 255.0;
    x.buttons = hatBits(p[7] & 15) | pick(p[7], psFace) | pick(p[8], psMore) | pick(p[9], {{0x01, Guide}, {0x02, Touch}, {0x04, Mute}, {0x10, P1}, {0x20, P2}, {0x40, P3}, {0x80, P4}});
    x.buttons &= ~(bit(LT) | bit(RT));
    gyroPs(p + 15, &x);
    const int level = p[52] & 15, how = p[52] >> 4;
    x.battery = how == 2 ? 100 : how > 2 ? -1 : qMin(100, level * 10 + 5);
    x.charging = how == 1;
    *s = x;
    return true;
}

double Range::put(int v) {
    if (m_mid < 0) m_mid = std::abs(v - 2048) < 350 ? v : 2048;  // it rests when it's first seen
    const int d = v - m_mid;
    m_reach = qBound(1250, qMax(m_reach, std::abs(d)), 2048);
    return qBound(-1.0, double(d) / m_reach, 1.0);
}

bool parseSwitch(Type t, const quint8 *d, int n, SwitchSticks *c, State *s) {
    State x;
    if (n >= 12 && (d[0] == 0x30 || d[0] == 0x31 || d[0] == 0x21)) {
        x.buttons = pick(d[3], {{0x01, X}, {0x02, Y}, {0x04, A}, {0x08, B}, {0x40, RB}, {0x80, RT}}) | pick(d[4], {{0x01, Back}, {0x02, Start}, {0x04, RS}, {0x08, LS}, {0x10, Guide}, {0x20, Share}}) |
                    pick(d[5], {{0x01, Down}, {0x02, Up}, {0x04, Right}, {0x08, Left}, {0x40, LB}, {0x80, LT}});
        if (t == Type::JoyConL) x.buttons |= pick(d[5], {{0x20, P1}, {0x10, P2}});
        if (t == Type::JoyConR) x.buttons |= pick(d[3], {{0x20, P1}, {0x10, P2}});
        if (t != Type::JoyConR) x.lx = c->lx.put(d[6] | (d[7] & 15) << 8), x.ly = c->ly.put(d[7] >> 4 | d[8] << 4);
        if (t != Type::JoyConL) x.rx = c->rx.put(d[9] | (d[10] & 15) << 8), x.ry = c->ry.put(d[10] >> 4 | d[11] << 4);
        x.battery = qMin(4, d[2] >> 5) * 25;
        x.charging = d[2] & 0x10;
        if (d[0] == 0x30 && n >= 25) {  // the first of three samples
            constexpr double perDegree = 14.3;
            x.gyro = true;
            x.roll = i16(d + 19) / perDegree, x.pitch = i16(d + 21) / perDegree, x.yaw = i16(d + 23) / perDegree;
        }
    } else if (n >= 12 && d[0] == 0x3F) {  // over Bluetooth, until a program asks for more; the Joy-Cons' sticks are directions only
        if (t == Type::SwitchPro) {
            x.buttons = pick(d[1], {{0x01, A}, {0x02, B}, {0x04, X}, {0x08, Y}, {0x10, LB}, {0x20, RB}, {0x40, LT}, {0x80, RT}}) | hatBits(d[3] & 15);
            const auto axis = [&](int i) { return qBound(-1.0, ((d[i] | d[i + 1] << 8) - 32768) / 32767.0, 1.0); };
            x.lx = axis(4), x.ly = -axis(6), x.rx = axis(8), x.ry = -axis(10);
            x.buttons |= pick(d[2], {{0x01, Back}, {0x02, Start}, {0x04, LS}, {0x08, RS}, {0x10, Guide}, {0x20, Share}});
        } else {
            const bool l = t == Type::JoyConL;
            x.buttons = l ? pick(d[1], {{0x01, Left}, {0x02, Down}, {0x04, Up}, {0x08, Right}}) : pick(d[1], {{0x01, B}, {0x02, Y}, {0x04, A}, {0x08, X}});
            x.buttons |= pick(d[1], {{0x10, P1}, {0x20, P2}}) | pick(d[2], {{0x01, Back}, {0x02, Start}, {0x04, LS}, {0x08, RS}, {0x10, Guide}, {0x20, Share}, {0x40, l ? LB : RB}, {0x80, l ? LT : RT}});
            const quint32 h = hatBits(d[3] & 15);  // it's held on its side: turned back
            const double dx = (h & bit(Right) ? 1 : 0) - (h & bit(Left) ? 1 : 0), dy = (h & bit(Up) ? 1 : 0) - (h & bit(Down) ? 1 : 0);
            if (l) x.lx = -dy, x.ly = dx;
            else x.rx = dy, x.ry = -dx;
        }
    } else return false;
    x.lt = x.buttons & bit(LT) ? 1 : 0;
    x.rt = x.buttons & bit(RT) ? 1 : 0;
    x.buttons &= ~(bit(LT) | bit(RT));
    *s = x;
    return true;
}

Described::Described() { x = y = z = rx = ry = rz = brake = gas = std::numeric_limits<double>::quiet_NaN(); }

State fromDescribed(Type t, quint16 vid, const Described &d, quint16 pid) {
    State s;
    s.raw = d.buttons;
    if (t == Type::GameCube && (vid == 0x0079 || vid == 0x1A34)) {  // an adapter in PC mode; as SDL reads them
        const auto v = [](double a) { return std::isnan(a) ? 0.0 : qBound(-1.0, a, 1.0); };
        const double back = pid == 0x1843 ? -1 : 1;  // the first ones' C-stick is the other way round
        s.lx = v(d.x), s.ly = v(d.y);
        s.rx = back * v(d.rz), s.ry = back * v(d.z);
        // triggers rest a little above nothing
        const auto trig = [&](double a) { return std::isnan(a) ? 0.0 : qBound(0.0, ((v(a) + 1) / 2 - 0.16) / 0.68, 1.0); };
        s.lt = trig(d.rx), s.rt = trig(d.ry);
        static const int mayflash[] = {X, A, B, Y, LT, RT, -1, RB, -1, Start, -1, -1, Up, Right, Down, Left}, huijia[] = {B, A, X, Y, LT, RT, -1, RB, -1, Start, -1, -1, Up, Right, Down, Left};
        const int *map = vid == 0x1A34 ? huijia : mayflash;
        s.buttons = hatBits(d.hat);
        for (int i = 0; i < 16; ++i)
            if ((d.buttons & (1u << i)) && map[i] >= 0) s.buttons |= bit(map[i]);
        if (s.buttons & bit(LT)) s.lt = 1;  // pressed right down
        if (s.buttons & bit(RT)) s.rt = 1;
        s.buttons &= ~(bit(LT) | bit(RT));
        return s;
    }
    const auto v = [](double a) { return std::isnan(a) ? 0.0 : qBound(-1.0, a, 1.0); };
    const auto trig = [&](double a) { return (v(a) + 1) / 2; };
    const bool pedals = !std::isnan(d.brake) || !std::isnan(d.gas);
    s.lx = v(d.x), s.ly = -v(d.y);
    const bool nine = !std::isnan(d.rx) && !std::isnan(d.ry) && !pedals && !std::isnan(d.z) && !std::isnan(d.rz);
    if (nine) s.rx = v(d.rx), s.ry = -v(d.ry), s.lt = trig(d.z), s.rt = trig(d.rz);  // right stick on Rx and Ry, triggers on Z and Rz
    else if (!std::isnan(d.z) || !std::isnan(d.rz)) s.rx = v(d.z), s.ry = -v(d.rz);
    else s.rx = v(d.rx), s.ry = -v(d.ry);
    if (pedals) s.lt = trig(d.brake), s.rt = trig(d.gas);
    s.buttons = hatBits(d.hat);
    // the numbers as they're used with Android, which Stadia, 8BitDo and others follow; and the older order of PC controllers
    const bool android = t == Type::Stadia || pedals || d.count >= 15 || vid == 0x2DC8;
    static const int newer[] = {A, B, -1, X, Y, -1, LB, RB, LT, RT, Back, Start, Guide, LS, RS, -1, -1, Share};
    static const int older[] = {X, A, B, Y, LB, RB, LT, RT, Back, Start, LS, RS, Guide, Share};
    const int *map = android ? newer : older, many = android ? 18 : 14;
    for (int i = 0; i < 32 && i < many; ++i)
        if ((d.buttons & (1u << i)) && map[i] >= 0) s.buttons |= bit(map[i]);
    if ((s.buttons & bit(LT)) && s.lt <= 0) s.lt = 1;
    if ((s.buttons & bit(RT)) && s.rt <= 0) s.rt = 1;
    s.buttons &= ~(bit(LT) | bit(RT));
    return s;
}

quint32 pressed(const State &s, quint32 was) {
    quint32 r = s.buttons;
    const auto over = [&](double v, int b, double on, double off) {
        if (v >= (was & bit(b) ? off : on)) r |= bit(b);
    };
    over(s.lt, LT, 0.4, 0.3);
    over(s.rt, RT, 0.4, 0.3);
    over(s.ly, LSUp, 0.55, 0.45);
    over(-s.ly, LSDown, 0.55, 0.45);
    over(-s.lx, LSLeft, 0.55, 0.45);
    over(s.lx, LSRight, 0.55, 0.45);
    over(s.ry, RSUp, 0.55, 0.45);
    over(-s.ry, RSDown, 0.55, 0.45);
    over(-s.rx, RSLeft, 0.55, 0.45);
    over(s.rx, RSRight, 0.55, 0.45);
    return r;
}

// ------------------------------------------------------------------------------------------------ checks
void StickCheck::clear() { *this = StickCheck(); }

void StickCheck::put(double x, double y, qint64 us) {
    const double r = std::hypot(x, y);
    if (r > 0.5) {
        const int i = qBound(0, int((std::atan2(y, x) + M_PI) / (2 * M_PI) * Parts), Parts - 1);
        m_edge[i] = qMax(m_edge[i], r);
    }
    // where it rests: near the middle, and not moving for half a second
    if (std::hypot(x - m_x, y - m_y) > 0.03 || !m_still) {
        m_x = x, m_y = y;
        m_still = us;
    } else if (us - m_still > 500000 && r < 0.3) m_rest = qMax(m_rest, r);
}

int StickCheck::around() const { return int(std::count_if(m_edge.begin(), m_edge.end(), [](double r) { return r > 0; })) * 100 / Parts; }

double StickCheck::reach() const {
    double sum = 0;
    int n = 0;
    for (const double r : m_edge)
        if (r > 0) sum += r, ++n;
    return n ? sum / n : 0;
}

double StickCheck::error() const {
    if (around() < 95) return -1;
    double sum = 0;
    int n = 0;
    for (const double r : m_edge)
        if (r > 0) sum += (r - 1) * (r - 1), ++n;
    return n ? std::sqrt(sum / n) : -1;
}

void Rate::clear() { *this = Rate(); }

void Rate::put(qint64 us) {
    constexpr int Keep = 512;
    if (m_total) {
        const qint64 d = us - m_at[(m_head + m_at.size() - 1) % m_at.size()];
        if (d > 200000) {  // it was resting
            m_at.clear();
            m_head = 0;
        } else m_gap = qMax(m_gap, d);
    }
    ++m_total;
    if (m_at.size() < Keep) m_at.append(us);
    else {
        m_at[m_head] = us;
        m_head = (m_head + 1) % Keep;
    }
    if (m_at.size() >= 64) m_best = qMax(m_best, hz());
}

double Rate::hz() const {
    const int n = int(m_at.size());
    if (n < 16) return 0;
    const qint64 first = m_at[m_head % n], last = m_at[(m_head + n - 1) % n];
    return last > first ? (n - 1) * 1e6 / double(last - first) : 0;
}
}  // namespace Pads
