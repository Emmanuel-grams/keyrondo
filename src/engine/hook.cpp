#include "engine/hook.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "engine/output.h"

static Hook *g_hook = nullptr;
// For trying it out: what programs send is taken for a keyboard's, so that the device has to be asked for.
static bool askAll() {
    static const bool on = qEnvironmentVariableIsSet("EG_RAW_TEST");
    return on;
}

enum : UINT { WM_EG_REINSTALL = WM_APP + 1, WM_EG_MOUSE, WM_EG_QUIT, WM_EG_LIGHT };

void Hook::Table::index() {
    byCode.clear();
    mouse = mouse || moves;
    for (int i = 0; i < hots.size(); ++i) {
        byCode[hots[i].combo.code].append(i);
        if (Keys::kind(hots[i].combo.code) == Keys::Mouse || Keys::kind(hots[i].combo.hold) == Keys::Mouse) mouse = true;
    }
    for (const auto &l : layers)
        for (const Keys::Code c : l)
            if (Keys::kind(c) == Keys::Mouse) mouse = true;
    for (const Hot &h : std::as_const(hots))
        if (!h.from.isEmpty() && !h.sure) {
            if (Keys::kind(h.combo.code) == Keys::Keyboard) rawKeys = true;
            if (Keys::kind(h.combo.code) == Keys::Mouse) rawMouse = true;
        }
    if (typingDevs) rawKeys = true;
}

struct HookProcs {
    static LRESULT CALLBACK keyboard(int n, WPARAM w, LPARAM l) {
        if (n == HC_ACTION && g_hook) {
            const auto *k = reinterpret_cast<const KBDLLHOOKSTRUCT *>(l);
            const bool down = !(k->flags & LLKHF_UP);
            const Keys::Code c = Keys::fromHook(k->vkCode, k->flags & LLKHF_EXTENDED);
            const quint32 scan = k->scanCode | (k->flags & LLKHF_EXTENDED ? 0x100 : 0);
            if (k->dwExtraInfo == EG_SIGNATURE) {
                g_hook->tell(c, scan, down, Clock::us());
                g_hook->own(c, down);
                if (g_hook->m_watch) g_hook->seen(c, down, false, scan, Clock::us(), 2);
            }
            // AltGr comes with a Ctrl nobody pressed, which has its own scan code
            else if (k->vkCode != VK_PACKET && k->scanCode != 0x21D && k->vkCode != 0xFF && k->vkCode != 0xE8) {
                const bool caps = GetKeyState(VK_CAPITAL) & 1, repeat = down && g_hook->isDown(c);
                const qint64 us = Clock::us();
                const bool eat = g_hook->handle(c, down, scan, 0, 0, caps, (k->flags & LLKHF_INJECTED) && !askAll() ? 0 : int(Hook::Ask));
                if (g_hook->m_watch) g_hook->seen(c, down, repeat, scan, us, eat);
                if (eat) return 1;
                g_hook->tell(c, scan, down, us);
            }
        }
        return CallNextHookEx(nullptr, n, w, l);
    }

    static LRESULT CALLBACK mouse(int n, WPARAM w, LPARAM l) {
        if (n != HC_ACTION || !g_hook) return CallNextHookEx(nullptr, n, w, l);
        const auto *m = reinterpret_cast<const MSLLHOOKSTRUCT *>(l);
        const bool ours = m->dwExtraInfo == EG_SIGNATURE;
        if (ours && (w == WM_MOUSEMOVE || !g_hook->m_watch)) return CallNextHookEx(nullptr, n, w, l);
        if (w == WM_MOUSEMOVE) {
            if (g_hook->m_recMoves || g_hook->m_tableMoves) {
                HookEvent e{HookEvent::Move};
                e.x = m->pt.x, e.y = m->pt.y;
                e.us = Clock::us();
                g_hook->post(e);
            }
            return CallNextHookEx(nullptr, n, w, l);
        }
        Keys::Code c = 0;
        bool down = false, wheel = false;
        switch (w) {
        case WM_LBUTTONDOWN: c = Keys::mouse(Keys::LButton); down = true; break;
        case WM_LBUTTONUP: c = Keys::mouse(Keys::LButton); break;
        case WM_RBUTTONDOWN: c = Keys::mouse(Keys::RButton); down = true; break;
        case WM_RBUTTONUP: c = Keys::mouse(Keys::RButton); break;
        case WM_MBUTTONDOWN: c = Keys::mouse(Keys::MButton); down = true; break;
        case WM_MBUTTONUP: c = Keys::mouse(Keys::MButton); break;
        case WM_XBUTTONDOWN: case WM_XBUTTONUP:
            c = Keys::mouse(HIWORD(m->mouseData) == XBUTTON2 ? Keys::XButton2 : Keys::XButton1);
            down = w == WM_XBUTTONDOWN;
            break;
        case WM_MOUSEWHEEL: c = Keys::mouse(short(HIWORD(m->mouseData)) > 0 ? Keys::WheelUp : Keys::WheelDown); down = wheel = true; break;
        case WM_MOUSEHWHEEL: c = Keys::mouse(short(HIWORD(m->mouseData)) > 0 ? Keys::WheelRight : Keys::WheelLeft); down = wheel = true; break;
        default: break;
        }
        if (c && ours) g_hook->seen(c, down, false, 0, Clock::us(), 2);
        else if (c) {
            const int dev = (m->flags & LLMHF_INJECTED) && !askAll() ? 0 : int(Hook::Ask);
            const qint64 us = Clock::us();
            const bool eat = g_hook->handle(c, down, 0, m->pt.x, m->pt.y, false, dev, wheel ? short(HIWORD(m->mouseData)) : 0);
            if (wheel) g_hook->handle(c, false, 0, m->pt.x, m->pt.y, false, dev);
            if (g_hook->m_watch) g_hook->seen(c, down, false, 0, us, eat);
            if (eat) return 1;
        }
        return CallNextHookEx(nullptr, n, w, l);
    }

    // Raw input: movement for recording in games, which keep the pointer in one place; and which device something came from.
    static void rawInput(HRAWINPUT h) {
        RAWINPUT ri;
        UINT n = sizeof ri;
        if (GetRawInputData(h, RID_INPUT, &ri, &n, sizeof(RAWINPUTHEADER)) == UINT(-1)) return;
        Hook &k = *g_hook;
        const auto dev = [&] { return k.who ? k.who(quint64(reinterpret_cast<quintptr>(ri.header.hDevice))) : -1; };
        if (ri.header.dwType == RIM_TYPEKEYBOARD) {
            const RAWKEYBOARD &r = ri.data.keyboard;
            if (r.VKey == 0xFF || r.VKey == 0xE8 || r.VKey == VK_PACKET || r.MakeCode == 0x21D) return;
            const bool ext = r.Flags & RI_KEY_E0, down = !(r.Flags & RI_KEY_BREAK);
            UINT vk = r.VKey;
            if (vk == VK_SHIFT) vk = r.MakeCode == 0x36 ? VK_RSHIFT : VK_LSHIFT;
            else if (vk == VK_CONTROL) vk = ext ? VK_RCONTROL : VK_LCONTROL;
            else if (vk == VK_MENU) vk = ext ? VK_RMENU : VK_LMENU;
            const Keys::Code c = Keys::fromHook(vk, ext);
            const quint32 scan = r.MakeCode | (ext ? 0x100u : 0u);
            const bool unheard = k.unheard(c, scan, down);
            if (r.ExtraInformation == ULONG(EG_SIGNATURE)) {
                if (!unheard) return;
                k.own(c, down);
                if (k.m_watch) k.seen(c, down, false, scan, Clock::us(), 2);
                return;
            }
            k.raw(c, scan, down, dev(), unheard);
            return;
        }
        if (ri.header.dwType != RIM_TYPEMOUSE) return;
        const RAWMOUSE &r = ri.data.mouse;
        if (r.ulExtraInformation == ULONG(EG_SIGNATURE)) return;
        const bool move = r.lLastX || r.lLastY;
        if (k.m_recRaw && !(r.usFlags & MOUSE_MOVE_ABSOLUTE) && move && ri.header.hDevice) {
            HookEvent e{HookEvent::Raw};
            e.x = r.lLastX, e.y = r.lLastY;
            e.us = Clock::us();
            e.dev = k.m_recDevs ? dev() : -1;
            k.post(e);
        }
        if (!k.m_watch && !k.m_recDevs && (!k.m_tableRawMouse || !r.usButtonFlags)) return;
        const int d = dev();
        if (move && k.m_watch) {
            std::lock_guard<std::mutex> l(k.m_movesLock);
            QVector<qint64> &v = k.m_moves[d];
            if (v.size() < 20000) v.append(Clock::us());
        }
        if ((move || r.usButtonFlags) && d != k.m_lastMouse && (k.m_watch || k.m_recDevs)) {
            k.m_lastMouse = d;
            HookEvent e{HookEvent::From};
            e.dev = d;
            e.us = Clock::us();
            k.post(e);
        }
        if (!r.usButtonFlags) return;
        const bool swap = GetSystemMetrics(SM_SWAPBUTTON);
        const struct {
            USHORT flag;
            quint32 button;
            bool down;
        } bs[] = {{RI_MOUSE_LEFT_BUTTON_DOWN, Keys::LButton, true}, {RI_MOUSE_LEFT_BUTTON_UP, Keys::LButton, false}, {RI_MOUSE_RIGHT_BUTTON_DOWN, Keys::RButton, true},
                  {RI_MOUSE_RIGHT_BUTTON_UP, Keys::RButton, false}, {RI_MOUSE_MIDDLE_BUTTON_DOWN, Keys::MButton, true}, {RI_MOUSE_MIDDLE_BUTTON_UP, Keys::MButton, false},
                  {RI_MOUSE_BUTTON_4_DOWN, Keys::XButton1, true}, {RI_MOUSE_BUTTON_4_UP, Keys::XButton1, false}, {RI_MOUSE_BUTTON_5_DOWN, Keys::XButton2, true}, {RI_MOUSE_BUTTON_5_UP, Keys::XButton2, false}};
        for (const auto &b : bs)
            if (r.usButtonFlags & b.flag) {
                quint32 c = b.button;
                if (swap && c <= Keys::RButton) c = c == Keys::LButton ? quint32(Keys::RButton) : quint32(Keys::LButton);
                k.raw(Keys::mouse(c), 0, b.down, d, false);
            }
        if (r.usButtonFlags & (RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL)) {
            const bool pos = short(r.usButtonData) > 0;
            const Keys::Code c = Keys::mouse(r.usButtonFlags & RI_MOUSE_WHEEL ? (pos ? Keys::WheelUp : Keys::WheelDown) : pos ? Keys::WheelRight : Keys::WheelLeft);
            k.raw(c, 0, true, d, false);
            k.raw(c, 0, false, d, false);
        }
    }

    static LRESULT CALLBACK window(HWND h, UINT msg, WPARAM w, LPARAM l) {
        if (msg == WM_EG_LIGHT) return g_hook && g_hook->goLight(w, HIWORD(l), LOWORD(l));
        if (msg == WM_HOTKEY && g_hook) {
            HookEvent e{HookEvent::Panic};
            e.down = true;
            e.us = Clock::us();
            g_hook->post(e);
            return 0;
        }
        if (msg == WM_INPUT && g_hook) rawInput(reinterpret_cast<HRAWINPUT>(l));
        if (msg == WM_TIMER && g_hook) g_hook->expire(Clock::us());
        return DefWindowProcW(h, msg, w, l);
    }
};

Hook::Hook() : m_table(std::make_shared<Table>()) {
    for (auto &d : m_down) d = false;
    resend = [](Keys::Code c, bool down, int wheel) {
        WinOutput out;
        if (!wheel) out.press(c, down);
        else if (down) out.wheel(c == Keys::mouse(Keys::WheelLeft) || c == Keys::mouse(Keys::WheelRight) ? wheel : 0, c == Keys::mouse(Keys::WheelUp) || c == Keys::mouse(Keys::WheelDown) ? wheel : 0);
    };
}

Hook::~Hook() { stop(); }

void Hook::start() {
    if (m_thread.joinable()) return;
    g_hook = this;
    m_thread = std::thread([this] { loop(); });
    while (!m_threadId) Sleep(1);
}

void Hook::stop() {
    if (!m_thread.joinable()) return;
    PostThreadMessageW(m_threadId, WM_EG_QUIT, 0, 0);
    m_thread.join();
    m_threadId = 0;
    g_hook = nullptr;
    // nothing is watched now: start afresh next time
    for (auto &d : m_down) d = false;
    for (bool &b : m_swallowed) b = false;
    for (bool &b : m_ourUp) b = false;
    m_light = false;
    m_engagedHot.clear();
    m_engagedBind.clear();
    m_wait.clear();
    m_keys.clear();
    m_told.clear();
    m_lastMouse = -1;
    m_rawKeysOn = m_rawMouseOn = m_timing = false;
    m_recording = m_recMoves = m_recRaw = m_recDevs = m_capture = m_watch = m_watchQuiet = false;
}

void Hook::loop() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    MSG msg;
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);  // makes the message queue
    WNDCLASSW wc{};
    wc.lpfnWndProc = HookProcs::window;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"KeyrondoInput";
    RegisterClassW(&wc);
    m_window = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    install();
    m_threadId = GetCurrentThreadId();
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.hwnd) {
            DispatchMessageW(&msg);
            continue;
        }
        if (msg.message == WM_EG_QUIT) break;
        if (msg.message == WM_EG_REINSTALL) {
            bool held = false;
            for (const auto &d : m_down) held |= d.load();
            if (!held || msg.wParam) install();
        } else if (msg.message == WM_EG_MOUSE) updateMouse();
    }
    uninstall();
    for (const USHORT usage : {USHORT(2), USHORT(6)}) {
        RAWINPUTDEVICE rd{1, usage, RIDEV_REMOVE, nullptr};
        RegisterRawInputDevices(&rd, 1, sizeof rd);
    }
    DestroyWindow(static_cast<HWND>(m_window));
    m_window = nullptr;
}

void Hook::install() {
    const HMODULE me = GetModuleHandleW(nullptr);
    // the new one first, so that no key slips through between the two
    if (!m_light) {
        const HHOOK k = SetWindowsHookExW(WH_KEYBOARD_LL, HookProcs::keyboard, me, 0);
        if (void *old = m_keyboard.exchange(k)) UnhookWindowsHookEx(static_cast<HHOOK>(old));
    }
    if (void *old = m_mouse.exchange(nullptr)) UnhookWindowsHookEx(static_cast<HHOOK>(old));
    updateMouse();
}

void Hook::uninstall() {
    if (void *h = m_keyboard.exchange(nullptr)) UnhookWindowsHookEx(static_cast<HHOOK>(h));
    if (void *h = m_mouse.exchange(nullptr)) UnhookWindowsHookEx(static_cast<HHOOK>(h));
}

// Every movement of the mouse goes through this hook, so it is only there while something needs it.
void Hook::updateMouse() {
    const bool want = m_recording || m_capture || m_tableMouse || m_watch;
    if (want && !m_mouse) m_mouse = SetWindowsHookExW(WH_MOUSE_LL, HookProcs::mouse, GetModuleHandleW(nullptr), 0);
    else if (!want)
        if (void *h = m_mouse.exchange(nullptr)) UnhookWindowsHookEx(static_cast<HHOOK>(h));
    const bool rawMouse = m_recRaw || m_recDevs || m_watch || m_tableRawMouse, rawKeys = (m_recDevs || m_watch || m_tableRawKeys) && !m_capture && !m_rawRest;
    const auto raw = [this](USHORT usage, bool on) {
        RAWINPUTDEVICE rd{1, usage, DWORD(on ? RIDEV_INPUTSINK : RIDEV_REMOVE), on ? static_cast<HWND>(m_window) : nullptr};
        return RegisterRawInputDevices(&rd, 1, sizeof rd) && on;
    };
    if (rawMouse != m_rawMouseOn) m_rawMouseOn = raw(2, rawMouse);
    if (rawKeys != m_rawKeysOn) m_rawKeysOn = raw(6, rawKeys);
}

// On the hook's thread.
bool Hook::goLight(bool on, quint32 mods, quint32 vk) {
    const HWND w = static_cast<HWND>(m_window);
    if (on == m_light) return true;
    if (on) {
        if (!RegisterHotKey(w, 1, mods | MOD_NOREPEAT, vk)) return false;
        if (void *h = m_keyboard.exchange(nullptr)) UnhookWindowsHookEx(static_cast<HHOOK>(h));
        m_light = true;
        // releases won't be seen any more: whatever a key has started ends now
        QSet<Keys::Code> keys;
        for (auto it = m_engagedHot.constBegin(); it != m_engagedHot.constEnd(); ++it) keys.insert(it.key());
        for (auto it = m_engagedBind.constBegin(); it != m_engagedBind.constEnd(); ++it) keys.insert(it.key());
        for (const Keys::Code c : std::as_const(keys))
            if (Keys::kind(c) == Keys::Keyboard) handle(c, false, 0, 0, 0, false, -1);
        for (int i = 0; i < 512; ++i) m_down[i] = m_swallowed[i] = m_ourUp[i] = false;
        return true;
    }
    UnregisterHotKey(w, 1);
    m_light = false;
    install();
    return true;
}

bool Hook::setLight(bool on, const Keys::Combo &panic) {
    if (!m_threadId || !m_window) return false;
    quint32 mods = 0;
    if (panic.mods & Keys::Ctrl) mods |= MOD_CONTROL;
    if (panic.mods & Keys::Shift) mods |= MOD_SHIFT;
    if (panic.mods & Keys::Alt) mods |= MOD_ALT;
    if (panic.mods & Keys::Win) mods |= MOD_WIN;
    // only with a panic key that Windows can watch for, and not while keys are being recorded or chosen
    if (on && (!panic.valid() || panic.hold || Keys::kind(panic.code) != Keys::Keyboard || m_recording || m_capture || m_watch)) return false;
    DWORD_PTR r = 0;
    return SendMessageTimeoutW(static_cast<HWND>(m_window), WM_EG_LIGHT, on, MAKELPARAM(Keys::vk(panic.code), mods), SMTO_ABORTIFHUNG, 1000, &r) && r;
}

void Hook::setTable(std::shared_ptr<const Table> t) {
    m_tableMouse = t->mouse;
    m_tableMoves = t->moves;
    m_tableRawKeys = t->rawKeys;
    m_tableRawMouse = t->rawMouse;
    std::atomic_store(&m_table, std::move(t));
    if (m_threadId) PostThreadMessageW(m_threadId, WM_EG_MOUSE, 0, 0);
}

void Hook::setWatch(bool on, bool quiet) {
    if (on && !m_watch) setLight(false, {});
    m_watchQuiet = on && quiet;
    if (m_watch.exchange(on) == on) return;
    m_lastMouse = -1;
    takeMoves();
    if (m_threadId) PostThreadMessageW(m_threadId, WM_EG_MOUSE, 0, 0);
}

QHash<int, QVector<qint64>> Hook::takeMoves() {
    std::lock_guard<std::mutex> l(m_movesLock);
    return std::exchange(m_moves, {});
}

void Hook::seen(Keys::Code c, bool down, bool repeat, quint32 scan, qint64 us, int how) {
    HookEvent e{HookEvent::Seen};
    e.code = c;
    e.down = down;
    e.repeat = repeat;
    e.scan = scan;
    e.us = us;
    e.index = how;
    post(e);
}

void Hook::setRecording(bool on, bool moves, bool raw, bool devices) {
    if (on) setLight(false, {});
    m_recMoves = on && moves;
    m_recRaw = on && raw;
    m_recDevs = on && devices;
    if (on) m_lastMouse = -1;
    m_recording = on;
    if (m_threadId) PostThreadMessageW(m_threadId, WM_EG_MOUSE, 0, 0);
}

void Hook::setCapture(bool on) {
    if (on) setLight(false, {});
    m_capture = on;
    if (m_threadId) PostThreadMessageW(m_threadId, WM_EG_MOUSE, 0, 0);
}

void Hook::setRawRest(bool on) {
    if (m_rawRest.exchange(on) != on && m_threadId) PostThreadMessageW(m_threadId, WM_EG_MOUSE, 0, 0);
}

void Hook::reinstall() {
    if (m_threadId) PostThreadMessageW(m_threadId, WM_EG_REINSTALL, 0, 0);
}

void Hook::forgetKeys() {
    for (auto &d : m_down) d = false;
    if (m_threadId) PostThreadMessageW(m_threadId, WM_EG_REINSTALL, 1, 0);
}

int Hook::slot(Keys::Code c) { return Keys::kind(c) == Keys::Keyboard ? int(c & 0x1ff) : 512 + int(Keys::vk(c)); }
bool Hook::isDown(Keys::Code c) const { return m_down[slot(c)]; }

void Hook::post(const HookEvent &e) {
    {
        std::lock_guard<std::mutex> l(m_queueLock);
        m_queue.push_back(e);
    }
    m_ready.set();
}

bool Hook::take(HookEvent &e) {
    std::lock_guard<std::mutex> l(m_queueLock);
    if (m_queue.empty()) {
        m_ready.reset();
        return false;
    }
    e = m_queue.front();
    m_queue.pop_front();
    return true;
}

// What Keyrondo itself sent. A modifier it let go is still down as far as the user's finger goes.
void Hook::own(Keys::Code c, bool down) {
    if (Keys::modOf(c)) m_ourUp[slot(c)] = !down;
}

quint8 Hook::mods(Keys::Code except) const {
    static const Keys::Code all[] = {Keys::make(0, VK_LCONTROL), Keys::make(0, VK_RCONTROL), Keys::make(0, VK_LSHIFT), Keys::make(0, VK_RSHIFT),
                                     Keys::make(0, VK_LMENU), Keys::make(0, VK_RMENU), Keys::make(0, VK_LWIN), Keys::make(0, VK_RWIN)};
    quint8 m = 0;
    for (const Keys::Code c : all)
        if (c != except && m_down[slot(c)]) m |= Keys::modOf(c);
    return m;
}

bool Hook::rawOn(Keys::Code c) const { return !m_threadId || (Keys::kind(c) == Keys::Mouse ? m_rawMouseOn : m_rawKeysOn); }

// A key press for those who want every one; in order, and once its device is known if they care.
void Hook::key(HookEvent e, int dev) {
    const bool care = (m_recording && m_recDevs) || std::atomic_load(&m_table)->typingDevs;
    const bool ask = care && dev == Ask && rawOn(e.code);
    e.type = HookEvent::Key;
    e.dev = dev == Ask ? -1 : dev;
    if (!ask && m_keys.empty()) return post(e);
    m_keys.push_back({e, !ask});
    wantTime();
}

void Hook::flushKeys(qint64 now) {
    while (!m_keys.empty() && (m_keys.front().known || now - m_keys.front().e.us > 40000)) {
        post(m_keys.front().e);
        m_keys.pop_front();
    }
}

void Hook::wantTime() {
    if (m_timing || !m_window) return;
    m_timing = true;
    SetTimer(static_cast<HWND>(m_window), 1, 15, nullptr);
}

// What nothing was heard about: another program has kept it from everyone.
void Hook::expire(qint64 now) {
    flushKeys(now);
    for (size_t i = 0; i < m_wait.size();) {
        Waiting &w = m_wait[i];
        if (w.late ? (!w.up || now - w.up < 60000) : now - w.e.us < 40000) {
            ++i;
            continue;
        }
        Waiting x = w;
        m_wait.erase(m_wait.begin() + qsizetype(i));
        if (x.held && !x.late) m_mouseAfter = false;  // from now on it's let through, like a key
        decide(x, -1);
    }
    if (m_timing && m_wait.empty() && m_keys.empty()) {
        m_timing = false;
        if (m_window) KillTimer(static_cast<HWND>(m_window), 1);
    }
}

// Windows doesn't call the keyboard hook of a program that reads the keyboard's raw input and has one of its own windows
// in front. Nobody documents it; it was measured (Windows 11). So what the hook wasn't called for is taken from raw input.
void Hook::tell(Keys::Code c, quint32 scan, bool down, qint64 us) {
    if (!m_rawKeysOn && m_threadId) return;
    m_told.push_back({c, scan, down, us});
    while (m_told.size() > 64) m_told.pop_front();
}

static bool sameKey(Keys::Code a, quint32 scanA, Keys::Code b, quint32 scanB) {
    return a == b || (scanA && (scanA & 0x7f) == (scanB & 0x7f) && Keys::kind(a) == Keys::Keyboard && Keys::kind(b) == Keys::Keyboard);
}

// The hook is always called first. What another program's hook kept to itself is never heard of again.
bool Hook::told(Keys::Code c, quint32 scan, bool down, qint64 us) {
    while (!m_told.empty() && us - m_told.front().us > 250000) m_told.pop_front();
    for (auto it = m_told.begin(); it != m_told.end(); ++it)
        if (it->down == down && sameKey(it->code, it->scan, c, scan)) {
            m_told.erase(it);
            return true;
        }
    return false;
}

bool Hook::unheard(Keys::Code c, quint32 scan, bool down) {
    if (told(c, scan, down, Clock::us()) || !m_keyboard || !m_rawKeysOn) return false;
    if (!down && m_down[slot(c)]) return true;  // pressed while a window of ours was in front, let go when another one is
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

// Raw input says where something came from. unheard: the hook wasn't called for it.
void Hook::raw(Keys::Code c, quint32 scan, bool down, int dev, bool unheard) {
    if (unheard) {
        const bool repeat = down && isDown(c);
        const qint64 us = Clock::us();
        m_open = true;
        const bool hot = handle(c, down, scan, 0, 0, GetKeyState(VK_CAPITAL) & 1, dev);
        m_open = false;
        m_swallowed[slot(c)] = false;  // the window in front has got it, so it has to get the release as well
        if (m_watch) seen(c, down, repeat, scan, us, hot);
    }
    if (m_watch) {
        HookEvent e{HookEvent::From};
        e.code = c;
        e.down = down;
        e.scan = scan;
        e.dev = dev;
        e.us = Clock::us();
        post(e);
    }
    const auto same = [&](const HookEvent &e) { return sameKey(c, scan, e.code, e.scan); };
    for (WaitingKey &w : m_keys)
        if (!w.known && w.e.down == down && same(w.e)) {
            w.e.dev = dev;
            w.known = true;
            break;
        }
    flushKeys(Clock::us());
    for (size_t i = 0; i < m_wait.size(); ++i) {
        if (m_wait[i].late == down || !same(m_wait[i].e)) continue;
        Waiting w = m_wait[i];
        m_wait.erase(m_wait.begin() + qsizetype(i));
        decide(w, dev);
        break;
    }
}

void Hook::decide(Waiting &w, int dev) {
    QVector<int> hits;
    for (const int i : std::as_const(w.hots))
        if (dev >= 0 && fits && fits(dev, w.table->hots[i].from)) hits.append(i);
    const int s = slot(w.e.code);
    w.e.dev = dev;
    if (hits.isEmpty()) {
        if (!w.held) return;
        if (!w.late) m_swallowed[s] = false;  // its release goes through by itself
        resend(w.e.code, true, w.wheel);
        if (w.late || w.up) resend(w.e.code, false, 0);
        return;
    }
    w.e.type = HookEvent::Hot;
    for (const int i : std::as_const(hits)) {
        w.e.index = i;
        w.e.down = true;
        post(w.e);
    }
    if (w.late || w.up || Keys::isWheel(w.e.code)) {
        w.e.down = false;
        w.e.us = qMax(w.up, w.e.us);
        for (const int i : std::as_const(hits)) {
            w.e.index = i;
            post(w.e);
        }
        return;
    }
    Engaged &g = m_engagedHot[w.e.code];
    if (g.gen != w.table->gen) g.hots.clear();
    g.gen = w.table->gen;
    g.hots += hits;
}

// dev: where it came from, or Ask.
bool Hook::handle(Keys::Code c, bool down, quint32 scan, int x, int y, bool caps, int dev, int wheel) {
    const std::shared_ptr<const Table> table = std::atomic_load(&m_table);
    const int s = slot(c);
    const bool repeat = down && m_down[s];
    if (down && !repeat) {
        // a modifier whose release was missed (Win+L, a UAC prompt) must not count as held
        for (const int vk : {VK_LCONTROL, VK_RCONTROL, VK_LSHIFT, VK_RSHIFT, VK_LMENU, VK_RMENU, VK_LWIN, VK_RWIN}) {
            const int ms = slot(Keys::make(0, quint32(vk)));
            if (m_down[ms] && !m_swallowed[ms] && !m_ourUp[ms] && !(GetAsyncKeyState(vk) & 0x8000) && m_threadId) m_down[ms] = false;
        }
    }
    m_down[s] = down;
    if (Keys::modOf(c)) m_ourUp[s] = false;

    HookEvent e{HookEvent::Key};
    e.code = c;
    e.down = down;
    e.repeat = repeat;
    e.mods = mods(c);
    e.caps = caps;
    e.scan = scan;
    e.x = x, e.y = y;
    e.us = Clock::us();
    e.gen = table->gen;
    if (dev != Ask) e.dev = dev;
    if (!m_wait.empty()) expire(e.us);

    // ---- accessibility: modifiers one after another, keys that bounce
    const qint64 sinceUp = m_upAt[s] ? e.us - m_upAt[s] : INT64_MAX;
    if (!down) m_upAt[s] = e.us;
    const bool bounced = down && !repeat && table->bounceMs > 0 && !Keys::isWheel(c) && sinceUp < table->bounceMs * 1000ll;
    quint8 latched = 0;
    if (table->sticky) {
        if (const quint8 m = Keys::modOf(c)) {
            if (down && !repeat) m_tapping |= m;
            else if (!down && (m_tapping & m)) {
                m_tapping &= quint8(~m);
                if (e.us - m_latchedAt > 5000000) m_latched = 0;
                m_latched |= m;
                m_latchedAt = e.us;
            }
        } else if (down && !repeat) {
            m_tapping = 0;
            if (e.us - m_latchedAt <= 5000000) latched = m_latched;
            m_latched = 0;
        }
    }

    // ---- the release of something that was swallowed is swallowed too
    if (!down) {
        const auto hot = m_engagedHot.constFind(c);
        if (hot != m_engagedHot.constEnd()) {
            e.type = HookEvent::Hot;
            e.gen = hot->gen;  // the table may have been replaced since
            for (const int i : hot->hots) {
                e.index = i;
                post(e);
            }
            e.gen = table->gen;
            m_engagedHot.erase(hot);
        }
        const auto bind = m_engagedBind.constFind(c);
        if (bind != m_engagedBind.constEnd()) {
            e.type = HookEvent::Bind;
            e.index = *bind;
            post(e);
            m_engagedBind.erase(bind);
        }
        bool eaten = m_swallowed[s];
        m_swallowed[s] = false;
        for (Waiting &w : m_wait)
            if (w.e.code == c && !w.up) {
                w.up = e.us;
                if (w.late) eaten = false;  // this one has to go through: it's what tells the device
                wantTime();
            }
        if (m_capture) {
            e.type = HookEvent::Capture;
            post(e);
            return true;
        }
        if (!eaten && (m_recording || table->typing)) key(e, dev);
        return eaten;
    }

    if (m_capture) {
        if (c == Keys::mouse(Keys::LButton)) return false;  // clicking elsewhere ends the capture
        e.type = HookEvent::Capture;
        if (!repeat) post(e);
        m_swallowed[s] = true;
        return true;
    }
    if (repeat) {
        if (m_engagedBind.contains(c)) {
            e.type = HookEvent::Bind;
            e.index = m_engagedBind.value(c);
            post(e);
        } else if (!m_swallowed[s] && (m_recording || table->typing)) key(e, dev);
        return m_swallowed[s];
    }

    // ---- hotkeys
    const bool quiet = m_suspended || m_recording || m_watchQuiet;
    bool asked = false;  // a hotkey that has to know the device first
    const auto it = table->byCode.constFind(c);
    if (it != table->byCode.constEnd()) {
        QVector<int> hits;
        bool system = false;
        const auto find = [&](quint8 mods) {
            bool held = false;
            hits.clear();
            for (const int i : *it) {
                const Hot &h = table->hots[i];
                if (quiet && !h.system) continue;
                if (h.combo.hold && !m_down[slot(h.combo.hold)]) continue;
                if (!h.any && h.combo.mods != mods) continue;
                if (h.any && (h.combo.mods & mods) != h.combo.mods) continue;
                if (h.combo.hold && !held) {  // "A & B" wins over plain "B"
                    held = true;
                    hits.clear();
                }
                if (held && !h.combo.hold) continue;
                hits.append(i);
                system |= h.system;
            }
        };
        find(e.mods | latched);
        if (hits.isEmpty() && latched) find(e.mods);
        Waiting w;
        for (int k = 0; k < hits.size();) {
            const Hot &h = table->hots[hits[k]];
            if (h.from.isEmpty() || (dev == Ask ? h.sure : fits && fits(dev, h.from))) {
                ++k;
                continue;
            }
            if (dev == Ask && rawOn(c)) w.hots.append(hits[k]);
            hits.removeAt(k);
        }
        asked = !w.hots.isEmpty();
        if (!hits.isEmpty() && bounced && !system) {
            for (const int i : std::as_const(hits)) m_swallowed[s] |= table->hots[i].block && !asked;
            return m_swallowed[s];
        }
        const bool mouse = Keys::kind(c) == Keys::Mouse;
        if (asked && !bounced) {
            bool block = false;
            for (const int i : std::as_const(w.hots)) {
                block |= table->hots[i].block;
                w.late |= table->hots[i].late && table->hots[i].block && !mouse && hits.isEmpty();
            }
            w.e = e;
            w.table = table;
            w.held = w.late || (block && mouse && m_mouseAfter);
            w.wheel = wheel;
            if (Keys::isWheel(c)) w.up = e.us;
            m_wait.push_back(w);
            wantTime();
        }
        if (!hits.isEmpty()) {
            bool block = false;
            e.type = HookEvent::Hot;
            for (const int i : hits) {
                e.index = i;
                post(e);
                block |= table->hots[i].block;
            }
            m_engagedHot.insert(c, {table->gen, hits});
            if (asked && !mouse) block = false;  // a key that's kept from programs doesn't tell where it came from
            if (block) {
                // without this, letting go of Win or Alt afterwards would open the Start menu or a menu bar
                if ((e.mods & (Keys::Win | Keys::Alt)) && m_threadId) WinOutput::maskModifier();
                m_swallowed[s] = true;
                return true;
            }
        }
        if (asked && w.held) {
            if (mouse && (e.mods & (Keys::Win | Keys::Alt)) && m_threadId) WinOutput::maskModifier();
            m_swallowed[s] = true;
            return true;
        }
    }

    // ---- bindings of the profile
    if (!quiet && !asked && !m_open && !table->layers.isEmpty()) {  // in the open both would come, the key and what it's bound to
        int l = m_layer;
        const int once = m_oneShot;
        if (once >= 0 && !Keys::modOf(c)) {
            l = once;
            m_oneShot = -1;
        }
        if (l >= table->layers.size() || l < 0 || !table->layers[l].contains(c)) l = 0;  // layers are see-through
        if (table->layers[l].contains(c)) {
            if (bounced) return m_swallowed[s] = true;
            e.type = HookEvent::Bind;
            e.index = l;
            post(e);
            m_engagedBind.insert(c, l);
            m_swallowed[s] = true;
            return true;
        }
    }
    if (m_recording || table->typing) key(e, dev);
    return false;
}
