// The frame rate on the screen, while a macro follows a game's pictures or always in games.
#pragma once
#include <QLabel>
#include <QTimer>

#include "ui/popups.h"

class FrameHud : public FloatFrame {
    Q_OBJECT
public:
    explicit FrameHud(Engine *e);
    ~FrameHud() override;
    void settings();                             // they changed
    static QString text(double fps, bool reading, int frame, int missed, int frozen, const QStringList &off = {}, const QColor &ink = {});  // what it says

private:
    void tick();
    void place();
    Engine *m_e;
    QLabel *m_label;
    QTimer m_timer;
    QString m_mode, m_said, m_look;
    QStringList m_off;
    bool m_holding = false;                      // keeps the reader running
    qint64 m_warnUntil = 0;
    int m_lastMissed = 0;
    quint64 m_lastRun = 0;
};
