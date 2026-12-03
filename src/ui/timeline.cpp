#include "ui/timeline.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QToolButton>
#include <QWheelEvent>
#include <cmath>

#include "core/defs.h"
#include "ui/theme.h"

// ------------------------------------------------------------------------------------------------- editing
namespace TimelineEdit {

static bool isDelay(const Action &a) { return a.type == QLatin1String("delay"); }
static bool fixedDelay(const Action &a) { return isDelay(a) && a.p.value("ms").isDouble() && a.p.value("max").toDouble() <= a.p.value("ms").toDouble(); }

// The delays right before (after = false) or after a row: how long they are, and whether they can be changed.
struct Gap {
    QVector<int> rows;
    double ms = 0;
    bool fixed = true;
};

static Gap gap(const Actions &a, int row, bool after) {
    Gap g;
    for (int i = after ? row + 1 : row - 1; i >= 0 && i < a.size() && isDelay(a[i]); i += after ? 1 : -1) {
        g.rows.append(i);
        g.fixed &= fixedDelay(a[i]);
        g.ms += a[i].p.value("ms").toDouble();
    }
    std::sort(g.rows.begin(), g.rows.end());
    return g;
}

// Sets a gap to a new length. Rows after it may shift by one; `row` is kept pointing at the same action.
static void setGap(Actions &a, int &row, bool after, double ms) {
    Gap g = gap(a, row, after);
    double diff = ms - g.ms;
    if (g.rows.isEmpty()) {
        if (ms <= 0) return;
        a.insert(after ? row + 1 : row, makeAction(QStringLiteral("delay"), {{"ms", ms}}));
        if (!after) ++row;
        return;
    }
    for (int i = int(g.rows.size()) - 1; i >= 0 && std::abs(diff) > 1e-9; --i) {
        Action &d = a[g.rows[i]];
        const double was = d.p.value("ms").toDouble(), now = qMax(0.0, was + diff);
        d.p["ms"] = std::round(now * 1000) / 1000;
        diff -= now - was;
    }
}

double shift(Actions &a, int row, double dt, bool ripple) {
    const Gap before = gap(a, row, false), after = gap(a, row, true);
    if (!before.fixed) return 0;
    const bool last = row + 1 + after.rows.size() >= a.size();
    dt = qMax(dt, -before.ms);
    if (!ripple && !last) {
        if (!after.fixed) return 0;
        dt = qMin(dt, after.ms);
    }
    dt = std::round(dt);
    if (dt == 0) return 0;
    int r = row;
    if (!ripple && !last) setGap(a, r, true, after.ms - dt);
    setGap(a, r, false, before.ms + dt);
    return dt;
}

double stretch(Actions &a, int row, int up, double dt, bool ripple) {
    dt = std::round(dt);
    if (up >= 0) return shift(a, up, dt, ripple);  // the release is an action of its own
    const char *key = a[row].p.contains(QStringLiteral("hold")) ? "hold" : a[row].p.contains(QStringLiteral("ms")) ? "ms" : nullptr;
    if (!key || !a[row].p.value(QLatin1String(key)).isDouble()) return 0;
    const double was = a[row].p.value(QLatin1String(key)).toDouble();
    const Gap after = gap(a, row, true);
    const bool last = row + 1 + after.rows.size() >= a.size();
    dt = qMax(dt, -was);
    if (!ripple && !last) {
        if (!after.fixed) return 0;
        dt = qMin(dt, after.ms);
    }
    if (dt == 0) return 0;
    a[row].p[QLatin1String(key)] = was + dt;
    int r = row;
    if (!ripple && !last) setGap(a, r, true, after.ms - dt);
    return dt;
}
}  // namespace TimelineEdit

// --------------------------------------------------------------------------------------------------- view
TimelineView::TimelineView(Document *d, QWidget *parent) : QWidget(parent), m_d(d) {
    setAccessibleName(QStringLiteral("Timeline"));
    setAccessibleDescription(QStringLiteral("The same actions as in the list, over time"));
    setMouseTracking(true);
    setMinimumHeight(120);
    setFocusPolicy(Qt::ClickFocus);
    connect(d, &Document::changed, this, &TimelineView::rebuild);
    connect(d, &Document::opened, this, [this] {
        m_fitted = true;
        m_playhead = 0;
        m_vscroll = 0;
    });
    rebuild();
}

QString TimelineView::timecode(double ms) {
    const qint64 t = qint64(qMax(0.0, ms));
    return QStringLiteral("%1:%2.%3").arg(t / 60000, 2, 10, QLatin1Char('0')).arg(t / 1000 % 60, 2, 10, QLatin1Char('0')).arg(t % 1000, 3, 10, QLatin1Char('0'));
}

QString TimelineView::label(double t) const { return m_frames ? QStringLiteral("frame %1").arg(qRound64(qMax(0.0, t)) + 1) : timecode(t); }

void TimelineView::rebuild() {
    const Playback play = m_d->play();
    if (const bool f = play.frames && !play.max; f != m_frames) {
        m_frames = f;
        m_fitted = true;
        m_playhead = 0;
    }
    m_bars.clear();
    m_spans.clear();
    m_lanes.clear();
    const Actions &a = m_d->actions();
    const QVector<int> depth = depths(a);
    double t = 0;
    m_times = Frames::times(a, play, &m_total);
    int maxDepth = 0;
    // ---- lanes in a steady order: keys as they appear, then buttons, movement, text, the rest
    QStringList keys, buttons;
    bool move = false, text = false, other = false;
    auto laneName = [](const Action &x) -> QString {
        const QString ty = x.type;
        if (ty == QLatin1String("key.tap")) return Keys::name(Keys::Combo::parse(x.p.value("keys").toString()).code);
        if (ty == QLatin1String("key.down") || ty == QLatin1String("key.up")) return x.p.value("key").toString();
        if (ty == QLatin1String("mouse.click") || ty == QLatin1String("mouse.down") || ty == QLatin1String("mouse.up")) return x.p.value("button").toString();
        if (ty == QLatin1String("mouse.move") || ty == QLatin1String("mouse.path") || ty == QLatin1String("mouse.turn") || ty == QLatin1String("mouse.drag")) return QStringLiteral("\1move");
        if (ty == QLatin1String("mouse.scroll")) return QStringLiteral("\1move");
        if (ty == QLatin1String("text.type")) return QStringLiteral("\1text");
        const Def *d = actionDefs().find(ty);
        if (ty == QLatin1String("delay") || ty == QLatin1String("wait.frame") || (d && d->block != Block::None) || (ty.startsWith(QLatin1String("flow.")) && ty != QLatin1String("flow.call"))) return {};
        return QStringLiteral("\1other");
    };
    for (const Action &x : a) {
        const QString n = laneName(x);
        if (n.isEmpty()) continue;
        if (n == QLatin1String("\1move")) move = true;
        else if (n == QLatin1String("\1text")) text = true;
        else if (n == QLatin1String("\1other")) other = true;
        else if (x.type.startsWith(QLatin1String("mouse"))) {
            if (!buttons.contains(n)) buttons << n;
        } else if (!keys.contains(n)) keys << n;
    }
    m_lanes = keys + buttons;
    if (move) m_lanes << QStringLiteral("\1move");
    if (text) m_lanes << QStringLiteral("\1text");
    if (other) m_lanes << QStringLiteral("\1other");

    QHash<QString, int> open;  // lane → bar that isn't let go yet
    QVector<int> blocks;
    for (int i = 0; i < a.size(); ++i) {
        const Action &x = a[i];
        const Def *d = actionDefs().find(x.type);
        t = m_times[i];
        if (!d) continue;
        const double dur = Frames::duration(x, play);
        if (d->block == Block::Open) {
            blocks.append(int(m_spans.size()));
            m_spans.append({i, t, t, depth[i], actionDefs().summary(x.type, x.p, m_d->library())});
            maxDepth = qMax(maxDepth, depth[i] + 1);
        } else if (d->block == Block::Close && !blocks.isEmpty()) m_spans[blocks.takeLast()].t1 = t;
        const QString lane = laneName(x);
        if (!lane.isEmpty()) {
            const int l = int(m_lanes.indexOf(lane));
            const QColor col = lane.startsWith(QLatin1Char('\1')) ? (lane == QLatin1String("\1move") ? Theme::CLIP_BLUE : lane == QLatin1String("\1text") ? Theme::tone(0x7a, 0x5a, 0x2c) : Theme::tone(0x4a, 0x4a, 0x54))
                             : x.type.startsWith(QLatin1String("mouse")) ? Theme::CLIP_BLUE : Theme::tone(0xa8, 0x4f, 0x27);
            if (x.type.endsWith(QLatin1String(".up"))) {
                if (open.contains(lane)) {
                    Bar &b = m_bars[open.take(lane)];
                    b.up = i;
                    b.t1 = t;
                } else m_bars.append({i, -1, t, t, l, QStringLiteral("▲"), col, false, x.on});
            } else {
                QString txt = x.type == QLatin1String("key.tap") ? x.p.value("keys").toString() : x.type.startsWith(QLatin1String("key")) || x.type == QLatin1String("mouse.down") ? Keys::label(Keys::fromName(lane)) : actionDefs().summary(x.type, x.p, m_d->library());
                if (lane == QLatin1String("\1other")) txt = d->name;
                m_bars.append({i, -1, t, t + dur, l, txt, col, x.type != QLatin1String("mouse.path") && (dur > 0 || x.p.contains(QStringLiteral("hold"))), x.on});
                if (x.type.endsWith(QLatin1String(".down"))) open.insert(lane, int(m_bars.size()) - 1);
            }
        }
    }
    t = m_total;
    for (auto it = open.begin(); it != open.end(); ++it) m_bars[it.value()].t1 = t;
    for (Bar &b : m_bars)
        if (b.up >= 0) b.resizable = true;
    for (const int s : blocks) m_spans[s].t1 = t;
    m_spanH = maxDepth ? maxDepth * 15 + 4 : 0;
    if (m_fitted && m_drag < 0) fit();
    update();
    emit viewChanged();
}

double TimelineView::timeOf(int row) const { return row >= 0 && row < m_times.size() ? m_times[row] : 0; }
double TimelineView::visibleMs() const { return qMax(1.0, (width() - HEAD) / m_pps); }

int TimelineView::rowAtTime(double t) const {
    int best = -1;
    for (int i = 0; i < m_times.size(); ++i)
        if (m_times[i] <= t + 0.5) best = i;
    return best;
}

void TimelineView::setPlayhead(double v) {
    if (std::abs(v - m_playhead) < 0.01) return;
    m_playhead = v;
    const double px = x(v);
    if (px > width() - 20 || px < HEAD) setScroll(v - visibleMs() * 0.1);
    update();
}

void TimelineView::setSelected(const QVector<int> &rows) {
    m_sel = QSet<int>(rows.begin(), rows.end());
    update();
}

void TimelineView::fit() {
    m_fitted = true;
    m_scroll = 0;
    m_pps = m_total > 0 ? qBound(0.0005, (width() - HEAD - 40) / m_total, m_frames ? 60.0 : 8.0) : m_frames ? 18 : 0.3;
    update();
    emit viewChanged();
}

void TimelineView::zoom(double f, double px) {
    if (px < HEAD) px = HEAD + (width() - HEAD) / 2;
    const double t = ms(px);
    m_pps = qBound(0.0005, m_pps * f, m_frames ? 120.0 : 40.0);
    m_fitted = false;
    setScroll(t - (px - HEAD) / m_pps);
}

void TimelineView::setScroll(double v) {
    m_scroll = qBound(0.0, v, qMax(0.0, m_total - visibleMs() * 0.5));
    update();
    emit viewChanged();
}

void TimelineView::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const double W = width(), H = height();
    p.fillRect(rect(), Theme::tone(0x14, 0x14, 0x16));
    QFont small(QStringLiteral("Segoe UI")), mono(QStringLiteral("Consolas")), bold(QStringLiteral("Segoe UI"));
    small.setPixelSize(11);
    mono.setPixelSize(10);
    bold.setPixelSize(11);
    bold.setWeight(QFont::DemiBold);

    p.save();
    p.setClipRect(QRectF(0, RULER, W, H - RULER));
    for (int l = 0; l < m_lanes.size(); ++l) p.fillRect(QRectF(HEAD, laneY(l) + 1, W, LANE - 2), Theme::tone(0x1b, 0x1b, 0x1e));
    if (m_frames && m_pps >= 7) {  // every single frame
        p.setClipRect(QRectF(HEAD, RULER, W - HEAD, H - RULER));
        for (double f = std::floor(m_scroll); f <= ms(W); f += 1) p.fillRect(QRectF(x(f), RULER, 1, H), QColor(255, 255, 255, qRound64(f + 1) % 10 ? 10 : 24));
    }
    // ---- blocks
    p.setClipRect(QRectF(HEAD, RULER, W - HEAD, H - RULER));
    for (const Span &s : m_spans) {
        const double a = x(s.t0), b = qMax(a + 3, x(s.t1));
        if (b < HEAD || a > W) continue;
        const QRectF r(a, RULER + 3 + s.depth * 15 - m_vscroll, b - a, 13);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(179, 148, 255, 46));
        p.drawRoundedRect(r, 3, 3);
        p.fillRect(QRectF(r.left(), r.top(), 2, r.height()), QColor(179, 148, 255, 160));
        p.fillRect(QRectF(r.left(), r.bottom(), 1, H), QColor(179, 148, 255, 24));
        p.fillRect(QRectF(r.right(), r.bottom(), 1, H), QColor(179, 148, 255, 24));
        p.setFont(mono);
        p.setPen(Theme::tone(0xc9, 0xb6, 0xff));
        p.drawText(QRectF(qMax(r.left(), HEAD) + 6, r.top(), r.width(), r.height()), Qt::AlignVCenter, QFontMetrics(mono).elidedText(s.text, Qt::ElideRight, int(r.width()) - 8));
    }
    // ---- bars
    for (int i = 0; i < m_bars.size(); ++i) {
        const Bar &b = m_bars[i];
        const double a = x(b.t0);
        double e = x(b.t1);
        const bool point = b.t1 <= b.t0;
        if (point) e = a + 8;
        e = qMax(e, a + 4);
        if (e < HEAD || a > W) continue;
        const bool sel = m_sel.contains(b.row) || (b.up >= 0 && m_sel.contains(b.up));
        const QRectF r(a, laneY(b.lane) + 2, e - a, LANE - 4);
        p.setOpacity(b.on ? 1 : 0.35);
        QColor c = b.color;
        if (sel) c = c.lighter(135);
        QPainterPath path;
        path.addRoundedRect(r, 4, 4);
        p.fillPath(path, c);
        if (r.width() > 18 && !point) {
            p.setFont(bold);
            p.setPen(Theme::light() ? QColor(0xfa, 0xfa, 0xfc) : Theme::tone(0xf2, 0xf2, 0xf5));
            p.drawText(r.adjusted(6, 0, -4, 0), Qt::AlignVCenter, QFontMetrics(bold).elidedText(b.text, Qt::ElideRight, int(r.width()) - 8));
        } else if (point && b.lane < m_lanes.size() && m_lanes[b.lane] == QLatin1String("\1other") &&
                   std::none_of(m_bars.begin() + i + 1, m_bars.end(), [&](const Bar &o) { return o.lane == b.lane && x(o.t0) < a + 110; })) {
            p.setFont(small);
            p.setPen(Theme::TEXT_DIM);
            p.drawText(QRectF(r.right() + 4, r.top(), 90, r.height()), Qt::AlignVCenter, b.text);
        }
        p.setPen(QPen(sel ? Theme::ACCENT : QColor(0, 0, 0, 160), sel ? 2 : 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 4, 4);
        if (i == m_hover && m_hoverEdge) {
            p.setPen(QPen(Theme::ACCENT, 3));
            const double ex = m_hoverEdge < 0 ? r.left() : r.right();
            p.drawLine(QPointF(ex, r.top()), QPointF(ex, r.bottom()));
        }
        p.setOpacity(1);
    }
    // ---- playhead
    const double px = x(m_playhead);
    p.setPen(QPen(Theme::PLAYHEAD, 1.5));
    p.drawLine(QPointF(px, RULER - 2), QPointF(px, H));
    p.restore();

    // ---- lane heads
    p.save();
    p.setClipRect(QRectF(0, RULER, HEAD, H));
    p.fillRect(QRectF(0, RULER, HEAD, H), Theme::tone(0x19, 0x19, 0x1c));
    p.setFont(bold);
    for (int l = 0; l < m_lanes.size(); ++l) {
        const QString &n = m_lanes[l];
        const bool special = n.startsWith(QLatin1Char('\1'));
        const Keys::Code c = special ? 0 : Keys::fromName(n);
        const QString t = n == QLatin1String("\1move") ? QStringLiteral("Mouse") : n == QLatin1String("\1text") ? QStringLiteral("Text") : n == QLatin1String("\1other") ? QStringLiteral("Other") : c ? (Keys::label(c).size() == 1 && Keys::name(c).size() > 1 ? Keys::name(c) : Keys::label(c)) : n;
        p.setPen(special ? Theme::TEXT_DIM : Keys::kind(c) == Keys::Mouse ? Theme::tone(0x9a, 0xb4, 0xe6) : Theme::tone(0xff, 0xb0, 0x8a));
        p.drawText(QRectF(4, laneY(l), HEAD - 12, LANE), Qt::AlignRight | Qt::AlignVCenter, QFontMetrics(bold).elidedText(t, Qt::ElideRight, int(HEAD) - 14));
    }
    p.restore();
    p.setPen(Theme::tone(0x2c, 0x2c, 0x31));
    p.drawLine(QPointF(HEAD - 0.5, 0), QPointF(HEAD - 0.5, H));

    // ---- ruler
    p.fillRect(QRectF(0, 0, W, RULER), Theme::tone(0x1d, 0x1d, 0x21));
    p.drawLine(QPointF(0, RULER - 0.5), QPointF(W, RULER - 0.5));
    p.save();
    p.setClipRect(QRectF(HEAD, 0, W - HEAD, RULER));
    static const double frameCands[] = {1, 2, 5, 10, 20, 30, 60, 120, 300, 600, 1200, 1800, 3600, 7200, 18000, 36000, 108000, 216000};
    static const double cands[] = {1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 30000, 60000, 300000, 600000, 3600000};
    double step = cands[0];
    for (const double c : m_frames ? frameCands : cands) {
        step = c;
        if (c * m_pps >= (m_frames ? 46 : 78)) break;
    }
    if (m_frames) {  // the first frame is 1, and the round numbers are marked
        p.setFont(mono);
        const double small = m_pps >= 4 ? 1 : step / 5;
        for (qint64 f = qMax<qint64>(1, qint64(std::floor(m_scroll / small) * small)); double(f - 1) <= ms(W); f += qMax<qint64>(1, qint64(small))) {
            const double tx = x(double(f - 1));
            const bool big = f == 1 || f % qint64(step) == 0;
            p.setPen(big ? Theme::tone(0x6a, 0x6a, 0x72) : Theme::tone(0x45, 0x45, 0x4c));
            p.drawLine(QPointF(tx, RULER - (big ? 11 : 6)), QPointF(tx, RULER - 1));
            if (!big || (f != 1 && f < 3 && step > 2)) continue;
            p.setPen(Theme::tone(0xa8, 0xa8, 0xb0));
            p.drawText(QPointF(tx + 4, 12), QString::number(f));
        }
    }
    const double minor = step / 5;
    p.setFont(mono);
    int n = 0;
    for (double t = std::floor(m_scroll / minor) * minor; !m_frames && t <= ms(W) && n < 4000; t += minor, ++n) {
        const double tx = x(t);
        if (std::abs(t / step - std::round(t / step)) < 1e-6) {
            p.setPen(Theme::tone(0x6a, 0x6a, 0x72));
            p.drawLine(QPointF(tx, RULER - 11), QPointF(tx, RULER - 1));
            p.setPen(Theme::tone(0xa8, 0xa8, 0xb0));
            p.drawText(QPointF(tx + 4, 12), step < 1000 && t < 60000 ? QStringLiteral("%1 ms").arg(qRound64(t)) : timecode(t).left(step < 1000 ? 9 : 5));
        } else {
            p.setPen(Theme::tone(0x45, 0x45, 0x4c));
            p.drawLine(QPointF(tx, RULER - 6), QPointF(tx, RULER - 1));
        }
    }
    p.setPen(Qt::NoPen);
    p.setBrush(Theme::PLAYHEAD);
    p.drawPolygon(QPolygonF({{px - 6, 2}, {px + 6, 2}, {px + 6, 11}, {px, RULER - 5}, {px - 6, 11}}));
    p.restore();
    if (m_bars.isEmpty()) {
        p.setPen(Theme::TEXT_DIM);
        p.setFont(small);
        p.drawText(rect().adjusted(int(HEAD), int(RULER), 0, 0), Qt::AlignCenter, QStringLiteral("Keys and clicks show up here as bars. Drag a bar to move it, its edge to make it longer. Alt moves everything after it too."));
    }
    if (m_drag >= 0 && m_moved) {
        const QString t = (m_shown >= 0 ? QStringLiteral("+") : QString()) + (m_frames ? Frames::text(qRound(m_shown)) : QStringLiteral("%1 ms").arg(qRound(m_shown)));
        p.setFont(bold);
        const QPointF at = mapFromGlobal(QCursor::pos()) + QPointF(14, -10);
        const QRectF r(at, QSizeF(QFontMetrics(bold).horizontalAdvance(t) + 14, 20));
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::light() ? QColor(0xff, 0xff, 0xff, 235) : QColor(10, 10, 12, 230));
        p.drawRoundedRect(r, 4, 4);
        p.setPen(Theme::ACCENT);
        p.drawText(r, Qt::AlignCenter, t);
    }
}

int TimelineView::hit(QPointF pt, int *edge) const {
    *edge = 0;
    if (pt.y() < RULER || pt.x() < HEAD) return -1;
    for (int i = int(m_bars.size()) - 1; i >= 0; --i) {
        const Bar &b = m_bars[i];
        const double a = x(b.t0), e = qMax(x(b.t1), a + 8), y = laneY(b.lane);
        if (pt.y() < y || pt.y() > y + LANE || pt.x() < a - 3 || pt.x() > e + 4) continue;
        if (b.resizable && pt.x() > e - 5 && (e - a > 14 || pt.x() > e - 1)) *edge = 1;
        else if (b.up >= 0 && pt.x() < a + 5 && e - a > 14) *edge = -1;
        return i;
    }
    return -1;
}

void TimelineView::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton) return;
    if (e->position().y() < RULER) {
        m_scrub = true;
        mouseMoveEvent(e);
        return;
    }
    int edge;
    const int i = hit(e->position(), &edge);
    if (i < 0) {
        for (const Span &s : m_spans) {
            const QRectF r(x(s.t0), RULER + 3 + s.depth * 15 - m_vscroll, qMax(3.0, x(s.t1) - x(s.t0)), 13);
            if (r.contains(e->position())) return emit selected(s.row, false);
        }
        emit selected(-1, false);
        return;
    }
    emit selected(m_bars[i].row, e->modifiers() & Qt::ControlModifier);
    m_drag = i;
    m_edge = edge;
    m_pressX = e->position().x();
    m_before = m_d->actions();
    static int drags = 0x10000000;
    m_dragId = ++drags;  // one drag is one undo step
    m_moved = false;
    m_shown = 0;
}

void TimelineView::mouseMoveEvent(QMouseEvent *e) {
    if (m_scrub) {
        const double t = qBound(0.0, ms(e->position().x()), m_total);
        m_playhead = t;
        update();
        emit selected(rowAtTime(t), false);
        return;
    }
    if (m_drag < 0) {
        int edge;
        const int h = hit(e->position(), &edge);
        if (h != m_hover || edge != m_hoverEdge) {
            m_hover = h;
            m_hoverEdge = edge;
            setCursor(edge ? Qt::SizeHorCursor : Qt::ArrowCursor);
            update();
        }
        return;
    }
    if (!m_moved && std::abs(e->position().x() - m_pressX) < 4) return;
    m_moved = true;
    const double want = (e->position().x() - m_pressX) / m_pps;
    const bool ripple = e->modifiers() & Qt::AltModifier;
    const Bar b = m_bars[m_drag];
    // always from where it was when the drag began, so that nothing adds up
    Actions a = m_before;
    const quint32 uid = a[b.row].uid, upUid = b.up >= 0 ? a[b.up].uid : 0;
    auto rowOf = [&](quint32 u) {
        for (int i = 0; i < a.size(); ++i)
            if (a[i].uid == u) return i;
        return -1;
    };
    double did = 0;
    if (m_edge > 0) did = TimelineEdit::stretch(a, rowOf(uid), upUid ? rowOf(upUid) : -1, want, ripple);
    else if (m_edge < 0) did = TimelineEdit::shift(a, rowOf(uid), want, ripple);
    else {
        // press and release together: the release first when moving right, so that they don't block each other
        if (upUid && !ripple) {
            if (want > 0) {
                did = TimelineEdit::shift(a, rowOf(upUid), want, false);
                did = TimelineEdit::shift(a, rowOf(uid), did, false);
            } else {
                did = TimelineEdit::shift(a, rowOf(uid), want, false);
                TimelineEdit::shift(a, rowOf(upUid), did, false);
            }
        } else did = TimelineEdit::shift(a, rowOf(uid), want, ripple);
    }
    m_shown = did;
    m_d->apply(m_edge ? QStringLiteral("Change length") : QStringLiteral("Move in time"), a, {uid}, m_dragId);
    update();
}

void TimelineView::mouseReleaseEvent(QMouseEvent *) {
    m_scrub = false;
    if (m_drag >= 0 && m_moved && std::abs(m_shown) < 0.5) emit message(QStringLiteral("There's no room. Hold Alt to move everything after it as well"));
    m_drag = -1;
    m_moved = false;
    if (m_fitted) fit();
    update();
}

void TimelineView::mouseDoubleClickEvent(QMouseEvent *e) {
    if (e->position().y() < RULER) emit playFrom(rowAtTime(ms(e->position().x())));
}

void TimelineView::leaveEvent(QEvent *) {
    m_hover = -1;
    update();
}

void TimelineView::wheelEvent(QWheelEvent *e) {
    const double d = e->angleDelta().y() ? e->angleDelta().y() : e->angleDelta().x();
    if (e->modifiers() & Qt::ControlModifier) zoom(d > 0 ? 1.25 : 0.8, e->position().x());
    else if (e->modifiers() & Qt::ShiftModifier || e->angleDelta().x()) {
        m_fitted = false;
        setScroll(m_scroll - d / 120 * visibleMs() * 0.12);
    } else {
        const double content = m_spanH + 8 + double(m_lanes.size()) * LANE, room = height() - RULER;
        if (content > room) {
            m_vscroll = qBound(0.0, m_vscroll - d / 120 * LANE, content - room);
            update();
        } else zoom(d > 0 ? 1.25 : 0.8, e->position().x());
    }
    e->accept();
}

void TimelineView::resizeEvent(QResizeEvent *) {
    m_vscroll = 0;
    if (m_fitted) fit();
}

// -------------------------------------------------------------------------------------------------- panel
TimelinePanel::TimelinePanel(Document *d, QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("bottomPanel"));
    setAttribute(Qt::WA_StyledBackground);
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(0);
    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(4, 0, 8, 0);
    bar->addWidget(Theme::panelTitle(QStringLiteral("Timeline")));
    bar->addStretch(1);
    auto *out = Theme::iconButton(QStringLiteral("zoom_out"), QStringLiteral("Zoom out (Ctrl + wheel)"));
    auto *in = Theme::iconButton(QStringLiteral("zoom_in"), QStringLiteral("Zoom in (Ctrl + wheel)"));
    auto *fit = Theme::iconButton(QStringLiteral("fit"), QStringLiteral("Show the whole macro"));
    for (auto *b : {out, in, fit}) bar->addWidget(b);
    l->addLayout(bar);
    view = new TimelineView(d);
    l->addWidget(view, 1);
    m_bar = new QScrollBar(Qt::Horizontal);
    l->addWidget(m_bar);
    connect(out, &QToolButton::clicked, view, [this] { view->zoom(0.8); });
    connect(in, &QToolButton::clicked, view, [this] { view->zoom(1.25); });
    connect(fit, &QToolButton::clicked, view, &TimelineView::fit);
    connect(view, &TimelineView::viewChanged, this, &TimelinePanel::sync);
    connect(m_bar, &QScrollBar::valueChanged, this, [this](int v) { view->setScroll(v); });
    sync();
}

void TimelinePanel::sync() {
    const QSignalBlocker b(m_bar);
    const int page = int(view->visibleMs());
    m_bar->setRange(0, qMax(0, int(view->duration() - page)));
    m_bar->setPageStep(page);
    m_bar->setSingleStep(qMax(1, page / 10));
    m_bar->setValue(int(view->scroll()));
    m_bar->setVisible(m_bar->maximum() > 0);
}
