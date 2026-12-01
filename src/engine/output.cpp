#include "engine/output.h"

#include <QVarLengthArray>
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
