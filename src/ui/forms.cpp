#include "ui/forms.h"

#include <QBuffer>
#include <QCheckBox>
#include <QColorDialog>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QRegularExpression>
#include <QPlainTextEdit>
#include <QStandardItemModel>
#include <QStyle>
#include <QToolButton>
#include <QWheelEvent>

#include "core/expr.h"
#include "engine/engine.h"
#include "engine/winutil.h"
#include "ui/overlay.h"
#include "ui/access.h"
#include "ui/keypick.h"
#include "ui/theme.h"
#include "ui/gesture.h"
#include "ui/midilearn.h"
#include "core/gesture.h"
#include "auto/script.h"
#include "auto/store.h"
#include "ui/autopages.h"
#include "ui/codeedit.h"

#include <QDialog>
#include <QDialogButtonBox>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winspool.h>

void setBad(QWidget *w, bool bad, const QString &why) {
    if (w->property("bad").toBool() == bad && w->toolTip() == why) return;
    w->setProperty("bad", bad);
    if (bad || !why.isNull()) w->setToolTip(why);
    w->style()->unpolish(w);
    w->style()->polish(w);
}

// ------------------------------------------------------------------------------------------------ KeyField
KeyField::KeyField(FormContext *c, bool combo, QWidget *parent) : QWidget(parent), m_c(c), m_combo(combo) {
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(2);
    m_btn = new QPushButton;
    m_btn->setObjectName(QStringLiteral("keyField"));
    m_btn->setAutoDefault(false);  // Enter in a dialog means its own button
    m_btn->setToolTip(combo ? QStringLiteral("Click, then press a key, with Ctrl, Shift, Alt or Win if you like") : QStringLiteral("Click, then press a key"));
    l->addWidget(m_btn, 1);
    auto *more = Theme::iconButton(QStringLiteral("down"), QStringLiteral("Choose from a list"), 11);
    l->addWidget(more);
    connect(m_btn, &QPushButton::clicked, this, [this] { m_capturing ? end() : capture(); });
    connect(more, &QToolButton::clicked, this, [this, more] {
        QMenu menu;
        const QPair<const char *, QPair<const char *, const char *>> groups[] = {{"Mouse", {"LButton", "WheelRight"}}, {"F13 – F24", {"F13", "F24"}}, {"Media", {"VolumeMute", "LaunchApp2"}}, {"Numpad", {"NumLock", "NumClear"}},
                                                                                 {"Navigation", {"Insert", "Right"}}, {"Modifiers and others", {"LShift", "Menu"}}, {"Punctuation and editing", {"Backtick", "Space"}}, {"Controller", {"PadUp", "PadRSRight"}}};
        const auto &all = Keys::all();
        for (const auto &g : groups) {
            QMenu *sub = menu.addMenu(QString::fromUtf8(g.first));
            const int a = int(all.indexOf(Keys::fromName(QString::fromLatin1(g.second.first)))), b = int(all.indexOf(Keys::fromName(QString::fromLatin1(g.second.second))));
            for (int i = a; i >= 0 && i <= b; ++i) {
                const Keys::Code code = all[i];
                sub->addAction(Keys::name(code), this, [this, code] {
                    Keys::Combo c = m_combo ? Keys::Combo::parse(m_value) : Keys::Combo();
                    c.code = code;
                    setValue(m_combo ? c.toString() : Keys::name(code));
                    emit changed(m_value);
                });
            }
        }
        if (m_combo) {
            menu.addSeparator();
            for (const auto &[name, bit] : {std::pair{"Ctrl", Keys::Ctrl}, std::pair{"Shift", Keys::Shift}, std::pair{"Alt", Keys::Alt}, std::pair{"Win", Keys::Win}}) {
                QAction *a = menu.addAction(QStringLiteral("With ") + QString::fromLatin1(name));
                a->setCheckable(true);
                a->setChecked(Keys::Combo::parse(m_value).mods & bit);
                connect(a, &QAction::triggered, this, [this, bit = bit] {
                    Keys::Combo c = Keys::Combo::parse(m_value);
                    if (!c.valid()) return;
                    c.mods ^= bit;
                    setValue(c.toString());
                    emit changed(m_value);
                });
            }
        }
        menu.addSeparator();
        menu.addAction(QStringLiteral("Clear"), this, [this] {
            setValue({});
            emit changed(m_value);
        });
        menu.exec(more->mapToGlobal(QPoint(0, more->height())));
    });
    show_();
}

void KeyField::setValue(const QString &v) {
    m_value = v;
    show_();
}

void KeyField::show_() {
    m_btn->setText(m_capturing ? QStringLiteral("Press a key…") : m_value.isEmpty() ? QStringLiteral("Click to choose") : m_value);
    m_btn->setProperty("capturing", m_capturing);
    m_btn->style()->unpolish(m_btn);
    m_btn->style()->polish(m_btn);
}

void KeyField::capture() {
    if (!m_c->engine || m_capturing) return;
    if (m_c->engine->blocked()) {
        emit m_c->engine->showRequested({{"kind", "osd"}, {"text", QStringLiteral("%1 is running: choose the key from the list instead").arg(m_c->engine->blockedBy())}, {"ms", 2500}});
        return;
    }
    m_capturing = true;
    m_lastMod = 0;
    show_();
    m_c->engine->setCapture(true);
    qApp->installEventFilter(this);
    m_c->engine->pads().acquire(false);  // a controller's button will do as well
    m_pad = connect(&m_c->engine->pads(), &PadReader::press, this, [this](const PadPress &p) {
        if (!m_capturing || !p.down) return;
        setValue(Keys::name(p.code));
        end();
        emit changed(m_value);
    }, Qt::QueuedConnection);
    m_conn = connect(m_c->engine, &Engine::captured, this, [this](Keys::Code code, quint8 mods, bool down) {
        if (!m_capturing) return;
        const quint8 own = Keys::modOf(code);
        if (down && own && m_combo) {  // a modifier may be followed by the real key
            m_lastMod = code;
            m_btn->setText(Keys::modsText(mods | own) + QStringLiteral("…"));
            return;
        }
        if (!down && !(own && m_lastMod == code)) return;
        Keys::Combo c;
        c.code = code;
        if (m_combo) c.mods = own ? 0 : mods;
        setValue(m_combo ? c.toString() : Keys::name(code));
        end();
        emit changed(m_value);
    });
}

void KeyField::end() {
    if (!m_capturing) return;
    m_capturing = false;
    disconnect(m_conn);
    disconnect(m_pad);
    m_c->engine->pads().release(false);
    qApp->removeEventFilter(this);
    m_c->engine->setCapture(false);
    show_();
}

bool KeyField::eventFilter(QObject *o, QEvent *e) {
    if (m_capturing && (e->type() == QEvent::MouseButtonPress || e->type() == QEvent::ApplicationDeactivate)) {
        auto *w = qobject_cast<QWidget *>(o);
        if (e->type() == QEvent::ApplicationDeactivate || (w && w != m_btn)) end();
    }
    if (m_capturing && e->type() == QEvent::Hide && o == window()) end();
    return QWidget::eventFilter(o, e);
}

// ------------------------------------------------------------------------------------------------ NumField
NumField::NumField(const Param &p, QWidget *parent) : QLineEdit(parent), m_min(p.min), m_max(p.max) {
    connect(this, &QLineEdit::textEdited, this, [this] {
        verify();
        emit edited();
    });
    setToolTip(p.tip);
}

void NumField::setValue(const QJsonValue &v) {
    const QString s = v.isDouble() ? QString::number(v.toDouble(), 'g', 10) : v.toString();
    if (s != text()) setText(s);
    verify();
}

QJsonValue NumField::value() const {
    bool ok;
    const double d = text().trimmed().toDouble(&ok);
    if (ok) return qBound(m_min, d, m_max);
    return text().trimmed();
}

void NumField::verify() {
    const QString t = text().trimmed();
    bool ok;
    t.toDouble(&ok);
    setBad(this, !ok && !t.isEmpty() && !Expr::check(t).isEmpty());
}

void NumField::stepBy(double d) {
    bool ok;
    const double v = text().trimmed().toDouble(&ok);
    if (!ok) return;
    setText(QString::number(qBound(m_min, v + d, m_max), 'g', 10));
    emit edited();
}

void NumField::keyPressEvent(QKeyEvent *e) {
    const double k = e->modifiers() & Qt::ShiftModifier ? 10 : 1;
    if (e->key() == Qt::Key_Up) stepBy(k);
    else if (e->key() == Qt::Key_Down) stepBy(-k);
    else QLineEdit::keyPressEvent(e);
}

void NumField::wheelEvent(QWheelEvent *e) {
    if (!hasFocus()) return e->ignore();
    stepBy((e->angleDelta().y() > 0 ? 1 : -1) * (e->modifiers() & Qt::ShiftModifier ? 10 : 1));
}

// ---------------------------------------------------------------------------------------------------- Form
namespace {
class QuietCombo : public QComboBox {  // the wheel scrolls the panel, not the choice
protected:
    void wheelEvent(QWheelEvent *e) override {
        if (hasFocus()) QComboBox::wheelEvent(e);
        else e->ignore();
    }
};

QWidget *row(std::initializer_list<QWidget *> ws, int stretch = 0) {
    auto *w = new QWidget;
    auto *l = new QHBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(3);
    int i = 0;
    for (QWidget *x : ws) l->addWidget(x, i++ == stretch ? 1 : 0);
    return w;
}
}  // namespace

static QStringList printers() {
    QStringList l;
    DWORD need = 0, n = 0;
    EnumPrintersW(PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS, nullptr, 4, nullptr, 0, &need, &n);
    QByteArray b(int(need), 0);
    if (EnumPrintersW(PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS, nullptr, 4, reinterpret_cast<BYTE *>(b.data()), need, &need, &n))
        for (DWORD i = 0; i < n; ++i) l << QString::fromWCharArray(reinterpret_cast<PRINTER_INFO_4W *>(b.data())[i].pPrinterName);
    return l;
}

Form::Form(FormContext *c, QWidget *parent) : QWidget(parent), m_c(c) {
    m_lay = new QVBoxLayout(this);
    m_lay->setContentsMargins(0, 0, 0, 0);
}

void Form::set(const QString &id, const QJsonValue &v) {
    if (m_values.value(id) == v) return;
    m_values[id] = v;
    updateVisible();
    emit changed(m_values);
}

void Form::setDef(const Def *d, const QJsonObject &values) {
    m_def = d;
    m_values = values;
    if (m_body) {
        m_body->hide();
        m_body->deleteLater();
    }
    m_body = nullptr;
    m_rows.clear();
    if (!d || d->params.isEmpty()) return;
    m_body = new QWidget(this);
    auto *f = new QVBoxLayout(m_body);
    f->setContentsMargins(0, 0, 0, 0);
    f->setSpacing(8);
    for (const Param &p : d->params) {
        QWidget *field = make(p);
        QWidget *label = nullptr;
        auto *box = new QWidget;
        const bool wide = p.type == PT::Lines || p.type == PT::Code || p.type == PT::Cond || p.type == PT::Func || p.type == PT::Image || p.type == PT::Expr || p.type == PT::Window || p.type == PT::Exe || p.type == PT::File ||
                          p.type == PT::SaveFile || p.type == PT::Folder || p.type == PT::Text || p.type == PT::WebEl;
        if (p.type == PT::Pick || p.type == PT::Midi) {
            auto *l = new QVBoxLayout(box);
            l->setContentsMargins(0, 0, 0, 0);
            l->addWidget(field);
        } else if (p.type == PT::Check) {
            auto *l = new QVBoxLayout(box);
            l->setContentsMargins(0, 0, 0, 0);
            l->addWidget(field);
        } else if (wide) {
            auto *l = new QVBoxLayout(box);
            l->setContentsMargins(0, 0, 0, 0);
            l->setSpacing(3);
            if (!p.label.isEmpty()) l->addWidget(label = Theme::dim(p.label));
            l->addWidget(field);
        } else {
            auto *l = new QHBoxLayout(box);
            l->setContentsMargins(0, 0, 0, 0);
            auto *lb = Theme::dim(p.label);
            lb->setFixedWidth(96);
            lb->setWordWrap(true);
            label = lb;
            l->addWidget(lb);
            l->addWidget(field, 1);
        }
        if (!p.tip.isEmpty()) {
            box->setToolTip(p.tip);
            field->setToolTip(p.tip);
        }
        Access::name(field, p.label);
        f->addWidget(box);
        m_rows.append({p, label, box});
    }
    m_lay->addWidget(m_body);
    updateVisible();
}

void Form::hideParam(const QString &id, bool hide) {
    if (hide) m_hidden.insert(id);
    else m_hidden.remove(id);
    updateVisible();
}

QWidget *Form::field(const QString &id) const {
    for (const Row &r : m_rows)
        if (r.p.id == id) return r.field;
    return nullptr;
}

void Form::updateVisible() {
    for (const Row &r : std::as_const(m_rows)) {
        const bool v = paramVisible(r.p, m_values) && !m_hidden.contains(r.p.id);
        r.field->setVisible(v);
    }
}

QWidget *Form::make(const Param &p) {
    const QString id = p.id;
    const QJsonValue v = m_values.contains(id) ? m_values.value(id) : p.def;
    switch (p.type) {
    case PT::Text: case PT::Var: {
        if (!p.pick.isEmpty()) {   // keys: chosen on a picture as well
            auto *k = new KeysField(m_c, p.pick, p.label);
            k->setText(v.toString());
            connect(k, &KeysField::edited, this, [this, id](const QString &s) { set(id, s); });
            return k;
        }
        auto *e = new QLineEdit(v.isDouble() ? QString::number(v.toDouble(), 'g', 10) : v.toString());
        if (p.type == PT::Var) e->setPlaceholderText(QStringLiteral("name"));
        connect(e, &QLineEdit::textEdited, this, [this, id](const QString &s) { set(id, s); });
        return e;
    }
    case PT::Pick: {
        auto *b = new QPushButton(QStringLiteral("Pick an element…"));
        b->setIcon(Theme::icon(QStringLiteral("target"), 14));
        connect(b, &QPushButton::clicked, this, [this] {
            const PickedElement e = pickElement(window());
            if (!e.ok) return;
            QJsonObject o = m_values;
            o["win"] = e.win;
            o["name"] = e.name;
            o["type"] = e.type;
            o["id"] = e.id;
            setDef(m_def, o);
            emit changed(m_values);
        });
        return b;
    }
    case PT::Midi: {
        auto *b = new QPushButton(QStringLiteral("Press it on the controller…"));
        b->setIcon(Theme::icon(QStringLiteral("music"), 14));
        connect(b, &QPushButton::clicked, this, [this] {
            MidiLearn l(window());
            if (l.exec() != QDialog::Accepted) return;
            const Midi::Msg m = l.got();
            QJsonObject o = m_values;
            o["kind"] = m.kind == 0xB0 ? QStringLiteral("cc") : m.kind == 0xC0 ? QStringLiteral("program") : QStringLiteral("note");
            o["number"] = m.number;
            o["channel"] = m.channel;
            if (m.kind == 0xB0) {
                // a button that sends 127 and 0 goes up to 64; a knob or fader runs as it moves
                const bool knob = m.value > 0 && m.value < 127;
                o["cc"] = knob ? QStringLiteral("any") : QStringLiteral("up");
                o["value"] = 64;
            }
            o["device"] = m.device;
            setDef(m_def, o);
            emit changed(m_values);
        });
        return b;
    }
    case PT::WebEl: {
        auto *e = new QLineEdit(v.toString());
        connect(e, &QLineEdit::textEdited, this, [this, id](const QString &s) { set(id, s); });
        auto *b = Theme::iconButton(QStringLiteral("target"), QStringLiteral("Pick it on the page"), 14);
        connect(b, &QToolButton::clicked, this, [this, e, id] {
            const QString s = pickOnPage(m_c, window(), m_c->page ? m_c->page() : QString());
            if (s.isEmpty()) return;
            e->setText(s);
            set(id, s);
        });
        return row({e, b});
    }
    case PT::ScriptRef: case PT::VaultRef: case PT::PrinterRef: {
        auto *c = new QuietCombo;
        c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        if (p.type == PT::ScriptRef) {
            c->addItem(QStringLiteral("Choose a script"), QString());
            if (m_c->lib)
                for (const Script &s : std::as_const(m_c->lib->scripts)) c->addItem(s.name, s.id);
        } else if (p.type == PT::VaultRef) {
            c->addItem(QStringLiteral("None"), QString());
            for (const Vault::Entry &e : Vault::list()) c->addItem(e.user.isEmpty() ? e.name : QStringLiteral("%1 (%2)").arg(e.name, e.user), e.name);
            if (!v.toString().isEmpty() && c->findData(v.toString()) < 0) c->addItem(v.toString() + QStringLiteral(" (not on this PC)"), v.toString());
        } else {
            c->setEditable(true);
            c->addItem(QString(), QString());
            for (const QString &s : printers()) c->addItem(s, s);
            c->setCurrentText(v.toString());
            connect(c, &QComboBox::currentTextChanged, this, [this, id](const QString &s) { set(id, s); });
            return c;
        }
        c->setCurrentIndex(qMax(0, c->findData(v.toString())));
        connect(c, &QComboBox::currentIndexChanged, this, [this, id, c] { set(id, c->currentData().toString()); });
        return c;
    }
    case PT::Expr: {
        auto *e = new QLineEdit(v.toString());
        QFont mono(QStringLiteral("Consolas"));
        mono.setPointSizeF(9.5);
        e->setFont(mono);
        const QString tip = p.tip;
        auto verify = [e, tip] {
            const QString err = e->text().trimmed().isEmpty() ? QString() : Expr::check(e->text());
            setBad(e, !err.isEmpty(), err.isEmpty() ? tip : err);
        };
        connect(e, &QLineEdit::textEdited, this, [this, id, verify](const QString &s) {
            verify();
            set(id, s);
        });
        verify();
        auto *fx = Theme::iconButton(QStringLiteral("variable"), QStringLiteral("Insert a function"), 13);
        connect(fx, &QToolButton::clicked, this, [this, fx, e] {
            QMenu menu;
            if (const QStringList vs = m_c->vars ? m_c->vars() : QStringList(); !vs.isEmpty()) {
                QMenu *sub = menu.addMenu(QStringLiteral("Variables"));
                for (const QString &n : vs) sub->addAction(n, e, [e, n] {
                    e->insert(n);
                    e->setFocus();
                    emit e->textEdited(e->text());
                });
                menu.addSeparator();
            }
            QStringList l = Expr::functionHelp();
            for (const char *h : {"pixel(x, y): the colour at a place", "keydown('A')", "winactive('title')", "winexists('title')", "wintitle('')", "winx('') winy('') winw('') winh('')", "running('app.exe')", "mousex()", "mousey()", "screenw()", "screenh()", "idle(): seconds without input", "frames(n): so many frames, in ms", "battery()", "volume()", "profile()", "layer()", "isrunning('macro')", "defined('variable')"}) l << QString::fromLatin1(h);
            l.sort();
            for (QChar letter = QLatin1Char('a'); letter <= QLatin1Char('z'); letter = QChar(letter.unicode() + 1)) {
                QStringList mine = l.filter(QRegularExpression(QStringLiteral("^") + letter));
                if (mine.isEmpty()) continue;
                QMenu *sub = menu.addMenu(QString(letter.toUpper()));
                for (const QString &h : mine) sub->addAction(h, e, [e, h] {
                    e->insert(h.section(QLatin1Char('('), 0, 0) + QStringLiteral("()"));
                    e->cursorBackward(false);
                    e->setFocus();
                    emit e->textEdited(e->text());
                });
            }
            menu.exec(fx->mapToGlobal(QPoint(0, fx->height())));
        });
        return row({e, fx});
    }
    case PT::Lines: case PT::Code: {
        auto *e = new QPlainTextEdit(v.toString());
        e->setTabChangesFocus(p.type == PT::Lines);
        e->setFixedHeight(p.type == PT::Code ? 150 : 84);
        if (p.type == PT::Code) {
            QFont mono(QStringLiteral("Consolas"));
            mono.setPointSizeF(9.5);
            e->setFont(mono);
            e->setLineWrapMode(QPlainTextEdit::NoWrap);
        }
        connect(e, &QPlainTextEdit::textChanged, this, [this, id, e] { set(id, e->toPlainText()); });
        if (p.type == PT::Code) {
            auto *big = new QPushButton(QStringLiteral("Edit in a window…"));
            big->setObjectName(QStringLiteral("linkButton"));
            connect(big, &QPushButton::clicked, this, [this, e] {
                QDialog d(window());
                d.setWindowTitle(QStringLiteral("Edit"));
                d.resize(860, 620);
                auto *l = new QVBoxLayout(&d);
                auto *c = new CodeEdit;
                const QString lang = m_values.value(QStringLiteral("lang")).toString(), shell = m_values.value(QStringLiteral("shell")).toString();
                c->setLang(!lang.isEmpty() ? lang : shell == QLatin1String("cmd") ? QStringLiteral("batch") : shell == QLatin1String("ahk") ? QStringLiteral("ahk2") : !shell.isEmpty() ? shell : QStringLiteral("node"));
                c->setPlainText(e->toPlainText());
                l->addWidget(c, 1);
                if (!lang.isEmpty()) l->addWidget(Theme::dim(Scripts::hint(lang), true));
                auto *b = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
                l->addWidget(b);
                connect(b, &QDialogButtonBox::accepted, &d, &QDialog::accept);
                connect(b, &QDialogButtonBox::rejected, &d, &QDialog::reject);
                c->setFocus();
                if (d.exec() == QDialog::Accepted) e->setPlainText(c->toPlainText());
            });
            auto *w = new QWidget;
            auto *l = new QVBoxLayout(w);
            l->setContentsMargins(0, 0, 0, 0);
            l->setSpacing(2);
            l->addWidget(e);
            l->addWidget(big, 0, Qt::AlignLeft);
            return w;
        }
        return e;
    }
    case PT::Num: {
        auto *e = new NumField(p);
        e->setValue(v);
        e->setMinimumWidth(50);
        connect(e, &NumField::edited, this, [this, id, e] { set(id, e->value()); });
        if (p.suffix.isEmpty()) return e;
        return row({e, Theme::dim(p.time && m_c->inFrames && m_c->inFrames() ? QStringLiteral("frames") : p.suffix)});
    }
    case PT::Check: {
        auto *c = new QCheckBox(p.label);
        c->setChecked(v.toBool());
        connect(c, &QCheckBox::toggled, this, [this, id](bool on) { set(id, on); });
        return c;
    }
    case PT::Choice: case PT::Editable: {
        auto *c = new QuietCombo;
        c->setEditable(p.type == PT::Editable);
        c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        for (const auto &o : p.options) c->addItem(o.second, o.first);
        if (p.type == PT::Editable) {
            c->setCurrentText(v.toString());
            connect(c, &QComboBox::currentTextChanged, this, [this, id](const QString &s) { set(id, s); });
        } else {
            c->setCurrentIndex(qMax(0, c->findData(v.toString())));
            connect(c, &QComboBox::currentIndexChanged, this, [this, id, c] { set(id, c->currentData().toString()); });
        }
        return c;
    }
    case PT::Combo: case PT::Key: {
        auto *k = new KeyField(m_c, p.type == PT::Combo);
        k->setValue(v.toString());
        connect(k, &KeyField::changed, this, [this, id](const QString &s) { set(id, s); });
        return k;
    }
    case PT::Point: {
        const QString ix = id + QLatin1Char('x'), iy = id + QLatin1Char('y');
        Param np;
        np.min = -100000, np.max = 100000;
        auto *x = new NumField(np), *y = new NumField(np);
        x->setValue(m_values.value(ix).isUndefined() ? QJsonValue(0) : m_values.value(ix));
        y->setValue(m_values.value(iy).isUndefined() ? QJsonValue(0) : m_values.value(iy));
        x->setMinimumWidth(40), y->setMinimumWidth(40);
        connect(x, &NumField::edited, this, [this, ix, x] { set(ix, x->value()); });
        connect(y, &NumField::edited, this, [this, iy, y] { set(iy, y->value()); });
        auto *b = Theme::iconButton(QStringLiteral("target"), QStringLiteral("Pick it on the screen"), 14);
        connect(b, &QToolButton::clicked, this, [this, x, y, ix, iy] {
            const auto r = Overlay::pick(Overlay::Point, this);
            if (!r.ok) return;
            // win.click is always measured from the window
            const bool win = m_values.value(QStringLiteral("rel")).toString() == QLatin1String("window") || (m_def && m_def->id == QLatin1String("win.click"));
            const QPoint pt = win ? r.inWindow : r.point;
            x->setValue(pt.x());
            y->setValue(pt.y());
            set(ix, pt.x());
            set(iy, pt.y());
        });
        auto *w = row({x, y, b});
        static_cast<QHBoxLayout *>(w->layout())->setStretch(1, 1);
        return w;
    }
    case PT::Region: {
        auto *e = new QLineEdit(v.toString());
        e->setPlaceholderText(QStringLiteral("All screens"));
        connect(e, &QLineEdit::textEdited, this, [this, id](const QString &s) { set(id, s.trimmed()); });
        auto *b = Theme::iconButton(QStringLiteral("region"), QStringLiteral("Draw it on the screen"), 14);
        connect(b, &QToolButton::clicked, this, [this, e, id] {
            const auto r = Overlay::pick(Overlay::Region, this);
            if (!r.ok) return;
            e->setText(QStringLiteral("%1,%2,%3,%4").arg(r.region.x()).arg(r.region.y()).arg(r.region.width()).arg(r.region.height()));
            set(id, e->text());
        });
        return row({e, b});
    }
    case PT::Gesture: {
        auto *e = new QLineEdit(v.toString());
        e->setPlaceholderText(QStringLiteral("L D R"));
        auto *shown = Theme::dim(Gesture::arrows(Gesture::parse(v.toString())));
        shown->setMinimumWidth(60);
        const auto check = [e, shown] {
            const QStringList s = Gesture::parse(e->text());
            shown->setText(Gesture::arrows(s));
            setBad(e, s.isEmpty());
        };
        check();
        connect(e, &QLineEdit::textEdited, this, [this, id, check](const QString &s) {
            check();
            set(id, s.trimmed());
        });
        auto *b = new QPushButton(QStringLiteral("Draw…"));
        b->setIcon(Theme::icon(QStringLiteral("gesture"), 14));
        connect(b, &QPushButton::clicked, this, [this, e, id, check] {
            GesturePad pad(e->text(), window());
            if (pad.exec() != QDialog::Accepted || pad.shape().isEmpty()) return;
            e->setText(pad.shape());
            check();
            set(id, pad.shape());
        });
        return row({e, shown, b});
    }
    case PT::Color: {
        auto *e = new QLineEdit(v.toString());
        auto *sw = new QToolButton;
        auto paint = [sw, e] {
            const QColor c(e->text().trimmed());
            sw->setStyleSheet(QStringLiteral("QToolButton { background: %1; border: 1px solid BORDER_; min-width: 16px; }").replace(QLatin1String("BORDER_"), Theme::hex("#55555c")).arg(c.isValid() ? c.name() : QStringLiteral("transparent")));
            setBad(e, !c.isValid() && !e->text().contains(QLatin1Char('{')));
        };
        paint();
        connect(e, &QLineEdit::textEdited, this, [this, id, paint](const QString &s) {
            paint();
            set(id, s.trimmed());
        });
        auto put = [this, e, id, paint](const QColor &c) {
            e->setText(c.name().toUpper());
            paint();
            set(id, e->text());
        };
        connect(sw, &QToolButton::clicked, this, [this, e, put] {
            const QColor c = QColorDialog::getColor(QColor(e->text()), this);
            if (c.isValid()) put(c);
        });
        auto *b = Theme::iconButton(QStringLiteral("target"), QStringLiteral("Pick it on the screen"), 14);
        connect(b, &QToolButton::clicked, this, [this, put] {
            const auto r = Overlay::pick(Overlay::Color, this);
            if (r.ok) put(r.color);
        });
        return row({e, sw, b});
    }
    case PT::File: case PT::SaveFile: case PT::Folder: {
        auto *e = new QLineEdit(v.toString());
        connect(e, &QLineEdit::textEdited, this, [this, id](const QString &s) { set(id, s); });
        auto *b = Theme::iconButton(QStringLiteral("folder"), QStringLiteral("Browse…"), 14);
        const PT type = p.type;
        connect(b, &QToolButton::clicked, this, [this, e, id, type] {
            const QString f = type == PT::Folder ? QFileDialog::getExistingDirectory(this, QStringLiteral("Choose a folder"), e->text())
                            : type == PT::SaveFile ? QFileDialog::getSaveFileName(this, QStringLiteral("Choose a file"), e->text(), {}, nullptr, QFileDialog::DontConfirmOverwrite)
                            : QFileDialog::getOpenFileName(this, QStringLiteral("Choose a file"), e->text());
            if (f.isEmpty()) return;
            e->setText(QDir::toNativeSeparators(f));
            set(id, e->text());
        });
        return row({e, b});
    }
    case PT::Image: {
        auto *pic = new QLabel;
        pic->setMinimumHeight(46);
        pic->setAlignment(Qt::AlignCenter);
        pic->setStyleSheet(QStringLiteral("background: %1; border: 1px solid %2; border-radius: 4px;").arg(Theme::FIELD.name(), Theme::BORDER.name()));
        auto showIt = [pic](const QString &s) {
            QImage img;
            if (s.startsWith(QLatin1String("png:"))) img.loadFromData(QByteArray::fromBase64(s.mid(4).toLatin1()), "PNG");
            else if (!s.isEmpty()) img.load(s);
            if (img.isNull()) {
                pic->setPixmap({});
                pic->setText(QStringLiteral("No picture yet"));
            } else pic->setPixmap(QPixmap::fromImage(img.width() > 250 || img.height() > 110 ? img.scaled(250, 110, Qt::KeepAspectRatio, Qt::SmoothTransformation) : img));
        };
        showIt(v.toString());
        auto store = [this, id, showIt](const QImage &img) {
            QByteArray b;
            QBuffer buf(&b);
            buf.open(QIODevice::WriteOnly);
            img.save(&buf, "PNG");
            const QString s = QStringLiteral("png:") + QString::fromLatin1(b.toBase64());
            showIt(s);
            set(id, s);
        };
        auto *cap = new QPushButton(QStringLiteral("Cut out of the screen"));
        auto *file = new QPushButton(QStringLiteral("File…"));
        connect(cap, &QPushButton::clicked, this, [this, store] {
            const auto r = Overlay::pick(Overlay::Picture, this);
            if (r.ok) store(r.image);
        });
        connect(file, &QPushButton::clicked, this, [this, store] {
            const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Choose a picture"), {}, QStringLiteral("Pictures (*.png *.jpg *.jpeg *.bmp *.gif)"));
            const QImage img(f);
            if (!img.isNull()) store(img);
        });
        auto *w = new QWidget;
        auto *l = new QVBoxLayout(w);
        l->setContentsMargins(0, 0, 0, 0);
        l->setSpacing(4);
        l->addWidget(pic);
        l->addWidget(row({cap, file}));
        return w;
    }
    case PT::Window: case PT::Exe: {
        auto *e = new QLineEdit(v.toString());
        e->setPlaceholderText(p.type == PT::Exe ? QStringLiteral("name.exe") : QStringLiteral("The window in front"));
        connect(e, &QLineEdit::textEdited, this, [this, id](const QString &s) { set(id, s); });
        auto *list = Theme::iconButton(QStringLiteral("list"), QStringLiteral("Open windows"), 14);
        auto *aim = Theme::iconButton(QStringLiteral("target"), QStringLiteral("Pick it on the screen"), 14);
        const bool exe = p.type == PT::Exe;
        auto put = [this, e, id](const QString &s) {
            e->setText(s);
            set(id, s);
        };
        connect(list, &QToolButton::clicked, this, [list, exe, put] {
            QMenu menu;
            QStringList seen;
            for (const auto &w : Win::list()) {
                if (exe && seen.contains(w.exe)) continue;
                seen << w.exe;
                if (exe) menu.addAction(w.exe, list, [put, w] { put(w.exe); });
                else {
                    QMenu *m = menu.addMenu(w.title.left(50) + QStringLiteral("   ") + w.exe);
                    m->addAction(QStringLiteral("Any window of ") + w.exe, list, [put, w] { put(Win::specFor(w)); });
                    m->addAction(QStringLiteral("With this title"), list, [put, w] { put(w.title); });
                    m->addAction(QStringLiteral("Both"), list, [put, w] { put(w.title + QLatin1Char(' ') + Win::specFor(w)); });
                }
            }
            menu.exec(list->mapToGlobal(QPoint(0, list->height())));
        });
        connect(aim, &QToolButton::clicked, this, [this, exe, put] {
            const auto r = Overlay::pick(Overlay::Window, this);
            if (!r.ok) return;
            QString s = r.window;
            if (exe && s.startsWith(QLatin1String("exe:"))) s = s.mid(4).remove(QLatin1Char('"'));
            put(s);
        });
        return row({e, list, aim});
    }
    case PT::MacroRef: case PT::ProfileRef: {
        auto *c = new QuietCombo;
        c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        c->addItem(p.type == PT::MacroRef ? (m_c->side.isEmpty() ? QStringLiteral("Choose a macro") : QStringLiteral("Choose a flow")) : QStringLiteral("—"), QString());
        if (m_c->lib) {
            if (p.type == PT::MacroRef) {
                QVector<QPair<QString, QString>> l;
                for (const Macro &m : m_c->lib->macros) l.append({(m.side != m_c->side ? m.flow() ? QStringLiteral("Automation: ") : QStringLiteral("Gaming: ") : QString()) + (m.folder.isEmpty() ? m.name : m.folder + QStringLiteral(" / ") + m.name), m.id});
                std::sort(l.begin(), l.end(), [&](const auto &a, const auto &b) {
                    const bool x = a.first.startsWith(QLatin1String("Automation: ")) || a.first.startsWith(QLatin1String("Gaming: ")), y = b.first.startsWith(QLatin1String("Automation: ")) || b.first.startsWith(QLatin1String("Gaming: "));
                    return x != y ? y : a.first.compare(b.first, Qt::CaseInsensitive) < 0;
                });
                for (const auto &x : l) c->addItem(x.first, x.second);
            } else
                for (const Profile &x : m_c->lib->profiles) c->addItem(x.name, x.id);
        }
        c->setCurrentIndex(qMax(0, c->findData(v.toString())));
        connect(c, &QComboBox::currentIndexChanged, this, [this, id, c] { set(id, c->currentData().toString()); });
        return c;
    }
    case PT::Device: {
        auto *c = new QuietCombo;
        c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        c->addItem(QStringLiteral("Any"), QString());
        const QVector<Device> here = m_c->engine ? m_c->engine->devices().list() : QVector<Device>();
        for (const Device &d : m_c->engine ? m_c->engine->knownDevices() : QVector<Device>())
            if (c->findData(d.id) < 0) c->addItem(Theme::icon(Device::icon(d.kind), 14), d.name + (here.contains(d) ? QString() : QStringLiteral(" (not connected)")), d.id);
        if (!v.toString().isEmpty() && c->findData(v.toString()) < 0) c->addItem(m_c->lib ? m_c->lib->deviceName(v.toString()) : v.toString(), v.toString());
        c->setCurrentIndex(qMax(0, c->findData(v.toString())));
        connect(c, &QComboBox::currentIndexChanged, this, [this, id, c] { set(id, c->currentData().toString()); });
        return c;
    }
    case PT::LayerRef: {
        auto *c = new QuietCombo;
        const Profile *pr = m_c->lib ? m_c->lib->profile(m_c->profileId) : nullptr;
        const int n = pr ? int(pr->layers.size()) : 4;
        for (int i = 0; i < n; ++i) c->addItem(pr ? pr->layers[i].name : QStringLiteral("Layer %1").arg(i), i);
        c->setCurrentIndex(qMax(0, c->findData(v.toInt())));
        connect(c, &QComboBox::currentIndexChanged, this, [this, id, c] { set(id, c->currentData().toInt()); });
        return c;
    }
    case PT::Cond: {
        const Condition c = Condition::fromJson(v.toObject());
        auto *k = new KindForm(m_c, conditionDefs(), true, id == QLatin1String("cond") && p.label == QLatin1String("Only if") ? QStringLiteral("Always") : QStringLiteral("Choose a condition"));
        k->setValue(c.kind, c.p, c.negate);
        connect(k, &KindForm::changed, this, [this, id, k] {
            if (k->kind().isEmpty()) set(id, QJsonObject());
            else set(id, Condition{k->kind(), k->params(), k->negate()}.toJson());
        });
        return k;
    }
    case PT::Func: {
        const Function f = Function::fromJson(v.toObject());
        auto *k = new KindForm(m_c, functionDefs(), false, QStringLiteral("Nothing"));
        k->setValue(f.kind, f.p);
        connect(k, &KindForm::changed, this, [this, id, k] { set(id, k->kind().isEmpty() ? QJsonObject() : Function{k->kind(), k->params()}.toJson()); });
        auto *fr = new QFrame;
        fr->setProperty("panel", true);
        auto *l = new QVBoxLayout(fr);
        l->setContentsMargins(8, 8, 8, 8);
        l->addWidget(k);
        return fr;
    }
    }
    return new QWidget;
}

// ------------------------------------------------------------------------------------------------ KindForm
KindForm::KindForm(FormContext *c, Registry &r, bool negatable, const QString &none, QWidget *parent) : QWidget(parent), m_c(c), m_r(r) {
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(8);
    m_combo = new QuietCombo;
    m_combo->setAccessibleName(none.isEmpty() ? QStringLiteral("What it does") : none);
    m_combo->setMaxVisibleItems(30);
    m_combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    if (!none.isEmpty()) m_combo->addItem(none, QString());
    QString cat;
    auto *model = qobject_cast<QStandardItemModel *>(m_combo->model());
    for (const Def &d : r.all()) {
        if (d.id.isEmpty()) continue;
        if (d.cat != cat && !d.cat.isEmpty()) {
            cat = d.cat;
            m_combo->addItem(cat);
            if (QStandardItem *it = model->item(m_combo->count() - 1)) {
                it->setFlags(Qt::NoItemFlags);
                it->setForeground(Theme::TEXT_DIM);
                it->setFont(Theme::font(Theme::Type::Strong));
            }
        }
        if (d.icon.isEmpty()) m_combo->addItem(d.name, d.id);
        else m_combo->addItem(Theme::icon(d.icon, 14), d.name, d.id);
    }
    if (negatable) {
        m_not = new QuietCombo;
        m_not->addItem(QStringLiteral("is so"), false);
        m_not->addItem(QStringLiteral("isn't so"), true);
        m_not->setFixedWidth(82);
        l->addWidget(row({m_combo, m_not}));
        connect(m_not, &QComboBox::currentIndexChanged, this, [this] {
            m_negate = m_not->currentData().toBool();
            emit changed();
        });
    } else l->addWidget(m_combo);
    m_form = new Form(c);
    l->addWidget(m_form);
    connect(m_combo, &QComboBox::currentIndexChanged, this, [this] {
        m_kind = m_combo->currentData().toString();
        m_form->setDef(m_r.find(m_kind), m_r.defaults(m_kind));
        if (m_not) m_not->setVisible(!m_kind.isEmpty());
        emit changed();
    });
    connect(m_form, &Form::changed, this, &KindForm::changed);
}

void KindForm::setValue(const QString &kind, const QJsonObject &p, bool negate) {
    const QSignalBlocker b(m_combo);
    m_kind = kind;
    m_combo->setCurrentIndex(qMax(0, m_combo->findData(kind)));
    QJsonObject v = m_r.defaults(kind);
    for (auto it = p.begin(); it != p.end(); ++it) v[it.key()] = it.value();
    m_form->setDef(m_r.find(kind), v);
    m_negate = negate;
    if (m_not) {
        const QSignalBlocker b2(m_not);
        m_not->setCurrentIndex(negate ? 1 : 0);
        m_not->setVisible(!kind.isEmpty());
    }
}
