// The main page: library, editor, inspector and timeline.
#pragma once
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QWidget>

#include "ui/actionlist.h"
#include "ui/inspector.h"
#include "ui/popups.h"
#include "ui/timeline.h"

class RunPanel;

// One for macros, and one for the flows of the Automation side ("auto").
class MacroPage : public QWidget {
    Q_OBJECT
public:
    MacroPage(FormContext *c, RecordHud *hud, const QString &side = {}, QWidget *parent = nullptr);
    bool flows() const { return !m_side.isEmpty(); }
    void exportDocument();
    void restoreVersion();
    void openFirst();
    Document *doc() const { return m_doc; }
    ActionList *list() const { return m_list; }
    Inspector *inspector() const { return m_inspector; }
    TimelineView *timeline() const { return m_timeline->view; }

    void open(const QString &id);
    QString newMacro(const Actions &a = {}, const QString &name = {});
    void duplicate();
    void removeMacro();
    void record();                 // into the open macro
    void recordNew();
    void recordOptions();
    void play(int from = 0, int to = -1, bool step = false);
    void playOrStop(const QString &id);
    void pause();
    void stop();
    void stepOnce();
    void showInsert();
    void insertAction(const QString &type);
    void insertMade(const Action &a);   // one made elsewhere, such as in Tools: after what's selected
    void importFiles(QStringList files = {});
    void importGHub();   // from where Logitech G HUB keeps its settings
    void exportMacros();
    void exportAhk();
    void makeShortcut();
    void focusSearch() { m_search->setFocus(); }
    void refreshTree();
    void setLastWindow(quintptr h) { m_lastWindow = h; }
    void saveUi(QSettings &s);
    void restoreUi(QSettings &s);
    void setTimelineVisible(bool on);
    bool timelineVisible() const;

signals:
    void status(const QString &text);
    void openOther(const QString &id);   // it belongs to the other side
    void wantRecipes();
    void wantRuns(const QString &id);

private:
    void buildCenter(QWidget *w);
    void buildQuick();
    void treeMenu(const QPoint &p);
    void listMenu(const QPoint &g);
    void updateHeader();
    void poll();
    void follow();  // starts poll() for a run
    void onRecorded(const Actions &a);
    void recordButton(bool on);
    Library *lib() const { return m_c->lib; }
    QString selectedFolder() const;
    void recheck();
    QString m_side;
    RunPanel *m_panel = nullptr;
    QTimer m_checkTimer, m_versionTimer;
    bool m_recording = false;

    FormContext *m_c;
    RecordHud *m_hud;
    Document *m_doc;
    QSplitter *m_top, *m_main;
    QTreeWidget *m_tree;
    QLabel *m_count = nullptr;   // how many there are, beside the heading
    QLineEdit *m_search, *m_name;
    QToolButton *m_star, *m_enabled;
    QLabel *m_info;
    QPushButton *m_triggerChip, *m_playChip, *m_intoChip, *m_recBtn;
    void intoMenu();                    // where its keys, text and clicks go
    ActionList *m_list;
    Inspector *m_inspector;
    TimelinePanel *m_timeline;
    QToolButton *m_playBtn, *m_pauseBtn, *m_stopBtn, *m_stepBtn;
    QLabel *m_time;
    QLabel *m_vars;
    NumField *m_speed;
    QToolButton *m_max;
    QWidget *m_center, *m_emptyPage;
    InsertPopup *m_insert;
    QTimer m_poll, m_treeTimer;
    quint64 m_run = 0;
    quint32 m_lastUid = 0;
    qint64 m_uidSince = 0, m_textAt = 0;
    quintptr m_lastWindow = 0;
    bool m_recordNew = false;
    class QHBoxLayout *m_quick;
    class QHBoxLayout *m_head = nullptr;  // the name and the chips
    QStringList m_quickNow;
    QString m_filterFolder;
    bool m_building = false;
};
