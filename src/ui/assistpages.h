// The Assistance side: overview, keyboard, mouse, controller, trying it out, profiles.
#pragma once
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QStackedWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QWidget>
#include <memory>

#include "assist/keyfilter.h"
#include "assist/measure.h"
#include "assist/pointer.h"
#include "assist/profiles.h"
#include "ui/forms.h"

class Assistant;
class PadBind;

// What the pages share: the profile that's being looked at, and changing the settings.
class AssistModel : public QObject {
    Q_OBJECT
public:
    AssistModel(FormContext *c, QObject *parent = nullptr);
    Assistant *a() const;
    FormContext *ctx() const { return m_c; }
    Assist::Settings s() const;
    int selected() const;
    void select(int i);
    void edit(const std::function<void(Assist::Settings &)> &f);
    void setFeature(const QString &id, const QJsonObject &v);   // of the selected profile
    QJsonObject feature(const QString &id) const;                // with the defaults

signals:
    void changed();
    void wantPage(const QString &key);
    void wantFeature(const QString &page, const QString &id);   // a page, and the feature chosen on it
    void wantMeasure();                                          // Try it, measuring

private:
    FormContext *m_c;
    int m_sel = 0;
};

// The chooser of profiles at the top of a page.
class ProfilePick : public QWidget {
    Q_OBJECT
public:
    explicit ProfilePick(AssistModel *m, QWidget *parent = nullptr);
    QComboBox *combo() const { return m_combo; }

private:
    void fill();
    AssistModel *m_m;
    QComboBox *m_combo;
    QLabel *m_for;
};

// A tile of the overview: a part of Assistance in a few lines; a click opens its page.
class AssistTile : public QFrame {
    Q_OBJECT
public:
    explicit AssistTile(const QString &title, QWidget *parent = nullptr);
    void set(const QString &value, const QString &line, const QString &last);
    QString text() const;   // all of it, for screen readers and tests
signals:
    void clicked();

protected:
    void mousePressEvent(QMouseEvent *) override { emit clicked(); }
    void keyPressEvent(QKeyEvent *e) override;

private:
    QLabel *m_value, *m_line, *m_last;
    QString m_title;
};

// How many of each kind of change, as bars.
class ChangeBars : public QWidget {
    Q_OBJECT
public:
    explicit ChangeBars(QWidget *parent = nullptr);
    void set(const QVector<QPair<QString, int>> &bars);
    QSize sizeHint() const override { return {360, qMax(24, int(m_bars.size()) * 20 + 4)}; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QVector<QPair<QString, int>> m_bars;
};

class AssistOverview : public QWidget {
    Q_OBJECT
public:
    explicit AssistOverview(AssistModel *m, QWidget *parent = nullptr);
    QPushButton *onButton() const { return m_onBtn; }
    QPushButton *pauseButton() const { return m_pause; }
    QListWidget *log() const { return m_log; }
    QStringList toLookAt() const { return m_look; }
    AssistTile *tile(int i) const { return m_tiles[qBound(0, i, 3)]; }
    QTreeWidget *profiles() const { return m_profiles; }
    QString liveText() const;
    void refresh();

protected:
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;

private:
    void pull();
    void live();
    void fillLog();
    void lookAt();
    bool firstTime();
    AssistModel *m_m;
    QPushButton *m_onBtn, *m_pause, *m_noAssist, *m_logPause;
    QLabel *m_dot, *m_state, *m_key, *m_onNow, *m_lookText;
    QLabel *m_hand, *m_sent, *m_pointer, *m_rates, *m_delay;
    AssistTile *m_tiles[4];
    ChangeBars *m_bars;
    QComboBox *m_filter;
    QListWidget *m_log;
    QTreeWidget *m_profiles;
    QTimer m_timer, m_liveTimer;
    struct Seen {
        qint64 ms;
        Assist::Note n;
    };
    QVector<Seen> m_history;   // the last ones, with when they came
    QStringList m_look;
    quint32 m_keysWas = 0, m_clicksWas = 0;
    qint64 m_liveAt = 0;
    QPoint m_posWas;
    double m_keyRate = 0, m_clickRate = 0, m_speed = 0;
};

// The features of one page: a list in groups on the left, the one chosen on the right.
class AssistFeatures : public QWidget {
    Q_OBJECT
public:
    AssistFeatures(AssistModel *m, const QString &cat, QWidget *parent = nullptr);
    bool isOn(const QString &id) const;
    void setOn(const QString &id, bool on);
    void select(const QString &id);
    QString current() const { return m_cur; }
    QTreeWidget *tree() const { return m_tree; }
    Form *form() const { return m_form; }
    PadBind *padBind() const { return m_bind; }
    QLabel *readsLabel() const { return m_reads; }
    void refresh();

protected:
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;

private:
    void show_(const QString &id);
    QWidget *sensitivity();
    QWidget *oldGames();
    void showReads();
    AssistModel *m_m;
    QString m_cat, m_cur;
    QTreeWidget *m_tree;
    QHash<QString, QTreeWidgetItem *> m_items;
    QStackedWidget *m_right;
    QLabel *m_title, *m_tip, *m_reach;
    QCheckBox *m_on;
    Form *m_form;
    QWidget *m_tool = nullptr;      // the sensitivity help, on the Mouse page
    PadBind *m_bind = nullptr;      // the controller's picture, on the Controller page
    QWidget *m_old = nullptr;       // raw input for old games: what the game reads, Windows' scaling
    QLabel *m_reads = nullptr, *m_dpiText = nullptr;
    QComboBox *m_oldExe = nullptr;   // which of the profile's programs
    QPushButton *m_dpiSet = nullptr, *m_dpiUndo = nullptr;
    QString oldPath(bool choose);    // the game's file: running, remembered, or chosen
    QTimer m_readsTimer;
    bool m_filling = false;
};

// Before and after, side by side; "measure me".
class TryArea;
class AssistTry : public QWidget {
    Q_OBJECT
public:
    explicit AssistTry(AssistModel *m, QWidget *parent = nullptr);
    TryArea *area() const { return m_area; }
    QListWidget *suggestions() const { return m_sugg; }
    QPushButton *measureButton() const { return m_measureBtn; }
    void showSuggestions();
    void startMeasuring();

protected:
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;

private:
    AssistModel *m_m;
    TryArea *m_area;
    QPushButton *m_measureBtn, *m_use;
    QLabel *m_summary;
    QListWidget *m_sugg;
};

class AssistProfiles : public QWidget {
    Q_OBJECT
public:
    explicit AssistProfiles(AssistModel *m, QWidget *parent = nullptr);
    QListWidget *list() const { return m_list; }
    void refresh();

private:
    void store();
    AssistModel *m_m;
    QListWidget *m_list, *m_presets, *m_single;
    QLineEdit *m_name, *m_apps, *m_title;
    QCheckBox *m_on;
    KeyField *m_key;
    QToolButton *m_del;
    QPushButton *m_addFront;
    bool m_filling = false;
};

// Assistance's own groups: which page each kind of change belongs to (0 keyboard, 1 mouse, 2 controller).
int whyPage(Assist::Why w);
// Games known to read only raw input, in small letters.
bool readsRawOnly(const QString &exe);
