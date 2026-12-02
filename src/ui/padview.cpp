#include "ui/padview.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QThreadPool>
#include <QToolTip>
#include <QWheelEvent>
#include <cmath>

#include "ui/access.h"
#include "ui/theme.h"

using P3::M3;
using P3::V3;

// ------------------------------------------------------------------------------------------------- PadView
PadView::PadView(QWidget *parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(QStringLiteral("The controller: the arrow keys turn it, Home puts it back"));
    setMouseTracking(true);
    setMinimumSize(320, 200);
    setCursor(Qt::OpenHandCursor);
    m_settle.setSingleShot(true);
    m_settle.setInterval(140);
    connect(&m_settle, &QTimer::timeout, this, [this] { view(false); });
}

// The shape takes a moment the first time.
void PadView::load() {
    const Pads::Type t = m_type;
    if (P3::ready(t)) {
        m_model = P3::model(t);
        m_scene.setModel(m_model);
        view(false);
        return;
    }
    QPointer<PadView> me(this);
    QThreadPool::globalInstance()->start([me, t] {
        P3::model(t);
        if (QCoreApplication *app = QCoreApplication::instance())
            QMetaObject::invokeMethod(app, [me, t] {
                if (me && me->m_type == t) me->load();
            }, Qt::QueuedConnection);
    });
}

void PadView::put(Pads::Type t, const Pads::State &s, quint32 pressed, quint32 seen) {
    if (!m_there || t != m_type) {
        const bool other = t != m_type || !m_model;
        m_there = true;
        m_type = t;
        if (other) {
            m_yaw = m_pitch = 0;
            m_zoom = 1;
            load();
        }
        update();
    }
    P3::Now n;
    n.s = s;
    n.s.battery = -1;  // what can't be seen here
    n.s.charging = false;
    n.s.raw = 0;
    n.pressed = pressed;
    n.seen = seen;
    if (n == m_now && !m_fresh) return;
    m_now = n;
    m_fresh = false;
    if (!m_model) return;
    QElapsedTimer took;
    took.start();
    if (!m_scene.update(m_now)) return;
    update();
    // on a slow PC what moves is drawn with less care, and properly once it rests
    if (!m_rough) m_cost += (double(took.nsecsElapsed()) / 1e6 - m_cost) * 0.15;
    if (m_cost > 9) m_rough ? m_settle.start() : view(true);
}

void PadView::clear() {
    m_there = false;
    update();
}

M3 PadView::turn() const { return M3::x(m_pitch) * M3::y(m_yaw) * (m_model ? m_model->rest : M3()); }

void PadView::view(bool rough) {
    if (!m_model || width() < 20 || height() < 20) return;
    const double d = devicePixelRatioF();
    const auto lin = [](const QColor &c) { return P3::rgb(c.rgb() & 0xffffff); };
    // the lines are what's written here, with a touch of the accent
    const V3 ink = lin(Theme::TEXT), accent = lin(Theme::ACCENT);
    m_scene.setColours({accent, lin(Theme::GOOD), ink, P3::mix(ink, accent, 0.14f)});
    const QSize px(qRound(width() * d), qRound(height() * d));
    const bool huge = px.width() * px.height() > 2400000;
    m_rough = rough;
    m_scene.setView(turn(), px, m_zoom, rough || huge ? 1 : 2, float(d) * (Theme::high() ? 1.6f : 1));
    m_scene.update(m_now);
    if (rough) m_settle.start();
    update();
}

void PadView::setLook(P3::Scene::Look l) {
    if (l == m_scene.look()) return;
    m_scene.setLook(l);
    view(false);
}

void PadView::look(View v) {
    m_yaw = v == Back ? float(M_PI) : v == Left ? 0.75f : v == Right ? -0.75f : 0;
    m_pitch = v == Top ? 0.95f : v == Back ? 0.3f : v == Left || v == Right ? 0.1f : 0;
    m_zoom = 1;
    view(false);
    emit turned();
}

int PadView::bitAt(const QPointF &p) const {
    if (!m_model) return -1;
    const double d = devicePixelRatioF();
    const int i = m_scene.partAt(p * d);
    if (i < 0 || i >= int(m_model->parts.size())) return -1;
    return m_model->parts[size_t(i)].bit;
}

int PadView::buttonAt(const QPointF &p) const {
    if (!m_model) return -1;
    const double d = devicePixelRatioF();
    const int i = m_scene.partAt(p * d);
    if (i < 0 || i >= int(m_model->parts.size())) return -1;
    const P3::Part &part = m_model->parts[size_t(i)];
    if (part.kind != P3::Part::Cross) return part.bit;
    // the cross: which arm, by its own right and up as they're drawn now
    QPointF c, r, u;
    m_scene.spot(i, {0, 0, part.hi.z}, &c);
    m_scene.spot(i, {part.hi.x * 0.6f, 0, part.hi.z}, &r);
    m_scene.spot(i, {0, part.hi.y * 0.6f, part.hi.z}, &u);
    const QPointF a = r - c, b = u - c, v = p * d - c;
    const double det = a.x() * b.y() - a.y() * b.x();
    if (std::abs(det) < 1e-6) return Pads::Up;
    const double x = (v.x() * b.y() - v.y() * b.x()) / det, y = (a.x() * v.y() - a.y() * v.x()) / det;
    return std::abs(x) > std::abs(y) ? (x > 0 ? Pads::Right : Pads::Left) : (y > 0 ? Pads::Up : Pads::Down);
}

bool PadView::where(int bit, QPointF *at) const {
    if (!m_model) return false;
    const double d = devicePixelRatioF();
    for (int i = 0; i < int(m_model->parts.size()); ++i) {
        const P3::Part &part = m_model->parts[size_t(i)];
        QPointF px;
        bool seen = false;
        if (part.kind == P3::Part::Cross && (bit == Pads::Up || bit == Pads::Down || bit == Pads::Left || bit == Pads::Right)) {
            const float x = bit == Pads::Right ? 0.62f : bit == Pads::Left ? -0.62f : 0, y = bit == Pads::Up ? 0.62f : bit == Pads::Down ? -0.62f : 0;
            seen = m_scene.spot(i, {part.hi.x * x, part.hi.y * y, part.hi.z}, &px);
        } else if (part.bit == bit && part.kind != P3::Part::Cross)
            seen = m_scene.spot(i, {(part.lo.x + part.hi.x) / 2, (part.lo.y + part.hi.y) / 2, part.hi.z}, &px);
        else continue;
        if (!seen) return false;
        *at = px / d;
        return true;
    }
    return false;
}

void PadView::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    // nothing behind it: it stands on the page itself
    if (!m_there) return;
    if (!m_model) {
        p.setPen(Theme::TEXT_DIM);
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("One moment…"));
        return;
    }
    const bool lines = m_scene.look() == P3::Scene::Grid;
    if (!lines) {  // something dark needs a little light behind it
        QRadialGradient g(QPointF(width() / 2.0, height() / 2.0), qMin(width() * 0.62, height() * 0.95));
        QColor c = Theme::light() ? Theme::PANEL_2 : Theme::tone(0x3c, 0x3c, 0x44);
        g.setColorAt(0, c);
        c.setAlpha(0);
        g.setColorAt(0.96, c);
        p.fillRect(rect(), g);
    }
    QImage im = m_scene.image();
    const double d = devicePixelRatioF();
    im.setDevicePixelRatio(double(im.width()) / width());
    p.drawImage(QPointF(0, 0), im);
    // ---- what's printed on it
    QFont f(QStringLiteral("Segoe UI"));
    f.setPixelSize(100);
    f.setWeight(QFont::DemiBold);
    const double cap = QFontMetricsF(f).capHeight();
    const auto srgb = [](const V3 &c) {
        const auto u = [](float x) { return qBound(0, qRound(255 * std::pow(x, 1 / 2.2f)), 255); };
        return QColor(u(c.x), u(c.y), u(c.z));
    };
    const QColor dark(0x16, 0x16, 0x18), onAccent = Theme::contrast(Theme::ACCENT, dark) >= Theme::contrast(Theme::ACCENT, Qt::white) ? dark : QColor(Qt::white);
    for (const P3::Part &part : m_model->parts)
        for (const auto &l : part.labels) {
            const QString text = Pads::label(m_type, l.bit);
            if (text.isEmpty() || l.size <= 0) continue;
            QPainterPath path;
            path.addText(0, 0, f, text);
            const QRectF r = path.boundingRect();
            if (r.isEmpty()) continue;
            // a minus or a small sign keeps its size; a tall one isn't taller than the rest
            const double s = l.size / qMax(cap, r.height());
            QPolygonF q;
            if (!m_scene.quad(part, l, float(r.width() * s), float(r.height() * s), &q)) continue;
            for (QPointF &c : q) c /= d;
            QTransform t;
            if (!QTransform::quadToQuad(QPolygonF({r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft()}), q, t)) continue;
            const bool lit = l.lit && (m_now.pressed & Pads::bit(l.bit));
            p.fillPath(t.map(path), lit ? onAccent : lines ? Theme::TEXT : srgb(l.ink));
        }
    // ---- what each button plays, where it can be seen: pushed out from the middle, so that neighbours don't cover each other
    m_shown.clear();
    if (m_labels.isEmpty()) return;
    QFont tf(QStringLiteral("Segoe UI"));
    tf.setPixelSize(11);
    tf.setWeight(QFont::DemiBold);
    p.setFont(tf);
    const QFontMetricsF fm(tf);
    const QPointF mid(width() / 2.0, height() / 2.0);
    QVector<QRectF> taken;
    for (auto it = m_labels.begin(); it != m_labels.end(); ++it) {
        QPointF at;
        if (it.value().isEmpty() || !where(it.key(), &at)) continue;
        QPointF out = at - mid;
        const double len = std::hypot(out.x(), out.y());
        out = len > 1 ? out / len : QPointF(0, -1);
        const QString t = fm.elidedText(it.value(), Qt::ElideRight, 110);
        const QSizeF sz(fm.horizontalAdvance(t) + 10, fm.height() + 4);
        QRectF r(at + out * 16 - QPointF(sz.width() / 2, sz.height() / 2), sz);
        for (int n = 0; n < 6; ++n) {   // past the ones already there
            bool hit = false;
            for (const QRectF &x : std::as_const(taken)) hit |= x.adjusted(-2, -2, 2, 2).intersects(r);
            if (!hit) break;
            r.translate(out * (sz.height() * 0.8));
        }
        taken << r;
        p.setPen(QPen(QColor(Theme::ACCENT.red(), Theme::ACCENT.green(), Theme::ACCENT.blue(), 150), 1));
        p.drawLine(at, r.center());
        p.setPen(QPen(Theme::ACCENT, 1));
        QColor bg = Theme::PANEL;
        bg.setAlpha(235);
        p.setBrush(bg);
        p.drawRoundedRect(r, 4, 4);
        p.setPen(Theme::TEXT);
        p.drawText(r, Qt::AlignCenter, t);
        m_shown.insert(it.key());
    }
}

void PadView::resizeEvent(QResizeEvent *) { view(false); }

void PadView::mousePressEvent(QMouseEvent *e) {
    if (e->button() == Qt::RightButton) {
        emit menuWanted(buttonAt(e->position()), e->globalPosition().toPoint());
        return;
    }
    if (e->button() != Qt::LeftButton) return;
    m_drag = true;
    m_moved = 0;
    m_from = e->position();
    setCursor(Qt::ClosedHandCursor);
}

void PadView::mouseMoveEvent(QMouseEvent *e) {
    if (!m_drag) return;
    const QPointF d = e->position() - m_from;
    m_from = e->position();
    m_moved += std::abs(d.x()) + std::abs(d.y());
    if (m_moved < 5) return;   // not yet: it may be a click
    m_yaw = std::remainder(m_yaw + float(d.x()) * 0.011f, 2 * float(M_PI));
    m_pitch = qBound(-1.5f, m_pitch + float(d.y()) * 0.009f, 1.7f);
    view(true);
    emit turned();
}

void PadView::mouseReleaseEvent(QMouseEvent *e) {
    const bool click = m_drag && m_moved < 5 && e->button() == Qt::LeftButton;
    m_drag = false;
    setCursor(Qt::OpenHandCursor);
    if (click) emit clicked(buttonAt(e->position()));
}

void PadView::mouseDoubleClickEvent(QMouseEvent *) { look(Front); }

void PadView::wheelEvent(QWheelEvent *e) {
    if (!m_model) return e->ignore();
    m_zoom = qBound(0.7f, m_zoom * std::pow(1.0015f, float(e->angleDelta().y())), 3.0f);
    view(true);
    e->accept();
}

void PadView::keyPressEvent(QKeyEvent *e) {
    switch (e->key()) {
    case Qt::Key_Left: m_yaw -= 0.15f; break;
    case Qt::Key_Right: m_yaw += 0.15f; break;
    case Qt::Key_Up: m_pitch = qMax(-1.5f, m_pitch - 0.12f); break;
    case Qt::Key_Down: m_pitch = qMin(1.7f, m_pitch + 0.12f); break;
    case Qt::Key_Plus: m_zoom = qMin(3.0f, m_zoom * 1.12f); break;
    case Qt::Key_Minus: m_zoom = qMax(0.7f, m_zoom / 1.12f); break;
    case Qt::Key_Home: return look(Front);
    default: return QWidget::keyPressEvent(e);
    }
    view(true);
    emit turned();
}

bool PadView::event(QEvent *e) {
    if (e->type() == QEvent::ToolTip) {
        auto *h = static_cast<QHelpEvent *>(e);
        const int b = bitAt(h->pos());
        if (b < 0) QToolTip::hideText();
        else {
            const QString l = Pads::label(m_type, b);
            const int n = m_counts.value(b);
            QToolTip::showText(h->globalPos(), QStringLiteral("%1   (%2 in macros)\n%3").arg(l.isEmpty() ? Keys::label(Pads::code(b)) : l, Keys::name(Pads::code(b)), n ? QStringLiteral("pressed %1 times").arg(n) : QStringLiteral("not pressed yet")), this);
        }
        return true;
    }
    if (e->type() == QEvent::DevicePixelRatioChange) view(false);
    return QWidget::event(e);
}

// ----------------------------------------------------------------------------------------------- StickView
StickView::StickView(const QString &name, QWidget *parent) : QWidget(parent) {
    setAccessibleName(name);
    setMinimumSize(140, 140);
}

void StickView::put(double x, double y, bool pressed, qint64 us) {
    m_check.put(x, y, us);
    if (x == m_x && y == m_y && pressed == m_pressed) return;
    if (m_trail.isEmpty() || std::hypot(m_trail.last().x() - x, m_trail.last().y() - y) > 0.01 / m_zoom) m_trail.append({x, y});
    while (m_trail.size() > 90) m_trail.removeFirst();
    m_x = x, m_y = y;
    m_pressed = pressed;
    update();
}

void StickView::clear() {
    m_trail.clear();
    m_check.clear();
    update();
}

void StickView::setDead(double d) {
    m_dead = d;
    update();
}

void StickView::setGrid(Grid g) {
    m_grid = g;
    m_back = QPixmap();
    update();
}

void StickView::setZoom(double z) {
    m_zoom = qBound(1.0, z, 20.0);
    m_back = QPixmap();
    update();
}

double StickView::step(double zoom) { return zoom >= 8 ? 0.01 : zoom >= 4 ? 0.025 : zoom >= 2 ? 0.05 : 0.1; }

double StickView::radius() const { return qMin(width(), height()) / 2.0 - (m_grid == Plain ? 10 : 22); }

// What doesn't move is drawn once.
void StickView::drawGrid() {
    const double d = devicePixelRatioF();
    m_back = QPixmap(size() * d);
    m_back.setDevicePixelRatio(d);
    m_back.fill(Qt::transparent);
    QPainter p(&m_back);
    p.setRenderHint(QPainter::Antialiasing);
    const double r = radius(), full = r * m_zoom;  // full: from 0 to 1
    const QPointF c(width() / 2.0, height() / 2.0);
    const QRectF box(c.x() - r, c.y() - r, 2 * r, 2 * r);
    const QColor faint = Theme::tone(0x1e, 0x1e, 0x21), thin = Theme::tone(0x2d, 0x2d, 0x32), strong = Theme::tone(0x44, 0x44, 0x4b), axis = Theme::tone(0x5a, 0x5a, 0x62);
    p.setPen(QPen(strong, 1));
    p.setBrush(Theme::FIELD);
    p.drawRoundedRect(box.adjusted(-3, -3, 3, 3), 5, 5);
    QFont f(QStringLiteral("Segoe UI"));
    f.setPixelSize(9);
    p.setFont(f);
    const double st = step(m_zoom), reach = 1 / m_zoom;
    const int n = int(std::ceil(reach / st - 1e-6));
    p.save();
    QPainterPath clip;
    clip.addRoundedRect(box.adjusted(-3, -3, 3, 3), 5, 5);
    p.setClipPath(clip);
    const bool squares = m_grid == Both || m_grid == Squares, circles = m_grid == Both || m_grid == Circles;
    const auto kind = [](int i) { return i % 10 == 0 ? 2 : i % 5 == 0 ? 1 : 0; };  // every fifth a little, every tenth much stronger
    if (squares) {
        // twice as many lines where there is room for them
        if (full * st > 16) {
            p.setPen(QPen(faint, 0.6));
            for (int i = -n; i < n; ++i) {
                const double v = (i + 0.5) * st * full;
                p.drawLine(QPointF(c.x() + v, box.top()), QPointF(c.x() + v, box.bottom()));
                p.drawLine(QPointF(box.left(), c.y() + v), QPointF(box.right(), c.y() + v));
            }
        }
        for (int i = -n; i <= n; ++i) {
            if (!i) continue;
            const double v = i * st * full;
            p.setPen(QPen(kind(i) == 2 ? strong : kind(i) == 1 ? thin.lighter(125) : thin, kind(i) ? 1 : 0.8));
            p.drawLine(QPointF(c.x() + v, box.top()), QPointF(c.x() + v, box.bottom()));
            p.drawLine(QPointF(box.left(), c.y() + v), QPointF(box.right(), c.y() + v));
        }
    }
    if (circles) {
        p.setBrush(Qt::NoBrush);
        for (int i = 1; i <= int(n * 1.42) + 1; ++i) {
            if (i * st > 1.0001) break;
            p.setPen(QPen(kind(i) == 2 ? strong : kind(i) == 1 ? strong.darker(112) : thin, kind(i) ? 1 : 0.8));
            p.drawEllipse(c, i * st * full, i * st * full);
        }
        for (int a = 0; a < 360; a += 15) {  // towards every 15 degrees
            const double t = a * M_PI / 180, in = a % 45 ? st * full * 2 : 0;
            p.setPen(QPen(a % 90 == 0 ? axis : a % 45 == 0 ? strong : thin, a % 45 ? 0.7 : 1));
            p.drawLine(c + QPointF(std::sin(t) * in, -std::cos(t) * in), c + QPointF(std::sin(t) * full, -std::cos(t) * full));
        }
        if (m_zoom < 1.5)  // and the degrees at the edge
            for (int a = 0; a < 360; a += 5) {
                const double t = a * M_PI / 180, l = a % 15 ? 3 : 6;
                p.setPen(QPen(a % 15 ? strong : axis, 1));
                p.drawLine(c + QPointF(std::sin(t) * (full - l), -std::cos(t) * (full - l)), c + QPointF(std::sin(t) * full, -std::cos(t) * full));
            }
    }
    p.setPen(QPen(axis, 1));
    p.drawLine(QPointF(box.left(), c.y()), QPointF(box.right(), c.y()));
    p.drawLine(QPointF(c.x(), box.top()), QPointF(c.x(), box.bottom()));
    p.setPen(QPen(axis, 1.5));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(c, full, full);
    p.restore();
    if (m_grid == Plain) return;
    // ---- numbers
    p.setPen(Theme::TEXT_DIM);
    const int every = 2 * r / (2 * reach / st) < 22 ? 5 : 2;
    for (int i = -n; i <= n; ++i) {
        const double v = i * st;
        if (std::abs(v) > reach + 1e-6 || (i % every && std::abs(i) != n) || (std::abs(i) != n && n - std::abs(i) < every * 0.6)) continue;
        const QString t = i == 0 ? QStringLiteral("0") : QString::number(v, 'f', st < 0.05 ? 2 : st < 0.1 ? 2 : 1);
        p.drawText(QRectF(c.x() + v * full - 20, box.bottom() + 4, 40, 12), Qt::AlignCenter, t);
        p.drawText(QRectF(box.left() - 27, c.y() - v * full - 6, 22, 12), Qt::AlignRight | Qt::AlignVCenter, t);
    }
    if (circles && m_zoom < 1.5) {
        for (int a = 0; a < 360; a += 45) {
            const double t = a * M_PI / 180, at = r * 0.90;
            const QPointF q = c + QPointF(std::sin(t) * at, -std::cos(t) * at);
            const QString s = QStringLiteral("%1°").arg(a);
            const QRectF b(q.x() - 14, q.y() - 6, 28, 12);
            p.setPen(Theme::TEXT_DIM);
            p.drawText(b.translated(a % 180 == 0 ? 15 : 0, a % 180 == 90 ? -8 : 0), Qt::AlignCenter, s);
        }
        for (int i = 25; i < 100; i += 25) p.drawText(QRectF(c.x() + full * i / 100 * 0.707 + 1, c.y() + full * i / 100 * 0.707 - 11, 30, 11), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("%1 %").arg(i));
    }
}

void StickView::paintEvent(QPaintEvent *) {
    if (m_back.isNull() || qAbs(m_back.devicePixelRatio() - devicePixelRatioF()) > 0.01) drawGrid();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.drawPixmap(0, 0, m_back);
    const double r = radius(), full = r * m_zoom;
    const QPointF c(width() / 2.0, height() / 2.0);
    const QRectF box = QRectF(c.x() - r, c.y() - r, 2 * r, 2 * r).adjusted(-3, -3, 3, 3);
    const auto at = [&](double x, double y) { return QPointF(c.x() + x * full, c.y() - y * full); };
    p.setClipRect(box);
    if (m_dead > 0) {
        QColor z = Theme::TEXT_DIM;
        z.setAlpha(26);
        p.setPen(QPen(Theme::TEXT_DIM, 1, Qt::DashLine));
        p.setBrush(z);
        p.drawEllipse(c, full * m_dead, full * m_dead);
    }
    // how far it got all around
    const auto &e = m_check.edge();
    QPainterPath edge;
    bool on = false;
    for (int i = 0; i <= e.size(); ++i) {
        const double v = e[i % e.size()];
        const double a = (i % e.size() + 0.5) / double(e.size()) * 2 * M_PI - M_PI;
        const QPointF q = at(std::cos(a) * v, std::sin(a) * v);
        if (v <= 0) on = false;
        else if (!on) edge.moveTo(q), on = true;
        else edge.lineTo(q);
    }
    p.setPen(QPen(Theme::ACCENT_2, 1.6));
    p.setBrush(Qt::NoBrush);
    p.drawPath(edge);
    for (int i = 1; i < m_trail.size(); ++i) {
        QColor t = Theme::ACCENT;
        t.setAlphaF(0.55 * i / m_trail.size());
        p.setPen(QPen(t, 2));
        p.drawLine(at(m_trail[i - 1].x(), m_trail[i - 1].y()), at(m_trail[i].x(), m_trail[i].y()));
    }
    // ---- where it is, also on both axes
    const QPointF q = at(m_x, m_y);
    QColor l = Theme::ACCENT;
    l.setAlpha(150);
    p.setPen(QPen(l, 1, Qt::DotLine));
    p.drawLine(QPointF(q.x(), box.top()), QPointF(q.x(), box.bottom()));
    p.drawLine(QPointF(box.left(), q.y()), QPointF(box.right(), q.y()));
    if (std::hypot(m_x, m_y) > 0.02 / m_zoom) {
        p.setPen(QPen(Theme::ACCENT, 1.4));
        p.drawLine(c, q);
    }
    p.setPen(QPen(m_pressed ? Theme::TEXT : Theme::tone(0x14, 0x14, 0x14), m_pressed ? 2 : 1));
    p.setBrush(Theme::ACCENT);
    p.drawEllipse(q, 5.5, 5.5);
    p.setClipping(false);
    const auto tri = [&](QPointF a, QPointF b, QPointF d) {
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::ACCENT);
        p.drawPolygon(QPolygonF({a, b, d}));
    };
    if (box.left() < q.x() && q.x() < box.right()) tri({q.x(), box.bottom() - 1}, {q.x() - 4, box.bottom() + 5}, {q.x() + 4, box.bottom() + 5});
    if (box.top() < q.y() && q.y() < box.bottom()) tri({box.left() + 1, q.y()}, {box.left() - 5, q.y() - 4}, {box.left() - 5, q.y() + 4});
    if (m_pressed) {
        p.setPen(QPen(Theme::ACCENT, 2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
    }
}

// --------------------------------------------------------------------------------------------- TriggerView
TriggerView::TriggerView(const QString &name, QWidget *parent) : QWidget(parent) {
    setAccessibleName(name);
    setMinimumSize(58, 140);
}

void TriggerView::put(double v) {
    if (v == m_v) return;
    m_v = v;
    m_most = qMax(m_most, v);
    update();
}

void TriggerView::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r(width() / 2.0 - 6, 8, 26, height() - 16);
    QFont f(QStringLiteral("Segoe UI"));
    f.setPixelSize(9);
    p.setFont(f);
    p.setPen(QPen(Theme::tone(0x3a, 0x3a, 0x40), 1));
    p.setBrush(Theme::FIELD);
    p.drawRoundedRect(r, 6, 6);
    if (m_v > 0) {
        QPainterPath clip;
        clip.addRoundedRect(r, 6, 6);
        p.save();
        p.setClipPath(clip);
        p.fillRect(QRectF(r.left(), r.bottom() - r.height() * m_v, r.width(), r.height() * m_v), Theme::ACCENT);
        p.restore();
    }
    for (int k = 0; k <= 20; ++k) {  // every 5 percent
        const double y = r.bottom() - r.height() * k / 20;
        const bool ten = k % 2 == 0, big = k % 5 == 0;
        p.setPen(QPen(big ? Theme::TEXT_DIM : Theme::tone(0x55, 0x55, 0x5c), 1));
        p.drawLine(QPointF(r.left() - (big ? 8 : ten ? 5 : 3), y), QPointF(r.left() - 1, y));
        if (big) p.drawText(QRectF(0, y - 6, r.left() - 10, 12), Qt::AlignRight | Qt::AlignVCenter, QString::number(k * 5));
    }
    if (m_most > 0) {
        p.setPen(QPen(Theme::ACCENT_2, 1.6));
        const double y = r.bottom() - r.height() * m_most;
        p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
    }
}
