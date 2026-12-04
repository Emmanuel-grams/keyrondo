// Small windows: insert an action, run a macro by name, messages on screen, the recording panel, questions.
#pragma once
#include <QDialog>
#include <QFrame>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTimer>
#include <functional>
#include <QTreeWidget>

#include "engine/engine.h"
#include "engine/recorder.h"
#include "ui/forms.h"

// A rounded panel on a transparent window.
class FloatFrame : public QFrame {
public:
    using QFrame::QFrame;
    // messages on the screen: "panel", "dark", "light", "accent"; percent
    void setFace(const QString &face, int opacity);
    QColor ink() const;              // of the text on it

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QString m_face;
    int m_opacity = 94;
};

// Type to find an action.
class InsertPopup : public FloatFrame {
    Q_OBJECT
public:
    explicit InsertPopup(QWidget *parent);
    void popup(const QPoint &global, int height = 460);
    void setSide(const QString &side) { m_side = side; }   // what belongs to the other side only comes up in a search
signals:
    void chosen(const QString &type);

private:
    void filter();
    bool eventFilter(QObject *o, QEvent *e) override;
    QLineEdit *m_edit;
    QTreeWidget *m_tree;
    QString m_side;
};

// Run any macro by typing part of its name (a global hotkey opens it).
class QuickRun : public FloatFrame {
    Q_OBJECT
public:
    QuickRun(Engine *e, QWidget *parent = nullptr);
    void open();

private:
    void filter();
    void run();
    bool eventFilter(QObject *o, QEvent *e) override;
    Engine *m_e;
    QLineEdit *m_edit;
    QListWidget *m_list;
    quintptr m_front = 0;
};

class Osd : public FloatFrame {
    Q_OBJECT
public:
    Osd();
    void setLook(const QString &size, const QString &where, double times, const QString &face = {}, int opacity = 94);
    void showText(const QString &t, int ms);

private:
    QLabel *m_label;
    QTimer m_timer;
    QString m_where;
    double m_times = 1;
};

// A notification of Keyrondo's own, at the bottom right above the taskbar: in Keyrondo's type, where Windows' would be in
// Segoe UI. It doesn't take the keyboard, waits while a game or a presentation fills the screen, and goes after 7 s
// (not while the pointer is on it). A click on it does what `clicked` says; newer ones come in below older ones.
class Notice : public FloatFrame {
    Q_OBJECT
public:
    static Notice *post(const QString &title, const QString &text, const std::function<void()> &clicked = {});
    Notice(const QString &title, const QString &text);
    void appear();  // now, whatever fills the screen (post() waits for that); the tests show one kept off the screen
signals:
    void clicked();

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void enterEvent(QEnterEvent *) override;
    void leaveEvent(QEvent *) override;
    void closeEvent(QCloseEvent *e) override;

private:
    QString m_said;
    QTimer m_timer;
};

// Counts down, then shows what's being recorded.
class RecordHud : public FloatFrame {
    Q_OBJECT
public:
    RecordHud(Engine *e, Recorder *r);
    void begin(const RecordOptions &o);
    void cancel();
    bool busy() const { return m_left > 0 || m_rec->active(); }
signals:
    void finished(const Actions &a);
    void cancelled();

private:
    void tick();
    Engine *m_e;
    Recorder *m_rec;
    RecordOptions m_o;
    int m_left = 0;
    QTimer m_timer;
    QLabel *m_dot, *m_text;
    QPushButton *m_stop;

public:
    void stop();
};

class RecordDialog : public QDialog {
    Q_OBJECT
public:
    RecordDialog(const RecordOptions &o, QWidget *parent, Engine *e = nullptr);
    RecordOptions options() const;

private:
    QComboBox *m_delays, *m_moves, *m_origin;
    QWidget *m_fixedRow;
    NumField *m_fixed, *m_count;
    QWidget *m_originRow;
    class QCheckBox *m_simplify, *m_text, *m_names, *m_keys, *m_mouse, *m_frames;
    QListWidget *m_devices;
};

// Answers what a running macro asks: a text, a choice, a yes or no.
void answer(const std::shared_ptr<AskRequest> &r, QWidget *parent);
