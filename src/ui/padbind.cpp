#include "ui/padbind.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonObject>
#include <QMenu>
#include <QVBoxLayout>

#include "assist/defs.h"
#include "assist/keychoice.h"
#include "engine/engine.h"
#include "ui/assistpages.h"
#include "ui/keypick.h"
#include "ui/motion.h"
#include "ui/padview.h"
#include "ui/theme.h"

using namespace Assist::Choice;

namespace {
bool isStick(int b) { return b == Pads::LS || b == Pads::RS; }
bool isTrigger(int b) { return b == Pads::LT || b == Pads::RT; }

QString partName(Pads::Type t, int b) {
    switch (b) {
    case Pads::LS: return QStringLiteral("Left stick");
    case Pads::RS: return QStringLiteral("Right stick");
    case Pads::LT: return QStringLiteral("Left trigger (%1)").arg(Pads::label(t, b));
    case Pads::RT: return QStringLiteral("Right trigger (%1)").arg(Pads::label(t, b));
    case Pads::Up: return QStringLiteral("Cross, up");
    case Pads::Down: return QStringLiteral("Cross, down");
    case Pads::Left: return QStringLiteral("Cross, left");
    case Pads::Right: return QStringLiteral("Cross, right");
    default: {
        const QString shown = Pads::label(t, b), own = padName(b);
        return shown.isEmpty() || shown == own ? QStringLiteral("Button %1").arg(own) : QStringLiteral("Button %1 (%2)").arg(shown, own);
    }
    }
}

// The buttons a mapping can bind, in the order of the list.
const QVector<int> &bindable() {
    using namespace Pads;
    static const QVector<int> b = {A, B, X, Y, LB, RB, LT, RT, Up, Right, Down, Left, Start, Back, LS, RS, Guide, Share, Touch, Pads::P1, Pads::P2, Pads::P3, Pads::P4};
    return b;
}

QString stickText(const QString &how) {
    static const QHash<QString, QString> n = {{"wasd", "W A S D"}, {"arrows", "Arrow keys"}, {"pointer", "Pointer"}, {"wheel", "Wheel"}, {"none", "Nothing"}};
    return n.value(how, how);
}
}  // namespace

PadBind::PadBind(AssistModel *m, QWidget *parent) : QWidget(parent), m_m(m) {
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(14);
    // ---- the picture and the list under it
    auto *left = new QVBoxLayout;
    left->setSpacing(6);
    m_view = new PadView;
    m_view->setMinimumSize(420, 280);
    m_view->setAccessibleName(QStringLiteral("The controller: click a part to choose what it plays"));
    m_view->setToolTip(QStringLiteral("Click a part, or press it on the controller; then press the key it should play. Drag to turn it; a right click offers more."));
    left->addWidget(m_view, 1);
    m_list = new QTreeWidget;
    m_list->setRootIsDecorated(false);
    m_list->setHeaderLabels({QStringLiteral("On the controller"), QStringLiteral("Plays")});
    m_list->setAccessibleName(QStringLiteral("What each button plays"));
    m_list->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_list->setMaximumHeight(170);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    left->addWidget(m_list);
    auto *row = new QHBoxLayout;
    row->setSpacing(8);
    m_clear = new QPushButton(QStringLiteral("Clear all"));
    m_reset = new QPushButton(QStringLiteral("Reset"));
    m_reset->setToolTip(QStringLiteral("Back to what Keyrondo starts with"));
    m_type = new QPushButton(QStringLiteral("Type it instead"));
    m_type->setCheckable(true);
    m_type->setToolTip(QStringLiteral("The buttons as text: Button=key, apart with spaces"));
    for (QPushButton *b : {m_clear, m_reset, m_type}) row->addWidget(b);
    row->addStretch(1);
    left->addLayout(row);
    l->addLayout(left, 1);

    // ---- the part chosen
    auto *right = new QVBoxLayout;
    right->setSpacing(8);
    auto *panel = new QWidget;
    panel->setFixedWidth(270);
    panel->setLayout(right);
    m_title = new QLabel(QStringLiteral("Nothing chosen"));
    m_title->setStyleSheet(QStringLiteral("font-weight: 600;"));
    right->addWidget(m_title);
    m_what = Theme::dim({}, true);
    m_what->setWordWrap(true);
    right->addWidget(m_what);

    m_keyRow = new QWidget;
    auto *kr = new QVBoxLayout(m_keyRow);
    kr->setContentsMargins(0, 0, 0, 0);
    kr->setSpacing(6);
    kr->addWidget(Theme::dim(QStringLiteral("Plays")));
    m_keyBtn = new QPushButton;
    m_keyBtn->setAccessibleName(QStringLiteral("The key it plays: click, then press a key"));
    m_keyBtn->setToolTip(QStringLiteral("Click, then press the key"));
    kr->addWidget(m_keyBtn);
    auto *kb = new QHBoxLayout;
    m_choose = new QPushButton(QStringLiteral("Choose on the keyboard…"));
    m_none = new QPushButton(QStringLiteral("Nothing"));
    kb->addWidget(m_choose);
    kb->addWidget(m_none);
    kr->addLayout(kb);
    right->addWidget(m_keyRow);

    m_stickRow = new QWidget;
    auto *sr = new QVBoxLayout(m_stickRow);
    sr->setContentsMargins(0, 0, 0, 0);
    sr->setSpacing(6);
    sr->addWidget(Theme::dim(QStringLiteral("Moving it plays")));
    m_stick = new QComboBox;
    m_stick->setAccessibleName(QStringLiteral("What moving the stick plays"));
    for (const char *k : {"wasd", "arrows", "pointer", "wheel", "none"}) m_stick->addItem(stickText(QLatin1String(k)), QLatin1String(k));
    sr->addWidget(m_stick);
    right->addWidget(m_stickRow);

    m_triggerBox = new QWidget;
    auto *tr = new QVBoxLayout(m_triggerBox);
    tr->setContentsMargins(0, 6, 0, 0);
    tr->setSpacing(6);
    m_pointText = Theme::dim({});
    tr->addWidget(m_pointText);
    m_point = new QSlider(Qt::Horizontal);
    m_point->setRange(1, 99);
    m_point->setAccessibleName(QStringLiteral("Pressed from, percent"));
    tr->addWidget(m_point);
    tr->addWidget(Theme::dim(QStringLiteral("Second stage, at the end")));
    m_second = new KeysField(m_m->ctx(), QStringLiteral("key"), QStringLiteral("Second stage"));
    tr->addWidget(m_second);
    m_secondAtText = Theme::dim({});
    tr->addWidget(m_secondAtText);
    m_secondAt = new QSlider(Qt::Horizontal);
    m_secondAt->setRange(50, 100);
    m_secondAt->setAccessibleName(QStringLiteral("Second stage from, percent"));
    tr->addWidget(m_secondAt);
    m_triggerNote = Theme::dim(QStringLiteral("These are “Triggers” on this page: for both triggers, and turned on when changed here."), true);
    m_triggerNote->setWordWrap(true);
    tr->addWidget(m_triggerNote);
    right->addWidget(m_triggerBox);
    right->addStretch(1);
    l->addWidget(panel, 0, Qt::AlignTop);

    // ---- what's done
    connect(m_view, &PadView::clicked, this, [this](int bit) { choose(bit); });
    connect(m_view, &PadView::menuWanted, this, [this](int bit, const QPoint &at) {
        if (bit < 0) return;
        choose(bit, false);
        QMenu menu;
        fillMenu(&menu, bit);
        menu.exec(at);
    });
    connect(m_list, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *it) {
        if (!m_filling && it) choose(it->data(0, Qt::UserRole).toInt(), false);
    });
    connect(m_list, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *it) { choose(it->data(0, Qt::UserRole).toInt(), true); });
    connect(m_list, &QWidget::customContextMenuRequested, this, [this](const QPoint &p) {
        QTreeWidgetItem *it = m_list->itemAt(p);
        if (!it) return;
        const int bit = it->data(0, Qt::UserRole).toInt();
        choose(bit, false);
        QMenu menu;
        fillMenu(&menu, bit);
        menu.exec(m_list->viewport()->mapToGlobal(p));
    });
    connect(m_keyBtn, &QPushButton::clicked, this, [this] { listen(!m_listening); });
    connect(m_choose, &QPushButton::clicked, this, [this] {
        listen(false);
        const int bit = m_bit;
        KeyPickDialog d(m_m->ctx(), Mode::Key, keyOf(bit), partName(m_padType, bit), window());
        if (d.exec() == QDialog::Accepted) bind(bit, d.text());
    });
    connect(m_none, &QPushButton::clicked, this, [this] {
        listen(false);
        bind(m_bit, {});
    });
    connect(m_stick, &QComboBox::activated, this, [this] {
        if (isStick(m_bit)) setStick(m_bit == Pads::LS, m_stick->currentData().toString());
    });
    connect(m_point, &QSlider::valueChanged, this, [this](int v) {
        m_pointText->setText(QStringLiteral("Pressed from %1 %").arg(v));
        if (!m_filling) setTrigger("point", v);
    });
    connect(m_secondAt, &QSlider::valueChanged, this, [this](int v) {
        m_secondAtText->setText(QStringLiteral("Second stage from %1 %").arg(v));
        if (!m_filling) setTrigger("secondAt", v);
    });
    connect(m_second, &KeysField::edited, this, [this](const QString &t) { setTrigger("second", t.trimmed()); });
    connect(m_clear, &QPushButton::clicked, this, [this] {
        QJsonObject o = m_m->feature(QStringLiteral("padmap"));
        o["buttons"] = QString();
        m_m->setFeature(QStringLiteral("padmap"), o);
    });
    connect(m_reset, &QPushButton::clicked, this, [this] {
        const QJsonObject d = Assist::defaults(QStringLiteral("padmap"));
        QJsonObject o = m_m->feature(QStringLiteral("padmap"));
        for (const char *k : {"buttons", "left", "right"}) o[QLatin1String(k)] = d.value(QLatin1String(k));
        m_m->setFeature(QStringLiteral("padmap"), o);
    });
    connect(m_type, &QPushButton::toggled, this, &PadBind::typeIt);
    connect(m_m, &AssistModel::changed, this, &PadBind::refresh);
    m_listenEnd.setSingleShot(true);
    m_listenEnd.setInterval(15000);
    connect(&m_listenEnd, &QTimer::timeout, this, [this] { listen(false); });
    connect(&m_poll, &QTimer::timeout, this, &PadBind::draw);
    if (Engine *e = m_m->ctx()->engine) connect(e, &Engine::panicked, this, [this] { listen(false); });
    refresh();
    choose(Pads::A, false);
}

PadBind::~PadBind() {
    listen(false);
    setLive(false);
}

void PadBind::hideEvent(QHideEvent *) {
    listen(false);
    setLive(false);
}

QString PadBind::keyOf(int bit) const {
    if (bit < 0) return {};
    return padButtons(m_m->feature(QStringLiteral("padmap")).value("buttons").toString()).value(bit);
}

void PadBind::bind(int bit, const QString &key) {
    if (bit < 0 || padName(bit).isEmpty()) return;
    QJsonObject o = m_m->feature(QStringLiteral("padmap"));
    QMap<int, QString> b = padButtons(o.value("buttons").toString());
    const Keys::Code c = Keys::fromName(key.trimmed());
    if (!c || Keys::kind(c) == Keys::Pad) b.remove(bit);
    else b.insert(bit, Keys::name(c));
    o["buttons"] = padButtonsText(b);
    m_m->setFeature(QStringLiteral("padmap"), o);
}

void PadBind::choose(int bit, bool doListen) {
    if (bit >= 0 && padName(bit).isEmpty()) bit = -1;   // a stick's direction, the touchpad's middle …
    listen(false);
    m_bit = bit;
    showChosen();
    draw();
    // the next key pressed is the one it plays: a stick takes its movement from the list instead
    if (doListen && bit >= 0 && !isStick(bit)) listen(true);
}

void PadBind::showChosen() {
    m_filling = true;
    const int b = m_bit;
    m_title->setText(b < 0 ? QStringLiteral("Nothing chosen") : partName(m_padType, b));
    m_keyRow->setVisible(b >= 0);
    m_stickRow->setVisible(isStick(b));
    m_triggerBox->setVisible(isTrigger(b));
    if (b >= 0) {
        const QString k = keyOf(b);
        m_keyBtn->setText(m_listening ? QStringLiteral("Press a key…") : k.isEmpty() ? QStringLiteral("Nothing") : k);
        m_what->setText(isStick(b) ? QStringLiteral("Pressing it in plays the key below.") : QStringLiteral("Click the key below, then press the key it should play."));
        if (isStick(b)) {
            const QJsonObject o = m_m->feature(QStringLiteral("padmap"));
            const QString how = o.value(b == Pads::LS ? "left" : "right").toString();
            m_stick->setCurrentIndex(qMax(0, m_stick->findData(how)));
        }
        if (isTrigger(b)) {
            const QJsonObject t = m_m->feature(QStringLiteral("trigger"));
            m_point->setValue(int(t.value("point").toDouble(30)));
            m_secondAt->setValue(int(t.value("secondAt").toDouble(90)));
            m_second->setText(t.value("second").toString());
            m_pointText->setText(QStringLiteral("Pressed from %1 %").arg(m_point->value()));
            m_secondAtText->setText(QStringLiteral("Second stage from %1 %").arg(m_secondAt->value()));
        }
    } else m_what->setText(QStringLiteral("Click a part of the controller, or press it on the controller."));
    for (int i = 0; i < m_list->topLevelItemCount(); ++i)
        if (m_list->topLevelItem(i)->data(0, Qt::UserRole).toInt() == b) m_list->setCurrentItem(m_list->topLevelItem(i));
    m_filling = false;
}

void PadBind::refresh() {
    const QJsonObject o = m_m->feature(QStringLiteral("padmap"));
    const QMap<int, QString> b = padButtons(o.value("buttons").toString());
    m_filling = true;
    m_list->clear();
    QHash<int, QString> labels;
    for (int bit : bindable()) {
        if (!Pads::has(m_padType, bit) && !b.contains(bit)) continue;
        QString plays = b.value(bit);
        if (isStick(bit)) {
            const QString how = stickText(o.value(bit == Pads::LS ? "left" : "right").toString());
            plays = plays.isEmpty() ? how : QStringLiteral("%1; pressed in: %2").arg(how, plays);
            labels.insert(bit, how == QLatin1String("Nothing") ? QString() : how);
        } else if (!plays.isEmpty())
            labels.insert(bit, plays);
        auto *it = new QTreeWidgetItem(m_list, {partName(m_padType, bit), plays.isEmpty() ? QStringLiteral("–") : plays});
        it->setData(0, Qt::UserRole, bit);
    }
    m_view->setLabels(labels);
    m_filling = false;
    showChosen();
    draw();
}

// The controller as it is now: a connected one live, else a quiet Xbox controller; the part chosen lit, the bound ones outlined.
void PadBind::draw() {
    const QMap<int, QString> b = padButtons(m_m->feature(QStringLiteral("padmap")).value("buttons").toString());
    quint32 bound = 0;
    for (auto it = b.begin(); it != b.end(); ++it) bound |= Pads::bit(it.key());
    Pads::State s;
    quint32 pressed = 0;
    Pads::Type t = m_padType;
    if (m_live)
        for (const PadInfo &p : m_m->ctx()->engine->pads().pads())
            if (p.type != Pads::Type::Unknown) {
                t = p.type;
                s = p.state;
                pressed = p.pressed;
                break;
            }
    // a button pressed on the controller chooses it
    const quint32 fresh = pressed & ~m_was & 0x00ffffffu;
    m_was = pressed;
    if (fresh && m_live) {
        for (int i = 0; i < 24; ++i)
            if ((fresh & Pads::bit(i)) && !padName(i).isEmpty()) {
                if (i != m_bit) {
                    choose(i, true);
                    return;
                }
                break;
            }
    }
    if (t != m_padType) {
        m_padType = t;
        refresh();
        return;
    }
    if (m_bit >= 0) pressed |= Pads::bit(m_bit);
    m_view->put(t, s, pressed, bound);
}

void PadBind::setLive(bool on) {
    Engine *e = m_m->ctx()->engine;
    if (on == m_live || !e) return;
    m_live = on;
    if (on) {
        e->pads().acquire(false);
        Motion::everyFrame(m_poll, this);  // the sticks move as the hand does
        m_poll.start();
    } else {
        m_poll.stop();
        e->pads().release(false);
    }
}

// The next key pressed is what the part plays. Keys do nothing else meanwhile; a click anywhere ends it.
void PadBind::listen(bool on) {
    Engine *e = m_m->ctx()->engine;
    if (on == m_listening || !e) return;
    if (on && (m_bit < 0 || e->blocked())) return;
    m_listening = on;
    if (on) {
        m_mod = 0;
        m_listenEnd.start();
        e->setCapture(true);
        m_conn = connect(e, &Engine::captured, this, [this](Keys::Code code, quint8, bool down) {
            if (!m_listening) return;
            if (down && Keys::modOf(code)) {   // a modifier may be what's meant, or the start of something else
                m_mod = code;
                return;
            }
            if (!down && !(code == m_mod)) return;
            const int bit = m_bit;
            listen(false);
            if (Keys::kind(code) != Keys::Pad) bind(bit, Keys::name(code));
        });
    } else {
        m_listenEnd.stop();
        disconnect(m_conn);
        e->setCapture(false);
    }
    showChosen();
}

void PadBind::setStick(bool left, const QString &how) {
    QJsonObject o = m_m->feature(QStringLiteral("padmap"));
    o[left ? "left" : "right"] = how;
    m_m->setFeature(QStringLiteral("padmap"), o);
}

void PadBind::setTrigger(const char *key, const QJsonValue &v) {
    QJsonObject o = m_m->feature(QStringLiteral("trigger"));
    if (o.value(QLatin1String(key)) == v && o.value("on").toBool()) return;
    o[QLatin1String(key)] = v;
    o["on"] = true;
    m_m->setFeature(QStringLiteral("trigger"), o);
}

// A button in or out of a feature's list of keys; the feature is on while there are any.
void PadBind::toggleIn(const char *feature, const char *param, const QString &name) {
    QJsonObject o = m_m->feature(QLatin1String(feature));
    QStringList keys = o.value(QLatin1String(param)).toString().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const bool in = o.value("on").toBool() && keys.contains(name);
    if (in) keys.removeAll(name);
    else if (!keys.contains(name)) keys << name;
    o[QLatin1String(param)] = keys.join(QLatin1Char(' '));
    o["on"] = !keys.isEmpty();
    m_m->setFeature(QLatin1String(feature), o);
}

void PadBind::fillMenu(QMenu *menu, int bit) {
    if (bit < 0 || padName(bit).isEmpty()) return;
    const QString name = Keys::name(Pads::code(bit));
    menu->addSection(partName(m_padType, bit));
    if (!isStick(bit)) {
        menu->addAction(QStringLiteral("Press a key for it"), this, [this, bit] { choose(bit, true); });
        menu->addAction(QStringLiteral("Plays nothing"), this, [this, bit] { bind(bit, {}); });
        menu->addSeparator();
    }
    // hold becomes toggle, for this button
    const QJsonObject t = m_m->feature(QStringLiteral("padtoggle"));
    QAction *tog = menu->addAction(QStringLiteral("Hold becomes toggle"), this, [this, name] { toggleIn("padtoggle", "keys", name); });
    tog->setCheckable(true);
    tog->setChecked(t.value("on").toBool() && t.value("keys").toString().split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(name));
    // SOCD with its opposite: the cross's arms, and the triggers
    const int other = bit == Pads::Left ? Pads::Right : bit == Pads::Right ? Pads::Left : bit == Pads::Up ? Pads::Down : bit == Pads::Down ? Pads::Up
                    : bit == Pads::LT ? Pads::RT : bit == Pads::RT ? Pads::LT : -1;
    if (other >= 0) {
        const QString a = Keys::name(Pads::code(qMin(bit, other))), b = Keys::name(Pads::code(qMax(bit, other)));
        const QJsonObject s = m_m->feature(QStringLiteral("padsocd"));
        State st = start(Mode::PadPairs, s.value("pairs").toString());
        const int ga = groupOf(st, a);
        const bool has = s.value("on").toBool() && ga >= 0 && groupOf(st, b) == ga;
        QAction *x = menu->addAction(QStringLiteral("One wins when both are held (SOCD)"), this, [this, a, b, has] {
            QJsonObject s2 = m_m->feature(QStringLiteral("padsocd"));
            State st2 = start(Mode::PadPairs, s2.value("pairs").toString());
            st2.g.removeIf([&](const QStringList &g) { return g.contains(a, Qt::CaseInsensitive) || g.contains(b, Qt::CaseInsensitive); });
            if (!has) st2.g.append({a, b});
            s2["pairs"] = format(Mode::PadPairs, st2.g);
            s2["on"] = !st2.g.isEmpty();
            m_m->setFeature(QStringLiteral("padsocd"), s2);
        });
        x->setCheckable(true);
        x->setChecked(has);
    }
    // double presses: for every button at once
    const bool bounce = m_m->feature(QStringLiteral("padbounce")).value("on").toBool();
    QAction *d = menu->addAction(QStringLiteral("Leave out double presses (every button)"), this, [this, bounce] {
        QJsonObject o = m_m->feature(QStringLiteral("padbounce"));
        o["on"] = !bounce;
        m_m->setFeature(QStringLiteral("padbounce"), o);
    });
    d->setCheckable(true);
    d->setChecked(bounce);
}
