#pragma once
#include <QLabel>
#include <QMainWindow>
#include <atomic>
#include <memory>
#include <QPointer>
#include <QStackedWidget>
#include <QSystemTrayIcon>
#include <QTabBar>
#include <QShortcut>
#include <QToolButton>
#include <QUndoGroup>

#include "engine/gametest.h"
#include "engine/engine.h"
#include "engine/recorder.h"
#include "ui/framehud.h"
#include "ui/assistpages.h"
#include "ui/autopages.h"
#include "ui/glide.h"
#include "ui/bindpage.h"
#include "ui/devicepage.h"
#include "ui/macropage.h"
#include "ui/motion.h"
#include "ui/widgets.h"
#include "ui/pages.h"
#include "ui/palette.h"
#include "ui/tools.h"
#include "ui/popups.h"
#include "ui/updatedialog.h"

class QMenuBar;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(Library *lib, Engine *engine, bool tray);
    ~MainWindow() override;
    void command(const QStringList &args);   // from the command line, also of a second start
    void setPage(int i);
    void setPage(const QString &key);
    void setSide(bool automation);
    void setAssistSide();
    bool automation() const { return m_auto && !m_assist; }
    bool assisting() const { return m_assist; }
    AssistOverview *assistOverview() const { return m_aOver; }
    AssistFeatures *assistPage(const QString &cat) const { return cat == QLatin1String("mouse") ? m_aMouse : cat == QLatin1String("pad") ? m_aPad : m_aKeys; }
    AssistTry *assistTry() const { return m_aTry; }
    AssistProfiles *assistProfiles() const { return m_aProf; }
    AssistModel *assistModel() const { return m_assistModel; }
    MacroPage *flows() const { return m_flows; }
    RecipePage *recipePage() const { return m_recipes; }
    RecipePage *readyPage() const { return m_ready; }
    ScriptPage *scriptPage() const { return m_scripts; }
    DataPage *dataPage() const { return m_data; }
    RunsPage *runsPage() const { return m_runsPage; }
    MacroPage *macros() const { return m_macros; }
    BindPage *bindings() const { return m_bind; }
    DevicesPage *devices() const { return m_devices; }
    void bringUp();

protected:
    void closeEvent(QCloseEvent *e) override;
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override;
    void changeEvent(QEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    QAction *act(QMenu *m, const QString &text, const QKeySequence &key, const std::function<void()> &fn, bool checkable = false);
    void buildMenus();
    void showGames();
    void showAccess();
    void showCustom();
    void applyCustom();
    int pageAt(int tab) const { return m_tabs->tabData(tab).toInt(); }
    QString keyAt(int tab) const;
    void showTabs();
    void orderTabs();
    MacroPage *cur() const { return m_auto ? m_flows : m_macros; }   // the macros or the flows
    void take(const QStringList &files);
    void openMacro(const QString &id);           // on the side it belongs to
    void restart();
    enum Cue { None, Start, End, Fail };
    void say(const QString &text, int ms, Cue cue = None);
    void cue(int hz, int ms);
    void showSpeed(bool start);
    void maybeMeasure();
    void showGameSpeeds();
    void scanFront();
    void checkUpdates(bool install = false);
    void autoCheck();
    void updateBadge();
    void buildTray();
    void state();
    void show_(const QJsonObject &r);
    void checkElevation(const QString &exe);
    void quit();

    Library *m_lib;
    Engine *m_e;
    FormContext m_ctx, m_autoCtx;
    Recorder m_rec;
    RecordHud m_hud;
    QTabBar *m_tabs;
    QStackedWidget *m_pages;
    MacroPage *m_macros, *m_flows;
    RecipePage *m_recipes, *m_ready;
    QStringList m_tips;              // of the tabs, without their keys
    ScriptPage *m_scripts;
    DataPage *m_data;
    RunsPage *m_runsPage;
    ProgressBox *m_progress;
    QPushButton *m_gameBtn, *m_autoBtn, *m_assistBtn;
    bool m_auto = false, m_assist = false;
    int m_lastAssist = 12;
    QString sideKey() const { return m_assist ? QStringLiteral("assist") : m_auto ? QStringLiteral("auto") : QStringLiteral("game"); }
    AssistModel *m_assistModel;
    AssistOverview *m_aOver;
    AssistFeatures *m_aKeys, *m_aMouse, *m_aPad;
    AssistTry *m_aTry;
    AssistProfiles *m_aProf;
    GlideOverlay *m_glide;
    QToolButton *m_assistState = nullptr;
    int m_last[2] = {0, 6};                      // the page that was looked at on each side
    QUndoGroup m_undo;
    QMenu *m_macroMenu = nullptr;
    BindPage *m_bind;
    TextPage *m_text;
    ToolsPage *m_tools;
    DevicesPage *m_devices;
    ActivityPage *m_activity;
    QToolButton *m_stateBtn, *m_profileBtn, *m_runBtn, *m_version;
    QLabel *m_front;
    QSystemTrayIcon *m_tray = nullptr;
    QMenu *m_trayMenu = nullptr;
    QuickRun *m_quick;
    Osd m_osd;
    bool m_quitting = false, m_told = false, m_updating = false, m_measuring = false, m_noMeasure = false;
    std::shared_ptr<std::atomic<bool>> m_voice;  // stops what is being said
    qint64 m_cueAt = 0, m_runSaid = 0;
    GameTest m_gameTest;
    FrameHud m_frameHud;
    QString m_frontExe;                          // the last program in front that isn't this one
    bool m_gameSpeeds = false;
    QString m_custom;                            // what was applied
    Updater m_updater;
    UpdateInfo m_update;
    QPointer<UpdateDialog> m_updateDialog;
    QTimer m_updateTimer;
    QAction *m_suspendAct = nullptr, *m_timelineAct = nullptr, *m_gamesAct = nullptr, *m_menuBarAct = nullptr;
    QMenu *topMenu(const QString &title);        // in the menu bar and behind ☰
    void showMenuBar(bool on);
    // The top row is the title bar: Windows' caption is gone, its frame, shadow and snapping stay (applyFrame)
    void applyFrame();
    bool isCaption(const QPoint &local) const;   // what drags the window: the title, the row's empty parts
    QWidget *m_topRow = nullptr, *m_topPad = nullptr;  // the pad: a maximised window reaches a little beyond the screen
    QLabel *m_title = nullptr;
    class CaptionButton *m_min = nullptr, *m_max = nullptr, *m_close = nullptr;
    QMenuBar *m_bar = nullptr;                   // under the top row; never QMainWindow's, which would sit above it
    bool m_framed = false, m_keepRect = false;
    QToolButton *m_menuBtn = nullptr;
    QMenu *m_mainMenu = nullptr;
    QList<QShortcut *> m_menuKeys;               // Alt+F and the others, while the menu bar is hidden
    bool m_altAlone = false;
    Motion::Way m_way = Motion::Way::Up;         // how the next page comes
    Motion::TabLine *m_tabLine = nullptr;
    Toast *m_toast = nullptr;
    CommandPalette *m_palette = nullptr;
    std::unique_ptr<class GestureTrail> m_trail;  // the line of a mouse gesture on the screen
    bool m_intro = false;
    bool m_newsLooked = false;                   // whether "What's new" is due was looked at, the first time the window showed
public:
    Toast *toast() const { return m_toast; }
    QMenuBar *bar() const { return m_bar; }
    CommandPalette *palette() const { return m_palette; }
    GestureTrail *trail() const { return m_trail.get(); }
    void findAnything();                         // Ctrl+Shift+P, F1
    QVector<PaletteItem> paletteItems();
    // a fresh start: the first time the window shows, its parts come up one after the other
    void setIntro(bool on) { m_intro = on; }
    void intro();

protected:
    void showEvent(QShowEvent *e) override;
};
