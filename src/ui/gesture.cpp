#include "ui/gesture.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QGuiApplication>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>

#include "core/gesture.h"
#include "engine/clock.h"
#include "ui/motion.h"
#include "ui/theme.h"

// ------------------------------------------------------------------------------------------------ GesturePad
class Canvas : public QWidget {
public:
    std::function<void()> drawn;
    QVector<QPointF> points;
    Canvas() {
        setMinimumSize(360, 220);
        setCursor(Qt::CrossCursor);
        setAttribute(Qt::WA_StyledBackground);
        setObjectName(QStringLiteral("gestureCanvas"));
        setAccessibleName(QStringLiteral("Drawing area for the gesture"));
    }

protected:
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton) return;
        points = {e->position()};
        update();
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (!(e->buttons() & Qt::LeftButton)) return;
        points << e->position();
        update();
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton) return;
        if (drawn) drawn();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const double r = Theme::R_CARD * Theme::corners();
        p.setPen(QPen(Theme::LINE, 1));
        p.setBrush(Theme::FIELD);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), r, r);
        if (points.size() < 2) {
            p.setPen(Theme::TEXT_3);
            p.setFont(Theme::font(Theme::Type::Body));
            p.drawText(rect(), Qt::AlignCenter, QStringLiteral("Hold the left button and draw here"));
            return;
        }
        QPainterPath path(points.first());
        for (int i = 1; i < points.size(); ++i) path.lineTo(points[i]);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Theme::alpha(Theme::ACCENT, .25), 10, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
        p.setPen(QPen(Theme::ACCENT, 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::ACCENT);
        p.drawEllipse(points.first(), 4.5, 4.5);
    }
};

GesturePad::GesturePad(const QString &now, QWidget *parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("Draw the gesture"));
    Theme::darkTitleBar(this);
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(20, 18, 20, 18);
    v->setSpacing(10);
    v->addWidget(Theme::dim(QStringLiteral("Draw it as you'll draw it with the button you chose. Only its directions count, not its size."), true));
    m_canvas = new Canvas;
    v->addWidget(m_canvas, 1);
    m_said = Theme::label({}, Theme::Type::Subtitle);
    m_said->setAlignment(Qt::AlignCenter);
    m_said->setAccessibleName(QStringLiteral("The gesture"));
    v->addWidget(m_said);
    m_slant = new QCheckBox(QStringLiteral("Slanting directions too (↖ ↗ ↙ ↘)"));
    m_slant->setChecked(Gesture::diagonal(Gesture::parse(now)));
    v->addWidget(m_slant);
    auto *b = new QDialogButtonBox;
    auto *again = b->addButton(QStringLiteral("Draw again"), QDialogButtonBox::ResetRole);
    b->addButton(QDialogButtonBox::Cancel);
    m_use = b->addButton(QStringLiteral("Use it"), QDialogButtonBox::AcceptRole);
    m_use->setProperty("accent", true);
    m_use->setDefault(true);
    for (QAbstractButton *x : b->buttons())  // only "Use it" is the one Enter presses, and the orange one
        if (auto *p = qobject_cast<QPushButton *>(x); p && p != m_use) p->setAutoDefault(false);
    v->addWidget(b);
    connect(b, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(b, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(again, &QPushButton::clicked, this, [this] {
        m_canvas->points.clear();
        m_canvas->update();
        read();
    });
    connect(m_slant, &QCheckBox::toggled, this, &GesturePad::read);
    m_canvas->drawn = [this] { read(); };
    m_shape = Gesture::parse(now).join(QLatin1Char(' '));
    m_said->setText(m_shape.isEmpty() ? QStringLiteral(" ") : Gesture::arrows(Gesture::parse(now)));
    m_use->setEnabled(!m_shape.isEmpty());
    resize(440, 420);
}

void GesturePad::drawLine(const QVector<QPointF> &points) {
    m_canvas->points = points;
    m_canvas->update();
    read();
}

void GesturePad::read() {
    if (m_canvas->points.size() < 2) {
        m_shape.clear();
        m_said->setText(QStringLiteral(" "));
        m_use->setEnabled(false);
        return;
    }
    const QStringList s = Gesture::strokes(m_canvas->points, m_slant->isChecked(), 16);
    m_shape = s.join(QLatin1Char(' '));
    m_said->setText(s.isEmpty() ? QStringLiteral("Too short: draw it a little bigger") : Gesture::arrows(s));
    m_use->setEnabled(!s.isEmpty());
}

// ------------------------------------------------------------------------------------------------ GestureTrail
GestureTrail::GestureTrail() : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    connect(&m_frames, &QTimer::timeout, this, [this] {
        if (m_dirty) update();
        m_dirty = false;
    });
    connect(&m_fade, &QTimer::timeout, this, [this] {
        const double k = double(Clock::us() / 1000 - m_fadeFrom) / Motion::NORMAL;
        m_opacity = 1 - qBound(0.0, k, 1.0);
        update();
        if (k >= 1) {
            m_fade.stop();
            m_frames.stop();
            hide();
        }
    });
}

QPointF GestureTrail::local(QPoint phys) const { return QPointF(phys - m_origin) / m_dpr; }

void GestureTrail::phase(int phase, QPoint at, const QString &shape, const QString &what) {
    if (phase == 0) {
        m_fade.stop();
        hide();
        m_points.clear();
        m_done = m_hit = false;
        m_said.clear();
        m_opacity = 1;
        // the screen it's drawn on: Qt keeps a screen's corner where Windows has it, and its size in its own pixels
        for (QScreen *s : QGuiApplication::screens()) {
            const QRect native(s->geometry().topLeft(), s->geometry().size() * s->devicePixelRatio());
            if (!native.contains(at)) continue;
            m_origin = s->geometry().topLeft();
            m_dpr = s->devicePixelRatio();
            setGeometry(s->geometry());
            break;
        }
        m_points << local(at);
        return;
    }
    if (m_points.isEmpty()) return;
    if (phase == 1) {
        m_points << local(at);
        if (!isVisible()) {
            show();
            Motion::everyFrame(m_frames, this);
            m_frames.start();
        }
        m_dirty = true;
        return;
    }
    if (phase == 3 || !isVisible()) {
        m_points.clear();
        m_frames.stop();
        hide();
        return;
    }
    m_points << local(at);
    m_done = true;
    m_hit = !what.isEmpty();
    m_said = shape.isEmpty() ? QString() : m_hit ? shape + QStringLiteral("   ") + what : shape + QStringLiteral("   no macro has this gesture");
    update();
    fade();
}

void GestureTrail::fade() {
    if (!Motion::on()) {
        // without movement it stays a moment, then goes at once
        QTimer::singleShot(m_said.isEmpty() ? 0 : 700, this, [this] {
            if (m_done) hide();
        });
        return;
    }
    m_fadeFrom = Clock::us() / 1000 + (m_said.isEmpty() ? 0 : 450);
    Motion::everyFrame(m_fade, this);
    m_fade.start();
}

void GestureTrail::paintEvent(QPaintEvent *) {
    if (m_points.size() < 2) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(m_opacity);
    QPainterPath path(m_points.first());
    for (int i = 1; i < m_points.size(); ++i) path.lineTo(m_points[i]);
    const QColor c = !m_done || m_hit ? Theme::ACCENT : QColor(0x9a, 0x9a, 0xa4);
    p.setPen(QPen(Theme::alpha(c, .22), 12, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(path);
    p.setPen(QPen(c, 4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(path);
    if (m_said.isEmpty()) return;
    const QFont f = Theme::font(Theme::Type::Strong);
    const QFontMetrics fm(f);
    const QPointF end = m_points.last();
    QRectF box(0, 0, fm.horizontalAdvance(m_said) + 28, fm.height() + 14);
    box.moveCenter(end + QPointF(0, -34));
    box.moveLeft(qBound(4.0, box.left(), width() - box.width() - 4));
    box.moveTop(qBound(4.0, box.top(), height() - box.height() - 4));
    p.setPen(QPen(Theme::BORDER, 1));
    p.setBrush(Theme::PANEL_2);
    p.drawRoundedRect(box, box.height() / 2, box.height() / 2);
    p.setFont(f);
    p.setPen(m_hit ? Theme::TEXT : Theme::TEXT_DIM);
    p.drawText(box, Qt::AlignCenter, m_said);
}
