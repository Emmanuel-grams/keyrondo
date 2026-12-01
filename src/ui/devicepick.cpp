#include "ui/devicepick.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QMenu>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include "engine/engine.h"
#include "ui/theme.h"

// ---------------------------------------------------------------------------------------------- DevicePick
DevicePick::DevicePick(FormContext *c, QWidget *parent) : QDialog(parent), m_c(c) {
    setWindowTitle(QStringLiteral("Find a device"));
    setMinimumWidth(360);
    auto *l = new QVBoxLayout(this);
    l->setSpacing(14);
    auto *t = new QLabel(QStringLiteral("Press a key on the keyboard, a button of the mouse (not the left one), or anything on the controller."));
    t->setWordWrap(true);
    l->addWidget(t);
    l->addWidget(Theme::dim(QStringLiteral("Hotkeys rest meanwhile. If it has several parts, the one that sends this key is found."), true));
    auto *b = new QDialogButtonBox(QDialogButtonBox::Cancel);
    b->button(QDialogButtonBox::Cancel)->setFocusPolicy(Qt::TabFocus);
    l->addWidget(b);
    connect(b, &QDialogButtonBox::rejected, this, &QDialog::reject);
    c->engine->hook().setWatch(true, true);
    c->engine->pads().acquire(true);
    connect(c->engine, &Engine::watched, this, [this](const HookEvent &e) {
        if (e.type == HookEvent::From && e.code && e.down && e.code != Keys::mouse(Keys::LButton) && !Keys::isWheel(e.code)) found(e.dev);
    }, Qt::QueuedConnection);
    connect(&c->engine->pads(), &PadReader::press, this, [this](const PadPress &p) {
        if (p.down) found(p.device);
    }, Qt::QueuedConnection);
}

DevicePick::~DevicePick() {
    m_c->engine->hook().setWatch(false, false);
    m_c->engine->pads().release(true);
}

void DevicePick::found(int dev) {
    if (m_d.valid() || dev < 0) return;
    m_d = m_c->engine->devices().at(dev);
    if (m_d.valid()) accept();
}

// ------------------------------------------------------------------------------------------ DeviceRulesBox
DeviceRulesBox::DeviceRulesBox(FormContext *c, const std::function<DeviceRules *()> &get, QWidget *parent) : QWidget(parent), m_c(c), m_get(get) {
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(6);
    m_rows = new QVBoxLayout;
    m_rows->setSpacing(6);
    l->addLayout(m_rows);
    m_all = new QComboBox;
    m_all->addItem(QStringLiteral("One of them has to be connected"), false);
    m_all->addItem(QStringLiteral("All of them have to be connected"), true);
    m_all->setAccessibleName(QStringLiteral("How many have to be connected"));
    l->addWidget(m_all);
    m_late = new QCheckBox(QStringLiteral("Keep the key from programs even so"));
    m_late->setToolTip(QStringLiteral("Then it's decided when the key is let go: from one of these devices the macro starts, from any other one the key is sent on to the program, late"));
    l->addWidget(m_late);
    m_hint = Theme::dim({}, true);
    l->addWidget(m_hint);
    auto *add = new QPushButton(QStringLiteral("Add device"));
    auto *menu = new QMenu(add);
    add->setMenu(menu);
    l->addWidget(add);
    connect(menu, &QMenu::aboutToShow, this, [this, menu] {
        menu->clear();
        QAction *find = menu->addAction(Theme::icon(QStringLiteral("search"), 14), QStringLiteral("Find it by pressing something on it…"), this, [this] {
            DevicePick d(m_c, window());
            if (d.exec() == QDialog::Accepted) this->add(d.device());
        });
        find->setEnabled(!m_c->engine->blocked());
        const QVector<Device> here = m_c->engine->devices().list();
        const DeviceRules *r = m_get();
        const auto item = [&](QMenu *m, const Device &d) {
            bool have = false;
            for (const DeviceUse &u : r ? r->list : QVector<DeviceUse>()) have |= d.is(u.id);
            QAction *a = m->addAction(Theme::icon(Device::icon(d.kind), 14), d.name, this, [this, d] { this->add(d); });
            a->setEnabled(!have);
        };
        bool away = false;
        int kind = -1;
        for (const Device &d : here) {
            if (d.kind != kind) menu->addSeparator();
            kind = d.kind;
            item(menu, d);
        }
        menu->addSeparator();
        item(menu, Device::software());
        for (const Device &d : m_c->engine->knownDevices()) away |= !here.contains(d);
        if (away) {
            QMenu *m = menu->addMenu(QStringLiteral("Not connected now"));
            for (const Device &d : m_c->engine->knownDevices())
                if (!here.contains(d)) item(m, d);
        }
    });
    connect(m_all, &QComboBox::activated, this, [this] {
        if (DeviceRules *r = m_get()) r->all = m_all->currentData().toBool();
        emit changed();
    });
    connect(m_late, &QCheckBox::clicked, this, [this](bool on) {
        if (DeviceRules *r = m_get()) r->late = on;
        state();
        emit changed();
    });
    connect(c->engine, &Engine::devicesChanged, this, [this] {
        m_shown.clear();
        refresh();
    }, Qt::QueuedConnection);
    refresh();
}

void DeviceRulesBox::add(const Device &d) {
    DeviceRules *r = m_get();
    if (!r || !d.valid()) return;
    // two of the same model: this one; else any of the model, so that it's still known at another port
    int twins = 0;
    for (const Device &x : m_c->engine->devices().list()) twins += x.id == d.id;
    const QString id = twins > 1 ? d.unit : d.id;
    for (const DeviceUse &u : std::as_const(r->list))
        if (u.id == id) return;
    r->list.append({id, d.name, true, false});
    emit changed();
    m_shown.clear();
    QMetaObject::invokeMethod(this, &DeviceRulesBox::refresh, Qt::QueuedConnection);
}

void DeviceRulesBox::refresh() {
    const DeviceRules *r = m_get();
    if (!r) return;
    QStringList key;
    for (const DeviceUse &u : r->list) key << u.id;
    const QString shown = key.join(QLatin1Char('|')) + QLatin1Char('#');
    if (shown != m_shown) {
        m_shown = shown;
        while (QLayoutItem *i = m_rows->takeAt(0)) {
            if (i->widget()) i->widget()->deleteLater();
            delete i;
        }
        for (const DeviceUse &u : r->list) {
            auto *card = new QFrame;
            card->setProperty("panel", true);
            auto *cl = new QVBoxLayout(card);
            cl->setContentsMargins(8, 4, 4, 6);
            cl->setSpacing(4);
            auto *h = new QHBoxLayout;
            auto *ic = new QLabel(Theme::glyph(Device::icon(Device::kindOf(u.id))));
            ic->setFont(Theme::iconFont(14));
            const bool here = m_c->engine->devices().connected(u.id);
            ic->setStyleSheet(QStringLiteral("color: %1;").arg((here ? Theme::ACCENT : Theme::TEXT_DIM).name()));
            auto *name = new QLabel(u.name + (here ? QString() : QStringLiteral("  (not connected)")));
            name->setWordWrap(true);
            if (!here) name->setProperty("dim", true);
            auto *del = Theme::iconButton(QStringLiteral("close"), QStringLiteral("Remove %1").arg(u.name), 11);
            h->addWidget(ic);
            h->addWidget(name, 1);
            h->addWidget(del);
            cl->addLayout(h);
            auto *from = new QCheckBox(QStringLiteral("Takes input from it"));
            auto *need = new QCheckBox(QStringLiteral("Works only while it's connected"));
            from->setChecked(u.from);
            need->setChecked(u.need);
            from->setAccessibleName(QStringLiteral("Takes input from %1").arg(u.name));
            need->setAccessibleName(QStringLiteral("Works only while %1 is connected").arg(u.name));
            need->setVisible(u.id != QLatin1String("software"));
            cl->addWidget(from);
            cl->addWidget(need);
            m_rows->addWidget(card);
            const auto edit = [this, id = u.id](const std::function<void(DeviceUse &)> &fn) {
                if (DeviceRules *x = m_get())
                    for (DeviceUse &y : x->list)
                        if (y.id == id) fn(y);
                state();
                emit changed();
            };
            connect(from, &QCheckBox::clicked, this, [edit](bool on) { edit([on](DeviceUse &y) { y.from = on; }); });
            connect(need, &QCheckBox::clicked, this, [edit](bool on) { edit([on](DeviceUse &y) { y.need = on; }); });
            connect(del, &QToolButton::clicked, this, [this, id = u.id] {
                if (DeviceRules *x = m_get()) x->list.removeIf([&](const DeviceUse &y) { return y.id == id; });
                emit changed();
                QMetaObject::invokeMethod(this, &DeviceRulesBox::refresh, Qt::QueuedConnection);
            });
        }
    }
    state();
}

// What it comes down to, in words.
void DeviceRulesBox::state() {
    const DeviceRules *r = m_get();
    if (!r) return;
    const QStringList from = r->from(), need = r->need();
    m_all->setVisible(need.size() > 1);
    m_all->setCurrentIndex(r->all ? 1 : 0);
    bool keys = false;
    for (const QString &f : from) keys |= Device::kindOf(f) == Device::Keyboard;
    int boards = 0, mine = 0;
    QStringList others;
    for (const Device &d : m_c->engine->devices().list()) {
        if (d.kind != Device::Keyboard) continue;
        ++boards;
        if (r->takes(d)) ++mine;
        else others << d.name;
    }
    const bool ask = keys && boards > mine;
    m_late->setVisible(ask);
    m_late->setChecked(r->late);
    QStringList t;
    if (r->empty()) t << QStringLiteral("Takes input from every device. Add some to take it only from those, or to have the macro work only while one is connected.");
    else if (from.isEmpty()) t << QStringLiteral("Takes input from every device.");
    if (ask && !r->late) t << QStringLiteral("Windows says which keyboard a key came from only after letting it through: the program in front gets the key as well. Not if you add the others, too: %1.").arg(others.mid(0, 4).join(QStringLiteral(", ")));
    if (ask && r->late) t << QStringLiteral("The macro starts when the key is let go, and the same key of other keyboards reaches programs late. Not for keys you hold or type with.");
    if (!need.isEmpty() && !r->ready(m_c->engine->devices().list())) t << QStringLiteral("Off at the moment: %1 isn't connected.").arg(r->missing(m_c->engine->devices().list()));
    m_hint->setText(t.join(QLatin1Char(' ')));
    m_hint->setVisible(!t.isEmpty());
}
