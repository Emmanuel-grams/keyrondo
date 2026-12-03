// Keyboards, mice and controllers: what's connected, and what arrives when something on them is pressed.
#pragma once
#include <QCheckBox>
#include <QComboBox>
#include <QHash>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSet>
#include <QSlider>
#include <QStackedWidget>
#include <QTabBar>
#include <QTimer>
#include <QTreeWidget>
#include <QWidget>

#include "core/pad.h"
#include "engine/keystats.h"
#include "engine/padreader.h"
#include "ui/forms.h"
#include "ui/padview.h"

class KeyboardView;

// The last seconds of what was pressed, one line per key.
class KeyTimeline : public QWidget {
    Q_OBJECT
public:
    explicit KeyTimeline(QWidget *parent = nullptr);
    // what it shows, read anew for each picture: what was pressed comes in at once
    void setSource(const QVector<KeyPress> *p) { m_p = p, changed(); }
    void changed();  // something was pressed or let go
    void setSpan(double seconds) { m_span = qint64(seconds * 1e6), update(); }
    void freeze(qint64 at);  // stops the clock there; 0 lets it run again
    int frameMs() const { return m_frames.isActive() ? m_frames.interval() : 0; }  // 0: still
    QSize sizeHint() const override { return {500, 150}; }

protected:
    void paintEvent(QPaintEvent *) override;
    void showEvent(QShowEvent *) override { changed(); }
    void hideEvent(QHideEvent *) override { m_frames.stop(); }

private:
    const QVector<KeyPress> *m_p = nullptr;
    qint64 m_span = 4000000, m_frozen = 0;
    QTimer m_frames;  // while bars are on it, once a picture: they slide along evenly
};

class KeyCheck : public QWidget {
    Q_OBJECT
public:
    KeyCheck(FormContext *c, QWidget *parent = nullptr);
    void setRunning(bool on);
    bool running() const { return m_running; }
    void put(const HookEvent &e);            // also from tests
    void leave();                            // the page isn't seen any more
    void choose(const QString &unit);        // only what comes from this device

signals:
    void runningChanged(bool on);

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void refresh();
    void fillDevices();
    QString deviceName(int dev) const;
    FormContext *m_c;
    KeyStats m_stats;
    KeyboardView *m_view;
    KeyTimeline *m_line;
    QTreeWidget *m_list;
    QPushButton *m_go;
    QComboBox *m_dev;
    QLabel *m_hint, *m_keys, *m_mouse;
    QTimer m_timer;
    QHash<int, Pads::Rate> m_rates;
    QHash<int, QTreeWidgetItem *> m_rows;
    bool m_running = false, m_new = false;
    qint64 m_start = 0, m_escape = 0;
    struct Heard {
        Keys::Code code;
        quint32 scan;
        bool down;
        qint64 us;
    };
    QVector<Heard> m_heard;                  // lately, so that what this window gets isn't counted twice
    void fromWindow(const class QKeyEvent *e);
    qint64 m_elsewhere = 0;                  // presses came from another device than the chosen one
    void say();
};

class PadCheck : public QWidget {
    Q_OBJECT
public:
    PadCheck(FormContext *c, QWidget *parent = nullptr);
    ~PadCheck() override;
    PadView *view() const { return m_pad; }
    // What a controller is shown as: what someone chose, what its numbers or its name say. known: not just a guess.
    static Pads::Type shownAs(const Library *lib, const QString &key, const PadInfo &p, bool *known = nullptr);

protected:
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;

private:
    void want();                             // to read them, or not
    void listPads();
    void tick();
    void press(const PadPress &p);
    void follow(int id);                     // someone uses this one
    int shownBit(int b) const;               // a button's place on what's shown
    void clear();
    QString keyOf(const PadInfo &p) const;   // for what's remembered about it
    void looks(const PadInfo &p);            // the list of shapes, for this one
    FormContext *m_c;
    QListWidget *m_list;
    PadView *m_pad;
    StickView *m_left, *m_right;
    TriggerView *m_lt, *m_rt;
    QLabel *m_info, *m_leftText, *m_rightText, *m_ltText, *m_rtText, *m_none;
    QWidget *m_body, *m_turns;
    QTreeWidget *m_events;
    QPushButton *m_strong, *m_weak;
    QSlider *m_dead;
    QLabel *m_deadText, *m_unknown;
    QComboBox *m_look, *m_grid, *m_zoom, *m_drawn;
    QCheckBox *m_follow;
    QTimer m_timer;
    int m_id = 0, m_looked = 0;
    Pads::Type m_type = Pads::Type::Unknown;  // what it's shown as
    QHash<int, int> m_counts;
    QHash<int, qint64> m_flash;              // when each was pressed last: a tap shorter than a frame is seen as well
    quint32 m_seen = 0;
    QSet<int> m_out;                         // whose sticks are far from the middle
    qint64 m_used = 0;                       // when the one that's shown was used last
    int m_ticks = 0;
    bool m_on = false;
    qint64 m_start = 0, m_lastPress = 0;
    struct Down {
        qint64 at;
        QTreeWidgetItem *row;
    };
    QHash<Keys::Code, Down> m_down;
};

class DeviceList : public QWidget {
    Q_OBJECT
public:
    DeviceList(FormContext *c, QWidget *parent = nullptr);
    void put(const HookEvent &e);            // something came from one of them
    void pad(const PadPress &p);
    void refresh();

signals:
    void check(int kind, const QString &unit);  // Device::Kind

private:
    void flash(int dev, const QString &what);
    FormContext *m_c;
    QTreeWidget *m_tree;
    QLabel *m_last;
    QPushButton *m_check;
    QTimer m_off;
};

class DevicesPage : public QWidget {
    Q_OBJECT
public:
    explicit DevicesPage(FormContext *c, QWidget *parent = nullptr);
    void show(int tab);
    KeyCheck *keys() const { return m_keys; }

protected:
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    void changeEvent(QEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void watch();
    FormContext *m_c;
    QTabBar *m_tabs;
    QStackedWidget *m_stack;
    DeviceList *m_list;
    KeyCheck *m_keys;
    PadCheck *m_pads;
    bool m_padsOn = false;
};
