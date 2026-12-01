// Keyboards, mice and controllers, and what a macro may have to do with them.
#pragma once
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

struct Device {
    enum Kind { Keyboard, Mouse, Pad, Software } kind = Software;
    QString id;      // "kb:046D:C54D", this model; the same on every port
    QString unit;    // "kb:046D:C54D@1a2b3c4d", this very one
    QString name;
    quint16 vid = 0, pid = 0;
    bool xinput = false;  // a controller that's read through XInput
    bool virt = false;    // made by a program, such as G HUB's keyboard for its own macros
    QStringList parts;    // what else it calls itself: a keyboard that has a mouse part, a mouse with keys
    bool valid() const { return !id.isEmpty(); }
    bool is(const QString &rule) const { return rule == id || rule == unit || parts.contains(rule); }
    bool operator==(const Device &o) const { return unit == o.unit && name == o.name && kind == o.kind && parts == o.parts; }
    static QString kindName(Kind k);
    static Kind kindOf(const QString &rule);
    static QString icon(Kind k);
    static Device software();            // what other programs send
    // "\\?\HID#VID_046D&PID_C54D&MI_01#…": which model it is. `unit` is left to whoever knows more.
    static Device fromPath(const QString &path, Kind kind);
    static QString tidyName(const QString &maker, const QString &product);
    static QString makerOf(quint16 vid);  // of the well-known ones
    // A receiver that a keyboard and a mouse can share: its parts are devices of their own.
    static bool shared(quint16 vid, quint16 pid, const QString &name);
    // Which part of a device a path is about: the first one is what the device mainly is.
    static int partOf(const QString &path);
};

// One line of a macro's list.
struct DeviceUse {
    QString id, name;
    bool from = true;    // keys, buttons and controllers count when they come from here
    bool need = false;   // only while it's connected
};

struct DeviceRules {
    QVector<DeviceUse> list;
    bool all = false;    // needs all of them; else any one
    bool late = false;   // keys of a keyboard are kept from programs; which keyboard it was is found out at the release
    bool empty() const { return list.isEmpty(); }
    QStringList from() const;
    QStringList need() const;
    bool takes(const Device &d) const;                           // an input of this one counts
    bool ready(const QVector<Device> &connected) const { return missing(connected).isEmpty(); }
    QString missing(const QVector<Device> &connected) const;     // names, for a message
    QJsonObject toJson() const;
    static DeviceRules fromJson(const QJsonObject &o);
    QString text() const;
};
