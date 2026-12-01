#include "ui/overlay.h"

#include <QApplication>
#include <QEventLoop>
#include <QKeyEvent>
#include <QPainter>
#include <QPointer>
#include <QScreen>
#include <QThread>
#include <QWidget>

#include "engine/screen.h"
#include "engine/winutil.h"
#include "ui/theme.h"

namespace Overlay {

namespace {
struct Session {
    Kind kind;
    QImage shot;                    // of the whole desktop
    QPoint origin;
    QVector<Win::Info> windows;     // from front to back
    QPoint from, at;                // physical
    bool dragging = false;
    Result result;
    QEventLoop loop;
    QVector<QWidget *> covers;

    const Win::Info *windowAt(QPoint p) const {
        for (const auto &w : windows)
            if (w.rect.contains(p)) return &w;
        return nullptr;
    }
    void refresh() {
        for (QWidget *w : covers) w->update();
    }
};

class Cover : public QWidget {  // one per screen, so that each can have its own scaling
public:
    Cover(Session *s, QScreen *screen) : s(s), m_screen(screen) {
        setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool);
        setAttribute(Qt::WA_OpaquePaintEvent);
        setMouseTracking(true);
        setCursor(Qt::CrossCursor);
        setScreen(screen);
        setGeometry(screen->geometry());
    }
    // a screen's corner is in physical pixels; only what's inside it is scaled
    QPoint phys(QPointF local) const { return m_screen->geometry().topLeft() + (local * m_screen->devicePixelRatio()).toPoint(); }
    QRectF local(const QRect &r) const {
        const double k = m_screen->devicePixelRatio();
        return QRectF(QPointF(r.topLeft() - m_screen->geometry().topLeft()) / k, QSizeF(r.size()) / k);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const double k = m_screen->devicePixelRatio();
        const QRect mine(m_screen->geometry().topLeft(), (QSizeF(size()) * k).toSize());
        p.drawImage(rect(), s->shot, mine.translated(-s->origin));
        p.fillRect(rect(), QColor(0, 0, 0, s->kind == Color || s->kind == Point ? 40 : 110));
        auto hole = [&](const QRect &r) {
            p.drawImage(local(r), s->shot, QRectF(r.translated(-s->origin)));
            p.setPen(QPen(Theme::ACCENT, 2));
            p.setBrush(Qt::NoBrush);
            p.drawRect(local(r).adjusted(-1, -1, 1, 1));
        };
        if (s->kind == Window) {
            if (const auto *w = s->windowAt(s->at)) {
                hole(w->rect);
                label(p, local(w->rect).topLeft() + QPointF(8, 8), QStringLiteral("%1   %2").arg(w->exe, w->title.left(60)));
            }
        } else if ((s->kind == Region || s->kind == Picture) && s->dragging) {
            const QRect r = QRect(s->from, s->at).normalized();
            hole(r);
            label(p, local(r).bottomLeft() + QPointF(0, 8), QStringLiteral("%1, %2   %3 × %4").arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height()));
        }
        if (mine.contains(s->at) && s->kind != Window) {
            const QPointF c = local(QRect(s->at, QSize(1, 1))).topLeft();
            p.setPen(QPen(QColor(255, 122, 61, 150), 1));
            p.drawLine(QPointF(c.x(), 0), QPointF(c.x(), height()));
            p.drawLine(QPointF(0, c.y()), QPointF(width(), c.y()));
            magnifier(p, c);
        }
        const char *hint = s->kind == Region || s->kind == Picture ? "Drag over the area" : s->kind == Window ? "Click a window" : s->kind == Color ? "Click a colour" : "Click a point";
        label(p, QPointF(width() / 2.0 - 110, 18), QString::fromLatin1(hint) + QStringLiteral("   ·   Esc cancels"));
    }
    void label(QPainter &p, QPointF at, const QString &t) {
        QFont f(QStringLiteral("Segoe UI"));
        f.setPixelSize(13);
        p.setFont(f);
        const QRectF r = QRectF(at, QSizeF(p.fontMetrics().horizontalAdvance(t) + 20, 26));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(18, 18, 20, 235));
        p.drawRoundedRect(r, 5, 5);
        p.setPen(Theme::TEXT);
        p.drawText(r, Qt::AlignCenter, t);
    }
    void magnifier(QPainter &p, QPointF c) {
        const int n = 15, z = 9, w = n * z;
        QPointF o = c + QPointF(22, 22);
        if (o.x() + w + 10 > width()) o.setX(c.x() - w - 30);
        if (o.y() + w + 40 > height()) o.setY(c.y() - w - 60);
        p.setRenderHint(QPainter::SmoothPixmapTransform, false);
        p.setPen(QPen(Theme::tone(0x3a, 0x3a, 0x40), 1));
        p.setBrush(QColor(18, 18, 20));
        p.drawRoundedRect(QRectF(o.x() - 5, o.y() - 5, w + 10, w + 36), 6, 6);
        p.drawImage(QRectF(o, QSizeF(w, w)), s->shot, QRectF(QPointF(s->at - s->origin) - QPointF(n / 2, n / 2), QSizeF(n, n)));
        p.setPen(QPen(Theme::ACCENT, 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(o.x() + n / 2 * z, o.y() + n / 2 * z, z, z));
        const QColor col = s->shot.rect().contains(s->at - s->origin) ? s->shot.pixelColor(s->at - s->origin) : QColor();
        QFont f(QStringLiteral("Consolas"));
        f.setPixelSize(12);
        p.setFont(f);
        p.setPen(Theme::TEXT);
        p.drawText(QRectF(o.x() + 18, o.y() + w + 2, w, 24), Qt::AlignVCenter, QStringLiteral("%1,%2 %3").arg(s->at.x()).arg(s->at.y()).arg(col.name().toUpper()));
        p.fillRect(QRectF(o.x(), o.y() + w + 8, 12, 12), col);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        s->at = phys(e->position());
        s->refresh();
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton) return s->loop.quit();
        s->at = s->from = phys(e->position());
        if (s->kind == Region || s->kind == Picture) s->dragging = true;
        s->refresh();
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton) return;
        s->at = phys(e->position());
        Result &r = s->result;
        r.point = s->at;
        if (const auto *w = s->windowAt(s->at)) {
            r.inWindow = s->at - w->rect.topLeft();
            r.window = Win::specFor(*w);
        } else r.inWindow = s->at;
        const QPoint i = s->at - s->origin;
        if (s->shot.rect().contains(i)) r.color = s->shot.pixelColor(i);
        if (s->kind == Region || s->kind == Picture) {
            r.region = QRect(s->from, s->at).normalized().intersected(QRect(s->origin, s->shot.size()));
            s->dragging = false;
            if (r.region.width() < 3 || r.region.height() < 3) return s->refresh();
            r.image = s->shot.copy(r.region.translated(-s->origin));
        }
        r.ok = s->kind != Window || !r.window.isEmpty();
        s->loop.quit();
    }
    void keyPressEvent(QKeyEvent *e) override {
        if (e->key() == Qt::Key_Escape) return s->loop.quit();
        // arrow keys move by single pixels
        const QPoint d(e->key() == Qt::Key_Left ? -1 : e->key() == Qt::Key_Right ? 1 : 0, e->key() == Qt::Key_Up ? -1 : e->key() == Qt::Key_Down ? 1 : 0);
        if (!d.isNull()) {
            POINT_move(d);
            s->refresh();
        }
    }

private:
    void POINT_move(QPoint d) {
        const QPoint l = mapToGlobal((QPointF(s->at + d - m_screen->geometry().topLeft()) / m_screen->devicePixelRatio()).toPoint());
        QCursor::setPos(m_screen, l);
        s->at += d;
    }
    Session *s;
    QScreen *m_screen;
};
}  // namespace

Result pick(Kind k, QWidget *parent) {
    Session s;
    s.kind = k;
    // out of the way first
    QVector<QPointer<QWidget>> hidden;  // one may be closed meanwhile
    for (QWidget *w : QApplication::topLevelWidgets())
        if (w->isVisible() && w->windowType() != Qt::ToolTip && !w->property("stay").toBool()) hidden.append(w);
    for (const auto &w : std::as_const(hidden)) w->setWindowOpacity(0);
    QApplication::processEvents();
    QThread::msleep(160);
    s.shot = Screen::grab({});
    s.origin = Screen::desktop().topLeft();
    s.at = s.origin;
    const quint32 me = quint32(QCoreApplication::applicationPid());
    for (const auto &w : Win::list())
        if (w.pid != me && w.rect.width() > 1) s.windows.append(w);
    for (QScreen *sc : QGuiApplication::screens()) {
        auto *c = new Cover(&s, sc);
        s.covers.append(c);
        c->show();
    }
    if (!s.covers.isEmpty()) {
        s.covers.first()->activateWindow();
        s.covers.first()->setFocus();
    }
    s.loop.exec();
    qDeleteAll(s.covers);
    for (const auto &w : std::as_const(hidden))
        if (w) w->setWindowOpacity(1);
    if (parent) parent->window()->activateWindow();
    return s.result;
}
}  // namespace Overlay
