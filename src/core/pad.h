// Controllers: what their reports say, in one common shape. The buttons are named by where they are, as on an Xbox controller:
// A is the lower one, also where it has a cross on it or is called B.
#pragma once
#include <QString>
#include <QVector>

#include "core/keys.h"

namespace Pads {

enum class Type { Unknown, Xbox360, XboxOne, XboxSeries, XboxElite, Ps3, Ps4, Ps5, Ps5Edge, SwitchPro, JoyConL, JoyConR, GameCube, GameCubeSwitch, Stadia, Generic };

// bits of `buttons`; a button's key code is Keys::make(Keys::Pad, bit + 1)
enum Bit { Up, Down, Left, Right, Start, Back, LS, RS, LB, RB, Guide, Share, A, B, X, Y, LT, RT, Touch, Mute, P1, P2, P3, P4, LSUp, LSDown, LSLeft, LSRight, RSUp, RSDown, RSLeft, RSRight, Bits };
constexpr quint32 bit(int b) { return 1u << b; }
constexpr Keys::Code code(int b) { return Keys::make(Keys::Pad, quint32(b + 1)); }

struct State {
    quint32 buttons = 0;             // without the triggers' and the sticks' own bits
    double lx = 0, ly = 0, rx = 0, ry = 0;  // -1 to 1; up and right are positive
    double lt = 0, rt = 0;           // 0 to 1
    int battery = -1;                // percent
    bool charging = false;
    quint32 raw = 0;                 // a controller that Windows only describes: its buttons as they're numbered
    // turning, in degrees a second, where the controller says so (PlayStation 4 and 5, Switch Pro): nose up, to the left, to the left side
    bool gyro = false;
    double pitch = 0, yaw = 0, roll = 0;
    bool operator==(const State &) const = default;
};

Type typeOf(quint16 vid, quint16 pid);
Type typeOfName(const QString &name);   // Unknown: it says nothing
QString typeName(Type t);
QString typeKey(Type t);                // for files
Type typeFromKey(const QString &k);
bool playstation(Type t);
bool nintendo(Type t);
bool digitalTriggers(Type t);        // pressed or not, nothing between
bool gameCube(Type t);               // the original, or one made like it for the Switch
// What's pressed on one that's read as `read`, when it's shown as `as`: A is the one that says A.
quint32 asShown(Type read, bool xinput, Type as, quint32 bits);
// What's written on it: "✕", "ZL", "View". Empty: it has no such button.
QString label(Type t, int bit);
inline bool has(Type t, int bit) { return !label(t, bit).isEmpty(); }

// A report as it came from the device, with its number first. `len`: the longest report the device has, which tells a cable from
// Bluetooth. False: it says nothing about buttons and sticks.
bool parsePs3(const quint8 *d, int n, State *s);
bool parsePs4(const quint8 *d, int n, State *s);
bool parsePs5(const quint8 *d, int n, int len, State *s);

// Sticks that don't reach the ends, or that rest beside the middle. Learns while it's used.
class Range {
public:
    double put(int v);               // 12 bits, middle about 2048

private:
    int m_mid = -1, m_reach = 1250;
};
struct SwitchSticks {
    Range lx, ly, rx, ry;
};
bool parseSwitch(Type t, const quint8 *d, int n, SwitchSticks *c, State *s);

// A controller that Windows only describes: which number is which button.
struct Described {
    quint32 buttons = 0;             // bit 0 is button 1
    int count = 0;                   // how many there are
    int hat = -1;                    // 0 to 7, clockwise from the top; -1: none
    // -1 to 1 as reported (down is positive); triggers -1 to 1 as well. NaN: there is no such axis
    double x, y, z, rx, ry, rz, brake, gas;
    Described();
};
State fromDescribed(Type t, quint16 vid, const Described &d, quint16 pid = 0);

// What counts as pressed, with triggers and sticks as buttons. They have to go back a little before they count as let go.
quint32 pressed(const State &s, quint32 was);
quint32 hatBits(int hat);

// How round a stick's edge is and where it rests, from what was seen of it.
class StickCheck {
public:
    void put(double x, double y, qint64 us);
    void clear();
    double rest() const { return m_rest; }        // how far from the middle it rests, at most
    double reach() const;                         // the average of the edge, 1 is perfect
    double error() const;                         // how far from a circle, on average; < 0: not all round yet
    int around() const;                           // percent of the edge that was seen
    const QVector<double> &edge() const { return m_edge; }

private:
    static constexpr int Parts = 72;
    QVector<double> m_edge = QVector<double>(Parts, 0.0);
    double m_rest = 0, m_x = 0, m_y = 0;
    qint64 m_still = 0;
};

// How often a device reports: from when its reports came.
class Rate {
public:
    void put(qint64 us);
    void clear();
    double hz() const;                            // over the last ones; 0: too few
    double best() const { return m_best; }
    double worstGapMs() const { return m_gap / 1000.0; }
    int count() const { return m_total; }

private:
    QVector<qint64> m_at;
    int m_head = 0, m_total = 0;
    double m_best = 0;
    qint64 m_gap = 0;
};
}  // namespace Pads
