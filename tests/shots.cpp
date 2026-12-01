// Draws every page into a picture without showing a window, and checks a few things a person would do.
//   egshots <folder for the pictures> <examples.keyrondo>
#include <QAccessible>
#include <QApplication>
#include <cmath>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QScreen>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBrowser>

#include "auto/check.h"
#include "auto/recipes.h"
#include "auto/store.h"
#include "core/defs.h"
#include "core/model.h"
#include "engine/engine.h"
#include "ui/access.h"
#include "ui/framehud.h"
#include "ui/games.h"
#include "ui/gamespeed.h"
#include "ui/credits.h"
#include "ui/custom.h"
#include "ui/devicepick.h"
#include "ui/mainwindow.h"
#include "ui/overlay.h"
#include "ui/speed.h"
#include "ui/theme.h"

struct Quiet : Output {
    void key(Keys::Code, bool) override {}
    void button(Keys::Code, bool) override {}
    void wheel(int, int) override {}
    void moveTo(int, int) override {}
    void moveBy(int, int) override {}
    void text(const QString &) override {}
    QPoint cursor() override { return {400, 300}; }
};

static int failures = 0;
#define CHECK(x) \
    do { \
        if (!(x)) { \
            ++failures; \
            qWarning("FAILED line %d: %s", __LINE__, #x); \
        } \
    } while (0)

int main(int argc, char **argv) {
    qputenv("EG_NO_XINPUT", "1");
    QApplication app(argc, argv);
    const QString dir = QString::fromLocal8Bit(argc > 1 ? argv[1] : ".");
    QDir().mkpath(dir);
    // … or look=light,blue,round,roomy
    Access::Look look;  // egshots … look=high,easy,big: the pictures as someone with these settings sees them
    for (int i = 1; i < argc; ++i) {
        const QString a = QString::fromLocal8Bit(argv[i]);
        if (!a.startsWith(QLatin1String("look="))) continue;
        if (a.contains(QLatin1String("high"))) look.contrast = QStringLiteral("high");
        if (a.contains(QLatin1String("easy"))) look.colors = QStringLiteral("easy");
        if (a.contains(QLatin1String("ring"))) look.ring = true;
        Theme::Style st;
        for (const char *b : {"black", "soft", "light"})
            if (a.contains(QLatin1String(b))) st.base = QLatin1String(b);
        if (a.contains(QLatin1String("blue"))) st.accent = QColor(0x5a, 0x9c, 0xff);
        if (a.contains(QLatin1String("purple"))) st.accent = QColor(0xb3, 0x94, 0xff);
        for (const char *b : {"square", "round"})
            if (a.contains(QLatin1String(b))) st.corners = QLatin1String(b);
        for (const char *b : {"compact", "roomy"})
            if (a.contains(QLatin1String(b))) st.spacing = QLatin1String(b);
        Theme::style(st);
    }
    if (look.contrast != QLatin1String("high")) look.contrast = QStringLiteral("normal");
    Access::install(app, look);
    Theme::apply(app);
    QTemporaryDir tmp;
    Library lib(tmp.path());
    lib.load();
    QFile f(QString::fromLocal8Bit(argc > 2 ? argv[2] : "assets/examples.keyrondo"));
    if (!f.open(QIODevice::ReadOnly)) return 2;
    QString err;
    auto ms = Library::importMacros(QJsonDocument::fromJson(f.readAll()).object(), &err);
    CHECK(err.isEmpty() && ms.size() > 8);
    for (Macro &m : ms) {
        m.folder = QStringLiteral("Examples");
        CHECK(structureError(m.actions).isEmpty());
        for (const Action &a : m.actions) {
            const Def *d = actionDefs().find(a.type);
            CHECK(d);
            if (!d) qWarning() << a.type;
            for (auto it = a.p.begin(); d && it != a.p.end(); ++it) {  // every parameter exists
                bool ok = false;
                for (const Param &p : d->params) ok |= p.id == it.key() || (p.type == PT::Point && (p.id + QLatin1Char('x') == it.key() || p.id + QLatin1Char('y') == it.key()));
                if (!ok) qWarning() << "unknown parameter" << a.type << it.key();
                CHECK(ok);
            }
        }
        lib.macros.append(m);
    }
    lib.folders << QStringLiteral("Games");
    auto fn = [](const char *kind, const QJsonObject &p) { return Function{QString::fromLatin1(kind), p}; };
    auto &base = lib.profiles[0].layers[0].map;
    base[Keys::fromName(QStringLiteral("CapsLock"))] = fn("multi", {{"tap", QJsonObject{{"kind", "key"}, {"p", QJsonObject{{"keys", "Esc"}}}}}, {"hold", QJsonObject{{"kind", "key"}, {"p", QJsonObject{{"keys", "LCtrl"}}}}}, {"double", QJsonObject()}, {"ms", 200}});
    base[Keys::fromName(QStringLiteral("XButton1"))] = fn("macro", {{"macro", lib.macros[1].id}, {"mode", "hold"}});
    base[Keys::fromName(QStringLiteral("XButton2"))] = fn("layer", {{"layer", 1}, {"how", "hold"}});
    base[Keys::fromName(QStringLiteral("F1"))] = fn("disable", {});
    base[Keys::fromName(QStringLiteral("RAlt"))] = fn("windows", {{"keys", "Win+Shift+S"}});
    base[Keys::fromName(QStringLiteral("Pause"))] = fn("media", {{"key", "MediaPlay"}});
    base[Keys::fromName(QStringLiteral("F13"))] = fn("launch", {{"path", "notepad.exe"}, {"args", ""}});
    lib.profiles[0].layers[1].map[Keys::fromName(QStringLiteral("W"))] = fn("key", {{"keys", "Up"}, {"turbo", 0}});
    Profile g;
    g.id = newId();
    g.name = QStringLiteral("Shooter");
    g.apps = QStringList{QStringLiteral("game.exe")};
    g.layers = {Layer{QStringLiteral("Base"), {}}, Layer{QStringLiteral("Layer 1"), {}}};
    lib.profiles.append(g);
    Snippet s;
    s.id = newId();
    s.abbr = QStringLiteral(";sig");
    s.immediate = true;
    s.text = QStringLiteral("Kind regards,\n{input:Your name}\n{date:d MMMM yyyy}");
    lib.snippets.append(s);
    s.id = newId();
    s.abbr = QStringLiteral("btw");
    s.immediate = false;
    s.text = QStringLiteral("by the way");
    lib.snippets.append(s);

    Engine e(&lib);
    e.setOutput(std::make_unique<Quiet>());
    e.start(false);
    MainWindow w(&lib, &e, false);
    w.setAttribute(Qt::WA_DontShowOnScreen);
    w.resize(1440, 900);
    w.show();
    auto shot = [&](const char *name, QWidget *x = nullptr) {
        QTest::qWait(120);
        (x ? x : &w)->grab().save(dir + QLatin1Char('/') + QString::fromLatin1(name) + QStringLiteral(".png"));
    };
    MacroPage *mp = w.macros();
    Document *d = mp->doc();
    auto open = [&](const char *n) {
        const Macro *m = lib.macroByName(QString::fromLatin1(n));
        CHECK(m);
        if (m) mp->open(m->id);
    };

    // ---- the pages
    open("Key combo");
    mp->list()->select({d->actions()[6].uid});
    shot("1-macros");
    open("Try again until it works");
    mp->list()->select({d->actions()[2].uid});
    shot("2-flow");
    open("Press, hold, release");
    mp->inspector()->addTrigger(QStringLiteral("app"));
    shot("3-macro-tab");
    w.setPage(1);
    for (auto *k : w.findChildren<KeyboardView *>()) emit k->picked(Keys::fromName(QStringLiteral("CapsLock")));
    shot("4-bindings");
    w.setPage(2);
    shot("5-text");
    w.setPage(3);
    shot("6-tools");
    w.setPage(4);
    e.startMacro(lib.macroByName(QStringLiteral("Key combo"))->id, {});
    QTest::qWait(1200);
    shot("7-activity");

    // ---- devices: made-up ones
    {
        const auto dev = [](Device::Kind kind, const char *id, const char *name, quint64 h) {
            Devices::Seen s;
            s.d.kind = kind;
            s.d.id = QString::fromLatin1(id);
            s.d.unit = s.d.id + QStringLiteral("@%1").arg(h);
            s.d.name = QString::fromUtf8(name);
            s.handle = h;
            return s;
        };
        const QVector<Devices::Seen> all{dev(Device::Keyboard, "kb:31E3:1402", "Wide keyboard", 11), dev(Device::Keyboard, "kb:04D9:A0CD", "Macro pad, 12 keys", 12), dev(Device::Mouse, "mouse:046D:C54D", "Wireless mouse", 13),
                                         dev(Device::Pad, "pad:054C:0CE6", "PlayStation 5 controller", 14), dev(Device::Pad, "pad:057E:2009", "Switch Pro controller", 15)};
        e.devices().set(all);
        QTest::qWait(30);
        w.setPage(5);
        DevicesPage *dp = w.devices();
        CHECK(dp);
        QVector<HookEvent> evs;
        qint64 t = 0;
        const auto key = [&](const char *k, int dev, int hold, int gap) {
            const Keys::Code c = Keys::fromName(QString::fromLatin1(k));
            for (const bool down : {true, false}) {
                HookEvent s{HookEvent::Seen};
                s.code = c;
                s.down = down;
                s.scan = 0x1e;
                s.us = down ? t : t + hold * 1000;
                s.index = 0;
                evs << s;
                s.type = HookEvent::From;
                s.dev = dev;
                s.us += 300;
                evs << s;
            }
            t += gap * 1000;
        };
        const int kb = e.devices().index(11), mp2 = e.devices().index(12), mouse = e.devices().index(13);
        key("W", kb, 900, 240), key("Space", kb, 84, 310), key("A", kb, 210, 280), key("F13", mp2, 62, 260), key("E", kb, 71, 92), key("E", kb, 18, 400), key("LButton", mouse, 95, 160), key("LButton", mouse, 88, 180), key("RButton", mouse, 340, 260), key("D", kb, 130, 300);
        std::sort(evs.begin(), evs.end(), [](const HookEvent &a, const HookEvent &b) { return a.us < b.us; });
        const qint64 length = evs.last().us;
        for (const HookEvent &x : std::as_const(evs)) dp->keys()->put(x);  // it isn't running: nothing counts
        dp->show(1);
        QTest::qWait(60);
        auto *rows = dp->keys()->findChild<QTreeWidget *>();
        CHECK(rows && rows->topLevelItemCount() == 0);
        dp->keys()->setRunning(true);
        CHECK(dp->keys()->running());
        QTest::qWait(int(length / 1000) + 300);
        for (HookEvent &x : evs) x.us += Clock::us() - length - 150000;
        for (const HookEvent &x : std::as_const(evs)) dp->keys()->put(x);
        QTest::qWait(80);
        CHECK(rows->topLevelItemCount() == 10);
        if (rows->topLevelItemCount() == 10) {
            CHECK(rows->topLevelItem(0)->text(1) == QLatin1String("D") && rows->topLevelItem(0)->text(3) == QLatin1String("130 ms") && rows->topLevelItem(0)->text(2) == QLatin1String("Wide keyboard"));
            CHECK(rows->topLevelItem(4)->text(1).contains(QLatin1String("double press")));  // E, 18 ms after it was let go
        }
        shot("19-devices-keys");
        dp->show(0);
        CHECK(!dp->keys()->running());  // another tab ends it
        shot("20-devices");
        dp->show(2);
        QTest::qWait(30);
        CHECK(e.pads().active());
        Pads::State s;
        e.pads().feed(14, Pads::Type::Ps5, QByteArray(), 64, Clock::us());
        e.pads().feed(15, Pads::Type::SwitchPro, QByteArray(), 64, Clock::us());
        QTest::qWait(30);
        const auto choose = [&](const char *name) {  // there may be real ones as well
            for (auto *lw : dp->findChildren<QListWidget *>())
                for (int i = 0; i < lw->count(); ++i)
                    if (lw->item(i)->text().startsWith(QLatin1String(name))) lw->setCurrentRow(i);
        };
        choose("PlayStation 5");
        PadCheck *pc = dp->findChild<PadCheck *>();
        CHECK(pc);
        for (int i = 0; i < 300 && !(pc && pc->view()->ready()); ++i) QTest::qWait(20);
        CHECK(pc && pc->view()->ready() && pc->view()->type() == Pads::Type::Ps5);
        for (int i = 0; i < 130; ++i) {
            s.lx = std::cos(i * M_PI / 60), s.ly = std::sin(i * M_PI / 60);
            s.rx = 0.55 * std::cos(i / 14.0), s.ry = 0.35 * std::sin(i / 9.0);
            s.lt = 0.72, s.rt = i / 260.0;
            s.buttons = i > 60 ? Pads::bit(Pads::A) | Pads::bit(Pads::RB) | (i > 90 ? Pads::bit(Pads::Up) : 0) : i > 30 ? Pads::bit(Pads::Touch) : 0;
            s.battery = 85;
            e.pads().setState(14, Pads::Type::Ps5, s, Clock::us());
            QTest::qWait(17);
        }
        int presses = 0;
        for (QTreeWidget *x : dp->findChildren<QTreeWidget *>())
            if (x->isVisible()) presses = x->topLevelItemCount();
        CHECK(presses >= 6);
        shot("21-devices-pad");
        // every shape can be chosen, and turned
        if (pc) {
            const auto combo = [pc](const char *name) {
                for (auto *x : pc->findChildren<QComboBox *>())
                    if (x->accessibleName() == QLatin1String(name)) return x;
                return static_cast<QComboBox *>(nullptr);
            };
            auto *look = combo("Shown as");
            CHECK(look && look->itemText(0) == QLatin1String("Automatic: PlayStation 5 controller"));
            for (int i = 2; look && i < look->count(); ++i) {
                look->setCurrentIndex(i);
                emit look->activated(i);
                const Pads::Type want = Pads::typeFromKey(look->itemData(i).toString());
                CHECK(want != Pads::Type::Unknown && pc->view()->type() == want);
                for (int k = 0; k < 300 && !P3::ready(want); ++k) QTest::qWait(10);
                QTest::qWait(60);
                CHECK(pc->view()->ready());
                shot(qPrintable(QStringLiteral("29-pad-") + Pads::typeKey(want)), pc->view());
                // its buttons are where one points at them
                QSet<int> found;
                for (int y = 0; y < pc->view()->height(); y += 4)
                    for (int x = 0; x < pc->view()->width(); x += 4) found.insert(pc->view()->bitAt(QPointF(x, y)));
                for (const int b : {Pads::A, Pads::B, Pads::X, Pads::Y, Pads::LS, Pads::RS, Pads::Start, Pads::Back})
                    if (Pads::has(want, b)) CHECK(found.contains(b));
            }
            if (look) {
                look->setCurrentIndex(0);
                emit look->activated(0);
            }
            CHECK(pc->view()->type() == Pads::Type::Ps5 && lib.setting(QStringLiteral("padLooks")).toMap().isEmpty());
            for (const auto v : {PadView::Top, PadView::Back, PadView::Left, PadView::Front}) {
                pc->view()->look(v);
                QTest::qWait(60);
                shot(qPrintable(QStringLiteral("30-pad-turned-%1").arg(int(v))), pc->view());
            }
            for (const int z : {2, 10}) {
                auto *zoom = combo("Zoom of the sticks");
                CHECK(zoom);
                if (!zoom) break;
                zoom->setCurrentIndex(zoom->findData(z));
                emit zoom->activated(zoom->currentIndex());
                QTest::qWait(30);
                shot(qPrintable(QStringLiteral("31-zoom-%1").arg(z)), pc);
                zoom->setCurrentIndex(0);
                emit zoom->activated(0);
            }
            // as a grid or solid, with nothing behind it: the page shines through beside it
            auto *drawn = combo("Drawn as");
            CHECK(drawn && drawn->currentIndex() == 0 && pc->view()->drawnAs() == P3::Scene::Grid);
            const auto corner = [&] { return pc->grab().toImage().pixelColor(pc->view()->mapTo(pc, QPoint(3, 3)) * pc->devicePixelRatioF()); };
            const auto page = [&] { return pc->grab().toImage().pixelColor((pc->view()->mapTo(pc, QPoint(0, 0)) - QPoint(4, 0)) * pc->devicePixelRatioF()); };
            CHECK(corner() == page());
            if (drawn) {
                drawn->setCurrentIndex(1);
                emit drawn->activated(1);
                QTest::qWait(60);
                CHECK(pc->view()->drawnAs() == P3::Scene::Solid && lib.setting(QStringLiteral("padDrawn")).toString() == QLatin1String("solid"));
                CHECK(corner() == page());
                shot("33-pad-solid", pc->view());
                drawn->setCurrentIndex(0);
                emit drawn->activated(0);
                CHECK(pc->view()->drawnAs() == P3::Scene::Grid);
            }
            // it shows the one that's used, and a tap that's over at once as well
            QCheckBox *follow = nullptr;
            for (auto *x : pc->findChildren<QCheckBox *>())
                if (x->text() == QLatin1String("Follow the one I use")) follow = x;
            CHECK(follow && follow->isChecked());
            s = Pads::State();
            e.pads().setState(14, Pads::Type::Ps5, s, Clock::us());
            QTest::qWait(1000);
            s.buttons = Pads::bit(Pads::Y);
            e.pads().setState(15, Pads::Type::SwitchPro, s, Clock::us());
            s.buttons = 0;
            e.pads().setState(15, Pads::Type::SwitchPro, s, Clock::us());
            QTest::qWait(30);
            CHECK(pc->view()->type() == Pads::Type::SwitchPro);
            const QImage tapped = pc->view()->picture().copy();
            QTest::qWait(160);
            CHECK(tapped != pc->view()->picture());
            s.lx = 0.9;
            e.pads().setState(14, Pads::Type::Ps5, s, Clock::us());
            QTest::qWait(60);
            CHECK(pc->view()->type() == Pads::Type::SwitchPro);  // not yet: the other one was used just now
            s.lx = 0;
            e.pads().setState(14, Pads::Type::Ps5, s, Clock::us());
            QTest::qWait(1000);
            s.lx = 0.9;
            e.pads().setState(14, Pads::Type::Ps5, s, Clock::us());
            QTest::qWait(60);
            CHECK(pc->view()->type() == Pads::Type::Ps5);
            s = Pads::State();
            e.pads().setState(14, Pads::Type::Ps5, s, Clock::us());
            if (follow) follow->setChecked(false);
            QTest::qWait(1000);
            s.buttons = Pads::bit(Pads::A);
            e.pads().setState(15, Pads::Type::SwitchPro, s, Clock::us());
            QTest::qWait(60);
            CHECK(pc->view()->type() == Pads::Type::Ps5 && !lib.setting(QStringLiteral("padFollow"), true).toBool());
            s.buttons = 0;
            e.pads().setState(15, Pads::Type::SwitchPro, s, Clock::us());
            QTest::qWait(30);
            // a Switch controller that's made like a GameCube one: what it's shown as says A where the Switch has it
            choose("Switch Pro");
            QTest::qWait(30);
            if (look) {
                const int i = look->findData(QStringLiteral("gamecubeswitch"));
                CHECK(i > 0);
                look->setCurrentIndex(i);
                emit look->activated(i);
                s = Pads::State();
                s.buttons = Pads::bit(Pads::B);  // A on a Switch
                s.rx = 0.7, s.rt = 1;
                e.pads().setState(15, Pads::Type::SwitchPro, s, Clock::us());
                for (int k = 0; k < 300 && !P3::ready(Pads::Type::GameCubeSwitch); ++k) QTest::qWait(10);
                QTest::qWait(80);
                CHECK(pc->view()->type() == Pads::Type::GameCubeSwitch);
                QString last;
                for (auto *x : pc->findChildren<QTreeWidget *>())
                    for (int k = 0; k < x->topLevelItemCount(); ++k)
                        if (x->topLevelItem(k)->text(1) == QLatin1String("A") || x->topLevelItem(k)->text(1) == QLatin1String("B")) last = last.isEmpty() ? x->topLevelItem(k)->text(1) : last;
                CHECK(last == QLatin1String("A"));
                shot("35-pad-gamecube", pc);
                s = Pads::State();
                e.pads().setState(15, Pads::Type::SwitchPro, s, Clock::us());
                look->setCurrentIndex(0);
                emit look->activated(0);
                QTest::qWait(30);
                CHECK(pc->view()->type() == Pads::Type::SwitchPro);
            }
            // one that nobody knows
            e.pads().feed(77, Pads::Type::Generic, QByteArray(), 64, Clock::us());
            QTest::qWait(40);
            choose("Controller");
            QTest::qWait(60);
            bool asks = false;
            for (auto *x : pc->findChildren<QLabel *>()) asks |= x->isVisible() && x->text().contains(QLatin1String("isn't known"));
            CHECK(asks && pc->view()->type() == Pads::Type::Generic);
            shot("32-pad-unknown");
            if (look) {
                const int i = look->findData(QStringLiteral("switchpro"));
                look->setCurrentIndex(i);
                emit look->activated(i);
            }
            QTest::qWait(30);
            asks = false;
            for (auto *x : pc->findChildren<QLabel *>()) asks |= x->isVisible() && x->text().contains(QLatin1String("isn't known"));
            CHECK(!asks && pc->view()->type() == Pads::Type::SwitchPro && lib.setting(QStringLiteral("padLooks")).toMap().value(QStringLiteral("name:Controller")).toString() == QLatin1String("switchpro"));
            e.pads().drop(77);
            QTest::qWait(30);
        }
        choose("Switch Pro");
        s = Pads::State();
        s.rx = -0.8;
        s.buttons = Pads::bit(Pads::B) | Pads::bit(Pads::Left);
        e.pads().setState(15, Pads::Type::SwitchPro, s, Clock::us());
        QTest::qWait(60);
        shot("22-devices-pad2");
        e.pads().drop(14);
        e.pads().drop(15);
        QTest::qWait(40);
        shot("23-devices-none");
        w.setPage(0);
        QTest::qWait(20);
        CHECK(!e.pads().active());

        // ---- a macro's list
        open("Press, hold, release");
        Macro *mm = lib.macroByName(QStringLiteral("Press, hold, release"));
        CHECK(mm);
        mp->inspector()->showMacro();
        auto *box = mp->inspector()->findChild<DeviceRulesBox *>();
        CHECK(box);
        if (box && mm) {
            box->add(all[1].d);
            box->add(all[1].d);
            box->add(all[3].d);
            QTest::qWait(30);
            CHECK(mm->devices.list.size() == 2 && mm->devices.list[0].id == QLatin1String("kb:04D9:A0CD") && mm->devices.list[0].from && !mm->devices.list[0].need);
            for (auto *c : box->findChildren<QCheckBox *>())
                if (c->accessibleName() == QLatin1String("Works only while PlayStation 5 controller is connected")) c->click();
            for (auto *c : box->findChildren<QCheckBox *>())
                if (c->accessibleName() == QLatin1String("Takes input from PlayStation 5 controller")) c->click();
            CHECK(mm->devices.list[1].need && !mm->devices.list[1].from);
            QTest::qWait(30);
            if (auto *sc = mp->inspector()->findChildren<QScrollArea *>().last()) sc->ensureWidgetVisible(box, 0, 60);
            shot("24-macro-devices");
            e.devices().set({all[0], all[2]});
            QTest::qWait(40);
            bool off = false;
            for (auto *x : box->findChildren<QLabel *>()) off |= x->text().contains(QLatin1String("Off at the moment"));
            CHECK(off);
            e.devices().set(all);
            QTest::qWait(40);
            for (auto *b : box->findChildren<QToolButton *>())
                if (b->accessibleName().startsWith(QLatin1String("Remove"))) {
                    b->click();
                    break;
                }
            QTest::qWait(30);
            CHECK(mm->devices.list.size() == 1);
            mm->devices = DeviceRules();
            lib.touch();
        }
        RecordOptions ro;
        ro.devices = {QStringLiteral("kb:04D9:A0CD"), QStringLiteral("kb:FFFF:0001")};
        RecordDialog rd(ro, &w, &e);
        rd.setAttribute(Qt::WA_DontShowOnScreen);
        rd.show();
        shot("25-record-devices", &rd);
        CHECK(rd.options().devices == ro.devices);  // one that isn't there isn't lost
        w.setPage(4);
        QTest::qWait(30);
    }
    w.setPage(0);
    {
        SettingsDialog sd(nullptr ? nullptr : new FormContext{&lib, &e, {}}, &w);
        sd.setAttribute(Qt::WA_DontShowOnScreen);
        sd.show();
        shot("8-settings", &sd);
        RecordDialog rd(RecordOptions(), &w);
        rd.setAttribute(Qt::WA_DontShowOnScreen);
        rd.show();
        shot("9-record", &rd);
    }
    InsertPopup ip(&w);
    ip.setAttribute(Qt::WA_DontShowOnScreen);
    ip.resize(300, 460);
    ip.show();
    shot("10-insert", &ip);

    // ---- editing
    mp->newMacro({}, QStringLiteral("Test"));
    mp->insertAction(QStringLiteral("key.tap"));
    mp->insertAction(QStringLiteral("delay"));
    mp->insertAction(QStringLiteral("flow.if"));
    CHECK(d->actions().size() == 4);
    mp->insertAction(QStringLiteral("text.type"));  // goes inside the If
    CHECK(d->actions()[3].type == QLatin1String("text.type") && d->actions()[4].type == QLatin1String("flow.end"));
    CHECK(!d->move({3}, 0) == false);               // out of the block: fine
    CHECK(d->actions()[0].type == QLatin1String("text.type"));
    CHECK(!d->move({4}, 0));                        // an End before its If: refused
    d->undo()->undo();
    CHECK(d->actions()[3].type == QLatin1String("text.type"));
    d->remove({2});                                 // the If takes its End along and leaves what's inside
    CHECK(d->actions().size() == 3 && d->actions()[2].type == QLatin1String("text.type"));
    d->undo()->undo();
    CHECK(d->actions().size() == 5);
    d->wrap({0, 1}, QStringLiteral("flow.repeat"));
    CHECK(d->actions()[0].type == QLatin1String("flow.repeat") && d->actions()[3].type == QLatin1String("flow.end") && structureError(d->actions()).isEmpty());
    d->move({0}, int(d->actions().size()));         // a block moves as a whole
    CHECK(structureError(d->actions()).isEmpty() && d->actions()[3].type == QLatin1String("flow.repeat"));
    mp->list()->select({d->actions()[0].uid});
    mp->list()->copy();
    mp->list()->paste();

    // ---- the timeline
    Actions a{makeAction(QStringLiteral("key.tap"), {{"keys", "A"}, {"hold", 50}}), makeAction(QStringLiteral("delay"), {{"ms", 100}}), makeAction(QStringLiteral("key.tap"), {{"keys", "B"}, {"hold", 50}}), makeAction(QStringLiteral("delay"), {{"ms", 100}}), makeAction(QStringLiteral("key.tap"), {{"keys", "C"}, {"hold", 50}})};
    Actions b = a;
    CHECK(TimelineEdit::shift(b, 2, 30, false) == 30 && b[1].p["ms"].toInt() == 130 && b[3].p["ms"].toInt() == 70);
    b = a;
    CHECK(TimelineEdit::shift(b, 2, 500, false) == 100);   // up against C
    b = a;
    CHECK(TimelineEdit::shift(b, 2, -500, false) == -100);
    b = a;
    CHECK(TimelineEdit::shift(b, 2, 500, true) == 500 && b[3].p["ms"].toInt() == 100);  // everything after moves too
    b = a;
    CHECK(TimelineEdit::shift(b, 0, 40, false) == 40 && b[0].type == QLatin1String("delay") && b[2].p["ms"].toInt() == 60);
    b = a;
    CHECK(TimelineEdit::stretch(b, 0, -1, 25, false) == 25 && b[0].p["hold"].toInt() == 75 && b[1].p["ms"].toInt() == 75);
    b = a;
    CHECK(TimelineEdit::stretch(b, 0, -1, -80, false) == -50 && b[0].p["hold"].toInt() == 0);
    d->apply(QStringLiteral("x"), a);
    CHECK(qRound(mp->timeline()->duration()) == 350);
    CHECK(qRound(mp->timeline()->timeOf(2)) == 150);

    // ---- blocked games
    {
        FormContext gc{&lib, &e, {}};
        GamesDialog gd(&gc, &w);
        gd.setAttribute(Qt::WA_DontShowOnScreen);
        gd.show();
        const int n = int(lib.games().size());
        CHECK(n > 15);
        // a game whose file only starts the real one
        QTemporaryDir game;
        QDir(game.path()).mkpath(QStringLiteral("MyGame/Binaries/Win64"));
        for (const char *fn : {"MyGame.exe", "MyGame/Binaries/Win64/MyGame-Win64-Shipping.exe", "readme.txt"}) {
            QFile x(game.path() + QLatin1Char('/') + QLatin1String(fn));
            CHECK(x.open(QIODevice::WriteOnly));
        }
        CHECK(gd.addFiles({game.path() + QStringLiteral("/MyGame.exe"), game.path() + QStringLiteral("/readme.txt")}) == 2);
        CHECK(lib.games().size() == n + 2 && lib.games().last().exe == QLatin1String("MyGame-Win64-Shipping.exe") && lib.games().last().on);
        CHECK(gd.addFiles({game.path() + QStringLiteral("/MyGame.exe")}) == 0);  // once is enough
        CHECK(!gd.add({QStringLiteral("CS2.EXE"), QString(), true}));            // whatever the capitals
        auto *list = gd.findChild<QTreeWidget *>();
        list->topLevelItem(0)->setCheckState(0, Qt::Unchecked);
        CHECK(!lib.games().first().on);
        list->topLevelItem(0)->setText(0, QStringLiteral("Renamed"));
        CHECK(lib.games().first().name == QLatin1String("Renamed"));
        list->topLevelItem(0)->setText(1, QStringLiteral("C:\\x\\Other"));
        CHECK(lib.games().first().exe == QLatin1String("Other.exe"));
        list->clearSelection();
        list->topLevelItem(1)->setSelected(true);
        for (auto *pb : gd.findChildren<QPushButton *>())
            if (pb->text() == QLatin1String("Remove")) pb->click();
        CHECK(lib.games().size() == n + 1);
        for (auto *pb : gd.findChildren<QPushButton *>())
            if (pb->text() == QLatin1String("Bring back the standard list")) pb->click();
        CHECK(lib.games().size() == n + 3);  // the two that were changed or removed are back; mine stayed
        e.setBlockedBy(QStringLiteral("VALORANT"));
        shot("11-games", &gd);
        w.setPage(0);
        shot("12-blocked");
        e.setBlockedBy({});
        for (auto *cb : gd.findChildren<QCheckBox *>())
            if (cb->text().startsWith(QLatin1String("Turn macros off"))) cb->click();
        CHECK(!lib.blockGames());
        lib.setSetting(QStringLiteral("blockGames"), true);
    }

    // ---- the speed of this PC, and updates
    {
        FormContext gc{&lib, &e, {}};
        CHECK(lib.autoCap() && capText(&lib, false) == QLatin1String("not measured yet"));
        SpeedProfile sp;
        sp.rate = 8700, sp.lightRate = 19000, sp.when = 1796000000, sp.machine = SpeedProfile::thisMachine();
        lib.setSpeed(sp);
        CHECK(capText(&lib, false).startsWith(QLatin1String("8,700")) && capText(&lib, true).startsWith(QLatin1String("19,000")));
        SpeedDialog sd(&gc, false, &w);
        sd.setAttribute(Qt::WA_DontShowOnScreen);
        sd.show();
        shot("13-speed", &sd);
        for (auto *cb : sd.findChildren<QCheckBox *>()) cb->click();
        CHECK(!lib.autoCap() && capText(&lib, false) == QLatin1String("automatic cap is off"));
        for (auto *cb : sd.findChildren<QCheckBox *>()) cb->click();
        for (auto *pb : sd.findChildren<QPushButton *>())
            if (pb->text() == QLatin1String("Measure again")) pb->click();  // no hook here: it says so
        QCoreApplication::processEvents();
        bool said = false;
        for (auto *x : sd.findChildren<QLabel *>()) said |= x->text().contains(QLatin1String("hook"));
        CHECK(said && lib.speed().rate == 8700);
        for (auto *pb : sd.findChildren<QPushButton *>())
            if (pb->text() == QLatin1String("Forget it")) pb->click();
        CHECK(!lib.speed().valid());
        sp.machine = QStringLiteral("x");
        lib.setSpeed(sp);
        CHECK(capText(&lib, false) == QLatin1String("measured on another PC"));
        sp.machine = SpeedProfile::thisMachine();
        lib.setSpeed(sp);

        QTemporaryDir rel;
        const QByteArray exe(2 << 20, 'x');
        auto put = [&](const QString &name, const QByteArray &b) {
            QFile x(rel.path() + QLatin1Char('/') + name);
            CHECK(x.open(QIODevice::WriteOnly) && x.write(b) == b.size());
        };
        put(QStringLiteral("Keyrondo-Setup-9.9.0.exe"), exe);
        put(QStringLiteral("latest.json"), QJsonDocument(QJsonObject{{"version", "9.9.0"}, {"installer", "Keyrondo-Setup-9.9.0.exe"}, {"sha256", QString(64, QLatin1Char('0'))}, {"date", "2026-12-24"}, {"notes", "• Something new\n• Something faster"}}).toJson());
        lib.setSetting(QStringLiteral("updateSource"), rel.path());
        bool asked = false, told = false;
        UpdateDialog ud(&lib, {[&] { return asked = true; }, [&](bool on) { told = !on; }, [] {}, [] { return QStringList(); }}, &w);
        QString found;
        QObject::connect(&ud, &UpdateDialog::found, &ud, [&](const UpdateInfo &i) { found = i.version; });
        ud.setAttribute(Qt::WA_DontShowOnScreen);
        ud.show();
        QPushButton *go = nullptr;
        for (auto *pb : ud.findChildren<QPushButton *>())
            if (pb->text() == QLatin1String("Download and install")) go = pb;
        CHECK(go && !go->isEnabled());
        for (int i = 0; i < 100 && found.isEmpty(); ++i) QTest::qWait(10);
        CHECK(found == QLatin1String("9.9.0") && go->isEnabled());
        QTest::qWait(50);
        shot("14-update", &ud);
        auto *le = ud.findChild<QLineEdit *>();
        QTest::keyClick(le, Qt::Key_End);
        QTest::keyClick(le, Qt::Key_X);
        CHECK(!go->isEnabled());
        QTest::keyClick(le, Qt::Key_Backspace);
        found.clear();
        QTest::keyClick(le, Qt::Key_Return);  // looks there, and nothing more
        for (int i = 0; i < 100 && found.isEmpty(); ++i) QTest::qWait(10);
        CHECK(found == QLatin1String("9.9.0") && go->isEnabled() && !asked);
        go->click();  // the checksum doesn't fit: it mustn't be started
        for (int i = 0; i < 200 && !told; ++i) QTest::qWait(10);
        said = false;
        for (auto *x : ud.findChildren<QLabel *>()) said |= x->text().contains(QLatin1String("SHA-256"));
        CHECK(asked && told && said && go->isEnabled());
        for (auto *pb : ud.findChildren<QPushButton *>())
            if (pb->text() == QLatin1String("Standard")) pb->click();
        CHECK(lib.setting(QStringLiteral("updateSource")).toString().isEmpty() && !defaultUpdateSource().isEmpty());
        for (auto *cb : ud.findChildren<QCheckBox *>()) cb->click();
        CHECK(!lib.setting(QStringLiteral("updateAuto"), true).toBool());
        ud.close();
        CHECK(!ud.isVisible());
    }

    // ---- what games can take
    {
        FormContext gc{&lib, &e, {}};
        GameTest gt(&e);
        GameSpeed a, b, c;
        a.exe = QStringLiteral("starfarer.exe"), a.name = QStringLiteral("Starfarer"), a.hold = 20100, a.gap = 19400, a.how = QStringLiteral("test"), a.key = QStringLiteral("Tab"), a.way = QStringLiteral("round"), a.when = 1796000000, a.lag = 62, a.frame = 17400, a.fps = 60, a.fpsLow = 59.6, a.fpsHigh = 60.3, a.steady = 98, a.fpsWhen = 1796000000;
        b.exe = QStringLiteral("orchard.exe"), b.name = QStringLiteral("Orchard Days"), b.hold = b.gap = 35900, b.how = QStringLiteral("look"), b.when = 1796000000, b.fps = 72, b.fpsLow = 74, b.fpsHigh = 141, b.steady = 31;
        c.exe = QStringLiteral("chatty.exe"), c.name = QStringLiteral("Chatty"), c.hold = 1400, c.gap = 3600, c.how = QStringLiteral("test"), c.key = QStringLiteral("A"), c.back = QStringLiteral("Backspace"), c.way = QStringLiteral("undo"), c.when = 1796000000;
        GameSpeedDialog d0(&gc, &gt, &w);
        CHECK(d0.findChild<QTreeWidget *>()->topLevelItemCount() == 1 && !(d0.findChild<QTreeWidget *>()->topLevelItem(0)->flags() & Qt::ItemIsEnabled));
        for (const GameSpeed &g : {a, b, c}) lib.putGameSpeed(g);
        GameSpeedDialog gd(&gc, &gt, &w);
        gd.setAttribute(Qt::WA_DontShowOnScreen);
        gd.show();
        auto *list = gd.findChild<QTreeWidget *>();
        CHECK(list->topLevelItemCount() == 3 && list->topLevelItem(0)->text(1) == QLatin1String("25 presses/s") && list->topLevelItem(2)->text(1) == QLatin1String("200 presses/s"));
        list->topLevelItem(1)->setCheckState(0, Qt::Unchecked);
        CHECK(!lib.gameSpeed(QStringLiteral("Orchard.exe")).on && lib.gameSpeed(QStringLiteral("starfarer.exe")).on);
        QCoreApplication::processEvents();
        CHECK(list->topLevelItemCount() == 3 && list->topLevelItem(1)->checkState(0) == Qt::Unchecked);
        for (int k = 0; k < 20; ++k) {  // back and forth
            list->topLevelItem(2)->setCheckState(0, k % 2 ? Qt::Checked : Qt::Unchecked);
            if (k % 3) QCoreApplication::processEvents();
        }
        QCoreApplication::processEvents();
        CHECK(lib.gameSpeed(QStringLiteral("chatty.exe")).on);
        QComboBox *game = nullptr, *way = nullptr;
        for (auto *cb : gd.findChildren<QComboBox *>()) {
            if (cb->accessibleName() == QLatin1String("Game to scan")) game = cb;
            if (cb->accessibleName() == QLatin1String("How to scan")) way = cb;
        }
        CHECK(game && way && way->currentIndex() == 2);
        for (auto *k : gd.findChildren<KeyField *>())
            if (k->value().isEmpty()) k->setValue(QStringLiteral("Tab")), emit k->changed(QStringLiteral("Tab"));
        game->clear();
        game->addItem(QStringLiteral("Starfarer   starfarer.exe"), qulonglong(0));
        shot("17-games-speed", &gd);
        way->setCurrentIndex(3);
        shot("17-games-speed-undo", &gd);
        way->setCurrentIndex(0);
        CHECK(gd.scan().way == QLatin1String("rate"));
        shot("17-games-speed-rate", &gd);
        way->setCurrentIndex(1);
        QCoreApplication::processEvents();
        shot("17-games-speed-look", &gd);
        CHECK(gd.scan().way == QLatin1String("look") && gd.scan().key == Keys::fromName(QStringLiteral("Tab")));
        for (auto *x : gd.findChildren<QCheckBox *>())
            if (x->text().startsWith(QLatin1String("Follow the pictures"))) {
                x->click();
                CHECK(!lib.liveFrames());
                x->click();
                CHECK(lib.liveFrames());
            }
        for (auto *cb : gd.findChildren<QComboBox *>())
            if (cb->accessibleName() == QLatin1String("Show the frame rate")) {
                cb->setCurrentIndex(2);
                CHECK(lib.setting(QStringLiteral("liveHud")).toString() == QLatin1String("always"));
                cb->setCurrentIndex(1);
            }
        GameScan s;
        GameSpeedDialog::scanFrom(&lib, QStringLiteral("chatty.exe"), &s);
        CHECK(s.way == QLatin1String("undo") && s.key == Keys::fromName(QStringLiteral("A")) && s.back == Keys::fromName(QStringLiteral("Backspace")));
        for (auto *pb : gd.findChildren<QPushButton *>())
            if (pb->text() == QLatin1String("Scan")) pb->click();  // nothing is running here: it says so
        for (int i = 0; i < 20; ++i) QCoreApplication::processEvents();
        bool said = false;
        for (auto *x : gd.findChildren<QLabel *>()) said |= x->text().contains(QLatin1String("Choose a game that is running"));
        CHECK(said && !gt.running());
        list->setCurrentItem(list->topLevelItem(2));
        for (auto *pb : gd.findChildren<QPushButton *>())
            if (pb->text() == QLatin1String("Remove")) {
                CHECK(pb->isEnabled());
                pb->click();
            }
        QCoreApplication::processEvents();
        CHECK(lib.gameSpeeds().size() == 2 && list->topLevelItemCount() == 2);
        GameSpeedEdit ed(&gc, a, &w);
        ed.setAttribute(Qt::WA_DontShowOnScreen);
        ed.show();
        shot("17-games-speed-edit", &ed);
        CHECK(ed.value().toJson() == a.toJson());
        auto nums = ed.findChildren<NumField *>();
        CHECK(nums.size() == 3);
        for (auto *x : ed.findChildren<QCheckBox *>()) x->click();
        CHECK(!ed.value().live);
        for (auto *x : ed.findChildren<QCheckBox *>()) x->click();
        nums[2]->setValue(90);
        CHECK(ed.value().fpsOwn == 90 && ed.value().rate() == 90 && ed.value().how == QLatin1String("test"));
        nums[0]->setValue(40);
        CHECK(ed.value().hold == 40000 && ed.value().how == QLatin1String("hand") && ed.value().exe == a.exe);
        GameSpeedEdit fresh(&gc, {}, &w);
        bool off = false;
        for (auto *pb : fresh.findChildren<QPushButton *>()) off |= pb->text() == QLatin1String("OK") && !pb->isEnabled();
        CHECK(off);
        // the macro's own switch
        mp->open(lib.macroByName(QStringLiteral("Test"))->id);
        lib.setGameSpeeds({a, b});
    }

    // ---- timed in frames
    {
        Macro fm;
        fm.id = newId();
        fm.name = QStringLiteral("Frame combo");
        fm.actions = {makeAction(QStringLiteral("key.tap"), {{"keys", "Down"}, {"hold", 33}}), makeAction(QStringLiteral("delay"), {{"ms", 50}}), makeAction(QStringLiteral("key.down"), {{"key", "Right"}}),
                      makeAction(QStringLiteral("delay"), {{"ms", 134}}), makeAction(QStringLiteral("key.tap"), {{"keys", "J"}, {"hold", 33}}), makeAction(QStringLiteral("key.up"), {{"key", "Right"}}),
                      makeAction(QStringLiteral("delay"), {{"ms", 200}, {"max", 300}}), makeAction(QStringLiteral("mouse.click"), {{"button", "LButton"}, {"hold", 50}}), makeAction(QStringLiteral("delay"), {{"ms", 100}}),
                      makeAction(QStringLiteral("key.tap"), {{"keys", "K"}, {"hold", 33}})};
        lib.macros.append(fm);
        lib.touch();
        w.setPage(0);
        mp->open(fm.id);
        mp->inspector()->showMacro();
        QCoreApplication::processEvents();
        auto choice = [&](const char *name) -> QComboBox * {
            for (auto *cb : mp->inspector()->findChildren<QComboBox *>())
                if (cb->accessibleName() == QLatin1String(name) && cb->isVisibleTo(mp->inspector())) return cb;
            qWarning() << "no choice" << name;
            return nullptr;
        };
        auto row = [&](int i) { return mp->list()->model()->index(i).data().toString(); };
        const Actions before = d->actions();
        const double msWas = mp->timeline()->duration();
        CHECK(choice("Timing") && !choice("Frame rate") && row(1) == QLatin1String("50 ms") && mp->list()->model()->frameOf(4) == 0);
        choice("Timing")->setCurrentIndex(1);
        for (int k = 0; k < 5; ++k) QCoreApplication::processEvents();
        CHECK(lib.macro(fm.id)->play.frames && mp->timeline()->inFrames());
        CHECK(row(1) == QLatin1String("3 frames") && row(6) == QStringLiteral("12 – 18 frames"));
        CHECK(mp->list()->model()->frameOf(0) == 1 && mp->list()->model()->frameOf(2) == 6 && mp->list()->model()->frameOf(4) == 14);
        CHECK(qAbs(mp->timeline()->duration() * 1000 / 60 - msWas) < 25);
        CHECK(choice("Timing") && choice("Timing")->currentIndex() == 1 && choice("Frame rate"));
        bool told = false;
        for (auto *x : mp->inspector()->findChildren<QLabel *>()) told |= x->text().startsWith(QLatin1String("Read while it plays")) && x->text().contains(QLatin1String("Starfarer 60"));
        CHECK(lib.macro(fm.id)->play.fpsLive && choice("Frame rate")->currentIndex() == 1);  // what is most exact
        CHECK(told);
        shot("18-frames-macro");
        // one action: its times in frames, and when it happens
        mp->inspector()->showAction();
        mp->list()->select({d->actions()[4].uid});
        QCoreApplication::processEvents();
        NumField *at = nullptr;
        for (auto *n : mp->inspector()->findChildren<NumField *>())
            if (n->accessibleName() == QLatin1String("At frame") && n->isVisibleTo(mp->inspector())) at = n;
        int frames = 0, msl = 0;
        for (auto *x : mp->inspector()->findChildren<QLabel *>())
            if (x->isVisibleTo(mp->inspector())) frames += x->text() == QLatin1String("frames"), msl += x->text() == QLatin1String("ms");
        CHECK(at && at->text() == QLatin1String("14") && frames > 0 && msl == 0);
        shot("18-frames");
        // to frame 16: what comes after stays where it is
        const int later = mp->list()->model()->frameOf(7);
        at->setText(QStringLiteral("10"));
        emit at->edited();
        QCoreApplication::processEvents();
        CHECK(mp->list()->model()->frameOf(4) == 10 && mp->list()->model()->frameOf(8) == later);  // (a delay came in between)
        at->setText(QStringLiteral("16"));
        emit at->edited();
        CHECK(mp->list()->model()->frameOf(4) == 16);
        CHECK(mp->list()->model()->data(mp->list()->model()->index(4), Qt::AccessibleTextRole).toString().contains(QLatin1String("frame 16")));
        // new actions, pasted ones, and several delays
        mp->list()->select({d->actions()[9].uid});
        mp->insertAction(QStringLiteral("delay"));
        CHECK(d->actions()[10].p.value("ms").toDouble() == 3);  // 50 ms
        mp->insertAction(QStringLiteral("wait.frame"));
        CHECK(row(11) == QLatin1String("Until frame 16"));
        mp->list()->select({d->actions()[1].uid, d->actions()[3].uid});
        QCoreApplication::processEvents();
        bool inAll = false;
        for (auto *x : mp->inspector()->findChildren<QLabel *>()) inAll |= x->text().startsWith(QLatin1String("2 delays, ")) && x->text().contains(QLatin1String("frames in all"));
        CHECK(inAll);
        // the timeline draws, zooms and drags in frames
        mp->timeline()->zoom(4);
        shot("18-frames-zoom");
        mp->timeline()->fit();
        // undo all of it, the unit as well
        while (d->undo()->canUndo()) d->undo()->undo();
        for (int k = 0; k < 5; ++k) QCoreApplication::processEvents();
        CHECK(!lib.macro(fm.id)->play.frames && row(1) == QLatin1String("50 ms") && !mp->timeline()->inFrames());
        CHECK(d->actions().size() == before.size() && d->actions()[1].p == before[1].p && d->actions()[6].p == before[6].p);
        while (d->undo()->canRedo()) d->undo()->redo();
        for (int k = 0; k < 5; ++k) QCoreApplication::processEvents();
        CHECK(lib.macro(fm.id)->play.frames && mp->list()->model()->frameOf(4) == 16);
        // back to ms the other way
        mp->inspector()->showMacro();
        choice("Timing")->setCurrentIndex(0);
        for (int k = 0; k < 5; ++k) QCoreApplication::processEvents();
        CHECK(!lib.macro(fm.id)->play.frames && row(1).endsWith(QLatin1String("ms")) && !choice("Frame rate"));
        choice("Timing")->setCurrentIndex(1);
        for (int k = 0; k < 5; ++k) QCoreApplication::processEvents();
        choice("Frame rate")->setCurrentIndex(0);
        for (int k = 0; k < 5; ++k) QCoreApplication::processEvents();
        told = false;
        for (auto *x : mp->inspector()->findChildren<QLabel *>()) told |= x->text().startsWith(QLatin1String("Starfarer 60"));
        CHECK(told && !lib.macro(fm.id)->play.fpsLive);
        lib.setSetting(QStringLiteral("liveFrames"), false);
        choice("Frame rate")->setCurrentIndex(1);
        for (int k = 0; k < 5; ++k) QCoreApplication::processEvents();
        told = false;
        for (auto *x : mp->inspector()->findChildren<QLabel *>()) told |= x->text().contains(QLatin1String("turned off under Speed of games"));
        CHECK(told && lib.macro(fm.id)->play.fpsLive);
        lib.setSetting(QStringLiteral("liveFrames"), true);
        choice("Frame rate")->setCurrentIndex(2);
        for (int k = 0; k < 5; ++k) QCoreApplication::processEvents();
        CHECK(lib.macro(fm.id)->play.fpsOwn && lib.macro(fm.id)->play.frames && !lib.macro(fm.id)->play.fpsLive);
        told = false;
        for (auto *x : mp->inspector()->findChildren<QLabel *>()) told |= x->text() == QLatin1String("One frame: 16.67 ms");
        CHECK(told);
        // it plays, and shows the frame it's on
        e.startMacro(fm.id, {});
        QTest::qWait(250);
        bool counting = false;
        for (auto *x : mp->findChildren<QLabel *>()) counting |= x->text().startsWith(QLatin1String("frame ")) && x->text().contains(QLatin1String("60 a second"));
        CHECK(counting);
        for (int k = 0; k < 200 && !e.runs().isEmpty(); ++k) QTest::qWait(10);
        // following a game, on the screen
        {
            FrameCounter game;
            qint64 at = 0;
            for (int i = 0; i < 40; ++i) game.tick(at += 8333);
            game.setLive(true);
            e.setLiveSource(&game);
            FrameHud hud(&e);
            hud.setAttribute(Qt::WA_DontShowOnScreen);
            CHECK(FrameHud::text(119.7, true, 16, 0, 0).contains(QLatin1String("120 fps")) && FrameHud::text(119.7, true, 16, 0, 0).contains(QLatin1String("frame 16")));
            CHECK(!FrameHud::text(60, true, 3, 0, 0).contains(QLatin1String("missed")) && FrameHud::text(60, true, 3, 2, 1).contains(QLatin1String("2 missed")) && FrameHud::text(60, false, 3, 0, 0).contains(QLatin1String("as set")));
            lib.setSetting(QStringLiteral("liveHud"), QStringLiteral("always"));
            QTest::qWait(400);
            CHECK(hud.isVisible());
            shot("19-hud", &hud);
            game.setLive(false);
            QTest::qWait(300);
            CHECK(!hud.isVisible());  // no game
            lib.setSetting(QStringLiteral("liveHud"), QStringLiteral("off"));
            game.setLive(true);
            QTest::qWait(300);
            CHECK(!hud.isVisible());
            lib.setSetting(QStringLiteral("liveHud"), QStringLiteral("macro"));
            e.setLiveSource(nullptr);
        }
        // a recording in frames
        RecordOptions ro;
        ro.frames = true;
        RecordDialog rd(ro, &w);
        CHECK(rd.options().frames && RecordOptions::fromJson(rd.options().toJson()).frames);
        rd.setAttribute(Qt::WA_DontShowOnScreen);
        rd.show();
        shot("18-frames-record", &rd);
        lib.macros.removeIf([&](const Macro &m) { return m.id == fm.id; });
        mp->open(lib.macroByName(QStringLiteral("Test"))->id);
    }

    // ---- maximum speed in the inspector
    {
        Macro &m = *const_cast<Macro *>(lib.macroByName(QStringLiteral("Test")));
        const Playback was = m.play;
        m.play.max = true;
        m.play.cap = Cap::Auto;
        lib.touch();
        w.setPage(0);
        mp->open(m.id);
        for (auto *tb : w.findChildren<QTabBar *>())
            for (int i = 0; i < tb->count(); ++i)
                if (tb->tabText(i) == QLatin1String("Macro")) tb->setCurrentIndex(i);
        QTest::qWait(100);
        bool said = false;
        for (auto *x : w.findChildren<QLabel *>()) said |= x->text() == QLatin1String("Automatic: 8,700 inputs/s on this PC");
        CHECK(said);
        shot("15-max");
        m.play = was;
        lib.touch();
    }

    // ---- the Automation side
    {
        auto *tabs = w.findChild<QTabBar *>(QStringLiteral("pageTabs"));
        const auto shown = [&] {
            QStringList l;
            for (int i = 0; i < tabs->count(); ++i)
                if (tabs->isTabVisible(i)) l << tabs->tabText(i);
            return l.join(QLatin1Char(' '));
        };
        w.setPage(0);
        CHECK(!w.automation());
        CHECK(shown() == QLatin1String("Macros Bindings Text Tools Activity Devices"));
        w.setSide(true);
        CHECK(w.automation());
        CHECK(shown() == QLatin1String("Flows Recipes Scripts Data Runs Text Activity"));
        CHECK(tabs->tabText(tabs->currentIndex()) == QLatin1String("Flows"));
        const int before = int(lib.macros.size());
        CHECK(w.recipePage()->addRecipe(QStringLiteral("invoices"), false));
        CHECK(w.recipePage()->addRecipe(QStringLiteral("bank"), false));
        CHECK(w.recipePage()->addRecipe(QStringLiteral("webform"), false));
        CHECK(w.recipePage()->addRecipe(QStringLiteral("portal"), false));
        CHECK(w.recipePage()->addRecipe(QStringLiteral("monthly"), false));
        CHECK(int(lib.macros.size()) == before + 5);
        const Macro *inv = lib.macroByName(QStringLiteral("Invoices from a list"));
        CHECK(inv && inv->flow());
        w.flows()->open(inv->id);
        CHECK(tabs->tabText(tabs->currentIndex()) == QLatin1String("Flows"));
        QTest::qWait(500);
        w.flows()->list()->select({w.flows()->doc()->actions()[12].uid});
        shot("30-flows");
        w.flows()->open(lib.macroByName(QStringLiteral("Sign in and download a report"))->id);
        QTest::qWait(500);
        w.flows()->inspector()->showMacro();
        shot("31-flow-check");
        bool said = false;
        for (auto *b : w.flows()->findChildren<QPushButton *>()) said |= b->text().contains(QLatin1String("No password is chosen"));
        CHECK(said);
        // what's on one side isn't on the other
        for (auto *t : w.macros()->findChildren<QTreeWidget *>(QStringLiteral("browserTree")))
            for (auto *i : t->findItems(QStringLiteral("*"), Qt::MatchWildcard | Qt::MatchRecursive)) CHECK(i->text(0) != QLatin1String("Invoices from a list"));
        // a run, with its variables and messages
        {
            Macro m;
            m.id = newId();
            m.name = QStringLiteral("Totals per region");
            m.side = QStringLiteral("auto");
            m.actions = {makeAction(QStringLiteral("flow.step"), {{"name", "Make the list"}}), makeAction(QStringLiteral("tb.make"), {{"cols", "Region, Who, Amount"}, {"rows", "North, Ann, 120\nSouth, Ben, 80\nNorth, Cat, 300"}}), makeAction(QStringLiteral("flow.step"), {{"name", "Add up"}}), makeAction(QStringLiteral("tb.group"), {{"by", "Region"}, {"var", "totals"}}), makeAction(QStringLiteral("eg.log"), {{"text", "{len(totals)} regions, {sum(totals, 'Amount')} in all"}}), makeAction(QStringLiteral("delay"), {{"ms", 1500}})};
            lib.macros.append(m);
            lib.touch();
            w.flows()->open(m.id);
            w.flows()->play();
            QTest::qWait(1100);
            shot("32-flow-runs");
            QTest::qWait(1500);
            Macro bad = m;
            bad.id = newId();
            bad.name = QStringLiteral("Reads what isn't there");
            bad.picture = false;
            bad.actions = {makeAction(QStringLiteral("flow.step"), {{"name", "Look for it"}}), makeAction(QStringLiteral("delay"), {{"ms", 200}}), makeAction(QStringLiteral("flow.step"), {{"name", "Read it"}}), makeAction(QStringLiteral("csv.read"), {{"file", "C:\\not\\there.csv"}})};
            lib.macros.append(bad);
            lib.touch();
            e.rebuild();
            e.startMacro(bad.id, {});
            QTest::qWait(900);
        }
        w.setPage(QStringLiteral("recipes"));
        shot("33-recipes");
        w.setPage(QStringLiteral("scripts"));
        shot("34-scripts-empty");
        w.scriptPage()->add(QStringLiteral("ahk2"), QStringLiteral("Hotkeys"), QStringLiteral("#Requires AutoHotkey v2\n#SingleInstance Force\n\n; Ctrl+Alt+D types today's date\n^!d::SendText(FormatTime(, \"yyyy-MM-dd\"))\n\n::mfg::Kind regards\n\n^!Space:: {\n    WinSetAlwaysOnTop(-1, \"A\")\n    ToolTip(\"On top\")\n    SetTimer(() => ToolTip(), -1200)\n}\n"), true);
        w.scriptPage()->add(QStringLiteral("python"), QStringLiteral("Statistics"), QStringLiteral("import statistics\n\nvalues = [3, 5, 8, 13]\nOut('mean', statistics.mean(values))\nGive('mean', statistics.mean(values))\n"));
        shot("35-scripts");
        e.setGlobal(QStringLiteral("company"), QStringLiteral("Harbour Books"));
        e.setGlobal(QStringLiteral("rate"), 0.2);
        Queue(lib.dir(), QStringLiteral("web form")).add(Table::fromCsv(QStringLiteral("Name,Email\nIris,iris@example.com\nTom,tom@example.com")).toVariant(), QStringLiteral("Email"));
        w.setPage(QStringLiteral("data"));
        shot("36-data");
        for (auto *t : w.dataPage()->findChildren<QTabBar *>()) t->setCurrentIndex(2);
        shot("37-data-work");
        w.setPage(QStringLiteral("runs"));
        QTest::qWait(150);
        shot("38-runs");
        CHECK(e.history().list().size() >= 2);
        CHECK(e.history().list().first().result == QLatin1String("failed"));
        // forms that flows ask with
        AskForm form(QStringLiteral("Name*\nDate: date = 2026-05-03\nKind: choice Invoice|Offer = Offer\nAmount: number = 100\nPaid: check = yes\nNotes: long"));
        form.resize(420, form.sizeHint().height());
        shot("39-form", &form);
        CHECK(form.missing() == QLatin1String("Name"));
        CHECK(form.values()[QStringLiteral("Kind")].toString() == QLatin1String("Offer") && form.values()[QStringLiteral("Amount")].toDouble() == 100 && form.values()[QStringLiteral("Paid")].toBool() && form.values()[QStringLiteral("Date")].toString() == QLatin1String("2026-05-03"));
        // what it's about, as a page
        const QString doc = FlowCheck::document(*lib.macroByName(QStringLiteral("Invoices from a list")), &lib);
        CHECK(doc.contains(QLatin1String("Write the invoices")) && doc.contains(QLatin1String("Word")));
        QFile df(dir + QStringLiteral("/flow.html"));
        if (df.open(QIODevice::WriteOnly)) df.write(doc.toUtf8());
        for (const Registry *r : {&actionDefs(), &triggerDefs()})
            for (const Def &def : r->all()) {
                if (Theme::glyph(def.icon).isEmpty()) qWarning("no picture: %s (%s)", qPrintable(def.id), qPrintable(def.icon));
                CHECK(!Theme::glyph(def.icon).isEmpty());
            }
        for (const Recipe &r : recipes()) CHECK(!Theme::glyph(r.icon).isEmpty());
        // every recipe's action is drawn and can be changed
        for (const Recipe &r : recipes()) {
            Macro m = r.make();
            m.id = newId();
            m.name = lib.uniqueName(r.name);
            lib.macros.append(m);
            w.flows()->open(m.id);
            for (int i = 0; i < w.flows()->doc()->actions().size(); i += 3) w.flows()->list()->select({w.flows()->doc()->actions()[i].uid});
            int errors = 0;
            for (const Finding &f : FlowCheck::check(*lib.macro(m.id), &lib))
                if (f.level != Finding::Hint) {
                    const bool needed = f.text.contains(QLatin1String("password")) || f.text.contains(QLatin1String("isn't installed"));
                    if (!needed) qWarning("%s: %s", qPrintable(r.id), qPrintable(f.text)), ++errors;
                }
            CHECK(errors == 0);
            w.flows()->open({});
            lib.macros.removeLast();
        }
        lib.touch();
        w.setSide(false);
        CHECK(!w.automation());
        CHECK(tabs->tabText(tabs->currentIndex()) == QLatin1String("Macros"));
        // only one of them
        lib.setSetting(QStringLiteral("custSides"), QStringLiteral("auto"));
        CHECK(w.automation());
        w.setPage(0);
        CHECK(w.automation());
        lib.setSetting(QStringLiteral("custSides"), QString());
        w.setSide(false);
        w.setPage(0);
        open("Key combo");
    }

    // ---- customising: at once
    {
        auto *tabs = w.findChild<QTabBar *>(QStringLiteral("pageTabs"));
        CHECK(tabs && tabs->count() == 11);
        const auto shown = [&] {
            QStringList l;
            for (int i = 0; i < tabs->count(); ++i)
                if (tabs->isTabVisible(i)) l << tabs->tabText(i);
            return l.join(QLatin1Char(' '));
        };
        w.setPage(0);
        CHECK(shown() == QLatin1String("Macros Bindings Text Tools Activity Devices"));
        lib.setSetting(QStringLiteral("custPages"), QStringList{QStringLiteral("devices"), QStringLiteral("macros"), QStringLiteral("text")});
        CHECK(shown() == QLatin1String("Devices Macros Text"));
        w.setPage(4);  // hidden, but asked for
        CHECK(shown() == QLatin1String("Devices Macros Text Activity"));
        w.setPage(2);
        CHECK(shown() == QLatin1String("Devices Macros Text") && tabs->tabText(tabs->currentIndex()) == QLatin1String("Text"));
        lib.setSetting(QStringLiteral("custPages"), QStringList{QStringLiteral("text")});
        CHECK(shown() == QLatin1String("Macros Text"));
        lib.setSetting(QStringLiteral("custPages"), QStringList());
        CHECK(shown() == QLatin1String("Macros Bindings Text Tools Activity Devices"));
        w.setPage(0);
        lib.setSetting(QStringLiteral("custQuick"), QStringList{QStringLiteral("text.paste"), QStringLiteral("delay"), QStringLiteral("nonsense")});
        QTest::qWait(120);
        int delays = 0, taps = 0;
        for (auto *b : mp->findChildren<QToolButton *>()) {
            delays += b->toolTip() == QLatin1String("Delay");
            taps += b->toolTip() == QLatin1String("Press a key");
        }
        CHECK(delays == 1 && taps == 0);
        lib.setSetting(QStringLiteral("custQuick"), Custom::standardQuick());
        // new things
        lib.setSetting(QStringLiteral("newMode"), QStringLiteral("toggle"));
        lib.setSetting(QStringLiteral("newHold"), 33);
        lib.setSetting(QStringLiteral("newDelay"), 120);
        const QString nid = mp->newMacro();
        Macro *nm = lib.macro(nid);
        CHECK(nm && nm->play.mode == PlayMode::Toggle);
        mp->insertAction(QStringLiteral("key.tap"));
        mp->insertAction(QStringLiteral("delay"));
        QTest::qWait(60);
        CHECK(d->actions().size() == 2 && d->actions()[0].p.value("hold").toDouble() == 33 && d->actions()[1].p.value("ms").toDouble() == 120);
        lib.setSetting(QStringLiteral("newMode"), QString());
        lib.setSetting(QStringLiteral("newHold"), -1);
        lib.setSetting(QStringLiteral("newDelay"), -1);
        lib.setSetting(QStringLiteral("askDelete"), false);
        const int before = int(lib.macros.size());
        mp->removeMacro();  // nobody is asked
        CHECK(lib.macros.size() == before - 1 && !lib.macro(nid));
        lib.setSetting(QStringLiteral("askDelete"), true);
        for (const char *sort : {"last", "plays", "new", "name"}) {
            lib.setSetting(QStringLiteral("custSort"), QLatin1String(sort));
            mp->refreshTree();
        }
        lib.setSetting(QStringLiteral("custStatusOff"), QStringList{QStringLiteral("version"), QStringLiteral("profile")});
        QTest::qWait(60);
        shot("27-custom-status");
        lib.setSetting(QStringLiteral("custStatusOff"), QStringList());
        // messages and the frame display
        Osd osd;
        osd.setAttribute(Qt::WA_DontShowOnScreen);
        for (const char *face : {"panel", "dark", "light", "accent"}) {
            osd.setLook(QStringLiteral("large"), QStringLiteral("topright"), 1, QLatin1String(face), 94);
            osd.showText(QStringLiteral("Hotkeys on"), 400);
            shot(qPrintable(QStringLiteral("28-osd-") + QLatin1String(face)), &osd);
        }
        osd.hide();
        CHECK(FrameHud::text(60, true, 5, 0, 0, {QStringLiteral("fps")}) == FrameHud::text(144, true, 5, 0, 0, {QStringLiteral("fps")}));
        CHECK(!FrameHud::text(60, true, 5, 2, 0, {QStringLiteral("frame"), QStringLiteral("missed")}).contains(QLatin1String("missed")));
        open("Key combo");
    }

    // ---- accessibility
    {
        qInfo("the main window can be as small as %d x %d", w.minimumSizeHint().width(), w.minimumSizeHint().height());
        for (int i = 0; i < 11; ++i) {
            w.setPage(i);
            if (auto *sw = w.findChild<QStackedWidget *>()) qInfo("  page %d: %d x %d", i, sw->currentWidget()->minimumSizeHint().width(), sw->currentWidget()->minimumSizeHint().height());
        }
        // every text can be read
        auto lum = [](const QColor &c) {
            auto f = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
            return 0.2126 * f(c.redF()) + 0.7152 * f(c.greenF()) + 0.0722 * f(c.blueF());
        };
        auto ratio = [&](const QColor &a, const QColor &b) {
            const double x = lum(a), y = lum(b);
            return (qMax(x, y) + 0.05) / (qMin(x, y) + 0.05);
        };
        const bool hc = look.contrast == QLatin1String("high");
        for (const QColor &bg : {Theme::BG, Theme::PANEL, Theme::PANEL_2, Theme::FIELD}) {
            CHECK(ratio(Theme::TEXT, bg) >= (hc ? 14 : 9));
            CHECK(ratio(Theme::TEXT_DIM, bg) >= (hc ? 10 : 4.5));
            CHECK(ratio(Theme::ACCENT, bg) >= (hc ? 7 : 4.5));
            CHECK(ratio(Theme::ACCENT_2, bg) >= (hc ? 7 : 4.5));
            CHECK(ratio(Theme::ERROR_, bg) >= 4.5 && ratio(Theme::GOOD, bg) >= 4.5);
        }
        CHECK(ratio(Theme::TEXT, Theme::SELECTED) >= (hc ? 7 : 7) && ratio(Theme::tone(0x14, 0x14, 0x14), Theme::ACCENT) >= 4);
        if (hc) CHECK(ratio(Theme::BORDER, Theme::BG) >= 4.5);

        // what a screen reader calls things, and whether the keyboard gets there
        int nameless = 0, unreachable = 0, seen = 0;
        auto audit = [&](QWidget *top, const char *where) {
            QCoreApplication::processEvents();
            for (QWidget *x : top->findChildren<QWidget *>()) {
                const bool button = qobject_cast<QAbstractButton *>(x);
                const bool field = qobject_cast<QLineEdit *>(x) || qobject_cast<QComboBox *>(x) || qobject_cast<QAbstractItemView *>(x) || qobject_cast<QPlainTextEdit *>(x) || x->inherits("KeyboardView");
                if (!button && !field) continue;
                if (!x->isVisibleTo(top) || x->objectName().startsWith(QLatin1String("qt_")) || !x->isEnabled()) continue;
                if (qobject_cast<QComboBox *>(x->parentWidget()) || x->inherits("QComboBoxListView") || x->inherits("QTableCornerButton") || x->inherits("QHeaderView") || x->window() != top || (x->parentWidget() && x->parentWidget()->inherits("QTabBar"))) continue;
                ++seen;
                QAccessibleInterface *ai = QAccessible::queryAccessibleInterface(x);
                const QString n = ai ? ai->text(QAccessible::Name) : QString();
                const bool glyph = !n.isEmpty() && n[0].unicode() >= 0xE000 && n[0].unicode() <= 0xF8FF;
                if ((n.trimmed().isEmpty() || glyph) && !qobject_cast<QAbstractItemView *>(x) && !qobject_cast<QPlainTextEdit *>(x)) {
                    ++nameless;
                    qWarning() << "no name:" << where << x->metaObject()->className() << x->objectName() << x->toolTip().left(40) << (x->parentWidget() ? x->parentWidget()->metaObject()->className() : "");
                }
                if (x->focusPolicy() == Qt::NoFocus) {
                    ++unreachable;
                    qWarning() << "not by keyboard:" << where << x->metaObject()->className() << x->objectName() << n.left(40);
                }
            }
        };
        static const char *names[] = {"macros", "bindings", "text", "tools", "activity", "devices"};
        for (int i = 0; i < 6; ++i) {
            w.setPage(i);
            audit(&w, names[i]);
        }
        for (int i = 0; i < 3; ++i) {
            w.devices()->show(i);
            audit(&w, "devices, inside");
        }
        FormContext gc{&lib, &e, {}};
        CustomDialog cd(&gc, &w);
        cd.setAttribute(Qt::WA_DontShowOnScreen);
        cd.show();
        auto *ct = cd.findChild<QTabWidget *>();
        CHECK(ct && ct->count() == 5);
        for (int i = 0; ct && i < ct->count(); ++i) {
            ct->setCurrentIndex(i);
            audit(&cd, "customise");
            shot(qPrintable(QStringLiteral("26-custom-%1").arg(i + 1)), &cd);
        }
        cd.choose(QColor(0x46, 0xc2, 0xb0));
        CHECK(Theme::loadStyle(lib.dir()).accent == QColor(0x46, 0xc2, 0xb0));
        bool restart = false;
        for (auto *x : cd.findChildren<QPushButton *>()) restart |= x->text() == QLatin1String("Start again now") && x->isVisibleTo(&cd);
        CHECK(restart);
        cd.choose(QColor(0xff, 0x7a, 0x3d));
        cd.close();
        CreditsDialog cr(&w);
        cr.setAttribute(Qt::WA_DontShowOnScreen);
        cr.show();
        audit(&cr, "credits");
        auto *credits = cr.findChild<QTextBrowser *>();
        CHECK(credits && credits->toPlainText().contains(QLatin1String("Harpiart")) && credits->toPlainText().contains(QLatin1String("Attribution 4.0")));
        shot("34-credits", &cr);
        cr.close();
        AccessDialog ad(&gc, &w);
        ad.setAttribute(Qt::WA_DontShowOnScreen);
        ad.show();
        auto *tabs = ad.findChild<QTabWidget *>();
        for (int i = 0; i < tabs->count(); ++i) {
            tabs->setCurrentIndex(i);
            audit(&ad, "accessibility");
            shot(QByteArray(QByteArray("16-access-") + QByteArray::number(i + 1)).constData(), &ad);
        }
        SettingsDialog set(&gc, &w);
        set.setAttribute(Qt::WA_DontShowOnScreen);
        set.show();
        audit(&set, "settings");
        GamesDialog gd(&gc, &w);
        gd.setAttribute(Qt::WA_DontShowOnScreen);
        gd.show();
        audit(&gd, "games");
        GameTest gt(&e);
        GameSpeedDialog gs(&gc, &gt, &w);
        gs.setAttribute(Qt::WA_DontShowOnScreen);
        gs.show();
        audit(&gs, "games' speed");
        GameSpeedEdit ge(&gc, {}, &w);
        ge.setAttribute(Qt::WA_DontShowOnScreen);
        ge.show();
        audit(&ge, "a game's speed");
        CHECK(seen > 150 && nameless == 0 && unreachable == 0);
        qInfo("%d controls: %d without a name, %d not by keyboard", seen, nameless, unreachable);

        // the actions, as they're read out
        w.setPage(0);
        mp->open(lib.macroByName(QStringLiteral("Press, hold, release"))->id);
        QAccessibleInterface *li = QAccessible::queryAccessibleInterface(mp->list());
        CHECK(li && li->childCount() >= 7);
        bool said = false;
        for (int i = 0; li && i < li->childCount(); ++i)
            if (QAccessibleInterface *ch = li->child(i)) said |= ch->text(QAccessible::Name) == QLatin1String("2: Press a key, E");
        CHECK(said);

        // the settings end up where they're read
        for (auto *cb : ad.findChildren<QCheckBox *>())
            if (cb->text().startsWith(QLatin1String("Press once")) || cb->text().startsWith(QLatin1String("Thick frame"))) cb->click();
        for (auto *cb : ad.findChildren<QComboBox *>()) {
            if (cb->accessibleName() == QLatin1String("Size of everything")) cb->setCurrentIndex(cb->findText(QStringLiteral("150 %"))), emit cb->activated(cb->currentIndex());
            if (cb->accessibleName() == QLatin1String("Hotkeys one key after another")) cb->setCurrentIndex(1), emit cb->activated(1);
            if (cb->accessibleName() == QLatin1String("Size of messages on screen")) cb->setCurrentIndex(2), emit cb->activated(2);
        }
        CHECK(lib.setting(QStringLiteral("accHoldToggle")).toBool() && lib.setting(QStringLiteral("accSticky")).toString() == QLatin1String("on") && lib.setting(QStringLiteral("accOsdSize")).toString() == QLatin1String("huge"));
        const Access::Look l2 = Access::load(lib.dir());
        CHECK(l2.scale == 150 && l2.ring);
        bool again = false;
        for (auto *pb : ad.findChildren<QPushButton *>()) again |= pb->text() == QLatin1String("Start again now") && pb->isVisibleTo(&ad);
        CHECK(again);
        shot("16-access-changed", &ad);
        lib.setSetting(QStringLiteral("accHoldToggle"), false);
        lib.setSetting(QStringLiteral("accSticky"), QStringLiteral("windows"));
        lib.setSetting(QStringLiteral("accOsdSize"), QStringLiteral("normal"));
        Access::save(lib.dir(), {});

        // messages of every size, inside of the screen
        for (const char *where : {"bottom", "top", "middle", "pointer"})
            for (const char *size : {"normal", "large", "huge"}) {
                Osd o;
                o.setAttribute(Qt::WA_DontShowOnScreen);
                o.setLook(QString::fromLatin1(size), QString::fromLatin1(where), 2);
                o.showText(QStringLiteral("A message that is rather long, because someone wrote a whole sentence, and then another one, into what a macro is supposed to say"), 300);
                const QScreen *sc = QGuiApplication::screenAt(QCursor::pos());
                if (!sc) sc = QGuiApplication::primaryScreen();
                CHECK(sc->availableGeometry().contains(o.geometry()));
            }
        mp->open(lib.macroByName(QStringLiteral("Test"))->id);
    }

    // ---- many delays at once
    {
        Actions many;
        for (const int v : {10, 20, 30}) many << makeAction(QStringLiteral("delay"), {{"ms", v}}) << makeAction(QStringLiteral("key.tap"), {{"keys", "A"}});
        d->apply(QStringLiteral("x"), many);
        QSet<quint32> sel;
        for (const Action &x : many)
            if (x.type == QLatin1String("delay")) sel.insert(x.uid);
        mp->list()->select(sel);
        auto press = [&](const char *name) {
            for (auto *t : w.findChildren<DelayTools *>())
                for (auto *pb : t->findChildren<QPushButton *>())
                    if (pb->text() == QLatin1String(name)) pb->click();
        };
        auto ms = [&](int i) { return d->actions()[i * 2].p.value(QStringLiteral("ms")).toDouble(); };
        press("Scale");  // to 50 %
        CHECK(ms(0) == 5 && ms(1) == 10 && ms(2) == 15);
        CHECK(mp->list()->rows().size() == 3);
        press("Add");    // 10 ms
        CHECK(ms(0) == 15 && ms(2) == 25);
        press("Vary");   // ± 20 %
        CHECK(ms(0) == 12 && d->actions()[0].p.value(QStringLiteral("max")).toDouble() == 18);
        press("Set");    // 50 ms
        CHECK(ms(0) == 50 && ms(1) == 50 && d->actions()[0].p.value(QStringLiteral("max")).toDouble() == 0);
        for (int k = 0; k < 4; ++k) d->undo()->undo();
        CHECK(ms(0) == 10 && ms(2) == 30);
        press("Remove these delays");
        CHECK(d->actions().size() == 3);
    }

    // ---- choosing a key by pressing it
    {
        FormContext kc{&lib, &e, {}};
        KeyField combo(&kc, true), key(&kc, false);
        combo.capture();
        emit e.captured(Keys::fromName(QStringLiteral("LCtrl")), 0, true);
        emit e.captured(Keys::fromName(QStringLiteral("K")), Keys::Ctrl, true);
        CHECK(combo.value() == QLatin1String("Ctrl+K"));
        combo.capture();
        emit e.captured(Keys::fromName(QStringLiteral("LShift")), 0, true);
        emit e.captured(Keys::fromName(QStringLiteral("LShift")), 0, false);  // a modifier on its own
        CHECK(combo.value() == QLatin1String("LShift"));
        combo.capture();
        emit e.captured(Keys::fromName(QStringLiteral("LAlt")), 0, true);
        emit e.captured(Keys::fromName(QStringLiteral("WheelUp")), Keys::Alt, true);
        CHECK(combo.value() == QLatin1String("Alt+WheelUp"));
        key.capture();
        emit e.captured(Keys::fromName(QStringLiteral("NumEnter")), Keys::Ctrl, true);
        CHECK(key.value() == QLatin1String("NumEnter"));
    }

    // ---- what a macro asks
    if (argc > 3) {  // these show up on the screen for a moment
        auto dialog = [&]() -> QDialog * {
            for (int k = 0; k < 100; ++k) {
                for (QWidget *x : QApplication::topLevelWidgets())
                    if (auto *dl = qobject_cast<QDialog *>(x); dl && dl->isVisible()) return dl;
                QTest::qWait(10);
            }
            return nullptr;
        };
        auto result = [&](const char *type, const QJsonObject &p, const char *var, const std::function<void(QDialog *)> &act) {
            Macro m;
            m.id = newId();
            m.name = QStringLiteral("Ask");
            m.actions = {makeAction(QString::fromLatin1(type), p), makeAction(QStringLiteral("var.set"), {{"var", "got"}, {"value", QString::fromLatin1(var)}, {"scope", "global"}})};
            e.setGlobal(QStringLiteral("got"), QStringLiteral("(none)"));
            e.startProgram(std::make_shared<Program>(Program::compile(m)), {});
            QDialog *dl = dialog();
            CHECK(dl);
            if (dl) act(dl);
            for (int k = 0; k < 200 && !e.runs().isEmpty(); ++k) QTest::qWait(10);
            CHECK(e.runs().isEmpty());
            QTest::qWait(30);
            return Expr::toStr(e.globals().value(QStringLiteral("got")));
        };
        auto click = [](QDialog *dl, const char *t) {
            for (auto *b : dl->findChildren<QPushButton *>())
                if (b->text() == QLatin1String(t)) return b->click();
        };
        CHECK(result("ask.text", {{"title", "Name?"}, {"var", "a"}}, "a", [&](QDialog *dl) {
                  dl->findChild<QLineEdit *>()->setText(QStringLiteral("Zoë"));
                  click(dl, "OK");
              }) == QStringLiteral("Zoë"));
        CHECK(result("ask.text", {{"title", "Name?"}, {"var", "a"}, {"stop", true}}, "a", [&](QDialog *dl) { click(dl, "Cancel"); }) == QLatin1String("(none)"));
        CHECK(result("ask.choice", {{"items", "red\ngreen"}, {"var", "a"}}, "a", [&](QDialog *dl) {
                  dl->findChild<QListWidget *>()->setCurrentRow(1);
                  click(dl, "OK");
              }) == QLatin1String("green"));
        CHECK(result("sys.message", {{"text", "Sure?"}, {"buttons", "yesno"}, {"var", "a"}}, "a", [&](QDialog *dl) { click(dl, "No"); }) == QLatin1String("no"));
        CHECK(result("sys.message", {{"text", "Sure?"}, {"buttons", "ok"}, {"var", "a"}}, "a", [&](QDialog *) { e.stopAll(); }) == QLatin1String("(none)"));  // stopped while it asks

        // ---- picking on the screen
        for (const auto kind : {Overlay::Region, Overlay::Point, Overlay::Picture}) {
            QScreen *sc = QGuiApplication::screens().last();
            const double dpr = sc->devicePixelRatio();
            QTimer::singleShot(700, [&] {
                for (QWidget *x : QApplication::topLevelWidgets()) {
                    if (!x->isVisible() || x->screen() != sc || x->geometry() != sc->geometry()) continue;
                    QTest::mouseMove(x, QPoint(100, 120));
                    QTest::mousePress(x, Qt::LeftButton, {}, QPoint(100, 120));
                    QTest::mouseMove(x, QPoint(300, 260));
                    QTest::mouseRelease(x, Qt::LeftButton, {}, QPoint(300, 260));
                    return;
                }
                qWarning("no cover");
                std::exit(9);
            });
            const auto r = Overlay::pick(kind, nullptr);
            CHECK(r.ok);
            const QPoint o = sc->geometry().topLeft();
            if (kind == Overlay::Point) CHECK(r.point == o + (QPointF(300, 260) * dpr).toPoint());
            else CHECK(r.region.topLeft() == o + (QPointF(100, 120) * dpr).toPoint() && r.region.width() == qRound(200 * dpr) + 1);
            if (kind == Overlay::Picture) CHECK(r.image.size() == r.region.size());
        }
    }

    // ---- forms: every definition can be edited
    FormContext ctx{&lib, &e, lib.profiles[0].id};
    for (Registry *r : {&actionDefs(), &conditionDefs(), &triggerDefs(), &functionDefs()})
        for (const Def &def : r->all()) {
            Form form(&ctx);
            form.setDef(&def, r->defaults(def.id));
            CHECK(form.values() == r->defaults(def.id));  // just showing it changes nothing
        }
    qInfo("%d actions, %d triggers, %d conditions, %d key functions; %d failures", int(actionDefs().all().size()) - 1, int(triggerDefs().all().size()), int(conditionDefs().all().size()), int(functionDefs().all().size()) - 1, failures);
    return failures ? 1 : 0;
}
