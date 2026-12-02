// The preview of a controller in 3D, and the close looks at its sticks and triggers.
#pragma once
#include <QPixmap>
#include <QSet>
#include <QTimer>
#include <QWidget>

#include "core/pad.h"
#include "ui/pad3d.h"

class PadView : public QWidget {
    Q_OBJECT
public:
    explicit PadView(QWidget *parent = nullptr);
    void put(Pads::Type t, const Pads::State &s, quint32 pressed, quint32 seen);
    void setCounts(const QHash<int, int> &c) { m_counts = c; }  // how often each was pressed, for the tooltip
    void clear();
    enum View { Front, Top, Back, Left, Right };
    void look(View v);
    void setLook(P3::Scene::Look l);         // lines only, or solid
    P3::Scene::Look drawnAs() const { return m_scene.look(); }
    bool ready() const { return m_model != nullptr; }
    const P3::Model *model() const { return m_model.get(); }
    const QImage &picture() const { return m_scene.image(); }
    Pads::Type type() const { return m_type; }
    int bitAt(const QPointF &p) const;       // which button is there; -1: none
    int buttonAt(const QPointF &p) const;    // the same, and which way on the cross
    // Short texts on the picture, by Pads bit: what each button plays. A stick's is LS or RS.
    void setLabels(const QHash<int, QString> &l) { m_labels = l, update(); }
    bool labelShown(int bit) const { return m_shown.contains(bit); }   // drawn last time: not hidden behind anything
    QSize sizeHint() const override { return {620, 360}; }

signals:
    void turned();
    void clicked(int bit);                   // a click that didn't turn it; -1: nothing there
    void menuWanted(int bit, const QPoint &global);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    bool event(QEvent *e) override;

private:
    void load();
    void view(bool rough);
    P3::M3 turn() const;
    P3::Scene m_scene;
    std::shared_ptr<const P3::Model> m_model;
    Pads::Type m_type = Pads::Type::Unknown;
    P3::Now m_now;
    bool m_there = false, m_fresh = true;
    float m_yaw = 0, m_pitch = 0, m_zoom = 1;
    bool m_rough = false;                    // drawn with less care, until it rests
    double m_cost = 0;                       // ms for what has changed
    QPointF m_from;
    bool m_drag = false;
    double m_moved = 0;                      // since the button went down: a click or a turn
    QHash<int, QString> m_labels;
    mutable QSet<int> m_shown;
    bool where(int bit, QPointF *at) const;  // a button's middle on the picture
    QTimer m_settle;
    QHash<int, int> m_counts;
};

class StickView : public QWidget {
    Q_OBJECT
public:
    explicit StickView(const QString &name, QWidget *parent = nullptr);
    void put(double x, double y, bool pressed, qint64 us);
    void clear();
    void setDead(double d);
    // rings and angles, squares, both, or neither
    enum Grid { Both, Circles, Squares, Plain };
    void setGrid(Grid g);
    void setZoom(double z);                  // 1: all of it; 10: the middle
    double zoom() const { return m_zoom; }
    static double step(double zoom);         // between two lines
    Pads::StickCheck &check() { return m_check; }
    QSize sizeHint() const override { return {240, 240}; }

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override { m_back = QPixmap(); }

private:
    void drawGrid();
    double radius() const;
    double m_x = 0, m_y = 0, m_dead = 0, m_zoom = 1;
    Grid m_grid = Both;
    bool m_pressed = false;
    QVector<QPointF> m_trail;
    Pads::StickCheck m_check;
    QPixmap m_back;
};

class TriggerView : public QWidget {
    Q_OBJECT
public:
    explicit TriggerView(const QString &name, QWidget *parent = nullptr);
    void put(double v);
    void clear() { m_most = 0, update(); }
    QSize sizeHint() const override { return {64, 170}; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    double m_v = 0, m_most = 0;
};
