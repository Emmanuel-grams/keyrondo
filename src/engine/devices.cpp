#include "engine/devices.h"

#include <QSet>
#include <algorithm>

#include "core/pad.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cfgmgr32.h>
#include <dbt.h>
extern "C" {
#include <hidsdi.h>
}

// spelled out: the headers only have them with initguid.h
static const DEVPROPKEY KEY_Container = {{0x8c7ed206, 0x3f8a, 0x4827, {0xb3, 0xab, 0xae, 0x9e, 0x1f, 0xae, 0xfc, 0x6c}}, 2};
static const DEVPROPKEY KEY_Description = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 2};
static const DEVPROPKEY KEY_Friendly = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};
static const GUID IFACE_Hid = {0x4d1e55b2, 0xf16f, 0x11cf, {0x88, 0xcb, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30}};
static const GUID IFACE_Keyboard = {0x884b96c3, 0x56ef, 0x11d1, {0xbc, 0x8c, 0x00, 0xa0, 0xc9, 0x14, 0x05, 0xdd}};
static const GUID IFACE_Mouse = {0x378de44c, 0x56ef, 0x11d1, {0xbc, 0x8c, 0x00, 0xa0, 0xc9, 0x14, 0x05, 0xdd}};

Devices::Devices(QObject *parent) : QObject(parent) { m_all.append(Device::software()); }

Devices::~Devices() {
    if (!m_thread.joinable()) return;
    PostThreadMessageW(m_threadId, WM_QUIT, 0, 0);
    m_thread.join();
}

void Devices::start() {
    if (m_thread.joinable()) return;
    rescan();
    m_thread = std::thread([this] { watch(); });
    while (!m_threadId) Sleep(1);
}

// "\\?\HID#VID_…#8&1&0&0000#{…}" is the device "HID\VID_…\8&1&0&0000".
static QString instanceOf(const QString &path) {
    QString s = path;
    if (s.startsWith(QLatin1String("\\\\?\\")) || s.startsWith(QLatin1String("\\??\\"))) s = s.mid(4);
    const int brace = int(s.lastIndexOf(QLatin1String("#{")));
    if (brace > 0) s = s.left(brace);
    return s.replace(QLatin1Char('#'), QLatin1Char('\\'));
}

static QByteArray property(DEVINST dev, const DEVPROPKEY &key) {
    ULONG n = 0;
    DEVPROPTYPE type = 0;
    CM_Get_DevNode_PropertyW(dev, &key, &type, nullptr, &n, 0);
    if (!n || n > 8192) return {};
    QByteArray b(int(n), 0);
    if (CM_Get_DevNode_PropertyW(dev, &key, &type, reinterpret_cast<BYTE *>(b.data()), &n, 0) != CR_SUCCESS) return {};
    return b;
}

static QString text(const QByteArray &b) { return QString::fromWCharArray(reinterpret_cast<const wchar_t *>(b.constData()), int(b.size() / 2)).remove(QChar(0)).simplified(); }

struct Facts {
    QString name, container;
    bool virt = false;
};

// Made by a program: it doesn't hang on a bus that something can be plugged into.
static bool madeBySoftware(DEVINST dev, const QString &name) {
    if (name.contains(QLatin1String("virtual"), Qt::CaseInsensitive)) return true;
    DEVINST up = 0;
    if (CM_Get_Parent(&up, dev, 0) != CR_SUCCESS) return false;
    wchar_t id[MAX_DEVICE_ID_LEN] = {};
    if (CM_Get_Device_IDW(up, id, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS) return false;
    const QString bus = QString::fromWCharArray(id).section(QLatin1Char('\\'), 0, 0).toUpper();
    for (const char *b : {"ROOT", "SWD", "LGHUB", "LGBUS", "LGVIRT", "RZVIRTUAL", "RZCONTROL", "VMULTI", "NEFARIUS", "VUSB", "VIGEM", "INTERCEPTION", "PARSEC"})
        if (bus.startsWith(QLatin1String(b))) return true;
    return false;
}

static Facts facts(const QString &path) {
    Facts f;
    const HANDLE h = CreateFileW(reinterpret_cast<const wchar_t *>(path.utf16()), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        wchar_t maker[128] = {}, product[128] = {};
        HidD_GetManufacturerString(h, maker, sizeof maker - 2);
        HidD_GetProductString(h, product, sizeof product - 2);
        f.name = Device::tidyName(QString::fromWCharArray(maker), QString::fromWCharArray(product));
        CloseHandle(h);
    }
    const QString inst = instanceOf(path);
    DEVINST dev = 0;
    if (CM_Locate_DevNodeW(&dev, const_cast<wchar_t *>(reinterpret_cast<const wchar_t *>(inst.utf16())), CM_LOCATE_DEVNODE_NORMAL) == CR_SUCCESS) {
        f.container = QString::fromLatin1(property(dev, KEY_Container).toHex());
        if (f.name.isEmpty()) f.name = Device::tidyName({}, text(property(dev, KEY_Friendly)));
        if (f.name.isEmpty()) f.name = Device::tidyName({}, text(property(dev, KEY_Description)));
        f.virt = madeBySoftware(dev, f.name);
        if (f.virt || f.name.startsWith(QLatin1String("HID ")) || f.name.startsWith(QLatin1String("USB Input"))) {  // what it hangs on may say more
            DEVINST up = 0;
            if (CM_Get_Parent(&up, dev, 0) == CR_SUCCESS) {
                const QString t = text(property(up, KEY_Description));
                if (!t.isEmpty() && !t.startsWith(QLatin1String("HID")) && !t.startsWith(QLatin1String("USB"))) f.name = t;
            }
        }
    }
    return f;
}

QVector<Devices::Seen> Devices::scan() {
    static QMutex lock;
    static QHash<QString, Facts> known;  // asking takes a while
    QVector<Seen> out;
    UINT n = 0;
    GetRawInputDeviceList(nullptr, &n, sizeof(RAWINPUTDEVICELIST));
    QVector<RAWINPUTDEVICELIST> raw(int(n) + 16);
    n = UINT(raw.size());
    const UINT got = GetRawInputDeviceList(raw.data(), &n, sizeof(RAWINPUTDEVICELIST));
    if (got == UINT(-1)) return out;
    raw.resize(int(got));
    const bool remote = GetSystemMetrics(SM_REMOTESESSION);
    for (const RAWINPUTDEVICELIST &r : std::as_const(raw)) {
        RID_DEVICE_INFO info{};
        info.cbSize = sizeof info;
        UINT size = sizeof info;
        if (GetRawInputDeviceInfoW(r.hDevice, RIDI_DEVICEINFO, &info, &size) == UINT(-1)) continue;
        Device::Kind kind = r.dwType == RIM_TYPEKEYBOARD ? Device::Keyboard : r.dwType == RIM_TYPEMOUSE ? Device::Mouse : Device::Pad;
        if (kind == Device::Pad && (info.hid.usUsagePage != 1 || (info.hid.usUsage != 4 && info.hid.usUsage != 5))) continue;
        size = 0;
        GetRawInputDeviceInfoW(r.hDevice, RIDI_DEVICENAME, nullptr, &size);
        if (!size || size > 4096) continue;
        std::wstring name(size, 0);
        if (GetRawInputDeviceInfoW(r.hDevice, RIDI_DEVICENAME, name.data(), &size) == UINT(-1)) continue;
        const QString path = QString::fromWCharArray(name.c_str());
        if (!remote && path.contains(QLatin1String("RDP_"), Qt::CaseInsensitive)) continue;  // those of remote desktop are always there
        Seen s;
        s.d = Device::fromPath(path, kind);
        if (!s.d.valid()) continue;
        s.handle = quint64(reinterpret_cast<quintptr>(r.hDevice));
        s.path = path;
        Facts f;
        {
            QMutexLocker l(&lock);
            auto it = known.constFind(path);
            if (it == known.constEnd()) it = known.insert(path, facts(path));
            f = *it;
        }
        if (kind == Device::Pad) {
            const auto t = Pads::typeOf(s.d.vid, s.d.pid);
            if (t != Pads::Type::Generic && t != Pads::Type::Unknown) f.name = Pads::typeName(t);
        }
        // names that could be anything's get the maker's in front
        if (f.name.startsWith(QLatin1String("HID")) || f.name.startsWith(QLatin1String("USB Input"))) f.name = Device::tidyName(Device::makerOf(s.d.vid), f.name);
        s.d.name = f.name.isEmpty() ? Device::tidyName(Device::makerOf(s.d.vid), Device::kindName(kind)) : f.name;
        s.d.virt = f.virt;
        if (!f.container.isEmpty()) {
            s.whole = QString::number(qHash(f.container, 7) & 0xffffffff, 16);
            s.d.unit = s.d.id + QLatin1Char('@') + s.whole;
            s.whole += QStringLiteral("|%1:%2").arg(s.d.vid).arg(s.d.pid);
        }
        s.part = Device::partOf(path);
        out.append(s);
    }
    return out;
}

void Devices::rescan() { set(scan()); }

void Devices::set(const QVector<Seen> &now) {
    // Many keyboards have a mouse part, and most mice a keyboard part (for their keys): one device, and it's what its first
    // part is. A controller's are left alone, and those of a receiver that two devices share
    QHash<QString, const Seen *> first;
    const auto joins = [](const Seen &s) { return !s.whole.isEmpty() && s.d.vid && (s.d.kind == Device::Keyboard || s.d.kind == Device::Mouse) && !Device::shared(s.d.vid, s.d.pid, s.d.name); };
    for (const Seen &s : now) {
        if (!joins(s)) continue;
        const Seen *&f = first[s.whole];
        if (!f || s.part < f->part) f = &s;
    }
    const auto mainOf = [&](const Seen &s) -> const Seen & { return joins(s) ? *first.value(s.whole) : s; };
    QVector<Device> list;
    for (const Seen &s : now) {
        const Device &m = mainOf(s).d;
        // a keyboard shows up several times, once for each of its parts
        auto it = std::find_if(list.begin(), list.end(), [&](const Device &d) { return d.unit == m.unit; });
        if (it == list.end()) {
            list.append(m);
            it = list.end() - 1;
            if (m.virt && !m.name.contains(QLatin1String("virtual"), Qt::CaseInsensitive)) it->name += QStringLiteral(" (virtual)");
        }
        for (const QString &p : {s.d.id, s.d.unit})
            if (p != it->id && p != it->unit && !it->parts.contains(p)) it->parts << p;
    }
    for (Device &d : list) d.parts.sort();
    // a receiver and what's built into it have the same name: the kind says which is which
    for (Device &d : list) {
        bool twin = false, again = false;
        for (const Device &o : std::as_const(list)) {
            twin |= o.kind != d.kind && o.vid == d.vid && o.pid == d.pid && d.vid;
            again |= o.unit != d.unit && o.id == d.id;
        }
        if (twin && !d.name.contains(Device::kindName(d.kind), Qt::CaseInsensitive)) d.name += QStringLiteral(" (%1)").arg(Device::kindName(d.kind).toLower());
        if (again) {
            int k = 1;
            for (const Device &o : std::as_const(list)) {
                if (o.unit == d.unit) break;
                if (o.id == d.id) ++k;
            }
            d.name += QStringLiteral(" #%1").arg(k);
        }
    }
    std::stable_sort(list.begin(), list.end(), [](const Device &a, const Device &b) { return a.kind != b.kind ? a.kind < b.kind : a.virt < b.virt; });  // the real ones first
    bool diff = false;
    {
        QMutexLocker l(&m_lock);
        diff = list != m_now;
        m_now = list;
        m_seen = now;
        m_handles.clear();
        for (const Device &d : std::as_const(list)) {
            int i = -1;
            for (int k = 1; k < m_all.size(); ++k)
                if (m_all[k].unit == d.unit) i = k;
            if (i < 0) m_all.append(d);
            else m_all[i] = d;
        }
        for (const Seen &s : now)
            for (int k = 1; k < m_all.size(); ++k)
                if (m_all[k].unit == mainOf(s).d.unit) m_handles.insert(s.handle, k);
    }
    m_unknown = false;
    if (diff) emit changed();
}

QVector<Device> Devices::list() const {
    QMutexLocker l(&m_lock);
    return m_now;
}

QVector<Devices::Seen> Devices::seen() const {
    QMutexLocker l(&m_lock);
    return m_seen;
}

int Devices::index(quint64 handle) {
    if (!handle) return Software;
    {
        QMutexLocker l(&m_lock);
        const auto it = m_handles.constFind(handle);
        if (it != m_handles.constEnd()) return *it;
    }
    // plugged in a moment ago
    if (m_threadId && !m_unknown.exchange(true)) PostThreadMessageW(m_threadId, WM_APP, 0, 0);
    return None;
}

int Devices::indexOf(const QString &unit) {
    QMutexLocker l(&m_lock);
    for (int k = 0; k < m_all.size(); ++k)
        if (m_all[k].unit == unit) return k;
    return None;
}

Device Devices::at(int i) const {
    QMutexLocker l(&m_lock);
    return m_all.value(i);
}

bool Devices::connected(const QString &rule) const {
    QMutexLocker l(&m_lock);
    for (const Device &d : m_now)
        if (d.is(rule)) return true;
    return rule == QLatin1String("software");
}

static LRESULT CALLBACK deviceProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_DEVICECHANGE && (w == DBT_DEVICEARRIVAL || w == DBT_DEVICEREMOVECOMPLETE || w == DBT_DEVNODES_CHANGED)) {
        SetTimer(h, 1, 250, nullptr);  // one device sends several of these
        return TRUE;
    }
    if (msg == WM_TIMER) {
        KillTimer(h, 1);
        PostThreadMessageW(GetCurrentThreadId(), WM_APP, 0, 0);
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

void Devices::watch() {
    MSG msg;
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
    WNDCLASSW wc{};
    wc.lpfnWndProc = deviceProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"KeyrondoDevices";
    RegisterClassW(&wc);
    const HWND w = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    HDEVNOTIFY notes[3] = {};
    int i = 0;
    for (const GUID &g : {IFACE_Hid, IFACE_Keyboard, IFACE_Mouse}) {
        DEV_BROADCAST_DEVICEINTERFACE_W f{};
        f.dbcc_size = sizeof f;
        f.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
        f.dbcc_classguid = g;
        notes[i++] = RegisterDeviceNotificationW(w, &f, DEVICE_NOTIFY_WINDOW_HANDLE);
    }
    m_threadId = GetCurrentThreadId();
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.hwnd) DispatchMessageW(&msg);
        else if (msg.message == WM_APP) {
            rescan();
            // a controller over Bluetooth is there a little later than it says
            SetTimer(w, 2, 1500, [](HWND h, UINT, UINT_PTR id, DWORD) {
                KillTimer(h, id);
                PostThreadMessageW(GetCurrentThreadId(), WM_APP + 1, 0, 0);
            });
        } else if (msg.message == WM_APP + 1) rescan();
    }
    for (const HDEVNOTIFY n : notes)
        if (n) UnregisterDeviceNotification(n);
    DestroyWindow(w);
    m_threadId = 0;
}
