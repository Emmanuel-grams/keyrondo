// The panel on the right: the selected action, or how and when the macro runs.
#pragma once
#include <QCheckBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTabBar>
#include <QWidget>

#include "ui/actionlist.h"
#include "ui/forms.h"

class QVBoxLayout;

// Changes many delays at once.
class DelayTools : public QWidget {
    Q_OBJECT
public:
    explicit DelayTools(Document *d);
    void setRows(const QVector<int> &rows);

private:
    void apply(const QString &what, const std::function<void(Action &)> &fn);
    Document *m_d;
    QVector<int> m_rows;
    QLabel *m_label;
    QVector<QLabel *> m_units;
    NumField *m_round = nullptr, *m_same = nullptr, *m_add = nullptr;
    bool m_frames = false;
};

class Inspector : public QWidget {
    Q_OBJECT
public:
    Inspector(FormContext *c, Document *d, QWidget *parent = nullptr);
    void setRows(const QVector<int> &rows);
    void showMacro();              // the macro's own page
    void showAction();
    void reloadMacro();
    void addTrigger(const QString &kind);
    void showFindings();           // of a flow

signals:
    void tabChanged(int i);
    void wantAction(quint32 uid);

private:
    void buildMacro();
    void touch();
    void editTrigger(const QString &id);
    void editCondition(int i);
    FormContext *m_c;
    Document *m_d;
    QTabBar *m_tabs;
    QStackedWidget *m_stack;
    // action
    QLabel *m_icon, *m_name, *m_hint, *m_empty;
    QWidget *m_actionBox;
    QCheckBox *m_on, *m_bp;
    QLineEdit *m_note;
    Form *m_form;
    DelayTools *m_delays;
    QWidget *m_atRow;
    NumField *m_at;
    bool m_framesShown = false;
    quint32 m_uid = 0;
    bool m_self = false;
    // macro
    QScrollArea *m_macroScroll;
    QString m_openTrigger;
    QVBoxLayout *m_findings = nullptr;
    QString m_found;
    int m_openCond = -1;
};
