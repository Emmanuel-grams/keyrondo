// Keys chosen on a drawn keyboard and mouse, or on the controller: a field with a Choose button, and the window it opens.
#pragma once
#include <QDialog>
#include <QLineEdit>
#include <QPushButton>
#include <QWidget>

#include "assist/keychoice.h"

struct FormContext;
class KeyboardView;
class PadView;
class QLabel;
class QListWidget;
class QGridLayout;

// The colours of groups and pairs, one after another; the same everywhere.
QColor groupColour(int i);

class KeyPickDialog : public QDialog {
    Q_OBJECT
public:
    KeyPickDialog(FormContext *c, Assist::Choice::Mode m, const QString &text, const QString &title, QWidget *parent = nullptr);
    ~KeyPickDialog() override;
    QString text() const { return m_edit->text(); }
    void click(Keys::Code c);              // as a click on the picture
    void newGroup();
    void alone();
    KeyboardView *keyboard() const { return m_kb; }
    PadView *pad() const { return m_pad; }
    QListWidget *groups() const { return m_list; }

private:
    void show_();
    void press(bool on);                    // pressing the real keys counts as well
    FormContext *m_c;
    Assist::Choice::Mode m_mode;
    Assist::Choice::State m_s;
    KeyboardView *m_kb = nullptr;
    PadView *m_pad = nullptr;
    QWidget *m_padKeys = nullptr;          // the controller's buttons as a list, as well
    QVector<QPushButton *> m_padBtns;
    QListWidget *m_list = nullptr;
    QLabel *m_held = nullptr, *m_hint;
    QPushButton *m_new = nullptr, *m_alone = nullptr, *m_letGo = nullptr, *m_press;
    QLineEdit *m_edit;
    bool m_pressing = false, m_filling = false;
    QMetaObject::Connection m_conn, m_padConn;
};

// A line to type keys into, and a button that opens the picture.
class KeysField : public QWidget {
    Q_OBJECT
public:
    KeysField(FormContext *c, const QString &pick, const QString &label, QWidget *parent = nullptr);
    QString text() const { return m_edit->text(); }
    void setText(const QString &t) { m_edit->setText(t); }
    QLineEdit *edit() const { return m_edit; }
    QPushButton *button() const { return m_btn; }
signals:
    void edited(const QString &t);

private:
    FormContext *m_c;
    Assist::Choice::Mode m_mode;
    QString m_label;
    QLineEdit *m_edit;
    QPushButton *m_btn;
};
