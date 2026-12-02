// The one-button pointer: a line runs across the screen, a press stops it; then a second one runs down, and the next press
// clicks where they cross. Esc or a third press of the key before that ends it.
#pragma once
#include <QTimer>
#include <QWidget>

class GlideOverlay : public QWidget {
    Q_OBJECT
public:
    explicit GlideOverlay(QWidget *parent = nullptr);
    void step(double speed);    // the key was pressed
    void cancel();
    int stage() const { return m_stage; }   // 0: off, 1: across, 2: down

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QTimer m_timer;
    int m_stage = 0;
    double m_x = 0, m_y = 0, m_speed = 300;
    qint64 m_last = 0;
};
