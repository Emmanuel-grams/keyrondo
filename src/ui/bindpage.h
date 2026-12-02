// What each key does: profiles, layers, a keyboard and a mouse to click on.
#pragma once
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTabBar>
#include <QSet>
#include <QWidget>
#include <functional>

#include "ui/forms.h"

class KeyboardView : public QWidget {
    Q_OBJECT
public:
    explicit KeyboardView(QWidget *parent = nullptr);
    void setMap(const QMap<Keys::Code, Function> &own, const QMap<Keys::Code, Function> &base, const Library *lib);
    void setSelected(Keys::Code c);
    Keys::Code selected() const { return m_sel; }
    void setPressed(Keys::Code c, bool down);
    void clearPressed() { m_pressed.clear(), update(); }
    // the check: what was pressed before stays marked, and keys do nothing in here
    void setChecking(bool on);
    void addSeen(Keys::Code c) { m_seen.insert(c), update(); }
    void clearSeen() { m_seen.clear(), update(); }
    void setGrab(bool on) { m_grab = on; }
    void setTip(const std::function<QString(Keys::Code)> &f) { m_tip = f; }
    // keys chosen for a setting: each in its group's colour, with a short tag in the corner
    struct Mark {
        QColor c;
        QString tag;
    };
    void setMarks(const QHash<Keys::Code, Mark> &m) { m_marks = m, update(); }
    const QHash<Keys::Code, Mark> &marks() const { return m_marks; }
    QPointF centreOf(Keys::Code c) const;     // where a key is drawn; null: not there
    QSize minimumSizeHint() const override { return {620, 190}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override { return qMin(520, int(w * m_h / m_w) + 14); }

signals:
    void picked(Keys::Code c);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *) override;
    bool event(QEvent *e) override;
    bool focusNextPrevChild(bool next) override { return m_grab ? false : QWidget::focusNextPrevChild(next); }

private:
    struct Key {
        Keys::Code code;
        QRectF r;  // in key units
    };
    QRectF rectOf(const Key &k) const;
    int at(QPointF p) const;
    QVector<Key> m_keys;
    QMap<Keys::Code, Function> m_own, m_base;
    const Library *m_lib = nullptr;
    QSet<Keys::Code> m_pressed, m_seen;
    QHash<Keys::Code, Mark> m_marks;
    bool m_checking = false, m_grab = false;
    std::function<QString(Keys::Code)> m_tip;
    Keys::Code m_sel = 0;
    int m_hover = -1;
    double m_w = 0, m_h = 0;
    QRectF m_mouse;
};

class BindPage : public QWidget {
    Q_OBJECT
public:
    BindPage(FormContext *c, QWidget *parent = nullptr);
    void refresh();

private:
    Profile *profile() const;
    Layer *layer() const;
    void pick(Keys::Code c);
    void store();
    void fillTable();
    void editProfile();
    void profileMenu(const QPoint &p);
    FormContext *m_c;
    QListWidget *m_profiles;
    QLabel *m_title, *m_apps, *m_keyName, *m_layerHint;
    QTabBar *m_layers;
    KeyboardView *m_view;
    KindForm *m_func;
    QWidget *m_funcBox;
    QLabel *m_empty;
    QListWidget *m_list;
    QPushButton *m_clear;
    Keys::Code m_key = 0;
    QString m_profileId;
    bool m_busy = false;
};
