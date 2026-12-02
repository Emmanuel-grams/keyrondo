#include "engine/padreader.h"

#include <QSet>
#include <algorithm>
#include <cmath>

#include "engine/clock.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
extern "C" {
#include <hidsdi.h>
}
#include <xinput.h>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

using Pads::Type;

// ------------------------------------------------------------------------------------------------ XInput
namespace {
struct CapsEx {  // what function 108 fills in
    XINPUT_CAPABILITIES caps;
    WORD vid, pid, rev;
    DWORD more;
};
struct XInput {
    using GetState = DWORD(WINAPI *)(DWORD, XINPUT_STATE *);
    using SetState = DWORD(WINAPI *)(DWORD, XINPUT_VIBRATION *);
    using GetBattery = DWORD(WINAPI *)(DWORD, BYTE, XINPUT_BATTERY_INFORMATION *);
    using GetCapsEx = DWORD(WINAPI *)(DWORD, DWORD, DWORD, CapsEx *);
    GetState get = nullptr;
    SetState set = nullptr;
    GetBattery battery = nullptr;
    GetCapsEx capsEx = nullptr;
    XInput() {
        HMODULE dll = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        const bool full = dll;
        if (!dll) dll = LoadLibraryExW(L"xinput9_1_0.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!dll) return;
        const auto proc = [dll](const char *n) { return reinterpret_cast<void *>(GetProcAddress(dll, n)); };
        // without a name: the one that tells about the middle button as well
        if (full) get = reinterpret_cast<GetState>(proc(MAKEINTRESOURCEA(100)));
        if (!get) get = reinterpret_cast<GetState>(proc("XInputGetState"));
        set = reinterpret_cast<SetState>(proc("XInputSetState"));
        if (full) battery = reinterpret_cast<GetBattery>(proc("XInputGetBatteryInformation"));
        if (full) capsEx = reinterpret_cast<GetCapsEx>(proc(MAKEINTRESOURCEA(108)));
    }
};
const XInput &xi() {
    static const XInput x;
    return x;
}
}  // namespace

struct PadProc {
    static LRESULT CALLBACK window(HWND h, UINT msg, WPARAM w, LPARAM l) {
        if (msg == WM_INPUT)
            if (auto *r = reinterpret_cast<PadReader *>(GetWindowLongPtrW(h, GWLP_USERDATA))) r->input(reinterpret_cast<void *>(l));
        return DefWindowProcW(h, msg, w, l);
    }
};

PadReader::PadReader(Devices *d, QObject *parent) : QObject(parent), m_devices(d), m_wake(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {
    qRegisterMetaType<PadPress>();
    connect(d, &Devices::changed, this, [this] {
        m_relist = true;
        SetEvent(m_wake);
    }, Qt::DirectConnection);
}

void PadReader::stop() {
    m_quit = true;
    SetEvent(m_wake);
    if (m_thread.joinable()) m_thread.join();
}

PadReader::~PadReader() {
    disconnect(m_devices, nullptr, this, nullptr);
    stop();
    for (Pad &p : m_pads) closePad(p);
    CloseHandle(m_wake);
}

void PadReader::acquire(bool fast) {
    if (fast) ++m_fast;
    if (++m_users == 1) {
        m_relist = true;
        if (!m_thread.joinable() && !m_quit) m_thread = std::thread([this] { run(); });
    }
    SetEvent(m_wake);
}

void PadReader::release(bool fast) {
    if (fast) --m_fast;
    --m_users;
    SetEvent(m_wake);
}

QVector<PadInfo> PadReader::pads() const {
    QMutexLocker l(&m_lock);
    QVector<PadInfo> v;
    for (const Pad &p : m_pads) v.append(p.i);
    std::sort(v.begin(), v.end(), [](const PadInfo &a, const PadInfo &b) { return a.id < b.id; });
    return v;
}

void PadReader::clearStats(int id) {
    QMutexLocker l(&m_lock);
    for (Pad &p : m_pads)
        if (p.i.id == id) {
            p.rate.clear();
            p.i.hz = p.i.best = p.i.worstMs = 0;
        }
}

void PadReader::run() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    WNDCLASSW wc{};
    wc.lpfnWndProc = PadProc::window;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"KeyrondoPads";
    RegisterClassW(&wc);
    const HWND w = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    m_window = w;
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!timer) timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    bool on = false;
    const auto enlist = [&](bool want) {
        if (want == on) return;
        on = want;
        RAWINPUTDEVICE rd[2] = {{1, 4, DWORD(on ? RIDEV_INPUTSINK : RIDEV_REMOVE), on ? w : nullptr}, {1, 5, DWORD(on ? RIDEV_INPUTSINK : RIDEV_REMOVE), on ? w : nullptr}};
        RegisterRawInputDevices(rd, 2, sizeof rd[0]);
    };
    MSG msg;
    while (!m_quit) {
        if (m_users <= 0) {
            enlist(false);
            QList<quint64> all;
            {
                QMutexLocker l(&m_lock);
                all = m_pads.keys();
            }
            for (const quint64 k : std::as_const(all)) gone(k);
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
            if (m_users <= 0 && !m_quit) WaitForSingleObject(m_wake, INFINITE);
            m_relist = true;
            continue;
        }
        enlist(true);
        if (m_relist.exchange(false)) list();
        const qint64 now = Clock::us();
        poll(now);
        bool xinput = false;
        {
            QMutexLocker l(&m_lock);
            for (const Pad &p : std::as_const(m_pads)) xinput |= p.slot >= 0;
        }
        const qint64 rest = xinput ? (m_fast > 0 ? 1000 : 4000) : 250000;
        LARGE_INTEGER due;
        due.QuadPart = -rest * 10;
        SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
        const HANDLE hs[2] = {timer, m_wake};
        for (;;) {
            const DWORD r = MsgWaitForMultipleObjects(2, hs, FALSE, INFINITE, QS_ALLINPUT);
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
            if (r != WAIT_OBJECT_0 + 2 || m_quit) break;
        }
    }
    enlist(false);
    CloseHandle(timer);
    DestroyWindow(w);
}

// ----------------------------------------------------------------------------------------- what's connected
void PadReader::list() {
    const auto seen = m_devices->seen();
    QSet<quint64> there;
    for (const Devices::Seen &s : seen)
        if (s.d.kind == Device::Pad && !s.d.xinput) {
            there.insert(s.handle);
            open(s.handle);
        }
    QList<quint64> all;
    {
        QMutexLocker l(&m_lock);
        all = m_pads.keys();
    }
    for (const quint64 k : std::as_const(all))
        if (k > XUSER_MAX_COUNT && !there.contains(k)) gone(k);
    for (qint64 &n : m_slotNext) n = 0;  // Xbox's are asked again
    // an XInput slot doesn't say which device it is: by its model, else whichever is left
    QMutexLocker l(&m_lock);
    QVector<Device> left;
    for (const Device &d : m_devices->list())
        if (d.kind == Device::Pad && d.xinput) left.append(d);
    for (const bool exact : {true, false})
        for (int s = 0; s < int(XUSER_MAX_COUNT); ++s) {
            const auto it = m_pads.find(quint64(s + 1));
            if (it == m_pads.end() || (it->i.device > 0 && !exact)) continue;
            if (exact) it->i.device = Devices::None;
            const quint16 pid = quint16(it->longest);
            for (int i = 0; i < left.size(); ++i)
                if (!exact || left[i].pid == pid) {
                    it->i.device = m_devices->indexOf(left[i].unit);
                    it->i.name = left[i].name;
                    if (it->i.type == Type::Unknown || it->i.type == Type::Generic) it->i.type = Pads::typeOf(left[i].vid, left[i].pid);
                    left.removeAt(i);
                    break;
                }
        }
    l.unlock();
    emit listChanged();
}

static QString pathOf(HANDLE h) {
    UINT size = 0;
    GetRawInputDeviceInfoW(h, RIDI_DEVICENAME, nullptr, &size);
    if (!size || size > 4096) return {};
    std::wstring name(size, 0);
    if (GetRawInputDeviceInfoW(h, RIDI_DEVICENAME, name.data(), &size) == UINT(-1)) return {};
    return QString::fromWCharArray(name.c_str());
}

PadReader::Pad *PadReader::open(quint64 handle) {
    {
        QMutexLocker l(&m_lock);
        const auto it = m_pads.find(handle);
        if (it != m_pads.end()) return &*it;
    }
    const HANDLE h = reinterpret_cast<HANDLE>(quintptr(handle));
    Pad p;
    p.path = pathOf(h);
    const Device d = Device::fromPath(p.path, Device::Pad);
    if (!d.valid() || d.xinput) return nullptr;
    UINT n = 0;
    GetRawInputDeviceInfoW(h, RIDI_PREPARSEDDATA, nullptr, &n);
    if (!n || n > 65536) return nullptr;
    p.preparsed.resize(int(n));
    if (GetRawInputDeviceInfoW(h, RIDI_PREPARSEDDATA, p.preparsed.data(), &n) == UINT(-1)) return nullptr;
    HIDP_CAPS caps{};
    if (HidP_GetCaps(reinterpret_cast<PHIDP_PREPARSED_DATA>(p.preparsed.data()), &caps) != HIDP_STATUS_SUCCESS) return nullptr;
    p.longest = caps.InputReportByteLength;
    p.outLength = caps.OutputReportByteLength;
    p.i.type = Pads::typeOf(d.vid, d.pid);
    p.i.device = m_devices->index(handle);
    const Device known = m_devices->at(p.i.device);
    p.i.name = p.i.device > 0 ? known.name : Pads::typeName(p.i.type);
    const bool bt = p.path.contains(QLatin1String("00001124-0000-1000"), Qt::CaseInsensitive) || p.path.contains(QLatin1String("00001812-0000-1000"), Qt::CaseInsensitive);
    p.i.how = bt ? QStringLiteral("Bluetooth") : QStringLiteral("USB");
    p.opened = Clock::us();
    p.i.rumble = !bt && (p.i.type == Type::Ps4 || p.i.type == Type::Ps5 || p.i.type == Type::Ps5Edge);
    QMutexLocker l(&m_lock);
    p.i.id = m_next++;
    return &*m_pads.insert(handle, p);
}

void PadReader::closePad(Pad &p) {
    if (p.file) CloseHandle(p.file);
    p.file = nullptr;
}

void PadReader::gone(quint64 key) {
    Pads::State none;
    {
        QMutexLocker l(&m_lock);
        const auto it = m_pads.find(key);
        if (it == m_pads.end()) return;
    }
    setState(key, Type::Unknown, none, Clock::us());  // whatever was pressed on it is let go
    {
        QMutexLocker l(&m_lock);
        const auto it = m_pads.find(key);
        if (it == m_pads.end()) return;
        closePad(*it);
        m_pads.erase(it);
    }
    emit listChanged();
}

void PadReader::drop(quint64 handle) { gone(handle); }

// ------------------------------------------------------------------------------------------------- reading
void PadReader::input(void *l) {
    alignas(8) BYTE buf[2048];
    UINT n = sizeof buf;
    if (GetRawInputData(static_cast<HRAWINPUT>(l), RID_INPUT, buf, &n, sizeof(RAWINPUTHEADER)) == UINT(-1)) return;
    const auto *ri = reinterpret_cast<const RAWINPUT *>(buf);
    if (ri->header.dwType != RIM_TYPEHID || !ri->header.hDevice) return;
    const qint64 now = Clock::us();
    const quint64 key = quint64(reinterpret_cast<quintptr>(ri->header.hDevice));
    const bool isNew = [&] {
        QMutexLocker l2(&m_lock);
        return !m_pads.contains(key);
    }();
    Pad *p = open(key);
    if (!p) return;
    if (isNew) emit listChanged();
    const DWORD size = ri->data.hid.dwSizeHid;
    for (DWORD i = 0; i < ri->data.hid.dwCount; ++i) {
        const BYTE *d = ri->data.hid.bRawData + size_t(i) * size;
        if (d + size > buf + n) break;
        feed(key, p->i.type, QByteArray(reinterpret_cast<const char *>(d), int(size)), p->longest, now);
    }
}

void PadReader::feed(quint64 handle, Type t, const QByteArray &report, int longest, qint64 us) {
    QMutexLocker l(&m_lock);
    auto it = m_pads.find(handle);
    if (it == m_pads.end()) {  // tests
        Pad p;
        p.i.id = m_next++;
        p.i.type = t;
        p.i.device = m_devices->index(handle);
        p.i.name = p.i.device > 0 ? m_devices->at(p.i.device).name : Pads::typeName(t);
        it = m_pads.insert(handle, p);
        l.unlock();
        emit listChanged();
        l.relock();
        it = m_pads.find(handle);
        if (it == m_pads.end()) return;
    }
    const auto *d = reinterpret_cast<const quint8 *>(report.constData());
    const int n = int(report.size());
    Pads::State s;
    bool ok = false;
    switch (t) {
    case Type::Ps3: ok = Pads::parsePs3(d, n, &s); break;
    case Type::Ps4: ok = Pads::parsePs4(d, n, &s); break;
    case Type::Ps5: case Type::Ps5Edge: ok = Pads::parsePs5(d, n, longest, &s); break;
    case Type::SwitchPro: case Type::JoyConL: case Type::JoyConR:
        ok = Pads::parseSwitch(t, d, n, &it->sticks, &s);
        if (n > 0 && d[0] == 0x3F && !it->asked) wakeSwitch(*it);
        break;
    default: ok = described(*it, report, &s); break;
    }
    l.unlock();
    if (ok) setState(handle, t, s, us);
}

void PadReader::setState(quint64 handle, Type, const Pads::State &s, qint64 us) {
    QVector<PadPress> ps;
    quint32 all = 0;
    bool diff = false;
    int id = 0, device = 0;
    {
        QMutexLocker l(&m_lock);
        const auto it = m_pads.find(handle);
        if (it == m_pads.end()) return;
        Pad &p = *it;
        const quint32 was = p.i.pressed, is = Pads::pressed(s, was);
        p.i.state = s;
        p.i.pressed = is;
        p.i.last = us;
        p.rate.put(us);
        p.i.hz = p.rate.hz();
        p.i.best = p.rate.best();
        p.i.worstMs = p.rate.worstGapMs();
        id = p.i.id, device = p.i.device;
        for (int b = 0; b < Pads::Bits && was != is; ++b)
            if ((was ^ is) & Pads::bit(b)) ps.append({p.i.id, p.i.device, Pads::code(b), bool(is & Pads::bit(b)), us});
        for (const Pad &o : std::as_const(m_pads)) all |= o.i.pressed;
        diff = all != m_all;
        m_all = all;
    }
    if (diff && onState) onState(all);
    if (onFull) onFull(id, device, s, us);
    for (const PadPress &p : std::as_const(ps)) {
        if (onPress) onPress(p);
        emit press(p);
    }
}

void PadReader::poll(qint64 now) {
    const XInput &x = xi();
    static const bool off = qEnvironmentVariableIsSet("EG_NO_XINPUT");  // for pictures of made-up controllers
    if (!x.get || off) return;
    for (DWORD slot = 0; slot < XUSER_MAX_COUNT; ++slot) {
        const quint64 key = slot + 1;
        const bool known = [&] {
            QMutexLocker l(&m_lock);
            return m_pads.contains(key);
        }();
        if (!known && now < m_slotNext[slot]) continue;  // asking for one that isn't there is slow
        XINPUT_STATE st{};
        if (x.get(slot, &st) != ERROR_SUCCESS) {
            m_slotNext[slot] = now + 2000000;
            if (known) gone(key);
            continue;
        }
        if (!known) {
            Pad p;
            p.slot = int(slot);
            p.packet = st.dwPacketNumber - 1;
            p.i.polled = true;
            p.i.rumble = x.set;
            p.i.how = QStringLiteral("XInput %1").arg(slot + 1);
            p.i.type = Type::Xbox360;
            CapsEx c{};
            if (x.capsEx && x.capsEx(1, slot, 0, &c) == ERROR_SUCCESS && c.vid) {
                p.i.type = Pads::typeOf(c.vid, c.pid);
                p.longest = c.pid;  // list() finds the device by it
            }
            p.i.name = p.i.type == Type::Generic ? QStringLiteral("XInput controller") : Pads::typeName(p.i.type);
            {
                QMutexLocker l(&m_lock);
                p.i.id = m_next++;
                m_pads.insert(key, p);
            }
            m_relist = true;
            SetEvent(m_wake);
        }
        bool news = false;
        Pads::State s;
        {
            QMutexLocker l(&m_lock);
            const auto it = m_pads.find(key);
            if (it == m_pads.end()) continue;
            if (it->rumbleUntil && now > it->rumbleUntil) {
                it->rumbleUntil = 0;
                setRumble(*it, 0, 0);
            }
            news = it->packet != st.dwPacketNumber;
            it->packet = st.dwPacketNumber;
            s.battery = it->i.state.battery;
            if (x.battery && it->i.last / 10000000 != now / 10000000) {
                XINPUT_BATTERY_INFORMATION b{};
                if (x.battery(slot, BATTERY_DEVTYPE_GAMEPAD, &b) == ERROR_SUCCESS) s.battery = b.BatteryType == BATTERY_TYPE_ALKALINE || b.BatteryType == BATTERY_TYPE_NIMH ? b.BatteryLevel * 33 + 1 : -1;
                it->i.state.battery = s.battery;
            }
        }
        if (!news) continue;
        const XINPUT_GAMEPAD &g = st.Gamepad;
        s.buttons = g.wButtons & 0xF7FF;
        const auto axis = [](SHORT v) { return v >= 0 ? v / 32767.0 : v / 32768.0; };
        s.lx = axis(g.sThumbLX), s.ly = axis(g.sThumbLY), s.rx = axis(g.sThumbRX), s.ry = axis(g.sThumbRY);
        s.lt = g.bLeftTrigger / 255.0, s.rt = g.bRightTrigger / 255.0;
        setState(key, Type::Unknown, s, now);
    }
    QMutexLocker l(&m_lock);
    for (Pad &p : m_pads) {
        if (p.slot < 0 && p.rumbleUntil && now > p.rumbleUntil) {
            p.rumbleUntil = 0;
            setRumble(p, 0, 0);
        }
        // over a cable a Switch controller sends nothing before it has been greeted
        if (Pads::nintendo(p.i.type) && !p.asked && !p.i.last && p.opened && now - p.opened > 1000000 && p.i.how == QLatin1String("USB")) wakeSwitch(p);
    }
}

// ---------------------------------------------------------------------------- what Windows knows from the description
static double scaled(LONG v, const HIDP_VALUE_CAPS &c) {
    double lo = c.LogicalMin, hi = c.LogicalMax;
    if (hi <= lo) {  // a range without a sign that looks like one with it
        lo = 0;
        hi = c.BitSize >= 32 ? 4294967295.0 : double((1u << c.BitSize) - 1);
    }
    const double x = c.LogicalMin < 0 ? double(v) : double(ULONG(v));
    return qBound(-1.0, (x - lo) / (hi - lo) * 2 - 1, 1.0);
}

bool PadReader::described(Pad &p, const QByteArray &report, Pads::State *s) {
    if (p.preparsed.isEmpty()) return false;
    const auto pre = reinterpret_cast<PHIDP_PREPARSED_DATA>(p.preparsed.data());
    auto *rep = const_cast<char *>(report.constData());
    const ULONG len = ULONG(report.size());
    HIDP_CAPS caps{};
    if (HidP_GetCaps(pre, &caps) != HIDP_STATUS_SUCCESS) return false;
    Pads::Described d;
    bool any = false;
    if (caps.NumberInputButtonCaps) {
        QVector<HIDP_BUTTON_CAPS> bc(caps.NumberInputButtonCaps);
        USHORT n = caps.NumberInputButtonCaps;
        if (HidP_GetButtonCaps(HidP_Input, bc.data(), &n, pre) == HIDP_STATUS_SUCCESS)
            for (int i = 0; i < n; ++i) {
                if (bc[i].UsagePage != 9) continue;
                d.count = qMax(d.count, int(bc[i].IsRange ? bc[i].Range.UsageMax : bc[i].NotRange.Usage));
            }
        USAGE u[128];
        ULONG k = 128;
        if (HidP_GetUsages(HidP_Input, 9, 0, u, &k, pre, rep, len) == HIDP_STATUS_SUCCESS) {
            any = true;
            for (ULONG i = 0; i < k; ++i)
                if (u[i] >= 1 && u[i] <= 32) d.buttons |= 1u << (u[i] - 1);
        }
    }
    if (caps.NumberInputValueCaps) {
        QVector<HIDP_VALUE_CAPS> vc(caps.NumberInputValueCaps);
        USHORT n = caps.NumberInputValueCaps;
        if (HidP_GetValueCaps(HidP_Input, vc.data(), &n, pre) != HIDP_STATUS_SUCCESS) return any;
        for (int i = 0; i < n; ++i) {
            const HIDP_VALUE_CAPS &c = vc[i];
            const USAGE from = c.IsRange ? c.Range.UsageMin : c.NotRange.Usage, to = c.IsRange ? c.Range.UsageMax : from;
            for (USAGE u = from; u <= to && u - from < 16; ++u) {
                double *where = nullptr;
                const bool hat = c.UsagePage == 1 && u == 0x39;
                if (c.UsagePage == 1) where = u == 0x30 ? &d.x : u == 0x31 ? &d.y : u == 0x32 ? &d.z : u == 0x33 ? &d.rx : u == 0x34 ? &d.ry : u == 0x35 ? &d.rz : nullptr;
                else if (c.UsagePage == 2) where = u == 0xC5 ? &d.brake : u == 0xC4 ? &d.gas : nullptr;
                if (!where && !hat) continue;
                ULONG v = 0;
                if (HidP_GetUsageValue(HidP_Input, c.UsagePage, c.LinkCollection, u, &v, pre, rep, len) != HIDP_STATUS_SUCCESS) continue;
                any = true;
                if (hat) {
                    const int h = int(v) - c.LogicalMin;
                    d.hat = h >= 0 && h < 8 && int(v) <= c.LogicalMax ? h : -1;
                } else {
                    LONG sv = LONG(v);
                    if (c.LogicalMin < 0 && c.BitSize < 32 && (v & (1u << (c.BitSize - 1)))) sv = LONG(v | ~((1u << c.BitSize) - 1));
                    *where = scaled(sv, c);
                }
            }
        }
    }
    if (!any) return false;
    const Device dev = Device::fromPath(p.path, Device::Pad);
    *s = Pads::fromDescribed(p.i.type, dev.vid, d, dev.pid);
    return true;
}

// ------------------------------------------------------------------------------------------------- writing
static HANDLE openFile(const QString &path) {
    const HANDLE h = CreateFileW(reinterpret_cast<const wchar_t *>(path.utf16()), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    return h == INVALID_HANDLE_VALUE ? nullptr : h;
}

static bool writeReport(HANDLE f, QByteArray b, int length) {
    if (!f) return false;
    if (b.size() < length) b.append(QByteArray(length - b.size(), 0));
    OVERLAPPED o{};
    o.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DWORD done = 0;
    bool ok = WriteFile(f, b.constData(), DWORD(b.size()), nullptr, &o) || GetLastError() == ERROR_IO_PENDING;
    if (ok && WaitForSingleObject(o.hEvent, 80) != WAIT_OBJECT_0) CancelIoEx(f, &o);
    ok = ok && GetOverlappedResult(f, &o, &done, TRUE);
    CloseHandle(o.hEvent);
    return ok;
}

// Asks a Switch controller to send everything it has, with both sticks: what it does by itself is only for pairing.
void PadReader::wakeSwitch(Pad &p) {
    p.asked = true;
    if (p.path.isEmpty() || p.outLength < 12) return;
    if (!p.file) p.file = openFile(p.path);
    if (!p.file) return;
    if (p.i.how == QLatin1String("USB"))
        for (const int c : {0x02, 0x03, 0x02, 0x04}) writeReport(p.file, QByteArray(1, char(0x80)) + char(c), p.outLength);
    static const char quiet[] = {0x00, 0x01, 0x40, 0x40, 0x00, 0x01, 0x40, 0x40};
    writeReport(p.file, QByteArray(1, 0x01) + char(0) + QByteArray(quiet, 8) + char(0x03) + char(0x30), p.outLength);
}

void PadReader::setRumble(Pad &p, double strong, double weak) {
    const int s = qBound(0, int(strong * 255), 255), w = qBound(0, int(weak * 255), 255);
    if (p.slot >= 0) {
        XINPUT_VIBRATION v{WORD(s * 257), WORD(w * 257)};
        if (xi().set) xi().set(DWORD(p.slot), &v);
        return;
    }
    if (!p.i.rumble) return;
    if (!p.file) p.file = openFile(p.path);
    if (p.i.type == Type::Ps4) {
        QByteArray b(32, 0);
        b[0] = 0x05, b[1] = 0x01, b[4] = char(w), b[5] = char(s);
        writeReport(p.file, b, p.outLength);
    } else {
        QByteArray b(48, 0);
        b[0] = 0x02, b[1] = 0x03, b[3] = char(w), b[4] = char(s);
        b[39] = 0x04;  // newer firmware looks here
        writeReport(p.file, b, p.outLength);
    }
}

void PadReader::rumble(int id, double strong, double weak, int ms) {
    QMutexLocker l(&m_lock);
    for (Pad &p : m_pads)
        if (p.i.id == id && p.i.rumble) {
            setRumble(p, strong, weak);
            p.rumbleUntil = Clock::us() + qBound(1, ms, 3000) * 1000ll;
        }
}
