// The pages of the Automation side, beside its flows: recipes, scripts, data, runs.
#pragma once
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabBar>
#include <QTimer>
#include <QTreeWidget>
#include <QWidget>
#include <atomic>
#include <memory>
#include <thread>

#include "auto/recipes.h"
#include "auto/store.h"
#include "ui/autodialogs.h"
#include "ui/codeedit.h"
#include "ui/forms.h"

// ---- what a running flow holds and says, below it
class RunPanel : public QWidget {
    Q_OBJECT
public:
    explicit RunPanel(FormContext *c, QWidget *parent = nullptr);
    void setFlow(const QString &macroName);
    void show(const QVariantMap &vars);      // while it runs
    void began();

private:
    void refreshLog();
    FormContext *m_c;
    QTreeWidget *m_vars;
    QPlainTextEdit *m_log;
    QVariantMap m_now;
    QString m_name;
    QDateTime m_from;
    QTimer m_timer;
    int m_shown = -1;
};

// ---- a gallery of ready-made macros or flows
class RecipePage : public QWidget {
    Q_OBJECT
public:
    RecipePage(FormContext *c, const QString &side, QWidget *parent = nullptr);
    bool addRecipe(const QString &id, bool samples, const QJsonObject &values = {}, bool self = false);
    void choose(const QString &id);
    QLineEdit *search() const { return m_search; }
    int shownCount() const;

signals:
    void openFlow(const QString &id);

protected:
    void showEvent(QShowEvent *e) override;

private:
    void build();
    void fill();                        // the cards, once someone looks
    void preview();
    QString taken(const QString &keys) const;   // the macro that this key starts already
    FormContext *m_c;
    const QString m_side;
    const QVector<const Recipe *> m_all;
    QLineEdit *m_search;
    QListWidget *m_cats;
    QWidget *m_grid;
    class FlowGrid *m_lay;
    QLabel *m_title, *m_text, *m_needs, *m_rules, *m_none, *m_taken;
    Def m_def;                          // what can be set, as a form
    Form *m_form;
    QListWidget *m_steps;
    QCheckBox *m_samples, *m_self;
    QPushButton *m_add;
    QString m_id;
    QVector<QPushButton *> m_cards;
};

// ---- scripts in other languages
class ScriptPage : public QWidget {
    Q_OBJECT
public:
    explicit ScriptPage(FormContext *c, QWidget *parent = nullptr);
    ~ScriptPage() override;
    void refresh();
    void open(const QString &id);
    QString add(const QString &lang, const QString &name, const QString &code, bool background = false);
    void importFiles(QStringList files = {});

signals:
    void openFlow(const QString &id);

private:
    Script *current();
    void add_(const Script &s);
    void load();
    void run();
    void newMenu();
    void said(const QString &text);
    void state();
    FormContext *m_c;
    QLineEdit *m_search, *m_name, *m_args;
    QListWidget *m_list;
    QComboBox *m_lang;
    CodeEdit *m_code;
    QPlainTextEdit *m_out, *m_note;
    QCheckBox *m_bg, *m_start;
    QPushButton *m_run;
    QLabel *m_hint, *m_state;
    QWidget *m_editor, *m_empty;
    QString m_id;
    bool m_busy = false;
    std::shared_ptr<std::atomic<bool>> m_go;      // of the one that's running here
    std::thread m_thread;
};

// ---- variables, passwords, work lists
class DataPage : public QWidget {
    Q_OBJECT
public:
    explicit DataPage(FormContext *c, QWidget *parent = nullptr);
    void refresh();

protected:
    void showEvent(QShowEvent *) override { refresh(); }

private:
    void editVariable(const QString &name);
    void editPassword(const QString &name);
    FormContext *m_c;
    QTabBar *m_tabs;
    QStackedWidget *m_stack;
    QTreeWidget *m_vars, *m_vault;
    QListWidget *m_lists;
    TableView *m_work;
    QLabel *m_workText;
};

// ---- what ran, how long it took and what went wrong
class RunsPage : public QWidget {
    Q_OBJECT
public:
    explicit RunsPage(FormContext *c, QWidget *parent = nullptr);
    void refresh();
    void showFlow(const QString &macroId);

signals:
    void openFlow(const QString &id);

protected:
    void showEvent(QShowEvent *) override { refresh(); }

private:
    void details();
    FormContext *m_c;
    QComboBox *m_flow, *m_result;
    QTreeWidget *m_list;
    QLabel *m_stats[4], *m_title, *m_error, *m_pic;
    QWidget *m_detail;
    class StepBars *m_steps;
    QVector<Past> m_now;
    QString m_picFile;
};

// Finds an element of a window: by pointing at it, or in the tree of the window.
struct PickedElement {
    bool ok = false;
    QString win, name, type, id;
};
PickedElement pickElement(QWidget *parent);
// Finds one on a web page, in Keyrondo's own browser. "": called off.
QString pickOnPage(FormContext *c, QWidget *parent, const QString &url);
