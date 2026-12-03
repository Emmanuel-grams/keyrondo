#include "ui/devicepage.h"

#include <QApplication>
#include <QEvent>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpan>
#include <QSplitter>
#include <QVBoxLayout>
#include <cmath>

#include "engine/engine.h"
#include "ui/access.h"
#include "ui/bindpage.h"
#include "ui/motion.h"
#include "ui/theme.h"

static QString msText(double ms) { return ms < 10 ? QStringLiteral("%1 ms").arg(ms, 0, 'f', 1) : ms < 10000 ? QStringLiteral("%1 ms").arg(ms, 0, 'f', 0) : QStringLiteral("%1 s").arg(ms / 1000, 0, 'f', 1); }

static QLabel *heading(const QString &t) {
    auto *l = new QLabel(t);
    Theme::type(l, Theme::Type::Strong);
    return l;
}

static QTreeWidget *table(const QStringList &cols, int stretch) {
    auto *t = new QTreeWidget;
    t->setRootIsDecorated(false);
    t->setUniformRowHeights(true);
    t->setHeaderLabels(cols);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->header()->setStretchLastSection(false);
    for (int i = 0; i < cols.size(); ++i) t->header()->setSectionResizeMode(i, i == stretch ? QHeaderView::Stretch : QHeaderView::ResizeToContents);
    return t;
}

// --------------------------------------------------------------------------------------------- KeyTimeline
KeyTimeline::KeyTimeline(QWidget *parent) : QWidget(parent) {
    setMinimumHeight(110);
    setAccessibleName(QStringLiteral("What was pressed in the last seconds"));
    connect(&m_frames, &QTimer::timeout, this, qOverload<>(&QWidget::update));
}

void KeyTimeline::changed() {
    update();
    if (m_frozen || !isVisible() || m_frames.isActive()) return;
    if (Access::lessMotion()) {  // no sliding: it moves on twice a second
        m_frames.setTimerType(Qt::CoarseTimer);
        m_frames.setInterval(500);
    } else {
        Motion::everyFrame(m_frames, this);
    }
    m_frames.start();
}

void KeyTimeline::freeze(qint64 at) {
    m_frozen = at;
    if (at) m_frames.stop();
    changed();
}

void KeyTimeline::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), Theme::FIELD);
    static const QVector<KeyPress> none;
    // the latest 200 presses are plenty for a few seconds
    const QVector<KeyPress> &all = m_p ? *m_p : none;
    const QSpan<const KeyPress> ps(all.constData() + qMax<qsizetype>(0, all.size() - 200), qMin<qsizetype>(all.size(), 200));
    const qint64 now = m_frozen ? m_frozen : Clock::us(), from = now - m_span;
    const int left = 92, head = 16;
    const double w = width() - left - 10;
    QFont f(QStringLiteral("Segoe UI"));
    f.setPixelSize(11);
    p.setFont(f);
    const auto x = [&](qint64 us) { return left + w * double(us - from) / double(m_span); };
    const qint64 step = m_span <= 2000000 ? 250000 : m_span <= 5000000 ? 500000 : 1000000;
    for (qint64 k = 0; k <= m_span; k += step) {
        const double at = left + w * (1 - double(k) / double(m_span));
        p.setPen(Theme::tone(0x26, 0x26, 0x2a));
        p.drawLine(QPointF(at, head), QPointF(at, height()));
        p.setPen(Theme::TEXT_DIM);
        if (k % (step * 2) == 0) p.drawText(QRectF(at - 40, 1, 80, head - 2), Qt::AlignCenter, k ? QStringLiteral("−%1 s").arg(double(k) / 1e6) : QStringLiteral("now"));
    }
    // one line per key, the latest ones
    QVector<Keys::Code> keys;
    const int rows = qMax(1, (height() - head - 4) / 18);
    for (int i = int(ps.size()) - 1; i >= 0 && keys.size() < rows; --i)
        if ((!ps[i].up || ps[i].up > from) && !keys.contains(ps[i].code)) keys.append(ps[i].code);
    std::sort(keys.begin(), keys.end());
    const double h = qMin(26.0, double(height() - head - 4) / qMax<qsizetype>(1, qMax<qsizetype>(keys.size(), 4)));
    for (int k = 0; k < keys.size(); ++k) {
        const double y = head + 2 + k * h;
        p.setPen(Theme::TEXT_DIM);
        p.drawText(QRectF(4, y, left - 12, h), Qt::AlignVCenter | Qt::AlignRight, QFontMetrics(f).elidedText(Keys::name(keys[k]), Qt::ElideRight, left - 14));
        for (const KeyPress &r : ps) {
            if (r.code != keys[k] || (r.up && r.up < from)) continue;
            const bool wheel = Keys::isWheel(r.code);
            const double a = qMax(double(left), x(r.down)), b = qMax(a + 3, wheel ? a + 3 : x(r.up ? r.up : now));
            const QRectF bar(a, y + 2, b - a, h - 4);
            p.setPen(Qt::NoPen);
            p.setBrush(r.bounce ? Theme::ERROR_ : r.how == 2 ? Theme::ACCENT_2 : r.up ? Theme::ACCENT.darker(120) : Theme::ACCENT);
            p.drawRoundedRect(bar, 3, 3);
            const QString t = wheel ? QString() : msText(double(r.held(now)) / 1000);
            const double tw = QFontMetricsF(f).horizontalAdvance(t);
            if (bar.width() > tw + 8) {
                p.setPen(Theme::tone(0x14, 0x14, 0x14));
                p.drawText(bar, Qt::AlignCenter, t);
            } else {
                double room = width() - 4;  // up to the next one
                for (const KeyPress &o : ps)
                    if (o.code == r.code && o.down > r.down) {
                        room = qMin(room, x(o.down));
                        break;
                    }
                if (b + tw + 6 < room) {
                    p.setPen(Theme::TEXT_DIM);
                    p.drawText(QRectF(b + 3, y, tw + 4, h), Qt::AlignVCenter | Qt::AlignLeft, t);
                }
            }
        }
    }
    if (keys.isEmpty()) {
        m_frames.stop();  // nothing moves: nothing to draw again
        p.setPen(Theme::TEXT_DIM);
        p.drawText(rect().adjusted(left, head, 0, 0), Qt::AlignCenter, QStringLiteral("Nothing was pressed in the last %1 seconds").arg(m_span / 1000000));
    }
}

// ------------------------------------------------------------------------------------------------ KeyCheck
KeyCheck::KeyCheck(FormContext *c, QWidget *parent) : QWidget(parent), m_c(c) {
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(12, 10, 12, 10);
    l->setSpacing(8);
    auto *top = new QHBoxLayout;
    m_go = new QPushButton(QStringLiteral("Start the check"));
    m_go->setProperty("accent", true);
    m_go->setAutoDefault(false);
    top->addWidget(m_go);
    top->addSpacing(8);
    auto *dl = Theme::dim(QStringLiteral("Device"));
    top->addWidget(dl);
    m_dev = new QComboBox;
    m_dev->setMinimumWidth(210);
    m_dev->setAccessibleName(QStringLiteral("Device"));
    top->addWidget(m_dev);
    auto *clear = new QPushButton(QStringLiteral("Clear"));
    clear->setAutoDefault(false);
    top->addWidget(clear);
    top->addSpacing(8);
    m_hint = Theme::dim({}, true);
    top->addWidget(m_hint, 1);
    l->addLayout(top);
    m_view = new KeyboardView;
    m_view->setChecking(true);
    m_view->setTip([this](Keys::Code k) {
        const auto o = m_stats.ofKey(k);
        if (!o.presses) return Keys::name(k) + QStringLiteral(": not pressed yet");
        return QStringLiteral("%1: %2 presses%3%4").arg(Keys::name(k)).arg(o.presses).arg(o.average > 0 ? QStringLiteral(", held %1 on average, %2 at least").arg(msText(o.average), msText(o.shortest)) : QString(), o.bounces ? QStringLiteral(", %1 double presses").arg(o.bounces) : QString());
    });
    auto *mid = new QHBoxLayout;
    mid->addWidget(m_view, 1);
    l->addLayout(mid);
    m_line = new KeyTimeline;
    m_line->setSource(&m_stats.presses());
    l->addWidget(m_line);
    m_list = table({QStringLiteral("At"), QStringLiteral("Key"), QStringLiteral("Device"), QStringLiteral("Held"), QStringLiteral("Since the press before"), QStringLiteral("Repeats"), QStringLiteral("Code")}, 2);
    m_list->setAccessibleName(QStringLiteral("Presses, the latest first"));
    l->addWidget(m_list, 1);
    auto *side = new QWidget;
    side->setFixedWidth(330);
    auto *sl = new QVBoxLayout(side);
    sl->setContentsMargins(6, 4, 0, 0);
    sl->addWidget(heading(QStringLiteral("Keys and buttons")));
    m_keys = new QLabel;
    m_keys->setWordWrap(true);
    m_keys->setTextInteractionFlags(Qt::TextSelectableByMouse);
    sl->addWidget(m_keys);
    sl->addSpacing(6);
    sl->addWidget(heading(QStringLiteral("Mouse reports")));
    m_mouse = new QLabel;
    m_mouse->setWordWrap(true);
    m_mouse->setTextInteractionFlags(Qt::TextSelectableByMouse);
    sl->addWidget(m_mouse);
    sl->addStretch(1);
    mid->addWidget(side);

    connect(m_go, &QPushButton::clicked, this, [this] { setRunning(!m_running); });
    connect(clear, &QPushButton::clicked, this, [this] {
        m_stats.clear();
        m_line->changed();
        m_rates.clear();
        m_list->clear();
        m_rows.clear();
        m_view->clearSeen();
        m_c->engine->hook().takeMoves();
        m_start = Clock::us();
        m_new = true;
        refresh();
    });
    connect(m_dev, &QComboBox::currentIndexChanged, this, [this] {
        for (auto it = m_rows.begin(); it != m_rows.end(); ++it) {
            const KeyPress *p = m_stats.find(it.key());
            it.value()->setHidden(p && m_dev->currentData().toInt() != -2 && p->dev != m_dev->currentData().toInt());
        }
        m_new = true;
        refresh();
    });
    connect(m_c->engine, &Engine::devicesChanged, this, &KeyCheck::fillDevices, Qt::QueuedConnection);
    m_timer.setInterval(33);
    connect(&m_timer, &QTimer::timeout, this, &KeyCheck::refresh);
    fillDevices();
    m_start = Clock::us();
    m_new = true;
    refresh();
    setRunning(false);
}

void KeyCheck::fillDevices() {
    const QSignalBlocker b(m_dev);
    const int was = m_dev->count() ? m_dev->currentData().toInt() : -2;
    m_dev->clear();
    m_dev->addItem(QStringLiteral("All devices"), -2);
    Devices &d = m_c->engine->devices();
    for (const Device &x : d.list())
        if (x.kind == Device::Keyboard || x.kind == Device::Mouse) m_dev->addItem(Theme::icon(Device::icon(x.kind), 14), x.name, d.indexOf(x.unit));
    m_dev->addItem(Theme::icon(Device::icon(Device::Software), 14), Device::software().name, 0);
    m_dev->setCurrentIndex(qMax(0, m_dev->findData(was)));
}

void KeyCheck::choose(const QString &unit) {
    const int i = m_dev->findData(m_c->engine->devices().indexOf(unit));
    if (i < 0 || i == m_dev->currentIndex()) return;
    m_dev->setCurrentIndex(i);
    emit m_dev->activated(i);
}

void KeyCheck::say() {
    m_hint->setText(m_running ? QStringLiteral("Press anything. Hotkeys, bindings and text snippets rest while this window is in front. Hold Esc for two seconds to stop.")
                              : QStringLiteral("Shows every key and button with its times: how long it was held, what lay between, and which device it came from."));
}

QString KeyCheck::deviceName(int dev) const {
    if (dev == -3) return QStringLiteral("Keyrondo");
    return dev < 0 ? QStringLiteral("—") : m_c->engine->devices().at(dev).name;
}

void KeyCheck::setRunning(bool on) {
    if (on && m_c->engine->blocked()) {
        m_hint->setText(QStringLiteral("%1 is running: Keyrondo looks at nothing meanwhile").arg(m_c->engine->blockedBy()));
        return;
    }
    const bool was = m_running;
    m_running = on;
    m_go->setText(on ? QStringLiteral("Stop the check") : QStringLiteral("Start the check"));
    say();
    m_view->setGrab(on);
    if (on != was) m_line->freeze(on ? 0 : Clock::us());  // stopped, what was pressed last stays where it was, to be looked at
    if (on && !was) {
        m_start = Clock::us();
        m_escape = 0;
        m_heard.clear();
        qApp->installEventFilter(this);
        m_view->setFocus(Qt::OtherFocusReason);
        m_timer.start();
    }
    if (!on && was) {
        qApp->removeEventFilter(this);
        m_timer.stop();
        m_view->clearPressed();
        m_go->setFocus(Qt::OtherFocusReason);
        m_new = true;
        refresh();
    }
    if (on != was) emit runningChanged(on);
}

void KeyCheck::leave() { setRunning(false); }

// While it runs keys don't do anything in this window: no menus, no shortcuts, no other page.
bool KeyCheck::eventFilter(QObject *o, QEvent *e) {
    switch (e->type()) {
    case QEvent::KeyPress: case QEvent::KeyRelease: case QEvent::ShortcutOverride: case QEvent::Shortcut: {
        auto *w = qobject_cast<QWidget *>(o);
        if (!m_running || !w || w->window() != window() || !window()->isActiveWindow()) break;
        if (e->type() == QEvent::KeyPress || e->type() == QEvent::KeyRelease) fromWindow(static_cast<QKeyEvent *>(e));
        e->accept();
        return true;
    }
    default: break;
    }
    return QWidget::eventFilter(o, e);
}

// A key that this window gets is a key that works: should neither the hook nor raw input tell of it, it counts all the same.
void KeyCheck::fromWindow(const QKeyEvent *k) {
    quint32 vk = k->nativeVirtualKey();
    const quint32 scan = k->nativeScanCode();
    if (!vk || k->isAutoRepeat()) return;
    if (vk == 0x10 && (scan & 0x7f) == 0x36) vk = 0xA1;  // Windows calls both of them Shift here
    HookEvent e{HookEvent::Seen};
    e.code = Keys::fromHook(vk, scan & 0x100);
    e.scan = scan;
    e.down = k->type() == QEvent::KeyPress;
    e.us = Clock::us();
    e.index = 0;
    QTimer::singleShot(120, this, [this, e] {  // those come from another thread, maybe a little later
        if (!m_running) return;
        for (const Heard &h : std::as_const(m_heard))
            if (h.down == e.down && (h.code == e.code || (h.scan && (h.scan & 0x7f) == (e.scan & 0x7f))) && std::abs(h.us - e.us) < 200000) return;
        put(e);
    });
}

void KeyCheck::put(const HookEvent &e) {
    if (!m_running) return;
    if (e.type == HookEvent::Seen && !e.repeat && Keys::kind(e.code) == Keys::Keyboard) {
        m_heard.append({e.code, e.scan, e.down, e.us});
        if (m_heard.size() > 60) m_heard.remove(0, 20);
    }
    if (e.type == HookEvent::Seen && !e.repeat) {
        m_view->setPressed(e.code, e.down && !Keys::isWheel(e.code));
        if (e.down) m_view->addSeen(e.code);
        if (e.code == Keys::fromName(QStringLiteral("Esc")) && e.index != 2) m_escape = e.down ? e.us : 0;
    }
    if (m_stats.put(e)) {
        m_new = true;
        m_line->changed();  // in the next picture, not at the next refresh
    }
}

void KeyCheck::refresh() {
    const qint64 now = Clock::us();
    if (m_running && m_escape && now - m_escape > 2000000 && window()->isActiveWindow()) {
        m_escape = 0;
        return setRunning(false);
    }
    const int only = m_dev->currentData().toInt();
    for (const int id : m_stats.takeDirty()) {
        const KeyPress *p = m_stats.find(id);
        if (!p) continue;
        QTreeWidgetItem *i = m_rows.value(id);
        if (!i) {
            i = new QTreeWidgetItem;
            m_list->insertTopLevelItem(0, i);
            m_rows.insert(id, i);
            while (m_list->topLevelItemCount() > 500) {
                QTreeWidgetItem *old = m_list->takeTopLevelItem(m_list->topLevelItemCount() - 1);
                m_rows.remove(m_rows.key(old));
                delete old;
            }
            i->setText(0, QStringLiteral("%1 s").arg(double(p->down - m_start) / 1e6, 0, 'f', 3));
            i->setText(1, Keys::name(p->code) + (p->how == 1 ? QStringLiteral("  (a hotkey)") : QString()));
            i->setText(4, p->gap < 0 ? QString() : msText(double(p->gap) / 1000));
            i->setText(6, Keys::kind(p->code) == Keys::Keyboard ? QStringLiteral("vk %1, scan %2").arg(Keys::vk(p->code), 2, 16, QLatin1Char('0')).arg(p->scan & 0xff, 2, 16, QLatin1Char('0')) : QString());
            for (const int k : {0, 3, 4, 5}) i->setTextAlignment(k, Qt::AlignRight | Qt::AlignVCenter);
            if (p->bounce) {
                i->setForeground(1, Theme::ERROR_);
                i->setToolTip(1, QStringLiteral("Only %1 after it was let go: the switch bounced").arg(msText(double(p->rest) / 1000)));
                i->setText(1, i->text(1) + QStringLiteral("  (double press)"));
            }
        }
        i->setText(2, deviceName(p->dev));
        i->setText(3, Keys::isWheel(p->code) ? QString() : p->up ? msText(double(p->up - p->down) / 1000) : QStringLiteral("held"));
        i->setText(5, p->repeats ? QString::number(p->repeats) : QString());
        // one that nothing is known about may be from this device
        i->setHidden(only != -2 && p->dev != only && p->dev != -1);
        if (m_running && only != -2 && p->dev >= 0 && p->dev != only) {
            m_elsewhere = now;
            m_hint->setText(QStringLiteral("That came from “%1”, not from “%2”. Choose “All devices” to see everything.").arg(deviceName(p->dev), m_dev->currentText()));
        }
    }
    if (m_elsewhere && now - m_elsewhere > 4000000) {
        m_elsewhere = 0;
        say();
    }
    const auto moves = m_running ? m_c->engine->hook().takeMoves() : QHash<int, QVector<qint64>>();
    for (auto it = moves.begin(); it != moves.end(); ++it)
        for (const qint64 us : it.value()) m_rates[it.key()].put(us);
    if (!m_new && moves.isEmpty()) return;
    m_new = false;
    const auto s = m_stats.summary(now, only);
    QStringList t;
    const auto line = [&](const QString &name, const QString &v) { t << QStringLiteral("<tr><td style='color:DIM; padding-right: 14px'>%1</td><td>%2</td></tr>").arg(name, v); };
    line(QStringLiteral("Presses"), QString::number(s.presses) + (s.wheel ? QStringLiteral(" and %1 notches of the wheel").arg(s.wheel) : QString()));
    line(QStringLiteral("Held together"), QStringLiteral("%1 now, %2 at most").arg(s.held).arg(s.most));
    line(QStringLiteral("How long"), s.average > 0 ? QStringLiteral("%1 on average, %2 to %3").arg(msText(s.average), msText(s.shortest), msText(s.longest)) : QStringLiteral("—"));
    line(QStringLiteral("Between presses"), s.gapAverage > 0 ? QStringLiteral("%1 on average, %2 at least").arg(msText(s.gapAverage), msText(s.gapShortest)) : QStringLiteral("—"));
    line(QStringLiteral("Fastest second"), s.bestSecond ? QStringLiteral("%1 presses").arg(s.bestSecond) : QStringLiteral("—"));
    line(QStringLiteral("Repeat"), s.repeatRate > 0 ? QStringLiteral("after %1, then %2 a second").arg(msText(s.repeatDelay)).arg(s.repeatRate, 0, 'f', 1) : QStringLiteral("—"));
    line(QStringLiteral("Double presses"), s.bounces ? QStringLiteral("<span style='color:%1'>%2, most of them %3</span>").arg(Theme::ERROR_.name()).arg(s.bounces).arg(Keys::name(s.worst).toHtmlEscaped()) : QStringLiteral("none"));
    m_keys->setText(Theme::rich(QStringLiteral("<table>") + t.join(QString()) + QStringLiteral("</table>")));
    QStringList m;
    for (auto it = m_rates.begin(); it != m_rates.end(); ++it) {
        if (only != -2 && it.key() != only) continue;
        m << (it->hz() > 0 || it->best() > 0 ? QStringLiteral("<b>%1</b><br>%2 a second now, %3 at best; %4 reports").arg(deviceName(it.key()).toHtmlEscaped()).arg(it->hz(), 0, 'f', 0).arg(it->best(), 0, 'f', 0).arg(it->count()) : QStringLiteral("<b>%1</b><br>keep moving it…").arg(deviceName(it.key()).toHtmlEscaped()));
    }
    m_mouse->setText(m.isEmpty() ? Theme::rich(QStringLiteral("<span style='color:DIM'>Move a mouse in circles to see how often it reports.</span>")) : m.join(QStringLiteral("<br>")));
}

// ------------------------------------------------------------------------------------------------ PadCheck
PadCheck::PadCheck(FormContext *c, QWidget *parent) : QWidget(parent), m_c(c) {
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(12, 10, 12, 10);
    l->setSpacing(12);

    auto *side = new QWidget;
    side->setFixedWidth(250);
    auto *sl = new QVBoxLayout(side);
    sl->setContentsMargins(0, 0, 0, 0);
    sl->addWidget(heading(QStringLiteral("Controllers")));
    m_list = new QListWidget;
    m_list->setAccessibleName(QStringLiteral("Controllers"));
    m_list->setWordWrap(true);
    m_list->setMaximumHeight(150);
    sl->addWidget(m_list);
    m_info = new QLabel;
    m_info->setWordWrap(true);
    m_info->setTextInteractionFlags(Qt::TextSelectableByMouse);
    sl->addWidget(m_info);
    sl->addSpacing(6);
    m_unknown = new QLabel(QStringLiteral("What kind this is isn't known. Choose what it looks like:"));
    m_unknown->setWordWrap(true);
    m_unknown->setStyleSheet(QStringLiteral("color: %1; font-weight: 600;").arg(Theme::ACCENT.name()));
    sl->addWidget(m_unknown);
    auto *form = new QFormLayout;
    form->setHorizontalSpacing(10);
    m_look = new QComboBox;
    m_look->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_look->setMinimumContentsLength(14);
    form->addRow(QStringLiteral("Shown as"), m_look);
    Access::name(m_look, QStringLiteral("Shown as"));
    m_drawn = new QComboBox;
    m_drawn->addItems({QStringLiteral("Grid"), QStringLiteral("Solid")});
    m_drawn->setToolTip(QStringLiteral("Grid: lines that show its shape, in the colours of the window. Solid: as it's really coloured"));
    form->addRow(QStringLiteral("Drawn as"), m_drawn);
    Access::name(m_drawn, QStringLiteral("Drawn as"));
    m_grid = new QComboBox;
    m_grid->addItems({QStringLiteral("Circles and squares"), QStringLiteral("Circles"), QStringLiteral("Squares"), QStringLiteral("None")});
    form->addRow(QStringLiteral("Stick grid"), m_grid);
    Access::name(m_grid, QStringLiteral("Grid of the sticks"));
    m_zoom = new QComboBox;
    for (const int z : {1, 2, 5, 10}) m_zoom->addItem(z == 1 ? QStringLiteral("All of it") : QStringLiteral("The middle, %1 times").arg(z), z);
    form->addRow(QStringLiteral("Stick zoom"), m_zoom);
    Access::name(m_zoom, QStringLiteral("Zoom of the sticks"));
    sl->addLayout(form);
    m_follow = new QCheckBox(QStringLiteral("Follow the one I use"));
    m_follow->setToolTip(QStringLiteral("Press a button on any controller, or move a stick: that one is shown"));
    sl->addWidget(m_follow);
    sl->addSpacing(4);
    auto *row = new QHBoxLayout;
    m_strong = new QPushButton(QStringLiteral("Rumble, strong"));
    m_weak = new QPushButton(QStringLiteral("Rumble, weak"));
    row->addWidget(m_strong);
    row->addWidget(m_weak);
    sl->addLayout(row);
    auto *clear = new QPushButton(QStringLiteral("Clear"));
    sl->addWidget(clear);
    for (auto *b : {m_strong, m_weak, clear}) b->setAutoDefault(false);
    sl->addSpacing(6);
    auto *dr = new QHBoxLayout;
    m_deadText = Theme::dim({});
    m_dead = new QSlider(Qt::Horizontal);
    m_dead->setRange(0, 40);
    m_dead->setAccessibleName(QStringLiteral("Dead zone to compare with"));
    dr->addWidget(m_deadText);
    sl->addLayout(dr);
    sl->addWidget(m_dead);
    sl->addStretch(1);
    l->addWidget(side);

    m_body = new QWidget;
    auto *bl = new QVBoxLayout(m_body);
    bl->setContentsMargins(0, 0, 0, 0);
    m_none = Theme::dim(QStringLiteral("No controller is connected.\n\nXbox 360, One, Series X|S and Elite. PlayStation 4, 5 and Edge; PlayStation 3 with a driver for it. Switch Pro and Joy-Con. Stadia, 8BitDo and others that Windows shows as a game controller. By cable, with a wireless adapter or over Bluetooth."), true);
    m_none->setAlignment(Qt::AlignCenter);
    bl->addWidget(m_none);
    auto *split = new QSplitter(Qt::Vertical);
    split->setChildrenCollapsible(false);
    bl->addWidget(split, 1);
    auto *upper = new QWidget;
    auto *ul = new QVBoxLayout(upper);
    ul->setContentsMargins(0, 0, 0, 0);
    ul->setSpacing(4);
    m_pad = new PadView;
    ul->addWidget(m_pad, 1);
    m_turns = new QWidget;
    auto *vr = new QHBoxLayout(m_turns);
    vr->setContentsMargins(0, 0, 0, 0);
    vr->setSpacing(4);
    const QPair<const char *, PadView::View> views[] = {{"Front", PadView::Front}, {"Top", PadView::Top}, {"Back", PadView::Back}, {"Left", PadView::Left}, {"Right", PadView::Right}};
    for (const auto &x : views) {
        auto *b = new QPushButton(QString::fromLatin1(x.first));
        b->setAutoDefault(false);
        b->setObjectName(QStringLiteral("chip"));
        b->setFocusPolicy(Qt::TabFocus);
        connect(b, &QPushButton::clicked, this, [this, v = x.second] { m_pad->look(v); });
        vr->addWidget(b);
    }
    vr->addWidget(Theme::dim(QStringLiteral("Drag to turn it, wheel to zoom, double-click to put it back")));
    vr->addStretch(1);
    ul->addWidget(m_turns);
    split->addWidget(upper);
    auto *lower = new QWidget;
    auto *an = new QHBoxLayout(lower);
    an->setContentsMargins(0, 4, 0, 0);
    an->setSpacing(14);
    const auto part = [&](QWidget *w, QLabel **text, const QString &title, int stretch) {
        auto *v = new QVBoxLayout;
        auto *t = heading(title);
        t->setAlignment(Qt::AlignHCenter);
        v->addWidget(t);
        v->addWidget(w, 1);
        *text = new QLabel;
        (*text)->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
        (*text)->setMinimumHeight(64);
        (*text)->setWordWrap(true);
        v->addWidget(*text);
        an->addLayout(v, stretch);
    };
    part(m_left = new StickView(QStringLiteral("Left stick")), &m_leftText, QStringLiteral("Left stick"), 6);
    part(m_lt = new TriggerView(QStringLiteral("Left trigger")), &m_ltText, QStringLiteral("Left trigger"), 2);
    part(m_rt = new TriggerView(QStringLiteral("Right trigger")), &m_rtText, QStringLiteral("Right trigger"), 2);
    part(m_right = new StickView(QStringLiteral("Right stick")), &m_rightText, QStringLiteral("Right stick"), 6);
    split->addWidget(lower);
    split->setSizes({370, 400});
    l->addWidget(m_body, 1);

    auto *ev = new QWidget;
    ev->setFixedWidth(330);
    auto *el = new QVBoxLayout(ev);
    el->setContentsMargins(0, 0, 0, 0);
    el->addWidget(heading(QStringLiteral("Presses")));
    m_events = table({QStringLiteral("At"), QStringLiteral("Button"), QStringLiteral("Held"), QStringLiteral("Since before")}, 1);
    m_events->setAccessibleName(QStringLiteral("Presses, the latest first"));
    el->addWidget(m_events, 1);
    l->addWidget(ev);

    connect(m_list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *i) {
        const int id = i ? i->data(Qt::UserRole).toInt() : 0;
        if (id == m_id) return;
        m_id = id;
        this->clear();
    });
    connect(m_strong, &QPushButton::clicked, this, [this] { m_c->engine->pads().rumble(m_id, 1, 0, 500); });
    connect(m_weak, &QPushButton::clicked, this, [this] { m_c->engine->pads().rumble(m_id, 0, 1, 500); });
    connect(clear, &QPushButton::clicked, this, &PadCheck::clear);
    connect(m_dead, &QSlider::valueChanged, this, [this](int v) {
        m_deadText->setText(v ? QStringLiteral("Dead zone to compare with: %1 %").arg(v) : QStringLiteral("Dead zone to compare with: none"));
        m_left->setDead(v / 100.0);
        m_right->setDead(v / 100.0);
    });
    emit m_dead->valueChanged(0);
    Library *lib = c->lib;
    m_grid->setCurrentIndex(qBound(0, lib->setting(QStringLiteral("padGrid")).toInt(), 3));
    m_zoom->setCurrentIndex(qMax(0, m_zoom->findData(lib->setting(QStringLiteral("padZoom"), 1).toInt())));
    const auto grid = [this] {
        for (StickView *v : {m_left, m_right}) {
            v->setGrid(StickView::Grid(m_grid->currentIndex()));
            v->setZoom(m_zoom->currentData().toDouble());
        }
    };
    grid();
    connect(m_grid, &QComboBox::activated, this, [this, lib, grid](int i) {
        lib->setSetting(QStringLiteral("padGrid"), i);
        grid();
    });
    connect(m_zoom, &QComboBox::activated, this, [this, lib, grid] {
        lib->setSetting(QStringLiteral("padZoom"), m_zoom->currentData().toInt());
        grid();
    });
    const auto drawn = [this] { m_pad->setLook(m_drawn->currentIndex() == 1 ? P3::Scene::Solid : P3::Scene::Grid); };
    m_drawn->setCurrentIndex(lib->setting(QStringLiteral("padDrawn")).toString() == QLatin1String("solid") ? 1 : 0);
    drawn();
    connect(m_drawn, &QComboBox::activated, this, [this, lib, drawn](int i) {
        lib->setSetting(QStringLiteral("padDrawn"), i == 1 ? QStringLiteral("solid") : QStringLiteral("grid"));
        drawn();
    });
    m_follow->setChecked(lib->setting(QStringLiteral("padFollow"), true).toBool());
    connect(m_follow, &QCheckBox::toggled, this, [lib](bool on) { lib->setSetting(QStringLiteral("padFollow"), on); });
    connect(m_look, &QComboBox::activated, this, [this, lib] {
        for (const PadInfo &p : m_c->engine->pads().pads()) {
            if (p.id != m_id) continue;
            QVariantMap all = lib->setting(QStringLiteral("padLooks")).toMap();
            const QString to = m_look->currentData().toString();
            if (to.isEmpty()) all.remove(keyOf(p));
            else all[keyOf(p)] = to;
            lib->setSetting(QStringLiteral("padLooks"), all);
            m_looked = 0;
            tick();
        }
    });
    connect(&c->engine->pads(), &PadReader::listChanged, this, &PadCheck::listPads, Qt::QueuedConnection);
    connect(&c->engine->pads(), &PadReader::press, this, &PadCheck::press, Qt::QueuedConnection);
    m_timer.setTimerType(Qt::PreciseTimer);  // as soon as the screen can show it
    m_timer.setInterval(8);
    connect(&m_timer, &QTimer::timeout, this, &PadCheck::tick);
    connect(c->engine, &Engine::stateChanged, this, &PadCheck::want, Qt::QueuedConnection);
    m_start = Clock::us();
    listPads();
}

PadCheck::~PadCheck() {
    if (m_on) m_c->engine->pads().release(true);
}

void PadCheck::want() {
    const bool on = isVisible() && !m_c->engine->blocked();
    if (on == m_on) return;
    m_on = on;
    on ? m_c->engine->pads().acquire(true) : m_c->engine->pads().release(true);
}

void PadCheck::showEvent(QShowEvent *) {
    want();
    m_timer.start();
    listPads();
    tick();
}

void PadCheck::hideEvent(QHideEvent *) {
    m_timer.stop();
    want();
}

void PadCheck::listPads() {
    const auto pads = m_c->engine->pads().pads();
    {
        const QSignalBlocker b(m_list);
        m_list->clear();
        for (const PadInfo &p : pads) {
            auto *i = new QListWidgetItem(Theme::icon(QStringLiteral("game"), 15), p.name + QStringLiteral("\n") + p.how, m_list);
            i->setData(Qt::UserRole, p.id);
            if (p.id == m_id) m_list->setCurrentItem(i);
        }
    }
    if (!m_list->currentItem() && m_list->count()) m_list->setCurrentRow(0);
    if (!m_list->count()) m_id = 0;
    else if (const int id = m_list->currentItem()->data(Qt::UserRole).toInt(); id != m_id) {
        m_id = id;
        clear();
    }
    const bool there = m_id != 0;
    m_none->setVisible(!there);
    for (QWidget *x : {static_cast<QWidget *>(m_pad), m_turns}) x->setVisible(there);
    m_look->setEnabled(there);
    if (!there) m_unknown->hide();
    m_looked = 0;
    if (!there) {
        m_pad->clear();
        m_info->clear();
    }
    m_strong->setEnabled(there);
    m_weak->setEnabled(there);
}

QString PadCheck::keyOf(const PadInfo &p) const {
    const Device d = m_c->engine->devices().at(p.device);
    return p.device > 0 && d.valid() ? d.id : QStringLiteral("name:") + p.name;
}

Pads::Type PadCheck::shownAs(const Library *lib, const QString &key, const PadInfo &p, bool *known) {
    if (known) *known = true;
    const Pads::Type own = Pads::typeFromKey(lib->setting(QStringLiteral("padLooks")).toMap().value(key).toString());
    if (own != Pads::Type::Unknown) return own;
    if (p.type != Pads::Type::Generic && p.type != Pads::Type::Unknown) return p.type;
    const Pads::Type named = Pads::typeOfName(p.name);
    if (named != Pads::Type::Unknown) return named;
    if (known) *known = false;
    return Pads::Type::Generic;
}

void PadCheck::looks(const PadInfo &p) {
    const QString key = keyOf(p), own = m_c->lib->setting(QStringLiteral("padLooks")).toMap().value(key).toString();
    PadInfo plain = p;
    Library none{QString()};
    bool known = true;
    const Pads::Type by = shownAs(&none, key, plain, &known);
    const QSignalBlocker b(m_look);
    m_look->clear();
    m_look->addItem(known ? QStringLiteral("Automatic: %1").arg(Pads::typeName(by)) : QStringLiteral("Automatic: unknown"), QString());
    m_look->insertSeparator(1);
    for (const Pads::Type t : P3::modelTypes()) m_look->addItem(t == Pads::Type::Generic ? QStringLiteral("Plain controller") : Pads::typeName(t), Pads::typeKey(t));
    m_look->setCurrentIndex(qMax(0, m_look->findData(own)));
    m_unknown->setVisible(!known && own.isEmpty());
}

void PadCheck::clear() {
    m_seen = 0;
    m_info->clear();
    m_counts.clear();
    m_flash.clear();
    m_pad->setCounts(m_counts);
    m_events->clear();
    m_down.clear();
    m_left->clear();
    m_right->clear();
    m_lt->clear();
    m_rt->clear();
    m_start = Clock::us();
    m_lastPress = 0;
    if (m_id) m_c->engine->pads().clearStats(m_id);
}

void PadCheck::follow(int id) {
    if (id == m_id || !m_follow->isChecked() || Clock::us() - m_used < 900000) return;  // two people play: it doesn't jump to and fro
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->data(Qt::UserRole).toInt() == id) m_list->setCurrentRow(i);
}

int PadCheck::shownBit(int b) const {
    for (const PadInfo &i : m_c->engine->pads().pads()) {
        if (i.id != m_id) continue;
        const quint32 to = Pads::asShown(i.type, i.polled, m_type, Pads::bit(b));
        for (int k = 0; k < 32; ++k)
            if (to == Pads::bit(k)) return k;
    }
    return b;
}

void PadCheck::press(const PadPress &p) {
    if (!isVisible()) return;
    int b = int(Keys::vk(p.code)) - 1;
    if (p.down && b < Pads::LSUp) follow(p.id);
    if (p.id != m_id) return;
    b = shownBit(b);
    m_used = Clock::us();
    if (p.down) m_flash[b] = m_used;
    const Pads::Type type = m_type;
    if (p.down) {
        m_seen |= Pads::bit(b);
        ++m_counts[b];
        m_pad->setCounts(m_counts);
        auto *i = new QTreeWidgetItem;
        const QString l = Pads::label(type, b);
        i->setText(0, QStringLiteral("%1 s").arg(double(p.us - m_start) / 1e6, 0, 'f', 3));
        i->setText(1, l.isEmpty() ? Keys::name(p.code) : l);
        i->setToolTip(1, QStringLiteral("In macros: %1").arg(Keys::name(p.code)));
        i->setText(2, QStringLiteral("held"));
        i->setText(3, m_lastPress ? msText(double(p.us - m_lastPress) / 1000) : QString());
        for (const int k : {0, 2, 3}) i->setTextAlignment(k, Qt::AlignRight | Qt::AlignVCenter);
        m_lastPress = p.us;
        m_events->insertTopLevelItem(0, i);
        m_down[p.code] = {p.us, i};
        while (m_events->topLevelItemCount() > 400) {
            QTreeWidgetItem *old = m_events->takeTopLevelItem(m_events->topLevelItemCount() - 1);
            m_down.removeIf([old](const auto &x) { return x.value().row == old; });
            delete old;
        }
    } else if (m_down.contains(p.code)) {
        const Down d = m_down.take(p.code);
        d.row->setText(2, msText(double(p.us - d.at) / 1000));
    }
}

static QString stickText(double x, double y, Pads::StickCheck &c, const PadInfo &p) {
    const double r = std::hypot(x, y);
    double deg = std::atan2(x, y) * 180 / M_PI;  // clockwise from the top
    if (deg < 0) deg += 360;
    QString t = QStringLiteral("X %1   Y %2<br>%3 %").arg(x, 0, 'f', 3).arg(y, 0, 'f', 3).arg(r * 100, 0, 'f', 0);
    if (r > 0.05) t += QStringLiteral(" towards %1°").arg(deg, 0, 'f', 1);
    // as the controller itself counts
    if (p.polled) t += QStringLiteral("   ·   %1, %2").arg(qRound(x * (x < 0 ? 32768 : 32767))).arg(qRound(y * (y < 0 ? 32768 : 32767)));
    else if (Pads::playstation(p.type)) t += QStringLiteral("   ·   %1, %2 of 255").arg(qRound(128 + x * (x < 0 ? 128 : 127))).arg(qRound(128 - y * (y < 0 ? 127 : 128)));
    t += QStringLiteral("<br><span style='color:DIM'>rests %1 % off the middle").arg(c.rest() * 100, 0, 'f', 1);
    t += c.error() >= 0 ? QStringLiteral("<br>edge: %1 %, %2 % off a circle</span>").arg(c.reach() * 100, 0, 'f', 0).arg(c.error() * 100, 0, 'f', 1) : c.around() > 5 ? QStringLiteral("<br>edge: %1 % of it seen</span>").arg(c.around()) : QStringLiteral("<br>go round the edge to check it</span>");
    return Theme::rich(t);
}

void PadCheck::tick() {
    PadInfo p;
    int other = 0;
    for (const PadInfo &i : m_c->engine->pads().pads()) {
        if (i.id == m_id) p = i;
        const double far = qMax(std::hypot(i.state.lx, i.state.ly), std::hypot(i.state.rx, i.state.ry));
        if (far < 0.4) m_out.remove(i.id);
        else if (far > 0.6 && !m_out.contains(i.id)) {  // only now: not one that drifts, or lies on its stick
            m_out.insert(i.id);
            if (i.id == m_id) m_used = Clock::us();
            else other = i.id;
        }
    }
    if (other) follow(other);
    if (other && m_id == other) return;
    if (!p.id) {
        for (QLabel *t : {m_leftText, m_rightText, m_ltText, m_rtText}) t->clear();
        return;
    }
    const Pads::State &s = p.state;
    const qint64 now = Clock::us();
    m_type = shownAs(m_c->lib, keyOf(p), p);
    if (m_looked != p.id) {
        m_looked = p.id;
        looks(p);
    }
    quint32 held = Pads::asShown(p.type, p.polled, m_type, p.pressed);
    for (auto i = m_flash.cbegin(); i != m_flash.cend(); ++i)
        if (now - i.value() < 70000) held |= Pads::bit(i.key());
    m_pad->put(m_type, s, held, m_seen);
    m_left->put(s.lx, s.ly, p.pressed & Pads::bit(Pads::LS), now);
    m_right->put(s.rx, s.ry, p.pressed & Pads::bit(Pads::RS), now);
    m_lt->put(s.lt);
    m_rt->put(s.rt);
    if (++m_ticks % 3 && !m_leftText->text().isEmpty()) return;  // numbers needn't be as quick
    const auto trig = [&](double v) { return Pads::digitalTriggers(p.type) ? (v > 0 ? QStringLiteral("pressed") : QStringLiteral("not pressed")) : QStringLiteral("%1 %<br>%2 of 255").arg(v * 100, 0, 'f', 0).arg(qRound(v * 255)); };
    m_ltText->setText(trig(s.lt));
    m_rtText->setText(trig(s.rt));
    m_leftText->setText(stickText(s.lx, s.ly, m_left->check(), p));
    m_rightText->setText(stickText(s.rx, s.ry, m_right->check(), p));
    m_strong->setEnabled(p.rumble);
    m_weak->setEnabled(p.rumble);
    if (m_ticks % 24 && !m_info->text().isEmpty()) return;
    QStringList t;
    t << QStringLiteral("<b>%1</b>").arg((p.type == Pads::Type::Generic || p.type == Pads::Type::Unknown ? p.name : Pads::typeName(p.type)).toHtmlEscaped());
    QStringList how;
    if (!p.how.isEmpty()) how << p.how;
    if (s.battery >= 0) how << QStringLiteral("battery %1 %").arg(s.battery);
    if (s.charging) how << QStringLiteral("charging");
    if (!how.isEmpty()) t << how.join(QStringLiteral(", "));
    if (p.hz > 0 || p.best > 0) t << QStringLiteral("%1 %2 a second, %3 at best").arg(p.hz, 0, 'f', 0).arg(p.polled ? QStringLiteral("changes") : QStringLiteral("reports")).arg(p.best, 0, 'f', 0);
    else t << QStringLiteral("Move a stick to see how often it reports");
    if (p.worstMs > 0) t << QStringLiteral("Longest gap between two: %1").arg(msText(p.worstMs));
    if (p.polled) t << QStringLiteral("<span style='color:DIM'>Asked 1000 times a second. Windows tells nothing of a Share button or paddles on controllers of this kind.</span>");
    if (s.raw || (p.type == Pads::Type::Generic && !p.polled)) {
        QStringList b;
        for (int i = 0; i < 32; ++i)
            if (s.raw & (1u << i)) b << QString::number(i + 1);
        t << QStringLiteral("<span style='color:DIM'>Buttons by number: %1</span>").arg(b.isEmpty() ? QStringLiteral("none") : b.join(QStringLiteral(", ")));
    }
    m_info->setText(Theme::rich(t.join(QStringLiteral("<br>"))));
}

// ---------------------------------------------------------------------------------------------- DeviceList
DeviceList::DeviceList(FormContext *c, QWidget *parent) : QWidget(parent), m_c(c) {
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(12, 10, 12, 10);
    l->setSpacing(8);
    m_last = Theme::dim({}, true);
    l->addWidget(m_last);
    m_tree = table({QStringLiteral("Device"), QStringLiteral("Kind"), QStringLiteral("Model"), QStringLiteral("State"), QStringLiteral("In macros")}, 0);
    m_tree->setAccessibleName(QStringLiteral("Devices"));
    l->addWidget(m_tree, 1);
    auto *r = new QHBoxLayout;
    m_check = new QPushButton(QStringLiteral("Check it"));
    m_check->setAutoDefault(false);
    r->addWidget(m_check);
    r->addWidget(Theme::dim(QStringLiteral("A macro can be limited to some of these: Macro tab on the right of a macro, Devices. Recordings: Macro › Recording options."), true), 1);
    l->addLayout(r);
    const auto go = [this] {
        if (QTreeWidgetItem *i = m_tree->currentItem()) emit check(i->data(1, Qt::UserRole).toInt(), i->data(0, Qt::UserRole).toString());
    };
    connect(m_check, &QPushButton::clicked, this, go);
    connect(m_tree, &QTreeWidget::itemActivated, this, go);
    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *i) { m_check->setEnabled(i && i->data(1, Qt::UserRole).toInt() != Device::Software); });
    m_off.setSingleShot(true);
    m_off.setInterval(700);
    connect(&m_off, &QTimer::timeout, this, [this] {
        for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
            for (int k = 0; k < 5; ++k) m_tree->topLevelItem(i)->setBackground(k, QBrush());
    });
    connect(c->engine, &Engine::devicesChanged, this, &DeviceList::refresh, Qt::QueuedConnection);
    connect(c->lib, &Library::changed, this, [this] {
        if (isVisible()) refresh();
    }, Qt::QueuedConnection);
    refresh();
    m_check->setEnabled(false);
}

void DeviceList::refresh() {
    const QString was = m_tree->currentItem() ? m_tree->currentItem()->data(0, Qt::UserRole).toString() : QString();
    const QVector<Device> here = m_c->engine->devices().list();
    QVector<Device> all = m_c->engine->knownDevices();
    all.append(Device::software());
    const QSignalBlocker b(m_tree);
    m_tree->clear();
    for (const Device &d : std::as_const(all)) {
        const bool there = here.contains(d) || d.kind == Device::Software;
        int used = 0;
        for (const Macro &m : std::as_const(m_c->lib->macros))
            for (const DeviceUse &u : m.devices.list) used += d.is(u.id);
        auto *i = new QTreeWidgetItem(m_tree, {d.name, Device::kindName(d.kind), d.kind == Device::Software ? QString() : d.id.section(QLatin1Char(':'), 1), d.kind == Device::Software ? QString() : there ? QStringLiteral("connected") : QStringLiteral("not connected"), used ? QString::number(used) : QString()});
        i->setIcon(0, Theme::icon(Device::icon(d.kind), 15, there ? Theme::TEXT : Theme::TEXT_DIM));
        i->setData(0, Qt::UserRole, d.unit);
        i->setData(1, Qt::UserRole, int(d.kind));
        if (d.virt) i->setToolTip(0, QStringLiteral("Not a real device: a program made it, to send keys through it"));
        else if (!d.parts.isEmpty()) i->setToolTip(0, QStringLiteral("One device. To Windows it has several parts, such as a keyboard with a mouse in it"));
        if (d.kind == Device::Software) i->setToolTip(0, QStringLiteral("Input that other programs make: remote control, on-screen keyboards, other macro tools. Some touchpads report this way as well"));
        for (int k = 0; k < 5 && !there; ++k) i->setForeground(k, Theme::TEXT_DIM);
        if (d.unit == was) m_tree->setCurrentItem(i);
    }
    if (m_last->text().isEmpty()) m_last->setText(QStringLiteral("Press something to see which device it comes from."));
}

void DeviceList::flash(int dev, const QString &what) {
    const Device d = m_c->engine->devices().at(dev);
    if (!d.valid()) return;
    m_last->setText(QStringLiteral("%1: %2").arg(d.name, what));
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem *x = m_tree->topLevelItem(i);
        const bool it = x->data(0, Qt::UserRole).toString() == d.unit;
        for (int k = 0; k < 5; ++k) x->setBackground(k, it ? QBrush(Theme::SELECTED) : QBrush());
    }
    m_off.start();
}

void DeviceList::put(const HookEvent &e) {
    if (e.type != HookEvent::From || !isVisible()) return;
    if (e.code && e.down) flash(e.dev, Keys::name(e.code));
    else if (!e.code) flash(e.dev, QStringLiteral("moved"));
}

void DeviceList::pad(const PadPress &p) {
    if (p.down && isVisible()) flash(p.device, Keys::name(p.code));
}

// --------------------------------------------------------------------------------------------- DevicesPage
DevicesPage::DevicesPage(FormContext *c, QWidget *parent) : QWidget(parent), m_c(c) {
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(0);
    m_tabs = new QTabBar;
    m_tabs->setObjectName(QStringLiteral("innerTabs"));
    m_tabs->setProperty("rule", true);
    m_tabs->setAttribute(Qt::WA_StyledBackground);
    m_tabs->setDrawBase(false);
    m_tabs->setExpanding(false);
    m_tabs->setAccessibleName(QStringLiteral("Devices"));
    m_tabs->addTab(Theme::icon(QStringLiteral("usb"), 14), QStringLiteral("Connected"));
    m_tabs->addTab(Theme::icon(QStringLiteral("keyboard"), 14), QStringLiteral("Keyboard and mouse check"));
    m_tabs->addTab(Theme::icon(QStringLiteral("game"), 14), QStringLiteral("Controller check"));
    l->addWidget(m_tabs);
    m_stack = new QStackedWidget;
    m_stack->addWidget(m_list = new DeviceList(c));
    m_stack->addWidget(m_keys = new KeyCheck(c));
    m_stack->addWidget(m_pads = new PadCheck(c));
    l->addWidget(m_stack, 1);
    connect(m_tabs, &QTabBar::currentChanged, this, [this](int i) {
        m_stack->setCurrentIndex(i);
        if (i != 1) m_keys->leave();
        watch();
    });
    connect(m_list, &DeviceList::check, this, [this](int kind, const QString &unit) {
        show(kind == Device::Pad ? 2 : 1);
        if (kind != Device::Pad) {
            m_keys->choose(unit);
            m_keys->setRunning(true);
        }
    });
    connect(m_keys, &KeyCheck::runningChanged, this, &DevicesPage::watch);
    connect(c->engine, &Engine::watched, this, [this](const HookEvent &e) {
        m_list->put(e);
        m_keys->put(e);
    }, Qt::QueuedConnection);
    connect(&c->engine->pads(), &PadReader::press, m_list, &DeviceList::pad, Qt::QueuedConnection);
    connect(c->engine, &Engine::stateChanged, this, [this] {
        if (m_c->engine->blocked()) m_keys->leave();
        watch();
    }, Qt::QueuedConnection);
}

void DevicesPage::show(int tab) { m_tabs->setCurrentIndex(tab); }

// Windows tells about every input only while someone looks at them.
void DevicesPage::watch() {
    const bool front = isVisible() && window()->isActiveWindow() && !m_c->engine->blocked();
    const bool list = front && m_tabs->currentIndex() == 0;
    m_c->engine->setWatch(this, list || m_keys->running(), m_keys->running() && front);
    if (list != m_padsOn) {
        m_padsOn = list;
        list ? m_c->engine->pads().acquire(false) : m_c->engine->pads().release(false);
    }
}

void DevicesPage::showEvent(QShowEvent *) {
    window()->installEventFilter(this);
    watch();
}

void DevicesPage::hideEvent(QHideEvent *) {
    m_keys->leave();
    watch();
}

void DevicesPage::changeEvent(QEvent *e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::ActivationChange) watch();
}

bool DevicesPage::eventFilter(QObject *o, QEvent *e) {
    if (e->type() == QEvent::ActivationChange || e->type() == QEvent::WindowActivate || e->type() == QEvent::WindowDeactivate) QMetaObject::invokeMethod(this, &DevicesPage::watch, Qt::QueuedConnection);
    return QWidget::eventFilter(o, e);
}
