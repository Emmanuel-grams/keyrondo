// What each game can take: the list, and scanning a game.
#pragma once
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QTreeWidget>

#include "engine/gametest.h"
#include "ui/forms.h"

QString gameSpeedText(const GameSpeed &g);  // "24 presses/s"
QString gameRateText(const GameSpeed &g);   // "60 fps"
QString gameFoundText(const GameSpeed &g);  // all that was found out

// Two numbers, for a game that isn't scanned.
class GameSpeedEdit : public QDialog {
    Q_OBJECT
public:
    GameSpeedEdit(FormContext *c, const GameSpeed &g, QWidget *parent);
    GameSpeed value() const;

private:
    void show_();
    GameSpeed m_g;
    QLineEdit *m_name, *m_exe;
    NumField *m_hold, *m_gap, *m_fps;
    QCheckBox *m_live;
    QLabel *m_result, *m_rate;
    QPushButton *m_ok;
};

class GameSpeedDialog : public QDialog {
    Q_OBJECT
public:
    GameSpeedDialog(FormContext *c, GameTest *t, QWidget *parent);
    void choose(const QString &exe);             // a running program, in the list of what can be scanned
    GameScan scan() const;                       // as set in the dialog
    static void scanFrom(const Library *lib, const QString &exe, GameScan *s);  // how it was scanned the last time

public slots:
    void reject() override;

private:
    void fill();
    void programs();
    void way();
    void go();
    FormContext *m_c;
    GameTest *m_t;
    QCheckBox *m_on, *m_live, *m_events;
    QComboBox *m_hud;
    NumField *m_stall;
    QTreeWidget *m_list;
    QPushButton *m_edit, *m_remove, *m_go;
    QComboBox *m_game, *m_way;
    KeyField *m_key, *m_back;
    QWidget *m_keyRow, *m_backRow;
    QLabel *m_hint, *m_state;
    QProgressBar *m_bar;
    QString m_last;
    bool m_busy = false;
};
