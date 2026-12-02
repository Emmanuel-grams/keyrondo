#include "ui/keypick.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QTimer>
#include <QVBoxLayout>

#include "core/pad.h"
#include "engine/engine.h"
#include "ui/bindpage.h"
#include "ui/forms.h"
#include "ui/padview.h"
#include "ui/theme.h"

using namespace Assist::Choice;

QColor groupColour(int i) {
    static const QColor c[] = {QColor(0xff, 0x7a, 0x3d), QColor(0x3d, 0x8b, 0xff), QColor(0x7f, 0xc9, 0x9a), QColor(0xc7, 0x92, 0xea),
                               QColor(0xe5, 0xc0, 0x7b), QColor(0x56, 0xb6, 0xc2), QColor(0xe0, 0x6c, 0x75), QColor(0xb5, 0xb5, 0xbd)};
    return c[(i % 8 + 8) % 8];
}

static QIcon swatch(const QColor &c) {
    QPixmap px(12, 12);
    px.fill(Qt::transparent);
    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawRoundedRect(QRectF(1, 1, 10, 10), 2.5, 2.5);
    return QIcon(px);
}

static QString hintFor(Mode m) {
    switch (m) {
    case Mode::Pairs: return QStringLiteral("Click two keys for each pair: the first one, then its partner. Each pair has its own colour; a key clicked again is taken out.");
    case Mode::PadPairs: return QStringLiteral("Click two buttons for each pair, on the controller or in the list. A button clicked again is taken out.");
    case Mode::Groups: return QStringLiteral("Click the keys of a group, then “New group” for the next one. Each group has its own colour; a key clicked again is taken out.");
    case Mode::Combos: return QStringLiteral("Click Ctrl, Shift, Alt or Win to hold them down, then the key: they stay down for the next one. A modifier on its own: hold it, then “On its own”.");
    case Mode::Key: return QStringLiteral("Click the key or mouse button. Clicked again, it's taken out.");
    case Mode::PadKey: return QStringLiteral("Click the button on the controller or in the list. Clicked again, it's taken out.");
    case Mode::PadKeys: return QStringLiteral("Click buttons on the controller or in the list to add them or take them out.");
    default: return QStringLiteral("Click keys and mouse buttons to add them or take them out.");
    }
}

KeyPickDialog::KeyPickDialog(FormContext *c, Mode m, const QString &text, const QString &title, QWidget *parent) : QDialog(parent), m_c(c), m_mode(m) {
    setWindowTitle(title.isEmpty() ? QStringLiteral("Choose keys") : title);
    m_s = start(m, text);
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(16, 14, 16, 14);
    l->setSpacing(10);
    m_hint = Theme::dim(hintFor(m), true);
    l->addWidget(m_hint);

    auto *body = new QHBoxLayout;
    body->setSpacing(14);
    auto *pic = new QVBoxLayout;
    pic->setSpacing(8);
    if (forPad(m)) {
        Pads::Type type = Pads::Type::XboxSeries;
        if (m_c && m_c->engine)
            for (const PadInfo &p : m_c->engine->pads().pads())
                if (p.type != Pads::Type::Unknown && p.type != Pads::Type::Generic) {
                    type = p.type;
                    break;
                }
        m_pad = new PadView;
        m_pad->setMinimumSize(520, 300);
        m_pad->put(type, {}, 0, 0);
        pic->addWidget(m_pad, 1);
        connect(m_pad, &PadView::clicked, this, [this](int bit) {
            if (bit >= 0) click(Pads::code(bit));
        });
        // every button, as a list too: for the keyboard, and the ones the picture can't show
        m_padKeys = new QWidget;
        auto *g = new QGridLayout(m_padKeys);
        g->setContentsMargins(0, 0, 0, 0);
        g->setSpacing(4);
        int n = 0;
        for (int b = 0; b < Pads::Bits; ++b) {
            const QString shown = Pads::label(type, b);
            const bool stickDir = b >= Pads::LSUp;
            if (shown.isEmpty() && !stickDir) continue;
            const Keys::Code code = Pads::code(b);
            auto *btn = new QPushButton(stickDir ? Keys::label(code) : shown);
            btn->setCheckable(true);
            btn->setToolTip(Keys::name(code));
            btn->setAccessibleName(Keys::name(code));
            btn->setProperty("code", code);
            connect(btn, &QPushButton::clicked, this, [this, code] { click(code); });
            m_padBtns << btn;
            g->addWidget(btn, n / 10, n % 10);
            ++n;
        }
        pic->addWidget(m_padKeys);
    } else {
        m_kb = new KeyboardView;
        m_kb->setMinimumSize(720, 230);
        pic->addWidget(m_kb, 1);
        connect(m_kb, &KeyboardView::picked, this, [this](Keys::Code code) {
            click(code);
            m_kb->setSelected(code);
        });
    }
    body->addLayout(pic, 1);

    if (grouped(m) || m == Mode::Combos) {
        auto *side = new QVBoxLayout;
        side->setSpacing(6);
        if (grouped(m)) {
            auto *h = Theme::dim(m == Mode::Groups ? QStringLiteral("Groups") : QStringLiteral("Pairs"));
            side->addWidget(h);
            m_list = new QListWidget;
            m_list->setFixedWidth(220);
            m_list->setAccessibleName(m == Mode::Groups ? QStringLiteral("Groups") : QStringLiteral("Pairs"));
            side->addWidget(m_list, 1);
            m_new = new QPushButton(m == Mode::Groups ? QStringLiteral("New group") : QStringLiteral("New pair"));
            side->addWidget(m_new);
            connect(m_new, &QPushButton::clicked, this, &KeyPickDialog::newGroup);
            connect(m_list, &QListWidget::currentRowChanged, this, [this](int r) {
                if (m_filling || r < 0) return;
                m_s.cur = r;
                show_();
            });
        } else {
            side->addWidget(Theme::dim(QStringLiteral("Held down")));
            m_held = new QLabel;
            m_held->setMinimumWidth(180);
            side->addWidget(m_held);
            m_alone = new QPushButton(QStringLiteral("On its own"));
            m_alone->setToolTip(QStringLiteral("The modifier held last, as a key of its own: the Windows key, for one"));
            m_letGo = new QPushButton(QStringLiteral("Let go"));
            side->addWidget(m_alone);
            side->addWidget(m_letGo);
            side->addStretch(1);
            connect(m_alone, &QPushButton::clicked, this, &KeyPickDialog::alone);
            connect(m_letGo, &QPushButton::clicked, this, [this] {
                m_s.mods = 0;
                m_s.lastMod = 0;
                show_();
            });
        }
        body->addLayout(side);
    }
    l->addLayout(body, 1);

    auto *row = new QHBoxLayout;
    row->setSpacing(8);
    m_press = new QPushButton(forPad(m) ? QStringLiteral("Press buttons on the controller") : QStringLiteral("Press the keys instead"));
    m_press->setCheckable(true);
    m_press->setToolTip(forPad(m) ? QStringLiteral("Buttons pressed on a connected controller count as clicks")
                                  : QStringLiteral("Keys you press count as clicks, until you click this again; they do nothing else meanwhile. The left mouse button still clicks."));
    row->addWidget(m_press);
    row->addStretch(1);
    auto *clear = new QPushButton(QStringLiteral("Clear"));
    row->addWidget(clear);
    l->addLayout(row);
    auto *er = new QHBoxLayout;
    er->addWidget(Theme::dim(QStringLiteral("As text")));
    m_edit = new QLineEdit;
    m_edit->setAccessibleName(QStringLiteral("The keys, as text"));
    er->addWidget(m_edit, 1);
    l->addLayout(er);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    l->addWidget(bb);
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(this, &QDialog::finished, this, [this] { press(false); });
    connect(clear, &QPushButton::clicked, this, [this] {
        m_s = State();
        show_();
    });
    connect(m_press, &QPushButton::toggled, this, &KeyPickDialog::press);
    connect(m_edit, &QLineEdit::textEdited, this, [this](const QString &t) {
        const quint8 mods = m_s.mods;
        const Keys::Code last = m_s.lastMod;
        m_s = start(m_mode, t);
        m_s.mods = mods;
        m_s.lastMod = last;
        m_filling = true;   // what's typed stays as it is
        show_();
        m_filling = false;
    });
    if (m_c && m_c->engine) connect(m_c->engine, &Engine::panicked, this, [this] { m_press->setChecked(false); });
    show_();
    resize(forPad(m) ? 880 : 1040, forPad(m) ? 640 : 520);
}

KeyPickDialog::~KeyPickDialog() { press(false); }

void KeyPickDialog::click(Keys::Code c) {
    Assist::Choice::click(m_mode, m_s, c);
    show_();
}

void KeyPickDialog::newGroup() {
    Assist::Choice::newGroup(m_s);
    show_();
}

void KeyPickDialog::alone() {
    Assist::Choice::alone(m_s);
    show_();
}

void KeyPickDialog::show_() {
    if (!m_filling) m_edit->setText(format(m_mode, m_s.g));
    // marks on the picture
    QHash<Keys::Code, KeyboardView::Mark> marks;
    QHash<int, QString> labels;
    quint32 lit = 0;
    for (int i = 0; i < m_s.g.size(); ++i)
        for (const QString &name : m_s.g[i]) {
            Keys::Code code = Keys::fromName(name);
            if (!code && m_mode == Mode::Combos) code = Keys::Combo::parse(name).code;
            if (!code) continue;
            const bool combo = m_mode == Mode::Combos && name.contains(QLatin1Char('+'));
            marks.insert(code, {grouped(m_mode) ? groupColour(i) : Theme::ACCENT, grouped(m_mode) ? QString::number(i + 1) : combo ? QStringLiteral("+") : QString()});
            if (Keys::kind(code) == Keys::Pad) {
                const int bit = int(Keys::vk(code)) - 1;
                if (bit >= 0 && bit < 32) lit |= Pads::bit(bit);
                labels.insert(bit, grouped(m_mode) ? QString::number(i + 1) : QStringLiteral("✓"));
            }
        }
    if (m_kb) {
        m_kb->setMarks(marks);
        m_kb->clearPressed();
        if (m_mode == Mode::Combos)
            for (const Keys::Code c : Keys::all())
                if (Keys::modOf(c) & m_s.mods) m_kb->setPressed(c, true);
    }
    if (m_pad) {
        m_pad->put(m_pad->type(), {}, lit, 0);
        m_pad->setLabels(labels);
    }
    for (QPushButton *b : std::as_const(m_padBtns)) {
        const Keys::Code code = b->property("code").toUInt();
        const auto mk = marks.constFind(code);
        b->setChecked(mk != marks.cend());
        b->setStyleSheet(mk != marks.cend() ? QStringLiteral("QPushButton { border: 2px solid %1; }").arg(mk->c.name()) : QString());
    }
    if (m_list) {
        const QSignalBlocker sb(m_list);
        m_list->clear();
        for (int i = 0; i < m_s.g.size(); ++i) m_list->addItem(new QListWidgetItem(swatch(groupColour(i)), QStringLiteral("%1   %2").arg(i + 1).arg(m_s.g[i].join(QLatin1Char(' ')))));
        if (m_s.cur >= 0 && m_s.cur < m_list->count()) m_list->setCurrentRow(m_s.cur);
        m_new->setEnabled(m_s.cur >= 0);
    }
    if (m_held) {
        m_held->setText(m_s.mods ? Keys::modsText(m_s.mods) : QStringLiteral("nothing"));
        m_alone->setEnabled(m_s.lastMod != 0);
        m_letGo->setEnabled(m_s.mods != 0);
    }
}

// The real keys or buttons count as clicks while this is on. Keys do nothing else meanwhile; the left mouse button still clicks.
void KeyPickDialog::press(bool on) {
    if (on == m_pressing) return;
    if (!m_c || !m_c->engine) return;
    Engine *e = m_c->engine;
    if (on && e->blocked()) {
        const QSignalBlocker b(m_press);
        m_press->setChecked(false);
        m_hint->setText(QStringLiteral("%1 is running: click the keys instead.").arg(e->blockedBy()));
        return;
    }
    m_pressing = on;
    if (!on) {
        disconnect(m_conn);
        disconnect(m_padConn);
        if (forPad(m_mode)) e->pads().release(false);
        else e->setCapture(false);
        const QSignalBlocker b(m_press);
        m_press->setChecked(false);
        return;
    }
    if (forPad(m_mode)) {
        e->pads().acquire(false);
        m_padConn = connect(&e->pads(), &PadReader::press, this, [this](const PadPress &p) {
            if (p.down) click(p.code);
        }, Qt::QueuedConnection);
        return;
    }
    e->setCapture(true);
    auto down = std::make_shared<QSet<Keys::Code>>();
    auto realMod = std::make_shared<Keys::Code>(0);
    auto other = std::make_shared<bool>(false);
    m_conn = connect(e, &Engine::captured, this, [this, down, realMod, other](Keys::Code code, quint8 mods, bool isDown) {
        if (!isDown) {
            down->remove(code);
            // a modifier pressed and let go with nothing between: it was meant on its own
            if (m_mode == Mode::Combos && code == *realMod && !*other) {
                m_s.lastMod = code;
                Assist::Choice::alone(m_s);
                show_();
            }
            if (code == *realMod) *realMod = 0;
            return;
        }
        if (down->contains(code)) return;   // repeating while held
        down->insert(code);
        if (m_mode == Mode::Combos) {
            if (Keys::modOf(code)) {
                *realMod = code;
                *other = false;
                return;
            }
            *other = true;
            const quint8 was = m_s.mods;
            m_s.mods = mods;
            Assist::Choice::click(m_mode, m_s, code);
            m_s.mods = was;
            show_();
            return;
        }
        click(code);
    });
}

// ------------------------------------------------------------------------------------------------ the field
KeysField::KeysField(FormContext *c, const QString &pick, const QString &label, QWidget *parent) : QWidget(parent), m_c(c), m_mode(modeOf(pick)), m_label(label) {
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(6);
    m_edit = new QLineEdit;
    l->addWidget(m_edit, 1);
    m_btn = new QPushButton(QStringLiteral("Choose…"));
    m_btn->setToolTip(forPad(m_mode) ? QStringLiteral("Choose on a picture of the controller") : QStringLiteral("Choose on a picture of the keyboard and mouse"));
    m_btn->setAccessibleName(QStringLiteral("Choose %1 on a picture").arg(label));
    m_btn->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    l->addWidget(m_btn);
    connect(m_edit, &QLineEdit::textEdited, this, &KeysField::edited);
    connect(m_btn, &QPushButton::clicked, this, [this] {
        KeyPickDialog d(m_c, m_mode, m_edit->text(), m_label, window());
        if (d.exec() != QDialog::Accepted || d.text() == m_edit->text()) return;
        m_edit->setText(d.text());
        emit edited(d.text());
    });
}
