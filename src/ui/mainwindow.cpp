#include "ui/mainwindow.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDateTime>
#include <QProcess>
#include <QScreen>
#include <QScrollArea>
#include <QLocale>
#include <QDir>
#include <QDropEvent>
#include <QFileInfo>
#include <QKeyEvent>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <functional>
#include <QStatusBar>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

#include "assist/defs.h"
#include "core/defs.h"
#include "engine/assistant.h"
#include "engine/winutil.h"
#include "ui/access.h"
#include "ui/credits.h"
#include "ui/custom.h"
#include "ui/games.h"
#include "ui/gamespeed.h"
#include "ui/speed.h"
#include "ui/theme.h"
#include "ui/gesture.h"
#include "ui/whatsnew.h"
#include "version.h"

#include <QAbstractButton>
#include <QPainter>
#include <QVariantAnimation>
#include <QtGui/qpa/qplatformwindow_p.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <wtsapi32.h>

static QSettings uiSettings(Library *lib) { return QSettings(lib->dir() + QStringLiteral("/window.ini"), QSettings::IniFormat); }

// Minimise, maximise and close, at the right end of the top row, which is the title bar (see applyFrame): 46 px wide and
// as high as the row, square, with Segoe Fluent Icons' glyphs, like Windows' own; close turns red under the pointer. Not in
// the Tab order: Alt+Space has them, as in every window.
class CaptionButton : public QAbstractButton {
public:
    enum Kind { Min, Max, Close };
    explicit CaptionButton(Kind k) : m_kind(k) {
        setObjectName(k == Close ? QStringLiteral("captionClose") : QStringLiteral("caption"));
        setFocusPolicy(Qt::NoFocus);
        setFixedSize(46, Theme::H_TOP - 1);  // the row's line stays under them
        setMaximized(false);
        m_fade.setEasingCurve(QEasingCurve::OutCubic);
        connect(&m_fade, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
            m_hover = v.toDouble();
            update();
        });
    }
    void setMaximized(bool on) {
        m_restore = on;
        setAccessibleName(m_kind == Min ? QStringLiteral("Minimize") : m_kind == Close ? QStringLiteral("Close") : on ? QStringLiteral("Restore") : QStringLiteral("Maximize"));
        update();
    }
    // the pointer is over it where Windows looks (over maximise, for its snap layouts): Qt doesn't see it there
    void setHot(bool on) {
        if (m_hot == on) return;
        m_hot = on;
        fadeTo(on || underMouse());
    }
    double hover() const { return m_hover; }
    void setDim(bool on) {
        m_dim = on;
        update();
    }

protected:
    void enterEvent(QEnterEvent *) override { fadeTo(1); }
    void leaveEvent(QEvent *) override { fadeTo(m_hot); }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const bool close = m_kind == Close, down = isDown();
        const QColor red(0xc4, 0x2b, 0x1c);
        if (down) p.fillRect(rect(), close ? QColor(0xc4, 0x2b, 0x1c, 225) : Theme::pressed());
        else if (m_hover > 0) p.fillRect(rect(), close ? Theme::alpha(red, m_hover) : Theme::alpha(Theme::hover(), Theme::hover().alphaF() * m_hover));
        const QColor ink = m_dim ? Theme::TEXT_DIM : Theme::TEXT;  // dimmer while another window is in front, as Windows does
        p.setPen(close ? Theme::blend(ink, Qt::white, down ? 1 : m_hover) : ink);
        p.setFont(Theme::iconFont(10));
        static const char16_t glyphs[] = {0xE921, 0xE922, 0xE8BB};
        p.drawText(rect(), Qt::AlignCenter, QString(QChar(m_kind == Max && m_restore ? char16_t(0xE923) : glyphs[m_kind])));
    }

private:
    void fadeTo(double to) {
        m_fade.stop();
        if (!Motion::on() || !isVisible()) {
            m_hover = to;
            update();
            return;
        }
        m_fade.setStartValue(m_hover);
        m_fade.setEndValue(to);
        m_fade.setDuration(to > m_hover ? Motion::FASTER : Motion::FAST);
        m_fade.start();
    }
    Kind m_kind;
    bool m_restore = false, m_hot = false, m_dim = false;
    double m_hover = 0;
    QVariantAnimation m_fade;
};

MainWindow::MainWindow(Library *lib, Engine *engine, bool tray) : m_lib(lib), m_e(engine), m_ctx{lib, engine, {}, nullptr, {}, nullptr, nullptr}, m_autoCtx{lib, engine, {}, nullptr, QStringLiteral("auto"), nullptr, nullptr}, m_rec(engine), m_hud(engine, &m_rec), m_gameTest(engine), m_frameHud(engine) {
    setWindowTitle(QStringLiteral("Keyrondo") + (Win::selfElevated() ? QStringLiteral(" (administrator)") : QString()));
    resize(1440, 900);
    setAcceptDrops(true);
    m_macros = new MacroPage(&m_ctx, &m_hud);
    m_bind = new BindPage(&m_ctx);
    m_text = new TextPage(&m_ctx);
    m_tools = new ToolsPage(&m_ctx);
    m_devices = new DevicesPage(&m_ctx);
    m_activity = new ActivityPage(&m_ctx);
    m_flows = new MacroPage(&m_autoCtx, &m_hud, QStringLiteral("auto"));
    m_recipes = new RecipePage(&m_autoCtx, QStringLiteral("auto"));
    m_ready = new RecipePage(&m_ctx, QStringLiteral("game"));
    m_scripts = new ScriptPage(&m_autoCtx);
    m_data = new DataPage(&m_autoCtx);
    m_runsPage = new RunsPage(&m_autoCtx);
    m_progress = new ProgressBox(engine);
    m_undo.addStack(m_macros->doc()->undo());
    m_undo.addStack(m_flows->doc()->undo());
    m_undo.setActiveStack(m_macros->doc()->undo());
    for (MacroPage *p : {m_macros, m_flows}) connect(p, &MacroPage::openOther, this, &MainWindow::openMacro);
    connect(m_flows, &MacroPage::wantRecipes, this, [this] { setPage(QStringLiteral("recipes")); });
    connect(m_tools, &ToolsPage::useInMacro, this, [this](const Action &a) {   // into the macro or flow of the side that's shown
        setPage(m_auto ? QStringLiteral("flows") : QStringLiteral("macros"));
        cur()->insertMade(a);
    });
    connect(m_flows, &MacroPage::wantRuns, this, [this](const QString &id) {
        setPage(QStringLiteral("runs"));
        m_runsPage->showFlow(id);
    });
    for (RecipePage *p : {m_recipes, m_ready}) connect(p, &RecipePage::openFlow, this, &MainWindow::openMacro);
    connect(m_scripts, &ScriptPage::openFlow, this, &MainWindow::openMacro);
    connect(m_runsPage, &RunsPage::openFlow, this, &MainWindow::openMacro);
    m_quick = new QuickRun(engine);
    m_assistModel = new AssistModel(&m_ctx, this);
    m_aOver = new AssistOverview(m_assistModel);
    m_aKeys = new AssistFeatures(m_assistModel, QStringLiteral("keys"));
    m_aMouse = new AssistFeatures(m_assistModel, QStringLiteral("mouse"));
    m_aPad = new AssistFeatures(m_assistModel, QStringLiteral("pad"));
    m_aTry = new AssistTry(m_assistModel);
    m_aProf = new AssistProfiles(m_assistModel);
    connect(m_assistModel, &AssistModel::wantPage, this, [this](const QString &k) { setPage(k); });
    connect(m_assistModel, &AssistModel::wantFeature, this, [this](const QString &k, const QString &id) {
        setPage(k);
        assistPage(k == QLatin1String("amouse") ? QStringLiteral("mouse") : k == QLatin1String("apad") ? QStringLiteral("pad") : QStringLiteral("keys"))->select(id);
    });
    connect(m_assistModel, &AssistModel::wantMeasure, this, [this] {
        setPage(QStringLiteral("atry"));
        m_aTry->startMeasuring();
    });
    m_glide = new GlideOverlay;
    connect(engine->assistant(), &Assistant::glide, this, [this] {
        const Assist::Settings s = m_e->assistant()->settings();
        const Assist::Feature g = Assist::feature(s.profiles.value(m_e->assistant()->profileIndex()).f, "glide");
        m_glide->step(g.num("speed", 300));
    });
    m_trail = std::make_unique<GestureTrail>();
    connect(engine, &Engine::gestureDrawn, this, [this](int phase, QPoint at, const QString &shape, const QString &what) {
        if (m_lib->setting(QStringLiteral("gestureTrail"), true).toBool() || phase == 3) m_trail->phase(phase, at, shape, what);
    }, Qt::QueuedConnection);
    connect(engine->assistant(), &Assistant::breakDue, this, [this](int m) { say(QStringLiteral("You've been at it for %1 minutes: time for a short break").arg(m), 5000); });

    m_tabs = new QTabBar;
    m_tabs->setObjectName(QStringLiteral("pageTabs"));
    m_tabs->setDrawBase(false);
    m_tabs->setExpanding(false);
    m_tabs->setFocusPolicy(Qt::TabFocus);
    m_tabs->setAccessibleName(QStringLiteral("Pages"));
    m_tabs->setIconSize(QSize(15, 15));
    m_tabs->setMinimumHeight(31);
    m_pages = new QStackedWidget;
    const struct {
        const char *icon, *name, *tip;
        QWidget *w;
    } pages[] = {{"bolt", "Macros", "Record, edit and play", m_macros}, {"keyboard", "Bindings", "What each key does, per program", m_bind}, {"text", "Text", "Abbreviations that turn into text", m_text},
                 {"tools", "Tools", "Auto clicker, pointer details, key tester", m_tools}, {"activity", "Activity", "What's running, triggers, variables, log", m_activity}, {"game", "Devices", "What's connected; checks of keyboard, mouse and controllers", m_devices},
                 {"branch", "Flows", "Automations across programs: build, check and run them", m_flows}, {"library", "Recipes", "Hundreds of finished flows to start from", m_recipes}, {"terminal", "Scripts", "AutoHotkey, PowerShell, Python and more", m_scripts},
                 {"variable", "Data", "Variables, passwords and work lists", m_data}, {"history", "Runs", "What ran, how long it took, what went wrong", m_runsPage},
                 {"library", "Ready-made", "Hundreds of finished macros for games, to be set to your keys", m_ready},
                 {"shield", "Overview", "Assistance on or off, what it changed, where it works", m_aOver}, {"keyboard", "Keyboard", "SOCD, overlaps, taps, holding, keys off", m_aKeys},
                 {"mouse", "Mouse", "Steadiness, angle snapping, aim help, clicks, wheel, monitors", m_aMouse}, {"game", "Controller", "A controller as keyboard and mouse, sticks, triggers, SOCD", m_aPad},
                 {"target", "Try it", "Before and after, side by side; measure me", m_aTry}, {"profile", "Profiles", "One for each program or game, and presets", m_aProf}};
    int n = 0;
    for (const auto &p : pages) {
        m_tabs->addTab(Theme::icon(QString::fromLatin1(p.icon)), QString::fromLatin1(p.name));
        m_tabs->setTabData(n, n);
        m_tips << QString::fromLatin1(p.tip);
        m_pages->addWidget(p.w);
        ++n;
    }
    for (int k = 0; k < 9; ++k) {  // the tabs that are there, from left to right
        auto *sc = new QShortcut(QKeySequence(QStringLiteral("Ctrl+%1").arg(k + 1)), this);
        connect(sc, &QShortcut::activated, this, [this, k] {
            int seen = 0;
            for (int t = 0; t < m_tabs->count(); ++t)
                if (m_tabs->isTabVisible(t) && seen++ == k) m_tabs->setCurrentIndex(t);
        });
    }
    connect(m_tabs, &QTabBar::currentChanged, this, [this](int i) {
        // the selected tab's icon is the orange one
        for (int k = 0; k < m_tabs->count(); ++k) m_tabs->setTabIcon(k, Theme::icon(Custom::pageIcon(keyAt(k)), 16, k == i ? Theme::ACCENT : Theme::TEXT_DIM));
        const int page = pageAt(i);
        if (m_assist) m_lastAssist = page;
        else m_last[m_auto] = page;
        Motion::Change turn(m_pages, page != m_pages->currentIndex());
        m_pages->setCurrentIndex(page);
        turn.play(m_way, m_way == Motion::Way::Up ? Motion::FAST : Motion::NORMAL);
        m_way = Motion::Way::Up;
        if (page == 8) m_scripts->refresh();
        if (page == 1) m_bind->refresh();
        if (page == 2) m_text->refresh();
        showTabs();
    });
    auto *central = new QWidget;
    auto *cl = new QVBoxLayout(central);
    cl->setContentsMargins(0, 0, 0, 0);
    cl->setSpacing(0);
    m_topPad = new QWidget;
    m_topPad->setObjectName(QStringLiteral("topPad"));
    m_topPad->setAttribute(Qt::WA_StyledBackground);
    m_topPad->setFixedHeight(0);
    cl->addWidget(m_topPad);
    auto *top = m_topRow = new QWidget;
    top->setObjectName(QStringLiteral("topRow"));
    top->setAttribute(Qt::WA_StyledBackground);
    top->setFixedHeight(Theme::H_TOP);
    auto *tl = new QHBoxLayout(top);
    tl->setContentsMargins(14, 0, 0, 0);
    tl->setSpacing(8);
    // the window's title, where Windows' was: dimmer while another window is in front
    m_title = Theme::label(windowTitle(), Theme::Type::Strong);
    m_title->setObjectName(QStringLiteral("windowTitle"));
    connect(this, &QWidget::windowTitleChanged, m_title, &QLabel::setText);
    tl->addWidget(m_title, 0, Qt::AlignVCenter);
    m_menuBtn = Theme::iconButton(QStringLiteral("menu"), QStringLiteral("Menu (Alt)"), 16);
    m_menuBtn->setObjectName(QStringLiteral("menuButton"));
    m_menuBtn->setFixedSize(36, 30);
    m_menuBtn->setPopupMode(QToolButton::InstantPopup);
    tl->addWidget(m_menuBtn, 0, Qt::AlignVCenter);
    auto *sw = new QFrame;
    sw->setObjectName(QStringLiteral("sideSwitch"));
    auto *swl = new QHBoxLayout(sw);
    swl->setContentsMargins(2, 2, 2, 2);
    swl->setSpacing(2);
    m_gameBtn = new QPushButton(QStringLiteral("Gaming"));
    m_autoBtn = new QPushButton(QStringLiteral("Automation"));
    m_assistBtn = new QPushButton(QStringLiteral("Assistance"));
    m_gameBtn->setToolTip(QStringLiteral("Macros, key bindings, controllers (Alt+1)"));
    m_autoBtn->setToolTip(QStringLiteral("Flows across programs, scripts, recipes (Alt+2)"));
    m_assistBtn->setToolTip(QStringLiteral("Input assistance for keyboard, mouse and controllers (Alt+3)"));
    for (auto *b : {m_gameBtn, m_autoBtn, m_assistBtn}) {
        b->setObjectName(QStringLiteral("sideButton"));
        b->setCheckable(true);
        b->setAutoExclusive(true);
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::TabFocus);
        swl->addWidget(b);
    }
    m_gameBtn->setChecked(true);
    new Motion::Pill(sw, {m_gameBtn, m_autoBtn, m_assistBtn});  // the chosen side's pill slides
    connect(m_gameBtn, &QPushButton::clicked, this, [this] { setSide(false); });
    connect(m_autoBtn, &QPushButton::clicked, this, [this] { setSide(true); });
    connect(m_assistBtn, &QPushButton::clicked, this, &MainWindow::setAssistSide);
    tl->addWidget(sw, 0, Qt::AlignVCenter);
    tl->addSpacing(4);
    tl->addWidget(m_tabs, 1, Qt::AlignBottom);
    m_tabLine = new Motion::TabLine(m_tabs);
    // Settings, where it can always be seen: not only in the ☰ menu
    auto *settings = new QToolButton;
    settings->setObjectName(QStringLiteral("settingsButton"));
    settings->setIcon(Theme::icon(QStringLiteral("settings"), 16));
    settings->setText(QStringLiteral(" Settings"));  // a little room after the gear
    settings->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    settings->setAutoRaise(true);
    settings->setToolTip(QStringLiteral("Settings (Ctrl+,)"));
    settings->setAccessibleName(QStringLiteral("Settings"));
    settings->setFocusPolicy(Qt::TabFocus);
    settings->setCursor(Qt::PointingHandCursor);
    settings->setFixedHeight(31);  // as high as the tabs, so that its words stand on their line
    connect(settings, &QToolButton::clicked, this, [this] { SettingsDialog(&m_ctx, this).exec(); });
    tl->addWidget(settings, 0, Qt::AlignBottom);
    // Find anything, after Settings: the field for every command, page, tool and macro
    auto *find = Theme::iconButton(QStringLiteral("search"), QStringLiteral("Find anything (Ctrl+Shift+P)"), 16);
    find->setObjectName(QStringLiteral("findButton"));
    find->setAccessibleName(QStringLiteral("Find anything"));
    find->setFocusPolicy(Qt::TabFocus);
    find->setCursor(Qt::PointingHandCursor);
    find->setFixedSize(34, 31);
    connect(find, &QToolButton::clicked, this, &MainWindow::findAnything);
    tl->addWidget(find, 0, Qt::AlignBottom);
    // the window's buttons: Windows' caption is gone (applyFrame)
    m_min = new CaptionButton(CaptionButton::Min);
    m_max = new CaptionButton(CaptionButton::Max);
    m_close = new CaptionButton(CaptionButton::Close);
    connect(m_min, &QAbstractButton::clicked, this, &QWidget::showMinimized);
    connect(m_max, &QAbstractButton::clicked, this, [this] { isMaximized() ? showNormal() : showMaximized(); });
    connect(m_close, &QAbstractButton::clicked, this, &QWidget::close);
    auto *caps = new QHBoxLayout;  // side by side, as Windows' are
    caps->setSpacing(0);
    for (CaptionButton *x : {m_min, m_max, m_close}) caps->addWidget(x, 0, Qt::AlignTop);
    tl->addLayout(caps);
    cl->addWidget(top);
    // the menu bar (Alt, or View > Menu bar) comes under the top row
    m_bar = new QMenuBar;
    m_bar->setNativeMenuBar(false);
    m_bar->hide();
    cl->addWidget(m_bar);
    const QSize room = screen()->availableGeometry().size();
    if (room.width() < 1300 || room.height() < 640) {  // everything bigger, or a small screen: what doesn't fit can be scrolled to
        auto *area = new QScrollArea;
        area->setFrameShape(QFrame::NoFrame);
        area->setWidgetResizable(true);
        area->setWidget(m_pages);
        area->setFocusPolicy(Qt::NoFocus);
        cl->addWidget(area, 1);
        resize(room - QSize(40, 60));
    } else cl->addWidget(m_pages, 1);
    setCentralWidget(central);
    emit m_tabs->currentChanged(0);
    for (const auto &k : {std::pair<const char *, bool>{"Alt+1", false}, std::pair<const char *, bool>{"Alt+2", true}}) {
        auto *sc = new QShortcut(QKeySequence(QString::fromLatin1(k.first)), this);
        connect(sc, &QShortcut::activated, this, [this, k] { setSide(k.second); });
    }
    connect(new QShortcut(QKeySequence(QStringLiteral("Alt+3")), this), &QShortcut::activated, this, &MainWindow::setAssistSide);

    // ---- status bar
    auto flat = [this](const QString &tip) {
        auto *b = new QToolButton;
        b->setFocusPolicy(Qt::TabFocus);
        b->setAccessibleDescription(tip);
        b->setCursor(Qt::PointingHandCursor);
        b->setToolTip(tip);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        statusBar()->addPermanentWidget(b);
        return b;
    };
    m_front = Theme::dim({});
    m_stateBtn = flat(QStringLiteral("Turn hotkeys, bindings and text snippets on or off"));
    m_runBtn = flat(QStringLiteral("Stop every macro"));
    m_profileBtn = flat(QStringLiteral("Profile"));
    m_assistState = flat(QStringLiteral("Assistance: open its overview"));
    connect(m_assistState, &QToolButton::clicked, this, [this] { setPage(QStringLiteral("assist")); });
    connect(engine->assistant(), &Assistant::changed, this, &MainWindow::state);
    statusBar()->addPermanentWidget(m_front);
    m_version = flat(QStringLiteral("Updates"));
    statusBar()->setSizeGripEnabled(false);
    statusBar()->setFixedHeight(Theme::H_STATUS);
    m_toast = new Toast(central);
    connect(m_stateBtn, &QToolButton::clicked, this, [this] {
        if (m_e->blocked()) showGames();
        else m_e->setSuspended(!m_e->suspended());
    });
    connect(m_runBtn, &QToolButton::clicked, m_e, &Engine::stopAll);
    connect(m_profileBtn, &QToolButton::clicked, this, [this] {
        QMenu menu;
        menu.addAction(QStringLiteral("Automatic"), this, [this] { m_e->forceProfile({}); })->setEnabled(!m_e->forcedProfile().isEmpty());
        menu.addSeparator();
        for (const Profile &p : std::as_const(m_lib->profiles)) {
            QAction *a = menu.addAction(p.name, this, [this, id = p.id] { m_e->forceProfile(id); });
            a->setCheckable(true);
            a->setChecked(p.id == m_e->profileId());
        }
        menu.exec(m_profileBtn->mapToGlobal(QPoint(0, -menu.sizeHint().height())));
    });

    buildMenus();
    if (tray) buildTray();

    // ---- engine
    for (MacroPage *p : {m_macros, m_flows}) connect(p, &MacroPage::status, this, [this](const QString &s) { m_toast->say(s); });
    connect(m_e, &Engine::stateChanged, this, &MainWindow::state, Qt::QueuedConnection);
    const auto nameOf = [this](const QString &id) {
        const Macro *m = m_lib->macro(id);
        return m ? m->name : id == QLatin1String("clicker") ? QStringLiteral("Auto clicker") : QString();
    };
    connect(m_e, &Engine::runStarted, this, [this, nameOf](quint64, const QString &id) {
        state();
        const QString n = nameOf(id);
        if (!n.isEmpty()) say(m_lib->setting(QStringLiteral("accRuns")).toBool() ? QStringLiteral("%1 started").arg(n) : QString(), 1200, Start);
    }, Qt::QueuedConnection);
    connect(m_e, &Engine::runEnded, this, [this, nameOf](quint64, const QString &id, const QString &err) {
        state();
        const QString n = nameOf(id);
        if (!err.isEmpty()) say(m_lib->setting(QStringLiteral("errorOsd"), true).toBool() ? QStringLiteral("%1: %2").arg(n.isEmpty() ? QStringLiteral("Macro") : n, err) : QString(), 4000, Fail);
        else if (!n.isEmpty()) say(m_lib->setting(QStringLiteral("accRuns")).toBool() ? QStringLiteral("%1 ended").arg(n) : QString(), 1200, End);
    }, Qt::QueuedConnection);
    connect(&m_rec, &Recorder::changed, this, [this, was = false]() mutable {
        if (was != m_rec.active()) cue(m_rec.active() ? 880 : 440, 90);
        was = m_rec.active();
    });
    connect(m_e, &Engine::showRequested, this, &MainWindow::show_, Qt::QueuedConnection);
    connect(m_e, &Engine::gameBlocked, this, [this](const QString &game, bool atStart) {
        if (m_hud.busy()) m_hud.cancel();
        // not when Keyrondo was started during a game: then someone wants to see it
        if (!atStart && m_lib->setting(QStringLiteral("blockQuit")).toBool()) return quit();
        say(QStringLiteral("%1 is running: macros are off").arg(game), 2500);
    }, Qt::QueuedConnection);
    connect(m_e, &Engine::gameOver, this, [this] { say(QStringLiteral("Macros are on again"), 1800); }, Qt::QueuedConnection);
    connect(m_lib, &Library::changed, this, [this] { m_gamesAct->setChecked(m_lib->blockGames()); });
    connect(m_e, &Engine::asked, this, [this](const std::shared_ptr<AskRequest> &r) { answer(r, isVisible() ? this : nullptr); }, Qt::QueuedConnection);
    connect(m_e, &Engine::recordHotkey, this, [this] {
        if (m_hud.busy()) m_hud.stop();
        else m_macros->recordNew();
    }, Qt::QueuedConnection);
    connect(m_e, &Engine::quickRunHotkey, this, [this] { m_quick->isVisible() ? m_quick->hide() : m_quick->open(); }, Qt::QueuedConnection);
    connect(m_e, &Engine::foregroundChanged, this, [this](const QString &exe, const QString &) {
        const Win::Hwnd h = Win::active();
        if (Win::info(h).pid != quint32(QCoreApplication::applicationPid())) {
            m_macros->setLastWindow(h);
            m_flows->setLastWindow(h);
            m_frontExe = exe;
            checkElevation(exe);
        }
    });
    connect(m_lib, &Library::saveFailed, this, [this](const QString &why) { QMessageBox::warning(this, QStringLiteral("Keyrondo"), QStringLiteral("Your macros couldn't be saved: %1").arg(why)); });

    connect(m_e, &Engine::wantMeasure, this, &MainWindow::maybeMeasure, Qt::QueuedConnection);
    connect(m_e, &Engine::wantSpeedDialog, this, [this] { showSpeed(false); }, Qt::QueuedConnection);
    connect(m_e, &Engine::wantGameSpeeds, this, &MainWindow::showGameSpeeds);
    connect(m_e, &Engine::framesMissed, this, [this](int missed, int frozen) {  // where the display is off, at least this
        if (m_lib->setting(QStringLiteral("liveHud"), QStringLiteral("macro")).toString() == QLatin1String("off")) return;
        say(missed > 0 ? QStringLiteral("%1 frames missed%2").arg(missed).arg(frozen > 0 ? QStringLiteral(", the game stood still") : QString()) : QStringLiteral("The game stood still"), 2500);
    }, Qt::QueuedConnection);
    connect(m_e, &Engine::scanHotkey, this, &MainWindow::scanFront, Qt::QueuedConnection);
    connect(&m_gameTest, &GameTest::said, this, [this](const QString &t, int ms) { say(t, ms); }, Qt::QueuedConnection);
    connect(&m_gameTest, &GameTest::hush, &m_osd, &QWidget::hide, Qt::QueuedConnection);
    connect(&m_gameTest, &GameTest::finished, this, [this](const GameSpeed &g, const QString &err, const QString &note) {
        if (err.isEmpty()) {
            m_lib->putGameSpeed(g);
            m_e->rebuild();
        }
        say(err.isEmpty() ? QStringLiteral("%1: %2").arg(g.name, gameFoundText(g)) : err, 4500);
        m_e->log(QStringLiteral("info"), err.isEmpty() ? QStringLiteral("%1: %2 (%3)").arg(g.name, gameFoundText(g), note) + (g.limits() ? QStringLiteral(". A key is down for at least %1 ms and up for %2 ms").arg(g.hold / 1000.0).arg(g.gap / 1000.0) : QString()) : QStringLiteral("Scan of a game: ") + err, nullptr);
    }, Qt::QueuedConnection);
    connect(m_e, &Engine::wantRestart, this, &MainWindow::restart, Qt::QueuedConnection);
    updateBadge();
    connect(&m_updater, &Updater::checked, this, [this](const UpdateInfo &i, const QString &err) {  // quiet: only good news
        if (!err.isEmpty()) return;
        m_lib->setSetting(QStringLiteral("updateLast"), double(QDateTime::currentSecsSinceEpoch()));
        m_update = i.newer() ? i : UpdateInfo();
        updateBadge();
        if (i.newer() && m_tray && !isVisible() && m_lib->setting(QStringLiteral("updateTold")).toString() != i.version) {
            m_lib->setSetting(QStringLiteral("updateTold"), i.version);
            Notice::post(QStringLiteral("Keyrondo %1 is available").arg(i.version), QStringLiteral("Click here to download and install it."), [this] { checkUpdates(true); });
        }
    });
    if (tray) {
        QTimer::singleShot(4000, this, &MainWindow::autoCheck);
        m_updateTimer.setInterval(3600 * 1000);
        connect(&m_updateTimer, &QTimer::timeout, this, &MainWindow::autoCheck);
        m_updateTimer.start();
    }
    // Windows is shutting down, or the installer of an update wants the program closed: don't hide in the tray then
    connect(qApp, &QGuiApplication::commitDataRequest, this, [this] {
        m_quitting = true;
        m_lib->save();
        QTimer::singleShot(30000, this, [this] { m_quitting = false; });  // still here: it was called off
    }, Qt::DirectConnection);

    QSettings s = uiSettings(lib);
    restoreGeometry(s.value(QStringLiteral("geometry")).toByteArray());
    m_macros->restoreUi(s);
    m_flows->restoreUi(s);
    m_timelineAct->setChecked(m_macros->timelineVisible());
    connect(m_lib, &Library::changed, this, &MainWindow::applyCustom);
    applyCustom();
    const QString start = m_lib->setting(QStringLiteral("custStart")).toString();
    const int first = int(Custom::allPages().indexOf(start == QLatin1String("last") ? s.value(QStringLiteral("page")).toString() : start));
    if (first > 0) setPage(first);
    const QString only = m_lib->setting(QStringLiteral("custSides")).toString();
    if (only == QLatin1String("auto") || (only != QLatin1String("game") && first <= 0 && start == QLatin1String("last") && s.value(QStringLiteral("auto")).toBool())) setSide(true);
    if (only == QLatin1String("game")) setSide(false);
    if (only.isEmpty() && first <= 0 && start == QLatin1String("last") && s.value(QStringLiteral("assist")).toBool()) setAssistSide();
    if (Win::info(Win::active()).pid != quint32(QCoreApplication::applicationPid())) m_macros->setLastWindow(Win::active());
    state();
}

MainWindow::~MainWindow() {
    delete m_quick;
    delete m_progress;
}

QString MainWindow::keyAt(int tab) const { return Custom::allPages().value(pageAt(tab)); }

// Those of this side that are wanted. One that isn't is only there while it's looked at.
void MainWindow::showTabs() {
    const QStringList shown = Custom::pages(m_lib);
    const QString side = sideKey();
    for (int k = 0; k < m_tabs->count(); ++k) {
        const QString key = keyAt(k);
        m_tabs->setTabVisible(k, k == m_tabs->currentIndex() || (shown.contains(key) && Custom::onSide(key, side)));
    }
    for (int k = 0, n = 0; k < m_tabs->count(); ++k) {  // with the key it has now
        if (!m_tabs->isTabVisible(k)) continue;
        ++n;
        m_tabs->setTabToolTip(k, m_tips.value(pageAt(k)) + (n <= 9 ? QStringLiteral(" (Ctrl+%1)").arg(n) : QString()));
    }
    if (m_tabs->count()) m_tabs->setTabText(0, m_tabs->tabText(0));  // the bar is laid out anew: hidden tabs leave gaps otherwise
}

// As it's wanted; on the Automation side, what both have comes after what is its own.
void MainWindow::orderTabs() {
    QStringList order = Custom::pages(m_lib);
    for (const QString &k : Custom::allPages())
        if (!order.contains(k)) order << k;
    const QString own = m_assist ? QStringLiteral("assist") : m_auto ? QStringLiteral("auto") : QString();
    if (!own.isEmpty()) std::stable_sort(order.begin(), order.end(), [&](const QString &a, const QString &b) { return (Custom::pageSide(a) == own) > (Custom::pageSide(b) == own); });
    const QSignalBlocker b(m_tabs);  // the same page stays in front
    for (int to = 0; to < order.size(); ++to)
        for (int k = to; k < m_tabs->count(); ++k)
            if (keyAt(k) == order[to] && k != to) {
                m_tabs->moveTab(k, to);
                break;
            }
}

void MainWindow::setSide(bool automation) {
    const QString only = m_lib->setting(QStringLiteral("custSides")).toString();
    if (only == QLatin1String("auto")) automation = true;
    if (only == QLatin1String("game")) automation = false;
    (automation ? m_autoBtn : m_gameBtn)->setChecked(true);
    const bool wasAssist = m_assist;
    if (automation == m_auto && !wasAssist) return;
    m_way = wasAssist || !automation ? Motion::Way::Right : Motion::Way::Left;
    const Motion::Way way = m_way;
    Motion::Change tabs(m_tabs);
    m_assist = false;
    m_auto = automation;
    m_undo.setActiveStack(cur()->doc()->undo());
    if (m_macroMenu) m_macroMenu->setTitle(m_auto ? QStringLiteral("F&low") : QStringLiteral("&Macro"));
    if (m_menuKeys.size() > 2) m_menuKeys[2]->setKey(QKeySequence(m_auto ? QStringLiteral("Alt+L") : QStringLiteral("Alt+M")));
    if (m_timelineAct) {
        m_timelineAct->setText(m_auto ? QStringLiteral("Variables and messages below") : QStringLiteral("Timeline"));
        m_timelineAct->setChecked(cur()->timelineVisible());
    }
    const QString have = keyAt(m_tabs->currentIndex());
    orderTabs();
    if (!Custom::onSide(have, sideKey())) setPage(m_last[m_auto]);
    m_way = Motion::Way::Up;
    showTabs();
    m_tabLine->snap();
    tabs.play(way, Motion::FAST);
}

void MainWindow::setAssistSide() {
    m_assistBtn->setChecked(true);
    if (m_assist) return;
    m_way = Motion::Way::Left;
    Motion::Change tabs(m_tabs);
    m_assist = true;
    const QString have = keyAt(m_tabs->currentIndex());
    orderTabs();
    if (!Custom::onSide(have, QStringLiteral("assist"))) setPage(m_lastAssist);
    m_way = Motion::Way::Up;
    showTabs();
    m_tabLine->snap();
    tabs.play(Motion::Way::Left, Motion::FAST);
}

void MainWindow::openMacro(const QString &id) {
    const Macro *m = m_lib->macro(id);
    if (!m) return;
    setPage(m->flow() ? QStringLiteral("flows") : QStringLiteral("macros"));
    (m->flow() ? m_flows : m_macros)->open(id);
}

void MainWindow::setPage(const QString &key) { setPage(int(Custom::allPages().indexOf(key))); }

QAction *MainWindow::act(QMenu *m, const QString &text, const QKeySequence &key, const std::function<void()> &fn, bool checkable) {
    auto *a = new QAction(text, this);
    a->setShortcut(key);
    a->setCheckable(checkable);
    connect(a, &QAction::triggered, this, fn);
    m->addAction(a);
    addAction(a);  // its keys work while the menu bar is hidden
    return a;
}

QMenu *MainWindow::topMenu(const QString &title) {
    QMenu *m = m_bar->addMenu(title);
    m_mainMenu->addMenu(m);
    const int at = int(title.indexOf(QLatin1Char('&')));
    if (at >= 0 && at + 1 < title.size()) {  // Alt and its letter open it, also while the bar is hidden
        auto *k = new QShortcut(QKeySequence(QStringLiteral("Alt+") + title.at(at + 1).toUpper()), this);
        connect(k, &QShortcut::activated, this, [this, m] {
            showMenuBar(true);
            QTimer::singleShot(0, this, [this, m] { m_bar->setActiveAction(m->menuAction()); });
        });
        m_menuKeys << k;
    }
    return m;
}

void MainWindow::showMenuBar(bool on) {
    m_bar->setVisible(on);
    for (QShortcut *k : std::as_const(m_menuKeys)) k->setEnabled(!on);  // the bar has its own then
}

bool MainWindow::eventFilter(QObject *o, QEvent *e) {
    // Alt on its own shows and hides the menu bar, as in Windows
    if (e->type() == QEvent::KeyPress) m_altAlone = static_cast<QKeyEvent *>(e)->key() == Qt::Key_Alt && isActiveWindow() && !QApplication::activePopupWidget();
    else if (e->type() == QEvent::MouseButtonPress) m_altAlone = false;
    else if (e->type() == QEvent::KeyRelease && m_altAlone && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Alt && o == windowHandle()) {
        m_altAlone = false;
        if (!m_menuBarAct->isChecked()) {
            showMenuBar(!m_bar->isVisible());
            if (m_bar->isVisible() && !m_bar->actions().isEmpty()) m_bar->setActiveAction(m_bar->actions().first());
            return true;
        }
    }
    return QMainWindow::eventFilter(o, e);
}

void MainWindow::buildMenus() {
    auto seq = [](const char *s) { return QKeySequence(QString::fromLatin1(s)); };
    auto onMacros = [this](const std::function<void()> &fn) {
        return [this, fn] {
            setPage(m_auto ? QStringLiteral("flows") : QStringLiteral("macros"));
            fn();
        };
    };
    m_mainMenu = new QMenu(this);
    QMenu *f = topMenu(QStringLiteral("&File"));
    act(f, QStringLiteral("New macro or flow"), seq("Ctrl+N"), onMacros([this] { cur()->newMacro(); }));
    act(f, QStringLiteral("Record a new macro"), seq("Ctrl+Shift+R"), onMacros([this] { cur()->recordNew(); }));
    f->addSeparator();
    act(f, QStringLiteral("Import… (Keyrondo, Synapse, iCUE, TinyTask)"), seq("Ctrl+O"), onMacros([this] { cur()->importFiles(); }));
    act(f, QStringLiteral("Import from Logitech G HUB"), {}, onMacros([this] { cur()->importGHub(); }));
    act(f, QStringLiteral("Export…"), seq("Ctrl+Shift+E"), onMacros([this] { cur()->exportMacros(); }));
    act(f, QStringLiteral("Export as AutoHotkey script…"), {}, onMacros([this] { cur()->exportAhk(); }));
    act(f, QStringLiteral("Make a desktop shortcut"), {}, onMacros([this] { cur()->makeShortcut(); }));
    act(f, QStringLiteral("Earlier versions…"), {}, onMacros([this] { cur()->restoreVersion(); }));
    act(f, QStringLiteral("Write documentation…"), {}, onMacros([this] { cur()->exportDocument(); }));
    f->addSeparator();
    act(f, QStringLiteral("Settings…"), seq("Ctrl+,"), [this] { SettingsDialog(&m_ctx, this).exec(); });
    QAction *withWindows = act(f, QStringLiteral("Start with Windows"), {}, [] { Win::setStartWithWindows(!Win::startWithWindows()); }, true);
    withWindows->setToolTip(QStringLiteral("Keyrondo starts when you sign in to Windows, in the notification area, so its hotkeys always work"));
    connect(f, &QMenu::aboutToShow, withWindows, [withWindows] { withWindows->setChecked(Win::startWithWindows()); });  // as Windows has it now
    connect(m_mainMenu, &QMenu::aboutToShow, withWindows, [withWindows] { withWindows->setChecked(Win::startWithWindows()); });
    act(f, QStringLiteral("Customise…"), seq("Ctrl+K"), [this] { showCustom(); });
    act(f, QStringLiteral("Accessibility…"), seq("Ctrl+U"), [this] { showAccess(); });
    if (!Win::selfElevated())
        act(f, QStringLiteral("Restart as administrator"), {}, [this] {
            m_lib->save();
            const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
            const QString d = qApp->property("dataArg").toString(), args = QStringLiteral("--replace") + (d.isEmpty() ? QString() : QStringLiteral(" --data \"%1\"").arg(d));
            if (reinterpret_cast<qintptr>(ShellExecuteW(nullptr, L"runas", reinterpret_cast<const wchar_t *>(exe.utf16()), reinterpret_cast<const wchar_t *>(args.utf16()), nullptr, SW_SHOWNORMAL)) > 32) quit();
        });
    f->addSeparator();
    act(f, QStringLiteral("Quit"), seq("Ctrl+Q"), [this] { quit(); });

    QMenu *e = topMenu(QStringLiteral("&Edit"));
    auto *undo = m_undo.createUndoAction(this, QStringLiteral("Undo"));
    undo->setShortcut(QKeySequence::Undo);
    auto *redo = m_undo.createRedoAction(this, QStringLiteral("Redo"));
    redo->setShortcuts({QKeySequence(QStringLiteral("Ctrl+Y")), QKeySequence(QStringLiteral("Ctrl+Shift+Z"))});
    e->addAction(undo);
    e->addAction(redo);
    addActions({undo, redo});
    e->addSeparator();
    act(e, QStringLiteral("Insert action…"), seq("Ctrl+I"), onMacros([this] { cur()->showInsert(); }));
    act(e, QStringLiteral("Duplicate actions"), seq("Ctrl+D"), [this] {
        auto *l = cur()->list();
        const auto r = l->rows();
        Actions a;
        for (const int i : r) {
            Action x = l->doc()->actions()[i];
            x.uid = Action::nextUid();
            a.append(x);
        }
        if (!a.isEmpty()) l->doc()->insert(r.last() + 1, a, QStringLiteral("Duplicate"));
    });
    act(e, QStringLiteral("Turn actions on / off"), seq("Ctrl+/"), [this] { cur()->doc()->toggle(cur()->list()->rows()); });
    e->addSeparator();
    act(e, QStringLiteral("Find macro"), seq("Ctrl+F"), onMacros([this] { cur()->focusSearch(); }));
    act(e, QStringLiteral("Rename, triggers, playback"), seq("F2"), onMacros([this] { cur()->inspector()->showMacro(); }));
    act(e, QStringLiteral("Duplicate macro"), {}, onMacros([this] { cur()->duplicate(); }));
    act(e, QStringLiteral("Delete macro…"), {}, onMacros([this] { cur()->removeMacro(); }));

    QMenu *m = m_macroMenu = topMenu(QStringLiteral("&Macro"));
    act(m, QStringLiteral("Play"), seq("F5"), onMacros([this] { cur()->play(); }));
    act(m, QStringLiteral("Pause / go on"), seq("F6"), onMacros([this] { cur()->pause(); }));
    act(m, QStringLiteral("Stop"), seq("Shift+F5"), onMacros([this] { cur()->stop(); }));
    act(m, QStringLiteral("Run one action"), seq("F10"), onMacros([this] { cur()->stepOnce(); }));
    act(m, QStringLiteral("Play from the selected action"), seq("Ctrl+F5"), onMacros([this] {
        const auto r = cur()->list()->rows();
        cur()->play(r.isEmpty() ? 0 : r.first());
    }));
    act(m, QStringLiteral("Breakpoint"), seq("F9"), [this] {
        Actions a = cur()->doc()->actions();
        for (const int i : cur()->list()->rows()) a[i].bp = !a[i].bp;
        cur()->doc()->apply(QStringLiteral("Breakpoint"), a);
    });
    m->addSeparator();
    act(m, QStringLiteral("Record into this macro"), seq("Ctrl+R"), onMacros([this] { cur()->record(); }));
    act(m, QStringLiteral("Recording options…"), {}, [this] { cur()->recordOptions(); });
    m->addSeparator();
    act(m, QStringLiteral("Stop every macro"), seq("Ctrl+Shift+."), [this] { m_e->stopAll(); });
    m_suspendAct = act(m, QStringLiteral("Hotkeys, bindings and snippets off"), {}, [this] { m_e->setSuspended(!m_e->suspended()); }, true);
    m->addSeparator();
    m_gamesAct = act(m, QStringLiteral("Macros off in blocked games"), {}, [this] { m_lib->setSetting(QStringLiteral("blockGames"), m_gamesAct->isChecked()); }, true);
    m_gamesAct->setChecked(m_lib->blockGames());
    act(m, QStringLiteral("Blocked games…"), seq("Ctrl+B"), [this] { showGames(); });
    m->addSeparator();
    act(m, QStringLiteral("Speed of this PC…"), {}, [this] { showSpeed(false); });
    act(m, QStringLiteral("Speed of games…"), seq("Ctrl+G"), [this] { showGameSpeeds(); });

    QMenu *v = topMenu(QStringLiteral("&View"));
    act(v, QStringLiteral("Gaming\tAlt+1"), {}, [this] { setSide(false); });
    act(v, QStringLiteral("Automation\tAlt+2"), {}, [this] { setSide(true); });
    act(v, QStringLiteral("Assistance\tAlt+3"), {}, [this] { setAssistSide(); });
    v->addSeparator();
    for (const QString &k : Custom::standardPages()) {
        if (k == QLatin1String("flows")) v->addSeparator();
        act(v, Custom::pageName(k), {}, [this, k] { setPage(k); });
    }
    v->addSeparator();
    m_timelineAct = act(v, QStringLiteral("Timeline"), seq("Ctrl+T"), [this] { cur()->setTimelineVisible(m_timelineAct->isChecked()); }, true);
    act(v, QStringLiteral("Show the whole macro in the timeline"), {}, [this] { cur()->timeline()->fit(); });
    v->addSeparator();
    act(v, QStringLiteral("Keyboard and mouse check"), {}, [this] {
        setPage(5);
        m_devices->show(1);
    });
    act(v, QStringLiteral("Controller check"), {}, [this] {
        setPage(5);
        m_devices->show(2);
    });
    v->addSeparator();
    m_menuBarAct = act(v, QStringLiteral("Menu bar"), {}, [this] {
        showMenuBar(m_menuBarAct->isChecked());
        uiSettings(m_lib).setValue(QStringLiteral("menuBar"), m_menuBarAct->isChecked());
    }, true);

    QMenu *h = topMenu(QStringLiteral("&Help"));
    act(h, QStringLiteral("Find anything…"), seq("Ctrl+Shift+P"), [this] { findAnything(); });
    connect(new QShortcut(QKeySequence(Qt::Key_F1), this), &QShortcut::activated, this, &MainWindow::findAnything);
    act(h, QStringLiteral("Run a macro by name…"), {}, [this] { m_quick->open(); });
    auto about = [this] {
        QMessageBox::about(this, QStringLiteral("Keyrondo"), QStringLiteral("<b>Keyrondo %1</b><br>Macros for games, automation for everything else.<br><br>%2 actions, %3 triggers, %4 conditions.<br><br>Many online games forbid macros. Check the rules of a game before using one in it.<br><br>Free software under the GPL-3.0: <a href=\"https://github.com/Emmanuel-grams/keyrondo\">github.com/Emmanuel-grams/keyrondo</a>").arg(QStringLiteral(EG_VERSION)).arg(actionDefs().all().size() - 1).arg(triggerDefs().all().size()).arg(conditionDefs().all().size()));
    };
    act(h, QStringLiteral("What's new"), {}, [this] { WhatsNew({}, this).exec(); });
    act(h, QStringLiteral("Check for updates…"), {}, [this] { checkUpdates(); });
    h->addSeparator();
    act(h, QStringLiteral("Credits…"), {}, [this] { CreditsDialog(this).exec(); });
    act(h, QStringLiteral("About Keyrondo"), {}, about);
    connect(m_version, &QToolButton::clicked, this, [this] { checkUpdates(!m_update.version.isEmpty()); });  // "↑ Update to …" installs at once
    m_menuBtn->setMenu(m_mainMenu);
    m_menuBarAct->setChecked(uiSettings(m_lib).value(QStringLiteral("menuBar"), false).toBool());
    showMenuBar(m_menuBarAct->isChecked());
    qApp->installEventFilter(this);
}

void MainWindow::showSpeed(bool start) {
    if (m_measuring) return;
    m_measuring = true;
    SpeedDialog d(&m_ctx, start, this);
    d.exec();
    m_measuring = false;
    const SpeedProfile p = m_lib->speed();
    if (start && p.valid()) say(QStringLiteral("This PC: up to %1 inputs/s").arg(QLocale(QLocale::English).toString(p.rate)), 3000);
    if (start && !p.valid()) m_noMeasure = true;  // not again by itself today
}

void MainWindow::showGameSpeeds() {
    if (m_gameSpeeds) return;
    m_gameSpeeds = true;
    GameSpeedDialog d(&m_ctx, &m_gameTest, QApplication::activeModalWidget() ? QApplication::activeModalWidget() : this);
    d.choose(m_frontExe);
    d.exec();
    m_gameSpeeds = false;
}

// The hotkey, pressed in a game.
void MainWindow::scanFront() {
    if (m_gameTest.running()) return m_gameTest.cancel();
    GameScan s;
    s.window = Win::active();
    GameSpeedDialog::scanFrom(m_lib, Win::exeOf(s.window), &s);
    m_gameTest.start(s);
}

// A macro was set to maximum speed, and this PC hasn't been measured yet.
void MainWindow::maybeMeasure() {
    if (m_measuring || m_noMeasure || !m_lib->autoCap() || m_e->blocked() || !m_e->runs().isEmpty() || !isActiveWindow() || !m_e->hook().working()) return;
    const SpeedProfile p = m_lib->speed();
    if (p.valid() && p.machine == SpeedProfile::thisMachine()) return;
    showSpeed(true);
}

// ------------------------------------------------------------------------------------------------- updates
void MainWindow::updateBadge() {
    const bool up = !m_update.version.isEmpty();
    m_version->setVisible(up || Custom::status(m_lib, QStringLiteral("version")));
    m_version->setText(up ? QStringLiteral("↑ Update to %1").arg(m_update.version) : QStringLiteral("v" EG_VERSION "  ·  Check for updates"));
    m_version->setStyleSheet(up ? QStringLiteral("color: %1; font-weight: 600;").arg(Theme::ACCENT.name()) : QString());
    const QString tip = up ? QStringLiteral("Downloads Keyrondo %1 and installs it").arg(m_update.version) : QStringLiteral("Updates");
    m_version->setToolTip(tip);
    m_version->setAccessibleDescription(tip);
}

void MainWindow::checkUpdates(bool install) {
    if (m_updateDialog) {
        m_updateDialog->raise();
        m_updateDialog->activateWindow();
        if (install) m_updateDialog->installNow();
        return;
    }
    UpdateDialog::Hooks h;
    h.prepare = [this] {
        if (m_hud.busy()) m_hud.cancel();
        const int n = int(m_e->runs().size());
        if (n && QMessageBox::question(this, QStringLiteral("Update"), QStringLiteral("%1 running macros have to be stopped for the update. Go ahead?").arg(n)) != QMessageBox::Yes) return false;
        m_lib->save();
        return true;
    };
    h.updating = [this](bool on) {
        m_updating = on;
        if (on) {
            m_e->stopAll();
            m_lib->save();
        }
    };
    h.finish = [this] { quit(); };
    const bool hidden = !isVisible();
    h.restart = [hidden] {
        QStringList a;
        if (hidden) a << QStringLiteral("/TRAY=1");
        if (const QString d = qApp->property("dataArg").toString(); !d.isEmpty()) a << QStringLiteral("/DATA=") + QDir::toNativeSeparators(d);
        return a;
    };
    m_updateDialog = new UpdateDialog(m_lib, h, isVisible() ? this : nullptr);
    m_updateDialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(m_updateDialog, &UpdateDialog::found, this, [this](const UpdateInfo &i) {
        m_update = i;
        updateBadge();
    });
    if (install) m_updateDialog->installWhenFound();
    m_updateDialog->show();
    m_updateDialog->raise();  // from the notification area, while another program is in front
    m_updateDialog->activateWindow();
}

void MainWindow::autoCheck() {
    if (!m_lib->setting(QStringLiteral("updateAuto"), true).toBool() || m_e->blocked() || m_updateDialog || m_updater.busy()) return;
    // at the start, then once a day
    static bool first = true;
    const double last = m_lib->setting(QStringLiteral("updateLast"), 0).toDouble();
    if (!first && double(QDateTime::currentSecsSinceEpoch()) - last < 24 * 3600) return;
    first = false;
    m_updater.check(updateSource(m_lib));
}

// ------------------------------------------------------------------------------------------ accessibility
void MainWindow::showAccess() { AccessDialog(&m_ctx, this).exec(); }

void MainWindow::restart() {
    m_lib->save();
    QStringList a{QStringLiteral("--replace")};
    if (const QString d = qApp->property("dataArg").toString(); !d.isEmpty()) a << QStringLiteral("--data") << d;
    if (QProcess::startDetached(QCoreApplication::applicationFilePath(), a)) quit();
}

void MainWindow::cue(int hz, int ms) {
    if (!m_lib->setting(QStringLiteral("accSounds")).toBool() || Clock::us() - m_cueAt < 150000) return;
    m_cueAt = Clock::us();
    std::thread([hz, ms] { Beep(DWORD(hz), DWORD(ms)); }).detach();
}

// Everything that's shown on the screen comes through here.
void MainWindow::say(const QString &text, int ms, Cue c) {
    if (c == Start || c == End) {  // a macro that starts over and over doesn't have to say so every time
        if (Clock::us() - m_runSaid < 400000) return;
        m_runSaid = Clock::us();
    }
    if (c != None) cue(c == Start ? 660 : c == End ? 520 : 220, c == Fail ? 220 : 60);
    if (text.isEmpty()) return;
    m_osd.setLook(m_lib->setting(QStringLiteral("accOsdSize")).toString(), m_lib->setting(QStringLiteral("accOsdPos")).toString(), m_lib->setting(QStringLiteral("accOsdTime"), 1).toDouble(), m_lib->setting(QStringLiteral("osdFace")).toString(), m_lib->setting(QStringLiteral("osdOpacity"), 94).toInt());
    m_osd.showText(text, ms);
    if (!m_lib->setting(QStringLiteral("accSpeak")).toBool()) return;
    if (m_voice) *m_voice = true;
    m_voice = std::make_shared<std::atomic<bool>>(false);
    std::thread([text, stop = m_voice, rate = m_lib->setting(QStringLiteral("accSpeakRate")).toInt()] { Win::speak(text, rate, stop.get()); }).detach();
}

void MainWindow::showGames() {
    GamesDialog d(&m_ctx, this);
    d.exec();
}

void MainWindow::buildTray() {
    m_tray = new QSystemTrayIcon(Theme::appIcon(), this);
    m_trayMenu = new QMenu(this);
    connect(m_trayMenu, &QMenu::aboutToShow, this, [this] {
        m_trayMenu->clear();
        m_trayMenu->addAction(QStringLiteral("Open Keyrondo"), this, &MainWindow::bringUp);
        m_trayMenu->addSeparator();
        QMenu *run = m_trayMenu->addMenu(QStringLiteral("Run"));
        QVector<const Macro *> ms;
        const QString sort = m_lib->setting(QStringLiteral("custTraySort")).toString();
        for (const Macro &m : std::as_const(m_lib->macros))
            if (sort != QLatin1String("only") || m.favourite) ms.append(&m);
        std::sort(ms.begin(), ms.end(), [&](const Macro *a, const Macro *b) {
            if (sort == QLatin1String("name") || sort == QLatin1String("only")) return a->name.compare(b->name, Qt::CaseInsensitive) < 0;
            if (sort != QLatin1String("recent") && a->favourite != b->favourite) return a->favourite;
            return a->lastRun > b->lastRun;
        });
        for (const Macro *m : ms.mid(0, qBound(1, m_lib->setting(QStringLiteral("custTrayRuns"), 20).toInt(), 100)))
            run->addAction(m->name, this, [this, id = m->id] {
                QTimer::singleShot(400, this, [this, id] {
                    Engine::Opts o;
                    o.source = QStringLiteral("notification area");
                    m_e->startMacro(id, o);
                });
            });
        run->setEnabled(!ms.isEmpty());
        m_trayMenu->addAction(QStringLiteral("Record a new macro"), this, [this] { m_macros->recordNew(); });
        m_trayMenu->addAction(QStringLiteral("Stop every macro"), m_e, &Engine::stopAll);
        QAction *s = m_trayMenu->addAction(QStringLiteral("Hotkeys on"), this, [this] { m_e->setSuspended(!m_e->suspended()); });
        s->setCheckable(true);
        s->setChecked(!m_e->suspended() && !m_e->blocked());
        s->setEnabled(!m_e->blocked());
        if (m_e->blocked()) s->setText(QStringLiteral("Off: %1 is running").arg(m_e->blockedBy()));
        QAction *g = m_trayMenu->addAction(QStringLiteral("Macros off in blocked games"), this, [this] { m_lib->setSetting(QStringLiteral("blockGames"), !m_lib->blockGames()); });
        g->setCheckable(true);
        g->setChecked(m_lib->blockGames());
        QMenu *pr = m_trayMenu->addMenu(QStringLiteral("Profile"));
        pr->addAction(QStringLiteral("Automatic"), this, [this] { m_e->forceProfile({}); });
        for (const Profile &p : std::as_const(m_lib->profiles)) {
            QAction *a = pr->addAction(p.name, this, [this, id = p.id] { m_e->forceProfile(id); });
            a->setCheckable(true);
            a->setChecked(p.id == m_e->profileId());
        }
        m_trayMenu->addSeparator();
        QAction *ww = m_trayMenu->addAction(QStringLiteral("Start with Windows"), this, [] { Win::setStartWithWindows(!Win::startWithWindows()); });
        ww->setCheckable(true);
        ww->setChecked(Win::startWithWindows());
        if (!m_update.version.isEmpty()) m_trayMenu->addAction(QStringLiteral("Update to %1").arg(m_update.version), this, [this] { checkUpdates(true); });
        m_trayMenu->addAction(QStringLiteral("Quit"), this, &MainWindow::quit);
    });
    m_trayMenu->addAction(QStringLiteral("Open Keyrondo"));
    m_tray->setContextMenu(m_trayMenu);
    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::DoubleClick) return bringUp();
        if (r != QSystemTrayIcon::Trigger) return;
        const QString what = m_lib->setting(QStringLiteral("custTray")).toString();
        if (what == QLatin1String("hotkeys")) {
            m_e->setSuspended(!m_e->suspended());
            say(m_e->suspended() ? QStringLiteral("Hotkeys off") : QStringLiteral("Hotkeys on"), 1200);
        } else if (what == QLatin1String("quick")) m_quick->open();
        else if (what == QLatin1String("record")) m_macros->recordNew();
        else if (what == QLatin1String("stop")) m_e->stopAll();
        else bringUp();
    });
    m_tray->show();
}

void MainWindow::setPage(int i) {
    if (i < 0) return;
    const QString key = Custom::allPages().value(i), side = Custom::pageSide(key);
    if (side == QLatin1String("assist")) {
        if (!m_assist) {
            m_lastAssist = i;
            setAssistSide();
        }
    } else if (m_assist && !Custom::onSide(key, QStringLiteral("assist"))) {
        m_last[side == QLatin1String("auto")] = i;
        setSide(side == QLatin1String("auto"));
    } else if (!m_assist && !side.isEmpty() && (side == QLatin1String("auto")) != m_auto) {
        m_last[side == QLatin1String("auto")] = i;
        setSide(!m_auto);
        if (m_auto != (side == QLatin1String("auto"))) return;  // only one side is wanted
    }
    for (int k = 0; k < m_tabs->count(); ++k)
        if (pageAt(k) == i) {
            m_tabs->setTabVisible(k, true);
            m_tabs->setCurrentIndex(k);
            return;
        }
}

void MainWindow::showCustom() { CustomDialog(&m_ctx, this).exec(); }

// What can be shown another way, at once.
void MainWindow::applyCustom() {
    const QStringList shown = Custom::pages(m_lib);
    QStringList off;
    for (const QString &k : Custom::statusItems())
        if (!Custom::status(m_lib, k)) off << k;
    const bool top = m_lib->setting(QStringLiteral("custTop")).toBool();
    const QString only = m_lib->setting(QStringLiteral("custSides")).toString();
    const QString now = shown.join(QLatin1Char(',')) + QLatin1Char('|') + off.join(QLatin1Char(',')) + QLatin1Char('|') + only + QLatin1Char('|') + QString::number(top);
    if (now == m_custom) return;
    const bool topWas = m_custom.endsWith(QLatin1Char('1'));
    m_custom = now;
    orderTabs();
    if (!only.isEmpty()) setSide(only == QLatin1String("auto"));
    m_gameBtn->parentWidget()->setVisible(only.isEmpty());
    emit m_tabs->currentChanged(m_tabs->currentIndex());
    m_front->setVisible(Custom::status(m_lib, QStringLiteral("front")));
    m_profileBtn->setVisible(Custom::status(m_lib, QStringLiteral("profile")));
    m_stateBtn->setVisible(Custom::status(m_lib, QStringLiteral("state")));
    updateBadge();
    if (top != topWas && m_tray) SetWindowPos(reinterpret_cast<HWND>(winId()), top ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    state();
}

void MainWindow::showEvent(QShowEvent *e) {
    QMainWindow::showEvent(e);
    if (!m_framed) applyFrame();
    if (m_intro) {
        m_intro = false;
        if (m_lib->setting(QStringLiteral("intro"), true).toBool()) intro();
    }
    // after an update: what's new, once, when the opening has ended; also when Keyrondo started in the notification area
    if (m_newsLooked) return;
    m_newsLooked = true;
    QSettings s = uiSettings(m_lib);
    if (const QString since = WhatsNew::due(s); !since.isEmpty()) {
        const auto show = [this, since] {
            auto *d = new WhatsNew(since, this);
            d->setAttribute(Qt::WA_DeleteOnClose);
            d->open();
        };
        if (Motion::Stage *st = Motion::Stage::on(this)) connect(st, &QObject::destroyed, this, show);
        else QTimer::singleShot(0, this, show);
    }
}

// Keyrondo's icon comes together and its name appears, then the window opens from a beam of light (Motion::welcome).
// The window is all there underneath, and a key or a click ends it.
void MainWindow::intro() { Motion::welcome(this, QStringLiteral("Keyrondo")); }

void MainWindow::bringUp() {
    isMinimized() ? showNormal() : show();
    raise();
    activateWindow();
    Win::activate(Win::Hwnd(winId()));
}

void MainWindow::state() {
    if (m_assistState) {
        Assistant *as = m_e->assistant();
        m_assistState->setVisible(as->on());
        m_assistState->setIcon(Theme::icon(QStringLiteral("shield"), 14, as->active() ? Theme::ACCENT : Theme::TEXT_DIM));
        m_assistState->setText(as->active() ? QStringLiteral("Assistance: %1").arg(as->profileName()) : QStringLiteral("Assistance on, resting"));
        m_assistState->setToolTip(as->state());
    }
    const bool off = m_e->suspended();
    m_stateBtn->setIcon(Theme::icon(off ? QStringLiteral("pause") : QStringLiteral("check"), 14, off ? Theme::ERROR_ : Theme::GOOD));
    m_stateBtn->setText(off ? QStringLiteral("Hotkeys off") : QStringLiteral("Hotkeys on"));
    if (m_e->blocked()) {
        m_stateBtn->setIcon(Theme::icon(QStringLiteral("game"), 14, Theme::ACCENT));
        m_stateBtn->setText(QStringLiteral("Off: %1 is running").arg(m_e->blockedBy()));
    }
    m_stateBtn->setToolTip(m_e->blocked() ? QStringLiteral("It's one of the blocked games. Click to change the list") : QStringLiteral("Turn hotkeys, bindings and text snippets on or off"));
    m_suspendAct->setChecked(off);
    const int n = int(m_e->runs().size());
    m_runBtn->setVisible(n > 0 && Custom::status(m_lib, QStringLiteral("running")));
    m_runBtn->setIcon(Theme::icon(QStringLiteral("stop"), 13, Theme::PLAYHEAD));
    m_runBtn->setText(QStringLiteral("%1 running").arg(n));
    const QString layer = m_e->layer() ? QStringLiteral(" · ") + m_e->layerName() : QString();
    m_profileBtn->setIcon(Theme::icon(QStringLiteral("profile"), 14, m_e->forcedProfile().isEmpty() ? Theme::TEXT_DIM : Theme::ACCENT));
    m_profileBtn->setText(m_e->profileName() + layer);
    if (m_tray) m_tray->setToolTip(QStringLiteral("Keyrondo\n%1 · %2").arg(m_e->blocked() ? QStringLiteral("off: %1 is running").arg(m_e->blockedBy()) : off ? QStringLiteral("hotkeys off") : QStringLiteral("hotkeys on"), m_e->profileName()));
}

void MainWindow::show_(const QJsonObject &r) {
    const QString k = r.value("kind").toString();
    if (k == QLatin1String("progress")) m_progress->say(r);
    else if (k == QLatin1String("table")) {
        auto *d = new TableDialog(r.value("title").toString(), Table::fromCsv(r.value("csv").toString(), QStringLiteral(","), true), isVisible() ? this : nullptr);
        d->setAttribute(Qt::WA_DeleteOnClose);
        d->show();
    } else if (k == QLatin1String("osd")) say(r.value("text").toString(), int(r.value("ms").toDouble(2000)));
    // not from the tests' window, which has no tray icon: they would show it on the real screen
    else if (k == QLatin1String("notify") && m_tray) Notice::post(r.value("title").toString(), r.value("text").toString(), [this] { bringUp(); });
    else if (k == QLatin1String("said")) {
        if (m_lib->setting(QStringLiteral("accShowSounds")).toBool()) m_osd.showText(QStringLiteral("“%1”").arg(r.value("text").toString()), 3000);
    } else if (k == QLatin1String("sound")) {
        const QString w = r.value("what").toString();
        if (m_lib->setting(QStringLiteral("accShowSounds")).toBool())
            m_osd.showText(QStringLiteral("♪  ") + (w == QLatin1String("file") ? QFileInfo(r.value("path").toString()).fileName() : w == QLatin1String("beep") ? QStringLiteral("Beep") : w == QLatin1String("error") ? QStringLiteral("Windows: error") : QStringLiteral("Windows: information")), 1500);
        if (w == QLatin1String("beep")) {
            const int hz = r.value("hz").toInt(800), ms = r.value("ms").toInt(150);
            std::thread([hz, ms] { Beep(DWORD(hz), DWORD(ms)); }).detach();
        } else if (w == QLatin1String("file")) PlaySoundW(reinterpret_cast<const wchar_t *>(r.value("path").toString().utf16()), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
        else MessageBeep(w == QLatin1String("error") ? MB_ICONERROR : MB_ICONINFORMATION);
    }
}

void MainWindow::checkElevation(const QString &exe) {
    if (Win::selfElevated()) return;
    const bool up = Win::elevated(Win::info(Win::active()).pid);
    m_front->setText(up ? QStringLiteral("%1 runs as administrator: macros can't reach it").arg(exe) : exe);
    m_front->setStyleSheet(up ? QStringLiteral("color: %1;").arg(Theme::ERROR_.name()) : QString());
}

void MainWindow::command(const QStringList &args) {
    bool shown = false;
    for (int i = 0; i < args.size(); ++i) {
        const QString &a = args[i];
        if ((a == QLatin1String("--run") || a == QLatin1String("--stop")) && i + 1 < args.size()) {
            const QString id = args[++i];
            const auto p = m_e->program(id);
            shown = true;
            if (!p) say(QStringLiteral("There is no macro “%1”").arg(id), 3000);
            else if (a == QLatin1String("--stop")) m_e->stopMacro(p->macroId);
            else {
                Engine::Opts o;
                o.source = QStringLiteral("command line");
                m_e->startMacro(p->macroId, o);
            }
        } else if (a == QLatin1String("--check-updates") || a == QLatin1String("--update")) {
            checkUpdates(a == QLatin1String("--update"));
            shown = true;
        } else if (a == QLatin1String("--stop-all")) m_e->stopAll(), shown = true;
        else if (a == QLatin1String("--suspend")) m_e->setSuspended(true), shown = true;
        else if (a == QLatin1String("--resume")) m_e->setSuspended(false), shown = true;
        else if (a == QLatin1String("--record")) m_macros->recordNew(), shown = true;
        else if (a == QLatin1String("--profile") && i + 1 < args.size()) {
            const QString n = args[++i];
            shown = true;
            for (const Profile &p : std::as_const(m_lib->profiles))
                if (p.name.compare(n, Qt::CaseInsensitive) == 0) {
                    m_e->forceProfile(p.id);
                    break;
                }
        } else if (a == QLatin1String("--measure")) {
            shown = true;
            QTimer::singleShot(0, this, [this] { showSpeed(true); });
        } else if (a == QLatin1String("--scan-game")) {  // the one in front
            shown = true;
            scanFront();
        } else if (a == QLatin1String("--quit")) {
            quit();
            return;
        } else if (a == QLatin1String("--tray")) shown = true;
        else if (!a.startsWith(QLatin1String("--")) && QFileInfo::exists(a)) {
            bringUp();
            take({a});
            shown = true;
        }
    }
    if (!shown) bringUp();
}

// The top row is the title bar. Windows keeps the window's frame, shadow, rounded corners, snapping and animations, and
// gives the caption's room to the window (as in Freepad): the client area reaches up over it. Maximised, the window reaches
// a little beyond the screen's top edge, and the pad keeps the row inside.
void MainWindow::applyFrame() {
    auto *nw = windowHandle() ? windowHandle()->nativeInterface<QNativeInterface::Private::QWindowsWindow>() : nullptr;
    if (!nw) return;
    const UINT dpi = GetDpiForWindow(reinterpret_cast<HWND>(winId()));
    RECT r{};
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    const QMargins want(0, int(r.top), 0, 0);  // r.top is negative: the caption and the edge above it
    if (nw->customMargins() != want) {
        // Qt makes the window bigger or smaller by the difference: wanted the first time only, when what is inside
        // keeps its size; later the window keeps its place and size (another screen's DPI, for example)
        m_keepRect = m_framed;
        nw->setCustomMargins(want);
        m_keepRect = false;
    }
    m_framed = true;
    const int beyond = isMaximized() ? qRound((-r.top - GetSystemMetricsForDpi(SM_CYCAPTION, dpi)) / devicePixelRatioF()) : 0;
    m_topPad->setFixedHeight(qMax(0, beyond));
    m_max->setMaximized(isMaximized());
}

bool MainWindow::isCaption(const QPoint &local) const {
    QWidget *c = childAt(local);
    if (c == m_title || c == m_topRow || c == m_topPad) return true;
    if (c == m_tabs || c == m_tabLine) return m_tabs->tabAt(m_tabs->mapFrom(this, local)) < 0;  // beside the tabs
    return false;
}

bool MainWindow::nativeEvent(const QByteArray &type, void *message, qintptr *result) {
    const MSG *m = static_cast<MSG *>(message);
    if (m->message == WM_SETTINGCHANGE && m->wParam == SPI_SETSTICKYKEYS) m_e->rebuild();
    switch (m->message) {
    case WM_NCHITTEST: {  // what Windows does with the pointer here: move the window, size it, show its snap layouts
        if (!m_framed || isFullScreen()) break;
        POINT at{GET_X_LPARAM(m->lParam), GET_Y_LPARAM(m->lParam)};
        ScreenToClient(m->hwnd, &at);
        const QPoint local = (QPointF(at.x, at.y) / devicePixelRatioF()).toPoint();
        if (!rect().contains(local)) break;  // the other edges are Windows' own
        if (!isMaximized() && local.y() < 5) {
            *result = local.x() < 10 ? HTTOPLEFT : local.x() >= width() - 10 ? HTTOPRIGHT : HTTOP;
            return true;
        }
        if (m_max->isVisible() && QRect(m_max->mapTo(this, QPoint()), m_max->size()).contains(local)) {
            *result = HTMAXBUTTON;  // Windows 11 shows its snap layouts for it
            return true;
        }
        if (isCaption(local)) {
            *result = HTCAPTION;
            return true;
        }
        break;
    }
    case WM_NCMOUSEMOVE: m_max->setHot(m->wParam == HTMAXBUTTON); break;
    case WM_NCMOUSELEAVE:
    case WM_MOUSEMOVE: m_max->setHot(false); break;
    case WM_NCLBUTTONDOWN:
        if (m->wParam == HTMAXBUTTON) {
            m_max->setDown(true);
            *result = 0;
            return true;
        }
        break;
    case WM_NCLBUTTONUP:
        if (m->wParam == HTMAXBUTTON) {
            m_max->setDown(false);
            m_max->setHot(false);
            isMaximized() ? showNormal() : showMaximized();
            *result = 0;
            return true;
        }
        break;
    case WM_WINDOWPOSCHANGING:
        if (m_keepRect) reinterpret_cast<WINDOWPOS *>(m->lParam)->flags |= SWP_NOSIZE | SWP_NOMOVE;
        break;
    case WM_DPICHANGED: QTimer::singleShot(0, this, &MainWindow::applyFrame); break;
    default: break;
    }
    return QMainWindow::nativeEvent(type, message, result);
}

void MainWindow::closeEvent(QCloseEvent *e) {
    QSettings s = uiSettings(m_lib);
    s.setValue(QStringLiteral("geometry"), saveGeometry());
    s.setValue(QStringLiteral("page"), Custom::allPages().value(pageAt(m_tabs->currentIndex())));
    s.setValue(QStringLiteral("auto"), m_auto);
    s.setValue(QStringLiteral("assist"), m_assist);
    m_macros->saveUi(s);
    m_flows->saveUi(s);
    if (!m_quitting && !m_updating && m_tray && m_lib->setting(QStringLiteral("closeToTray"), true).toBool()) {
        e->ignore();
        hide();
        if (!m_lib->setting(QStringLiteral("toldTray")).toBool()) {
            m_lib->setSetting(QStringLiteral("toldTray"), true);
            Notice::post(QStringLiteral("Keyrondo is still running"), QStringLiteral("Its icon is in the notification area. Quit with File > Quit."), [this] { bringUp(); });
        }
        return;
    }
    e->accept();
    m_quitting = true;
    m_lib->save();
    QCoreApplication::quit();
}

void MainWindow::quit() {
    m_quitting = true;
    if (m_hud.busy()) m_hud.cancel();
    close();
    QCoreApplication::quit();
}

void MainWindow::changeEvent(QEvent *e) {
    QMainWindow::changeEvent(e);
    if (e->type() == QEvent::ActivationChange) {
        if (isActiveWindow()) QApplication::setWindowIcon(Theme::appIcon());
        // the title and the window's buttons are dimmer while another window is in front, as Windows' are
        if (m_title->property("dim").toBool() == isActiveWindow()) {
            m_title->setProperty("dim", !isActiveWindow());
            m_title->style()->unpolish(m_title);
            m_title->style()->polish(m_title);
        }
        for (CaptionButton *x : {m_min, m_max, m_close}) x->setDim(!isActiveWindow());
    } else if (e->type() == QEvent::WindowStateChange && m_framed) {
        applyFrame();
        QTimer::singleShot(0, this, &MainWindow::applyFrame);  // Windows has the last word on the size
    }
}

void MainWindow::dragEnterEvent(QDragEnterEvent *e) {
    if (e->mimeData()->hasUrls()) e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *e) {
    QStringList files;
    for (const QUrl &u : e->mimeData()->urls())
        if (u.isLocalFile()) files << u.toLocalFile();
    if (!files.isEmpty()) take(files);
}

// Files that were dropped here or opened with Keyrondo: scripts go to the scripts, the rest to the macros and flows.
void MainWindow::take(const QStringList &files) {
    static const QStringList kinds{QStringLiteral("ahk"), QStringLiteral("ps1"), QStringLiteral("py"), QStringLiteral("cmd"), QStringLiteral("bat"), QStringLiteral("vbs"), QStringLiteral("js"), QStringLiteral("mjs")};
    QStringList scripts, rest;
    for (const QString &f : files) (kinds.contains(QFileInfo(f).suffix().toLower()) ? scripts : rest) << f;
    if (!scripts.isEmpty()) {
        setPage(QStringLiteral("scripts"));
        m_scripts->importFiles(scripts);
    }
    if (!rest.isEmpty()) {
        setPage(m_auto ? QStringLiteral("flows") : QStringLiteral("macros"));
        cur()->importFiles(rest);
    }
}
