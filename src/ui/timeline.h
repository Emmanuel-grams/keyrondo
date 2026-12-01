// The macro over time: one lane per key or button, bars from press to release that can be dragged.
#pragma once
#include <QWidget>

#include "ui/actionlist.h"

class QScrollBar;

namespace TimelineEdit {
// The macro as events with gaps between them. Moves an action by ms; what follows stays where it is, unless ripple.
// Returns how far it really moved.
double shift(Actions &a, int row, double ms, bool ripple);
// Makes the press at `row` longer or shorter; the release may be a row of its own (up), or -1.
double stretch(Actions &a, int row, int up, double ms, bool ripple);
}  // namespace TimelineEdit

class TimelineView : public QWidget {
    Q_OBJECT
public:
    explicit TimelineView(Document *d, QWidget *parent = nullptr);
    void rebuild();
    double duration() const { return m_total; }     // ms, as far as it can be known
    double timeOf(int row) const;
    void setPlayhead(double ms);
    void setSelected(const QVector<int> &rows);
    void fit();
    void zoom(double factor, double x = -1);
    double pps() const { return m_pps; }
    double scroll() const { return m_scroll; }
    double visibleMs() const;
    void setScroll(double ms);
    int rowAtTime(double ms) const;
    static QString timecode(double ms);
    QString label(double t) const;                  // "00:01.250", or "frame 16"
    bool inFrames() const { return m_frames; }

signals:
    void selected(int row, bool add);
    void viewChanged();
    void message(const QString &t);
    void playFrom(int row);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *) override;
    void wheelEvent(QWheelEvent *e) override;
    void resizeEvent(QResizeEvent *) override;

private:
    struct Bar {
        int row, up;          // up: the row that lets go, or -1
        double t0, t1;
        int lane;
        QString text;
        QColor color;
        bool resizable, on;
    };
    struct Span {             // a block
        int row;
        double t0, t1;
        int depth;
        QString text;
    };
    double x(double ms) const { return HEAD + (ms - m_scroll) * m_pps; }
    double ms(double px) const { return m_scroll + (px - HEAD) / m_pps; }
    double laneY(int l) const { return RULER + m_spanH + 4 + l * LANE - m_vscroll; }
    int hit(QPointF p, int *edge) const;
    static constexpr double HEAD = 74, RULER = 24, LANE = 24;

    Document *m_d;
    QVector<Bar> m_bars;
    QVector<Span> m_spans;
    QVector<double> m_times;  // per row
    QStringList m_lanes;
    QSet<int> m_sel;
    bool m_frames = false;    // one unit is a frame, not a ms
    double m_total = 0, m_pps = 0.2, m_scroll = 0, m_playhead = 0, m_spanH = 0, m_vscroll = 0;
    bool m_fitted = true;
    // dragging
    int m_drag = -1, m_dragId = 0, m_edge = 0, m_hover = -1, m_hoverEdge = 0;
    double m_pressX = 0, m_shown = 0;
    Actions m_before;
    bool m_moved = false, m_scrub = false;
};

class TimelinePanel : public QWidget {
    Q_OBJECT
public:
    explicit TimelinePanel(Document *d, QWidget *parent = nullptr);
    TimelineView *view;

private:
    void sync();
    QScrollBar *m_bar;
};
