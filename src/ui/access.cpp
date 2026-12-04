#include "ui/access.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QAccessible>
#include <QAccessibleAnnouncementEvent>
#include <QApplication>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QScreen>
#include <QScrollArea>
#include <QSettings>
#include <QSizeGrip>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QTextEdit>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include "engine/engine.h"
#include "engine/winutil.h"
#include "ui/theme.h"

namespace Access {
static bool g_still = false;

Look load(const QString &dir) {
    const QSettings s(dir + QStringLiteral("/window.ini"), QSettings::IniFormat);
    Look l;
    l.scale = qBound(100, s.value(QStringLiteral("look/scale"), 100).toInt(), 250);
    l.contrast = s.value(QStringLiteral("look/contrast"), l.contrast).toString();
    l.colors = s.value(QStringLiteral("look/colors"), l.colors).toString();
    l.font = s.value(QStringLiteral("look/font")).toString();
    l.ring = s.value(QStringLiteral("look/ring"), false).toBool();
    l.motion = s.value(QStringLiteral("look/motion"), l.motion).toString();
    return l;
}

void save(const QString &dir, const Look &l) {
    QSettings s(dir + QStringLiteral("/window.ini"), QSettings::IniFormat);
    s.setValue(QStringLiteral("look/scale"), l.scale);
    s.setValue(QStringLiteral("look/contrast"), l.contrast);
    s.setValue(QStringLiteral("look/colors"), l.colors);
    s.setValue(QStringLiteral("look/font"), l.font);
    s.setValue(QStringLiteral("look/ring"), l.ring);
    s.setValue(QStringLiteral("look/motion"), l.motion);
}

void scale(const Look &l) {
    if (l.scale > 100 && !qEnvironmentVariableIsSet("QT_SCALE_FACTOR")) qputenv("QT_SCALE_FACTOR", QByteArray::number(l.scale / 100.0, 'f', 2));
}

bool high(const Look &l) { return l.contrast == QLatin1String("high") || (l.contrast == QLatin1String("windows") && Win::highContrast()); }
bool lessMotion() { return g_still; }

// ------------------------------------------------------------------------------------------ the focus's frame
// A thin frame around what the Tab key went to, until the next click anywhere; with the setting a thick one around
// whatever has the focus.
class Ring : public QWidget {
public:
    explicit Ring(bool strong) : m_strong(strong) {
        setObjectName(QStringLiteral("focusRing"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setFocusPolicy(Qt::NoFocus);
    }
    void follow(QWidget *w, bool keyboard) {
        m_w = w && (m_strong || keyboard) ? w : nullptr;
        watch();
        if (!m_w) return hide();
        place();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const double t = m_strong ? 3 : 1.5;
        if (m_strong) {
            p.setPen(QPen(Theme::light() ? QColor(0xff, 0xff, 0xff) : QColor(0, 0, 0), t + 2));
            p.drawRoundedRect(QRectF(rect()).adjusted(2.5, 2.5, -2.5, -2.5), 5, 5);
        }
        p.setPen(QPen(m_strong ? (Theme::light() ? QColor(0x10, 0x50, 0xc0) : QColor(0xff, 0xff, 0xff)) : Theme::ACCENT, t));
        p.drawRoundedRect(QRectF(rect()).adjusted(2.5, 2.5, -2.5, -2.5), 5, 5);
    }

    // It moves with what it's around, in the same picture: when that or anything it lies in moves or changes size (a
    // scroll area scrolls by moving what it holds). Nothing to do while nothing moves.
    bool eventFilter(QObject *o, QEvent *e) override {
        switch (e->type()) {
        case QEvent::Move: case QEvent::Resize: case QEvent::Show: case QEvent::Hide: case QEvent::ParentChange:
            if (m_w) {
                if (e->type() == QEvent::ParentChange) watch();
                place();
            }
            break;
        default: break;
        }
        return QWidget::eventFilter(o, e);
    }

private:
    void watch() {
        for (const QPointer<QWidget> &x : std::as_const(m_watched))
            if (x) x->removeEventFilter(this);
        m_watched.clear();
        for (QWidget *x = m_w; x && !x->isWindow(); x = x->parentWidget()) {
            x->installEventFilter(this);
            m_watched << x;
        }
    }
    void place() {
        if (!m_w || !m_w->isVisible()) return hide();
        QWidget *top = m_w->window();
        if (top->testAttribute(Qt::WA_TranslucentBackground)) return hide();
        if (parentWidget() != top) setParent(top);
        const QRect in = QRect(m_w->mapTo(top, QPoint(0, 0)), m_w->size());
        QRect r = in.adjusted(-3, -3, 3, 3) & top->rect();
        for (QWidget *p = m_w->parentWidget(); p && p != top; p = p->parentWidget())  // no further than a scroll area shows
            if (p->inherits("QAbstractScrollArea")) r &= QRect(p->mapTo(top, QPoint(0, 0)), p->size());
        if (r.width() < 8 || r.height() < 8) return hide();
        if (geometry() != r) setGeometry(r);
        if (!isVisible()) show();
        raise();
    }
    bool m_strong;
    QPointer<QWidget> m_w;
    QList<QPointer<QWidget>> m_watched;
};

// ------------------------------------------------------------------------------------------------- names
// A button with a character of the icon font for its text is called what its tooltip says.
static bool isGlyph(const QString &t) { return !t.isEmpty() && t[0].unicode() >= 0xE000 && t[0].unicode() <= 0xF8FF; }

static QString plain(const QString &tip) {
    QString t = tip;
    t.remove(QLatin1Char('&'));
    return t.section(QLatin1Char('\n'), 0, 0).trimmed();
}

static void nameIt(QWidget *w) {
    if (auto *b = qobject_cast<QAbstractButton *>(w)) {
        if ((b->text().isEmpty() || isGlyph(b->text())) && !b->toolTip().isEmpty()) {
            if (b->accessibleName() != plain(b->toolTip())) b->setAccessibleName(plain(b->toolTip()));
        }
    } else if (auto *e = qobject_cast<QLineEdit *>(w)) {
        if (e->accessibleName().isEmpty()) e->setAccessibleName(!e->placeholderText().isEmpty() ? e->placeholderText() : plain(e->toolTip()));
    }
}

void name(QWidget *field, const QString &label) {
    if (!field || label.isEmpty()) return;
    QList<QWidget *> all{field};
    all += field->findChildren<QWidget *>();
    for (QWidget *w : std::as_const(all)) {
        if (w->focusPolicy() == Qt::NoFocus || !w->accessibleName().isEmpty()) continue;
        if (const auto *b = qobject_cast<QAbstractButton *>(w); b && !b->text().isEmpty() && !isGlyph(b->text())) continue;
        if (qobject_cast<QAbstractButton *>(w) && !w->toolTip().isEmpty()) continue;
        w->setAccessibleName(label);
    }
}

// A dialog that's higher than the screen gets a scroll bar.
static void fit(QDialog *d) {
    if (!d->layout() || d->property("fitted").toBool() || d->inherits("QMessageBox") || d->inherits("QFileDialog") || d->inherits("QColorDialog")) return;
    const QScreen *s = d->parentWidget() ? d->parentWidget()->screen() : d->screen();
    const QSize room = (s ? s : QGuiApplication::primaryScreen())->availableGeometry().size() - QSize(24, 56);
    const int need = qMax(d->minimumSizeHint().height(), d->layout()->hasHeightForWidth() ? d->layout()->totalHeightForWidth(qMax(d->width(), d->minimumWidth())) : 0);
    if (need <= room.height() && d->minimumSizeHint().width() <= room.width()) return;
    d->setProperty("fitted", true);
    const int w = qMax(d->minimumSizeHint().width(), d->width());
    auto *body = new QWidget;
    body->setObjectName(QStringLiteral("scrollBody"));
    QLayout *old = d->layout();
    body->setLayout(old);
    auto *area = new QScrollArea;
    area->setFrameShape(QFrame::NoFrame);
    area->setWidgetResizable(true);
    area->setWidget(body);
    auto *l = new QVBoxLayout(d);
    l->setContentsMargins(0, 0, 0, 0);
    l->addWidget(area);
    d->setMinimumSize(200, 120);
    d->resize(qMin(w + 18, room.width()), room.height());
}

// What shows that it has the focus by its edge: a field.
static bool isField(const QWidget *w) {
    return qobject_cast<const QLineEdit *>(w) || qobject_cast<const QAbstractSpinBox *>(w) || qobject_cast<const QComboBox *>(w) ||
           qobject_cast<const QPlainTextEdit *>(w) || qobject_cast<const QTextEdit *>(w);
}

// Where a click does something of its own, so a field keeps its focus meanwhile: a button, a list, a scroll bar, a link…
static bool doesSomething(const QWidget *w) {
    for (; w; w = w->parentWidget()) {
        if (qobject_cast<const QAbstractButton *>(w) || qobject_cast<const QAbstractSlider *>(w) || qobject_cast<const QTabBar *>(w) ||
            qobject_cast<const QMenu *>(w) || qobject_cast<const QMenuBar *>(w) || qobject_cast<const QToolBar *>(w) ||
            qobject_cast<const QAbstractItemView *>(w) || qobject_cast<const QSplitterHandle *>(w) || qobject_cast<const QSizeGrip *>(w) ||
            isField(w))
            return true;
        if (const auto *l = qobject_cast<const QLabel *>(w)) {  // every label may have links; one with a link, or text to select
            const auto in = l->textInteractionFlags();
            if ((in & Qt::TextSelectableByMouse) || ((in & Qt::LinksAccessibleByMouse) && l->text().contains(QLatin1String("<a "), Qt::CaseInsensitive))) return true;
        }
        if (w->isWindow()) break;
    }
    return false;
}

// A click on the window's surface, where nothing takes the focus, takes it from a field, as a click on a page does: its
// lit edge goes with it.
static void clickedOn(QWidget *t) {
    QWidget *f = QApplication::focusWidget();
    if (!f || f->window() != t->window() || !isField(f) || doesSomething(t)) return;
    for (QWidget *p = t; p; p = p->parentWidget()) {
        if (p->focusPolicy() & Qt::ClickFocus) return;  // Qt gives it the focus itself
        if (p->isWindow()) break;
    }
    f->clearFocus();
}

class Filter : public QObject {
public:
    Filter(bool strong, QObject *parent) : QObject(parent), m_strong(strong) {
        connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
            if (now && now->property("noring").toBool()) now = nullptr;
            if (!m_ring) m_ring = new Ring(m_strong);  // it goes with the window it is in
            m_ring->follow(now, m_keyboard);
        });
    }

protected:
    bool eventFilter(QObject *o, QEvent *e) override {
        switch (e->type()) {
        case QEvent::FocusIn:
            // Alt and a letter. Not the "Tab" Qt gives when it moves the focus on by itself, because what had it went
            // away: a click on another page's tab does that.
            if (static_cast<QFocusEvent *>(e)->reason() == Qt::ShortcutFocusReason) m_keyboard = true;
            break;
        case QEvent::KeyPress: {
            const auto *k = static_cast<QKeyEvent *>(e);
            if ((k->key() == Qt::Key_Tab || k->key() == Qt::Key_Backtab) && !(k->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) m_keyboard = true;
            break;
        }
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
            if (m_keyboard) {  // the frame goes with the first click, wherever it lands
                m_keyboard = false;
                if (m_ring) m_ring->follow(QApplication::focusWidget(), false);
            }
            // once, for the part that was clicked: its parents get the click after it when it doesn't take it
            if (auto *w = qobject_cast<QWidget *>(o); w && !w->childAt(static_cast<QMouseEvent *>(e)->position().toPoint())) clickedOn(w);
            break;
        case QEvent::ToolTipChange: case QEvent::Polish: case QEvent::Show:
            if (o->isWidgetType()) nameIt(static_cast<QWidget *>(o));
            if (e->type() == QEvent::Show)
                if (auto *d = qobject_cast<QDialog *>(o)) fit(d);
            break;
        default: break;
        }
        return false;
    }

private:
    QPointer<Ring> m_ring;
    bool m_strong, m_keyboard = false;
};

void install(QApplication &app, const Look &l) {
    g_still = l.motion == QLatin1String("less") || (l.motion == QLatin1String("windows") && !Win::animations());
    if (g_still)
        for (const auto e : {Qt::UI_AnimateMenu, Qt::UI_FadeMenu, Qt::UI_AnimateCombo, Qt::UI_AnimateTooltip, Qt::UI_FadeTooltip}) QApplication::setEffectEnabled(e, false);
    Theme::setup(high(l), l.colors == QLatin1String("easy"), l.font);
    static bool once = false;
    if (once) return;
    once = true;
    app.installEventFilter(new Filter(l.ring, &app));
}

void announce(QWidget *w, const QString &text) {
    if (!QAccessible::isActive() || text.isEmpty()) return;
    QAccessibleAnnouncementEvent e(w, text);
    QAccessible::updateAccessibility(&e);
}
}  // namespace Access

// ------------------------------------------------------------------------------------------------ the settings
AccessDialog::AccessDialog(FormContext *c, QWidget *parent) : QDialog(parent), m_c(c), m_was(Access::load(c->lib->dir())), m_now(m_was) {
    setWindowTitle(QStringLiteral("Accessibility"));
    setMinimumWidth(560);
    Library *lib = c->lib;
    auto *l = new QVBoxLayout(this);
    l->setSpacing(10);
    auto *tabs = m_tabs = new QTabWidget;
    tabs->setDocumentMode(true);
    tabs->tabBar()->setObjectName(QStringLiteral("innerTabs"));
    tabs->tabBar()->setDrawBase(false);
    l->addWidget(tabs);

    QFormLayout *f = nullptr;
    QVBoxLayout *v = nullptr;
    auto page = [&](const QString &title) {
        auto *w = new QWidget;
        v = new QVBoxLayout(w);
        v->setContentsMargins(4, 12, 4, 4);
        v->setSpacing(10);
        f = new QFormLayout;
        f->setHorizontalSpacing(18);
        f->setVerticalSpacing(10);
        v->addLayout(f);
        tabs->addTab(w, title);
    };
    auto row = [&](const QString &label, QWidget *w) {
        f->addRow(label, w);
        Access::name(w, label);
    };
    auto hint = [&](const QString &t) {  // right under what it explains; the room is before the next setting
        QLabel *h = Theme::dim(t, true);
        h->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        f->addRow(QString(), h);
    };
    using Choices = QVector<QPair<QString, QString>>;
    auto combo = [&](const QString &label, const Choices &cs, const QString &now, const std::function<void(const QString &)> &set) {
        auto *b = new QComboBox;
        for (const auto &x : cs) b->addItem(x.second, x.first);
        b->setCurrentIndex(qMax(0, b->findData(now)));
        connect(b, &QComboBox::activated, this, [b, set] { set(b->currentData().toString()); });
        row(label, b);
        return b;
    };
    // a setting of the library, as a choice or a tick
    auto choose = [&](const QString &label, const char *key, const char *def, const Choices &cs) {
        return combo(label, cs, lib->setting(QLatin1String(key), QLatin1String(def)).toString(), [lib, k = QString::fromLatin1(key)](const QString &x) { lib->setSetting(k, x); });
    };
    auto tick = [&](const QString &text, const char *key, bool def = false) {
        auto *b = new QCheckBox(text);
        b->setChecked(lib->setting(QLatin1String(key), def).toBool());
        connect(b, &QCheckBox::toggled, this, [lib, k = QString::fromLatin1(key)](bool on) { lib->setSetting(k, on); });
        f->addRow(b);
        return b;
    };
    auto ms = [&](const QString &label, const char *key) {
        auto *w = new QWidget;
        auto *r = new QHBoxLayout(w);
        r->setContentsMargins(0, 0, 0, 0);
        Param p;
        p.min = 0, p.max = 3000;
        auto *n = new NumField(p);
        n->setValue(lib->setting(QLatin1String(key), 0).toInt());
        connect(n, &NumField::edited, this, [lib, n, k = QString::fromLatin1(key)] { lib->setSetting(k, qBound(0, n->value().toInt(), 3000)); });
        r->addWidget(n);
        r->addWidget(Theme::dim(QStringLiteral("ms  (0: off)")));
        r->addStretch(1);
        row(label, w);
    };

    // ---- seeing
    page(QStringLiteral("Seeing"));
    Choices sizes;
    for (const int s : {100, 110, 125, 150, 175, 200, 250}) sizes.append({QString::number(s), QStringLiteral("%1 %").arg(s)});
    combo(QStringLiteral("Size of everything"), sizes, QString::number(m_now.scale), [this](const QString &x) { m_now.scale = x.toInt(), store(); });
    combo(QStringLiteral("Contrast"), {{"windows", QStringLiteral("As in Windows")}, {"normal", QStringLiteral("Standard")}, {"high", QStringLiteral("High")}}, m_now.contrast, [this](const QString &x) { m_now.contrast = x, store(); });
    combo(QStringLiteral("Colours"), {{"normal", QStringLiteral("Standard")}, {"easy", QStringLiteral("Easy to tell apart (no red against green)")}}, m_now.colors, [this](const QString &x) { m_now.colors = x, store(); });
    auto *font = new QFontComboBox;
    font->setFontFilters(QFontComboBox::ScalableFonts);
    font->setCurrentFont(QFont(m_now.font.isEmpty() ? Theme::standardFamily() : m_now.font));  // EG Tessel, unless another was chosen
    connect(font, &QFontComboBox::currentFontChanged, this, [this](const QFont &x) { m_now.font = x.family() == Theme::standardFamily() ? QString() : x.family(), store(); });
    row(QStringLiteral("Font"), font);
    combo(QStringLiteral("Movement"), {{"windows", QStringLiteral("As in Windows")}, {"normal", QStringLiteral("Standard")}, {"less", QStringLiteral("Less: no moving playhead, no effects")}}, m_now.motion, [this](const QString &x) { m_now.motion = x, store(); });
    auto *ring = new QCheckBox(QStringLiteral("Thick frame around what has the focus"));
    ring->setChecked(m_now.ring);
    connect(ring, &QCheckBox::toggled, this, [this](bool on) { m_now.ring = on, store(); });
    f->addRow(ring);
    v->addStretch(1);

    // ---- messages
    page(QStringLiteral("Messages and sound"));
    choose(QStringLiteral("Size of messages on screen"), "accOsdSize", "normal", {{"normal", QStringLiteral("Standard")}, {"large", QStringLiteral("Large")}, {"huge", QStringLiteral("Very large")}});
    choose(QStringLiteral("Where they are"), "accOsdPos", "bottom", {{"bottom", QStringLiteral("At the bottom")}, {"top", QStringLiteral("At the top")}, {"middle", QStringLiteral("In the middle")}, {"pointer", QStringLiteral("At the pointer")}, {"topleft", QStringLiteral("Top left")}, {"topright", QStringLiteral("Top right")}, {"bottomleft", QStringLiteral("Bottom left")}, {"bottomright", QStringLiteral("Bottom right")}});
    choose(QStringLiteral("How long they stay"), "accOsdTime", "1", {{"1", QStringLiteral("Standard")}, {"2", QStringLiteral("Twice as long")}, {"4", QStringLiteral("Four times as long")}});
    tick(QStringLiteral("Show a message when a macro starts and ends"), "accRuns");
    tick(QStringLiteral("Show a message when a macro plays a sound or speaks"), "accShowSounds");
    tick(QStringLiteral("Play a sound when a macro starts, ends or fails, and for recording"), "accSounds");
    auto *speak = tick(QStringLiteral("Read messages on screen aloud"), "accSpeak");
    speak->setToolTip(QStringLiteral("With a Windows voice. Not needed with Narrator, NVDA or JAWS: they're told anyway"));
    Choices speeds;
    for (int i = -4; i <= 8; i += 2) speeds.append({QString::number(i), i < 0 ? QStringLiteral("Slower (%1)").arg(i) : i == 0 ? QStringLiteral("Standard") : QStringLiteral("Faster (+%1)").arg(i)});
    choose(QStringLiteral("Speed of the voice"), "accSpeakRate", "0", speeds);
    auto *test = new QPushButton(QStringLiteral("Try it"));
    test->setAutoDefault(false);
    connect(test, &QPushButton::clicked, this, [this] { emit m_c->engine->showRequested({{"kind", "osd"}, {"text", "This is what a message looks like"}, {"ms", 2500}}); });
    f->addRow(QString(), test);
    v->addStretch(1);

    // ---- keys
    page(QStringLiteral("Keys and mouse"));
    choose(QStringLiteral("Hotkeys one key after another"), "accSticky", "windows", {{"windows", QStringLiteral("As in Windows (sticky keys)")}, {"on", QStringLiteral("On")}, {"off", QStringLiteral("Off")}});
    hint(QStringLiteral("Tap Ctrl, then Alt, then the key, instead of holding them together. Works best with Ctrl and Shift; Windows itself reacts to Alt and Win."));
    auto *toggle = tick(QStringLiteral("Press once instead of holding"), "accHoldToggle");
    toggle->setToolTip(QStringLiteral("Macros, turbo and layers that work while a key is held start with one press and stop with the next"));
    hint(QStringLiteral("For macros, turbo and layers that work while a key is held: one press starts them, the next one stops them."));
    ms(QStringLiteral("A hotkey has to be held for"), "accSlow");
    ms(QStringLiteral("Ignore a second press within"), "accBounce");
    hint(QStringLiteral("Against keys touched by accident and trembling fingers. For hotkeys of macros; the bounce also for bindings. “Stop every macro” always works at once."));
    choose(QStringLiteral("Time for double and long presses"), "accTimes", "1", {{"1", QStringLiteral("Standard")}, {"1.5", QStringLiteral("One and a half times")}, {"2", QStringLiteral("Twice")}, {"3", QStringLiteral("Three times")}});
    hint(QStringLiteral("“Stop every macro” and the other keys that work everywhere can be changed to single keys in Settings."));
    v->addStretch(1);

    m_note = Theme::dim(QStringLiteral("How it looks changes when Keyrondo starts again."), true);
    m_again = new QPushButton(QStringLiteral("Start again now"));
    m_again->setAutoDefault(false);
    auto *close = new QPushButton(QStringLiteral("Close"));
    close->setProperty("accent", true);
    auto *b = new QHBoxLayout;
    b->addWidget(m_note, 100);
    b->addStretch(1);
    b->addWidget(m_again);
    b->addWidget(close);
    l->addLayout(b);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_again, &QPushButton::clicked, this, [this] {
        accept();
        emit m_c->engine->wantRestart();
    });
    store();
}

// Every page as high as its wrapped hints really are at the width they got, the highest for all: the size stays when the
// tab changes. Before it can be seen, so it doesn't jump.
void AccessDialog::showEvent(QShowEvent *e) {
    int need = 0;
    for (int i = 0; i < m_tabs->count(); ++i)
        if (QWidget *p = m_tabs->widget(i); p && p->layout()) need = qMax(need, p->layout()->totalHeightForWidth(m_tabs->width()));
    const int stack = m_tabs->height() - m_tabs->tabBar()->sizeHint().height();
    if (need > stack) {
        m_tabs->setMinimumHeight(m_tabs->tabBar()->sizeHint().height() + need);
        layout()->activate();  // grows now, not after it is seen
    }
    QDialog::showEvent(e);
}

void AccessDialog::store() {
    if (m_now != Access::load(m_c->lib->dir())) Access::save(m_c->lib->dir(), m_now);
    m_note->setVisible(m_now != m_was);
    m_again->setVisible(m_now != m_was);
}
