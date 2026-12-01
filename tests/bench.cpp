// How fast Windows really takes input. Opens a small window of its own, sends F24 to it, and stops at once when
// anything else comes to the front. Not part of the tests.
#include <QCoreApplication>
#include <QDir>
#include <QTemporaryDir>
#include <atomic>
#include <cstdio>
#include <thread>

#include "engine/engine.h"

#include <qt_windows.h>

static std::atomic<qint64> got{0}, lastGot{0};
static HWND window;
static std::atomic<int> wantRaw{0};  // 1: on, 2: off
static std::atomic<qint64> rawGot{0};

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if ((m == WM_KEYDOWN || m == WM_KEYUP) && w == VK_F24) {
        ++got;
        lastGot = Clock::us();
        return 0;
    }
    if (m == WM_INPUT) {
        RAWINPUT ri;
        UINT n = sizeof ri;
        if (GetRawInputData(reinterpret_cast<HRAWINPUT>(l), RID_INPUT, &ri, &n, sizeof(RAWINPUTHEADER)) != UINT(-1) && ri.header.dwType == RIM_TYPEKEYBOARD && ri.data.keyboard.ExtraInformation == EG_SIGNATURE) ++rawGot;
    }
    if (m == WM_DESTROY) PostQuitMessage(0);
    return DefWindowProcW(h, m, w, l);
}

struct Guarded : WinOutput {  // only ever sends to our own window
    std::atomic<qint64> sent{0};
    std::atomic<bool> lost{false};
    void send(const OutEv *e, int n) override {
        if (GetForegroundWindow() != window) {
            lost = true;
            return;
        }
        WinOutput::send(e, n);
        sent += n;
    }
};

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    LASTINPUTINFO li{sizeof li, 0};
    GetLastInputInfo(&li);
    const double idle = (GetTickCount() - li.dwTime) / 1000.0;
    if (idle < 20) return printf("someone is using the PC (idle %.0f s)\n", idle), 3;
    std::atomic<bool> ready{false};
    std::thread ui([&] {
        WNDCLASSW wc{};
        wc.lpfnWndProc = proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"EGBench";
        RegisterClassW(&wc);
        window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, wc.lpszClassName, L"Keyrondo: measuring", WS_POPUP | WS_CAPTION, 40, 40, 320, 80, nullptr, nullptr, wc.hInstance, nullptr);
        ShowWindow(window, SW_SHOW);
        const DWORD front = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
        AttachThreadInput(GetCurrentThreadId(), front, TRUE);
        SetForegroundWindow(window);
        AttachThreadInput(GetCurrentThreadId(), front, FALSE);
        ready = true;
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
    });
    std::thread raw([&] {  // on a window and a thread of its own, like the hook's
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        const HWND h = CreateWindowExW(0, L"EGBench", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
        int is = 0;
        MSG msg;
        while (wantRaw != 3) {
            if (is != wantRaw) {
                is = wantRaw;
                RAWINPUTDEVICE rd{1, 6, DWORD(is == 1 ? RIDEV_INPUTSINK : RIDEV_REMOVE), is == 1 ? h : nullptr};
                if (!RegisterRawInputDevices(&rd, 1, sizeof rd)) printf("raw input: error %lu\n", GetLastError());
            }
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        }
    });
    while (!ready) Sleep(5);
    Sleep(300);
    int rc = 0;
    if (GetForegroundWindow() != window) {
        printf("the window didn't come to the front\n");
        rc = 4;
    } else {
        QTemporaryDir dir;
        Library lib(dir.path());
        lib.load();
        lib.setSetting(QStringLiteral("blockGames"), false);
        Engine eng(&lib);
        auto *out = new Guarded;
        eng.setOutput(std::unique_ptr<Output>(out));
        eng.start(false);
        eng.hook().start();  // with the hooks in, as in real use
        Sleep(100);
        auto run = [&](const char *what, bool max, int rate, double hold, int ms, bool mouse = false, bool light = false) {
            Macro m;
            m.id = newId();
            m.name = QString::fromLatin1(what);
            m.actions = {makeAction(QStringLiteral("key.tap"), {{"keys", "F24"}, {"hold", hold}})};
            if (mouse) m.actions = {makeAction(QStringLiteral("mouse.turn"), {{"x", 1}, {"y", 0}}), makeAction(QStringLiteral("mouse.turn"), {{"x", -1}, {"y", 0}})};
            m.play.mode = PlayMode::Toggle;
            m.play.max = max;
            m.play.rate = rate;
            m.play.light = light;
            m.play.cap = rate ? Cap::Own : Cap::None;
            got = 0;
            out->sent = 0;
            const qint64 t0 = Clock::us();
            eng.startProgram(std::make_shared<Program>(Program::compile(m)), {});
            Sleep(DWORD(ms));
            const qint64 g = got, s = out->sent, t1 = Clock::us();
            eng.stopAll();
            while (!eng.runs().isEmpty()) Sleep(1);
            const qint64 t2 = Clock::us();
            Sleep(400);
            printf("%-34s sent %8.0f/s   arrived %8.0f/s   stopped after %5.1f ms   last one arrived %6.1f ms after that   lost %lld of %lld%s\n", what, double(s) * 1e6 / double(t1 - t0), double(g) * 1e6 / double(t1 - t0),
                   double(t2 - t1) / 1000, qMax(0.0, double(lastGot - t2) / 1000), out->sent.load() - got.load(), out->sent.load(), out->lost ? "   (interrupted)" : "");
            fflush(stdout);
        };
        {
            run("normal, hold 0", false, 0, 0, 800);
            run("limit 1000/s", true, 1000, 0, 800);
            run("maximum, 1 s", true, 0, 0, 1000);
            run("maximum, 4 s", true, 0, 0, 4000);
            run("even faster, 4 s", true, 0, 0, 4000, false, true);
            run("mouse movement, maximum", true, 0, 0, 600, true);
        }
        if (out->lost) {
            eng.hook().stop();
            PostMessageW(window, WM_CLOSE, 0, 0);
            wantRaw = 3;
            raw.join();
            ui.join();
            return 3;
        }
        // ---- the panic key during a flood, as if pressed by hand
        Macro m;
        m.id = newId();
        m.name = QStringLiteral("flood");
        m.actions = {makeAction(QStringLiteral("key.tap"), {{"keys", "F24"}})};
        m.play.mode = PlayMode::Toggle;
        for (const bool light : {false, true}) {
        m.play.max = true;
        m.play.light = light;
        eng.startProgram(std::make_shared<Program>(Program::compile(m)), {});
        Sleep(500);
        const bool out_ = eng.hook().light();
        const qint64 t = Clock::us();
        keybd_event(VK_LCONTROL, 0x1D, 0, 0), keybd_event(VK_LMENU, 0x38, 0, 0), keybd_event(VK_ESCAPE, 0x01, 0, 0);
        while (!eng.runs().isEmpty() && Clock::us() - t < 5000000) Sleep(0);
        const double stop = double(Clock::us() - t) / 1000;
        keybd_event(VK_ESCAPE, 0x01, KEYEVENTF_KEYUP, 0), keybd_event(VK_LMENU, 0x38, KEYEVENTF_KEYUP, 0), keybd_event(VK_LCONTROL, 0x1D, KEYEVENTF_KEYUP, 0);
        printf("panic key during a flood, own hook %s: stopped after %.1f ms%s\n", out_ ? "out" : "in", stop, eng.runs().isEmpty() ? "" : "  NOT STOPPED");
        if (!eng.runs().isEmpty()) rc = 5;
        eng.stopAll();
        Sleep(400);
        if (eng.hook().light() || !eng.hook().working()) printf("THE HOOK DIDN'T COME BACK\n"), rc = 6;
        }
        // ---- a toggle's own key while the hook is out
        m.play.max = m.play.light = true;
        Engine::Opts o;
        o.key = Keys::fromName(QStringLiteral("F23"));
        eng.startProgram(std::make_shared<Program>(Program::compile(m)), o);
        Sleep(700);
        const bool isOut = eng.hook().light();
        const qint64 t = Clock::us();
        keybd_event(VK_F23, 0, 0, 0);
        while (!eng.runs().isEmpty() && Clock::us() - t < 3000000) Sleep(0);
        printf("its own key, own hook %s: stopped after %.1f ms%s\n", isOut ? "out" : "in", double(Clock::us() - t) / 1000, eng.runs().isEmpty() ? "" : "  NOT STOPPED");
        keybd_event(VK_F23, 0, KEYEVENTF_KEYUP, 0);
        if (!isOut || !eng.runs().isEmpty()) rc = 7;
        eng.stopAll();
        Sleep(300);
        eng.hook().stop();
    }
    printf("raw input saw %lld of our own inputs\n", rawGot.load());
    wantRaw = 3;
    raw.join();
    PostMessageW(window, WM_CLOSE, 0, 0);
    ui.join();
    return rc;
}
