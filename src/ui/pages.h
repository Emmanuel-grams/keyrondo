// The smaller pages: text snippets, tools, activity; and the settings.
#pragma once
#include <QCheckBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QWidget>

#include "ui/forms.h"

class TextPage : public QWidget {
    Q_OBJECT
public:
    explicit TextPage(FormContext *c, QWidget *parent = nullptr);
    void refresh();

private:
    Snippet *current();
    void load();
    FormContext *m_c;
    QLineEdit *m_search, *m_abbr, *m_apps;
    QListWidget *m_list;
    QPlainTextEdit *m_text;
    QCheckBox *m_on, *m_now, *m_inside, *m_case, *m_regex, *m_paste;
    QLabel *m_count, *m_problem;
    QWidget *m_editor;
    QString m_id;
    bool m_busy = false;
};

class ToolsPage : public QWidget {
    Q_OBJECT
public:
    explicit ToolsPage(FormContext *c, QWidget *parent = nullptr);

protected:
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;

private:
    void buildClicker(QWidget *w);
    void buildInspector(QWidget *w);
    void buildKeys(QWidget *w);
    void startClicker();
    void tick();
    FormContext *m_c;
    Form *m_clicker;
    QPushButton *m_clickBtn;
    quint64 m_clickRun = 0;
    QTimer m_timer;
    QLabel *m_pos, *m_color, *m_swatch, *m_win, *m_elem, *m_zoom;
    QCheckBox *m_freeze;
    QListWidget *m_keys;
};

class ActivityPage : public QWidget {
    Q_OBJECT
public:
    explicit ActivityPage(FormContext *c, QWidget *parent = nullptr);

protected:
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;

private:
    void refresh();
    void refreshLog();
    FormContext *m_c;
    QTreeWidget *m_runs, *m_triggers, *m_vars;
    QPlainTextEdit *m_log;
    QTimer m_timer, m_logTimer;
    int m_shown = -1;
};

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    SettingsDialog(FormContext *c, QWidget *parent);

private:
    FormContext *m_c;
};
