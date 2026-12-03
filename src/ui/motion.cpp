#include "ui/motion.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QHash>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QTabBar>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <memory>

#include "ui/access.h"
#include "ui/theme.h"

namespace Motion {
namespace {
int forced = -1;
QList<Stage *> stages;
QList<Change *> open;
QList<Value *> moving;

double bezier(double x1, double y1, double x2, double y2, double x) {
    auto at = [](double a, double b, double t) {
        const double u = 1 - t;
        return 3 * u * u * t * a + 3 * u * t * t * b + t * t * t;
    };
    double lo = 0, hi = 1;
    for (int i = 0; i < 24; ++i) {
        const double mid = (lo + hi) / 2;
        (at(x1, x2, mid) < x ? lo : hi) = mid;
    }
    return at(y1, y2, (lo + hi) / 2);
}

qint64 clockNow() {
    static QElapsedTimer t = [] {
        QElapsedTimer x;
        x.start();
        return x;
    }();
    return t.elapsed();
}

QColor faded(QColor c, double k) {
    c.setAlphaF(float(c.alphaF() * k));
    return c;
}
}  // namespace

// ---------------------------------------------------------------- the frames
class Driver : public QObject {
public:
    static Driver &get() {
        static QPointer<Driver> d;
        if (!d) d = new Driver(qApp);
        return *d;
    }
    void add(Moving *m) {
        if (!m_list.contains(m)) m_list << m;
        if (m_timer.isActive()) return;
        double hz = 60;
        if (auto *w = QApplication::activeWindow()) hz = w->screen()->refreshRate();
        m_timer.start(int(std::lround(1000 / qBound(50.0, hz, 120.0))));
        m_clock.start();
    }
    void drop(Moving *m) {
        m_list.removeAll(m);
        if (m_list.isEmpty()) m_timer.stop();  // idle is idle
    }

private:
    explicit Driver(QObject *p) : QObject(p) {
        m_timer.setTimerType(Qt::PreciseTimer);
        connect(&m_timer, &QTimer::timeout, this, [this] {
            const double passed = qMin(34.0, m_clock.nsecsElapsed() / 1e6);
            m_clock.start();
            const auto now = m_list;
            for (auto *m : now) {
                if (!m_list.contains(m) || !m->m_on) continue;
                m->m_spent += passed;
                if (m->m_spent >= m->m_whole) {
                    m->m_on = false;
                    drop(m);
                    m->done();
                } else {
                    m->step(m->m_spent / m->m_whole);
                }
            }
        });
    }
    QTimer m_timer;
    QElapsedTimer m_clock;
    QList<Moving *> m_list;
};

Moving::~Moving() {
    if (m_on && qApp) Driver::get().drop(this);
}

void Moving::begin(int ms) {
    m_spent = 0;
    m_whole = qMax(1, ms);
    m_on = true;
    Driver::get().add(this);
}

void Moving::halt() {
    if (!m_on) return;
    m_on = false;
    if (qApp) Driver::get().drop(this);
}

double eased(Ease e, double t) {
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    switch (e) {
    case Ease::Enter: return bezier(0, 0, 0, 1, t);
    case Ease::Move: return bezier(.55, .55, 0, 1, t);
    case Ease::Exit: return bezier(1, 0, 1, 1, t);
    case Ease::Fade: break;
    }
    return t;
}

bool on() {
    if (forced >= 0) return forced;
    static const bool tests = qEnvironmentVariableIsSet("EG_SILENT");
    return !tests && !Access::lessMotion();
}

int ms(int usual) { return on() ? qMax(1, usual) : 1; }

void everyFrame(QTimer &t, const QWidget *w) {
    double hz = 60;
    if (const QScreen *s = w && w->screen() ? w->screen() : QGuiApplication::primaryScreen()) hz = s->refreshRate();
    t.setTimerType(Qt::PreciseTimer);
    t.setInterval(int(1000 / qBound(50.0, hz, 240.0)));  // a little under a picture rather than over: none is missed
}

void force(int state) {
    forced = state;
    if (!on()) Stage::finishAll();
}

int running() {
    int n = int(stages.size());
    for (auto *v : std::as_const(moving)) n += v->running();
    return n;
}

// ---------------------------------------------------------------- a number
Value::Value(QWidget *of, std::function<void()> changed, double start) : QObject(of), m_of(of), m_changed(std::move(changed)), m_start(start), m_end(start), m_now(start) {
    moving << this;
    connect(this, &QObject::destroyed, [this] { moving.removeAll(this); });
}

void Value::step(double t) {
    m_now = m_start + (m_end - m_start) * eased(m_ease, t);
    if (m_changed) m_changed();
}

void Value::done() {
    m_now = m_end;
    if (m_changed) m_changed();
    if (finished) finished();
}

void Value::to(double end, int duration, Ease e) {
    if (end == m_end && (running() || m_now == end)) return;
    if (!on() || (m_of && !m_of->isVisible())) {
        set(end);
        if (finished) finished();
        return;
    }
    m_start = m_now;
    m_end = end;
    m_ease = e;
    begin(ms(duration));
}

void Value::set(double v) {
    halt();
    if (m_now == v && m_end == v) return;
    m_now = m_end = v;
    if (m_changed) m_changed();
}

// ---------------------------------------------------------------- before and after
static QWidget *homeFor(QWidget *over) {
    if (over->isWindow()) return over;
    QWidget *p = over->parentWidget();
    while (p && !p->isWindow() && (qobject_cast<QSplitter *>(p) || qobject_cast<QStackedWidget *>(p))) p = p->parentWidget();  // a splitter would make it one of its parts
    return p;
}

Stage::Stage(QWidget *over, const QPixmap &from) : QWidget(homeFor(over)), m_over(over), m_from(from), m_born(clockNow()) {
    setObjectName(QStringLiteral("stage"));
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_NoSystemBackground);
    setFocusPolicy(Qt::NoFocus);
    setAccessibleName(QString());
    setGeometry(over->isWindow() ? over->rect() : QRect(over->mapTo(parentWidget(), QPoint()), over->size()));
    stages << this;
    connect(this, &QObject::destroyed, [this] { stages.removeAll(this); });
    connect(over, &QObject::destroyed, this, &Stage::finish);
    over->installEventFilter(this);
    qApp->installEventFilter(this);
    raise();
    show();
}

Stage *Stage::on(QWidget *over) {
    for (auto *s : std::as_const(stages))
        if (s->m_over == over) return s;
    return nullptr;
}

void Stage::finishAll() {
    const auto all = stages;
    for (auto *s : all) s->finish();
}

void Stage::play(const Draw &draw, int duration) {
    m_draw = draw;
    // what is underneath settles first: layouts, what scrolls into view, colours
    QTimer::singleShot(0, this, [this, duration] {
        if (!m_over || !m_over->isVisible()) return finish();
        const bool self = m_over == parentWidget();
        if (self) hide();
        m_to = m_over->grab();
        if (self) {
            show();
            raise();
        }
        begin(ms(duration));
        update();
    });
}

void Stage::finish() {
    if (!stages.contains(this)) return;
    stages.removeAll(this);
    qApp->removeEventFilter(this);
    halt();
    hide();
    deleteLater();
}

bool Stage::eventFilter(QObject *o, QEvent *e) {
    switch (e->type()) {
    case QEvent::KeyPress:
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::Wheel:
    case QEvent::TouchBegin:
    case QEvent::TabletPress:
    case QEvent::InputMethod:
        if (clockNow() - m_born > 40) finish();  // not the one that started it
        break;
    case QEvent::Resize:
    case QEvent::Move:
    case QEvent::Hide:
        if (o == m_over) finish();
        break;
    default: break;
    }
    return false;
}

void Stage::paintEvent(QPaintEvent *) {
    QPainter p(this);
    if (m_to.isNull() || !m_draw) {
        p.drawPixmap(0, 0, m_from);
        return;
    }
    m_draw(p, m_from, m_to, m_t);
}

Change::Change(QWidget *over, bool wanted) : m_over(over) {
    if (!wanted || !on() || !over || !over->isVisible() || over->window()->isMinimized() || over->width() < 40 || over->height() < 16) return;
    for (auto *c : std::as_const(open))  // it is part of something that is about to change as a whole
        if (c->wanted() && c->m_over && (c->m_over == over || c->m_over->isAncestorOf(over))) return;
    if (Stage *s = Stage::on(over)) {  // from where that one has got to
        m_from = s->grab();
        s->finish();
    } else {
        m_from = over->grab();
    }
    open << this;
}

Change::~Change() { open.removeAll(this); }

void Change::play(const Stage::Draw &draw, int duration) {
    open.removeAll(this);
    if (m_from.isNull() || !m_over || !m_over->isVisible()) return;
    const auto all = stages;  // smaller ones within it would show up in its picture
    for (auto *s : all)
        if (s->over() && m_over->isAncestorOf(s->over())) s->finish();
    (new Stage(m_over, m_from))->play(draw, duration);
}

void Change::play(Way w, int duration) {
    if (w == Way::Fade) {  // the same things in another light
        play(
            [](QPainter &p, const QPixmap &from, const QPixmap &to, double t) {
                p.drawPixmap(0, 0, from);
                p.setOpacity(t);
                p.drawPixmap(0, 0, to);
            },
            duration);
        return;
    }
    // other things: the old ones are gone before the new ones can be seen, so they are never seen through each other
    const QColor ground = Theme::BG;
    play(
        [w, ground](QPainter &p, const QPixmap &from, const QPixmap &to, double t) {
            const double out = qBound(0.0, 1 - t / .28, 1.0), in = qBound(0.0, (t - .16) / .5, 1.0), e = eased(Ease::Enter, qBound(0.0, (t - .1) / .9, 1.0));
            const QSizeF s = to.deviceIndependentSize();
            p.fillRect(QRectF(QPointF(0, 0), s), ground);
            if (out > 0) {
                p.setOpacity(out);
                p.drawPixmap(0, 0, from);
            }
            if (in <= 0) return;
            p.setOpacity(in);
            switch (w) {
            case Way::Fade: break;
            case Way::Up: p.translate(0, std::round(18 * (1 - e))); break;
            case Way::Left: p.translate(std::round(24 * (1 - e)), 0); break;
            case Way::Right: p.translate(std::round(-24 * (1 - e)), 0); break;
            }
            p.drawPixmap(0, 0, to);
        },
        duration);
}

void Change::panel(Qt::Edge edge, const std::function<QRect()> &where, bool in) {
    const bool across = edge == Qt::LeftEdge || edge == Qt::RightEdge;
    const int way = edge == Qt::LeftEdge || edge == Qt::TopEdge ? -1 : 1;
    auto known = std::make_shared<QRect>(in ? QRect() : where());
    play(
        [=](QPainter &p, const QPixmap &from, const QPixmap &to, double t) {
            if (!known->isValid()) *known = where();
            const QRect r = *known;
            const int size = across ? r.width() : r.height();
            const double e = eased(in ? Ease::Enter : Ease::Move, t);
            const double gone = in ? 1 - e : e;  // how much of it is out of sight
            const int d = int(std::round(way * size * gone));
            const QPointF off(across ? d : 0, across ? 0 : d);
            // what is beside it stays as it was while the panel comes over it, or as it will be while the panel goes
            const QPixmap &still = in ? from : to, &moves = in ? to : from;
            const double k = moves.devicePixelRatio();
            p.drawPixmap(0, 0, still);
            p.setClipRect(r);
            p.drawPixmap(QRectF(r).translated(off), moves, QRectF(r.x() * k, r.y() * k, r.width() * k, r.height() * k));
        },
        in ? NORMAL : FAST);
}

void switchTo(QStackedWidget *stack, int index, Way w) {
    if (index == stack->currentIndex()) return;
    Change c(stack);
    stack->setCurrentIndex(index);
    c.play(w);
}

void tabs(QTabWidget *t) {
    QObject::connect(t->tabBar(), &QTabBar::tabBarClicked, t, [t](int i) {
        if (i < 0 || i == t->currentIndex() || !on()) return;
        auto *stack = t->findChild<QStackedWidget *>(QString(), Qt::FindDirectChildrenOnly);
        if (!stack) return;
        auto c = std::make_shared<Change>(stack);
        QTimer::singleShot(0, t, [c] { c->play(Way::Up); });  // after the click has chosen it
    });
}

static Stage::Draw cascading(QWidget *over, const QList<QWidget *> &parts, int all, int each) {
    QList<QPointer<QWidget>> list;
    for (auto *w : parts) list << w;
    auto rects = std::make_shared<QList<QRect>>();
    const QPointer<QWidget> whole(over);
    const QColor ground = Theme::BG;
    return [=](QPainter &p, const QPixmap &, const QPixmap &to, double t) {
        if (rects->isEmpty() && whole)
            for (auto &w : list)
                if (w && w->isVisible()) *rects << QRect(w->mapTo(whole.data(), QPoint()), w->size());
        p.fillRect(QRectF(QPointF(0, 0), to.deviceIndependentSize()), ground);
        const double now = t * all;
        const double k = to.devicePixelRatio();
        for (int i = 0; i < rects->size(); ++i) {
            const double mine = qBound(0.0, (now - qMin(i, 9) * each) / SLOW, 1.0);
            if (mine <= 0) continue;
            const QRect r = (*rects)[i];
            p.setOpacity(qMin(1.0, mine * 1.8));
            p.drawPixmap(QPointF(r.x(), r.y() + std::round(18 * (1 - eased(Ease::Enter, mine)))), to, QRectF(r.x() * k, r.y() * k, r.width() * k, r.height() * k));
        }
    };
}

void cascade(QWidget *page, const QList<QWidget *> &parts) {
    if (!on() || !page->isVisible() || page->window()->isMinimized()) return;
    QPixmap blank(page->size() * page->devicePixelRatioF());
    blank.setDevicePixelRatio(page->devicePixelRatioF());
    blank.fill(Theme::BG);
    if (Stage *s = Stage::on(page)) s->finish();
    const int each = 34, all = SLOW + each * int(qMin<qsizetype>(parts.size(), 9));
    (new Stage(page, blank))->play(cascading(page, parts, all, each), all);
}

// ---------------------------------------------------------------- windows of their own
namespace {
class PopIn : public QObject {
public:
    PopIn(QWidget *w, int drop) : QObject(w), m_w(w), m_drop(drop) {
        setObjectName(QStringLiteral("popIn"));
        w->installEventFilter(this);
        m_anim.setStartValue(0.0);
        m_anim.setEndValue(1.0);
        connect(&m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) { place(v.toDouble()); });
    }
    void start() {
        m_at = m_w->pos();
        m_anim.stop();
        place(0);
        m_anim.setDuration(ms(FAST));
        m_anim.start();
    }
    bool running() const { return m_anim.state() == QAbstractAnimation::Running; }

protected:
    bool eventFilter(QObject *, QEvent *e) override {
        if (e->type() == QEvent::Hide && running()) {
            m_anim.stop();
            m_w->setWindowOpacity(1);
        }
        return false;
    }

private:
    void place(double t) {
        m_w->setWindowOpacity(qMin(1.0, t * 2));  // there at half time
        if (m_drop) m_w->move(m_at.x(), m_at.y() - int(std::round(m_drop * (1 - eased(Ease::Enter, t)))));
    }
    QWidget *m_w;
    int m_drop;
    QPoint m_at;
    QVariantAnimation m_anim;
};
}  // namespace

void popIn(QWidget *w, int drop) {
    if (!on()) return;
    auto *p = static_cast<PopIn *>(w->findChild<QObject *>(QStringLiteral("popIn"), Qt::FindDirectChildrenOnly));
    if (!p) p = new PopIn(w, drop);
    p->start();
}

// ---------------------------------------------------------------- what buttons, sliders and fields do
namespace {
class Fx : public QObject {
public:
    using QObject::QObject;

    bool eventFilter(QObject *o, QEvent *e) override {
        switch (e->type()) {
        case QEvent::Paint:
        case QEvent::Enter:
        case QEvent::Leave:
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::FocusIn:
        case QEvent::FocusOut:
        case QEvent::Hide: break;
        case QEvent::Polish:
            if (auto *v = qobject_cast<QAbstractItemView *>(o); v && on()) v->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
            // tabs inside pages and dialogs: the line slides, the page comes up a little
            if (auto *b = qobject_cast<QTabBar *>(o); b && b->objectName() == QLatin1String("innerTabs") && !b->property("egLine").toBool()) {
                b->setProperty("egLine", true);
                QTimer::singleShot(0, b, [b] { new TabLine(b); });
            }
            if (auto *t = qobject_cast<QTabWidget *>(o); t && t->tabBar()->objectName() == QLatin1String("innerTabs") && !t->property("egTurn").toBool()) {
                t->setProperty("egTurn", true);
                tabs(t);
            }
            return false;
        case QEvent::Wheel: return on() && o->isWidgetType() && wheel(static_cast<QWidget *>(o), static_cast<QWheelEvent *>(e));
        case QEvent::Show:
            if (on() && o->isWidgetType() && static_cast<QWidget *>(o)->isWindow()) appear(static_cast<QWidget *>(o));
            return false;
        default: return false;
        }
        if (m_inside == o || !on() || !o->isWidgetType()) return false;
        auto *w = static_cast<QWidget *>(o);
        State *s = stateOf(w);
        if (!s) return false;
        switch (e->type()) {
        case QEvent::Enter:
            if (w->isEnabled()) s->hover.to(1, FASTER, Ease::Fade);
            break;
        case QEvent::Leave: s->hover.to(0, FAST, Ease::Fade); break;
        case QEvent::MouseButtonPress:
            if (auto *m = static_cast<QMouseEvent *>(e); m->button() == Qt::LeftButton && w->isEnabled()) {
                s->at = m->position();
                s->grow.set(0);
                s->grow.to(1, SLOW, Ease::Enter);
                s->glow.to(1, FASTER, Ease::Fade);
            }
            break;
        case QEvent::MouseButtonRelease: s->glow.to(0, NORMAL, Ease::Fade); break;
        case QEvent::Hide:
            s->hover.set(0);
            s->glow.set(0);
            break;
        case QEvent::FocusIn: s->focus.to(1, FAST, Ease::Enter); break;
        case QEvent::FocusOut: s->focus.to(0, FAST, Ease::Fade); break;
        case QEvent::Paint: return paint(w, s, e);
        default: break;
        }
        return false;
    }

private:
    enum Kind { Tool, Push, Slide, Field };
    struct State {
        Kind kind;
        Value hover, glow, grow, check, focus;
        QPointF at;
        double radius = Theme::R_CONTROL;
        bool ready = false, accent = false, status = false;
        State(Kind k, QWidget *w) : kind(k), hover(w, [w] { w->update(); }), glow(w, [w] { w->update(); }), grow(w, [w] { w->update(); }), check(w, [w] { w->update(); }), focus(w, [w] { w->update(); }) {
            for (auto *v : {&hover, &glow, &grow, &check, &focus}) v->setParent(nullptr);  // they belong to this
        }
    };
    QHash<QObject *, State *> m_states;
    QObject *m_inside = nullptr;

    static bool own(QWidget *w) { return w->property("noFx").toBool() || !w->styleSheet().isEmpty(); }

    State *stateOf(QWidget *w) {
        if (auto it = m_states.constFind(w); it != m_states.constEnd()) return *it;
        State *s = nullptr;
        const double k = Theme::corners();
        if (auto *b = qobject_cast<QToolButton *>(w)) {
            if (!own(w) && !(w->parentWidget() && w->parentWidget()->inherits("QTabBar"))) {
                s = new State(Tool, w);
                s->status = w->parentWidget() && w->parentWidget()->inherits("QStatusBar");
                s->radius = (s->status ? 4 : Theme::R_CONTROL) * k;
                Q_UNUSED(b);
            }
        } else if (auto *b = qobject_cast<QPushButton *>(w)) {
            const QString n = w->objectName();
            if (!own(w) && n != QLatin1String("linkButton") && n != QLatin1String("sideButton") && n != QLatin1String("chip") && b->property("kind").toString() != QLatin1String("link")) {
                s = new State(Push, w);
                s->accent = b->property("accent").toBool() || b->isDefault();
                s->radius = Theme::R_CONTROL * k;
            }
        } else if (auto *sl = qobject_cast<QSlider *>(w)) {
            if (sl->orientation() == Qt::Horizontal && !own(w)) s = new State(Slide, w);
        } else if (qobject_cast<QLineEdit *>(w) || qobject_cast<QComboBox *>(w) || qobject_cast<QAbstractSpinBox *>(w)) {
            const QWidget *p = w->parentWidget();
            const bool part = p && (qobject_cast<const QComboBox *>(p) || qobject_cast<const QAbstractSpinBox *>(p));
            const bool inList = p && p->parentWidget() && qobject_cast<const QAbstractItemView *>(p->parentWidget());  // editing a cell
            if (!part && !inList && !own(w) && w->objectName() != QLatin1String("macroName")) {
                s = new State(Field, w);
                s->radius = Theme::R_CONTROL * k;
            }
        } else {
            return nullptr;  // not worth remembering: there are many
        }
        m_states.insert(w, s);
        connect(w, &QObject::destroyed, this, [this, w] { delete m_states.take(w); });
        return s;
    }

    static void ripple(QPainter &p, const QRectF &r, State *s, const QColor &c) {
        if (s->glow.now() <= 0) return;
        const double far = std::hypot(qMax(s->at.x(), r.width() - s->at.x()), qMax(s->at.y(), r.height() - s->at.y()));
        p.setBrush(faded(c, s->glow.now()));
        p.drawEllipse(s->at, far * (.25 + .75 * s->grow.now()), far * (.25 + .75 * s->grow.now()));
    }

    bool paint(QWidget *w, State *s, QEvent *e) {
        const QRectF r(w->rect());
        switch (s->kind) {
        case Tool: {  // under the picture and the words
            auto *b = static_cast<QToolButton *>(w);
            const bool checked = b->isCheckable() && b->isChecked();
            if (!s->ready) {
                s->ready = true;
                s->check.set(checked);
            } else {
                s->check.to(checked, FAST, Ease::Fade);
            }
            const bool down = b->isDown() && s->glow.now() <= 0;  // by the keyboard, or its menu is open
            if (s->check.now() <= 0 && s->hover.now() <= 0 && s->glow.now() <= 0 && !down) return false;
            QPainter p(w);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            QPainterPath path;
            path.addRoundedRect(r, s->radius, s->radius);
            p.setClipPath(path);
            auto fill = [&](const QColor &c, double k) {
                if (k > 0) p.fillRect(r, faded(c, k));
            };
            fill(Theme::accentSoft(), s->check.now());
            fill(Theme::hover(), b->isEnabled() ? qMax(s->hover.now(), down ? 1.0 : 0.0) : 0);
            ripple(p, r, s, Theme::pressed());
            return false;
        }
        case Push: {  // over it
            if ((s->hover.now() <= 0 && s->glow.now() <= 0) || !w->isEnabled()) return false;
            m_inside = w;
            static_cast<QObject *>(w)->event(e);
            m_inside = nullptr;
            QPainter p(w);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            QPainterPath path;
            path.addRoundedRect(r.adjusted(1, 1, -1, -1), qMax(0.0, s->radius - 1), qMax(0.0, s->radius - 1));
            p.setClipPath(path);
            const QColor over = s->accent ? QColor(255, 255, 255, 34) : Theme::alpha(Theme::TEXT, 18 / 255.0);
            p.fillRect(r, faded(over, s->hover.now()));
            ripple(p, r, s, s->accent ? QColor(255, 255, 255, 60) : Theme::pressed());
            return true;
        }
        case Slide: {  // a ring around the handle, under it
            auto *sl = static_cast<QSlider *>(w);
            const double k = qMax(s->hover.now() * .6, s->glow.now());
            if (k <= 0 || !w->isEnabled()) return false;
            QStyleOptionSlider opt;
            opt.initFrom(sl);
            opt.orientation = Qt::Horizontal;
            opt.minimum = sl->minimum();
            opt.maximum = sl->maximum();
            opt.sliderPosition = sl->sliderPosition();
            opt.sliderValue = sl->value();
            opt.subControls = QStyle::SC_All;
            const QRectF h = sl->style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, sl);
            QPainter p(w);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(faded(Theme::ACCENT, .30));
            const double rad = qMin(h.width(), h.height()) / 2 + 1 + 5 * k;
            p.drawEllipse(h.center(), rad, rad);
            return false;
        }
        case Field: {  // the edge lights up and a line grows along the bottom, where one types
            if (auto *c = qobject_cast<QComboBox *>(w); c && !c->isEditable()) return false;  // a list keeps no edge after a click
            if (!s->ready) {
                s->ready = true;
                s->focus.set(w->hasFocus());
            }
            const double k = s->focus.now();
            if (k <= 0) return false;
            m_inside = w;
            static_cast<QObject *>(w)->event(e);
            m_inside = nullptr;
            QPainter p(w);
            p.setRenderHint(QPainter::Antialiasing);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(faded(Theme::ACCENT, k), 1));
            p.drawRoundedRect(r.adjusted(.5, .5, -.5, -.5), s->radius, s->radius);
            QPainterPath path;
            path.addRoundedRect(r, s->radius, s->radius);
            p.setClipPath(path);
            const double half = r.width() / 2 * k;
            p.fillRect(QRectF(r.center().x() - half, r.bottom() - 1.5, half * 2, 2), Theme::ACCENT);
            return true;
        }
        }
        return false;
    }

    // ---- windows of their own
    static void appear(QWidget *w) {
        if (w->inherits("QMenu") || w->objectName() == QLatin1String("popup")) popIn(w);
        else if (w->inherits("QComboBoxPrivateContainer") || w->inherits("QTipLabel")) popIn(w, 0);
    }

    // ---- the wheel moves pages instead of making them jump
    struct Scroll {
        Value v;
        int target = 0;
        explicit Scroll(QScrollBar *b) : v(b, [this, b] { b->setValue(int(std::round(v.now()))); }, b->value()) {}
    };
    QHash<QObject *, Scroll *> m_scrolls;

    bool wheel(QWidget *w, QWheelEvent *e) {
        auto *a = qobject_cast<QAbstractScrollArea *>(w->parentWidget());
        if (!a || a->viewport() != w || e->modifiers() || !e->pixelDelta().isNull()) return false;
        const int d = e->angleDelta().y();
        if (!d || d % 120 || e->angleDelta().x()) return false;  // touchpads are smooth by themselves
        if (auto *v = qobject_cast<QAbstractItemView *>(a)) {
            if (v->verticalScrollMode() != QAbstractItemView::ScrollPerPixel) return false;
        } else if (!qobject_cast<QScrollArea *>(a) && !qobject_cast<QTextBrowser *>(a)) {
            return false;
        }
        QScrollBar *b = a->verticalScrollBar();
        if (b->maximum() <= b->minimum()) return false;
        Scroll *&s = m_scrolls[b];
        if (!s) {
            s = new Scroll(b);
            s->v.setParent(nullptr);
            connect(b, &QObject::destroyed, this, [this, b] { delete m_scrolls.take(b); });
            connect(b, &QScrollBar::sliderPressed, this, [this, b] {
                if (auto *x = m_scrolls.value(b)) x->v.set(b->value());
            });
        }
        if (!s->v.running()) {
            s->target = b->value();
            s->v.set(b->value());
        }
        const int step = int(60.0 * QApplication::wheelScrollLines() / 3);
        const int to = qBound(b->minimum(), s->target - d / 120 * step, b->maximum());
        if (to == s->target && b->value() == to) return false;  // at the end: what is around it may scroll
        s->target = to;
        s->v.to(to, NORMAL, Ease::Enter);
        e->accept();
        return true;
    }
};
}  // namespace

void install() {
    if (!on()) return;
    // the system's own would come on top
    for (auto x : {Qt::UI_AnimateMenu, Qt::UI_FadeMenu, Qt::UI_AnimateCombo, Qt::UI_AnimateTooltip, Qt::UI_FadeTooltip}) QApplication::setEffectEnabled(x, false);
    static QPointer<Fx> fx;
    if (fx) return;
    fx = new Fx(qApp);
    qApp->installEventFilter(fx);
}

// ---------------------------------------------------------------- the line under the chosen tab
TabLine::TabLine(QTabBar *bar) : QWidget(bar), m_bar(bar), m_t(this, [this] { update(); }, 1) {
    setObjectName(QStringLiteral("tabLine"));
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    setGeometry(bar->rect());
    bar->installEventFilter(this);
    // a new choice: from here it glides. When the tabs scroll or change, the row is painted again and this with it.
    connect(bar, &QTabBar::currentChanged, this, [this] { update(); });
    m_tab = bar->currentIndex();
    m_to = m_from = target();
    show();
}

void TabLine::snap() {
    m_tab = m_bar->currentIndex();
    m_from = m_to = target();
    m_t.set(1);
    update();
}

QRectF TabLine::target() const {
    const int i = m_bar->currentIndex();
    if (i < 0) return {};
    const QRect r = m_bar->tabRect(i);
    return QRectF(r.left() + 4, r.bottom() - 1, r.width() - 8, 2);
}

bool TabLine::eventFilter(QObject *o, QEvent *e) {
    if (o == m_bar && (e->type() == QEvent::Resize || e->type() == QEvent::LayoutRequest)) {
        setGeometry(m_bar->rect());
        raise();
    }
    return false;  // never update() on the row's Paint: this one's update paints the row again, and so on for ever
}

void TabLine::paintEvent(QPaintEvent *) {
    if (!on()) return;  // the style sheet draws it then
    const QRectF want = target();
    if (m_bar->currentIndex() != m_tab) {
        // from where it is just now
        const double k = m_t.now(), lead = eased(Ease::Enter, k), trail = eased(Ease::Move, k);
        const bool right = m_to.x() >= m_from.x();
        const double l = m_from.left() + (m_to.left() - m_from.left()) * (right ? trail : lead), r = m_from.right() + (m_to.right() - m_from.right()) * (right ? lead : trail);
        m_from = m_t.running() ? QRectF(l, m_to.y(), r - l, m_to.height()) : m_to;
        m_to = want;
        m_tab = m_bar->currentIndex();
        if (m_from.isValid() && !m_from.isEmpty()) {
            m_t.set(0);
            m_t.to(1, NORMAL, Ease::Fade);
        } else {
            m_from = want;
        }
    } else if (want != m_to) {  // the tabs have moved, not the choice
        m_to = want;
        if (!m_t.running()) m_from = want;
    }
    if (!m_to.isValid() || m_to.isEmpty()) return;
    const double k = m_t.now(), lead = eased(Ease::Enter, k), trail = eased(Ease::Move, k);
    const bool right = m_to.x() >= m_from.x();
    const double l = m_from.left() + (m_to.left() - m_from.left()) * (right ? trail : lead), r = m_from.right() + (m_to.right() - m_from.right()) * (right ? lead : trail);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(Theme::ACCENT);
    p.drawRoundedRect(QRectF(l, m_to.y(), qMax(0.0, r - l), m_to.height()), 1, 1);
}

// ---------------------------------------------------------------- the chosen one of a few
Pill::Pill(QWidget *row, const QList<QAbstractButton *> &buttons) : QObject(row), m_row(row), m_buttons(buttons), m_t(row, [row] { row->update(); }, 1) {
    row->installEventFilter(this);
    for (QAbstractButton *b : buttons) {
        if (b->isChecked()) m_cur = b;
        connect(b, &QAbstractButton::toggled, this, [this, b](bool on) {
            if (!on || b == m_cur) return;
            const double k = m_t.now(), e = eased(Ease::Move, k);
            const QRectF was = m_cur ? (m_t.running() ? QRectF(m_from.x() + (m_to.x() - m_from.x()) * e, m_to.y(), m_from.width() + (m_to.width() - m_from.width()) * e, m_to.height()) : rectOf(m_cur)) : rectOf(b);
            m_cur = b;
            m_from = was;
            m_to = rectOf(b);
            m_t.set(0);
            m_t.to(1, NORMAL, Ease::Fade);
            m_row->update();
        });
    }
}

QRectF Pill::rectOf(QAbstractButton *b) const { return b ? QRectF(b->geometry()) : QRectF(); }

bool Pill::eventFilter(QObject *o, QEvent *e) {
    if (o != m_row || e->type() != QEvent::Paint || !on() || !m_cur) return false;
    const QRectF want = rectOf(m_cur);
    if (!m_t.running()) m_from = m_to = want;
    else m_to = want;
    const double e2 = eased(Ease::Move, m_t.now());
    const QRectF r(m_from.x() + (m_to.x() - m_from.x()) * e2, m_to.y(), m_from.width() + (m_to.width() - m_from.width()) * e2, m_to.height());
    QPainter p(m_row);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Theme::high() ? QPen(Theme::ACCENT, 1) : Qt::NoPen);
    p.setBrush(Theme::blend(Theme::FIELD, Theme::TEXT, Theme::light() ? .10 : .13));
    const double rad = 5 * Theme::corners();
    p.drawRoundedRect(r.adjusted(.5, .5, -.5, -.5), rad, rad);
    return false;
}
}  // namespace Motion
