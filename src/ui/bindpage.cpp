#include <QKeyEvent>
#include <cmath>
#include "ui/bindpage.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QSplitter>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

#include "engine/engine.h"
#include "engine/winutil.h"
#include "ui/access.h"
#include "ui/theme.h"

// -------------------------------------------------------------------------------------------- KeyboardView
KeyboardView::KeyboardView(QWidget *parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(QStringLiteral("Keyboard and mouse: the arrow keys go from key to key"));
    setMouseTracking(true);
    QSizePolicy sp(QSizePolicy::Expanding, QSizePolicy::Preferred);
    sp.setHeightForWidth(true);
    setSizePolicy(sp);
    auto add = [this](const char *name, double x, double y, double w = 1, double h = 1) {
        const Keys::Code c = Keys::fromName(QString::fromLatin1(name));
        if (c) m_keys.append({c, QRectF(x, y, w, h)});
    };
    auto run = [&](double x, double y, std::initializer_list<const char *> names) {
        for (const char *n : names) add(n, x++, y);
    };
    // ---- a full keyboard: 15 wide, then the navigation block, then the numpad
    add("Esc", 0, 0);
    run(2, 0, {"F1", "F2", "F3", "F4"});
    run(6.5, 0, {"F5", "F6", "F7", "F8"});
    run(11, 0, {"F9", "F10", "F11", "F12"});
    run(15.25, 0, {"PrintScreen", "ScrollLock", "Pause"});
    run(0, 1.25, {"Backtick", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "Minus", "Equals"});
    add("Backspace", 13, 1.25, 2);
    add("Tab", 0, 2.25, 1.5);
    run(1.5, 2.25, {"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "LBracket", "RBracket"});
    add("Backslash", 13.5, 2.25, 1.5);
    add("CapsLock", 0, 3.25, 1.75);
    run(1.75, 3.25, {"A", "S", "D", "F", "G", "H", "J", "K", "L", "Semicolon", "Quote"});
    add("Enter", 12.75, 3.25, 2.25);
    add("LShift", 0, 4.25, 2.25);
    run(2.25, 4.25, {"Z", "X", "C", "V", "B", "N", "M", "Comma", "Period", "Slash"});
    add("RShift", 12.25, 4.25, 2.75);
    add("LCtrl", 0, 5.25, 1.25), add("LWin", 1.25, 5.25, 1.25), add("LAlt", 2.5, 5.25, 1.25);
    add("Space", 3.75, 5.25, 6.25);
    add("RAlt", 10, 5.25, 1.25), add("RWin", 11.25, 5.25, 1.25), add("Menu", 12.5, 5.25, 1.25), add("RCtrl", 13.75, 5.25, 1.25);
    run(15.25, 1.25, {"Insert", "Home", "PageUp"});
    run(15.25, 2.25, {"Delete", "End", "PageDown"});
    add("Up", 16.25, 4.25);
    run(15.25, 5.25, {"Left", "Down", "Right"});
    run(18.5, 1.25, {"NumLock", "NumDivide", "NumMultiply", "NumMinus"});
    run(18.5, 2.25, {"Num7", "Num8", "Num9"});
    add("NumPlus", 21.5, 2.25, 1, 2);
    run(18.5, 3.25, {"Num4", "Num5", "Num6"});
    run(18.5, 4.25, {"Num1", "Num2", "Num3"});
    add("NumEnter", 21.5, 4.25, 1, 2);
    add("Num0", 18.5, 5.25, 2);
    add("NumDot", 20.5, 5.25);
    run(18.5, 0, {"MediaPrev", "MediaPlay", "MediaNext", "VolumeMute"});
    // ---- extra keys and the mouse, underneath
    run(0, 6.6, {"F13", "F14", "F15", "F16", "F17", "F18", "F19", "F20", "F21", "F22", "F23", "F24"});
    run(12.5, 6.6, {"VolumeDown", "VolumeUp"});
    add("LButton", 23.1, 0.35, 1.15, 1.6), add("MButton", 24.3, 0.5, 0.9, 1.2), add("RButton", 25.25, 0.35, 1.15, 1.6);
    add("WheelUp", 24.25, 2.1, 1, 0.6), add("WheelDown", 24.25, 3.4, 1, 0.6), add("WheelLeft", 23.25, 2.75, 0.95, 0.6), add("WheelRight", 25.3, 2.75, 0.95, 0.6);
    add("XButton2", 22.95, 4.15, 1.45, 0.8), add("XButton1", 22.95, 5.0, 1.45, 0.8);
    m_mouse = QRectF(22.9, 0, 3.7, 6.25);
    m_w = 26.7, m_h = 7.7;
}

QRectF KeyboardView::rectOf(const Key &k) const {
    const double u = qMin((width() - 16) / m_w, (height() - 12) / m_h);
    const double ox = (width() - u * m_w) / 2, oy = qMax(6.0, (height() - u * m_h) / 2);
    return QRectF(ox + k.r.x() * u, oy + k.r.y() * u, k.r.width() * u, k.r.height() * u).adjusted(1.5, 1.5, -1.5, -1.5);
}

QPointF KeyboardView::centreOf(Keys::Code c) const {
    for (const Key &k : m_keys)
        if (k.code == c) return rectOf(k).center();
    return {};
}

int KeyboardView::at(QPointF p) const {
    for (int i = 0; i < m_keys.size(); ++i)
        if (rectOf(m_keys[i]).contains(p)) return i;
    return -1;
}

void KeyboardView::setMap(const QMap<Keys::Code, Function> &own, const QMap<Keys::Code, Function> &base, const Library *lib) {
    m_own = own;
    m_base = base;
    m_lib = lib;
    update();
}

void KeyboardView::setSelected(Keys::Code c) {
    m_sel = c;
    update();
}

void KeyboardView::setChecking(bool on) {
    m_checking = on;
    setAccessibleName(on ? QStringLiteral("Keyboard and mouse: what is pressed") : QStringLiteral("Keyboard and mouse: the arrow keys go from key to key"));
}

void KeyboardView::setPressed(Keys::Code c, bool down) {
    if (down) m_pressed.insert(c);
    else m_pressed.remove(c);
    update();
}

void KeyboardView::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const double u = qMin((width() - 16) / m_w, (height() - 12) / m_h);
    // the mouse's outline
    p.setPen(QPen(Theme::tone(0x2f, 0x2f, 0x34), 1.5));
    p.setBrush(Theme::tone(0x19, 0x19, 0x1c));
    p.drawRoundedRect(rectOf({0, m_mouse}), u * 1.7, u * 1.7);
    QFont cap(QStringLiteral("Segoe UI")), fn(QStringLiteral("Segoe UI"));
    cap.setPixelSize(qBound(7, int(u * 0.28), 14));
    cap.setWeight(QFont::DemiBold);
    fn.setPixelSize(qBound(8, int(u * 0.22), 11));
    for (int i = 0; i < m_keys.size(); ++i) {
        const Key &k = m_keys[i];
        const QRectF r = rectOf(k);
        const bool own = !m_own.value(k.code).kind.isEmpty();
        const bool through = !own && !m_base.value(k.code).kind.isEmpty();
        const Function f = own ? m_own.value(k.code) : through ? m_base.value(k.code) : Function();
        const bool off = f.kind == QLatin1String("disable");
        QColor bg = Theme::PANEL_2;
        if (own) bg = off ? Theme::tone(0x2a, 0x1a, 0x1a) : Theme::tone(0x4a, 0x2e, 0x20);
        else if (through) bg = Theme::tone(0x2c, 0x27, 0x25);
        const bool seen = m_checking && m_seen.contains(k.code);
        if (seen) bg = Theme::SELECTED;
        if (i == m_hover) bg = bg.lighter(125);
        const auto mark = m_marks.constFind(k.code);
        const bool marked = mark != m_marks.cend();
        if (marked) {
            const QColor c = mark->c;
            bg = QColor((bg.red() * 5 + c.red() * 4) / 9, (bg.green() * 5 + c.green() * 4) / 9, (bg.blue() * 5 + c.blue() * 4) / 9);
            if (i == m_hover) bg = bg.lighter(120);
        }
        if (m_pressed.contains(k.code)) bg = Theme::ACCENT;
        p.setPen(QPen(marked ? mark->c : k.code == m_sel ? Theme::ACCENT : seen ? Theme::GOOD : own ? Theme::tone(0x8a, 0x4c, 0x2c) : Theme::tone(0x36, 0x36, 0x3c),
                      marked || k.code == m_sel ? 2 : 1));
        p.setBrush(bg);
        p.drawRoundedRect(r, u * 0.13, u * 0.13);
        if (marked && !mark->tag.isEmpty() && r.width() > 14) {
            QFont tf(QStringLiteral("Segoe UI"));
            tf.setPixelSize(qBound(7, int(u * 0.2), 11));
            tf.setWeight(QFont::Bold);
            p.setFont(tf);
            p.setPen(Theme::TEXT);
            p.drawText(r.adjusted(2, 1, -3, 0), Qt::AlignRight | Qt::AlignTop, mark->tag);
        }
        const QString label = Keys::label(k.code);
        const QString sum = f.kind.isEmpty() ? QString() : functionDefs().summary(f.kind, f.p, m_lib);
        p.setFont(cap);
        p.setPen(m_pressed.contains(k.code) ? Theme::tone(0x14, 0x14, 0x14) : own ? Theme::tone(0xff, 0xd9, 0xc6) : marked ? Theme::TEXT : Theme::TEXT_DIM);
        const bool two = !sum.isEmpty() && r.height() > 26;
        p.drawText(r.adjusted(2, two ? r.height() * 0.1 : 0, -2, two ? -r.height() * 0.45 : 0), Qt::AlignCenter, QFontMetricsF(cap).elidedText(label, Qt::ElideNone, r.width()));
        if (two) {
            p.setFont(fn);
            p.setPen(through ? Theme::TEXT_DIM : off ? Theme::ERROR_ : Theme::ACCENT);
            p.drawText(r.adjusted(2, r.height() * 0.5, -2, -2), Qt::AlignHCenter | Qt::AlignTop, QFontMetricsF(fn).elidedText(sum, Qt::ElideRight, r.width() - 2));
        }
    }
}

void KeyboardView::mousePressEvent(QMouseEvent *e) {
    if (m_checking) return;
    const int i = at(e->position());
    if (i >= 0) emit picked(m_keys[i].code);
}

// The arrow keys go from key to key.
void KeyboardView::keyPressEvent(QKeyEvent *e) {
    if (m_grab) return e->accept();
    const QPointF dir = e->key() == Qt::Key_Left ? QPointF(-1, 0) : e->key() == Qt::Key_Right ? QPointF(1, 0) : e->key() == Qt::Key_Up ? QPointF(0, -1) : e->key() == Qt::Key_Down ? QPointF(0, 1) : QPointF();
    if (dir.isNull() || m_keys.isEmpty()) return QWidget::keyPressEvent(e);
    int at = -1;
    for (int i = 0; i < m_keys.size(); ++i)
        if (m_keys[i].code == m_sel) at = i;
    int best = at < 0 ? 0 : -1;
    double least = 1e9;
    for (int i = 0; at >= 0 && i < m_keys.size(); ++i) {
        const QPointF d = m_keys[i].r.center() - m_keys[at].r.center();
        const double along = d.x() * dir.x() + d.y() * dir.y(), off = std::abs(d.x() * dir.y() + d.y() * dir.x());
        if (i == at || along < 0.3) continue;
        if (const double score = along + 2.5 * off; score < least) {
            least = score;
            best = i;
        }
    }
    if (best < 0) return;
    const Keys::Code c = m_keys[best].code;
    if (m_checking) {
        setSelected(c);
        const QString t = m_tip ? m_tip(c) : Keys::name(c);
        setAccessibleDescription(t);
        Access::announce(this, t);
        return;
    }
    emit picked(c);
    const Function f = !m_own.value(c).kind.isEmpty() ? m_own.value(c) : m_base.value(c);
    const QString t = f.kind.isEmpty() ? Keys::name(c) : QStringLiteral("%1: %2").arg(Keys::name(c), functionDefs().summary(f.kind, f.p, m_lib));
    setAccessibleDescription(t);
    Access::announce(this, t);
}

void KeyboardView::mouseMoveEvent(QMouseEvent *e) {
    const int i = at(e->position());
    if (i == m_hover) return;
    m_hover = i;
    setCursor(i >= 0 && !m_checking ? Qt::PointingHandCursor : Qt::ArrowCursor);
    update();
}

void KeyboardView::leaveEvent(QEvent *) {
    m_hover = -1;
    update();
}

bool KeyboardView::event(QEvent *e) {
    if (e->type() == QEvent::ToolTip) {
        auto *h = static_cast<QHelpEvent *>(e);
        const int i = at(h->pos());
        if (i < 0) QToolTip::hideText();
        else if (m_tip) QToolTip::showText(h->globalPos(), m_tip(m_keys[i].code), this);
        else {
            const Keys::Code c = m_keys[i].code;
            const Function f = !m_own.value(c).kind.isEmpty() ? m_own.value(c) : m_base.value(c);
            QToolTip::showText(h->globalPos(), f.kind.isEmpty() ? Keys::name(c) : QStringLiteral("%1: %2").arg(Keys::name(c), functionDefs().summary(f.kind, f.p, m_lib)), this);
        }
        return true;
    }
    return QWidget::event(e);
}

// ------------------------------------------------------------------------------------------------- BindPage
BindPage::BindPage(FormContext *c, QWidget *parent) : QWidget(parent), m_c(c) {
    auto *lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    auto *split = new QSplitter(Qt::Horizontal);
    lay->addWidget(split);

    // ---- profiles
    auto *side = new QWidget;
    side->setObjectName(QStringLiteral("browserSide"));
    side->setAttribute(Qt::WA_StyledBackground);
    auto *sl = new QVBoxLayout(side);
    sl->setContentsMargins(8, 6, 8, 10);
    sl->setSpacing(8);
    sl->addWidget(Theme::panelTitle(QStringLiteral("Profiles")));
    m_profiles = new QListWidget;
    m_profiles->setStyleSheet(QStringLiteral("background: transparent;"));
    m_profiles->setContextMenuPolicy(Qt::CustomContextMenu);
    sl->addWidget(m_profiles, 1);
    auto *add = new QPushButton(QStringLiteral("New profile…"));
    auto *edit = new QPushButton(QStringLiteral("Linked programs…"));
    for (auto *b : {add, edit}) {
        b->setFocusPolicy(Qt::TabFocus);
        sl->addWidget(b);
    }
    split->addWidget(side);

    // ---- keyboard
    auto *mid = new QWidget;
    auto *ml = new QVBoxLayout(mid);
    ml->setContentsMargins(12, 10, 8, 0);
    ml->setSpacing(6);
    auto *head = new QHBoxLayout;
    m_title = new QLabel;
    m_title->setObjectName(QStringLiteral("browserTitle"));
    m_apps = Theme::dim({});
    head->addWidget(m_title);
    head->addWidget(m_apps);
    head->addStretch(1);
    ml->addLayout(head);
    auto *lr = new QHBoxLayout;
    m_layers = new QTabBar;
    m_layers->setObjectName(QStringLiteral("innerTabs"));
    m_layers->setDrawBase(false);
    m_layers->setExpanding(false);
    auto *addLayer = Theme::iconButton(QStringLiteral("add"), QStringLiteral("Add a layer"), 13);
    lr->addWidget(m_layers);
    lr->addWidget(addLayer);
    lr->addStretch(1);
    m_layerHint = Theme::dim({});
    lr->addWidget(m_layerHint);
    ml->addLayout(lr);
    m_view = new KeyboardView;
    ml->addWidget(m_view);
    ml->addWidget(Theme::panelTitle(QStringLiteral("Changed keys")));
    m_list = new QListWidget;
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    ml->addWidget(m_list, 1);
    split->addWidget(mid);

    // ---- function
    auto *right = new QWidget;
    right->setObjectName(QStringLiteral("inspector"));
    right->setAttribute(Qt::WA_StyledBackground);
    right->setMinimumWidth(270);
    auto *rl = new QVBoxLayout(right);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->addWidget(Theme::panelTitle(QStringLiteral("Key")));
    m_empty = Theme::dim(QStringLiteral("Click a key, a mouse button or a wheel direction to change what it does."), true);
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setContentsMargins(20, 20, 20, 20);
    rl->addWidget(m_empty);
    m_funcBox = new QWidget;
    m_funcBox->setObjectName(QStringLiteral("scrollBody"));
    auto *fl = new QVBoxLayout(m_funcBox);
    fl->setContentsMargins(14, 2, 14, 14);
    fl->setSpacing(10);
    m_keyName = new QLabel;
    Theme::type(m_keyName, Theme::Type::Title);
    fl->addWidget(m_keyName);
    m_func = new KindForm(c, functionDefs(), false, QStringLiteral("Default"));
    fl->addWidget(m_func);
    m_clear = new QPushButton(QStringLiteral("Back to default"));
    fl->addWidget(m_clear);
    fl->addStretch(1);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(m_funcBox);
    rl->addWidget(scroll, 1);
    split->addWidget(right);
    split->setStretchFactor(1, 1);
    split->setSizes({220, 860, 310});

    connect(m_profiles, &QListWidget::currentRowChanged, this, [this](int i) {
        if (m_busy || i < 0 || i >= m_c->lib->profiles.size()) return;
        m_profileId = m_c->lib->profiles[i].id;
        m_c->profileId = m_profileId;
        refresh();
    });
    connect(m_profiles, &QListWidget::itemDoubleClicked, this, &BindPage::editProfile);
    connect(m_profiles, &QWidget::customContextMenuRequested, this, &BindPage::profileMenu);
    connect(add, &QPushButton::clicked, this, [this] {
        const QString n = QInputDialog::getText(this, QStringLiteral("New profile"), QStringLiteral("Name")).trimmed();
        if (n.isEmpty()) return;
        Profile p;
        p.id = newId();
        p.name = n;
        p.layers = {Layer{QStringLiteral("Base"), {}}, Layer{QStringLiteral("Layer 1"), {}}};
        m_c->lib->profiles.append(p);
        m_profileId = m_c->profileId = p.id;
        m_c->lib->touch();
        refresh();
        editProfile();
    });
    connect(edit, &QPushButton::clicked, this, &BindPage::editProfile);
    connect(addLayer, &QToolButton::clicked, this, [this] {
        Profile *p = profile();
        if (!p) return;
        p->layers.append(Layer{QStringLiteral("Layer %1").arg(p->layers.size()), {}});
        m_c->lib->touch();
        refresh();
        m_layers->setCurrentIndex(m_layers->count() - 1);
    });
    connect(m_layers, &QTabBar::currentChanged, this, [this] {
        if (!m_busy) refresh();
    });
    connect(m_layers, &QTabBar::tabBarDoubleClicked, this, [this](int i) {
        Profile *p = profile();
        if (!p || i < 0 || i >= p->layers.size()) return;
        const QString n = QInputDialog::getText(this, QStringLiteral("Layer"), QStringLiteral("Name"), QLineEdit::Normal, p->layers[i].name).trimmed();
        if (n.isEmpty()) return;
        p->layers[i].name = n;
        m_c->lib->touch();
        refresh();
    });
    m_layers->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_layers, &QWidget::customContextMenuRequested, this, [this](const QPoint &pt) {
        const int i = m_layers->tabAt(pt);
        Profile *p = profile();
        if (!p || i < 1) return;
        QMenu menu;
        menu.addAction(QStringLiteral("Remove this layer"), this, [this, p, i] {
            if (!p->layers[i].map.isEmpty() && QMessageBox::question(this, QStringLiteral("Layer"), QStringLiteral("Remove “%1” and its %2 keys?").arg(p->layers[i].name).arg(p->layers[i].map.size())) != QMessageBox::Yes) return;
            p->layers.removeAt(i);
            m_c->lib->touch();
            refresh();
        });
        menu.exec(m_layers->mapToGlobal(pt));
    });
    connect(m_view, &KeyboardView::picked, this, &BindPage::pick);
    connect(m_func, &KindForm::changed, this, &BindPage::store);
    connect(m_clear, &QPushButton::clicked, this, [this] {
        m_func->setValue({}, {});
        store();
    });
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *i) { pick(i->data(Qt::UserRole).toUInt()); });
    connect(m_list, &QWidget::customContextMenuRequested, this, [this](const QPoint &pt) {
        QListWidgetItem *i = m_list->itemAt(pt);
        if (!i) return;
        QMenu menu;
        menu.addAction(QStringLiteral("Back to default"), this, [this, c = Keys::Code(i->data(Qt::UserRole).toUInt())] {
            if (Layer *l = layer()) l->map.remove(c);
            m_c->lib->touch();
            refresh();
        });
        menu.exec(m_list->viewport()->mapToGlobal(pt));
    });
    connect(c->engine, &Engine::stateChanged, this, &BindPage::refresh, Qt::QueuedConnection);
    m_profileId = c->lib->profiles.first().id;
    c->profileId = m_profileId;
    refresh();
}

Profile *BindPage::profile() const { return m_c->lib->profile(m_profileId); }

Layer *BindPage::layer() const {
    Profile *p = profile();
    const int i = m_layers->currentIndex();
    return p && i >= 0 && i < p->layers.size() ? &p->layers[i] : nullptr;
}

void BindPage::refresh() {
    if (m_busy) return;
    m_busy = true;
    if (!profile()) m_profileId = m_c->profileId = m_c->lib->profiles.first().id;
    m_profiles->clear();
    const QString active = m_c->engine->profileId();
    for (const Profile &p : std::as_const(m_c->lib->profiles)) {
        auto *i = new QListWidgetItem(Theme::icon(QStringLiteral("profile"), 14, p.id == active ? Theme::ACCENT : Theme::TEXT_DIM), p.name + (p.id == active ? QStringLiteral("   (active)") : QString()), m_profiles);
        if (!p.on) i->setForeground(Theme::TEXT_DIM);
        if (p.id == m_profileId) m_profiles->setCurrentItem(i);
    }
    Profile *p = profile();
    m_title->setText(p->name);
    const bool first = p->id == m_c->lib->profiles.first().id;
    m_apps->setText(first ? QStringLiteral("whenever no other profile fits") : p->apps.isEmpty() && p->title.isEmpty() ? QStringLiteral("not linked to a program yet") : p->apps.join(QStringLiteral(", ")) + (p->title.isEmpty() ? QString() : QStringLiteral("  “%1”").arg(p->title)));
    const int keep = qBound(0, m_layers->currentIndex(), int(p->layers.size()) - 1);
    while (m_layers->count()) m_layers->removeTab(0);
    for (const Layer &l : p->layers) {
        int n = 0;
        for (const Function &f : l.map) n += !f.kind.isEmpty();
        m_layers->addTab(n ? QStringLiteral("%1  %2").arg(l.name).arg(n) : l.name);
    }
    m_layers->setCurrentIndex(keep);
    m_layerHint->setText(keep ? QStringLiteral("Keys without a function here keep the one from Base") : QString());
    m_view->setMap(p->layers[keep].map, keep ? p->layers[0].map : QMap<Keys::Code, Function>(), m_c->lib);
    m_view->setSelected(m_key);
    m_busy = false;
    fillTable();
    if (m_key) {
        const Function f = layer()->map.value(m_key);
        if (m_func->kind() != f.kind) m_func->setValue(f.kind, f.p);
    }
    m_empty->setVisible(!m_key);
    m_funcBox->setVisible(m_key);
}

void BindPage::fillTable() {
    m_list->clear();
    const Layer *l = layer();
    if (!l) return;
    for (auto it = l->map.begin(); it != l->map.end(); ++it) {
        if (it->kind.isEmpty()) continue;
        const Def *d = functionDefs().find(it->kind);
        auto *i = new QListWidgetItem(Theme::icon(d ? d->icon : QString(), 14, Theme::ACCENT), QStringLiteral("%1     %2     %3").arg(Keys::name(it.key()), d ? d->name : QString(), functionDefs().summary(it->kind, it->p, m_c->lib)), m_list);
        i->setData(Qt::UserRole, it.key());
    }
    if (!m_list->count()) {
        auto *i = new QListWidgetItem(QStringLiteral("Every key does what it always does."), m_list);
        i->setFlags(Qt::NoItemFlags);
        i->setForeground(Theme::TEXT_DIM);
    }
}

void BindPage::pick(Keys::Code c) {
    if (!c) return;
    m_key = c;
    m_view->setSelected(c);
    m_keyName->setText(Keys::name(c));
    const Function f = layer() ? layer()->map.value(c) : Function();
    m_func->setValue(f.kind, f.p);
    m_empty->setVisible(false);
    m_funcBox->setVisible(true);
}

void BindPage::store() {
    Layer *l = layer();
    if (!l || !m_key || m_busy) return;
    // without a left button there's no way back
    if (m_key == Keys::mouse(Keys::LButton) && m_func->kind() == QLatin1String("disable") && m_layers->currentIndex() == 0 &&
        QMessageBox::question(this, QStringLiteral("Left button"), QStringLiteral("Without the left button you can't click anything. %1 stops all bindings. Disable it?").arg(m_c->lib->setting(QStringLiteral("hkSuspend"), QStringLiteral("Ctrl+Alt+Pause")).toString())) != QMessageBox::Yes) {
        m_func->setValue({}, {});
    }
    if (m_func->kind().isEmpty()) l->map.remove(m_key);
    else l->map.insert(m_key, Function{m_func->kind(), m_func->params()});
    m_c->lib->touch();
    refresh();
}

void BindPage::editProfile() {
    Profile *p = profile();
    if (!p) return;
    QDialog d(this);
    d.setWindowTitle(p->name);
    d.setMinimumWidth(440);
    auto *l = new QVBoxLayout(&d);
    l->setSpacing(10);
    auto *f = new QFormLayout;
    auto *name = new QLineEdit(p->name);
    f->addRow(QStringLiteral("Name"), name);
    l->addLayout(f);
    l->addWidget(Theme::dim(QStringLiteral("The profile switches on by itself while one of these programs is in front."), true));
    auto *list = new QListWidget;
    list->addItems(p->apps);
    l->addWidget(list);
    auto *r = new QHBoxLayout;
    auto *open = new QPushButton(QStringLiteral("Add an open program"));
    auto *typeIt = new QPushButton(QStringLiteral("Add by name…"));
    auto *del = new QPushButton(QStringLiteral("Remove"));
    for (auto *b : {open, typeIt, del}) r->addWidget(b);
    l->addLayout(r);
    auto *title = new QLineEdit(p->title);
    title->setPlaceholderText(QStringLiteral("Any"));
    auto *f2 = new QFormLayout;
    f2->addRow(QStringLiteral("Only if its title contains"), title);
    l->addLayout(f2);
    auto *on = new QCheckBox(QStringLiteral("Switch to it by itself"));
    on->setChecked(p->on);
    l->addWidget(on);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    l->addWidget(b);
    connect(open, &QPushButton::clicked, &d, [open, list] {
        QMenu m;
        QStringList seen;
        for (const auto &w : Win::list())
            if (!seen.contains(w.exe)) {
                seen << w.exe;
                m.addAction(w.exe + QStringLiteral("    ") + w.title.left(40), list, [list, e = w.exe] { list->addItem(e); });
            }
        m.exec(open->mapToGlobal(QPoint(0, open->height())));
    });
    connect(typeIt, &QPushButton::clicked, &d, [&d, list] {
        QString s = QInputDialog::getText(&d, QStringLiteral("Program"), QStringLiteral("For example game.exe")).trimmed();
        if (s.isEmpty()) return;
        if (!s.contains(QLatin1Char('.'))) s += QStringLiteral(".exe");
        list->addItem(s);
    });
    connect(del, &QPushButton::clicked, &d, [list] { delete list->currentItem(); });
    connect(b, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(b, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    if (d.exec() != QDialog::Accepted) return;
    p = profile();
    p->name = name->text().trimmed().isEmpty() ? p->name : name->text().trimmed();
    p->title = title->text().trimmed();
    p->on = on->isChecked();
    p->apps.clear();
    for (int i = 0; i < list->count(); ++i)
        if (!p->apps.contains(list->item(i)->text())) p->apps << list->item(i)->text();
    m_c->lib->touch();
    refresh();
}

void BindPage::profileMenu(const QPoint &pt) {
    Profile *p = profile();
    QMenu menu;
    const bool first = p->id == m_c->lib->profiles.first().id;
    menu.addAction(QStringLiteral("Use it now, whatever program is in front"), this, [this] { m_c->engine->forceProfile(m_profileId); });
    menu.addAction(QStringLiteral("Back to switching by program"), this, [this] { m_c->engine->forceProfile({}); })->setEnabled(!m_c->engine->forcedProfile().isEmpty());
    menu.addSeparator();
    menu.addAction(QStringLiteral("Linked programs…"), this, &BindPage::editProfile);
    menu.addAction(QStringLiteral("Duplicate"), this, [this] {
        Profile c = *profile();
        c.id = newId();
        c.name += QStringLiteral(" 2");
        c.apps.clear();
        m_c->lib->profiles.append(c);
        m_profileId = m_c->profileId = c.id;
        m_c->lib->touch();
        refresh();
    });
    auto *del = menu.addAction(QStringLiteral("Delete…"), this, [this] {
        if (QMessageBox::question(this, QStringLiteral("Delete profile"), QStringLiteral("Delete “%1”? This can't be undone.").arg(profile()->name)) != QMessageBox::Yes) return;
        const QString id = m_profileId;
        m_c->lib->profiles.removeIf([&](const Profile &x) { return x.id == id; });
        m_profileId = m_c->profileId = m_c->lib->profiles.first().id;
        m_c->lib->touch();
        refresh();
    });
    del->setEnabled(!first);
    menu.exec(m_profiles->viewport()->mapToGlobal(pt));
}
