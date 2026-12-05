#include "ui/inspector.h"

#include <QApplication>
#include <QClipboard>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QMenu>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>

#include "auto/check.h"
#include "core/defs.h"
#include "engine/engine.h"
#include "ui/devicepick.h"
#include "ui/speed.h"
#include "ui/timeline.h"
#include "ui/theme.h"

static QScrollArea *scroller(QWidget *body) {
    auto *s = new QScrollArea;
    s->setWidgetResizable(true);
    s->setFrameShape(QFrame::NoFrame);
    s->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    body->setObjectName(QStringLiteral("scrollBody"));
    s->viewport()->setAutoFillBackground(false);
    s->setWidget(body);
    return s;
}

// ---------------------------------------------------------------------------------------------- DelayTools
DelayTools::DelayTools(Document *d) : m_d(d) {
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(8);
    m_label = new QLabel;
    Theme::type(m_label, Theme::Type::Strong);
    l->addWidget(m_label);
    auto line = [&](const QString &name, double def, const QString &suffix, const QString &button, const std::function<void(double)> &fn) {
        auto *r = new QHBoxLayout;
        auto *lb = Theme::dim(name);
        lb->setFixedWidth(84);
        Param p;
        auto *n = new NumField(p);
        n->setValue(def);
        n->setAccessibleName(name);
        auto *b = new QPushButton(button);
        r->addWidget(lb);
        r->addWidget(n, 1);
        auto *u = Theme::dim(suffix);
        if (suffix == QLatin1String("ms")) m_units.append(u);
        if (name.startsWith(QLatin1String("Round"))) m_round = n;
        if (name.startsWith(QLatin1String("All"))) m_same = n;
        if (name.startsWith(QLatin1String("Add"))) m_add = n;
        r->addWidget(u);
        r->addWidget(b);
        l->addLayout(r);
        connect(b, &QPushButton::clicked, this, [n, fn] { fn(n->value().toDouble()); });
        connect(n, &QLineEdit::returnPressed, b, &QPushButton::click);
    };
    line(QStringLiteral("All the same"), 50, QStringLiteral("ms"), QStringLiteral("Set"), [this](double v) {
        apply(QStringLiteral("Set delays"), [v](Action &a) {
            a.p["ms"] = qMax(0.0, v);
            a.p["max"] = 0;
        });
    });
    line(QStringLiteral("Scale"), 50, QStringLiteral("%"), QStringLiteral("Scale"), [this](double v) {
        apply(QStringLiteral("Scale delays"), [v](Action &a) {
            for (const char *k : {"ms", "max"})
                if (a.p.value(QLatin1String(k)).isDouble()) a.p[QLatin1String(k)] = std::round(qMax(0.0, a.p.value(QLatin1String(k)).toDouble() * v / 100));
        });
    });
    line(QStringLiteral("Add"), 10, QStringLiteral("ms"), QStringLiteral("Add"), [this](double v) {
        apply(QStringLiteral("Add to delays"), [v](Action &a) {
            for (const char *k : {"ms", "max"})
                if (a.p.value(QLatin1String(k)).toDouble() > 0 || (k[1] == 's' && a.p.value(QLatin1String(k)).isDouble())) a.p[QLatin1String(k)] = qMax(0.0, a.p.value(QLatin1String(k)).toDouble() + v);
        });
    });
    line(QStringLiteral("Vary by ±"), 20, QStringLiteral("%"), QStringLiteral("Vary"), [this](double v) {
        apply(QStringLiteral("Randomise delays"), [v](Action &a) {
            if (!a.p.value("ms").isDouble()) return;
            const double m = a.p.value("max").toDouble() > a.p.value("ms").toDouble() ? (a.p.value("ms").toDouble() + a.p.value("max").toDouble()) / 2 : a.p.value("ms").toDouble();
            a.p["ms"] = std::round(m * (1 - qBound(0.0, v, 100.0) / 100));
            a.p["max"] = std::round(m * (1 + v / 100));
        });
    });
    line(QStringLiteral("Round to"), 10, QStringLiteral("ms"), QStringLiteral("Round"), [this](double v) {
        if (v <= 0) return;
        apply(QStringLiteral("Round delays"), [v](Action &a) {
            if (a.p.value("ms").isDouble()) a.p["ms"] = std::round(a.p.value("ms").toDouble() / v) * v;
        });
    });
    auto *r = new QHBoxLayout;
    auto *copy = new QPushButton(QStringLiteral("Copy the times"));
    auto *paste = new QPushButton(QStringLiteral("Paste times"));
    paste->setToolTip(QStringLiteral("A list of numbers: the first is for the first delay, and so on"));
    r->addWidget(copy);
    r->addWidget(paste);
    l->addLayout(r);
    auto *del = new QPushButton(QStringLiteral("Remove these delays"));
    l->addWidget(del);
    connect(copy, &QPushButton::clicked, this, [this] {
        QStringList s;
        for (const int i : std::as_const(m_rows)) s << D::n(m_d->actions()[i].p, "ms");
        QApplication::clipboard()->setText(s.join(QLatin1Char('\n')));
    });
    connect(paste, &QPushButton::clicked, this, [this] {
        const QStringList s = QApplication::clipboard()->text().split(QRegularExpression(QStringLiteral("[\\s,;]+")), Qt::SkipEmptyParts);
        int k = 0;
        apply(QStringLiteral("Paste delays"), [&](Action &a) {
            bool ok = false;
            const double v = k < s.size() ? s[k++].toDouble(&ok) : 0;
            if (ok && v >= 0) a.p["ms"] = v, a.p["max"] = 0;
        });
    });
    connect(del, &QPushButton::clicked, this, [this] { m_d->remove(m_rows); });
}

void DelayTools::setRows(const QVector<int> &rows) {
    m_rows = rows;
    const Playback p = m_d->play();
    if (p.frames != m_frames) {
        m_frames = p.frames;
        for (QLabel *u : std::as_const(m_units)) u->setText(m_frames ? QStringLiteral("frames") : QStringLiteral("ms"));
        if (m_round) m_round->setValue(m_frames ? 2 : 10);
        if (m_same) m_same->setValue(m_frames ? 3 : 50);
        if (m_add) m_add->setValue(m_frames ? 1 : 10);
    }
    double t = 0;
    for (const int i : rows) t += Frames::duration(m_d->actions()[i], p);
    m_label->setText(QStringLiteral("%1 delays, %2 in all").arg(rows.size()).arg(p.frames ? Frames::text(t) : D::ms(t)));
}

void DelayTools::apply(const QString &what, const std::function<void(Action &)> &fn) {
    Actions a = m_d->actions();
    QSet<quint32> sel;
    for (const int i : std::as_const(m_rows)) {
        fn(a[i]);
        sel.insert(a[i].uid);
    }
    m_d->apply(what, a, sel);
}

// ----------------------------------------------------------------------------------------------- Inspector
Inspector::Inspector(FormContext *c, Document *d, QWidget *parent) : QWidget(parent), m_c(c), m_d(d) {
    setObjectName(QStringLiteral("inspector"));
    setAttribute(Qt::WA_StyledBackground);
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(0);
    m_tabs = new QTabBar;
    m_tabs->setObjectName(QStringLiteral("innerTabs"));
    m_tabs->setProperty("rule", true);
    m_tabs->setAttribute(Qt::WA_StyledBackground);
    m_tabs->setDrawBase(false);
    m_tabs->setExpanding(false);
    m_tabs->addTab(QStringLiteral("Action"));
    m_tabs->addTab(c->side.isEmpty() ? QStringLiteral("Macro") : QStringLiteral("Flow"));
    l->addWidget(m_tabs);
    m_stack = new QStackedWidget;
    l->addWidget(m_stack, 1);

    // ---- the action
    auto *body = new QWidget;
    auto *v = new QVBoxLayout(body);
    v->setContentsMargins(14, 12, 14, 14);
    v->setSpacing(10);
    m_empty = Theme::dim(QStringLiteral("Select an action to change it.\n\nSelect several delays to change them together."), true);
    m_empty->setAlignment(Qt::AlignCenter);
    v->addWidget(m_empty);
    m_actionBox = new QWidget;
    auto *ab = new QVBoxLayout(m_actionBox);
    ab->setContentsMargins(0, 0, 0, 0);
    ab->setSpacing(10);
    auto *head = new QHBoxLayout;
    m_icon = new QLabel;
    m_icon->setFont(Theme::iconFont(18));
    m_name = new QLabel;
    Theme::type(m_name, Theme::Type::Subtitle);
    head->addWidget(m_icon);
    head->addWidget(m_name, 1);
    ab->addLayout(head);
    m_hint = Theme::dim({}, true);
    ab->addWidget(m_hint);
    m_atRow = new QWidget;
    auto *al = new QHBoxLayout(m_atRow);
    al->setContentsMargins(0, 0, 0, 0);
    auto *atLabel = Theme::dim(QStringLiteral("At frame"));
    atLabel->setFixedWidth(96);
    Param atp;
    atp.min = 1;
    m_at = new NumField(atp);
    m_at->setAccessibleName(QStringLiteral("At frame"));
    m_at->setToolTip(QStringLiteral("When it happens, counted from 1. What comes after it stays where it is, as long as there is room"));
    al->addWidget(atLabel);
    al->addWidget(m_at, 1);
    ab->addWidget(m_atRow);
    m_form = new Form(c);
    ab->addWidget(m_form);
    auto *g = new QGroupBox(QStringLiteral("This action"));
    auto *gl = new QVBoxLayout(g);
    m_on = new QCheckBox(QStringLiteral("On"));
    m_bp = new QCheckBox(QStringLiteral("Breakpoint"));
    auto *checks = new QHBoxLayout;
    checks->addWidget(m_on);
    checks->addWidget(m_bp);
    checks->addStretch(1);
    gl->addLayout(checks);
    m_note = new QLineEdit;
    m_note->setPlaceholderText(QStringLiteral("Note"));
    gl->addWidget(m_note);
    ab->addWidget(g);
    v->addWidget(m_actionBox);
    m_delays = new DelayTools(d);
    v->addWidget(m_delays);
    v->addStretch(1);
    m_stack->addWidget(scroller(body));
    m_macroScroll = new QScrollArea;
    m_macroScroll->setWidgetResizable(true);
    m_macroScroll->setFrameShape(QFrame::NoFrame);
    m_macroScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_stack->addWidget(m_macroScroll);
    connect(m_tabs, &QTabBar::currentChanged, m_stack, &QStackedWidget::setCurrentIndex);
    connect(m_tabs, &QTabBar::currentChanged, this, &Inspector::tabChanged);

    connect(m_form, &Form::changed, this, [this](const QJsonObject &p) {
        m_self = true;
        m_d->setParams(m_d->rowOf(m_uid), p);
        m_self = false;
    });
    auto edit = [this](const QString &what, const std::function<void(Action &)> &fn, int merge = -1) {
        const int r = m_d->rowOf(m_uid);
        if (r < 0) return;
        Actions a = m_d->actions();
        fn(a[r]);
        m_self = true;
        m_d->apply(what, a, {m_uid}, merge);
        m_self = false;
    };
    connect(m_at, &NumField::edited, this, [this] {
        const int r = m_d->rowOf(m_uid);
        const QJsonValue v = m_at->value();
        if (r < 0 || !v.isDouble()) return;
        Actions a = m_d->actions();
        const double want = v.toDouble() - 1 - Frames::times(a, m_d->play()).value(r);
        if (std::abs(want) < 0.5) return;
        const auto rowOf = [&] {
            for (int i = 0; i < a.size(); ++i)
                if (a[i].uid == m_uid) return i;
            return -1;
        };
        const double did = TimelineEdit::shift(a, r, want, false);
        if (std::abs(want - did) >= 0.5) TimelineEdit::shift(a, rowOf(), want - did, true);  // no room: what follows moves along
        m_self = true;
        m_d->apply(QStringLiteral("Move in time"), a, {m_uid}, 0x20000000);
        m_self = false;
    });
    connect(m_on, &QCheckBox::clicked, this, [edit](bool on) { edit(on ? QStringLiteral("Turn on") : QStringLiteral("Turn off"), [on](Action &a) { a.on = on; }); });
    connect(m_bp, &QCheckBox::clicked, this, [edit](bool on) { edit(QStringLiteral("Breakpoint"), [on](Action &a) { a.bp = on; }); });
    connect(m_note, &QLineEdit::textEdited, this, [edit](const QString &s) { edit(QStringLiteral("Note"), [s](Action &a) { a.note = s; }, 7); });
    connect(d, &Document::opened, this, [this] {
        m_openTrigger.clear();
        m_openCond = -1;
        setRows({});
        reloadMacro();
    });
    connect(d, &Document::unitChanged, this, &Inspector::reloadMacro, Qt::QueuedConnection);  // it was chosen in there
    setRows({});
    reloadMacro();
}

void Inspector::showMacro() { m_tabs->setCurrentIndex(1); }
void Inspector::showAction() { m_tabs->setCurrentIndex(0); }

void Inspector::setRows(const QVector<int> &rows) {
    if (m_self) return;  // it was edited right here
    bool delays = rows.size() > 1;
    for (const int r : rows) delays &= m_d->actions()[r].type == QLatin1String("delay");
    QVector<int> only;
    if (!delays && rows.size() > 1)
        for (const int r : rows)
            if (m_d->actions()[r].type == QLatin1String("delay")) only.append(r);
    const bool one = rows.size() == 1;
    m_empty->setVisible(!one && !delays && only.size() < 2);
    m_empty->setText(rows.size() > 1 ? QStringLiteral("%1 actions are selected.").arg(rows.size()) : QStringLiteral("Select an action to change it.\n\nSelect several delays to change them together."));
    m_actionBox->setVisible(one);
    m_delays->setVisible(delays || only.size() > 1);
    if (delays || only.size() > 1) m_delays->setRows(delays ? rows : only);
    if (!one) {
        m_uid = 0;
        return;
    }
    const Action &a = m_d->actions()[rows.first()];
    const bool same = a.uid == m_uid;
    m_uid = a.uid;
    const Def *d = actionDefs().find(a.type);
    m_icon->setText(Theme::glyph(d ? d->icon : QStringLiteral("warning")));
    m_icon->setStyleSheet(QStringLiteral("color: %1;").arg((d ? Theme::category(d->cat) : Theme::ERROR_).name()));
    m_name->setText(d ? d->name : a.type);
    m_hint->setText(d ? d->tip : QString());
    m_hint->setVisible(d && !d->tip.isEmpty());
    m_on->setChecked(a.on);
    m_bp->setChecked(a.bp);
    if (m_note->text() != a.note) m_note->setText(a.note);
    QJsonObject v = actionDefs().defaults(a.type);
    for (auto it = a.p.begin(); it != a.p.end(); ++it) v[it.key()] = it.value();
    const Playback play = m_d->play();
    const bool frames = play.frames && !play.max;
    if (!same || m_form->values() != v || frames != m_framesShown) m_form->setDef(d, v);
    m_framesShown = frames;
    m_atRow->setVisible(frames && a.type != QLatin1String("delay") && a.type != QLatin1String("wait.frame") && d && d->block != Block::Close && d->block != Block::Mid);
    if (frames && !m_at->hasFocus()) m_at->setValue(std::floor(Frames::times(m_d->actions(), play).value(rows.first())) + 1);
}

void Inspector::touch() { m_d->library()->touch(); }

void Inspector::reloadMacro() {
    const int scroll = m_macroScroll->verticalScrollBar()->value();
    buildMacro();
    QMetaObject::invokeMethod(this, [this, scroll] { m_macroScroll->verticalScrollBar()->setValue(scroll); }, Qt::QueuedConnection);
}

void Inspector::addTrigger(const QString &kind) {
    Macro *m = m_d->macro();
    if (!m) return;
    Trigger t{newId(), kind, triggerDefs().defaults(kind), true};
    m->triggers.append(t);
    m_openTrigger = t.id;
    touch();
    showMacro();
    reloadMacro();
}

void Inspector::buildMacro() {
    auto *body = new QWidget;
    body->setObjectName(QStringLiteral("scrollBody"));
    auto *v = new QVBoxLayout(body);
    v->setContentsMargins(14, 12, 14, 14);
    v->setSpacing(10);
    Macro *m = m_d->macro();
    const QString id = m_d->id();
    const bool flow = !m_c->side.isEmpty();
    m_findings = nullptr;
    m_found.clear();
    if (!m) {
        auto *e = Theme::dim(flow ? QStringLiteral("No flow is open.") : QStringLiteral("No macro is open."));
        e->setAlignment(Qt::AlignCenter);
        v->addWidget(e);
        v->addStretch(1);
        m_macroScroll->setWidget(body);
        return;
    }
    auto mac = [this, id] { return m_d->library()->macro(id); };

    // ---- what the check found
    if (flow) {
        auto *fg = new QGroupBox(QStringLiteral("Check"));
        m_findings = new QVBoxLayout(fg);
        m_findings->setSpacing(4);
        v->addWidget(fg);
        showFindings();
    }

    // ---- triggers
    auto *tg = new QGroupBox(QStringLiteral("Triggers"));
    auto *tl = new QVBoxLayout(tg);
    QList<QPushButton *> titles;  // two lines each
    tl->setSpacing(6);
    if (m->triggers.isEmpty()) tl->addWidget(Theme::dim(flow ? QStringLiteral("Nothing starts this flow by itself yet. Give it a time, a folder, a mail, a key…") : QStringLiteral("Nothing starts this macro yet. Give it a key, a time, a program…"), true));
    for (const Trigger &t : std::as_const(m->triggers)) {
        const Def *d = triggerDefs().find(t.kind);
        auto *card = new QFrame;
        card->setProperty("panel", true);
        auto *cl = new QVBoxLayout(card);
        cl->setContentsMargins(8, 4, 4, 4);
        cl->setSpacing(6);
        auto *h = new QHBoxLayout;
        auto *on = new QCheckBox;
        on->setChecked(t.on);
        auto *ic = new QLabel(Theme::glyph(d ? d->icon : QStringLiteral("warning")));
        ic->setFont(Theme::iconFont(14));
        ic->setStyleSheet(QStringLiteral("color: %1;").arg(Theme::ACCENT.name()));
        auto *txt = new QPushButton((d ? d->name : t.kind) + QStringLiteral("\n") + triggerDefs().summary(t.kind, t.p, m_d->library()));
        txt->setStyleSheet(QStringLiteral("QPushButton { text-align: left; background: transparent; border: none; padding: 4px; }"));
        txt->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        txt->setToolTip(triggerDefs().summary(t.kind, t.p, m_d->library()));
        titles << txt;
        auto *del = Theme::iconButton(QStringLiteral("close"), QStringLiteral("Remove"), 11);
        h->addWidget(on);
        h->addWidget(ic);
        h->addWidget(txt, 1);
        h->addWidget(del);
        cl->addLayout(h);
        const QString tid = t.id;
        auto find = [mac, tid]() -> Trigger * {
            if (Macro *x = mac())
                for (Trigger &y : x->triggers)
                    if (y.id == tid) return &y;
            return nullptr;
        };
        connect(on, &QCheckBox::toggled, this, [this, find](bool o) {
            if (Trigger *x = find()) x->on = o, touch();
        });
        connect(txt, &QPushButton::clicked, this, [this, tid] {
            m_openTrigger = m_openTrigger == tid ? QString() : tid;
            reloadMacro();
        });
        connect(del, &QToolButton::clicked, this, [this, mac, tid] {
            if (Macro *x = mac()) x->triggers.removeIf([&](const Trigger &y) { return y.id == tid; });
            touch();
            reloadMacro();
        });
        if (m_openTrigger == t.id) {
            auto *k = new KindForm(m_c, triggerDefs(), false, {});
            k->setValue(t.kind, t.p);
            cl->addWidget(k);
            cl->setContentsMargins(8, 4, 8, 8);
            connect(k, &KindForm::changed, this, [this, k, find, txt, ic] {
                Trigger *x = find();
                if (!x) return;
                x->kind = k->kind();
                x->p = k->params();
                const Def *d = triggerDefs().find(x->kind);
                txt->setText((d ? d->name : x->kind) + QStringLiteral("\n") + triggerDefs().summary(x->kind, x->p, m_d->library()));
                ic->setText(Theme::glyph(d ? d->icon : QString()));
                touch();
            });
            if (t.kind == QLatin1String("hook")) {
                auto *row = new QWidget;
                auto *rl = new QHBoxLayout(row);
                rl->setContentsMargins(0, 0, 0, 0);
                auto *where = new QLineEdit;
                where->setReadOnly(true);
                where->setAccessibleName(QStringLiteral("Address"));
                where->setPlaceholderText(QStringLiteral("Its address appears once it's on"));
                auto *cp = Theme::iconButton(QStringLiteral("copy"), QStringLiteral("Copy the address"), 13);
                rl->addWidget(where, 1);
                rl->addWidget(cp);
                cl->addWidget(row);
                auto *look = new QTimer(where);
                const auto fill = [this, find, where] {
                    const Trigger *x = find();
                    where->setText(x && x->on ? m_c->engine->hookAddress(x->p.value("name").toString()) : QString());
                };
                connect(look, &QTimer::timeout, where, fill);
                look->start(700);
                fill();
                connect(cp, &QToolButton::clicked, this, [where] { QApplication::clipboard()->setText(where->text()); });
            }
        }
        tl->addWidget(card);
    }
    auto *add = new QPushButton(QStringLiteral("Add trigger"));
    auto *menu = new QMenu(add);
    QString cat;
    for (const Def &d : triggerDefs().all()) {
        if (flow ? d.id == QLatin1String("pad") || d.id == QLatin1String("corner") : d.side == QLatin1String("auto")) continue;
        if (d.cat != cat) {
            if (!cat.isEmpty()) menu->addSeparator();
            cat = d.cat;
        }
        menu->addAction(Theme::icon(d.icon, 14), d.name, this, [this, k = d.id] { addTrigger(k); });
    }
    add->setMenu(menu);
    tl->addWidget(add);
    v->addWidget(tg);

    // ---- how a flow runs
    if (flow) {
        auto *hg = new QGroupBox(QStringLiteral("How it runs"));
        auto *hl = new QVBoxLayout(hg);
        static Def runDef;
        runDef = Def();
        runDef.params = {P::of(PT::Window, "into", "Send to").hint("A window or program in the background: its keys, text and clicks go there as window messages, wherever it is and whatever is in front, and your keyboard and mouse stay yours. Works with most ordinary programs; most games don't take it. Empty: real input, to the window in front"),
                         P::of(PT::MacroRef, "onFail", "When it fails, run"), P::num("limit", "Stop it after", 0).sfx("s").range(0, 1e7).hint("0: it may take as long as it likes"), P::check("picture", "Keep a picture of the screen when it fails").hint("Runs shows it. Off for flows with things on the screen that nobody else should see"),
                         P::choice("again", "Started again while running", {{"ignore", "Ignore it"}, {"restart", "Start over"}, {"stop", "Stop"}, {"queue", "Run again afterwards"}, {"parallel", "Run side by side"}})};
        auto *hf = new Form(m_c);
        hf->setDef(&runDef, {{"into", m->play.into}, {"onFail", m->onFail}, {"limit", m->limit}, {"picture", m->picture}, {"again", m->play.toJson().value("again").toString(QStringLiteral("ignore"))}});
        hl->addWidget(hf);
        connect(hf, &Form::changed, this, [this, mac](const QJsonObject &o) {
            Macro *x = mac();
            if (!x) return;
            x->onFail = o.value("onFail").toString() == x->id ? QString() : o.value("onFail").toString();
            x->limit = qMax(0.0, o.value("limit").toDouble());
            x->picture = o.value("picture").toBool();
            QJsonObject p = x->play.toJson();
            p["again"] = o.value("again");
            p["into"] = o.value("into").toString().trimmed();
            x->play = Playback::fromJson(p);
            touch();
        });
        v->addWidget(hg);
    }

    // ---- playback
    auto *pg = new QGroupBox(QStringLiteral("Playback"));
    if (flow) pg->hide();  // never show() what has no place yet: without a parent it opens as a window of its own, for a moment
    auto *pl = new QVBoxLayout(pg);
    Def pd;
    pd.params = {P::of(PT::Window, "into", "Send to").hint("A window or program in the background: its keys, text and clicks go there as window messages, wherever it is and whatever is in front, and your keyboard and mouse stay yours. Works with most ordinary programs; most games don't take it. Empty: real input, to the window in front"),
                 P::choice("mode", "Mode", {{"once", "Play once"}, {"count", "Play a number of times"}, {"hold", "Play while pressed"}, {"toggle", "Toggle: press to start, press to stop"}, {"sequence", "Press / hold / release parts"}, {"cycle", "Next step per press"}}),
                 P::num("count", "Times", 2).range(1, 1e6).when("mode=count"),
                 P::num("gapMin", "Pause between", 0).timed().range(0, 1e7).when("mode=count|hold|toggle|sequence"),
                 P::num("gapMax", "up to", 0).timed().range(0, 1e7).when("mode=count|hold|toggle|sequence").hint("More than the first number: a random time between the two"),
                 P::check("finishPass", "Finish the pass when stopped").when("mode=hold|toggle"),
                 P::check("max", "As fast as Windows allows").hint("No delays and no holding: every key and click is sent at once, in batches. Many games and programs miss presses that are shorter than one of their frames (17 ms at 60 a second)"),
                 P::choice("cap", "Limit", {{"auto", "Automatic for this PC"}, {"own", "My own"}, {"none", "None"}}).when("max=true").hint("Automatic: the fastest speed at which nothing got lost when this PC was measured"),
                 P::num("rate", "At most", 1000).sfx("inputs/s").range(0, 1e7).when("max=true&cap=own").hint("A press and its release are two inputs. 0: no limit"),
                 P::check("light", "Even faster: own keyboard hook out").when("max=true").hint("About twice as many inputs get through. For long macros: after the first 1000 inputs Keyrondo takes its keyboard hook out until the macro ends. Meanwhile the stop key and, for a toggle, the macro's own key work; other hotkeys, bindings and snippets wait. Not while a key is held"),
                 P::choice("unit", "Timing", {{"ms", "Milliseconds"}, {"frames", "Frames"}}).when("max!=true").hint("Frames: every time in this macro is a whole number of a game's pictures, frame 1, frame 16. The times that are there are converted"),
                 P::choice("fpsFrom", "Frame rate", {{"auto", "The game's"}, {"live", "Real pictures"}, {"own", "My own"}}).when("unit=frames&max!=true").hint("The game's: the rate of the game in front, as it was scanned or entered by hand. Real pictures: counts the pictures the game really draws, also when its frame rate changes; where they can't be read, as The game's"),
                 P::num("fps", "Frames", 60).sfx("a second").range(1, 1000).when("unit=frames&max!=true").hint("My own: what the game is capped at. Otherwise: for programs whose frame rate isn't known"),
                 P::check("game", "Not faster than a game can take", true).hint("In a game that has been scanned (Macro › Speed of games), keys stay down and up for as long as the game needs to notice them. Off: this macro doesn't care"),
                 P::num("speed", "Speed", 100).sfx("%").range(1, 10000).when("max!=true"),
                 P::choice("again", "Started again while running", {{"ignore", "Ignore it"}, {"restart", "Start over"}, {"stop", "Stop"}, {"queue", "Run again afterwards"}, {"parallel", "Run side by side"}}).when("mode!=toggle"),
                 P::check("releaseMods", "Let go of the trigger's Ctrl, Alt… first", true)};
    static Def playDef;
    playDef = pd;
    auto *pf = new Form(m_c);
    QJsonObject pv;
    for (const Param &x : pd.params) pv[x.id] = x.def;
    const QJsonObject have = m->play.toJson();
    for (auto it = have.begin(); it != have.end(); ++it) pv[it.key()] = it.value();
    pf->setDef(&playDef, pv);
    pl->addWidget(pf);
    auto *capRow = new QWidget;
    auto *capLay = new QHBoxLayout(capRow);
    capLay->setContentsMargins(0, 0, 0, 0);
    auto *capLabel = Theme::dim({});
    auto *capGo = new QPushButton(QStringLiteral("Measure…"));
    capGo->setObjectName(QStringLiteral("linkButton"));
    capLay->addWidget(capLabel, 1);
    capLay->addWidget(capGo);
    pl->addWidget(capRow);
    connect(capGo, &QPushButton::clicked, this, [this] { emit m_c->engine->wantSpeedDialog(); });
    auto capHint = [this, capRow, capLabel](const QJsonObject &o) {
        const QString cap = o.value("cap").toString();
        capRow->setVisible(o.value("max").toBool() && (cap.isEmpty() || cap == QLatin1String("auto")));
        capLabel->setText(QStringLiteral("Automatic: ") + capText(m_d->library(), o.value("light").toBool()));
    };
    auto *fpsRow = new QWidget;
    auto *fpsLay = new QHBoxLayout(fpsRow);
    fpsLay->setContentsMargins(0, 0, 0, 0);
    auto *fpsLabel = Theme::dim({}, true);
    auto *fpsGo = new QPushButton(QStringLiteral("Measure…"));
    fpsGo->setObjectName(QStringLiteral("linkButton"));
    fpsLay->addWidget(fpsLabel, 1);
    fpsLay->addWidget(fpsGo);
    pl->addWidget(fpsRow);
    connect(fpsGo, &QPushButton::clicked, this, [this] { emit m_c->engine->wantGameSpeeds(); });
    auto fpsHint = [this, fpsRow, fpsLabel](const QJsonObject &o) {
        const bool own = o.value("fpsFrom").toString() == QLatin1String("own"), real = o.value("fpsFrom").toString() == QLatin1String("live");
        fpsRow->setVisible(o.value("unit").toString() == QLatin1String("frames") && !o.value("max").toBool());
        QStringList known;
        for (const GameSpeed &g : m_d->library()->gameSpeeds())
            if (g.rate() > 0) known << QStringLiteral("%1 %2%3").arg(g.name.left(22), Frames::rate(g.rate()), g.isSteady() ? QString() : QStringLiteral(" (not steady)"));
        const double fps = qMax(1.0, o.value("fps").toDouble(60));
        if (real && !m_d->library()->liveFrames()) fpsLabel->setText(QStringLiteral("Real pictures are turned off under Speed of games"));
        else if (real) fpsLabel->setText(QStringLiteral("Read while it plays. If that isn't possible: ") + (known.isEmpty() ? Frames::rate(fps) : known.mid(0, 3).join(QStringLiteral(" · ")) + QStringLiteral(" · elsewhere ") + Frames::rate(fps)));
        else fpsLabel->setText(own ? QStringLiteral("One frame: %1 ms").arg(QString::number(1000 / fps, 'f', 2)) : known.isEmpty() ? QStringLiteral("No game's frame rate is known yet: %1 everywhere").arg(Frames::rate(fps)) : known.mid(0, 4).join(QStringLiteral(" · ")) + QStringLiteral(" · elsewhere ") + Frames::rate(fps));
    };
    fpsHint(pv);
    connect(m_d->library(), &Library::changed, fpsRow, [fpsHint, pf] { fpsHint(pf->values()); });
    capHint(pv);
    connect(m_d->library(), &Library::changed, capRow, [capHint, pf] { capHint(pf->values()); });
    auto *modeHint = Theme::dim({}, true);
    auto hint = [modeHint](const QString &mode) {
        modeHint->setText(mode == QLatin1String("sequence") ? QStringLiteral("Split the macro with Section actions: what happens when the key is pressed, while it's held, and when it's let go.")
                          : mode == QLatin1String("cycle") ? QStringLiteral("Split the macro with Section actions. Each press plays the next part.") : QString());
        modeHint->setVisible(!modeHint->text().isEmpty());
    };
    hint(pv.value("mode").toString());
    pl->addWidget(modeHint);
    connect(pf, &Form::changed, this, [this, mac, hint, capHint, fpsHint](const QJsonObject &o) {
        if (Macro *x = mac()) {
            const Playback before = x->play;
            const bool was = before.max;
            x->play = Playback::fromJson(o);
            const bool frames = x->play.frames;
            x->play.frames = before.frames;
            capHint(o);
            fpsHint(o);
            if (frames != before.frames) m_d->setFrames(frames);  // converts what is there; can be undone
            else if (x->play.fps != before.fps || x->play.max != before.max) m_d->refresh();
            if (!was && x->play.max) emit m_c->engine->wantMeasure();
            hint(o.value("mode").toString());
            touch();
        }
    });
    if (flow) delete pg;
    else v->addWidget(pg);

    // ---- conditions
    auto *cg = new QGroupBox(QStringLiteral("Only if"));
    auto *cl = new QVBoxLayout(cg);
    for (int i = 0; i < m->constraints.size(); ++i) {
        const Condition &c = m->constraints[i];
        auto *card = new QFrame;
        card->setProperty("panel", true);
        auto *l = new QHBoxLayout(card);
        l->setContentsMargins(8, 8, 4, 8);
        auto *k = new KindForm(m_c, conditionDefs(), true, {});
        k->setValue(c.kind, c.p, c.negate);
        auto *del = Theme::iconButton(QStringLiteral("close"), QStringLiteral("Remove"), 11);
        l->addWidget(k, 1);
        l->addWidget(del, 0, Qt::AlignTop);
        connect(k, &KindForm::changed, this, [this, mac, i, k] {
            Macro *x = mac();
            if (x && i < x->constraints.size()) {
                x->constraints[i] = Condition{k->kind(), k->params(), k->negate()};
                touch();
            }
        });
        connect(del, &QToolButton::clicked, this, [this, mac, i] {
            if (Macro *x = mac(); x && i < x->constraints.size()) x->constraints.removeAt(i);
            touch();
            reloadMacro();
        });
        cl->addWidget(card);
    }
    auto *addc = new QPushButton(QStringLiteral("Add condition"));
    cl->addWidget(addc);
    connect(addc, &QPushButton::clicked, this, [this, mac] {
        if (Macro *x = mac()) x->constraints.append(Condition{QStringLiteral("active"), conditionDefs().defaults(QStringLiteral("active")), false});
        touch();
        reloadMacro();
    });
    v->addWidget(cg);

    // ---- devices
    auto *dg = new QGroupBox(QStringLiteral("Devices"));
    auto *dl = new QVBoxLayout(dg);
    auto *rules = new DeviceRulesBox(m_c, [mac]() -> DeviceRules * {
        Macro *x = mac();
        return x ? &x->devices : nullptr;
    });
    connect(rules, &DeviceRulesBox::changed, this, &Inspector::touch);
    dl->addWidget(rules);
    if (flow) delete dg;
    else v->addWidget(dg);

    // ---- profiles and notes
    auto *og = new QGroupBox(flow ? QStringLiteral("Flow") : QStringLiteral("Macro"));
    auto *ol = new QVBoxLayout(og);
    auto *on = new QCheckBox(QStringLiteral("On"));
    on->setChecked(m->on);
    connect(on, &QCheckBox::toggled, this, [this, mac](bool o) {
        if (Macro *x = mac()) x->on = o, touch();
    });
    ol->addWidget(on);
    auto *prof = new QPushButton;
    auto label = [prof, mac, this] {
        QStringList n;
        if (Macro *x = mac())
            for (const QString &pid : x->profiles)
                if (const Profile *p = m_d->library()->profile(pid)) n << p->name;
        prof->setText(n.isEmpty() ? QStringLiteral("In every profile") : QStringLiteral("Only in: ") + n.join(QStringLiteral(", ")));
    };
    label();
    auto *pm = new QMenu(prof);
    connect(pm, &QMenu::aboutToShow, this, [this, pm, mac, label] {
        pm->clear();
        for (const Profile &p : std::as_const(m_d->library()->profiles)) {
            QAction *a = pm->addAction(p.name);
            a->setCheckable(true);
            a->setChecked(mac() && mac()->profiles.contains(p.id));
            connect(a, &QAction::toggled, this, [this, mac, label, pid = p.id](bool o) {
                if (Macro *x = mac()) {
                    x->profiles.removeAll(pid);
                    if (o) x->profiles.append(pid);
                    touch();
                    label();
                }
            });
        }
    });
    prof->setMenu(pm);
    ol->addWidget(prof);
    auto *note = new QPlainTextEdit(m->note);
    note->setPlaceholderText(QStringLiteral("Notes"));
    note->setFixedHeight(70);
    connect(note, &QPlainTextEdit::textChanged, this, [this, mac, note] {
        if (Macro *x = mac()) x->note = note->toPlainText(), touch();
    });
    ol->addWidget(note);
    ol->addWidget(Theme::dim(QStringLiteral("%1 %2 times").arg(flow ? QStringLiteral("Run") : QStringLiteral("Played")).arg(m->runs)));
    v->addWidget(og);
    v->addStretch(1);
    m_macroScroll->setWidget(body);
    // a trigger's name and what it is, in full: the card's row is otherwise as high as before the font was applied, one line
    for (QPushButton *t : std::as_const(titles)) {
        t->ensurePolished();
        t->setMinimumHeight(t->sizeHint().height());
    }
}

void Inspector::showFindings() {
    const Macro *m = m_d->macro();
    if (!m || !m_findings) return;
    const QVector<Finding> all = FlowCheck::check(*m, m_d->library());
    QString key;
    for (const Finding &f : all) key += QString::number(f.level) + QString::number(f.uid) + f.text + QLatin1Char('|');
    if (key == m_found && m_findings->count()) return;
    m_found = key;
    while (QLayoutItem *i = m_findings->takeAt(0)) {
        if (i->widget()) i->widget()->deleteLater();
        delete i;
    }
    if (all.isEmpty()) m_findings->addWidget(Theme::dim(QStringLiteral("Nothing to complain about."), true));
    for (const Finding &f : all.mid(0, 30)) {
        auto *b = new QPushButton(f.text);
        b->setStyleSheet(QStringLiteral("QPushButton { text-align: left; background: transparent; border: none; padding: 3px 2px; color: %1; }").arg((f.level == Finding::Error ? Theme::ERROR_ : f.level == Finding::Warning ? Theme::ACCENT : Theme::TEXT).name()));
        b->setIcon(Theme::icon(f.level == Finding::Error ? QStringLiteral("close") : f.level == Finding::Warning ? QStringLiteral("warning") : QStringLiteral("info"), 12, f.level == Finding::Error ? Theme::ERROR_ : f.level == Finding::Warning ? Theme::ACCENT : Theme::TEXT_DIM));
        b->setToolTip(f.why.isEmpty() ? f.text : f.text + QStringLiteral("\n") + f.why);
        b->setAccessibleDescription(f.why);
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        m_findings->addWidget(b);
        const quint32 uid = f.uid;
        connect(b, &QPushButton::clicked, this, [this, uid] {
            if (uid) emit wantAction(uid);
        });
        if (!f.why.isEmpty()) {
            auto *w = Theme::dim(f.why, true);
            w->setContentsMargins(20, 0, 0, 4);
            m_findings->addWidget(w);
        }
    }
}
