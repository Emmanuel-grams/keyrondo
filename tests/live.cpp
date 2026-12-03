// What only shows with a real window in front and real hooks: for a few seconds, when nobody is at the PC.
// Presses F21 to F24 and nothing else, only while its own window is in front; macros and settings of its own.
//   eglive
#include <QApplication>
#include <QCheckBox>
#include <QMap>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>

#include "core/defs.h"
#include "core/model.h"
#include "engine/assistant.h"
#include "engine/engine.h"
#include "ui/access.h"
#include "ui/bindpage.h"
#include "ui/mainwindow.h"
#include "ui/theme.h"
#include "ui/tools.h"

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
    QStringList seen;                // "+21", "-22", with Assistance
    QVector<qint64> at;
    bool eventFilter(QObject *o, QEvent *e) override {
        // once, where it arrives first: it's handed on to the parents as well
        if ((e->type() == QEvent::KeyPress || e->type() == QEvent::KeyRelease) && (!QApplication::focusWidget() || o == QApplication::focusWidget())) {
            const auto *k = static_cast<QKeyEvent *>(e);
            const quint32 vk = k->nativeVirtualKey();
            if (vk >= VK_F21 && vk <= VK_F24 && !k->isAutoRepeat()) {
                got += e->type() == QEvent::KeyPress;
                seen << (e->type() == QEvent::KeyPress ? QStringLiteral("+") : QStringLiteral("-")) + QString::number(vk - VK_F21 + 21);
                at << Clock::us();
            }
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

// as if by hand, for Assistance (EG_ASSIST_TEST)
static qint64 hand(int f, bool down) {
    if (!ours()) {
        qInfo("lost the front: stopped");
        std::exit(3);
    }
    INPUT i{};
    i.type = INPUT_KEYBOARD;
    i.ki.wVk = WORD(VK_F21 + f - 21);
    i.ki.wScan = WORD(f == 24 ? 0x76 : 0x6C + f - 21);
    i.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
    i.ki.dwExtraInfo = 0x7E57;
    const qint64 t = Clock::us();
    SendInput(1, &i, sizeof i);
    return t;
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
    qputenv("EG_SILENT", "1");  // nothing is said aloud, the loudness stays
    qputenv("EG_NO_XINPUT", "1");
    qputenv("EG_ASSIST_TEST", "1");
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
    {  // nothing paints while nothing changes: a repaint loop once kept a core busy, on the screen only
        struct Paints : QObject {
            int n = 0;
            QMap<QString, int> who;  // what painted, to say where a loop is
            bool eventFilter(QObject *o, QEvent *ev) override {
                if (ev->type() != QEvent::Paint) return false;
                ++n;
                ++who[QString::fromLatin1(o->metaObject()->className()) + QLatin1Char(' ') + o->objectName()];
                return false;
            }
        } paints;
        QTest::qWait(300);
        app.installEventFilter(&paints);
        QTest::qWait(800);
        app.removeEventFilter(&paints);
        qInfo("painted while idle: %d", paints.n);
        if (paints.n >= 10)
            for (auto it = paints.who.cbegin(); it != paints.who.cend(); ++it)
                if (it.value() > 2) qInfo("  %d × %s", it.value(), qPrintable(it.key()));
        CHECK(paints.n < 10);
    }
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

    // ---- the check on the Automation side
    w.setPage(QStringLiteral("flows"));
    w.setPage(QStringLiteral("devices"));
    CHECK(w.automation());
    dp->show(1);
    QTest::qWait(60);
    dp->keys()->setRunning(true);
    QTest::qWait(200);
    const int rowsBefore = rows->topLevelItemCount();
    press(22);
    QTest::qWait(250);
    CHECK(rows->topLevelItemCount() == rowsBefore + 1 && rows->topLevelItem(0)->text(1) == QLatin1String("F22") && rows->topLevelItem(0)->text(2) == Device::software().name);
    dp->keys()->setRunning(false);
    QTest::qWait(100);

    // ---- the list of devices
    dp->show(0);
    QTest::qWait(150);
    press(21);
    CHECK(count->keys == ran + 6);

    // ---- Assistance with the real hook: SOCD on F21 and F22
    {
        // no macros that need to know the keyboard: with raw input of the keyboard on, Windows leaves out the hook of a program
        // whose own window is in front, and Assistance with it
        lib.macros.clear();
        e.rebuild();
        w.setPage(QStringLiteral("macros"));   // the list of devices reads raw input as well
        QTest::qWait(250);
        // without Assistance first: how long a key takes to the window
        QVector<qint64> plain;
        for (int i = 0; i < 5; ++i) {
            got.seen.clear(), got.at.clear();
            const qint64 t = hand(23, true);
            QTest::qWait(40);
            if (!got.at.isEmpty()) plain << got.at[0] - t;
            hand(23, false);
            QTest::qWait(40);
        }
        Assist::Settings s = e.assistant()->settings();
        s.on = true;
        s.told = true;
        s.profiles[0].f = QJsonObject{{"socd", QJsonObject{{"on", true}, {"pairs", "F21 F22"}, {"mode", "last"}, {"back", true}}}};
        e.assistant()->setSettings(s);
        QTest::qWait(100);
        CHECK(e.hook().assisted());
        QVector<qint64> socd;
        for (int i = 0; i < 5; ++i) {
            got.seen.clear(), got.at.clear();
            hand(21, true);
            QTest::qWait(40);
            const qint64 t = hand(22, true);
            QTest::qWait(40);
            if (got.at.size() >= 3) socd << got.at[2] - t;   // F22 arriving, after F21 was let go
            hand(22, false);
            QTest::qWait(40);
            hand(21, false);
            QTest::qWait(60);
            if (i == 0) {
                QStringList said;
                for (const Assist::Note &n : e.assistant()->notes()->take()) said << Assist::noteText(n);
                qInfo("        Assistance said: %s", qPrintable(said.join(QStringLiteral(" | "))));
                qInfo("        the window got: %s", qPrintable(got.seen.join(QLatin1Char(' '))));
                CHECK(got.seen.join(QLatin1Char(' ')) == QLatin1String("+21 -21 +22 -22 +21 -21"));
            }
        }
        const auto median = [](QVector<qint64> v) { std::sort(v.begin(), v.end()); return v.isEmpty() ? -1 : v[v.size() / 2]; };
        qInfo("        then: %s", qPrintable(got.seen.join(QLatin1Char(' '))));
        qInfo("        to the window: %lld us without Assistance, %lld us with SOCD (median of 5)", median(plain), median(socd));
        CHECK(socd.size() == 5 && median(socd) < median(plain) + 3000);
        // off again: both go through, as they are
        e.assistant()->setOn(false);
        QTest::qWait(80);
        CHECK(!e.hook().assisted());
        got.seen.clear();
        hand(21, true), QTest::qWait(30), hand(22, true), QTest::qWait(30), hand(22, false), QTest::qWait(30), hand(21, false), QTest::qWait(60);
        CHECK(got.seen.join(QLatin1Char(' ')) == QLatin1String("+21 +22 -22 -21"));
    }

    // ---- the key tester: until it's stopped, keeping the keys from the window or letting them through
    {
        auto *tp = w.findChild<ToolsPage *>();
        w.setPage(QStringLiteral("tools"));
        tp->select(QStringLiteral("keys"));
        QTest::qWait(150);
        Tool *kt = tp->tool(QStringLiteral("keys"));
        auto *log = kt->findChild<QTreeWidget *>(QStringLiteral("keyLog"));
        auto *go = kt->findChild<QPushButton *>(QStringLiteral("keyStart"));
        QCheckBox *keep = nullptr;
        for (auto *c : kt->findChildren<QCheckBox *>())
            if (c->text().startsWith(QLatin1String("Keep the keys"))) keep = c;
        CHECK(log && go && keep && keep->isChecked());
        if (log && go && keep) {
            const auto line = [&](int i) {
                QStringList l;
                for (int c = 0; c < log->columnCount(); ++c) l << log->topLevelItem(i)->text(c);
                return l.join(QStringLiteral(" | "));
            };
            const int keys = count->keys;
            got.seen.clear();
            CHECK(toolKeyTesterRun(kt, true));
            QTest::qWait(60);
            press(21, 150);
            press(22, 60);
            QTest::qWait(150);
            for (int i = log->topLevelItemCount() - 1; i >= 0; --i) qInfo("        %s", qPrintable(line(i)));
            CHECK(log->topLevelItemCount() == 4);
            if (log->topLevelItemCount() == 4) {   // the newest on top
                const QTreeWidgetItem *d21 = log->topLevelItem(3), *u21 = log->topLevelItem(2), *u22 = log->topLevelItem(0);
                CHECK(d21->text(1) == QLatin1String("F21") && d21->text(3) == QLatin1String("down") && d21->text(9) == QLatin1String("kept"));
                CHECK(u21->text(1) == QLatin1String("F21") && u21->text(3) == QLatin1String("up") && u21->text(4).chopped(3).toInt() >= 130);
                CHECK(u22->text(1) == QLatin1String("F22") && u22->text(6) == QLatin1String("0x85") && u22->text(7) == QLatin1String("0x06d"));
            }
            CHECK(got.seen.isEmpty() && count->keys == keys);   // neither the window nor the macros got them
            // the emergency stop stops it, though the keys are kept: F24 is the stop for a moment
            lib.setSetting(QStringLiteral("hkPanic"), QStringLiteral("F24"));
            e.rebuild();
            QSignalSpy stopped(&e, &Engine::panicked);
            press(24, 60);
            QTest::qWait(150);
            CHECK(stopped.size() == 1 && go->text() == QLatin1String("Start"));
            lib.setSetting(QStringLiteral("hkPanic"), QStringLiteral("Ctrl+Alt+Esc"));
            e.rebuild();
            // let through: the window gets them as well
            keep->setChecked(false);
            const int before = log->topLevelItemCount();
            got.seen.clear();
            CHECK(toolKeyTesterRun(kt, true));
            QTest::qWait(60);
            press(23, 60);
            QTest::qWait(200);
            for (int i = log->topLevelItemCount() - before - 1; i >= 0; --i) qInfo("        %s", qPrintable(line(i)));
            CHECK(log->topLevelItemCount() == before + 2 && log->topLevelItem(0)->text(1) == QLatin1String("F23") && log->topLevelItem(0)->text(9) == QLatin1String("passed on"));
            CHECK(got.seen.join(QLatin1Char(' ')) == QLatin1String("+23 -23"));
            toolKeyTesterRun(kt, false);
            CHECK(go->text() == QLatin1String("Start"));
            keep->setChecked(true);
        }
        w.setPage(0);
    }

    app.removeEventFilter(&got);
    w.hide();
    if (before) SetForegroundWindow(before);
    if (!failures) qInfo("all fine");
    return failures ? 1 : 0;
}
