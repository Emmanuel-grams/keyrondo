// The tools for testing, windows, time and showing what's pressed.
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QCursor>
#include <QElapsedTimer>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScreen>
#include <QSet>
#include <QSpinBox>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <deque>
#include <functional>
#include <utility>

#include "core/defs.h"
#include "engine/assistant.h"
#include "engine/engine.h"
#include "engine/framecap.h"
#include "engine/winutil.h"
#include "ui/bindpage.h"
#include "ui/overlay.h"
#include "ui/motion.h"
#include "ui/padview.h"
#include "ui/theme.h"
#include "ui/tools.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

using namespace ToolUi;

namespace {
QPushButton *button(const QString &t, bool accent = false) {
    auto *b = new QPushButton(t);
    b->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    if (accent) b->setProperty("accent", true);
    return b;
}

void accent(QPushButton *b, bool on) {
    b->setProperty("accent", on);
    b->style()->unpolish(b);
    b->style()->polish(b);
}

// A mouse button or a key, as a person would say it.
QString spoken(Keys::Code c) {
    if (Keys::kind(c) == Keys::Mouse) {
        switch (Keys::vk(c)) {
        case Keys::LButton: return QStringLiteral("Left click");
        case Keys::RButton: return QStringLiteral("Right click");
        case Keys::MButton: return QStringLiteral("Middle click");
        case Keys::XButton1: return QStringLiteral("Back button");
        case Keys::XButton2: return QStringLiteral("Forward button");
        case Keys::WheelUp: return QStringLiteral("Wheel up");
        case Keys::WheelDown: return QStringLiteral("Wheel down");
        case Keys::WheelLeft: return QStringLiteral("Wheel left");
        case Keys::WheelRight: return QStringLiteral("Wheel right");
        default: break;
        }
    }
    return Keys::label(c);
}

// "Ctrl + Shift", for people; empty: none.
QString modWords(quint8 m) {
    QString s = Keys::modsText(m);
    s.chop(1);
    return s.replace(QLatin1Char('+'), QStringLiteral(" + "));
}

// Keys that type something by themselves: left out of what's shown unless asked, as they may be a password.
bool types(Keys::Code c) {
    if (Keys::kind(c) != Keys::Keyboard) return false;
    const quint8 vk = Keys::vk(c);
    return (vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z') || vk == VK_SPACE || (vk >= VK_NUMPAD0 && vk <= VK_DIVIDE) || (vk >= VK_OEM_1 && vk <= VK_OEM_3) ||
           (vk >= VK_OEM_4 && vk <= VK_OEM_8) || vk == VK_OEM_102;
}

// The modifiers held, from what's been seen.
struct Mods {
    quint8 held = 0;
    QSet<Keys::Code> down;
    void put(Keys::Code c, bool isDown) {
        if (isDown) down.insert(c);
        else down.remove(c);
        held = 0;
        for (const Keys::Code x : std::as_const(down)) held |= Keys::modOf(x);
    }
};

// Esc held for two seconds: what stops a test that keeps the keys. Timed from Esc going down, as it was seen: kept keys
// send no repeats, and Windows' own state of a kept key says it's up.
class EscHold {
public:
    std::function<void()> fire;
    EscHold() {
        m_timer.setInterval(100);
        QObject::connect(&m_timer, &QTimer::timeout, [this] { check(); });
    }
    void start() {
        m_since = 0;
        m_timer.start();
    }
    void stop() {
        m_since = 0;
        m_timer.stop();
    }
    void put(Keys::Code c, bool down, bool repeat) {
        if (c != Keys::fromName(QStringLiteral("Esc"))) return;
        if (!down) m_since = 0;
        else if (!repeat && !m_since) m_since = QDateTime::currentMSecsSinceEpoch();
        check();
    }
    void check() {
        if (m_since && QDateTime::currentMSecsSinceEpoch() - m_since >= 2000) {
            m_since = 0;
            if (fire) fire();
        }
    }

private:
    qint64 m_since = 0;
    QTimer m_timer;
};

// ================================================================================================ the key tester
class KeyTester : public Tool {
public:
    explicit KeyTester(FormContext *c) : Tool(c) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        m_go = button(QStringLiteral("Start"), true);
        m_go->setObjectName(QStringLiteral("keyStart"));
        m_keep = new QCheckBox(QStringLiteral("Keep the keys from other programs"));
        m_keep->setChecked(c->lib->setting(QStringLiteral("toolKeyKeep"), true).toBool());
        m_keep->setToolTip(QStringLiteral("Off: keys do what they always do as well, and are only looked at"));
        auto *clear = button(QStringLiteral("Clear"));
        auto *all = button(QStringLiteral("Copy all"));
        l->addWidget(row({m_go, m_keep, clear, all}));
        m_state = note(QStringLiteral("Stop, or hold Esc for two seconds, or the emergency stop. Left clicks always go through, so that Stop can be clicked."));
        l->addWidget(m_state);
        m_log = new QTreeWidget;
        m_log->setObjectName(QStringLiteral("keyLog"));
        m_log->setRootIsDecorated(false);
        m_log->setUniformRowHeights(true);
        m_log->setHeaderLabels({QStringLiteral("After"), QStringLiteral("Key"), QStringLiteral("With"), QStringLiteral(""), QStringLiteral("Held"), QStringLiteral("Repeats"),
                                QStringLiteral("VK"), QStringLiteral("Scan"), QStringLiteral("Extended"), QStringLiteral("To programs"), QStringLiteral("Device")});
        m_log->setAccessibleName(QStringLiteral("What arrived"));
        m_log->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
        m_log->setFont(Theme::figures(13));
        m_log->setMinimumHeight(320);
        l->addWidget(m_log, 1);
        connect(m_go, &QPushButton::clicked, this, [this] { m_on ? stop() : start(); });
        connect(m_keep, &QCheckBox::toggled, this, [this](bool on) {
            m_c->lib->setSetting(QStringLiteral("toolKeyKeep"), on);
            if (m_on) {   // the other way, at once
                stop();
                start();
            }
        });
        connect(clear, &QPushButton::clicked, this, [this] {
            m_log->clear();
            m_open.clear();
            m_last = 0;
        });
        connect(all, &QPushButton::clicked, this, [this] {
            QStringList out;
            QStringList head;
            for (int i = 0; i < m_log->columnCount(); ++i) head << m_log->headerItem()->text(i);
            out << head.join(QLatin1Char('\t'));
            for (int r = m_log->topLevelItemCount() - 1; r >= 0; --r) {
                QStringList cells;
                for (int i = 0; i < m_log->columnCount(); ++i) cells << m_log->topLevelItem(r)->text(i);
                out << cells.join(QLatin1Char('\t'));
            }
            if (copy(out.join(QLatin1Char('\n')))) emit said(QStringLiteral("Copied %1 lines").arg(m_log->topLevelItemCount()));
        });
        m_esc.fire = [this] { stop(); };
    }
    ~KeyTester() override { stop(); }
    void stopAll() override { stop(); }
    bool running() const { return m_on; }
    void start() {
        if (m_on) return;
        Engine *e = m_c->engine;
        if (e->blocked()) {
            emit said(QStringLiteral("%1 is running: Keyrondo doesn't look at keys while a blocked game runs.").arg(e->blockedBy()));
            return;
        }
        m_on = true;
        m_kept = m_keep->isChecked();
        if (m_kept) e->setCapture(true);
        e->setWatch(this, true);
        m_conn = connect(e, &Engine::watched, this, [this](const HookEvent &ev) { seen(ev); });
        m_esc.start();
        m_go->setText(QStringLiteral("Stop"));
        accent(m_go, false);
        m_state->setText(m_kept ? QStringLiteral("Testing: keys go nowhere else. Stop, or hold Esc for two seconds.")
                                : QStringLiteral("Testing: keys do what they always do, and show here. Stop, or hold Esc for two seconds."));
    }
    void stop() {
        if (!m_on) return;
        m_on = false;
        disconnect(m_conn);
        m_c->engine->setWatch(this, false);
        if (m_kept) m_c->engine->setCapture(false);
        m_esc.stop();
        m_go->setText(QStringLiteral("Start"));
        accent(m_go, true);
        m_state->setText(QStringLiteral("Stopped. Start again to go on; the lines stay until Clear."));
        m_mods = {};
        m_open.clear();
    }

private:
    void seen(const HookEvent &e) {
        if (!e.code) return;
        if (e.type == HookEvent::From) {   // raw input names the device: on the line of the same key, if it's there
            for (int r = 0; r < qMin(6, m_log->topLevelItemCount()); ++r) {
                QTreeWidgetItem *it = m_log->topLevelItem(r);
                if (it->data(0, Qt::UserRole).toUInt() == e.code && it->data(1, Qt::UserRole).toBool() == e.down && it->text(10).isEmpty()) {
                    it->setText(10, e.dev >= 0 ? m_c->engine->devices().at(e.dev).name : QString());
                    break;
                }
            }
            return;
        }
        if (e.type != HookEvent::Seen) return;
        m_esc.put(e.code, e.down, e.repeat);
        const quint8 own = Keys::modOf(e.code);
        if (e.repeat && e.down) {   // the line of the press counts it
            if (QTreeWidgetItem *it = m_open.value(e.code)) it->setText(5, QString::number(it->text(5).toInt() + 1));
            return;
        }
        const quint8 with = m_mods.held & ~own;
        m_mods.put(e.code, e.down);
        const qint64 after = m_last ? (e.us - m_last) / 1000 : 0;
        m_last = e.us;
        QString held;
        if (!e.down)
            if (QTreeWidgetItem *d = m_open.take(e.code)) held = QStringLiteral("%1 ms").arg((e.us - d->data(2, Qt::UserRole).toLongLong()) / 1000);
        const bool ext = (e.scan & 0x100) || Keys::extended(e.code);
        const QString to = e.index == 1 ? QStringLiteral("kept") : e.index == 2 ? QStringLiteral("sent by Keyrondo") : QStringLiteral("passed on");
        auto *it = new QTreeWidgetItem({m_log->topLevelItemCount() ? QStringLiteral("%1 ms").arg(after) : QString(), Keys::name(e.code), with ? Keys::modsText(with).chopped(1) : QString(),
                                        e.down ? QStringLiteral("down") : QStringLiteral("up"), held, e.down ? QStringLiteral("0") : QString(),
                                        Keys::kind(e.code) == Keys::Keyboard ? QStringLiteral("0x%1").arg(Keys::vk(e.code), 2, 16, QLatin1Char('0')) : QString(),
                                        e.scan ? QStringLiteral("0x%1").arg(e.scan & 0x1ff, 3, 16, QLatin1Char('0')) : QString(),
                                        Keys::kind(e.code) == Keys::Keyboard ? (ext ? QStringLiteral("yes") : QStringLiteral("no")) : QString(), to, QString()});
        it->setData(0, Qt::UserRole, e.code);
        it->setData(1, Qt::UserRole, e.down);
        it->setData(2, Qt::UserRole, e.us);
        if (e.index == 2) it->setForeground(1, Theme::TEXT_DIM);
        m_log->insertTopLevelItem(0, it);
        if (e.down) m_open.insert(e.code, it);
        while (m_log->topLevelItemCount() > 2000) {
            QTreeWidgetItem *x = m_log->takeTopLevelItem(m_log->topLevelItemCount() - 1);
            for (auto o = m_open.begin(); o != m_open.end();)
                o = o.value() == x ? m_open.erase(o) : std::next(o);
            delete x;
        }
    }
    QPushButton *m_go;
    QCheckBox *m_keep;
    QLabel *m_state;
    QTreeWidget *m_log;
    bool m_on = false, m_kept = false;
    QMetaObject::Connection m_conn;
    Mods m_mods;
    QHash<Keys::Code, QTreeWidgetItem *> m_open;   // the line of each key that's down
    qint64 m_last = 0;
    EscHold m_esc;
};

// ================================================================================================ rollover
class Rollover : public Tool {
public:
    explicit Rollover(FormContext *c) : Tool(c) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        m_go = button(QStringLiteral("Start"), true);
        m_next = button(QStringLiteral("Next"));
        m_next->setToolTip(QStringLiteral("On to the next step, counting what didn't come"));
        m_next->setEnabled(false);
        l->addWidget(row({m_go, m_next}));
        m_ask = new QLabel(QStringLiteral("Start, then hold the keys each step names, all at once."));
        Theme::type(m_ask, Theme::Type::Subtitle);
        l->addWidget(m_ask);
        m_kb = new KeyboardView;
        m_kb->setChecking(true);
        m_kb->setMinimumHeight(230);
        l->addWidget(m_kb);
        m_out = new QListWidget;
        m_out->setObjectName(QStringLiteral("rolloverResults"));
        m_out->setAccessibleName(QStringLiteral("Results of each step"));
        m_out->setMinimumHeight(150);
        l->addWidget(m_out);
        l->addWidget(note(QStringLiteral("Blocked: held but never came. Ghost: came without being pressed. Keys go nowhere else while it runs; left clicks do, "
                                         "and holding Esc for two seconds stops it.")));
        connect(m_go, &QPushButton::clicked, this, [this] { m_on ? stop() : start(); });
        connect(m_next, &QPushButton::clicked, this, [this] { finishStep(); });
        m_esc.fire = [this] { stop(); };
    }
    ~Rollover() override { stop(); }
    void stopAll() override { stop(); }
    static QVector<QStringList> steps() {
        return {{"W", "A", "S", "D"},       {"W", "A", "LShift", "Space"}, {"W", "D", "LShift", "Space"}, {"Q", "W", "E", "R"},
                {"A", "S", "D", "F"},       {"W", "A", "S", "D", "Space"}, {"LCtrl", "W", "A", "Space"},  {"1", "2", "3", "4"},
                {"Z", "X", "C", "V"},       {"W", "A", "S", "D", "LShift", "Space"}};
    }
    // What a step found: held but never down at once (blocked), and down without being asked (ghost).
    static QString verdict(const QStringList &want, const QSet<QString> &best, const QSet<QString> &extra) {
        QStringList blocked, ghost(extra.begin(), extra.end());
        for (const QString &k : want)
            if (!best.contains(k)) blocked << k;
        ghost.sort();
        if (blocked.isEmpty() && ghost.isEmpty()) return QStringLiteral("%1: all came").arg(want.join(QLatin1Char(' ')));
        QStringList t;
        if (!blocked.isEmpty()) t << QStringLiteral("blocked %1").arg(blocked.join(QLatin1Char(' ')));
        if (!ghost.isEmpty()) t << QStringLiteral("ghost %1").arg(ghost.join(QLatin1Char(' ')));
        return QStringLiteral("%1: %2").arg(want.join(QLatin1Char(' ')), t.join(QStringLiteral("; ")));
    }

private:
    void start() {
        Engine *e = m_c->engine;
        if (m_on || e->blocked()) return;
        m_on = true;
        m_out->clear();
        m_step = -1;
        e->setCapture(true);
        e->setWatch(this, true);
        m_conn = connect(e, &Engine::watched, this, [this](const HookEvent &ev) {
            if (ev.type == HookEvent::Seen && ev.code && Keys::kind(ev.code) == Keys::Keyboard) put(ev.code, ev.down, ev.repeat);
        });
        m_esc.start();
        m_go->setText(QStringLiteral("Stop"));
        m_next->setEnabled(true);
        nextStep();
    }
    void stop() {
        if (!m_on) return;
        m_on = false;
        disconnect(m_conn);
        m_c->engine->setWatch(this, false);
        m_c->engine->setCapture(false);
        m_esc.stop();
        m_go->setText(QStringLiteral("Start"));
        m_next->setEnabled(false);
        m_kb->clearPressed();
        m_kb->setMarks({});
        if (m_step < steps().size()) m_ask->setText(QStringLiteral("Stopped."));
    }
    void nextStep() {
        ++m_step;
        m_down.clear();
        m_best.clear();
        m_extra.clear();
        m_kb->clearPressed();
        if (m_step >= steps().size()) {
            m_ask->setText(QStringLiteral("Done: %1 steps.").arg(steps().size()));
            stop();
            return;
        }
        const QStringList want = steps()[m_step];
        QHash<Keys::Code, KeyboardView::Mark> marks;
        for (const QString &k : want) marks.insert(Keys::fromName(k), {Theme::ACCENT, {}});
        m_kb->setMarks(marks);
        m_ask->setText(QStringLiteral("Step %1 of %2: hold %3").arg(m_step + 1).arg(steps().size()).arg(want.join(QStringLiteral(" + "))));
    }
    void put(Keys::Code c, bool down, bool repeat) {
        m_esc.put(c, down, repeat);
        if (!m_on || m_step < 0 || m_step >= steps().size()) return;
        const QString n = Keys::name(c);
        const QStringList want = steps()[m_step];
        m_kb->setPressed(c, down);
        if (down) {
            m_down.insert(n);
            if (!want.contains(n) && n != QLatin1String("Esc")) m_extra.insert(n);
        } else m_down.remove(n);
        QSet<QString> now;
        for (const QString &k : want)
            if (m_down.contains(k)) now.insert(k);
        if (now.size() > m_best.size()) m_best = now;
        if (m_best.size() == want.size() && !m_done) {   // all of them at once: let go, and on
            m_done = true;
            m_ask->setText(QStringLiteral("All of them came. Let go for the next step."));
        }
        if (m_done && m_down.isEmpty()) {
            m_done = false;
            finishStep();
        }
    }
    void finishStep() {
        if (m_step < 0 || m_step >= steps().size()) return;
        m_out->addItem(verdict(steps()[m_step], m_best, m_extra));
        m_done = false;
        nextStep();
    }
    QPushButton *m_go, *m_next;
    QLabel *m_ask;
    KeyboardView *m_kb;
    QListWidget *m_out;
    bool m_on = false, m_done = false;
    int m_step = -1;
    QSet<QString> m_down, m_best, m_extra;
    QMetaObject::Connection m_conn;
    EscHold m_esc;
};

// ================================================================================================ click speed and reaction
// An area that counts what lands on it: clicks of any button, and keys while it has the focus.
class HitArea : public QFrame {
public:
    std::function<void()> hit;
    QString big, small;
    QColor back = Theme::PANEL_2;
    HitArea() {
        setFocusPolicy(Qt::StrongFocus);
        setMinimumHeight(220);
        setCursor(Qt::PointingHandCursor);
    }

protected:
    void mousePressEvent(QMouseEvent *) override {
        setFocus();
        if (hit) hit();
    }
    void keyPressEvent(QKeyEvent *e) override {
        if (e->isAutoRepeat() || e->key() == Qt::Key_Tab || e->key() == Qt::Key_Backtab) return QFrame::keyPressEvent(e);
        if (hit) hit();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(hasFocus() ? Theme::ACCENT : Theme::BORDER, 1.5));
        p.setBrush(back);
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 8, 8);
        QFont f = font();
        f.setPixelSize(30);
        f.setWeight(QFont::DemiBold);
        p.setFont(f);
        p.setPen(back.lightness() > 150 ? QColor(0x14, 0x14, 0x14) : Theme::TEXT);
        p.drawText(rect().adjusted(10, 0, -10, -height() / 5), Qt::AlignCenter | Qt::TextWordWrap, big);
        f.setPixelSize(13);
        f.setWeight(QFont::Normal);
        p.setFont(f);
        p.drawText(rect().adjusted(10, height() / 2, -10, -10), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, small);
    }
};

class ClickSpeed : public Tool {
public:
    explicit ClickSpeed(FormContext *c) : Tool(c) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        m_len = new QComboBox;
        m_len->setAccessibleName(QStringLiteral("How long"));
        for (int s : {5, 10, 30}) m_len->addItem(QStringLiteral("%1 seconds").arg(s), s);
        m_len->setCurrentIndex(1);
        l->addWidget(row({Theme::dim(QStringLiteral("For")), m_len}));
        m_pad = new HitArea;
        m_pad->setObjectName(QStringLiteral("clickPad"));
        m_pad->setAccessibleName(QStringLiteral("Click or press keys here"));
        m_pad->big = QStringLiteral("Click here to start");
        m_pad->small = QStringLiteral("Any mouse button, or keys while it's chosen");
        l->addWidget(m_pad);
        m_best = Theme::dim({});
        l->addWidget(m_best);
        l->addStretch(1);
        m_pad->hit = [this] { hit(); };
        connect(m_len, &QComboBox::activated, this, [this] { reset(); });
        m_timer.setInterval(50);
        connect(&m_timer, &QTimer::timeout, this, &ClickSpeed::tick);
        showBest();
    }
    void hit() {
        if (m_ended.isValid() && m_ended.elapsed() < 800) return;   // the last clicks of a round don't start the next one
        if (!m_timer.isActive()) {
            m_n = 0;
            m_clock.start();
            m_timer.start();
        }
        ++m_n;
        tick();
    }

private:
    void reset() {
        m_timer.stop();
        m_n = 0;
        m_pad->big = QStringLiteral("Click here to start");
        m_pad->update();
    }
    void tick() {
        const double len = m_len->currentData().toInt() * 1000.0, t = m_clock.elapsed();
        if (t >= len) {
            m_timer.stop();
            m_ended.start();
            const double rate = m_n / (len / 1000);
            m_pad->big = QStringLiteral("%1 a second").arg(rate, 0, 'f', 1);
            m_pad->small = QStringLiteral("%1 in %2 seconds. Click to go again.").arg(m_n).arg(len / 1000);
            const QString key = QStringLiteral("toolClickBest%1").arg(int(len / 1000));
            if (rate > m_c->lib->setting(key, 0.0).toDouble()) m_c->lib->setSetting(key, rate);
            showBest();
            emit said(QStringLiteral("%1 a second").arg(rate, 0, 'f', 1));
        } else {
            m_pad->big = QString::number(m_n);
            m_pad->small = QStringLiteral("%1 s left").arg((len - t) / 1000, 0, 'f', 1);
        }
        m_pad->update();
    }
    void showBest() {
        QStringList t;
        for (int s : {5, 10, 30})
            if (const double b = m_c->lib->setting(QStringLiteral("toolClickBest%1").arg(s), 0.0).toDouble(); b > 0) t << QStringLiteral("%1 s: %2 a second").arg(s).arg(b, 0, 'f', 1);
        m_best->setText(t.isEmpty() ? QString() : QStringLiteral("Best so far: ") + t.join(QStringLiteral(" · ")));
    }
    QComboBox *m_len;
    HitArea *m_pad;
    QLabel *m_best;
    QTimer m_timer;
    QElapsedTimer m_clock, m_ended;
    int m_n = 0;
};

class Reaction : public Tool {
public:
    explicit Reaction(FormContext *c) : Tool(c) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        m_pad = new HitArea;
        m_pad->setObjectName(QStringLiteral("reactionPad"));
        m_pad->setAccessibleName(QStringLiteral("Click or press a key when it turns green"));
        m_pad->setMinimumHeight(260);
        l->addWidget(m_pad);
        m_times = Theme::dim({});
        l->addWidget(m_times);
        l->addWidget(note(QStringLiteral("Part of the time is the PC's: the mouse or keyboard, Windows, and the monitor showing the new colour. The same PC "
                                         "gives comparable numbers; another PC may not.")));
        l->addStretch(1);
        m_pad->hit = [this] { hit(); };
        m_wait.setSingleShot(true);
        connect(&m_wait, &QTimer::timeout, this, [this] {
            m_state = Go;
            m_pad->back = Theme::GOOD;
            m_pad->big = QStringLiteral("Now!");
            m_pad->small.clear();
            m_pad->repaint();   // drawn now, and the clock starts after it
            m_clock.start();
        });
        idle();
    }
    void shown(bool on) override {
        if (!on && m_state != Idle) idle();
    }

private:
    enum State { Idle, Waiting, Go, Shown };
    void idle() {
        m_wait.stop();
        m_state = Idle;
        m_round.clear();
        m_pad->back = Theme::PANEL_2;
        m_pad->big = QStringLiteral("Click here to start");
        m_pad->small = QStringLiteral("Then click, or press a key, as soon as it turns green. Five times.");
        m_pad->update();
    }
    void waitAgain() {
        m_state = Waiting;
        m_pad->back = Theme::tone(0x5a, 0x24, 0x24);
        m_pad->big = QStringLiteral("Wait for green…");
        m_pad->small = QStringLiteral("Round %1 of 5").arg(m_round.size() + 1);
        m_pad->update();
        m_wait.start(1500 + int(QRandomGenerator::global()->bounded(2500)));
    }
    void hit() {
        switch (m_state) {
        case Idle:
        case Shown:
            if (m_state == Shown && m_round.size() >= 5) m_round.clear();
            waitAgain();
            return;
        case Waiting:
            m_wait.stop();
            m_pad->big = QStringLiteral("Too soon");
            m_pad->small = QStringLiteral("Click to try this round again");
            m_pad->back = Theme::PANEL_2;
            m_state = Shown;
            m_pad->update();
            return;
        case Go: {
            const int ms = int(m_clock.elapsed());
            m_round << ms;
            m_state = Shown;
            m_pad->back = Theme::PANEL_2;
            m_pad->big = QStringLiteral("%1 ms").arg(ms);
            if (m_round.size() < 5) m_pad->small = QStringLiteral("Click for round %1").arg(m_round.size() + 1);
            else {
                int sum = 0;
                for (int x : std::as_const(m_round)) sum += x;
                const int avg = sum / int(m_round.size());
                m_pad->small = QStringLiteral("Average of five: %1 ms. Click to start again.").arg(avg);
                const int best = m_c->lib->setting(QStringLiteral("toolReactionBest"), 0).toInt();
                if (!best || avg < best) m_c->lib->setSetting(QStringLiteral("toolReactionBest"), avg);
                emit said(QStringLiteral("Average %1 ms").arg(avg));
            }
            QStringList t;
            for (int x : std::as_const(m_round)) t << QString::number(x);
            const int best = m_c->lib->setting(QStringLiteral("toolReactionBest"), 0).toInt();
            m_times->setText(QStringLiteral("This time: %1 ms%2").arg(t.join(QStringLiteral(", ")), best ? QStringLiteral(" · best average so far %1 ms").arg(best) : QString()));
            m_pad->update();
            return;
        }
        }
    }
    HitArea *m_pad;
    QLabel *m_times;
    QTimer m_wait;
    QElapsedTimer m_clock;
    State m_state = Idle;
    QVector<int> m_round;
};

// ================================================================================================ windows
// The windows one can switch to, in a list to choose from; Keyrondo's own left out.
class WindowPick : public QWidget {
public:
    QComboBox *combo;
    WindowPick() {
        auto *l = new QHBoxLayout(this);
        l->setContentsMargins(0, 0, 0, 0);
        l->setSpacing(8);
        combo = new QComboBox;
        combo->setAccessibleName(QStringLiteral("Window"));
        combo->setMinimumWidth(320);
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        auto *again = new QPushButton(QStringLiteral("Look again"));
        auto *pick = new QPushButton(QStringLiteral("Click on it…"));
        l->addWidget(combo, 1);
        l->addWidget(pick);
        l->addWidget(again);
        QObject::connect(again, &QPushButton::clicked, this, [this] { fill(); });
        QObject::connect(pick, &QPushButton::clicked, this, [this] {
            const Overlay::Result r = Overlay::pick(Overlay::Window, window());
            if (!r.ok) return;
            fill();
            const Win::Hwnd h = Win::find(r.window);
            const int i = combo->findData(QVariant::fromValue<qulonglong>(h));
            if (i >= 0) combo->setCurrentIndex(i);
        });
        fill();
    }
    void fill() {
        const Win::Hwnd was = hwnd();
        combo->clear();
        const quint32 me = quint32(QCoreApplication::applicationPid());
        for (const Win::Info &w : Win::list()) {
            if (w.pid == me || w.title.isEmpty()) continue;
            combo->addItem(QStringLiteral("%1  —  %2").arg(w.title.left(60), w.exe), QVariant::fromValue<qulonglong>(w.hwnd));
        }
        const int i = combo->findData(QVariant::fromValue<qulonglong>(was));
        if (i >= 0) combo->setCurrentIndex(i);
    }
    Win::Hwnd hwnd() const { return Win::Hwnd(combo->currentData().toULongLong()); }
};

class OnTop : public Tool {
public:
    explicit OnTop(FormContext *c) : Tool(c) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        m_pick = new WindowPick;
        l->addWidget(m_pick);
        auto *on = button(QStringLiteral("Keep it on top"), true);
        auto *off = button(QStringLiteral("Let it go"));
        l->addWidget(row({on, off}));
        m_key = new QCheckBox(QStringLiteral("Ctrl+Win+T keeps the window in front on top, or lets it go, from anywhere"));
        m_key->setChecked(c->lib->setting(QStringLiteral("toolTopKey"), false).toBool());
        l->addWidget(m_key);
        l->addWidget(title(QStringLiteral("On top now")));
        m_now = new QListWidget;
        m_now->setAccessibleName(QStringLiteral("Windows on top now"));
        m_now->setMinimumHeight(140);
        l->addWidget(m_now);
        auto *letGo = button(QStringLiteral("Let go of the one chosen"));
        l->addWidget(letGo);
        l->addWidget(note(QStringLiteral("Windows of programs that run as administrator can't be changed by Keyrondo unless it runs so too.")));
        l->addStretch(1);
        connect(on, &QPushButton::clicked, this, [this] { set(m_pick->hwnd(), true); });
        connect(off, &QPushButton::clicked, this, [this] { set(m_pick->hwnd(), false); });
        connect(letGo, &QPushButton::clicked, this, [this] {
            if (QListWidgetItem *it = m_now->currentItem()) set(Win::Hwnd(it->data(Qt::UserRole).toULongLong()), false);
        });
        connect(m_key, &QCheckBox::toggled, this, [this](bool v) {
            m_c->lib->setSetting(QStringLiteral("toolTopKey"), v);
            registerKey();
        });
        m_timer.setInterval(1500);
        connect(&m_timer, &QTimer::timeout, this, &OnTop::list);
        registerKey();
    }
    ~OnTop() override { ToolsPage::hotkey(ToolsPage::HotTop, {}); }
    void shown(bool on) override {
        if (on) {
            m_pick->fill();
            list();
            m_timer.start();
        } else m_timer.stop();
    }
    bool hot(int id) override {
        if (id != ToolsPage::HotTop) return false;
        const Win::Hwnd h = Win::active();
        const Win::Info w = Win::info(h);
        if (!h || w.pid == quint32(QCoreApplication::applicationPid())) return true;
        const bool top = !Win::isTop(h);
        Win::setTop(h, top);
        emit m_c->engine->showRequested({{"kind", "osd"}, {"text", top ? QStringLiteral("On top: %1").arg(w.title.left(50)) : QStringLiteral("Not on top any more")}, {"ms", 1500}});
        list();
        return true;
    }

private:
    void registerKey() {
        const bool want = m_key->isChecked();
        const bool ok = ToolsPage::hotkey(ToolsPage::HotTop, want ? QStringLiteral("Ctrl+Win+T") : QString());
        if (want && !ok) emit said(QStringLiteral("Ctrl+Win+T is taken by another program (PowerToys' Always On Top uses it)."));
    }
    void set(Win::Hwnd h, bool on) {
        if (!h) return;
        Win::setTop(h, on);
        emit said(Win::isTop(h) == on ? (on ? QStringLiteral("On top: %1").arg(Win::title(h)) : QStringLiteral("Let go: %1").arg(Win::title(h)))
                                      : QStringLiteral("Windows didn't let that window change"));
        list();
    }
    void list() {
        m_now->clear();
        const quint32 me = quint32(QCoreApplication::applicationPid());
        for (const Win::Info &w : Win::list())
            if (w.pid != me && Win::isTop(w.hwnd)) {
                auto *it = new QListWidgetItem(QStringLiteral("%1  —  %2").arg(w.title.left(60), w.exe));
                it->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(w.hwnd));
                m_now->addItem(it);
            }
    }
    WindowPick *m_pick;
    QCheckBox *m_key;
    QListWidget *m_now;
    QTimer m_timer;
};

QRect monitorOf(Win::Hwnd h, bool work) {
    MONITORINFO mi{};
    mi.cbSize = sizeof mi;
    if (!GetMonitorInfoW(MonitorFromWindow(HWND(h), MONITOR_DEFAULTTONEAREST), &mi)) return {};
    const RECT r = work ? mi.rcWork : mi.rcMonitor;
    return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
}

class Size : public Tool {
public:
    explicit Size(FormContext *c) : Tool(c) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        m_pick = new WindowPick;
        l->addWidget(m_pick);
        m_preset = new QComboBox;
        m_preset->setAccessibleName(QStringLiteral("Size"));
        for (const QSize s : {QSize(1280, 720), QSize(1600, 900), QSize(1920, 1080), QSize(2560, 1440), QSize(1024, 768), QSize(800, 600)})
            m_preset->addItem(QStringLiteral("%1 × %2").arg(s.width()).arg(s.height()), s);
        m_preset->addItem(QStringLiteral("My own"), QSize());
        m_w = new QSpinBox;
        m_h = new QSpinBox;
        for (QSpinBox *s : {m_w, m_h}) {
            s->setRange(100, 16000);
            s->setSuffix(QStringLiteral(" px"));
        }
        m_w->setValue(1280);
        m_h->setValue(720);
        m_inside = new QComboBox;
        m_inside->addItem(QStringLiteral("Its inside: the picture, without the frame"), true);
        m_inside->addItem(QStringLiteral("The whole window, with its frame"), false);
        m_where = new QComboBox;
        m_where->addItem(QStringLiteral("Where it is"), QStringLiteral("keep"));
        m_where->addItem(QStringLiteral("In the middle of its monitor"), QStringLiteral("centre"));
        m_where->addItem(QStringLiteral("At a position"), QStringLiteral("at"));
        m_x = new QSpinBox;
        m_y = new QSpinBox;
        for (QSpinBox *s : {m_x, m_y}) s->setRange(-32000, 32000);
        auto *f = new QFormLayout;
        f->addRow(QStringLiteral("Size"), m_preset);
        f->addRow(QStringLiteral("Width, height"), row({m_w, m_h}));
        f->addRow(QStringLiteral("Of"), m_inside);
        f->addRow(QStringLiteral("Place"), m_where);
        f->addRow(QStringLiteral("x, y"), row({m_x, m_y}));
        l->addLayout(f);
        auto *apply = button(QStringLiteral("Apply"), true);
        m_back = button(QStringLiteral("Put it back"));
        m_back->setEnabled(false);
        l->addWidget(row({apply, m_back}));
        l->addWidget(note(QStringLiteral("Some games keep their own size and change it back; their own settings are the place for those.")));
        l->addStretch(1);
        connect(m_preset, &QComboBox::activated, this, [this] {
            const QSize s = m_preset->currentData().toSize();
            if (s.isValid()) m_w->setValue(s.width()), m_h->setValue(s.height());
        });
        connect(apply, &QPushButton::clicked, this, [this] {
            const Win::Hwnd h = m_pick->hwnd();
            if (!h) return;
            m_was = Win::info(h).rect;
            m_wasOf = h;
            const QRect r = target(h, QSize(m_w->value(), m_h->value()), m_inside->currentData().toBool(), m_where->currentData().toString(), QPoint(m_x->value(), m_y->value()));
            if (IsZoomed(HWND(h))) ShowWindow(HWND(h), SW_RESTORE);
            Win::moveTo(h, r, true, true);
            m_back->setEnabled(true);
            const QRect now = Win::info(h).rect;
            emit said(now.size() == r.size() ? QStringLiteral("%1 is %2 × %3 now").arg(Win::title(h).left(40)).arg(m_w->value()).arg(m_h->value())
                                             : QStringLiteral("The window kept a size of its own: %1 × %2").arg(now.width()).arg(now.height()));
        });
        connect(m_back, &QPushButton::clicked, this, [this] {
            if (!m_wasOf) return;
            Win::moveTo(m_wasOf, m_was, true, true);
            m_back->setEnabled(false);
            emit said(QStringLiteral("Put back"));
        });
    }
    void shown(bool on) override {
        if (on) m_pick->fill();
    }
    // The window's outer rectangle for a size of its inside or of all of it, at a place.
    static QRect target(Win::Hwnd h, QSize want, bool inside, const QString &where, QPoint at) {
        RECT wr{}, cr{};
        GetWindowRect(HWND(h), &wr);
        GetClientRect(HWND(h), &cr);
        const QSize frame = inside ? QSize((wr.right - wr.left) - (cr.right - cr.left), (wr.bottom - wr.top) - (cr.bottom - cr.top)) : QSize(0, 0);
        const QSize outer = want + frame;
        QPoint p(wr.left, wr.top);
        if (where == QLatin1String("centre")) {
            const QRect m = monitorOf(h, true);
            p = m.center() - QPoint(outer.width() / 2, outer.height() / 2);
        } else if (where == QLatin1String("at"))
            p = at;
        return QRect(p, outer);
    }

private:
    WindowPick *m_pick;
    QComboBox *m_preset, *m_inside, *m_where;
    QSpinBox *m_w, *m_h, *m_x, *m_y;
    QPushButton *m_back;
    QRect m_was;
    Win::Hwnd m_wasOf = 0;
};

class Borderless : public Tool {
public:
    explicit Borderless(FormContext *c) : Tool(c) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        m_pick = new WindowPick;
        l->addWidget(m_pick);
        auto *on = button(QStringLiteral("Borderless, on its whole monitor"), true);
        auto *off = button(QStringLiteral("Put it back"));
        l->addWidget(row({on, off}));
        l->addWidget(note(QStringLiteral("Set the game to windowed first. It takes away the frame and the title bar and fills the monitor the window is on; "
                                         "“Put it back” gives back both. Games on the blocked list are left alone.")));
        l->addStretch(1);
        connect(on, &QPushButton::clicked, this, [this] { make(m_pick->hwnd()); });
        connect(off, &QPushButton::clicked, this, [this] { back(m_pick->hwnd()); });
    }
    ~Borderless() override {
        for (const Win::Hwnd h : m_saved.keys()) back(h, false);
    }
    void shown(bool on) override {
        if (on) m_pick->fill();
    }

private:
    struct Saved {
        LONG_PTR style, ex;
        QRect rect;
    };
    void make(Win::Hwnd h) {
        if (!h || m_saved.contains(h)) return;
        const Win::Info w = Win::info(h);
        Assistant *a = m_c->engine->assistant();
        if (a && a->isBlocked && a->isBlocked(w.exe)) {
            emit said(QStringLiteral("%1 is on the blocked list: left alone.").arg(w.exe));
            return;
        }
        const HWND hw = HWND(h);
        const Saved s{GetWindowLongPtrW(hw, GWL_STYLE), GetWindowLongPtrW(hw, GWL_EXSTYLE), w.rect};
        SetLastError(0);
        if (!SetWindowLongPtrW(hw, GWL_STYLE, s.style & ~LONG_PTR(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU)) && GetLastError()) {
            emit said(QStringLiteral("Windows didn't let that window change; it may run as administrator."));
            return;
        }
        SetWindowLongPtrW(hw, GWL_EXSTYLE, s.ex & ~LONG_PTR(WS_EX_DLGMODALFRAME | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE | WS_EX_WINDOWEDGE));
        const QRect m = monitorOf(h, false);
        SetWindowPos(hw, nullptr, m.x(), m.y(), m.width(), m.height(), SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOOWNERZORDER);
        m_saved.insert(h, s);
        emit said(QStringLiteral("%1: borderless").arg(w.title.left(50)));
    }
    void back(Win::Hwnd h, bool say = true) {
        if (!m_saved.contains(h)) return;
        const Saved s = m_saved.take(h);
        const HWND hw = HWND(h);
        if (!IsWindow(hw)) return;
        SetWindowLongPtrW(hw, GWL_STYLE, s.style);
        SetWindowLongPtrW(hw, GWL_EXSTYLE, s.ex);
        SetWindowPos(hw, nullptr, s.rect.x(), s.rect.y(), s.rect.width(), s.rect.height(), SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOOWNERZORDER);
        if (say) emit said(QStringLiteral("Put back"));
    }
    WindowPick *m_pick;
    QHash<Win::Hwnd, Saved> m_saved;
};

// A program's frame rate, capped in the graphics driver for as long as it's wanted (engine/framecap.h). The driver
// reads it when the program starts. Put back by hand, when the program has closed, or when Keyrondo closes; one that
// Keyrondo couldn't put back is put back when it starts again.
class FrameLimit : public Tool {
public:
    explicit FrameLimit(FormContext *c) : Tool(c) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        m_def.params = {P::of(PT::Exe, "exe", "Program").hint("Its exe, as the list or the pick on the screen gives it"),
                        P::num("fps", "At most", 60).sfx("frames a second").range(1, FrameCap::FPS_MAX).hint("For G-SYNC and FreeSync, a few below the monitor's rate: 141 at 144 Hz"),
                        P::check("untilClose", "Put it back once the program has closed", true)};
        m_form = new Form(c);
        m_form->setMaximumWidth(560);
        QJsonObject v;
        for (const Param &p : std::as_const(m_def.params)) v[p.id] = p.def;
        const QJsonObject have = QJsonObject::fromVariantMap(c->lib->setting(QStringLiteral("frameLimit")).toMap());
        for (auto it = have.begin(); it != have.end(); ++it) v[it.key()] = it.value();
        m_form->setDef(&m_def, v);
        l->addWidget(m_form);
        m_go = button(QStringLiteral("Limit it"), true);
        m_back = button(QStringLiteral("Put it back"));
        l->addWidget(row({m_go, m_back}));
        m_state = note({});
        m_state->setObjectName(QStringLiteral("frameState"));
        m_state->hide();
        l->addWidget(m_state);
        l->addWidget(note(QStringLiteral("Set in the NVIDIA driver, like Max Frame Rate in its control panel: nothing is put into the game, so anti-cheat has nothing to see. "
                                         "The driver reads it when the program starts: start the game after this, or restart it. The same goes for putting it back.")));
        l->addStretch(1);
        m_look.setSingleShot(true);
        m_look.setInterval(400);
        m_watch.setInterval(2000);  // only while a limit is on: whether its program has closed
        connect(m_form, &Form::changed, this, [this](const QJsonObject &o) {
            m_c->lib->setSetting(QStringLiteral("frameLimit"), o.toVariantMap());
            m_look.start();
        });
        connect(&m_look, &QTimer::timeout, this, [this] { show_(); });
        connect(&m_watch, &QTimer::timeout, this, [this] { watch(); });
        connect(m_go, &QPushButton::clicked, this, [this] { limit(); });
        connect(m_back, &QPushButton::clicked, this, [this] { back(exe(), true); });
        // what an earlier Keyrondo left behind
        const QVariantList left = c->lib->setting(QStringLiteral("frameLimitsOn")).toList();
        if (!left.isEmpty() && !Win::silent())
            QTimer::singleShot(0, this, [this, left] {
                QStringList put;
                for (const QVariant &x : left) {
                    const FrameCap::Undo u = FrameCap::Undo::fromJson(QJsonObject::fromVariantMap(x.toMap()));
                    QString err;
                    bool did = false;
                    if (u.valid() && FrameCap::undo(u, &err, &did) && did) put << u.exe;
                }
                m_c->lib->setSetting(QStringLiteral("frameLimitsOn"), QVariantList());
                if (!put.isEmpty()) emit said(QStringLiteral("Put back the frame rate limit of %1, which was still on").arg(put.join(QStringLiteral(", "))));
            });
    }
    ~FrameLimit() override {  // Keyrondo closes: nothing stays limited. What's kept says so again at the next start, in case
        if (Win::silent()) return;
        for (const On &o : std::as_const(m_on)) FrameCap::undo(o.undo, nullptr);
    }
    void shown(bool on) override {
        if (on) show_();
    }

private:
    struct On {
        FrameCap::Undo undo;
        bool untilClose = true, seen = false;  // seen: it was started with the limit
        qint64 since = 0;                      // when the limit was set, ms since 1970
    };
    QString exe() const {
        QString e = m_form->values().value("exe").toString().trimmed().remove(QLatin1Char('"'));
        if (e.startsWith(QLatin1String("exe:"))) e = e.mid(4);
        if (!e.isEmpty() && !e.contains(QLatin1Char('.'))) e += QStringLiteral(".exe");
        return e;
    }
    void keep() {
        QVariantList l;
        for (const On &o : std::as_const(m_on)) l << o.undo.toJson().toVariantMap();
        m_c->lib->setSetting(QStringLiteral("frameLimitsOn"), l);
        if (m_on.isEmpty()) m_watch.stop();
        else if (!m_watch.isActive()) m_watch.start();
    }
    void limit() {
        const QString e = exe();
        if (e.isEmpty()) return emit said(QStringLiteral("Choose a program first"));
        if (Win::silent()) return emit said(QStringLiteral("Tests leave the driver as it is"));
        const QJsonObject o = m_form->values();
        const int fps = qBound(1, o.value("fps").toInt(60), FrameCap::FPS_MAX);
        if (m_on.contains(e.toLower())) back(e, false);  // a new number: from what was there before
        FrameCap::Undo u;
        QString err;
        if (!FrameCap::set(e, fps, &u, &err)) {
            show_();
            return emit said(QStringLiteral("Not limited: %1").arg(err));
        }
        m_on.insert(e.toLower(), On{u, o.value("untilClose").toBool(true), false, QDateTime::currentMSecsSinceEpoch()});
        keep();
        show_();
        emit said(Win::running(e) ? QStringLiteral("%1: at most %2 a second once it's started again").arg(e).arg(fps) : QStringLiteral("%1: at most %2 a second from its start").arg(e).arg(fps));
    }
    void back(const QString &e, bool say) {
        if (e.isEmpty()) return;
        QString err;
        FrameCap::Undo u;
        if (m_on.contains(e.toLower())) u = m_on.value(e.toLower()).undo;
        else {  // one that isn't from here: only Keyrondo's own profile for it goes
            u.exe = e;
            u.made = true;
            u.profile = QStringLiteral("Keyrondo frame limit: ") + e;
        }
        if (Win::silent()) {
            m_on.remove(e.toLower());
            return;
        }
        bool did = false;
        const bool ok = FrameCap::undo(u, &err, &did);
        if (ok) m_on.remove(e.toLower());
        keep();
        if (!say) return;
        show_();
        emit said(!ok ? QStringLiteral("Not put back: %1").arg(err)
                  : did ? QStringLiteral("%1: as before, once it's started again").arg(e)
                        : QStringLiteral("Keyrondo didn't set a limit for %1: one in the NVIDIA control panel is changed there").arg(e));
    }
    void watch() {  // a copy that was already running when the limit was set doesn't have it: only one started afterwards counts
        for (const QString &k : m_on.keys()) {
            On &o = m_on[k];
            if (!o.untilClose) continue;
            bool runs = false;
            for (const qint64 t : Win::startedAt(o.undo.exe)) runs |= t >= o.since - 1000;
            if (runs) o.seen = true;
            else if (o.seen) {
                const QString e = o.undo.exe;
                back(e, false);
                if (!m_on.contains(k)) emit said(QStringLiteral("%1 has closed: its frame rate is as before").arg(e));
            }
        }
    }
    void show_() {  // what the driver has for the program now
        if (!isVisible()) return;
        const QString why = Win::silent() ? QString() : FrameCap::unavailable();
        m_go->setEnabled(why.isEmpty());
        m_state->setVisible(!why.isEmpty());
        if (!why.isEmpty()) return m_state->setText(why);
        const QString e = exe();
        QStringList t;
        for (const On &o : std::as_const(m_on))
            t << QStringLiteral("%1 at %2").arg(o.undo.exe).arg(o.undo.fps);
        QString now;
        if (!e.isEmpty() && !Win::silent()) {
            QString profile, err;
            const int fps = FrameCap::current(e, &profile, &err);
            now = fps < 0 ? QStringLiteral("What the driver has for %1 can't be read: %2").arg(e, err)
                  : fps == 0 ? QStringLiteral("The driver doesn't limit %1 now.").arg(e)
                             : QStringLiteral("The driver limits %1 to %2 a second%3.").arg(e).arg(fps).arg(profile.isEmpty() || profile.startsWith(QLatin1String("Keyrondo")) ? QString() : QStringLiteral(" (its profile “%1”)").arg(profile));
        }
        m_back->setEnabled(!e.isEmpty() && (m_on.contains(e.toLower()) || now.contains(QLatin1String(" limits "))));
        QStringList lines;
        if (!now.isEmpty()) lines << now;
        if (!t.isEmpty()) lines << QStringLiteral("Limited by Keyrondo until put back: ") + t.join(QStringLiteral(", "));
        m_state->setText(lines.join(QLatin1Char('\n')));
        m_state->setVisible(!lines.isEmpty());
    }
    Def m_def;
    Form *m_form;
    QPushButton *m_go, *m_back;
    QLabel *m_state;
    QTimer m_look, m_watch;
    QHash<QString, On> m_on;  // by exe, in lower case
};

// ================================================================================================ time
// A small window that stays on top and shows the time; it can be dragged.
class TimeWindow : public QWidget {
public:
    QLabel *text;
    TimeWindow() : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint) {
        setAttribute(Qt::WA_ShowWithoutActivating);
        setWindowTitle(QStringLiteral("Keyrondo stopwatch"));
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(14, 6, 14, 6);
        text = new QLabel;
        text->setFont(Theme::figures(28, true));
        l->addWidget(text);
        setStyleSheet(QStringLiteral("background: %1; color: %2; border: 1px solid %3;").arg(Theme::PANEL.name(), Theme::TEXT.name(), Theme::BORDER.name()));
    }

protected:
    void mousePressEvent(QMouseEvent *e) override { m_from = e->globalPosition().toPoint() - frameGeometry().topLeft(); }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (e->buttons() & Qt::LeftButton) move(e->globalPosition().toPoint() - m_from);
    }

private:
    QPoint m_from;
};

QString clockText(qint64 ms, bool tenths) {
    const qint64 s = ms / 1000;
    const QString t = s >= 3600 ? QStringLiteral("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'))
                                : QStringLiteral("%1:%2").arg(s / 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'));
    return tenths ? t + QStringLiteral(".%1").arg(ms / 100 % 10) : t;
}

class Timer : public Tool {
public:
    explicit Timer(FormContext *c) : Tool(c) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        m_mode = new QComboBox;
        m_mode->setAccessibleName(QStringLiteral("Stopwatch or countdown"));
        m_mode->addItem(QStringLiteral("Stopwatch"));
        m_mode->addItem(QStringLiteral("Countdown"));
        l->addWidget(m_mode, 0, Qt::AlignLeft);
        m_show = new QLabel(QStringLiteral("00:00.0"));
        m_show->setObjectName(QStringLiteral("timeShown"));
        m_show->setFont(Theme::figures(44, true));
        l->addWidget(m_show);
        m_min = new QSpinBox;
        m_min->setRange(0, 999);
        m_min->setSuffix(QStringLiteral(" min"));
        m_min->setValue(5);
        m_sec = new QSpinBox;
        m_sec->setRange(0, 59);
        m_sec->setSuffix(QStringLiteral(" s"));
        m_count = row({Theme::dim(QStringLiteral("From")), m_min, m_sec});
        l->addWidget(m_count);
        m_go = button(QStringLiteral("Start"), true);
        m_lap = button(QStringLiteral("Lap"));
        auto *reset = button(QStringLiteral("Reset"));
        l->addWidget(row({m_go, m_lap, reset}));
        m_laps = new QListWidget;
        m_laps->setAccessibleName(QStringLiteral("Laps"));
        m_laps->setMaximumHeight(140);
        l->addWidget(m_laps);
        m_small = new QCheckBox(QStringLiteral("A small window on top shows it"));
        l->addWidget(m_small);
        m_key = new KeyField(c, true);
        m_key->setValue(c->lib->setting(QStringLiteral("toolTimerKey")).toString());
        auto *none = button(QStringLiteral("No hotkey"));
        l->addWidget(row({Theme::dim(QStringLiteral("Starts and stops from anywhere")), m_key, none}));
        l->addStretch(1);
        connect(m_mode, &QComboBox::activated, this, [this] {
            resetAll();
            m_count->setVisible(m_mode->currentIndex() == 1);
            m_lap->setVisible(m_mode->currentIndex() == 0);
            m_laps->setVisible(m_mode->currentIndex() == 0);
        });
        m_count->hide();
        connect(m_go, &QPushButton::clicked, this, &Timer::toggle);
        connect(m_lap, &QPushButton::clicked, this, [this] {
            if (m_running) m_laps->insertItem(0, QStringLiteral("%1   %2").arg(m_laps->count() + 1).arg(clockText(elapsed(), true)));
        });
        connect(reset, &QPushButton::clicked, this, &Timer::resetAll);
        connect(m_small, &QCheckBox::toggled, this, [this](bool on) {
            if (on && !m_win) {
                m_win = new TimeWindow;
                const QRect a = QApplication::primaryScreen()->availableGeometry();
                m_win->move(a.right() - 220, a.top() + 40);
            }
            if (m_win) m_win->setVisible(on);
            draw();
        });
        connect(m_key, &KeyField::changed, this, [this](const QString &k) { setKey(k); });
        connect(none, &QPushButton::clicked, this, [this] {
            m_key->setValue({});
            setKey({});
        });
        m_tick.setInterval(50);
        connect(&m_tick, &QTimer::timeout, this, &Timer::draw);
        setKey(m_key->value());
    }
    ~Timer() override {
        ToolsPage::hotkey(ToolsPage::HotWatch, {});
        delete m_win;
    }
    bool hot(int id) override {
        if (id != ToolsPage::HotWatch) return false;
        toggle();
        return true;
    }

private:
    qint64 elapsed() const { return m_before + (m_running ? m_clock.elapsed() : 0); }
    void setKey(const QString &k) {
        m_c->lib->setSetting(QStringLiteral("toolTimerKey"), k);
        if (!ToolsPage::hotkey(ToolsPage::HotWatch, k) && !k.isEmpty()) emit said(QStringLiteral("%1 is taken by another program").arg(k));
    }
    void toggle() {
        if (m_running) {
            m_before += m_clock.elapsed();
            m_running = false;
            m_tick.stop();
        } else {
            if (m_mode->currentIndex() == 1 && m_before == 0) m_total = (m_min->value() * 60 + m_sec->value()) * 1000ll;
            if (m_mode->currentIndex() == 1 && m_total <= 0) return;
            m_clock.start();
            m_running = true;
            m_tick.start();
        }
        m_go->setText(m_running ? QStringLiteral("Stop") : QStringLiteral("Go on"));
        draw();
    }
    void resetAll() {
        m_running = false;
        m_tick.stop();
        m_before = 0;
        m_laps->clear();
        m_go->setText(QStringLiteral("Start"));
        draw();
    }
    void draw() {
        QString t;
        if (m_mode->currentIndex() == 0) t = clockText(elapsed(), true);
        else {
            const qint64 left = (m_before == 0 && !m_running ? (m_min->value() * 60 + m_sec->value()) * 1000ll : m_total) - elapsed();
            if (left <= 0 && m_running) {
                m_running = false;
                m_tick.stop();
                m_before = 0;
                m_go->setText(QStringLiteral("Start"));
                beep();
                emit said(QStringLiteral("The countdown is over"));
                emit m_c->engine->showRequested({{"kind", "osd"}, {"text", QStringLiteral("Countdown over")}, {"ms", 2500}});
            }
            t = clockText(qMax<qint64>(0, left) + (m_running ? 999 : 0), false);
        }
        m_show->setText(t);
        if (m_win && m_win->isVisible()) {
            m_win->text->setText(t);
            m_win->adjustSize();
        }
    }
    QComboBox *m_mode;
    QLabel *m_show;
    QSpinBox *m_min, *m_sec;
    QWidget *m_count;
    QPushButton *m_go, *m_lap;
    QListWidget *m_laps;
    QCheckBox *m_small;
    KeyField *m_key;
    TimeWindow *m_win = nullptr;
    QTimer m_tick;
    QElapsedTimer m_clock;
    qint64 m_before = 0, m_total = 0;
    bool m_running = false;
};

class Awake : public Tool {
public:
    explicit Awake(FormContext *c) : Tool(c) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        m_mode = new QComboBox;
        m_mode->setObjectName(QStringLiteral("awakeMode"));
        m_mode->setAccessibleName(QStringLiteral("Keep the PC awake"));
        m_mode->addItem(QStringLiteral("No: Windows' own settings count"), QStringLiteral("off"));
        m_mode->addItem(QStringLiteral("While a macro or flow runs"), QStringLiteral("runs"));
        m_mode->addItem(QStringLiteral("For a while"), QStringLiteral("while"));
        m_mode->addItem(QStringLiteral("Until I turn it off"), QStringLiteral("on"));
        m_mins = new QSpinBox;
        m_mins->setRange(1, 24 * 60);
        m_mins->setValue(60);
        m_mins->setSuffix(QStringLiteral(" min"));
        m_screen = new QCheckBox(QStringLiteral("The screen stays on as well"));
        auto *f = new QFormLayout;
        f->addRow(QStringLiteral("Keep it awake"), m_mode);
        f->addRow(QStringLiteral("For"), m_mins);
        l->addLayout(f);
        l->addWidget(m_screen);
        m_state = new QLabel;
        m_state->setStyleSheet(QStringLiteral("font-weight: 600;"));
        l->addWidget(m_state);
        l->addWidget(note(QStringLiteral("Windows is asked not to sleep (as PowerToys Awake does), and that ends when Keyrondo closes. Nothing is pressed or moved, "
                                         "so programs that watch for activity still see none.")));
        l->addStretch(1);
        const QString saved = c->lib->setting(QStringLiteral("toolAwake"), QStringLiteral("off")).toString();
        m_mode->setCurrentIndex(qMax(0, m_mode->findData(saved == QLatin1String("while") ? QStringLiteral("off") : saved)));
        m_screen->setChecked(c->lib->setting(QStringLiteral("toolAwakeScreen"), false).toBool());
        connect(m_mode, &QComboBox::activated, this, [this] {
            m_c->lib->setSetting(QStringLiteral("toolAwake"), m_mode->currentData());
            m_until = m_mode->currentData().toString() == QLatin1String("while") ? QDateTime::currentDateTime().addSecs(m_mins->value() * 60) : QDateTime();
            apply();
        });
        connect(m_mins, &QSpinBox::valueChanged, this, [this] {
            if (m_mode->currentData().toString() == QLatin1String("while")) m_until = QDateTime::currentDateTime().addSecs(m_mins->value() * 60);
            apply();
        });
        connect(m_screen, &QCheckBox::toggled, this, [this](bool on) {
            m_c->lib->setSetting(QStringLiteral("toolAwakeScreen"), on);
            apply();
        });
        m_timer.setInterval(5000);
        connect(&m_timer, &QTimer::timeout, this, &Awake::apply);
        m_timer.start();
        apply();
    }
    ~Awake() override { set(false, false); }

private:
    void apply() {
        const QString mode = m_mode->currentData().toString();
        m_mins->setEnabled(mode == QLatin1String("while"));
        if (mode == QLatin1String("while") && m_until.isValid() && QDateTime::currentDateTime() >= m_until) {
            m_mode->setCurrentIndex(0);
            m_c->lib->setSetting(QStringLiteral("toolAwake"), QStringLiteral("off"));
            emit said(QStringLiteral("Keep awake ended"));
        }
        const QString now = m_mode->currentData().toString();
        const bool want = now == QLatin1String("on") || (now == QLatin1String("while") && m_until.isValid()) || (now == QLatin1String("runs") && m_c->engine->anythingRuns());
        set(want, m_screen->isChecked());
        m_state->setText(!want ? (now == QLatin1String("runs") ? QStringLiteral("Asleep as usual until a macro or flow runs") : QStringLiteral("Windows' own settings count"))
                         : now == QLatin1String("while") ? QStringLiteral("Awake until %1").arg(m_until.toString(QStringLiteral("HH:mm")))
                                                         : QStringLiteral("Awake now"));
    }
    void set(bool on, bool screen) {
        const int want = on ? (screen ? 2 : 1) : 0;
        if (want == m_set) return;
        m_set = want;
        if (Win::silent()) return;   // tests leave the PC as it is
        SetThreadExecutionState(ES_CONTINUOUS | (on ? ES_SYSTEM_REQUIRED : 0) | (on && screen ? ES_DISPLAY_REQUIRED : 0));
    }
    QComboBox *m_mode;
    QSpinBox *m_mins;
    QCheckBox *m_screen;
    QLabel *m_state;
    QTimer m_timer;
    QDateTime m_until;
    int m_set = 0;
};

class FreeKeys : public Tool {
public:
    explicit FreeKeys(FormContext *c) : Tool(c) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        m_key = new KeyField(c, true);
        l->addWidget(row({Theme::dim(QStringLiteral("The combination")), m_key}));
        m_out = new QLabel;
        m_out->setObjectName(QStringLiteral("freeOut"));
        m_out->setWordWrap(true);
        m_out->setTextFormat(Qt::RichText);
        m_out->setMaximumWidth(640);
        l->addWidget(m_out);
        l->addWidget(note(QStringLiteral("Windows only knows of combinations programs register with it. Games and programs that read the keyboard themselves "
                                         "(as Keyrondo does) may use a combination without Windows knowing.")));
        l->addStretch(1);
        connect(m_key, &KeyField::changed, this, [this](const QString &k) { m_out->setText(Theme::rich(check(k))); });
    }
    // What has the combination: Keyrondo's own, Windows' own shortcuts, another program.
    QString check(const QString &combo) const {
        const Keys::Combo k = Keys::Combo::parse(combo);
        if (!k.valid()) return {};
        QStringList out;
        const QString shown = k.toString();
        // Keyrondo's macros and its own keys
        for (const Macro &m : std::as_const(m_c->lib->macros))
            for (const Trigger &t : m.triggers)
                if (t.on && t.kind == QLatin1String("hotkey") && Keys::Combo::parse(t.p.value("keys").toString()) == k) out << QStringLiteral("Keyrondo's macro “%1” starts with it.").arg(m.name.toHtmlEscaped());
        const QString panic = m_c->lib->setting(QStringLiteral("hkPanic"), QStringLiteral("Ctrl+Alt+Esc")).toString();
        if (Keys::Combo::parse(panic) == k) out << QStringLiteral("It's Keyrondo's emergency stop.");
        if (Assistant *a = m_c->engine->assistant(); a && Keys::Combo::parse(a->settings().key) == k) out << QStringLiteral("It turns Assistance on and off.");
        // Windows' own
        static const QHash<QString, QString> win = {
            {"Alt+Tab", "switching windows"}, {"Alt+F4", "closing the window"}, {"Win+D", "showing the desktop"}, {"Win+E", "File Explorer"}, {"Win+L", "locking the PC"},
            {"Win+R", "Run"}, {"Win+Tab", "Task View"}, {"Win+V", "the clipboard's history"}, {"Win+Shift+S", "taking a picture of the screen"}, {"Win+I", "Settings"},
            {"Win+A", "quick settings"}, {"Win+N", "notifications"}, {"Win+G", "the Game Bar"}, {"Win+Alt+R", "recording with the Game Bar"}, {"Win+Period", "emoji"},
            {"Ctrl+Shift+Esc", "Task Manager"}, {"Ctrl+Esc", "Start"}, {"Win+X", "the Start button's menu"}, {"Win+Up", "maximising"}, {"Win+Down", "minimising"},
            {"Win+Left", "snapping left"}, {"Win+Right", "snapping right"}, {"Win+M", "minimising everything"}, {"Win+P", "projecting"}, {"Win+K", "casting"},
            {"Win+H", "dictation"}, {"Win+Ctrl+D", "a new desktop"}, {"Win+Ctrl+Left", "the desktop before"}, {"Win+Ctrl+Right", "the next desktop"},
            {"Win+PrintScreen", "a picture of the screen, saved"}, {"Win+Space", "the keyboard layout"}, {"Alt+Shift", "the keyboard layout, on some PCs"}, {"Win+B", "the tray"},
            {"Win+T", "the taskbar"}, {"Win+U", "accessibility"}, {"Win+Equals", "the magnifier"}, {"Win+Ctrl+Enter", "Narrator"}, {"Win+C", "Copilot, on some PCs"}};
        for (auto it = win.begin(); it != win.end(); ++it)
            if (Keys::Combo::parse(it.key()) == k) out << QStringLiteral("Windows uses it for %1.").arg(it.value());
        // another program: Windows refuses a second one
        UINT mods = MOD_NOREPEAT;
        if (k.mods & Keys::Ctrl) mods |= MOD_CONTROL;
        if (k.mods & Keys::Shift) mods |= MOD_SHIFT;
        if (k.mods & Keys::Alt) mods |= MOD_ALT;
        if (k.mods & Keys::Win) mods |= MOD_WIN;
        if (Keys::kind(k.code) == Keys::Keyboard) {
            const int id = 0xA5CF;
            if (RegisterHotKey(nullptr, id, mods, Keys::vk(k.code))) {
                UnregisterHotKey(nullptr, id);
                if (out.isEmpty()) out << QStringLiteral("<b>Free</b> as far as Windows knows: no program has registered it.");
                else out << QStringLiteral("No other program has registered it with Windows.");
            } else
                out << (out.isEmpty() ? QStringLiteral("<b>Taken</b>: Windows or another program has registered it, and gets it first.")
                                      : QStringLiteral("It's registered with Windows: by Keyrondo itself, or by another program as well."));
        }
        return QStringLiteral("<b>%1</b><br>").arg(shown.toHtmlEscaped()) + out.join(QStringLiteral("<br>"));
    }

private:
    KeyField *m_key;
    QLabel *m_out;
};

// ================================================================================================ showing
// What's pressed, in a window that clicks go through, at the bottom of the screen.
class CapsWindow : public QWidget {
public:
    int size = 1;                // 0 small, 1 normal, 2 large
    int stay = 2000;             // ms
    QString corner = QStringLiteral("bottom");
    CapsWindow() : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setWindowTitle(QStringLiteral("Keyrondo keys on screen"));
        QObject::connect(&m_fade, &QTimer::timeout, this, [this] {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            while (!m_caps.empty() && now - m_caps.front().at > stay + 400) m_caps.pop_front();
            update();
            plan(now);
        });
    }
    void add(const QString &t) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (!m_caps.empty() && m_caps.back().text == t && now - m_caps.back().at < 800) {
            ++m_caps.back().n;
            m_caps.back().at = now;
        } else m_caps.push_back({t, now, 1});
        while (m_caps.size() > 6) m_caps.pop_front();
        place();
        if (!isVisible()) show();
        plan(now);
        update();
    }
    QStringList shown() const {
        QStringList l;
        for (const Cap &c : m_caps) l << (c.n > 1 ? QStringLiteral("%1 ×%2").arg(c.text).arg(c.n) : c.text);
        return l;
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QFont f(Theme::family());
        f.setPixelSize(px());
        f.setWeight(QFont::DemiBold);
        p.setFont(f);
        const QFontMetrics fm(f);
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        int x = width();
        for (auto it = m_caps.rbegin(); it != m_caps.rend(); ++it) {   // the newest on the right
            const QString t = it->n > 1 ? QStringLiteral("%1 ×%2").arg(it->text).arg(it->n) : it->text;
            const int w = fm.horizontalAdvance(t) + px();
            x -= w + 8;
            if (x < 0) break;
            const qint64 age = now - it->at;
            const double a = age < stay ? 1 : qMax(0.0, 1 - (age - stay) / 400.0);
            QColor bg(0x18, 0x18, 0x1b, int(220 * a)), fg = Theme::TEXT;
            fg.setAlphaF(a);
            p.setPen(Qt::NoPen);
            p.setBrush(bg);
            const QRectF r(x, (height() - px() * 2) / 2.0, w, px() * 2);
            p.drawRoundedRect(r, 8, 8);
            p.setPen(fg);
            p.drawText(r, Qt::AlignCenter, t);
        }
    }

private:
    struct Cap {
        QString text;
        qint64 at;
        int n;
    };
    int px() const { return size == 0 ? 16 : size == 2 ? 32 : 22; }
    // While one fades: once for each picture of the screen, so that it fades evenly. Until then nothing changes, and
    // nothing is drawn: the timer waits for the first to begin.
    void plan(qint64 now) {
        if (m_caps.empty()) return m_fade.stop();
        qint64 next = stay;
        bool fading = false;
        for (const Cap &c : m_caps) {
            const qint64 age = now - c.at;
            if (age >= stay) fading = true;
            else next = qMin(next, stay - age);
        }
        if (fading) {
            Motion::everyFrame(m_fade, this);
        } else {
            m_fade.setTimerType(Qt::PreciseTimer);
            m_fade.setInterval(int(qMax<qint64>(1, next)));
        }
        m_fade.start();
    }
    void place() {
        QScreen *s = QGuiApplication::screenAt(QCursor::pos());
        if (!s) s = QGuiApplication::primaryScreen();
        const QRect a = s->availableGeometry();
        const QSize sz(qMin(a.width() - 40, 900), px() * 3);
        const int y = corner == QLatin1String("top") ? a.top() + 30 : a.bottom() - sz.height() - 30;
        const int x = corner == QLatin1String("left") ? a.left() + 30 : corner == QLatin1String("right") ? a.right() - sz.width() - 30 : a.center().x() - sz.width() / 2;
        setGeometry(QRect(QPoint(x, corner == QLatin1String("left") || corner == QLatin1String("right") ? a.bottom() - sz.height() - 30 : y), sz));
    }
    std::deque<Cap> m_caps;
    QTimer m_fade;
};

class KeysShown : public Tool {
public:
    explicit KeysShown(FormContext *c) : Tool(c) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        m_go = button(QStringLiteral("Show them"), true);
        m_go->setObjectName(QStringLiteral("showStart"));
        l->addWidget(m_go, 0, Qt::AlignLeft);
        m_typed = new QCheckBox(QStringLiteral("Letters, numbers and symbols typed on their own"));
        m_typed->setToolTip(QStringLiteral("Off: only combinations, keys such as Enter or the arrows, and the mouse. What's typed may be a password."));
        m_mouse = new QCheckBox(QStringLiteral("Mouse buttons"));
        m_mouse->setChecked(true);
        m_wheel = new QCheckBox(QStringLiteral("The wheel"));
        m_ours = new QCheckBox(QStringLiteral("What Keyrondo's macros press"));
        for (QCheckBox *x : {m_typed, m_mouse, m_wheel, m_ours}) l->addWidget(x);
        m_where = new QComboBox;
        m_where->addItem(QStringLiteral("At the bottom, in the middle"), QStringLiteral("bottom"));
        m_where->addItem(QStringLiteral("At the bottom, on the left"), QStringLiteral("left"));
        m_where->addItem(QStringLiteral("At the bottom, on the right"), QStringLiteral("right"));
        m_where->addItem(QStringLiteral("At the top"), QStringLiteral("top"));
        m_size = new QComboBox;
        m_size->addItems({QStringLiteral("Small"), QStringLiteral("Normal"), QStringLiteral("Large")});
        m_size->setCurrentIndex(1);
        m_stay = new QSpinBox;
        m_stay->setRange(1, 10);
        m_stay->setValue(2);
        m_stay->setSuffix(QStringLiteral(" s"));
        auto *f = new QFormLayout;
        f->addRow(QStringLiteral("Where"), m_where);
        f->addRow(QStringLiteral("Size"), m_size);
        f->addRow(QStringLiteral("Each stays for"), m_stay);
        l->addLayout(f);
        l->addWidget(note(QStringLiteral("Clicks go through what's shown. Nothing is kept or written down. Not shown while a blocked game runs.")));
        l->addStretch(1);
        connect(m_go, &QPushButton::clicked, this, [this] { m_on ? stop() : start(); });
    }
    ~KeysShown() override {
        stop();
        delete m_win;
    }
    void stopAll() override { stop(); }
    // What one event shows; empty: nothing.
    QString textFor(Keys::Code c, quint8 mods) const {
        if (Keys::isWheel(c)) return m_wheel->isChecked() ? spoken(c) : QString();
        if (Keys::kind(c) == Keys::Mouse) return m_mouse->isChecked() ? (mods ? modWords(mods) + QStringLiteral(" + ") : QString()) + spoken(c) : QString();
        if (Keys::kind(c) != Keys::Keyboard) return {};
        const bool alone = !(mods & (Keys::Ctrl | Keys::Alt | Keys::Win));
        if (alone && types(c) && !m_typed->isChecked()) return {};
        const QString m = modWords(mods);
        return m.isEmpty() ? spoken(c) : m + QStringLiteral(" + ") + spoken(c);
    }
    CapsWindow *window_() const { return m_win; }
    void put(Keys::Code c, bool down, bool repeat, int how) {
        if (how == 2 && !m_ours->isChecked()) return;
        const quint8 own = Keys::modOf(c);
        if (own) {   // a modifier on its own shows when it's let go with nothing between
            if (down && !repeat) {
                m_mods.put(c, true);
                m_lone = c;
            } else if (!down) {
                m_mods.put(c, false);
                if (m_lone == c && m_win) m_win->add(spoken(c));
                m_lone = 0;
            }
            return;
        }
        m_lone = 0;
        if (!down || repeat) return;
        const QString t = textFor(c, m_mods.held);
        if (!t.isEmpty() && m_win) m_win->add(t);
    }

private:
    void start() {
        Engine *e = m_c->engine;
        if (m_on) return;
        if (e->blocked()) {
            emit said(QStringLiteral("%1 is running: nothing is shown meanwhile.").arg(e->blockedBy()));
            return;
        }
        if (!m_win) m_win = new CapsWindow;
        m_win->size = m_size->currentIndex();
        m_win->stay = m_stay->value() * 1000;
        m_win->corner = m_where->currentData().toString();
        m_on = true;
        e->setSee(this, true);
        m_conn = connect(e, &Engine::watched, this, [this](const HookEvent &ev) {
            if (ev.type == HookEvent::Seen && ev.code) put(ev.code, ev.down, ev.repeat, ev.index);
        });
        m_block = connect(e, &Engine::gameBlocked, this, [this] { stop(); });
        m_go->setText(QStringLiteral("Stop showing"));
        accent(m_go, false);
    }
    void stop() {
        if (!m_on) return;
        m_on = false;
        disconnect(m_conn);
        disconnect(m_block);
        m_c->engine->setSee(this, false);
        if (m_win) m_win->hide();
        m_mods = {};
        m_go->setText(QStringLiteral("Show them"));
        accent(m_go, true);
    }
    QPushButton *m_go;
    QCheckBox *m_typed, *m_mouse, *m_wheel, *m_ours;
    QComboBox *m_where, *m_size;
    QSpinBox *m_stay;
    CapsWindow *m_win = nullptr;
    bool m_on = false;
    QMetaObject::Connection m_conn, m_block;
    Mods m_mods;
    Keys::Code m_lone = 0;
};

// The keyboard and mouse, or the controller, live, in a window of its own.
class OverlayWindow : public QWidget {
public:
    KeyboardView *kb = nullptr;
    PadView *pad = nullptr;
    explicit OverlayWindow(bool controller) : QWidget(nullptr, Qt::Window) {
        setWindowTitle(controller ? QStringLiteral("Keyrondo input overlay: controller") : QStringLiteral("Keyrondo input overlay: keyboard and mouse"));
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(8, 8, 8, 8);
        if (controller) {
            pad = new PadView;
            l->addWidget(pad);
            resize(640, 400);
        } else {
            kb = new KeyboardView;
            kb->setChecking(true);
            l->addWidget(kb);
            resize(1000, 320);
        }
    }
    void setBack(const QColor &c) {
        setAutoFillBackground(true);
        QPalette p = palette();
        p.setColor(QPalette::Window, c);
        setPalette(p);
    }
};

class InputOverlay : public Tool {
public:
    explicit InputOverlay(FormContext *c) : Tool(c) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        m_what = new QComboBox;
        m_what->addItem(QStringLiteral("Keyboard and mouse"));
        m_what->addItem(QStringLiteral("Controller"));
        m_back = new QComboBox;
        m_back->addItem(QStringLiteral("Dark"), Theme::BG);
        m_back->addItem(QStringLiteral("Green, to key out"), QColor(0, 177, 64));
        m_back->addItem(QStringLiteral("Magenta, to key out"), QColor(255, 0, 255));
        auto *f = new QFormLayout;
        f->addRow(QStringLiteral("Show"), m_what);
        f->addRow(QStringLiteral("Behind it"), m_back);
        l->addLayout(f);
        m_go = button(QStringLiteral("Open the window"), true);
        m_go->setObjectName(QStringLiteral("overlayOpen"));
        l->addWidget(m_go, 0, Qt::AlignLeft);
        l->addWidget(note(QStringLiteral("In OBS: a Window Capture of “Keyrondo input overlay”, with a Chroma Key filter for the green or magenta. The window can be "
                                         "made any size; it shows what the hand presses, before Assistance or macros change anything. Not while a blocked game runs.")));
        l->addStretch(1);
        connect(m_go, &QPushButton::clicked, this, [this] { m_win ? close() : open(); });
        connect(&m_poll, &QTimer::timeout, this, [this] {
            if (!m_win || !m_win->pad) return;
            for (const PadInfo &p : m_c->engine->pads().pads())
                if (p.type != Pads::Type::Unknown) {
                    m_win->pad->put(p.type, p.state, p.pressed, 0);
                    return;
                }
            m_win->pad->put(Pads::Type::XboxSeries, {}, 0, 0);
        });
    }
    ~InputOverlay() override { close(); }
    void stopAll() override { close(); }

private:
    void open() {
        Engine *e = m_c->engine;
        if (e->blocked()) {
            emit said(QStringLiteral("%1 is running: not meanwhile.").arg(e->blockedBy()));
            return;
        }
        m_win = new OverlayWindow(m_what->currentIndex() == 1);
        m_win->setBack(m_back->currentData().value<QColor>());
        m_win->setAttribute(Qt::WA_DeleteOnClose);
        QObject::connect(m_win.data(), &QObject::destroyed, this, [this] {
            m_win = nullptr;
            off();
        });
        if (m_win->kb) {
            e->setSee(this, true);
            m_conn = connect(e, &Engine::watched, this, [this](const HookEvent &ev) {
                if (m_win && m_win->kb && ev.type == HookEvent::Seen && ev.code && ev.index != 2 && !Keys::isWheel(ev.code)) m_win->kb->setPressed(ev.code, ev.down);
            });
        } else {
            e->pads().acquire(false);
            m_padOn = true;
            Motion::everyFrame(m_poll, m_win);
            m_poll.start();
        }
        m_block = connect(e, &Engine::gameBlocked, this, [this] { close(); });
        m_win->show();
        m_go->setText(QStringLiteral("Close the window"));
        accent(m_go, false);
    }
    void off() {
        disconnect(m_conn);
        disconnect(m_block);
        m_c->engine->setSee(this, false);
        if (m_padOn) m_c->engine->pads().release(false);
        m_padOn = false;
        m_poll.stop();
        m_go->setText(QStringLiteral("Open the window"));
        accent(m_go, true);
    }
    void close() {
        if (m_win) m_win->close();   // deleted, and off() follows
    }
    QComboBox *m_what, *m_back;
    QPushButton *m_go;
    QPointer<OverlayWindow> m_win;
    QMetaObject::Connection m_conn, m_block;
    QTimer m_poll;
    bool m_padOn = false;
};
}  // namespace

Tool *makeKeyTester(FormContext *c) { return new KeyTester(c); }
Tool *makeRollover(FormContext *c) { return new Rollover(c); }
Tool *makeClickSpeed(FormContext *c) { return new ClickSpeed(c); }
Tool *makeReaction(FormContext *c) { return new Reaction(c); }
Tool *makeOnTop(FormContext *c) { return new OnTop(c); }
Tool *makeSize(FormContext *c) { return new Size(c); }
Tool *makeBorderless(FormContext *c) { return new Borderless(c); }
Tool *makeFrameLimit(FormContext *c) { return new FrameLimit(c); }
Tool *makeTimer(FormContext *c) { return new Timer(c); }
Tool *makeAwake(FormContext *c) { return new Awake(c); }
Tool *makeFreeKeys(FormContext *c) { return new FreeKeys(c); }
Tool *makeKeysShown(FormContext *c) { return new KeysShown(c); }
Tool *makeInputOverlay(FormContext *c) { return new InputOverlay(c); }

// Tests reach these through the page.
bool toolKeyTesterRun(Tool *t, bool on) {
    auto *k = dynamic_cast<KeyTester *>(t);
    if (!k) return false;
    on ? k->start() : k->stop();
    return k->running();
}
QString toolRolloverVerdict(const QStringList &want, const QSet<QString> &best, const QSet<QString> &extra) { return Rollover::verdict(want, best, extra); }
QString toolKeysShownText(Tool *t, Keys::Code c, quint8 mods) {
    auto *k = dynamic_cast<KeysShown *>(t);
    return k ? k->textFor(c, mods) : QString();
}
QString toolFreeKeys(Tool *t, const QString &combo) {
    auto *k = dynamic_cast<FreeKeys *>(t);
    return k ? k->check(combo) : QString();
}
QRect toolSizeTarget(quintptr h, QSize want, bool inside, const QString &where, QPoint at) { return Size::target(h, want, inside, where, at); }
