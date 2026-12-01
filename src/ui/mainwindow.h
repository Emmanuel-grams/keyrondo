#pragma once
#include <QLabel>
#include <QMainWindow>
#include <atomic>
#include <memory>
#include <QPointer>
#include <QStackedWidget>
#include <QSystemTrayIcon>
#include <QTabBar>
#include <QToolButton>
#include <QUndoGroup>

#include "engine/gametest.h"
#include "engine/engine.h"
#include "engine/recorder.h"
#include "ui/framehud.h"
#include "ui/autopages.h"
#include "ui/bindpage.h"
#include "ui/devicepage.h"
#include "ui/macropage.h"
#include "ui/pages.h"
#include "ui/popups.h"
#include "ui/updatedialog.h"

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(Library *lib, Engine *engine, bool tray);
    ~MainWindow() override;
    void command(const QStringList &args);   // from the command line, also of a second start
    void setPage(int i);
    void setPage(const QString &key);
    void setSide(bool automation);
    bool automation() const { return m_auto; }
    MacroPage *flows() const { return m_flows; }
    RecipePage *recipePage() const { return m_recipes; }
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
    RecipePage *m_recipes;
    ScriptPage *m_scripts;
    DataPage *m_data;
    RunsPage *m_runsPage;
    ProgressBox *m_progress;
    QPushButton *m_gameBtn, *m_autoBtn;
    bool m_auto = false;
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
    QAction *m_suspendAct = nullptr, *m_timelineAct = nullptr, *m_gamesAct = nullptr;
};
