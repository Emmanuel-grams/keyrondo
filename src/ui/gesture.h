// Mouse gestures in the window: a pad to draw one on for a trigger, and the line on the screen while one is drawn.
#pragma once
#include <QDialog>
#include <QPointer>
#include <QTimer>
#include <QWidget>

class QCheckBox;
class QLabel;

// Draw the gesture with the left button; it's read as directions.
class GesturePad : public QDialog {
    Q_OBJECT
public:
    explicit GesturePad(const QString &now, QWidget *parent);
    QString shape() const { return m_shape; }   // "L D R"; empty: nothing drawn
    void drawLine(const QVector<QPointF> &points);  // as if drawn (tests)

private:
    void read();
    class Canvas *m_canvas;
    QLabel *m_said;
    QCheckBox *m_slant;
    QPushButton *m_use;
    QString m_shape;
};

// The line of a gesture on the screen, under everything that's clicked: it takes no input.
class GestureTrail : public QWidget {
    Q_OBJECT
public:
    GestureTrail();
    // from Engine::gestureDrawn; at: physical pixels
    void phase(int phase, QPoint at, const QString &shape, const QString &what);
    int points() const { return int(m_points.size()); }
    QString said() const { return m_said; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    void fade();
    QPointF local(QPoint phys) const;
    QVector<QPointF> m_points;
    QPoint m_origin;
    double m_dpr = 1;
    bool m_dirty = false, m_done = false, m_hit = false;
    QString m_said;
    double m_opacity = 1;
    QTimer m_frames, m_fade;
    qint64 m_fadeFrom = 0;
};
