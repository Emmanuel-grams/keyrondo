// Draws every page into a picture without showing a window, and checks a few things a person would do.
//   egshots <folder for the pictures> <examples.keyrondo>
#include <QAccessible>
#include <QApplication>
#include <QElapsedTimer>
#include <cmath>
#include <QDialog>
#include <QDir>
#include <QLabel>
#include <QFile>
#include <QScreen>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTest>
#include <QSignalSpy>
#include <QHeaderView>
#include <QTextBrowser>
#include <QResource>
#include <QMap>
#include <QStyleHints>
#include <QScrollBar>
#include <QStatusBar>
#include <QListWidget>
#include <QPointer>
#include <QToolButton>
#include <QPainter>
#include <utility>
#include <algorithm>
#include <cstring>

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
#include "engine/assistant.h"
#include "engine/winutil.h"
#include "core/pad.h"
#include "ui/keypick.h"
#include "ui/padbind.h"
#include "ui/padview.h"
#include "ui/tools.h"
#include "ui/motion.h"
#include "ui/timeline.h"
#include "ui/widgets.h"
#include "ui/gesture.h"
#include "ui/midilearn.h"
#include "ui/palette.h"
#include "ui/whatsnew.h"
#include "engine/midi.h"
#include "version.h"
#include <QSettings>
#include <QAction>
#include <QMenu>
#include <QMenuBar>
#include <QTreeWidget>
#include <QHelpEvent>
#include <QLineEdit>
#include <QTabBar>
#include <QToolButton>
#include <QToolTip>
#include <QWindow>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

struct Quiet : Output {
    void key(Keys::Code, bool) override {}
    void button(Keys::Code, bool) override {}
    void wheel(int, int) override {}
    void moveTo(int, int) override {}
    void moveBy(int, int) override {}
    void text(const QString &) override {}
    QPoint cursor() override { return {400, 300}; }
};

// QTest::mouseMove with no button held moves the real pointer (QCursor::setPos): the pointer of whoever runs this. This
// only tells the widget.
static void hover(QWidget *w, QPoint pos) {
    QMouseEvent me(QEvent::MouseMove, pos, w->mapToGlobal(pos), Qt::NoButton, Qt::NoButton, Qt::NoModifier, QPointingDevice::primaryPointingDevice());
    QApplication::sendEvent(w, &me);
    qApp->processEvents();
}

static int failures = 0;
// Every text is in the app's type (EG Tessel, unless someone chose another under Accessibility), but icons (Segoe Fluent
// Icons, or MDL2 Assets on an older Windows). Title bars, file dialogs and the tray's tooltip are drawn by Windows.
static QMap<QString, QStringList> g_otherFonts;  // family: where it was seen
static void checkFonts(QWidget *top, const char *where) {
    auto look = [&](QWidget *x) {
        const QString fam = QFontInfo(x->font()).family();
        if (fam == Theme::family() || fam.startsWith(QLatin1String("Segoe Fluent")) || fam.startsWith(QLatin1String("Segoe MDL2"))) return;
        QStringList &l = g_otherFonts[fam];
        const QString s = QStringLiteral("%1 %2 '%3'").arg(QLatin1String(where), QLatin1String(x->metaObject()->className()), x->objectName());
        if (!l.contains(s)) l << s;
    };
    look(top);
    for (QWidget *x : top->findChildren<QWidget *>())
        if (x->isVisibleTo(top)) look(x);
}
// Windows gives lists, menus, tooltips, the status bar and message boxes a font of their own (Segoe UI); the app's must win
static QStringList classFonts() {
    QStringList wrong;
    for (const char *c : {"QAbstractItemView", "QListView", "QTreeView", "QTableView", "QHeaderView", "QMenu", "QMenuBar", "QTipLabel", "QStatusBar", "QMessageBox", "QComboBox", "QDockWidgetTitle", "QMdiSubWindowTitleBar"})
        if (const QString f = QFontInfo(QApplication::font(c)).family(); f != Theme::family()) wrong << QStringLiteral("%1 %2").arg(QLatin1String(c), f);
    QMenu m;
    QTreeWidget t;
    QListWidget l;
    QStatusBar b;
    for (const auto &[name, f] : {std::pair{"a menu", QApplication::font(&m)}, {"a tree", QApplication::font(&t)}, {"a list", QApplication::font(&l)}, {"a status bar", QApplication::font(&b)}, {"a tooltip", QToolTip::font()}})
        if (QFontInfo(f).family() != Theme::family()) wrong << QStringLiteral("%1 %2").arg(QLatin1String(name), QFontInfo(f).family());
    return wrong;
}
#define CHECK(x) \
    do { \
        if (!(x)) { \
            ++failures; \
            qWarning("FAILED line %d: %s", __LINE__, #x); \
        } \
    } while (0)

// the windows of this program that can be seen, but the main one
static QStringList nativeWindows(HWND except) {  // Windows' own empty ones (the input indicator) don't count
    QStringList out;
    struct Ctx { HWND except; QStringList *out; } ctx{except, &out};
    EnumWindows([](HWND h, LPARAM p) -> BOOL {
        auto *c = reinterpret_cast<Ctx *>(p);
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        RECT box{};
        GetWindowRect(h, &box);
        if (pid != GetCurrentProcessId() || h == c->except || !IsWindowVisible(h) || box.right - box.left < 2 || box.bottom - box.top < 2) return TRUE;
        wchar_t cls[128] = {}, title[128] = {};
        GetClassNameW(h, cls, 128);
        GetWindowTextW(h, title, 128);
        RECT r{};
        GetWindowRect(h, &r);
        *c->out << QStringLiteral("%1 '%2' %3x%4 at %5,%6").arg(QString::fromWCharArray(cls), QString::fromWCharArray(title)).arg(r.right - r.left).arg(r.bottom - r.top).arg(r.left).arg(r.top);
        return TRUE;
    }, LPARAM(&ctx));
    return out;
}

int main(int argc, char **argv) {
    qputenv("EG_SILENT", "1");  // nothing is said aloud, the loudness stays
    qputenv("EG_NO_XINPUT", "1");
    QApplication app(argc, argv);
    // A widget shown before it has a parent opens as a window of its own: a white box titled "Keyrondo", if only for a
    // moment. Real windows say what they are (Qt::Window, Dialog, Popup, Tool, ToolTip); these don't.
    struct Stray : QObject {
        QStringList seen;
        bool eventFilter(QObject *o, QEvent *e) override {
            if (e->type() != QEvent::Show || !o->isWidgetType()) return false;
            auto *x = static_cast<QWidget *>(o);
            if (x->isWindow() && x->windowType() == Qt::Widget)
                seen << QStringLiteral("%1 '%2' %3x%4").arg(QString::fromLatin1(x->metaObject()->className()), x->objectName()).arg(x->width()).arg(x->height());
            return false;
        }
    } stray;
    app.installEventFilter(&stray);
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
    {  // the built-in font: EG Tessel, in the weights that are used, found by its family name
        QElapsedTimer t;
        t.start();
        const QString fam = Theme::standardFamily();
        qInfo("built-in font: %s, loaded in %.1f ms", qPrintable(fam), double(t.nsecsElapsed()) / 1e6);
        CHECK(fam == QLatin1String("EG Tessel"));
        for (const auto &[w, style] : {std::pair{QFont::Light, "Light"}, {QFont::Normal, "Regular"}, {QFont::DemiBold, "SemiBold"}, {QFont::Bold, "Bold"}}) {
            QFont f(fam);
            f.setPixelSize(13);
            f.setWeight(w);
            const QFontInfo i(f);
            if (i.family() != fam || i.styleName() != QLatin1String(style)) qWarning() << "weight" << int(w) << "comes out as" << i.family() << i.styleName();
            CHECK(i.family() == fam && i.styleName() == QLatin1String(style));
        }
        QFont it(fam);
        it.setItalic(true);
        CHECK(QFontInfo(it).styleName() == QLatin1String("Italic"));
        for (const char *s : {"Light", "Regular", "Italic", "SemiBold", "Bold"}) {  // as they are, read in place, with their licence
            const QResource r(QStringLiteral(":/fonts/EGTessel-%1.ttf").arg(QLatin1String(s)));
            CHECK(r.isValid() && r.compressionAlgorithm() == QResource::NoCompression && r.size() > 100000 && memcmp(r.data(), "\0\1\0\0", 4) == 0);
            CHECK(QByteArray::fromRawData(reinterpret_cast<const char *>(r.data()), r.size()).contains(QByteArray("O\0p\0e\0n\0 \0F\0o\0n\0t\0 \0L\0i\0c\0e\0n\0s\0e", 33)));
        }
        QFile ofl(QStringLiteral(":/fonts/OFL.txt"));
        CHECK(ofl.open(QIODevice::ReadOnly) && ofl.readAll().contains("Reserved Font Name \"EG Tessel\""));
    }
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
    if (!qEnvironmentVariableIsSet("EG_SHOW")) w.setAttribute(Qt::WA_DontShowOnScreen);  // EG_SHOW: really on a screen (run it on a desktop of its own)
    w.resize(1440, 900);
    w.show();
    auto shot = [&](const char *name, QWidget *x = nullptr) {
        QTest::qWait(120);
        (x ? x : &w)->grab().save(dir + QLatin1Char('/') + QString::fromLatin1(name) + QStringLiteral(".png"));
        for (QLabel *l : (x ? x : &w)->findChildren<QLabel *>())   // a label that wraps is as tall as its words need
            if (l->isVisible() && l->wordWrap() && !l->text().isEmpty() && l->height() + 1 < l->heightForWidth(l->width()))
                ++failures, qWarning("FAILED: a label cut short in %s, %d of %d px: %s", name, l->height(), l->heightForWidth(l->width()), qPrintable(l->text().left(70)));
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
    {  // each trigger card shows its name and what it is in full, both lines
        int cards = 0;
        for (QPushButton *b : mp->inspector()->findChildren<QPushButton *>())
            if (b->isVisible() && b->text().contains(QLatin1Char('\n'))) {
                ++cards;
                CHECK(b->height() >= b->sizeHint().height());
            }
        CHECK(cards >= 2);
    }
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
        // the bars slide along once for each picture of the screen, and stand still once the check has stopped
        auto *line = dp->keys()->findChild<KeyTimeline *>();
        CHECK(line);
        if (line) {
            const int want = Access::lessMotion() ? 500 : int(1000 / qBound(50.0, line->screen()->refreshRate(), 240.0));
            if (line->frameMs() != want) ++failures, qWarning("FAILED: the key lanes move every %d ms, not %d", line->frameMs(), want);
            dp->keys()->setRunning(false);
            QTest::qWait(30);
            CHECK(line->frameMs() == 0);
            dp->keys()->setRunning(true);
        }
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
            QElapsedTimer switching;  // at the screen's next picture, while the tap is still lit (70 ms); a busy PC takes longer than an idle one
            switching.start();
            do QTest::qWait(5);
            while (pc->view()->type() != Pads::Type::SwitchPro && switching.elapsed() < 60);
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

        // one click on "↑ Update to …": the dialog downloads and installs what its check finds, with no second click
        lib.setSetting(QStringLiteral("updateSource"), rel.path());
        bool asked1 = false, told1 = false;
        UpdateDialog one(&lib, {[&] { return asked1 = true; }, [&](bool on) { told1 = !on; }, [] {}, [] { return QStringList(); }}, &w);
        one.setAttribute(Qt::WA_DontShowOnScreen);
        one.installWhenFound();
        one.show();
        for (int i = 0; i < 300 && !told1; ++i) QTest::qWait(10);
        auto saysSha = [&] {
            bool s = false;
            for (auto *x : one.findChildren<QLabel *>()) s |= x->text().contains(QLatin1String("SHA-256"));
            return s;
        };
        CHECK(asked1 && told1 && saysSha());  // started by itself, and stopped at the checksum
        // the dialog already open, with what it found: the next click installs at once
        asked1 = told1 = false;
        one.installNow();
        CHECK(asked1);
        for (int i = 0; i < 300 && !told1; ++i) QTest::qWait(10);
        CHECK(told1 && saysSha());
        // a check by hand after that only looks
        asked1 = false;
        bool looked = false;
        QObject::connect(&one, &UpdateDialog::found, &one, [&] { looked = true; });
        for (auto *pb : one.findChildren<QPushButton *>())
            if (pb->text() == QLatin1String("Check now")) pb->click();
        for (int i = 0; i < 300 && !looked; ++i) QTest::qWait(10);
        QTest::qWait(50);
        CHECK(looked && !asked1);
        // a click while a check is under way installs what that check finds
        asked1 = told1 = false;
        one.check();
        one.installNow();
        for (int i = 0; i < 300 && !told1; ++i) QTest::qWait(10);
        CHECK(asked1 && told1);
        one.close();
        lib.setSetting(QStringLiteral("updateSource"), QString());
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
        CHECK(shown() == QLatin1String("Macros Ready-made Bindings Text Tools Activity Devices"));
        w.setSide(true);
        CHECK(w.automation());
        CHECK(shown() == QLatin1String("Flows Recipes Scripts Data Runs Text Activity Devices"));
        // the devices and their checks belong to both sides, and stay on the one they're opened from
        w.setPage(QStringLiteral("devices"));
        CHECK(w.automation() && tabs->tabText(tabs->currentIndex()) == QLatin1String("Devices") && tabs->tabToolTip(tabs->currentIndex()).endsWith(QLatin1String("(Ctrl+8)")));
        w.devices()->show(1);
        shot("63-devices-automation");
        w.devices()->keys()->setRunning(true);
        QTest::qWait(40);
        CHECK(w.devices()->keys()->running());
        w.setPage(QStringLiteral("flows"));
        CHECK(w.automation() && !w.devices()->keys()->running());
        w.setPage(QStringLiteral("devices"));
        w.setSide(false);
        CHECK(!w.automation() && tabs->tabText(tabs->currentIndex()) == QLatin1String("Devices") && tabs->tabToolTip(tabs->currentIndex()).endsWith(QLatin1String("(Ctrl+7)")));
        w.setSide(true);
        w.devices()->show(0);
        w.setPage(QStringLiteral("flows"));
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
        {  // hundreds of them can be found, set and added
            RecipePage *rp = w.recipePage();
            const int all = rp->shownCount();
            CHECK(all >= 600);
            rp->search()->setText(QStringLiteral("pdf word"));
            QTest::qWait(60);
            CHECK(rp->shownCount() > 0 && rp->shownCount() < 60);
            shot("33b-recipes-search");
            rp->search()->setText(QStringLiteral("no such thing at all"));
            QTest::qWait(40);
            CHECK(rp->shownCount() == 0);
            rp->search()->clear();
            const Recipe *r = nullptr;
            for (const Recipe *x : ready(QStringLiteral("auto")))
                if (x->name == QLatin1String("Only some rows")) r = x;
            CHECK(r);
            if (r) {
                rp->choose(r->id);
                shot("33c-recipe-settings");
            }
        }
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
        {  // the library: pictures, colours, and what the check says
            QSet<QString> names;
            int told = 0;
            for (const Recipe &r : library()) {
                CHECK(!Theme::glyph(r.icon).isEmpty());
                if (Theme::category(r.cat) == Theme::TEXT_DIM) qWarning("no colour: %s", qPrintable(r.cat));
                CHECK(Theme::category(r.cat) != Theme::TEXT_DIM);
                CHECK(!names.contains(r.side + r.name));
                names.insert(r.side + r.name);
                if (r.side != QLatin1String("auto")) continue;
                Macro m = readyMacro(r);
                m.id = newId();
                m.name = r.name;
                for (const Finding &f : FlowCheck::check(m, &lib)) {
                    if (f.level == Finding::Hint) continue;
                    // what is only there once it's yours: a file, a program, a password
                    if (f.text.contains(QLatin1String("password")) || f.text.contains(QLatin1String("isn't installed")) || f.text.contains(QLatin1String("isn't there")) || f.text.contains(QLatin1String("doesn't exist"))) continue;
                    if (++told < 40) qWarning("%s › %s: %s", qPrintable(r.cat), qPrintable(r.name), qPrintable(f.text));
                    ++failures;
                }
            }
            for (const Recipe &r : recipes()) CHECK(!names.contains(QStringLiteral("auto") + r.name));
            // some of each kind in the editor
            int k = 0;
            for (const Recipe &r : library()) {
                if (++k % 9) continue;
                Macro m = readyMacro(r);
                m.id = newId();
                m.name = lib.uniqueName(r.name);
                lib.macros.append(m);
                MacroPage *p = m.flow() ? w.flows() : w.macros();
                p->open(m.id);
                for (int i = 0; i < p->doc()->actions().size(); i += 2) p->list()->select({p->doc()->actions()[i].uid});
                p->open({});
                lib.macros.removeLast();
            }
        }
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
        {  // the gaming ones
            w.setPage(QStringLiteral("ready"));
            QTest::qWait(60);
            CHECK(w.readyPage()->shownCount() >= 500);
            shot("60-ready");
            const Recipe *r = nullptr;
            for (const Recipe *x : ready(QStringLiteral("game")))
                if (x->name == QLatin1String("Run in bursts")) r = x;
            CHECK(r);
            if (r) {
                w.readyPage()->choose(r->id);
                shot("61-ready-settings");
                const int n = int(lib.macros.size());
                CHECK(w.readyPage()->addRecipe(r->id, false, {{"hotkey", "F23"}, {"run", "Up"}}));
                CHECK(lib.macros.size() == n + 1 && lib.macros.last().side.isEmpty() && lib.macros.last().folder == QLatin1String("Movement") && lib.macros.last().triggers.first().on);
                CHECK(w.macros()->doc()->id() == lib.macros.last().id);
                // a key one writes with only where it's wanted
                CHECK(w.readyPage()->addRecipe(r->id, false, {{"hotkey", "C"}}));
                CHECK(!lib.macros.last().triggers.first().on);
                CHECK(w.readyPage()->addRecipe(r->id, false, {{"hotkey", "C"}, {"only", "exe:game.exe"}}));
                CHECK(lib.macros.last().triggers.first().on && lib.macros.last().constraints.size() == 1);
                // the same key again: it stays off
                CHECK(w.readyPage()->addRecipe(r->id, false, {{"hotkey", "F23"}}));
                CHECK(!lib.macros.last().triggers.first().on);
                shot("62-ready-added");
                w.macros()->open({});
                lib.macros.resize(n);
                lib.touch();
            }
            w.setPage(0);
        }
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

    // ---- Assistance: a third side
    {
        auto *tabs = w.findChild<QTabBar *>(QStringLiteral("pageTabs"));
        const auto shown = [&] {
            QStringList l;
            for (int i = 0; i < tabs->count(); ++i)
                if (tabs->isTabVisible(i)) l << tabs->tabText(i);
            return l.join(QLatin1Char(' '));
        };
        Assistant *as = e.assistant();
        CHECK(!as->on());
        w.setAssistSide();
        CHECK(w.assisting() && !w.automation());
        CHECK(shown() == QLatin1String("Overview Keyboard Mouse Controller Try it Profiles Activity Devices"));
        CHECK(tabs->tabText(tabs->currentIndex()) == QLatin1String("Overview"));
        CHECK(tabs->tabToolTip(tabs->currentIndex()).endsWith(QLatin1String("(Ctrl+1)")));
        // a profile for a game, from a preset
        AssistModel *am = w.assistModel();
        am->edit([](Assist::Settings &s) {
            Assist::Profile g;
            g.id = QStringLiteral("game");
            g.name = QStringLiteral("Platformer");
            g.apps = {QStringLiteral("game.exe")};
            g.f = Assist::withPreset({}, Assist::presets()[1]);
            s.profiles.append(g);
            s.on = true;
            s.told = true;
        });
        as->front(QStringLiteral("game.exe"), QStringLiteral("The game"));
        CHECK(as->active() && as->profileName() == QLatin1String("Platformer"));
        as->notes()->put({Clock::us(), Assist::Why::Socd, Keys::fromName(QStringLiteral("A")), Keys::fromName(QStringLiteral("D")), 0});
        as->notes()->put({Clock::us(), Assist::Why::Together, Keys::fromName(QStringLiteral("W")), Keys::fromName(QStringLiteral("D")), 4});
        w.assistOverview()->refresh();
        QTest::qWait(500);
        CHECK(w.assistOverview()->onButton()->isChecked() && w.assistOverview()->log()->count() == 2);
        CHECK(!w.assistOverview()->liveText().isEmpty() && w.assistOverview()->profiles()->topLevelItemCount() == 2);
        shot("70-assist-overview");
        // the pages edit the profile that's chosen
        am->select(1);
        w.setPage(QStringLiteral("akeys"));
        AssistFeatures *keys = w.assistPage(QStringLiteral("keys"));
        CHECK(keys->isOn(QStringLiteral("socd")) && keys->current() == QLatin1String("socd"));
        shot("71-assist-keyboard");
        // keys chosen on a drawn keyboard
        CHECK(keys->form()->field(QStringLiteral("pairs")) && keys->form()->field(QStringLiteral("pairs"))->findChild<KeysField *>());
        {
            FormContext fc{&lib, &e};
            KeyPickDialog pick(&fc, Assist::Choice::Mode::Pairs, QStringLiteral("A D"), QStringLiteral("Opposite keys"), &w);
            pick.setAttribute(Qt::WA_DontShowOnScreen);
            pick.show();
            pick.click(Keys::fromName(QStringLiteral("W")));
            pick.click(Keys::fromName(QStringLiteral("S")));
            CHECK(pick.text() == QLatin1String("A D; W S") && pick.groups()->count() == 2 && pick.keyboard()->marks().size() == 4);
            shot("71b-assist-keypick", &pick);
            KeyPickDialog combos(&fc, Assist::Choice::Mode::Combos, {}, QStringLiteral("Keys kept from the game"), &w);
            combos.click(Keys::fromName(QStringLiteral("LAlt")));
            combos.click(Keys::fromName(QStringLiteral("Tab")));
            CHECK(combos.text() == QLatin1String("Alt+Tab"));
        }
        // ticked in the list: on, with its settings
        QTreeWidgetItem *bounce = keys->tree()->findItems(QStringLiteral("Double presses"), Qt::MatchExactly | Qt::MatchRecursive).value(0);
        CHECK(bounce);
        if (bounce) bounce->setCheckState(0, Qt::Checked);
        CHECK(as->settings().profiles[1].f.value("bounce").toObject().value("on").toBool());
        CHECK(as->settings().profiles[1].f.value("bounce").toObject().value("ms").toDouble() == 50);
        keys->select(QStringLiteral("bounce"));
        CHECK(keys->current() == QLatin1String("bounce") && keys->form()->values().value("ms").toDouble() == 50);
        keys->setOn(QStringLiteral("bounce"), false);
        CHECK(!as->settings().profiles[1].f.value("bounce").toObject().value("on").toBool() && bounce && bounce->checkState(0) == Qt::Unchecked);
        w.setPage(QStringLiteral("amouse"));
        w.assistPage(QStringLiteral("mouse"))->select(QStringLiteral("aim"));
        shot("72-assist-mouse");
        w.assistPage(QStringLiteral("mouse"))->select(QStringLiteral("*sensitivity"));
        shot("72b-assist-sensitivity");
        w.assistPage(QStringLiteral("mouse"))->select(QStringLiteral("oneone"));
        shot("72c-assist-oldgames");
        w.setPage(QStringLiteral("apad"));
        shot("73-assist-controller");
        // the controller bound on its picture
        {
            AssistFeatures *pad = w.assistPage(QStringLiteral("pad"));
            pad->select(QStringLiteral("padmap"));
            PadBind *pb = pad->padBind();
            CHECK(pb && pb->isVisible());
            if (pb) {
                pb->choose(Pads::A, false);
                pb->bind(Pads::A, QStringLiteral("Space"));
                pb->bind(Pads::RB, QStringLiteral("LButton"));
                CHECK(pb->keyOf(Pads::A) == QLatin1String("Space") && pb->chosen() == Pads::A);
                CHECK(as->settings().profiles[1].f.value("padmap").toObject().value("buttons").toString().contains(QLatin1String("A=Space")));
                shot("73b-assist-padbind");
                CHECK(pb->view()->labelShown(Pads::A));
            }
        }
        w.setPage(QStringLiteral("atry"));
        CHECK(!as->active() && as->state().startsWith(QLatin1String("Resting")));   // it rests while it's tried out
        shot("74-assist-try");
        w.setPage(QStringLiteral("aprof"));
        CHECK(as->active());
        CHECK(w.assistProfiles()->list()->count() == 2 && w.assistProfiles()->list()->currentRow() == 1);
        shot("75-assist-profiles");
        // the devices are on this side too, and going back to Gaming leaves it
        w.setPage(QStringLiteral("devices"));
        CHECK(w.assisting());
        w.setSide(false);
        CHECK(!w.assisting() && shown() == QLatin1String("Macros Ready-made Bindings Text Tools Activity Devices"));
        w.setPage(QStringLiteral("aprof"));
        CHECK(w.assisting());
        as->setOn(false);
        CHECK(!as->active());
        am->select(0);
        w.setSide(false);
        w.setPage(0);
    }

    // ---- Tools: a list of them, and the one chosen
    {
        auto *tabs = w.findChild<QTabBar *>(QStringLiteral("pageTabs"));
        ToolsPage *tp = w.findChild<ToolsPage *>();
        CHECK(tp && tp->keys().size() == 20);
        if (tp && tabs) {
            Win::Info wi;
            wi.title = QStringLiteral("Untitled - Notepad");
            wi.exe = QStringLiteral("notepad.exe");
            wi.cls = QStringLiteral("Notepad");
            wi.rect = QRect(100, 100, 800, 600);
            Tool *ptr = tp->tool(QStringLiteral("pointer"));
            toolPointerSet(ptr, QPoint(640, 360), QColor(0x33, 0x66, 0x99), wi);   // held still from here: nothing of the real screen
            w.setPage(QStringLiteral("tools"));
            tp->select(QStringLiteral("pointer"));
            CHECK(tp->current() == QLatin1String("pointer"));
            CHECK(toolPointerText(ptr, QStringLiteral("pos")) == QLatin1String("640, 360"));
            CHECK(toolPointerText(ptr, QStringLiteral("wpos")).startsWith(QLatin1String("540, 260 in ")));
            CHECK(toolPointerText(ptr, QStringLiteral("hex")) == QLatin1String("#336699"));
            CHECK(toolPointerText(ptr, QStringLiteral("rgb")) == QLatin1String("51, 102, 153"));
            shot("6b-tools-pointer");
            // into the macro that's open, after what's selected
            open("Key combo");
            w.setPage(QStringLiteral("tools"));
            const int before = int(d->actions().size());
            QPushButton *here = nullptr;
            for (auto *b : ptr->findChildren<QPushButton *>())
                if (b->text() == QLatin1String("Move the pointer here")) here = b;
            CHECK(here);
            if (here) here->click();
            CHECK(int(d->actions().size()) == before + 1 && tabs->tabText(tabs->currentIndex()) == QLatin1String("Macros"));
            bool put = false;
            for (const Action &a : d->actions()) put |= a.type == QLatin1String("mouse.move") && a.p.value("x").toInt() == 640 && a.p.value("y").toInt() == 360;
            CHECK(put);
            d->undo()->undo();
            CHECK(int(d->actions().size()) == before);
            // the tests
            w.setPage(QStringLiteral("tools"));
            CHECK(toolRolloverVerdict({"W", "A", "S", "D"}, {"W", "A", "S"}, {"E"}) == QLatin1String("W A S D: blocked D; ghost E"));
            CHECK(toolRolloverVerdict({"W", "A"}, {"W", "A"}, {}) == QLatin1String("W A: all came"));
            tp->select(QStringLiteral("keys"));
            shot("6c-tools-keytester");
            // Esc held for two seconds stops it, though it keeps the keys (made-up events: no hooks here)
            {
                Tool *kt = tp->tool(QStringLiteral("keys"));
                auto *go = kt->findChild<QPushButton *>(QStringLiteral("keyStart"));
                const auto esc = [&](bool down) {
                    HookEvent ev{HookEvent::Seen};
                    ev.code = Keys::fromName(QStringLiteral("Esc"));
                    ev.down = down;
                    ev.index = 1;
                    ev.us = Clock::us();
                    emit e.watched(ev);
                };
                CHECK(toolKeyTesterRun(kt, true));
                esc(true);
                QTest::qWait(1200);
                CHECK(go && go->text() == QLatin1String("Stop"));
                QTest::qWait(1100);
                CHECK(go && go->text() == QLatin1String("Start"));
                esc(false);
                // and a short one doesn't
                CHECK(toolKeyTesterRun(kt, true));
                esc(true);
                QTest::qWait(300);
                esc(false);
                QTest::qWait(2000);
                CHECK(go && go->text() == QLatin1String("Stop") && kt->findChild<QTreeWidget *>(QStringLiteral("keyLog"))->topLevelItemCount() >= 2);
                toolKeyTesterRun(kt, false);
            }
            tp->select(QStringLiteral("rollover"));
            shot("6d-tools-rollover");
            // keys on screen: what's typed on its own isn't shown unless asked, as it may be a password
            Tool *ks = tp->tool(QStringLiteral("shown"));
            const auto k = [](const char *n) { return Keys::fromName(QLatin1String(n)); };
            CHECK(toolKeysShownText(ks, k("A"), 0).isEmpty() && toolKeysShownText(ks, k("A"), Keys::Shift).isEmpty());
            CHECK(toolKeysShownText(ks, k("C"), Keys::Ctrl | Keys::Shift) == QLatin1String("Ctrl + Shift + C"));
            CHECK(toolKeysShownText(ks, Keys::mouse(Keys::LButton), Keys::Ctrl) == QLatin1String("Ctrl + Left click"));
            CHECK(toolKeysShownText(ks, Keys::mouse(Keys::WheelUp), 0).isEmpty() && toolKeysShownText(ks, k("F5"), 0) == QLatin1String("F5"));
            // free hotkeys
            Tool *fk = tp->tool(QStringLiteral("freekeys"));
            CHECK(toolFreeKeys(fk, QStringLiteral("Ctrl+Alt+Esc")).contains(QLatin1String("emergency stop")));
            CHECK(toolFreeKeys(fk, QStringLiteral("Win+L")).contains(QLatin1String("locking the PC")));
            // an exact size: of the whole window, or of its inside
            CHECK(toolSizeTarget(quintptr(w.winId()), QSize(400, 300), false, QStringLiteral("at"), QPoint(10, 20)) == QRect(10, 20, 400, 300));
            const QRect in = toolSizeTarget(quintptr(w.winId()), QSize(400, 300), true, QStringLiteral("at"), QPoint(10, 20));
            CHECK(in.topLeft() == QPoint(10, 20) && in.width() >= 400 && in.height() >= 300);
            // the ruler's edges: as far as the colour under the middle goes
            QImage line(20, 1, QImage::Format_RGB32);
            line.fill(Qt::black);
            for (int x = 5; x < 15; ++x) line.setPixel(x, 0, qRgb(250, 250, 250));
            CHECK(toolRulerReach(line, true, 8, 10) == qMakePair(3, 6));
            // a spot watched: the share of it that changed
            QImage a(10, 10, QImage::Format_RGB32), b(10, 10, QImage::Format_RGB32);
            a.fill(Qt::white);
            b.fill(Qt::white);
            for (int y = 0; y < 5; ++y)
                for (int x = 0; x < 5; ++x) b.setPixel(x, y, qRgb(255, 0, 0));
            CHECK(qAbs(toolWatchChanged(a, b, 10) - 0.25) < 1e-9 && toolWatchChanged(a, a, 10) == 0.0);
            tp->select(QStringLiteral("timer"));
            shot("6e-tools-timer");
            tp->select(QStringLiteral("framelimit"));  // the tests leave the driver as it is (EG_SILENT)
            shot("6f-tools-framelimit");
            tp->select(QStringLiteral("clicker"));
            w.setPage(0);
        }
    }

    // ---- customising: at once
    {
        auto *tabs = w.findChild<QTabBar *>(QStringLiteral("pageTabs"));
        CHECK(tabs && tabs->count() == 18);
        const auto shown = [&] {
            QStringList l;
            for (int i = 0; i < tabs->count(); ++i)
                if (tabs->isTabVisible(i)) l << tabs->tabText(i);
            return l.join(QLatin1Char(' '));
        };
        w.setPage(0);
        CHECK(shown() == QLatin1String("Macros Ready-made Bindings Text Tools Activity Devices"));
        lib.setSetting(QStringLiteral("custPages"), QStringList{QStringLiteral("devices"), QStringLiteral("macros"), QStringLiteral("text")});
        CHECK(shown() == QLatin1String("Devices Macros Ready-made Text"));  // chosen before there was that page
        lib.setSetting(QStringLiteral("custReady"), true);
        CHECK(shown() == QLatin1String("Devices Macros Text"));
        w.setPage(4);  // hidden, but asked for
        CHECK(shown() == QLatin1String("Devices Macros Text Activity"));
        w.setPage(2);
        CHECK(shown() == QLatin1String("Devices Macros Text") && tabs->tabText(tabs->currentIndex()) == QLatin1String("Text"));
        lib.setSetting(QStringLiteral("custPages"), QStringList{QStringLiteral("text")});
        CHECK(shown() == QLatin1String("Macros Text"));
        lib.setSetting(QStringLiteral("custPages"), QStringList());
        CHECK(shown() == QLatin1String("Macros Ready-made Bindings Text Tools Activity Devices"));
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
        // notifications of its own, in its type, where Windows' would be in Segoe UI
        {
            const QRect avail = QGuiApplication::primaryScreen()->availableGeometry();
            auto make = [](const QString &title, const QString &text) {
                auto *n = new Notice(title, text);
                n->setAttribute(Qt::WA_DontShowOnScreen);
                n->appear();
                return QPointer<Notice>(n);
            };
            auto gap = [](const QWidget *upper, const QWidget *lower) { return lower->geometry().top() - upper->geometry().bottom() - 1; };
            auto atBottom = [&](const QWidget *n) { return avail.bottom() - n->geometry().bottom() == 15 && avail.right() - n->geometry().right() == 15; };
            QPointer<Notice> first = make(QStringLiteral("Backup finished"), QStringLiteral("142 files were copied to the folder Backup in 3 min 12 s, and 3 were left out because they were open."));
            QTest::qWait(400);
            shot("76-notice", first);
            checkFonts(first, "a notice");
            CHECK(first->windowFlags().testFlags(Qt::Tool | Qt::WindowDoesNotAcceptFocus | Qt::WindowStaysOnTopHint) && first->testAttribute(Qt::WA_ShowWithoutActivating));
            CHECK(atBottom(first) && avail.contains(first->geometry()));
            // newer ones come in below
            QPointer<Notice> second = make(QStringLiteral("Keyrondo is still running"), QStringLiteral("Its icon is in the notification area. Quit with File > Quit."));
            QTest::qWait(50);
            CHECK(atBottom(second) && gap(first, second) == 8);
            // four at most: the oldest goes
            QList<QPointer<Notice>> more;
            for (int k = 1; k <= 3; ++k) more << make(QStringLiteral("Notice %1").arg(k), {});
            QTest::qWait(50);
            CHECK(!first && second && atBottom(more[2]) && gap(more[1], more[2]) == 8 && gap(second, more[0]) == 8);
            // when one goes, the others move down
            more[2]->close();
            QTest::qWait(50);
            CHECK(!more[2] && atBottom(more[1]) && gap(more[0], more[1]) == 8);
            // a click on it does what it says, and it goes; its close button only closes it
            int clicks = 0;
            for (Notice *n : {more[0].data(), more[1].data()}) QObject::connect(n, &Notice::clicked, n, [&] { ++clicks; });
            QTest::mouseClick(more[1], Qt::LeftButton, {}, QPoint(40, 20));
            QTest::qWait(50);
            CHECK(clicks == 1 && !more[1] && atBottom(more[0]));
            if (QToolButton *x = more[0] ? more[0]->findChild<QToolButton *>() : nullptr) x->click();
            QTest::qWait(50);
            CHECK(clicks == 1 && !more[0] && atBottom(second));
            if (second) second->close();
            QTest::qWait(50);
            CHECK(!second);
        }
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
            checkFonts(top, where);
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
                if (x->focusPolicy() == Qt::NoFocus && !x->objectName().startsWith(QLatin1String("caption"))) {  // the window's buttons: by Alt+Space, as in every window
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
        CHECK(credits->toPlainText().contains(QLatin1String("Reserved Font Name \"EG Tessel\"")) && credits->toPlainText().contains(QLatin1String("SIL OPEN FONT LICENSE"))
              && credits->toPlainText().contains(QLatin1String("OTHER DEALINGS IN THE FONT SOFTWARE.")));
        shot("34-credits", &cr);
        if (credits->find(QStringLiteral("Typeface"))) {  // EG Tessel and the start of its licence
            QTextCursor c = credits->textCursor();
            c.clearSelection();
            credits->setTextCursor(c);
            credits->verticalScrollBar()->setValue(credits->verticalScrollBar()->value() + credits->cursorRect().top() - 8);
            shot("34-credits-typeface", &cr);
        }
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
                    hover(x, QPoint(100, 120));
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

    // ---- motion: with it on, every transition ends by itself, and what opens and closes comes back at its exact size
    {
        Motion::force(1);
        auto settled = [&] {
            for (int i = 0; i < 500 && Motion::running(); ++i) QTest::qWait(10);  // the start takes two seconds
            QTest::qWait(20);
            return Motion::running() == 0 && w.findChildren<Motion::Stage *>().isEmpty();
        };
        w.setPage(3);
        CHECK(settled());
        if (auto *tp = w.findChild<ToolsPage *>()) {
            tp->select(QStringLiteral("rollover"));
            CHECK(Motion::running() > 0);  // the tool comes up
            CHECK(settled() && tp->current() == QLatin1String("rollover"));
            tp->select(QStringLiteral("clicker"));
            QTest::qWait(60);
            CHECK(Motion::running() > 0);
            QTest::keyClick(&w, Qt::Key_Shift);  // a key ends it at once
            CHECK(Motion::running() == 0);
        } else CHECK(false);
        w.setPage(0);
        CHECK(settled());
        // opening a macro from the list shows nothing else: no window, no message, not even for a moment
        if (auto *tree = mp->findChild<QTreeWidget *>(QStringLiteral("browserTree"))) {
            for (QWidget *x : QApplication::topLevelWidgets())  // what the pictures before left open
                if (x != &w && x->isVisible()) x->hide();
            QTest::qWait(300);
            struct Flash : QObject {  // every window that shows, however briefly
                QWidget *main = nullptr;
                QStringList seen;
                bool eventFilter(QObject *o, QEvent *e) override {
                    if (e->type() != QEvent::Show) return false;
                    if (auto *x = qobject_cast<QWidget *>(o); x && x->isWindow() && x != main) {
                        QStringList kids;
                        for (QObject *k : x->children()) kids << QString::fromLatin1(k->metaObject()->className());
                        seen << QStringLiteral("%1 '%2' '%3' %4x%5 [%6]").arg(QString::fromLatin1(x->metaObject()->className()), x->objectName(), x->windowTitle()).arg(x->width()).arg(x->height()).arg(kids.mid(0, 6).join(QLatin1Char(',')));
                    } else if (auto *win = qobject_cast<QWindow *>(o); win && win != main->windowHandle() && !qobject_cast<QWidget *>(o)) {
                        seen << QStringLiteral("QWindow %1 '%2' %3x%4").arg(QString::fromLatin1(win->metaObject()->className()), win->title()).arg(win->width()).arg(win->height());
                    }
                    return false;
                }
            } flash;
            flash.main = &w;
            qApp->installEventFilter(&flash);
            for (const char *name : {"Rapid fire", "Key combo", "Take a break"}) {
                const auto found = tree->findItems(QString::fromLatin1(name), Qt::MatchExactly | Qt::MatchRecursive);
                CHECK(!found.isEmpty());
                if (found.isEmpty()) continue;
                tree->scrollToItem(found.first());
                QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, tree->visualItemRect(found.first()).center());
                CHECK(settled());
                QTest::qWait(300);
                for (const QString &n : nativeWindows(HWND(w.winId()))) ++failures, qWarning("FAILED: opening %s showed a Windows window: %s", name, qPrintable(n));
                for (QWidget *x : QApplication::topLevelWidgets())
                    if (x != &w && x->isVisible()) ++failures, qWarning("FAILED: opening %s showed a window: %s '%s' %dx%d at %d,%d, parent %s", name, x->metaObject()->className(), qPrintable(x->objectName()), x->width(), x->height(), x->x(), x->y(), x->parentWidget() ? x->parentWidget()->metaObject()->className() : "none");
                CHECK(!w.toast()->isVisible());
                CHECK(d->macro() && d->macro()->name == QString::fromLatin1(name));
            }
            qApp->removeEventFilter(&flash);
            for (const QString &s : std::as_const(flash.seen)) ++failures, qWarning("FAILED: opening a macro showed for a moment: %s", qPrintable(s));
            // resting on a row: nothing on the open macro ("Take a break") or on a short name without a note; the note
            // of another one
            const auto rest = [&](const char *name) {
                const auto found = tree->findItems(QString::fromLatin1(name), Qt::MatchExactly | Qt::MatchRecursive);
                CHECK(!found.isEmpty());
                if (found.isEmpty()) return QString();
                const QPoint at = tree->visualItemRect(found.first()).center();
                hover(tree->viewport(), at);
                QHelpEvent help(QEvent::ToolTip, at, tree->viewport()->mapToGlobal(at));
                QApplication::sendEvent(tree->viewport(), &help);
                QTest::qWait(400);
                QString shown;
                for (QWidget *x : QApplication::topLevelWidgets())
                    if (x != &w && x->isVisible()) shown = x->inherits("QLabel") ? static_cast<QLabel *>(x)->text() : QString::fromLatin1(x->metaObject()->className());
                QToolTip::hideText();
                QTest::qWait(300);
                return shown;
            };
            if (const QString s = rest("Take a break"); !s.isEmpty()) ++failures, qWarning("FAILED: resting on the open macro showed '%s'", qPrintable(s));
            if (const QString s = rest("Keep the window on top"); !s.isEmpty()) ++failures, qWarning("FAILED: resting on a short name showed '%s'", qPrintable(s));
            CHECK(rest("Key combo").startsWith(QStringLiteral("Overlapping keys")));

            // ▶ on each macro plays it with no trigger, ■ stops it. Nothing is pressed (Quiet), and the window that was in
            // front before isn't brought back: it's the one of whoever runs this
            const QVariant back = lib.setting(QStringLiteral("testBack")), wait = lib.setting(QStringLiteral("testDelay"));
            lib.setSetting(QStringLiteral("testBack"), false);
            lib.setSetting(QStringLiteral("testDelay"), 0.0);
            const QString before = d->id();
            Macro pm;
            pm.id = newId();
            pm.name = QStringLiteral("Wait a moment");
            pm.actions = {makeAction(QStringLiteral("delay"), {{"ms", 4000}})};
            lib.macros.append(pm);
            lib.touch();
            QTest::qWait(300);  // the list is built again a moment after a change: rows are new items then
            CHECK(tree->columnCount() == 3 && tree->header()->sectionSize(2) == 24);
            auto row = [&](const QString &name) -> QTreeWidgetItem * {
                const auto f = tree->findItems(name, Qt::MatchExactly | Qt::MatchRecursive);
                return f.isEmpty() ? nullptr : f.first();
            };
            auto playSpot = [&](QTreeWidgetItem *i) {
                const QRect r = tree->visualItemRect(i);
                return QPoint(tree->header()->sectionViewportPosition(2) + tree->header()->sectionSize(2) / 2, r.center().y());
            };
            auto runs = [&](const QString &id) {
                for (const RunInfo &r : e.runs())
                    if (r.macroId == id) return true;
                return false;
            };
            QTreeWidgetItem *ri = row(pm.name);
            CHECK(ri && ri->data(2, Qt::AccessibleTextRole).toString() == QLatin1String("Play"));
            if (ri) {
                tree->scrollToItem(ri);
                const QPoint at = playSpot(ri);
                hover(tree->viewport(), at);
                QTest::qWait(50);
                shot("78-list-play");
                // the chips keep their place: column 2 is there whether the ▶ shows or not
                CHECK(tree->header()->sectionViewportPosition(2) + 24 == tree->viewport()->width());
                ri = row(pm.name);
                CHECK(ri && tree->columnAt(playSpot(ri).x()) == 2);
                if (ri) QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, playSpot(ri));
                for (int i = 0; i < 100 && !runs(pm.id); ++i) QTest::qWait(10);
                CHECK(runs(pm.id) && d->id() == pm.id);  // opened and playing, with no trigger
                QTest::qWait(400);                       // the list shows it running
                ri = row(pm.name);
                CHECK(ri && ri->data(2, Qt::AccessibleTextRole).toString() == QLatin1String("Stop"));
                if (ri) {
                    hover(tree->viewport(), playSpot(ri));
                    QTest::qWait(50);
                    shot("78-list-stop");
                    // ■ of a macro that isn't the open one stops it, and opens nothing
                    for (const char *other : {"Take a break"})
                        if (QTreeWidgetItem *o = row(QString::fromLatin1(other))) {
                            tree->scrollToItem(o);
                            QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, tree->visualItemRect(o).center());
                            CHECK(settled() && d->macro() && d->macro()->name == QLatin1String(other));
                        }
                    CHECK(runs(pm.id));
                    QTest::qWait(300);
                    ri = row(pm.name);
                    if (ri) tree->scrollToItem(ri);
                    if (ri) QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, playSpot(ri));
                    for (int i = 0; i < 200 && runs(pm.id); ++i) QTest::qWait(10);
                    CHECK(!runs(pm.id) && d->macro() && d->macro()->name == QLatin1String("Take a break"));
                    QTest::qWait(400);
                    ri = row(pm.name);
                    CHECK(ri && ri->data(2, Qt::AccessibleTextRole).toString() == QLatin1String("Play"));
                }
                // a double click on ▶ is one click (Windows sends press, release, double click, release), and it doesn't
                // go on to the name as a double click on the row does
                ri = row(pm.name);
                if (ri) {
                    tree->scrollToItem(ri);
                    QSignalSpy twice(tree, &QTreeWidget::itemDoubleClicked);
                    const QPoint at = playSpot(ri);
                    QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, at);
                    QTest::mouseDClick(tree->viewport(), Qt::LeftButton, {}, at);
                    QTest::mouseRelease(tree->viewport(), Qt::LeftButton, {}, at);
                    for (int i = 0; i < 100 && !runs(pm.id); ++i) QTest::qWait(10);
                    QTest::qWait(300);
                    CHECK(runs(pm.id) && twice.isEmpty());
                }
            }
            e.stopAll();
            for (int i = 0; i < 200 && !e.runs().isEmpty(); ++i) QTest::qWait(10);
            lib.macros.removeIf([&](const Macro &x) { return x.id == pm.id; });
            lib.touch();
            mp->refreshTree();
            mp->open(before);
            lib.setSetting(QStringLiteral("testBack"), back);
            lib.setSetting(QStringLiteral("testDelay"), wait);
        } else CHECK(false);
        // where a macro sends: the chip in its header, in the accent while it's a window or program in the background
        {
            open("Key combo");
            QPushButton *into = nullptr;
            for (auto *b : mp->findChildren<QPushButton *>(QStringLiteral("chip")))
                if (b->text().startsWith(QLatin1String("To "))) into = b;
            CHECK(into && into->text() == QLatin1String("To the window in front") && into->isVisible());
            Macro *m = d->macro();
            if (into && m) {
                m->play.into = QStringLiteral("exe:notepad.exe");
                lib.touch();
                QTest::qWait(300);
                CHECK(into->text() == QLatin1String("To notepad.exe"));
                shot("79-send-to");
                m->play.into.clear();
                lib.touch();
                QTest::qWait(300);
                CHECK(into->text() == QLatin1String("To the window in front"));
            }
        }
        // choosing a ready-made macro: its details change in place, nothing else shows
        w.setPage(QStringLiteral("ready"));
        CHECK(settled());
        {
            const auto cards = w.readyPage()->findChildren<QPushButton *>();
            int clicked = 0;
            for (QPushButton *b : cards) {
                if (!b->isCheckable() || !b->isVisible() || b->isChecked() || clicked >= 3) continue;
                QTest::mouseClick(b, Qt::LeftButton, {}, QPoint(b->width() / 2, 20));
                CHECK(settled());
                QTest::qWait(300);
                ++clicked;
                CHECK(b->isChecked());
                for (const QString &n : nativeWindows(HWND(w.winId()))) ++failures, qWarning("FAILED: a ready-made card showed a Windows window: %s", qPrintable(n));
                for (QWidget *x : QApplication::topLevelWidgets())
                    if (x != &w && x->isVisible()) ++failures, qWarning("FAILED: a ready-made card showed a window: %s '%s'", x->metaObject()->className(), qPrintable(x->objectName()));
            }
            CHECK(clicked == 3);
        }
        w.setPage(0);
        CHECK(settled());
        // the start: Keyrondo's icon comes together and its name appears, then the window opens; everything is where it was
        {
            const QRect central = w.centralWidget()->geometry(), list = mp->list()->geometry();
            QElapsedTimer clock;
            clock.start();
            w.intro();
            qInfo("the start took %lld ms to prepare", clock.elapsed());
            CHECK(Motion::running() > 0);
            auto *stage = w.findChild<Motion::Stage *>();
            CHECK(stage);
            // pictures along the way, and how long a picture takes to paint (at 60 a second there are 16 ms)
            const QColor ground = Theme::high() ? Theme::BG : QColor(0, 0, 0);
            const double u = qMin(w.width() / 1500.0, w.height() / 900.0);
            double spent = 0, slowest = 0;
            int frames = 0, shot = 0;
            const int moments[] = {90, 180, 260, 410, 700, 880, 1300, 1470, 1700, 1880};
            while (Motion::running() && stage && clock.elapsed() < 4000) {
                QElapsedTimer one;
                one.start();
                const QImage now = stage->grab().toImage();
                const double took = one.nsecsElapsed() / 1e6;
                spent += took, slowest = qMax(slowest, took), ++frames;
                if (shot < int(std::size(moments)) && clock.elapsed() >= moments[shot]) {
                    now.save(dir + QStringLiteral("/0-welcome-%1.png").arg(moments[shot], 4, 10, QLatin1Char('0')));
                    if (moments[shot] == 410) {  // the icon is there, above the middle; around it is the dark of the start
                        const double k = now.devicePixelRatio(), half = 150 * u;
                        const QRectF icon((w.width() / 2 - half) * k, (w.height() / 2 - 96 * u - half) * k, 2 * half * k, 2 * half * k);
                        int differ = 0, all = 0;
                        for (int y = int(icon.top()); y < int(icon.bottom()); y += 2)
                            for (int x = int(icon.left()); x < int(icon.right()); x += 2) {
                                const QColor c = now.pixelColor(x, y);
                                ++all;
                                differ += qAbs(c.red() - ground.red()) + qAbs(c.green() - ground.green()) + qAbs(c.blue() - ground.blue()) > 60;
                            }
                        if (differ * 5 < all) ++failures, qWarning("FAILED: no icon at the start: %d of %d points differ from the ground", differ, all);
                        const QColor corner = now.pixelColor(4, 4);
                        if (qAbs(corner.red() - ground.red()) + qAbs(corner.green() - ground.green()) + qAbs(corner.blue() - ground.blue()) > 24)
                            ++failures, qWarning("FAILED: the start's ground is %s", qPrintable(corner.name()));
                    }
                    ++shot;
                }
                QTest::qWait(8);
            }
            if (frames) qInfo("the start: %d pictures, %.1f ms each on average, the slowest %.1f ms", frames, spent / frames, slowest);
            if (frames && spent / frames > 16) ++failures, qWarning("FAILED: the start's pictures take %.1f ms each", spent / frames);
            CHECK(shot >= 6);
            CHECK(settled());
            CHECK(w.centralWidget()->geometry() == central && mp->list()->geometry() == list);
            w.intro();
            QTest::qWait(60);
            QTest::mouseClick(mp->list()->viewport(), Qt::LeftButton, {}, QPoint(5, 5));  // a click ends it at once
            CHECK(Motion::running() == 0);
            // as main() does it: a fresh start plays it when the window first shows, and only then
            w.hide();
            w.setIntro(true);
            w.show();
            w.setIntro(false);
            CHECK(Motion::running() > 0);
            CHECK(settled());
            CHECK(w.centralWidget()->geometry() == central && mp->list()->geometry() == list);
            w.hide();
            w.show();  // brought back from the notification area: it was running all along
            CHECK(Motion::running() == 0);
        }
        // Settings can always be seen: a button at the end of the top row, beside the tabs and not over them, on each side
        {
            auto *gear = w.findChild<QToolButton *>(QStringLiteral("settingsButton"));
            auto *tabs = w.findChild<QTabBar *>(QStringLiteral("pageTabs"));
            CHECK(gear && tabs);
            if (gear && tabs) {
                for (int page : {0, 6, 12}) {
                    w.setPage(page);
                    CHECK(settled());
                    const QRect g(gear->mapTo(&w, QPoint()), gear->size()), t(tabs->mapTo(&w, QPoint()), tabs->size());
                    if (!gear->isVisible() || g.left() < t.right() || g.right() > w.width())
                        ++failures, qWarning("FAILED: the Settings button on page %d is at %d..%d, the tabs end at %d", page, g.left(), g.right(), t.right());
                }
                w.setPage(0);
                CHECK(gear->text().trimmed() == QLatin1String("Settings") && gear->accessibleName() == QLatin1String("Settings"));
            }
        }
        // The top row is the title bar: Keyrondo's title before ☰, Settings then Find anything, and the window's buttons at the
        // right end, side by side; Windows' caption is gone, its frame stays
        {
            auto at = [&](const QWidget *x) { return QRect(x->mapTo(&w, QPoint()), x->size()); };
            auto *title = w.findChild<QLabel *>(QStringLiteral("windowTitle"));
            auto *menu = w.findChild<QToolButton *>(QStringLiteral("menuButton"));
            auto *gear = w.findChild<QToolButton *>(QStringLiteral("settingsButton"));
            auto *find = w.findChild<QToolButton *>(QStringLiteral("findButton"));
            auto *tabs = w.findChild<QTabBar *>(QStringLiteral("pageTabs"));
            auto *row = w.findChild<QWidget *>(QStringLiteral("topRow"));
            auto *pad = w.findChild<QWidget *>(QStringLiteral("topPad"));
            QList<QAbstractButton *> caps;
            for (QAbstractButton *b : w.findChildren<QAbstractButton *>())
                if (b->objectName().startsWith(QLatin1String("caption"))) caps << b;
            std::sort(caps.begin(), caps.end(), [&](QAbstractButton *a, QAbstractButton *b) { return at(a).x() < at(b).x(); });
            CHECK(title && menu && gear && find && tabs && row && pad && caps.size() == 3);
            if (title && menu && gear && find && tabs && row && pad && caps.size() == 3) {
                w.setPage(0);
                CHECK(settled());
                CHECK(title->text() == w.windowTitle() && title->isVisible() && at(title).right() < at(menu).left());
                CHECK(at(gear).right() < at(find).left() && at(find).right() < at(caps[0]).left());
                CHECK(caps[0]->accessibleName() == QLatin1String("Minimize") && caps[1]->accessibleName() == QLatin1String("Maximize") && caps[2]->accessibleName() == QLatin1String("Close"));
                bool side = at(caps[2]).right() == w.width() - 1 && at(caps[0]).top() == at(row).top();
                for (int i = 0; i < 3; ++i) side = side && caps[i]->width() == 46 && (i == 0 || at(caps[i - 1]).right() + 1 == at(caps[i]).left());
                CHECK(side);
                const HWND h = HWND(w.winId());
                const LONG style = GetWindowLongW(h, GWL_STYLE);
                CHECK((style & WS_SYSMENU) && (style & WS_MAXIMIZEBOX) && (style & WS_THICKFRAME));  // Alt+Space, snapping, sizing
                // what Windows hears from each part
                auto hit = [&](const QPoint &local) {
                    POINT pt{LONG(std::lround(local.x() * w.devicePixelRatioF())), LONG(std::lround(local.y() * w.devicePixelRatioF()))};
                    ClientToScreen(h, &pt);
                    return int(SendMessageW(h, WM_NCHITTEST, 0, MAKELPARAM(pt.x, pt.y)));
                };
                int tabsEnd = at(tabs).left();  // the last tab that is there: the others belong to the other sides
                for (int t = 0; t < tabs->count(); ++t)
                    if (tabs->isTabVisible(t)) tabsEnd = qMax(tabsEnd, at(tabs).left() + tabs->tabRect(t).right());
                const struct { const char *what; QPoint p; int want; } parts[] = {
                    {"the title", at(title).center(), HTCAPTION},
                    {"beside the tabs", QPoint((tabsEnd + at(gear).left()) / 2, Theme::H_TOP - 12), HTCAPTION},
                    {"left of the title", QPoint(6, 20), HTCAPTION},
                    {"a tab", at(tabs).topLeft() + tabs->tabRect(0).center(), HTCLIENT},
                    {"the menu", at(menu).center(), HTCLIENT},
                    {"Settings", at(gear).center(), HTCLIENT},
                    {"minimise", at(caps[0]).center(), HTCLIENT},
                    {"maximise", at(caps[1]).center(), HTMAXBUTTON},
                    {"close", at(caps[2]).center(), HTCLIENT},
                    {"the top edge", QPoint(w.width() / 2, 2), HTTOP},
                    {"the top left corner", QPoint(3, 2), HTTOPLEFT},
                    {"a page", QPoint(w.width() / 2, 300), HTCLIENT},
                };
                for (const auto &x : parts)
                    if (const int got = hit(x.p); got != x.want) ++failures, qWarning("FAILED: Windows hears %d from %s at %d,%d, not %d", got, x.what, x.p.x(), x.p.y(), x.want);
                // close turns red under the pointer, with a white cross
                QEnterEvent in(QPointF(20, 20), QPointF(20, 20), QPointF(caps[2]->mapToGlobal(QPoint(20, 20))));
                QCoreApplication::sendEvent(caps[2], &in);
                QTest::qWait(30);
                shot("77-title-bar", row);
                const QImage red = caps[2]->grab().toImage();
                const QColor c = red.pixelColor(3, 3);
                CHECK(std::abs(c.red() - 0xc4) < 6 && std::abs(c.green() - 0x2b) < 6 && std::abs(c.blue() - 0x1c) < 6);
                QEvent out(QEvent::Leave);
                QCoreApplication::sendEvent(caps[2], &out);
                // maximised and back: the row stays inside the screen, and everything returns to its exact size
                const QRect was = w.geometry(), central = w.centralWidget()->geometry(), tabsWere = at(tabs);
                w.showMaximized();
                QTest::qWait(150);
                CHECK(w.isMaximized() && caps[1]->accessibleName() == QLatin1String("Restore"));
                qInfo("maximised: %d px over the screen's top edge are kept free", pad->height());
                CHECK(pad->height() > 0 && pad->height() < 20 && hit(QPoint(w.width() / 2, 2)) != HTTOP);
                w.showNormal();
                QTest::qWait(150);
                CHECK(!w.isMaximized() && caps[1]->accessibleName() == QLatin1String("Maximize") && pad->height() == 0);
                CHECK(w.geometry() == was && w.centralWidget()->geometry() == central && at(tabs) == tabsWere);
            }
        }
        // Start with Windows, in the ☰ menu beside Settings, says what Windows has (only read here: the test changes nothing)
        {
            QAction *ww = nullptr;
            for (QAction *a : w.findChildren<QAction *>())
                if (a->text() == QLatin1String("Start with Windows")) ww = a;
            CHECK(ww && ww->isCheckable());
            if (ww) {
                for (QMenu *m : w.findChildren<QMenu *>())
                    if (m->actions().contains(ww)) emit m->aboutToShow();
                CHECK(ww->isChecked() == Win::startWithWindows());
            }
        }
        // the focus frame: after Tab only, gone with the first click anywhere; a click on a page's tab doesn't bring it.
        // A click where nothing takes the focus takes it from a field.
        // With real clicks and keys only: off the screen Windows never puts the window in front, and the focus then
        // sometimes stays where it was.
        w.activateWindow();
        QTest::qWait(300);
        if (!qEnvironmentVariableIsSet("EG_SHOW") || !w.isActiveWindow()) {
            qInfo("focus frame: not checked here (EG_SHOW=1 on a desktop of its own does it)");
        } else {
            const auto ring = [&] {  // with the setting for a thick frame it's always there: then clicks don't take it away
                const auto *r = w.findChild<QWidget *>(QStringLiteral("focusRing"));
                return (r && r->isVisible()) != look.ring;
            };
            const auto tabbed = [&] {
                const auto *r = w.findChild<QWidget *>(QStringLiteral("focusRing"));
                if (!(r && r->isVisible())) {
                    const QWidget *f = QApplication::focusWidget();
                    qInfo("no frame: active %d, focus %s '%s' %s visible %d, frame %s", w.isActiveWindow(), f ? f->metaObject()->className() : "none", f ? qPrintable(f->objectName()) : "",
                          f ? qPrintable(QStringLiteral("%1,%2 %3x%4").arg(f->mapTo(&w, QPoint()).x()).arg(f->mapTo(&w, QPoint()).y()).arg(f->width()).arg(f->height())) : "", f && f->isVisible(),
                          r ? qPrintable(QStringLiteral("%1,%2 %3x%4 visible %5").arg(r->x()).arg(r->y()).arg(r->width()).arg(r->height()).arg(r->isVisible())) : "none");
                }
                return r && r->isVisible();
            };
            auto *tabs = w.findChild<QTabBar *>(QStringLiteral("pageTabs"));
            QLabel *heading = nullptr;  // "Macros", over the list: nothing to click on
            for (QLabel *l : mp->findChildren<QLabel *>())
                if (l->text() == QLatin1String("Macros") && l->isVisible()) heading = l;
            auto *search = mp->findChild<QLineEdit *>();
            for (QLineEdit *e : mp->findChildren<QLineEdit *>())
                if (e->placeholderText().startsWith(QLatin1String("Search"))) search = e;
            CHECK(tabs && heading && search);
            if (tabs && heading && search) {
                QTest::mouseClick(mp->list()->viewport(), Qt::LeftButton, {}, QPoint(5, 5));
                QTest::qWait(100);
                CHECK(QApplication::focusWidget() == mp->list() && !ring());  // a click shows no frame
                QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
                QTest::qWait(150);
                CHECK(tabbed());  // Tab does
                QTest::mouseClick(heading, Qt::LeftButton);
                QTest::qWait(150);
                CHECK(!ring());  // a click on what takes no focus takes the frame away all the same
                QTest::keyClick(QApplication::focusWidget() ? QApplication::focusWidget() : static_cast<QWidget *>(&w), Qt::Key_Tab);
                QTest::qWait(150);
                CHECK(tabbed());
                const int other = tabs->currentIndex() == 0 ? 1 : 0;
                QTest::mouseClick(tabs, Qt::LeftButton, {}, tabs->tabRect(other).center());
                CHECK(settled());
                QTest::qWait(150);
                CHECK(tabs->currentIndex() == other && !ring());
                QTest::mouseClick(tabs, Qt::LeftButton, {}, tabs->tabRect(0).center());  // back, by clicks only: no frame either
                CHECK(settled());
                QTest::qWait(150);
                CHECK(tabs->currentIndex() == 0 && !ring());
                if (!w.isActiveWindow()) {  // the focus goes to fields of the window in front only
                    w.activateWindow();
                    QTest::qWait(300);
                }
                if (w.isActiveWindow()) {
                    QTest::mouseClick(search, Qt::LeftButton);
                    QTest::qWait(100);
                    if (QApplication::focusWidget() != search)
                        qInfo("search: active %s, focus %s, visible %d enabled %d", QApplication::activeWindow() ? QApplication::activeWindow()->metaObject()->className() : "none",
                              QApplication::focusWidget() ? QApplication::focusWidget()->metaObject()->className() : "none", search->isVisible(), search->isEnabled());
                    CHECK(QApplication::focusWidget() == search);
                    QTest::mouseClick(heading, Qt::LeftButton);
                    QTest::qWait(100);
                    CHECK(QApplication::focusWidget() != search);  // the search field lets go: its edge goes out
                }
            }
        }
        // the timeline goes down and comes up again, to where it was
        auto *panel = mp->findChild<TimelinePanel *>();
        CHECK(panel && mp->timelineVisible());
        const QRect was = panel ? panel->geometry() : QRect(), list = mp->list()->geometry();
        mp->setTimelineVisible(false);
        CHECK(Motion::running() > 0);
        CHECK(settled() && !mp->timelineVisible());
        mp->setTimelineVisible(true);
        CHECK(settled() && mp->timelineVisible());
        CHECK(panel && panel->geometry() == was && mp->list()->geometry() == list);
        // the menu bar, and back
        QAction *bar = nullptr;
        for (QAction *a : w.findChildren<QAction *>())
            if (a->text() == QLatin1String("Menu bar") && a->isCheckable()) bar = a;
        CHECK(bar && !bar->isChecked());
        if (bar) {
            const QRect central = w.centralWidget()->geometry();
            bar->trigger();
            QTest::qWait(60);
            CHECK(w.bar() && w.bar()->isVisible() && w.bar()->mapTo(&w, QPoint()).y() >= Theme::H_TOP);  // under the top row, which is the title bar
            bar->trigger();
            QTest::qWait(60);
            CHECK(!w.bar()->isVisible() && w.centralWidget()->geometry() == central);
        }
        // the sides, there and back: the tabs change without a line gliding between the two rows
        w.setSide(true);
        CHECK(Motion::running() > 0);
        CHECK(settled());
        w.setSide(false);
        CHECK(settled());
        // a toast comes up at the bottom centre and goes when clicked
        Toast *t = w.toast();
        t->say(QStringLiteral("Saved"), QStringLiteral("check"));
        QTest::qWait(400);
        const QWidget *pw = t->parentWidget();
        CHECK(t->isVisible() && qAbs(t->geometry().center().x() - pw->width() / 2) <= 1 && t->geometry().bottom() == pw->height() - 7);
        QTest::mouseClick(t, Qt::LeftButton);
        QTest::qWait(400);
        CHECK(!t->isVisible());
        Motion::force(-1);
        qInfo("motion: checked");
    }

    // ---- 3.3: find anything, a gesture drawn, a MIDI control learnt, what's new
    {
        w.setPage(0);
        {
            // its own palette, not the window's: findAnything() brings the window to the front, which a test mustn't
            CommandPalette pal(&w, [&w] { return w.paletteItems(); });
            pal.setAttribute(Qt::WA_DontShowOnScreen);
            pal.open();
            QTest::qWait(250);
            CHECK(pal.isVisible());
            QTest::keyClicks(pal.field(), QStringLiteral("record"));
            QTest::qWait(150);
            CHECK(pal.shownCount() > 0 && pal.titleAt(0).contains(QLatin1String("Record"), Qt::CaseInsensitive));
            if (pal.shownCount()) qInfo() << "find anything, “record”:" << pal.titleAt(0) << "·" << pal.detailAt(0);
            shot("40-find-anything", &pal);
            QTest::keyClick(pal.field(), Qt::Key_Escape);
            QTest::qWait(300);
            CHECK(!pal.isVisible());
        }
        {
            GesturePad pad(QString(), &w);
            pad.setAttribute(Qt::WA_DontShowOnScreen);
            pad.show();
            QTest::qWait(100);
            pad.drawLine({QPointF(60, 40), QPointF(60, 100), QPointF(60, 160), QPointF(150, 160), QPointF(240, 160)});  // down, then right
            CHECK(pad.shape() == QLatin1String("D R"));
            if (pad.shape() != QLatin1String("D R")) qWarning() << "gesture read as" << pad.shape();
            shot("41-gesture-pad", &pad);
        }
        Midi::Hub &hub = Midi::Hub::get();
        hub.keepClosed(true);  // the controllers of this PC stay free
        {
            MidiLearn ml(&w);
            ml.setAttribute(Qt::WA_DontShowOnScreen);
            ml.show();
            QTest::qWait(80);
            CHECK(hub.learning());
            shot("42-midi-learn", &ml);
            Midi::Msg off;
            off.device = QStringLiteral("LPD8 mk2");
            off.kind = 0x80, off.channel = 10, off.number = 42;
            hub.inject(off);  // a key let go isn't the one
            QTest::qWait(60);
            CHECK(ml.result() != QDialog::Accepted && ml.isVisible());
            Midi::Msg on;
            CHECK(Midi::parse(0x7F2A99, QStringLiteral("LPD8 mk2"), &on));
            hub.inject(on);
            QTest::qWait(60);
            CHECK(ml.result() == QDialog::Accepted && ml.got().number == 42 && ml.got().channel == 10 && ml.got().device == QLatin1String("LPD8 mk2"));
        }
        CHECK(!hub.learning());
        {
            QSettings s(tmp.filePath(QStringLiteral("whatsnew.ini")), QSettings::IniFormat);
            CHECK(WhatsNew::due(s).isEmpty() && s.value(QStringLiteral("seenVersion")).toString() == QLatin1String(EG_VERSION));  // the first start: nothing, but noted
            s.clear();
            s.setValue(QStringLiteral("geometry"), QByteArray("used before"));
            CHECK(WhatsNew::due(s) == QLatin1String("3.2.1"));  // used before versions were noted
            CHECK(WhatsNew::due(s).isEmpty());                   // once only
            s.setValue(QStringLiteral("seenVersion"), QStringLiteral("9.0.0"));
            CHECK(WhatsNew::due(s).isEmpty() && s.value(QStringLiteral("seenVersion")).toString() == QLatin1String("9.0.0"));  // an older one, started again
            CHECK(WhatsNew::compare(QStringLiteral("3.10.0"), QStringLiteral("3.9.2")) > 0);
            WhatsNew wn(QStringLiteral("3.2.1"), &w);
            wn.setAttribute(Qt::WA_DontShowOnScreen);
            wn.show();
            QTest::qWait(120);
            CHECK(wn.findChildren<QLabel *>().size() >= 7 * 3);
            shot("43-whats-new", &wn);
            const QSize was = wn.size();  // there and back again: as big as it was
            wn.resize(was.width() + 80, was.height() - 120);
            QTest::qWait(30);
            wn.resize(was);
            QTest::qWait(30);
            CHECK(wn.size() == was);
        }
        qInfo("3.3 windows: checked");
    }

    // ---- forms: every definition can be edited
    FormContext ctx{&lib, &e, lib.profiles[0].id};
    for (Registry *r : {&actionDefs(), &conditionDefs(), &triggerDefs(), &functionDefs()})
        for (const Def &def : r->all()) {
            Form form(&ctx);
            form.setDef(&def, r->defaults(def.id));
            CHECK(form.values() == r->defaults(def.id));  // just showing it changes nothing
        }
    for (const QString &s : std::as_const(stray.seen)) ++failures, qWarning("FAILED: shown before it had a place, as a window of its own: %s", qPrintable(s));
    // ---- type: EG Tessel everywhere (the pages above were checked as they were pictured)
    {
        CHECK(Theme::family() == QLatin1String("EG Tessel"));
        for (auto it = g_otherFonts.cbegin(); it != g_otherFonts.cend(); ++it)
            ++failures, qWarning("FAILED: in %s, not the app's type: %s", qPrintable(it.key()), qPrintable(it.value().join(QStringLiteral(" | "))));
        for (const QString &x : classFonts()) ++failures, qWarning("FAILED: Windows' font for %s", qPrintable(x));
        // also after Windows changes its colours, which makes Qt read its fonts again
        const Qt::ColorScheme was = QGuiApplication::styleHints()->colorScheme();
        QGuiApplication::styleHints()->setColorScheme(was == Qt::ColorScheme::Light ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
        QTest::qWait(300);
        for (const QString &x : classFonts()) ++failures, qWarning("FAILED: after a change of colours, Windows' font for %s", qPrintable(x));
        QGuiApplication::styleHints()->setColorScheme(was);
        QTest::qWait(300);
        // numbers that change in place (times, counters, line numbers) keep their width; in code, 0 and O differ
        // (large: at 13 px a 1 and a 0 of the plain type round to the same 7 px)
        QFont plain = Theme::font(Theme::Type::Body);
        plain.setPixelSize(48);
        const QFontMetricsF body(plain), fig(Theme::figures(48)), code(Theme::code(48));
        CHECK(body.horizontalAdvance(QStringLiteral("1111")) != body.horizontalAdvance(QStringLiteral("0000")));  // or the next two prove nothing
        CHECK(fig.horizontalAdvance(QStringLiteral("1111")) == fig.horizontalAdvance(QStringLiteral("0000")));
        CHECK(code.horizontalAdvance(QStringLiteral("1111")) == code.horizontalAdvance(QStringLiteral("0000")));
        auto drawn = [](const QFont &f) {
            QImage i(80, 80, QImage::Format_ARGB32);
            i.fill(Qt::white);
            QPainter p(&i);
            p.setFont(f);
            p.setPen(Qt::black);
            p.drawText(i.rect(), Qt::AlignCenter, QStringLiteral("0"));
            return i;
        };
        CHECK(drawn(Theme::figures(48)) != drawn(Theme::code(48)));  // the slashed zero
        qInfo("type: checked");
    }
    qInfo("%d actions, %d triggers, %d conditions, %d key functions; %d failures", int(actionDefs().all().size()) - 1, int(triggerDefs().all().size()), int(conditionDefs().all().size()), int(functionDefs().all().size()) - 1, failures);
    return failures ? 1 : 0;
}
