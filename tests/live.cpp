// What only shows with a real window in front and real hooks: for a few seconds, when nobody is at the PC.
// Presses F21 to F24 and nothing else, only while its own window is in front; macros and settings of its own.
//   eglive
#include <QApplication>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>

#include "core/defs.h"
#include "core/model.h"
#include "engine/engine.h"
#include "ui/access.h"
#include "ui/bindpage.h"
#include "ui/mainwindow.h"
#include "ui/theme.h"

#include <windows.h>
#include <shellapi.h>

struct Count : Output {
    std::atomic<int> keys{0};
    void key(Keys::Code, bool down) override { keys += down; }
    void button(Keys::Code, bool) override {}
    void wheel(int, int) override {}
    void moveTo(int, int) override {}
    void moveBy(int, int) override {}
    void text(const QString &) override {}
    QPoint cursor() override { return {400, 300}; }
};

struct Window : QObject {  // what the window itself gets
    int got = 0;
    bool eventFilter(QObject *, QEvent *e) override {
        if (e->type() == QEvent::KeyPress) {
            const quint32 vk = static_cast<QKeyEvent *>(e)->nativeVirtualKey();
            got += vk >= VK_F21 && vk <= VK_F24;
        }
        return false;
    }
};

static int failures = 0;
#define CHECK(x) \
    do { \
        const bool ok = (x); \
        failures += !ok; \
        qInfo("%s  %s", ok ? "ok    " : "FAILED", #x); \
    } while (0)

static bool ours() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

static void send(int f, bool down) {
    INPUT i{};
    i.type = INPUT_KEYBOARD;
    i.ki.wVk = WORD(VK_F21 + f - 21);
    i.ki.wScan = WORD(f == 24 ? 0x76 : 0x6C + f - 21);
    i.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
    SendInput(1, &i, sizeof i);
}

static void press(int f, int hold = 80) {
    if (!ours()) {
        qInfo("lost the front: stopped");
        std::exit(3);
    }
    send(f, true);
    QTest::qWait(hold);
    send(f, false);
    QTest::qWait(60);
}

int main(int argc, char **argv) {
    qputenv("EG_NO_XINPUT", "1");
    QUERY_USER_NOTIFICATION_STATE st;
    SHQueryUserNotificationState(&st);
    if (st == QUNS_RUNNING_D3D_FULL_SCREEN || st == QUNS_BUSY) return qInfo("something is full screen: not now"), 2;
    for (int i = 0;; ++i) {
        LASTINPUTINFO li{sizeof li, 0};
        GetLastInputInfo(&li);
        if (GetTickCount() - li.dwTime > 3000) break;
        if (i > 900) return qInfo("someone is at the PC: not now"), 2;
        Sleep(100);
    }
    QApplication app(argc, argv);
    Access::install(app, {});
    Theme::apply(app);
    QTemporaryDir tmp;
    Library lib(tmp.path());
    lib.load();
    lib.setSetting(QStringLiteral("updateAuto"), false);
    lib.setSetting(QStringLiteral("autoCap"), false);
    lib.setSetting(QStringLiteral("failKeys"), QStringLiteral("F24"));
    lib.setSetting(QStringLiteral("failSecs"), 0.6);
    const auto macro = [&](const char *name, const QString &keys, const QString &device, const Actions &a) {
        Macro m;
        m.id = newId();
        m.name = QString::fromLatin1(name);
        m.actions = a;
        if (!keys.isEmpty()) m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", keys}}, true}};
        if (!device.isEmpty()) m.devices.list = {{device, device, true, false}};
        lib.macros.append(m);
        return m.id;
    };
    const Action tap = makeAction(QStringLiteral("key.tap"), {{"keys", "A"}, {"hold", 0}});
    macro("limited", QStringLiteral("F22"), QStringLiteral("software"), {tap});
    macro("limited to another one", QStringLiteral("F23"), QStringLiteral("kb:FFFF:0001"), {tap});
    macro("free", QStringLiteral("F21"), {}, {tap, tap, tap});
    const QString longOne = macro("long", {}, {}, {makeAction(QStringLiteral("delay"), {{"ms", 20000}})});
    Engine e(&lib);
    auto out = std::make_unique<Count>();
    Count *count = out.get();
    e.setOutput(std::move(out));
    e.start(true);
    if (e.blocked()) return qInfo("a blocked game is running: not now"), 2;
    MainWindow w(&lib, &e, false);
    w.resize(1100, 720);
    const HWND before = GetForegroundWindow(), me = HWND(w.winId());
    // a hotkey of its own lets it come to the front
    RegisterHotKey(me, 99, 0, VK_F24);
    w.show();
    send(24, true), send(24, false);
    QTest::qWait(150);
    SetForegroundWindow(me);
    UnregisterHotKey(me, 99);
    w.activateWindow();
    QTest::qWait(400);
    if (!ours()) return qInfo("the window didn't come to the front"), 2;
    qInfo("window in front: %d; hook in: %d", w.isActiveWindow(), e.hook().working());
    Window got;
    app.installEventFilter(&got);

    // ---- hotkeys in this window, while there are some that need raw input
    press(21);
    CHECK(count->keys == 3);
    press(22);
    CHECK(count->keys == 4);
    press(23);
    CHECK(count->keys == 4);

    // ---- choosing a key
    {
        QSignalSpy caught(&e, &Engine::captured);
        e.setCapture(true);
        QTest::qWait(60);
        const int was = got.got;
        press(21);
        CHECK(caught.size() == 2);       // down and up
        CHECK(got.got == was);           // and kept from the window
        e.setCapture(false);
        QTest::qWait(60);
        CHECK(count->keys == 4);
    }

    // ---- the emergency stop
    e.startMacro(longOne, {});
    QTest::qWait(80);
    CHECK(e.anythingRuns());
    press(24, 1100);
    CHECK(!e.anythingRuns());

    // ---- the check
    w.setPage(QStringLiteral("devices"));
    DevicesPage *dp = w.devices();
    dp->show(1);
    QTest::qWait(60);
    dp->keys()->setRunning(true);
    QTest::qWait(200);
    const int ran = count->keys;
    press(21), press(22), press(23);
    QTest::qWait(250);
    auto *rows = dp->keys()->findChild<QTreeWidget *>();
    for (int i = rows->topLevelItemCount() - 1; i >= 0; --i) qInfo("        %s | %s | %s", qPrintable(rows->topLevelItem(i)->text(1)), qPrintable(rows->topLevelItem(i)->text(2)), qPrintable(rows->topLevelItem(i)->text(3)));
    CHECK(rows->topLevelItemCount() == 3);
    CHECK(rows->topLevelItemCount() == 3 && rows->topLevelItem(2)->text(1) == QLatin1String("F21") && rows->topLevelItem(2)->text(2) == Device::software().name);
    CHECK(count->keys == ran);           // hotkeys rest
    send(24, true);
    QTest::qWait(60);
    CHECK(e.hook().isDown(Keys::fromName(QStringLiteral("F24"))));
    send(24, false);
    QTest::qWait(60);
    CHECK(!e.hook().isDown(Keys::fromName(QStringLiteral("F24"))));
    // a key that only the window gets counts as well (made up: nothing is pressed)
    const auto windowOnly = [&](quint32 vk, quint32 scan, int key, bool down) {
        QKeyEvent k(down ? QEvent::KeyPress : QEvent::KeyRelease, key, Qt::NoModifier, scan, vk, 0);
        QApplication::sendEvent(dp->keys()->findChild<KeyboardView *>(), &k);
    };
    windowOnly(VK_F12, 0x58, Qt::Key_F12, true);
    QTest::qWait(70);
    windowOnly(VK_F12, 0x58, Qt::Key_F12, false);
    QTest::qWait(250);
    CHECK(rows->topLevelItemCount() == 5 && rows->topLevelItem(0)->text(1) == QLatin1String("F12") && rows->topLevelItem(0)->text(3) != QLatin1String("held"));
    // Esc held for two seconds ends the check
    windowOnly(VK_ESCAPE, 0x01, Qt::Key_Escape, true);
    QTest::qWait(1500);
    CHECK(dp->keys()->running());
    QTest::qWait(900);
    CHECK(!dp->keys()->running());
    QTest::qWait(100);
    press(21);
    CHECK(count->keys == ran + 3);       // and work again

    // ---- the list of devices
    dp->show(0);
    QTest::qWait(150);
    press(21);
    CHECK(count->keys == ran + 6);

    app.removeEventFilter(&got);
    w.hide();
    if (before) SetForegroundWindow(before);
    if (!failures) qInfo("all fine");
    return failures ? 1 : 0;
}
