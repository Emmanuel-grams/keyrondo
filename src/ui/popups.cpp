#include "ui/popups.h"

#include "ui/autodialogs.h"

#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QPainter>
#include <QScreen>
#include <QToolButton>
#include <QVBoxLayout>
#include <tuple>
#include <utility>

#include "core/defs.h"
#include "engine/winutil.h"
#include "ui/access.h"
#include "ui/motion.h"
#include "ui/theme.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>

void FloatFrame::setFace(const QString &face, int opacity) {
    m_face = face;
    m_opacity = qBound(20, opacity, 100);
    update();
}

QColor FloatFrame::ink() const {
    if (m_face == QLatin1String("dark")) return QColor(0xec, 0xec, 0xf0);
    if (m_face == QLatin1String("light")) return QColor(0x16, 0x16, 0x1a);
    if (m_face == QLatin1String("accent")) return Theme::tone(0x14, 0x14, 0x14);
    return Theme::TEXT;
}

void FloatFrame::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QColor bg = Theme::tone(18, 18, 20), line = Theme::tone(0x3a, 0x3a, 0x40);
    if (m_face == QLatin1String("dark")) bg = QColor(18, 18, 20), line = QColor(0x3a, 0x3a, 0x40);
    else if (m_face == QLatin1String("light")) bg = QColor(0xf6, 0xf6, 0xf8), line = QColor(0xc9, 0xc9, 0xd1);
    else if (m_face == QLatin1String("accent")) bg = line = Theme::ACCENT;
    if (objectName() == QLatin1String("popup")) bg = Theme::PANEL;
    else bg.setAlphaF(m_opacity / 100.0), line.setAlphaF(m_opacity / 100.0);
    p.setPen(QPen(line, 1));
    p.setBrush(bg);
    const double r = 9 * qMin(1.6, Theme::corners());
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), r, r);
}

// --------------------------------------------------------------------------------------------- InsertPopup
InsertPopup::InsertPopup(QWidget *parent) : FloatFrame(parent, Qt::Popup | Qt::FramelessWindowHint) {
    setObjectName(QStringLiteral("popup"));
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_StyledBackground);
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(8, 8, 8, 8);
    l->setSpacing(6);
    m_edit = new QLineEdit;
    m_edit->setPlaceholderText(QStringLiteral("Find an action"));
    m_edit->installEventFilter(this);
    l->addWidget(m_edit);
    m_tree = new QTreeWidget;
    m_tree->setObjectName(QStringLiteral("browserTree"));
    m_tree->setHeaderHidden(true);
    m_tree->setRootIsDecorated(false);
    m_tree->setIndentation(10);
    m_tree->setFocusPolicy(Qt::NoFocus);
    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *i) {
        if (i) Access::announce(m_edit, i->text(0));
    });
    m_tree->setMouseTracking(true);
    l->addWidget(m_tree, 1);
    const QStringList cats = actionDefs().categories();
    for (const QString &c : cats) {
        auto *top = new QTreeWidgetItem(m_tree, {c});
        top->setFlags(Qt::ItemIsEnabled);
        top->setForeground(0, Theme::TEXT_DIM);
        top->setFont(0, Theme::font(Theme::Type::Strong));
        for (const Def &d : actionDefs().all()) {
            if (d.cat != c || d.id == QLatin1String("flow.end") || d.id == QLatin1String("br.pick")) continue;
            auto *it = new QTreeWidgetItem(top, {d.name});
            it->setIcon(0, Theme::icon(d.icon, 14, Theme::category(c), Theme::category(c)));
            it->setData(0, Qt::UserRole, d.id);
            it->setData(0, Qt::UserRole + 1, d.side);
            it->setToolTip(0, d.tip);
        }
    }
    m_tree->expandAll();
    connect(m_edit, &QLineEdit::textChanged, this, &InsertPopup::filter);
    connect(m_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *i) {
        const QString id = i->data(0, Qt::UserRole).toString();
        if (id.isEmpty()) return;
        hide();
        emit chosen(id);
    });
}

void InsertPopup::popup(const QPoint &g, int h) {
    resize(300, h);
    const QRect s = QGuiApplication::screenAt(g) ? QGuiApplication::screenAt(g)->availableGeometry() : QRect(0, 0, 1920, 1080);
    move(qBound(s.left(), g.x(), s.right() - width()), qBound(s.top(), g.y(), s.bottom() - h));
    m_edit->clear();
    filter();
    m_tree->scrollToTop();
    show();
    m_edit->setFocus();
}

void InsertPopup::filter() {
    const QStringList words = m_edit->text().toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QTreeWidgetItem *first = nullptr;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem *top = m_tree->topLevelItem(i);
        bool any = false;
        for (int k = 0; k < top->childCount(); ++k) {
            QTreeWidgetItem *c = top->child(k);
            const QString hay = (c->text(0) + QLatin1Char(' ') + top->text(0) + QLatin1Char(' ') + c->toolTip(0)).toLower();
            const QString of = c->data(0, Qt::UserRole + 1).toString();
            // in flows, what is about games and frames comes last
            bool ok = !words.isEmpty() || of.isEmpty() || (of == QLatin1String("auto")) == (m_side == QLatin1String("auto"));
            for (const QString &w : words) ok &= hay.contains(w);
            c->setHidden(!ok);
            any |= ok;
            if (ok && (!first || (!words.isEmpty() && c->text(0).startsWith(m_edit->text(), Qt::CaseInsensitive) && !first->text(0).startsWith(m_edit->text(), Qt::CaseInsensitive)))) first = c;
        }
        top->setHidden(!any);
    }
    m_tree->setCurrentItem(words.isEmpty() ? nullptr : first);
}

bool InsertPopup::eventFilter(QObject *o, QEvent *e) {
    if (o == m_edit && e->type() == QEvent::KeyPress) {
        auto *k = static_cast<QKeyEvent *>(e);
        if (k->key() == Qt::Key_Down || k->key() == Qt::Key_Up) {
            QTreeWidgetItem *c = m_tree->currentItem();
            do {
                c = !c ? m_tree->topLevelItem(0) : k->key() == Qt::Key_Down ? m_tree->itemBelow(c) : m_tree->itemAbove(c);
            } while (c && c->data(0, Qt::UserRole).toString().isEmpty());
            if (c) m_tree->setCurrentItem(c);
            return true;
        }
        if (k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) {
            QTreeWidgetItem *c = m_tree->currentItem();
            const QString id = c ? c->data(0, Qt::UserRole).toString() : QString();
            if (!id.isEmpty()) {
                hide();
                emit chosen(id);
            }
            return true;
        }
    }
    return QFrame::eventFilter(o, e);
}

// ------------------------------------------------------------------------------------------------ QuickRun
QuickRun::QuickRun(Engine *e, QWidget *parent) : FloatFrame(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint), m_e(e) {
    setObjectName(QStringLiteral("popup"));
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_StyledBackground);
    resize(520, 380);
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(10, 10, 10, 10);
    m_edit = new QLineEdit;
    m_edit->setPlaceholderText(QStringLiteral("Run a macro or flow"));
    m_edit->installEventFilter(this);
    m_list = new QListWidget;
    m_list->setFocusPolicy(Qt::NoFocus);
    connect(m_list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *i) {
        if (i) Access::announce(m_edit, i->text());
    });
    l->addWidget(m_edit);
    l->addWidget(m_list, 1);
    connect(m_edit, &QLineEdit::textChanged, this, &QuickRun::filter);
    connect(m_list, &QListWidget::itemClicked, this, &QuickRun::run);
}

void QuickRun::open() {
    m_front = Win::active();
    const QScreen *s = QGuiApplication::screenAt(QCursor::pos());
    const QRect r = (s ? s : QGuiApplication::primaryScreen())->availableGeometry();
    move(r.center().x() - width() / 2, r.top() + r.height() / 5);
    m_edit->clear();
    filter();
    show();
    raise();
    activateWindow();
    Win::activate(Win::Hwnd(winId()));
    m_edit->setFocus();
}

void QuickRun::filter() {
    m_list->clear();
    const QStringList words = m_edit->text().toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QVector<const Macro *> ms;
    for (const Macro &m : std::as_const(m_e->library()->macros)) {
        const QString hay = (m.name + QLatin1Char(' ') + m.folder).toLower();
        bool ok = true;
        for (const QString &w : words) ok &= hay.contains(w);
        if (ok) ms.append(&m);
    }
    std::sort(ms.begin(), ms.end(), [](const Macro *a, const Macro *b) { return a->lastRun != b->lastRun ? a->lastRun > b->lastRun : a->name < b->name; });
    for (const Macro *m : std::as_const(ms)) {
        auto *i = new QListWidgetItem(Theme::icon(m_e->macroRunning(m->id) ? QStringLiteral("stop") : QStringLiteral("bolt"), 15, Theme::ACCENT), m->folder.isEmpty() ? m->name : QStringLiteral("%1    %2").arg(m->name, m->folder), m_list);
        i->setData(Qt::UserRole, m->id);
    }
    m_list->setCurrentRow(0);
}

void QuickRun::run() {
    const QListWidgetItem *i = m_list->currentItem();
    hide();
    Win::activate(m_front);
    if (!i) return;
    const QString id = i->data(Qt::UserRole).toString();
    if (m_e->macroRunning(id)) return m_e->stopMacro(id);
    QTimer::singleShot(150, m_e, [this, id] {
        Engine::Opts o;
        o.source = QStringLiteral("quick run");
        m_e->startMacro(id, o);
    });
}

bool QuickRun::eventFilter(QObject *o, QEvent *e) {
    if (o == m_edit && e->type() == QEvent::KeyPress) {
        auto *k = static_cast<QKeyEvent *>(e);
        if (k->key() == Qt::Key_Escape) {
            hide();
            Win::activate(m_front);
            return true;
        }
        if (k->key() == Qt::Key_Down || k->key() == Qt::Key_Up) {
            m_list->setCurrentRow(qBound(0, m_list->currentRow() + (k->key() == Qt::Key_Down ? 1 : -1), m_list->count() - 1));
            return true;
        }
        if (k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) {
            run();
            return true;
        }
    } else if (o == m_edit && e->type() == QEvent::FocusOut && isVisible()) QTimer::singleShot(100, this, [this] {
        if (!isActiveWindow()) hide();
    });
    return QFrame::eventFilter(o, e);
}

// ----------------------------------------------------------------------------------------------------- Osd
static void clickThrough(QWidget *w, bool mouse) {  // never takes the focus away from a game
    const HWND h = reinterpret_cast<HWND>(w->winId());
    SetWindowLongPtrW(h, GWL_EXSTYLE, GetWindowLongPtrW(h, GWL_EXSTYLE) | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | (mouse ? WS_EX_TRANSPARENT : 0));
}

Osd::Osd() : FloatFrame(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput) {
    setObjectName(QStringLiteral("osd"));
    setAttribute(Qt::WA_StyledBackground);
    setProperty("stay", true);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(22, 14, 22, 14);
    m_label = new QLabel;
    m_label->setAlignment(Qt::AlignCenter);
    l->addWidget(m_label);
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &QWidget::hide);
}

void Osd::setLook(const QString &size, const QString &where, double times, const QString &face, int opacity) {
    const int px = size == QLatin1String("huge") ? 34 : size == QLatin1String("large") ? 23 : 15;
    setFace(face, opacity);
    m_label->setStyleSheet(QStringLiteral("font-size: %1px; color: %2;").arg(px).arg(ink().name()) + (px > 15 ? QStringLiteral(" font-weight: 600;") : QString()));
    m_where = where;
    m_times = qBound(1.0, times, 10.0);
}

void Osd::showText(const QString &t, int ms) {
    m_label->setText(t);
    m_label->setWordWrap(false);
    adjustSize();
    Access::announce(this, t);
    const QScreen *s = QGuiApplication::screenAt(QCursor::pos());
    const QRect r = (s ? s : QGuiApplication::primaryScreen())->availableGeometry();
    if (width() > r.width() - 80) {
        m_label->setWordWrap(true);
        m_label->setFixedWidth(r.width() - 160);
        adjustSize();
    } else m_label->setFixedWidth(QWIDGETSIZE_MAX), m_label->setMinimumWidth(0);
    QPoint at(r.center().x() - width() / 2, r.bottom() - height() - 90);
    if (m_where.startsWith(QLatin1String("top"))) at.setY(r.top() + 60);
    else if (m_where == QLatin1String("middle")) at.setY(r.center().y() - height() / 2);
    else if (m_where == QLatin1String("pointer")) at = QCursor::pos() + QPoint(24, 28);
    if (m_where.endsWith(QLatin1String("left"))) at.setX(r.left() + 40);
    else if (m_where.endsWith(QLatin1String("right"))) at.setX(r.right() - width() - 40);
    at.setX(qBound(r.left(), at.x(), qMax(r.left(), r.right() - width())));
    at.setY(qBound(r.top(), at.y(), qMax(r.top(), r.bottom() - height())));
    move(at);
    clickThrough(this, true);
    show();
    m_timer.start(qBound(200, int(ms * m_times), 600000));
}

// ------------------------------------------------------------------------------------------------ Notice
static QList<QPointer<Notice>> g_shown, g_waiting;

// What Windows itself asks before it shows a notification: not over a game or a presentation filling the screen
static bool screenFree() {
    QUERY_USER_NOTIFICATION_STATE s{};
    if (FAILED(SHQueryUserNotificationState(&s))) return true;
    return s == QUNS_ACCEPTS_NOTIFICATIONS || s == QUNS_APP;
}

static void arrange() {  // the newest at the bottom, above the taskbar; older ones move up
    const QScreen *screen = QGuiApplication::primaryScreen();
    if (!screen) return;
    const QRect r = screen->availableGeometry();
    int y = r.y() + r.height() - 15;  // 15 px from the edges, 8 between
    for (qsizetype i = g_shown.size() - 1; i >= 0; --i) {
        Notice *n = g_shown[i];
        if (!n) continue;
        y -= n->height();
        n->move(r.x() + r.width() - 15 - n->width(), y);
        y -= 8;
    }
}

Notice *Notice::post(const QString &title, const QString &text, const std::function<void()> &clicked) {
    auto *n = new Notice(title, text);
    if (clicked) connect(n, &Notice::clicked, n, clicked);
    if (screenFree()) {
        n->appear();
        return n;
    }
    g_waiting << n;
    static QTimer *wait = nullptr;  // runs only while something waits
    if (!wait) {
        wait = new QTimer(qApp);
        wait->setInterval(2000);
        QObject::connect(wait, &QTimer::timeout, wait, [] {
            if (!screenFree()) return;
            wait->stop();
            const auto all = std::exchange(g_waiting, {});
            for (Notice *x : all)
                if (x) x->appear();
        });
    }
    if (!wait->isActive()) wait->start();
    return n;
}

Notice::Notice(const QString &title, const QString &text) : FloatFrame(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus) {
    setObjectName(QStringLiteral("notice"));
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_DeleteOnClose);
    setAccessibleName(title);
    setCursor(Qt::PointingHandCursor);
    setFixedWidth(360);
    m_said = text.isEmpty() ? title : title + QStringLiteral(". ") + text;
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(16, 14, 10, 14);
    l->setSpacing(12);
    auto *icon = new QLabel;
    icon->setPixmap(Theme::appIcon().pixmap(32, 32));
    l->addWidget(icon, 0, Qt::AlignTop);
    auto *words = new QVBoxLayout;
    words->setSpacing(2);
    for (const auto &[s, t, dim] : {std::tuple{title, Theme::Type::Strong, false}, {text, Theme::Type::Body, true}}) {
        if (s.isEmpty()) continue;
        QLabel *x = Theme::label(s, t, dim);
        x->setTextFormat(Qt::PlainText);  // what a macro says is said as it is
        x->setWordWrap(true);
        words->addWidget(x);
    }
    l->addLayout(words, 1);
    QToolButton *close = Theme::iconButton(QStringLiteral("close"), QStringLiteral("Close"), 12);
    close->setCursor(Qt::ArrowCursor);
    connect(close, &QToolButton::clicked, this, &QWidget::close);
    l->addWidget(close, 0, Qt::AlignTop);
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &QWidget::close);
}

void Notice::appear() {
    adjustSize();
    g_shown << this;
    g_shown.removeAll(nullptr);
    while (g_shown.size() > 4) g_shown.takeFirst()->close();
    arrange();
    clickThrough(this, false);
    show();
    Motion::popIn(this);
    Access::announce(this, m_said);
    m_timer.start(7000);
}

void Notice::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(Theme::BORDER, 1));
    p.setBrush(Theme::PANEL_2);
    const double r = Theme::R_FLOAT * qMin(1.6, Theme::corners());
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), r, r);
}

void Notice::mouseReleaseEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton || !rect().contains(e->position().toPoint())) return;
    emit clicked();
    close();
}

void Notice::enterEvent(QEnterEvent *) { m_timer.stop(); }
void Notice::leaveEvent(QEvent *) { m_timer.start(4000); }

void Notice::closeEvent(QCloseEvent *e) {
    g_shown.removeAll(this);
    g_waiting.removeAll(this);
    arrange();
    FloatFrame::closeEvent(e);
}

// ------------------------------------------------------------------------------------------------ RecordHud
RecordHud::RecordHud(Engine *e, Recorder *r) : FloatFrame(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus), m_e(e), m_rec(r) {
    setObjectName(QStringLiteral("hud"));
    setAttribute(Qt::WA_StyledBackground);
    setProperty("stay", true);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(16, 8, 8, 8);
    l->setSpacing(10);
    m_dot = new QLabel(Theme::glyph(QStringLiteral("record")));
    m_dot->setFont(Theme::iconFont(16));
    m_dot->setStyleSheet(QStringLiteral("color: ") + Theme::PLAYHEAD.name());
    m_text = new QLabel;
    m_text->setMinimumWidth(220);
    m_text->setProperty("timecode", true);
    m_text->setFont(Theme::figures(13));
    m_stop = new QPushButton(QStringLiteral("Stop"));
    m_stop->setProperty("accent", true);
    m_stop->setFocusPolicy(Qt::NoFocus);
    l->addWidget(m_dot);
    l->addWidget(m_text, 1);
    l->addWidget(m_stop);
    connect(m_stop, &QPushButton::clicked, this, &RecordHud::stop);
    connect(&m_timer, &QTimer::timeout, this, &RecordHud::tick);
}

void RecordHud::begin(const RecordOptions &o) {
    if (busy()) return;
    if (m_e->blocked()) {
        emit m_e->showRequested({{"kind", "osd"}, {"text", QStringLiteral("%1 is running: macros are off").arg(m_e->blockedBy())}, {"ms", 2500}});
        emit cancelled();
        return;
    }
    m_o = o;
    m_left = o.countdown;
    m_stop->setText(m_left > 0 ? QStringLiteral("Cancel") : QStringLiteral("Stop"));
    adjustSize();
    const QScreen *s = QGuiApplication::screenAt(QCursor::pos());
    const QRect r = (s ? s : QGuiApplication::primaryScreen())->availableGeometry();
    resize(360, height());
    const QString where = m_e->library()->setting(QStringLiteral("recPos")).toString();
    move(where.endsWith(QLatin1String("left")) ? r.left() + 14 : where.endsWith(QLatin1String("right")) ? r.right() - width() - 14 : r.center().x() - width() / 2, where.startsWith(QLatin1String("bottom")) ? r.bottom() - height() - 14 : r.top() + 14);
    clickThrough(this, false);
    show();
    if (m_left > 0) {
        m_text->setText(QStringLiteral("Recording in %1…").arg(m_left));
        m_timer.start(1000);
    } else {
        m_rec->start(m_o);  // only now is anything listened to
        m_timer.start(100);
    }
}

void RecordHud::tick() {
    if (m_left > 0) {
        if (--m_left > 0) {
            m_text->setText(QStringLiteral("Recording in %1…").arg(m_left));
            return;
        }
        m_stop->setText(QStringLiteral("Stop"));
        m_rec->start(m_o);
        m_timer.start(100);
    }
    const qint64 t = m_rec->elapsedMs();
    m_text->setText(QStringLiteral("%1:%2.%3   %4 presses").arg(t / 60000, 2, 10, QLatin1Char('0')).arg(t / 1000 % 60, 2, 10, QLatin1Char('0')).arg(t / 100 % 10).arg(m_rec->count()));
    m_dot->setVisible(true);
    m_dot->setStyleSheet(t / 500 % 2 ? QStringLiteral("color: ") + Theme::hex("#7a2a24") : QStringLiteral("color: ") + Theme::PLAYHEAD.name());
}

void RecordHud::stop() {
    m_timer.stop();
    hide();
    if (m_left > 0 || !m_rec->active()) {
        m_left = 0;
        emit cancelled();
        return;
    }
    emit finished(m_rec->stop());
}

void RecordHud::cancel() {
    m_timer.stop();
    hide();
    m_left = 0;
    if (m_rec->active()) m_rec->stop();
    emit cancelled();
}

// --------------------------------------------------------------------------------------------- RecordDialog
RecordDialog::RecordDialog(const RecordOptions &o, QWidget *parent, Engine *e) : QDialog(parent) {
    setWindowTitle(QStringLiteral("Recording options"));
    setMinimumWidth(430);
    auto *l = new QVBoxLayout(this);
    l->setSpacing(12);
    auto *g1 = new QGroupBox(QStringLiteral("What"));
    auto *v1 = new QVBoxLayout(g1);
    m_keys = new QCheckBox(QStringLiteral("Keyboard"));
    m_mouse = new QCheckBox(QStringLiteral("Mouse buttons and wheel"));
    m_keys->setChecked(o.keyboard);
    m_mouse->setChecked(o.mouse);
    v1->addWidget(m_keys);
    v1->addWidget(m_mouse);
    auto *f1 = new QFormLayout;
    m_moves = new QComboBox;
    m_moves->addItems({QStringLiteral("Not recorded"), QStringLiteral("Where each click happens"), QStringLiteral("The whole path"), QStringLiteral("Raw movement (for games)")});
    m_moves->setCurrentIndex(int(o.moves));
    f1->addRow(QStringLiteral("Mouse movement"), m_moves);
    m_origin = new QComboBox;
    m_origin->addItems({QStringLiteral("The screen"), QStringLiteral("The window in front")});
    m_origin->setCurrentIndex(o.window ? 1 : 0);
    f1->addRow(QStringLiteral("Positions measured from"), m_origin);
    v1->addLayout(f1);
    l->addWidget(g1);
    auto *gd = new QGroupBox(QStringLiteral("Only from these devices (none ticked: from all)"));
    auto *vd = new QVBoxLayout(gd);
    m_devices = new QListWidget;
    m_devices->setAccessibleName(QStringLiteral("Only from these devices"));
    const QVector<Device> here = e ? e->devices().list() : QVector<Device>();
    QVector<Device> all = e ? e->knownDevices() : here;
    all.append(Device::software());
    for (const QString &id : o.devices) {  // one that isn't known any more
        bool have = false;
        for (const Device &d : std::as_const(all)) have |= d.is(id);
        if (have) continue;
        Device d;
        d.id = d.unit = d.name = id;
        d.kind = Device::kindOf(id);
        all.append(d);
    }
    for (const Device &d : std::as_const(all)) {
        if (d.kind == Device::Pad) continue;  // what a controller does can't be recorded
        int twins = 0;
        for (const Device &x : here) twins += x.id == d.id;
        const bool on = o.devices.contains(d.id) || o.devices.contains(d.unit);
        if (!on && !here.contains(d) && d.kind != Device::Software) continue;
        auto *i = new QListWidgetItem(Theme::icon(Device::icon(d.kind), 14), d.name + (here.contains(d) || d.kind == Device::Software ? QString() : QStringLiteral("  (not connected)")), m_devices);
        i->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        i->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        i->setData(Qt::UserRole, twins > 1 ? d.unit : d.id);
    }
    m_devices->setFixedHeight(qBound(60, 8 + 30 * m_devices->count(), 160));
    vd->addWidget(m_devices);
    l->addWidget(gd);
    auto *g2 = new QGroupBox(QStringLiteral("Time"));
    auto *f2 = new QFormLayout(g2);
    m_delays = new QComboBox;
    m_delays->addItems({QStringLiteral("As it happened"), QStringLiteral("The same everywhere"), QStringLiteral("No delays")});
    m_delays->setCurrentIndex(int(o.delays));
    f2->addRow(QStringLiteral("Delays"), m_delays);
    Param ms;
    ms.min = 0, ms.max = 600000;
    m_fixed = new NumField(ms);
    m_fixed->setValue(o.fixedMs);
    m_fixedRow = m_fixed;
    f2->addRow(QStringLiteral("Delay in ms"), m_fixed);
    m_frames = new QCheckBox(QStringLiteral("New macros are timed in frames, at the game's frame rate"));
    m_frames->setToolTip(QStringLiteral("Of the game in front, if it was scanned; else 60 a second. Recording into a macro uses that macro's timing"));
    m_frames->setChecked(o.frames);
    f2->addRow(m_frames);
    ms.max = 60;
    m_count = new NumField(ms);
    m_count->setValue(o.countdown);
    f2->addRow(QStringLiteral("Countdown in seconds"), m_count);
    l->addWidget(g2);
    auto *g3 = new QGroupBox(QStringLiteral("Afterwards"));
    auto *v3 = new QVBoxLayout(g3);
    m_simplify = new QCheckBox(QStringLiteral("Combine press and release into one action"));
    m_text = new QCheckBox(QStringLiteral("Turn typing into text"));
    m_names = new QCheckBox(QStringLiteral("Click buttons and links by their name, wherever they are"));
    m_names->setToolTip(QStringLiteral("Where Windows can tell what was clicked. Anything else stays a click on its place"));
    m_simplify->setChecked(o.simplify);
    m_text->setChecked(o.text);
    m_names->setChecked(o.names);
    v3->addWidget(m_simplify);
    v3->addWidget(m_text);
    v3->addWidget(m_names);
    l->addWidget(g3);
    l->addWidget(Theme::dim(QStringLiteral("Everything you type while recording ends up in the macro, passwords too."), true));
    auto *b = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    l->addWidget(b);
    connect(b, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(b, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto upd = [this] {
        m_fixed->setEnabled(m_delays->currentIndex() == 1);
        m_origin->setEnabled(m_moves->currentIndex() == 1 || m_moves->currentIndex() == 2);
        m_text->setEnabled(m_simplify->isChecked());
        m_names->setEnabled(m_simplify->isChecked() && m_mouse->isChecked());
    };
    connect(m_delays, &QComboBox::currentIndexChanged, this, upd);
    connect(m_moves, &QComboBox::currentIndexChanged, this, upd);
    connect(m_simplify, &QCheckBox::toggled, this, upd);
    connect(m_mouse, &QCheckBox::toggled, this, upd);
    upd();
}

RecordOptions RecordDialog::options() const {
    RecordOptions o;
    o.delays = RecordOptions::Delays(m_delays->currentIndex());
    o.moves = RecordOptions::Moves(m_moves->currentIndex());
    o.window = m_origin->currentIndex() == 1;
    o.fixedMs = m_fixed->value().toInt(50);
    o.countdown = m_count->value().toInt(3);
    o.simplify = m_simplify->isChecked();
    o.text = m_text->isChecked() && o.simplify;
    o.names = m_names->isChecked() && o.simplify;
    o.keyboard = m_keys->isChecked();
    o.mouse = m_mouse->isChecked();
    o.frames = m_frames->isChecked();
    for (int i = 0; i < m_devices->count(); ++i)
        if (m_devices->item(i)->checkState() == Qt::Checked) o.devices << m_devices->item(i)->data(Qt::UserRole).toString();
    return o;
}

// --------------------------------------------------------------------------------------------------- answer
void answer(const std::shared_ptr<AskRequest> &r, QWidget *parent) {
    if (answerMore(r, parent)) return;
    auto *d = new QDialog(parent, Qt::Dialog | Qt::WindowStaysOnTopHint);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setMinimumWidth(360);
    const QJsonObject &w = r->what;
    const QString kind = w.value("kind").toString(), title = w.value("title").toString();
    auto *l = new QVBoxLayout(d);
    l->setSpacing(12);
    auto *buttons = new QDialogButtonBox;
    auto done = [r, d](const QVariant &v) {
        r->reply = v;
        r->done.set();
        d->close();
    };
    if (kind == QLatin1String("message")) {
        d->setWindowTitle(title);
        auto *t = new QLabel(w.value("text").toString());
        t->setWordWrap(true);
        t->setTextInteractionFlags(Qt::TextSelectableByMouse);
        l->addWidget(t);
        const QString b = w.value("buttons").toString();
        const QStringList names = b == QLatin1String("yesno") ? QStringList{QStringLiteral("Yes"), QStringLiteral("No")} : b == QLatin1String("okcancel") ? QStringList{QStringLiteral("OK"), QStringLiteral("Cancel")} : QStringList{QStringLiteral("OK")};
        for (int i = 0; i < names.size(); ++i) {
            auto *p = buttons->addButton(names[i], i ? QDialogButtonBox::RejectRole : QDialogButtonBox::AcceptRole);
            if (!i) p->setDefault(true);
            QObject::connect(p, &QPushButton::clicked, d, [done, n = names[i].toLower()] { done(n); });
        }
        QObject::connect(d, &QDialog::rejected, d, [r, names] {
            if (r->done.isSet()) return;
            r->reply = names.last().toLower();
            r->done.set();
        });
        l->addWidget(buttons);
    } else {
        d->setWindowTitle(w.value("macro").toString().isEmpty() ? QStringLiteral("Keyrondo") : w.value("macro").toString());
        auto *t = new QLabel(title);
        t->setWordWrap(true);
        l->addWidget(t);
        auto *ok = buttons->addButton(QStringLiteral("OK"), QDialogButtonBox::AcceptRole);
        buttons->addButton(QStringLiteral("Cancel"), QDialogButtonBox::RejectRole);
        ok->setDefault(true);
        if (kind == QLatin1String("choice")) {
            auto *list = new QListWidget;
            for (const QString &s : w.value("items").toString().split(QLatin1Char('\n'), Qt::SkipEmptyParts)) list->addItem(s.trimmed());
            list->setCurrentRow(0);
            l->addWidget(list);
            QObject::connect(list, &QListWidget::itemDoubleClicked, d, [done](QListWidgetItem *i) { done(i->text()); });
            QObject::connect(buttons, &QDialogButtonBox::accepted, d, [done, list] { done(list->currentItem() ? QVariant(list->currentItem()->text()) : QVariant()); });
        } else {
            auto *e = new QLineEdit(w.value("def").toString());
            if (w.value("hidden").toBool()) e->setEchoMode(QLineEdit::Password);
            e->selectAll();
            l->addWidget(e);
            QObject::connect(buttons, &QDialogButtonBox::accepted, d, [done, e] { done(e->text()); });
        }
        QObject::connect(buttons, &QDialogButtonBox::rejected, d, &QDialog::reject);
        QObject::connect(d, &QDialog::rejected, d, [r] { r->done.set(); });
        l->addWidget(buttons);
    }
    auto *poll = new QTimer(d);  // the macro was stopped meanwhile
    QObject::connect(poll, &QTimer::timeout, d, [r, d] {
        if (r->cancelled) d->close();
    });
    poll->start(200);
    QObject::connect(d, &QObject::destroyed, [r] { r->done.set(); });
    d->show();
    d->raise();
    Win::activate(Win::Hwnd(d->winId()));
}
