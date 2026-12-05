#include "engine/output.h"

#include <QVarLengthArray>
#include "engine/winutil.h"
#include <QVector>
#include <utility>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

bool WinOutput::scanCodesOnly = false;

void Output::send(const OutEv *e, int n) {  // one by one
    QString t;
    for (int i = 0; i < n; ++i) {
        if (e[i].type == OutEv::Text) {
            t += QChar(ushort(e[i].code));
            if (i + 1 < n && e[i + 1].type == OutEv::Text) continue;
            text(t);
            t.clear();
            continue;
        }
        switch (e[i].type) {
        case OutEv::Key: key(e[i].code, e[i].down); break;
        case OutEv::Button: button(e[i].code, e[i].down); break;
        case OutEv::Wheel: wheel(e[i].x, e[i].y); break;
        case OutEv::MoveTo: moveTo(e[i].x, e[i].y); break;
        case OutEv::MoveBy: moveBy(e[i].x, e[i].y); break;
        default: break;
        }
    }
}

// One by one, each as soon as the game can take it. Once stopped, only releases go out.
void Batch::paced(const OutEv &e) {
    if (!m_pace->wait(e) && (e.down || (e.type != OutEv::Key && e.type != OutEv::Button))) return;
    ++m_total;
    m_real->send(&e, 1);
    m_pace->sent(e);
}

void Batch::put(const OutEv &e) {
    if (m_on) m_ev.append(e);
    else if (m_pace && m_pace->on()) paced(e);
    else {
        ++m_total;
        m_real->send(&e, 1);
    }
}

void Batch::send(const OutEv *e, int n) {
    if (m_on)
        for (int i = 0; i < n; ++i) m_ev.append(e[i]);
    else if (m_pace && m_pace->on())
        for (int i = 0; i < n; ++i) paced(e[i]);
    else {
        m_total += n;
        m_real->send(e, n);
    }
}

void Batch::text(const QString &s) {
    if (!m_on && m_pace && m_pace->on()) {
        for (const QChar c : s) paced({OutEv::Text, true, c.unicode()});
        return;
    }
    if (!m_on) {
        m_total += s.size();
        m_real->text(s);
        return;
    }
    for (const QChar c : s) m_ev.append({OutEv::Text, true, c.unicode()});
}

// Stopped: no more presses. A release still goes out, because the press before it may have been sent already.
void Batch::drop() {
    onlyReleases();
    flush();
}

void Batch::onlyReleases() {
    m_ev.removeIf([](const OutEv &e) { return e.down || (e.type != OutEv::Key && e.type != OutEv::Button); });
}

int Batch::flush() {
    const int n = int(m_ev.size());
    if (!n) return 0;
    if (m_pace && m_pace->on()) {
        const QVector<OutEv> ev = std::exchange(m_ev, {});
        for (const OutEv &e : ev) paced(e);
        return n;
    }
    m_real->send(m_ev.constData(), n);
    m_total += n;
    m_ev.clear();  // keeps its memory
    return n;
}

static void send(INPUT *in, int n) { SendInput(UINT(n), in, sizeof(INPUT)); }

static INPUT keyInput(WORD vk, WORD scan, DWORD flags) {
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.wScan = scan;
    in.ki.dwFlags = flags;
    in.ki.dwExtraInfo = EG_SIGNATURE;
    return in;
}

static INPUT mouseInput(DWORD flags, LONG dx = 0, LONG dy = 0, DWORD data = 0) {
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dx = dx;
    in.mi.dy = dy;
    in.mi.mouseData = data;
    in.mi.dwFlags = flags;
    in.mi.dwExtraInfo = EG_SIGNATURE;
    return in;
}

static HKL foregroundLayout() {
    const HWND w = GetForegroundWindow();
    return GetKeyboardLayout(w ? GetWindowThreadProcessId(w, nullptr) : 0);
}

// Turns one thing to send into what Windows takes.
static void encode(const OutEv &e, QVarLengthArray<INPUT, 600> &out, HKL layout) {
    switch (e.type) {
    case OutEv::Key: {
        const WORD vk = Keys::vk(e.code);
        if (!vk || Keys::kind(e.code) != Keys::Keyboard) return;
        WORD scan = WORD(MapVirtualKeyExW(vk, MAPVK_VK_TO_VSC, layout));
        if (vk == VK_PAUSE || vk == VK_NUMLOCK) scan = 0x45;
        if (vk == VK_SNAPSHOT) scan = 0x37;
        DWORD flags = e.down ? 0 : KEYEVENTF_KEYUP;
        if (Keys::extended(e.code)) flags |= KEYEVENTF_EXTENDEDKEY;
        // the virtual key for ordinary apps and the scan code for games, in one event
        if (WinOutput::scanCodesOnly && scan && vk != VK_PAUSE) flags |= KEYEVENTF_SCANCODE;
        out.append(keyInput(vk, scan, flags));
        return;
    }
    case OutEv::Button: {
        DWORD f = 0, data = 0;
        const bool down = e.down;
        switch (Keys::vk(e.code)) {
        case Keys::LButton: f = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP; break;
        case Keys::RButton: f = down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP; break;
        case Keys::MButton: f = down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP; break;
        case Keys::XButton1: f = down ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP; data = XBUTTON1; break;
        case Keys::XButton2: f = down ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP; data = XBUTTON2; break;
        case Keys::WheelUp: if (down) encode({OutEv::Wheel, true, 0, 0, 120}, out, layout); return;
        case Keys::WheelDown: if (down) encode({OutEv::Wheel, true, 0, 0, -120}, out, layout); return;
        case Keys::WheelLeft: if (down) encode({OutEv::Wheel, true, 0, -120, 0}, out, layout); return;
        case Keys::WheelRight: if (down) encode({OutEv::Wheel, true, 0, 120, 0}, out, layout); return;
        default: return;
        }
        // "left" is the primary button to SendInput, but the hooks and the user mean the physical one
        if (GetSystemMetrics(SM_SWAPBUTTON)) {
            if (f & (MOUSEEVENTF_LEFTDOWN | MOUSEEVENTF_LEFTUP)) f = down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
            else if (f & (MOUSEEVENTF_RIGHTDOWN | MOUSEEVENTF_RIGHTUP)) f = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
        }
        out.append(mouseInput(f, 0, 0, data));
        return;
    }
    case OutEv::Wheel:
        if (e.y) out.append(mouseInput(MOUSEEVENTF_WHEEL, 0, 0, DWORD(e.y)));
        if (e.x) out.append(mouseInput(MOUSEEVENTF_HWHEEL, 0, 0, DWORD(e.x)));
        return;
    case OutEv::MoveTo: {
        const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        const int vw = qMax(1, GetSystemMetrics(SM_CXVIRTUALSCREEN)), vh = qMax(1, GetSystemMetrics(SM_CYVIRTUALSCREEN));
        // the middle of the pixel, so rounding always lands on it
        const LONG nx = LONG((qint64(e.x - vx) * 65536 + 32768) / vw), ny = LONG((qint64(e.y - vy) * 65536 + 32768) / vh);
        out.append(mouseInput(MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK, nx, ny));
        return;
    }
    case OutEv::MoveBy:
        if (e.x || e.y) out.append(mouseInput(MOUSEEVENTF_MOVE, e.x, e.y));
        return;
    case OutEv::Text: {
        const WORD ch = WORD(e.code);
        if (ch == '\r') return;
        if (ch == '\n' || ch == '\t') {
            const WORD vk = ch == '\n' ? VK_RETURN : VK_TAB, scan = WORD(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
            out.append(keyInput(vk, scan, 0));
            out.append(keyInput(vk, scan, KEYEVENTF_KEYUP));
        } else {
            out.append(keyInput(0, ch, KEYEVENTF_UNICODE));
            out.append(keyInput(0, ch, KEYEVENTF_UNICODE | KEYEVENTF_KEYUP));
        }
        return;
    }
    }
}

void WinOutput::send(const OutEv *e, int n) {
    QVarLengthArray<INPUT, 600> in;
    bool keys = false;
    for (int i = 0; i < n && !keys; ++i) keys = e[i].type == OutEv::Key;
    const HKL layout = keys ? foregroundLayout() : nullptr;
    for (int i = 0; i < n; ++i) {
        encode(e[i], in, layout);
        if (in.size() >= 512) {
            ::send(in.data(), int(in.size()));
            in.clear();
        }
    }
    if (!in.isEmpty()) ::send(in.data(), int(in.size()));
}

static void one(WinOutput *o, const OutEv &e) { o->send(&e, 1); }
void WinOutput::key(Keys::Code c, bool down) { one(this, {OutEv::Key, down, c}); }
void WinOutput::button(Keys::Code c, bool down) { one(this, {OutEv::Button, down, c}); }
void WinOutput::wheel(int dx, int dy) { one(this, {OutEv::Wheel, true, 0, dx, dy}); }
void WinOutput::moveTo(int x, int y) { one(this, {OutEv::MoveTo, true, 0, x, y}); }
void WinOutput::moveBy(int dx, int dy) { one(this, {OutEv::MoveBy, true, 0, dx, dy}); }

void WinOutput::text(const QString &s) {
    QVector<OutEv> ev;
    ev.reserve(s.size());
    for (const QChar c : s) ev.append({OutEv::Text, true, c.unicode()});
    send(ev.constData(), int(ev.size()));
}

QPoint WinOutput::cursor() {
    POINT p{};
    GetCursorPos(&p);
    return {p.x, p.y};
}

void WinOutput::maskModifier() {
    INPUT in[2] = {keyInput(0xE8, 0, 0), keyInput(0xE8, 0, KEYEVENTF_KEYUP)};  // 0xE8 is assigned to nothing
    ::send(in, 2);
}

// ----------------------------------------------------------------------------------- a window in the background
PostOutput::PostOutput(quintptr hwnd, const Clock::Signal *stop) : m_stop(stop), m_hwnd(hwnd) {
    const HWND h = HWND(hwnd);
    RECT r{};
    GetClientRect(h, &r);
    POINT p{(r.left + r.right) / 2, (r.top + r.bottom) / 2};
    ClientToScreen(h, &p);
    m_at = {p.x, p.y};
}

bool PostOutput::post(quintptr to, unsigned msg, quintptr w, qintptr l) {
    if (PostMessageW(HWND(to), msg, WPARAM(w), LPARAM(l))) {
        keepUp(to);
        return true;
    }
    if (!IsWindow(HWND(m_hwnd))) m_gone = true;
    return false;
}

// What's posted waits in the program's queue until it gets round to it. Sent faster than it takes them (F over and over
// into a slow program), thousands would pile up there and go on arriving long after the macro was stopped. So each one
// waits until the window answers: it does once it's done with what it was doing, and then at most one or two are waiting.
void PostOutput::keepUp(quintptr to) {
    DWORD_PTR r;
    while (!(m_stop && m_stop->isSet())) {
        const ULONGLONG t = GetTickCount64();
        if (SendMessageTimeoutW(HWND(to), WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 25, &r)) return;
        if (!IsWindow(HWND(to))) return;
        if (GetTickCount64() - t < 10) Sleep(25);  // hung: it says so at once
    }
}

quintptr PostOutput::focus() {
    const qint64 now = qint64(GetTickCount64());
    if (!m_focus || now - m_focusAt > 100 || !IsWindow(HWND(m_focus))) m_focus = Win::focusIn(m_hwnd), m_focusAt = now;
    return m_focus;
}

quintptr PostOutput::mouseKeys() const { return m_buttons | (m_shift ? MK_SHIFT : 0) | (m_ctrl ? MK_CONTROL : 0); }

quintptr PostOutput::under(QPoint *client) {
    HWND h = m_capture && IsWindow(HWND(m_capture)) ? HWND(m_capture) : HWND(m_hwnd);
    POINT p{m_at.x(), m_at.y()};
    ScreenToClient(h, &p);
    if (!m_capture)
        for (;;) {  // down to the control that is really there
            const HWND c = ChildWindowFromPointEx(h, p, CWP_SKIPINVISIBLE | CWP_SKIPDISABLED | CWP_SKIPTRANSPARENT);
            if (!c || c == h) break;
            MapWindowPoints(h, c, &p, 1);
            h = c;
        }
    *client = {p.x, p.y};
    return quintptr(h);
}

void PostOutput::key(Keys::Code c, bool down) {
    if (Keys::kind(c) != Keys::Keyboard) return;
    UINT vk = Keys::vk(c);
    if (!vk) return;
    const bool ext = Keys::extended(c);
    // what a real keyboard gives a program: Shift, Ctrl and Alt without left or right
    if (vk == VK_LSHIFT || vk == VK_RSHIFT) vk = VK_SHIFT;
    else if (vk == VK_LCONTROL || vk == VK_RCONTROL) vk = VK_CONTROL;
    else if (vk == VK_LMENU || vk == VK_RMENU) vk = VK_MENU;
    if (vk == VK_SHIFT) m_shift = down;
    else if (vk == VK_CONTROL) m_ctrl = down;
    else if (vk == VK_MENU) m_alt = down;
    // with Alt (not AltGr, which is Ctrl+Alt) and for F10, Windows sends the "system" kind
    const bool sys = (m_alt || vk == VK_MENU || vk == VK_F10) && !m_ctrl;
    const UINT msg = sys ? (down ? WM_SYSKEYDOWN : WM_SYSKEYUP) : (down ? WM_KEYDOWN : WM_KEYUP);
    qintptr l = 1 | (qintptr(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC) & 0xff) << 16);
    if (ext) l |= qintptr(1) << 24;
    if (m_alt && sys) l |= qintptr(1) << 29;
    if (!down) l |= (qintptr(1) << 30) | (qintptr(1) << 31);
    post(focus(), msg, vk, l);
}

void PostOutput::text(const QString &s) {
    const quintptr f = focus();
    for (const QChar c : s)
        if (c != QLatin1Char('\r')) post(f, WM_CHAR, c == QLatin1Char('\n') ? L'\r' : c.unicode(), 1);
}

void PostOutput::moveTo(int x, int y) {
    m_at = {x, y};
    QPoint p;
    const quintptr h = under(&p);
    post(h, WM_MOUSEMOVE, mouseKeys(), MAKELPARAM(p.x(), p.y()));
}

void PostOutput::wheel(int dx, int dy) {
    QPoint p;
    const quintptr h = under(&p);
    const LPARAM at = MAKELPARAM(m_at.x(), m_at.y());  // the wheel's messages are in screen coordinates
    if (dy) post(h, WM_MOUSEWHEEL, MAKEWPARAM(WORD(mouseKeys()), WORD(short(dy))), at);
    if (dx) post(h, WM_MOUSEHWHEEL, MAKEWPARAM(WORD(mouseKeys()), WORD(short(dx))), at);
}

void PostOutput::button(Keys::Code c, bool down) {
    UINT d, u, dbl;
    quint32 mk;
    WORD x = 0;
    switch (Keys::vk(c)) {
    case Keys::LButton: d = WM_LBUTTONDOWN, u = WM_LBUTTONUP, dbl = WM_LBUTTONDBLCLK, mk = MK_LBUTTON; break;
    case Keys::RButton: d = WM_RBUTTONDOWN, u = WM_RBUTTONUP, dbl = WM_RBUTTONDBLCLK, mk = MK_RBUTTON; break;
    case Keys::MButton: d = WM_MBUTTONDOWN, u = WM_MBUTTONUP, dbl = WM_MBUTTONDBLCLK, mk = MK_MBUTTON; break;
    case Keys::XButton1: d = WM_XBUTTONDOWN, u = WM_XBUTTONUP, dbl = WM_XBUTTONDBLCLK, mk = MK_XBUTTON1, x = XBUTTON1; break;
    case Keys::XButton2: d = WM_XBUTTONDOWN, u = WM_XBUTTONUP, dbl = WM_XBUTTONDBLCLK, mk = MK_XBUTTON2, x = XBUTTON2; break;
    case Keys::WheelUp: if (down) wheel(0, 120); return;
    case Keys::WheelDown: if (down) wheel(0, -120); return;
    case Keys::WheelLeft: if (down) wheel(-120, 0); return;
    case Keys::WheelRight: if (down) wheel(120, 0); return;
    default: return;
    }
    // the physical left button, as everywhere in Keyrondo: with the buttons swapped, programs hear of the right one
    if (GetSystemMetrics(SM_SWAPBUTTON) && (mk == MK_LBUTTON || mk == MK_RBUTTON)) {
        const bool left = mk == MK_LBUTTON;
        d = left ? WM_RBUTTONDOWN : WM_LBUTTONDOWN, u = left ? WM_RBUTTONUP : WM_LBUTTONUP, dbl = left ? WM_RBUTTONDBLCLK : WM_LBUTTONDBLCLK;
        mk = left ? MK_RBUTTON : MK_LBUTTON;
    }
    QPoint p;
    const quintptr h = under(&p);
    UINT msg = down ? d : u;
    if (down) {
        // a second press soon after, in the same place: Windows makes it a double click for windows that want them
        const qint64 now = qint64(GetTickCount64());
        if (m_lastMsg == d && m_lastWnd == h && now - m_lastTime <= qint64(GetDoubleClickTime()) && qAbs(m_lastAt.x() - p.x()) <= GetSystemMetrics(SM_CXDOUBLECLK) / 2 &&
            qAbs(m_lastAt.y() - p.y()) <= GetSystemMetrics(SM_CYDOUBLECLK) / 2 && (GetClassLongPtrW(HWND(h), GCL_STYLE) & CS_DBLCLKS)) {
            msg = dbl;
            m_lastMsg = 0;  // a third press is an ordinary one again
        } else m_lastMsg = d, m_lastWnd = h, m_lastAt = p, m_lastTime = now;
        m_buttons |= mk;
        if (!m_capture) m_capture = h;  // what was pressed hears of the release too, wherever the pointer is then
    } else m_buttons &= ~mk;
    post(h, msg, x ? MAKEWPARAM(WORD(mouseKeys()), x) : WPARAM(mouseKeys()), MAKELPARAM(p.x(), p.y()));
    if (!m_buttons) m_capture = 0;
}
