#include "core/device.h"

#include <QJsonArray>
#include <QRegularExpression>

QString Device::kindName(Kind k) {
    switch (k) {
    case Keyboard: return QStringLiteral("Keyboard");
    case Mouse: return QStringLiteral("Mouse");
    case Pad: return QStringLiteral("Controller");
    case Software: return QStringLiteral("Software");
    }
    return {};
}

Device::Kind Device::kindOf(const QString &rule) {
    return rule.startsWith(QLatin1String("kb:")) ? Keyboard : rule.startsWith(QLatin1String("mouse:")) ? Mouse : rule.startsWith(QLatin1String("pad:")) ? Pad : Software;
}

QString Device::icon(Kind k) {
    switch (k) {
    case Keyboard: return QStringLiteral("keyboard");
    case Mouse: return QStringLiteral("mouse");
    case Pad: return QStringLiteral("game");
    case Software: return QStringLiteral("window");
    }
    return {};
}

Device Device::software() {
    Device d;
    d.kind = Software;
    d.id = d.unit = QStringLiteral("software");
    d.name = QStringLiteral("Other software");
    return d;
}

Device Device::fromPath(const QString &path, Kind kind) {
    Device d;
    d.kind = kind;
    const QString p = path.toUpper();
    // USB: VID_046D&PID_C54D. Bluetooth: VID&0002054C_PID&0CE6, where the first digits say who gives out the numbers
    static const QRegularExpression usb(QStringLiteral("VID_([0-9A-F]{4})&PID_([0-9A-F]{4})"));
    static const QRegularExpression bt(QStringLiteral("VID&([0-9A-F]{4,8})_PID&([0-9A-F]{4})"));
    QRegularExpressionMatch m = usb.match(p);
    if (!m.hasMatch()) m = bt.match(p);
    const QString pre = kind == Keyboard ? QStringLiteral("kb:") : kind == Mouse ? QStringLiteral("mouse:") : QStringLiteral("pad:");
    if (m.hasMatch()) {
        const QString v = m.captured(1).right(4);
        d.vid = v.toUShort(nullptr, 16);
        d.pid = m.captured(2).toUShort(nullptr, 16);
        d.id = pre + v + QLatin1Char(':') + m.captured(2);
    } else {
        // \\?\ACPI#PNP0303#…: what's built in has only a name of the hardware
        const QStringList part = p.mid(p.startsWith(QLatin1String("\\\\?\\")) ? 4 : 0).split(QLatin1Char('#'));
        if (part.size() < 2) return {};
        d.id = pre + part[0] + QLatin1Char(':') + part[1].left(40);
    }
    d.unit = d.id;
    d.xinput = kind == Pad && p.contains(QLatin1String("IG_"));
    return d;
}

bool Device::shared(quint16 vid, quint16 pid, const QString &name) {
    if (vid == 0x046D) {
        switch (pid) {
        case 0xC52B: case 0xC532: case 0xC534: case 0xC52F: case 0xC548: case 0xC517: case 0xC51A: case 0xC526: case 0xC52E: return true;  // Unifying, Nano, Bolt
        case 0xC539: case 0xC53A: case 0xC53D: case 0xC541: case 0xC545: case 0xC547: case 0xC54D: case 0xC33F: return false;               // LIGHTSPEED: one device each
        default: break;
        }
    }
    if (name.contains(QLatin1String("LIGHTSPEED"), Qt::CaseInsensitive)) return false;
    return name.contains(QLatin1String("receiver"), Qt::CaseInsensitive) || name.contains(QLatin1String("transceiver"), Qt::CaseInsensitive) || name.contains(QLatin1String("dongle"), Qt::CaseInsensitive);
}

int Device::partOf(const QString &path) {
    static const QRegularExpression mi(QStringLiteral("&MI_([0-9A-F]{2})"), QRegularExpression::CaseInsensitiveOption), col(QStringLiteral("&Col([0-9A-F]{2})"), QRegularExpression::CaseInsensitiveOption);
    const auto a = mi.match(path), b = col.match(path);
    return (a.hasMatch() ? a.captured(1).toInt(nullptr, 16) : 0) * 256 + (b.hasMatch() ? b.captured(1).toInt(nullptr, 16) : 0);
}

QString Device::makerOf(quint16 vid) {
    switch (vid) {
    case 0x046D: return QStringLiteral("Logitech");
    case 0x1532: return QStringLiteral("Razer");
    case 0x1B1C: return QStringLiteral("Corsair");
    case 0x1038: return QStringLiteral("SteelSeries");
    case 0x045E: return QStringLiteral("Microsoft");
    case 0x054C: return QStringLiteral("Sony");
    case 0x057E: return QStringLiteral("Nintendo");
    case 0x0F0D: return QStringLiteral("Hori");
    case 0x2DC8: return QStringLiteral("8BitDo");
    case 0x20D6: case 0x24C6: return QStringLiteral("PowerA");
    case 0x0E6F: return QStringLiteral("PDP");
    case 0x18D1: return QStringLiteral("Google");
    case 0x28DE: return QStringLiteral("Valve");
    case 0x31E3: return QStringLiteral("Wooting");
    case 0x3434: return QStringLiteral("Keychron");
    case 0x0951: case 0x03F0: return QStringLiteral("HP");
    case 0x05AC: return QStringLiteral("Apple");
    case 0x413C: return QStringLiteral("Dell");
    case 0x17EF: return QStringLiteral("Lenovo");
    case 0x0B05: return QStringLiteral("ASUS");
    case 0x046A: return QStringLiteral("Cherry");
    case 0x1E7D: return QStringLiteral("Roccat");
    default: return {};
    }
}

QString Device::tidyName(const QString &maker, const QString &product) {
    QString m = maker.simplified(), p = product.simplified();
    static const QRegularExpression wrapped(QStringLiteral("^Controller \\((.+)\\)$"));
    if (const auto x = wrapped.match(p); x.hasMatch()) p = x.captured(1);
    if (p.isEmpty()) return m;
    const QString first = m.section(QLatin1Char(' '), 0, 0);
    // "Wooting" and "Wooting 60HE" need no second "Wooting"; "Logitech" and "USB Receiver" do
    if (m.isEmpty() || p.startsWith(first, Qt::CaseInsensitive) || m.startsWith(QLatin1Char('('))) return p;
    return (m.size() > 24 ? first : m) + QLatin1Char(' ') + p;
}

QStringList DeviceRules::from() const {
    QStringList l;
    for (const DeviceUse &u : list)
        if (u.from) l << u.id;
    return l;
}

QStringList DeviceRules::need() const {
    QStringList l;
    for (const DeviceUse &u : list)
        if (u.need) l << u.id;
    return l;
}

bool DeviceRules::takes(const Device &d) const {
    bool any = false;
    for (const DeviceUse &u : list) {
        if (!u.from) continue;
        if (d.valid() && d.is(u.id)) return true;
        any = true;
    }
    return !any;
}

QString DeviceRules::missing(const QVector<Device> &connected) const {
    QStringList gone;
    bool one = false;
    for (const DeviceUse &u : list) {
        if (!u.need) continue;
        bool there = u.id == QLatin1String("software");
        for (const Device &d : connected) there |= d.is(u.id);
        if (there) one = true;
        else gone << (u.name.isEmpty() ? u.id : u.name);
    }
    if (gone.isEmpty() || (one && !all)) return {};
    return gone.join(all ? QStringLiteral(", ") : QStringLiteral(" or "));
}

QJsonObject DeviceRules::toJson() const {
    QJsonArray a;
    for (const DeviceUse &u : list) {
        QJsonObject o{{"id", u.id}, {"name", u.name}};
        if (!u.from) o["from"] = false;
        if (u.need) o["need"] = true;
        a.append(o);
    }
    QJsonObject o{{"list", a}};
    if (all) o["all"] = true;
    if (late) o["late"] = true;
    return o;
}

DeviceRules DeviceRules::fromJson(const QJsonObject &o) {
    DeviceRules r;
    for (const auto &x : o.value("list").toArray()) {
        const QJsonObject u = x.toObject();
        DeviceUse d;
        d.id = u.value("id").toString();
        d.name = u.value("name").toString();
        d.from = u.value("from").toBool(true);
        d.need = u.value("need").toBool();
        if (!d.id.isEmpty() && r.list.size() < 200) r.list.append(d);
    }
    r.all = o.value("all").toBool();
    r.late = o.value("late").toBool();
    return r;
}

QString DeviceRules::text() const {
    QStringList f, n;
    for (const DeviceUse &u : list) {
        if (u.from) f << u.name;
        if (u.need) n << u.name;
    }
    QStringList t;
    if (!f.isEmpty()) t << QStringLiteral("input from ") + f.join(QStringLiteral(", "));
    if (!n.isEmpty()) t << QStringLiteral("with ") + n.join(all ? QStringLiteral(" and ") : QStringLiteral(" or ")) + QStringLiteral(" connected");
    return t.join(QStringLiteral("; "));
}
