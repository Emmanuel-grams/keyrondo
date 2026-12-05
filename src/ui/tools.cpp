// The Tools page, and the tools for clicking and for what's under the pointer.
#include "ui/tools.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>

#include "core/defs.h"
#include "engine/clock.h"
#include "engine/engine.h"
#include "engine/screen.h"
#include "engine/winutil.h"
#include "ui/overlay.h"
#include "ui/motion.h"
#include "ui/theme.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

// ------------------------------------------------------------------------------------------------ shared parts
namespace ToolUi {
QLabel *title(const QString &t) {
    auto *l = new QLabel(t);
    l->setProperty("panelTitle", true);
    l->setStyleSheet(QStringLiteral("padding: 6px 0 2px 0;"));
    return l;
}

QLabel *note(const QString &t) {
    QLabel *l = Theme::dim(t, true);
    l->setWordWrap(true);
    l->setMaximumWidth(640);
    return l;
}

QWidget *row(std::initializer_list<QWidget *> ws, bool stretch) {
    auto *w = new QWidget;
    auto *l = new QHBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(8);
    for (QWidget *x : ws) l->addWidget(x);
    if (stretch) l->addStretch(1);
    return w;
}

bool copy(const QString &text) {
    if (text.isEmpty()) return false;
    QApplication::clipboard()->setText(text);
    return true;
}

void beep() {
    if (!Win::silent()) MessageBeep(MB_ICONASTERISK);
}
}  // namespace ToolUi

using namespace ToolUi;

static QPushButton *small(const QString &t, const QString &tip = {}) {
    auto *b = new QPushButton(t);
    b->setObjectName(QStringLiteral("linkButton"));
    b->setCursor(Qt::PointingHandCursor);
    b->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    if (!tip.isEmpty()) b->setToolTip(tip);
    return b;
}

static QPushButton *button(const QString &t, bool accent = false) {
    auto *b = new QPushButton(t);
    b->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    if (accent) b->setProperty("accent", true);
    return b;
}

static bool ownWindowAt(QPoint p) { return Win::info(Win::at(p)).pid == quint32(QCoreApplication::applicationPid()); }

// ------------------------------------------------------------------------------------------------ the page
ToolsPage::ToolsPage(FormContext *c, QWidget *parent) : QWidget(parent), m_c(c) {
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(0);
    auto *panel = new QWidget;
    panel->setObjectName(QStringLiteral("browserSide"));
    panel->setAttribute(Qt::WA_StyledBackground);
    panel->setFixedWidth(256);
    auto *pl = new QVBoxLayout(panel);
    pl->setContentsMargins(8, 10, 8, 10);
    m_list = new QTreeWidget;
    m_list->setObjectName(QStringLiteral("browserTree"));
    m_list->setHeaderHidden(true);
    m_list->setRootIsDecorated(false);
    m_list->setIndentation(0);
    m_list->setAccessibleName(QStringLiteral("Tools"));
    m_list->setStyleSheet(QStringLiteral("QTreeWidget::item { padding: 3px 4px; }"));
    pl->addWidget(m_list);
    l->addWidget(panel);
    auto *side = new QWidget;  // the chosen tool, with its name: what changes as a whole
    auto *right = new QVBoxLayout(side);
    right->setContentsMargins(24, 16, 16, 16);
    right->setSpacing(6);
    m_title = new QLabel;
    Theme::type(m_title, Theme::Type::Subtitle);
    right->addWidget(m_title);
    m_hint = note({});
    right->addWidget(m_hint);
    m_stack = new QStackedWidget;
    right->addWidget(m_stack, 1);
    m_said = Theme::dim({});
    m_said->setAccessibleName(QStringLiteral("What a tool did last"));
    right->addWidget(m_said);
    l->addWidget(side, 1);

    const QString panicKey = c->lib->setting(QStringLiteral("hkPanic"), QStringLiteral("Ctrl+Alt+Esc")).toString();
    group(QStringLiteral("Click and press"));
    add("clicker", QStringLiteral("Auto clicker"), QStringLiteral("Clicks over and over. %1 stops it, from anywhere.").arg(panicKey), makeClicker(c));
    add("presser", QStringLiteral("Auto presser"), QStringLiteral("Taps a key over and over, or holds it. %1 stops it, from anywhere.").arg(panicKey), makePresser(c));
    group(QStringLiteral("Under the pointer"));
    add("pointer", QStringLiteral("Under the pointer"),
        QStringLiteral("Positions, colours, windows and buttons, for macros. Over Keyrondo's own window the values stay, so the buttons can be reached; "
                       "Ctrl held keeps them too, and Ctrl+Shift+C copies from anywhere while this is shown."),
        makePointer(c));
    add("colours", QStringLiteral("Colours"), QStringLiteral("Colours kept from the screen, written several ways. Ctrl+Shift+C keeps the one under the pointer; a click on one copies it."), makeColours(c));
    add("ruler", QStringLiteral("Screen ruler"), QStringLiteral("Distances on the screen, for offsets in macros: between two points, or across the edges around the pointer."), makeRuler(c));
    add("reader", QStringLiteral("Text from the screen"), QStringLiteral("The text of an area, read by Windows' own text recognition."), makeReader(c));
    add("watch", QStringLiteral("Watch a spot"), QStringLiteral("Tells, with a sound, when an area of the screen changes: to see whether a picture trigger would fire there."), makeWatch(c));
    group(QStringLiteral("Test"));
    add("keys", QStringLiteral("Key tester"),
        QStringLiteral("What each key, mouse button and wheel direction arrives as, until you stop it. With raw input and device timings: the Devices page."), makeKeyTester(c));
    add("rollover", QStringLiteral("Rollover"), QStringLiteral("Keys held together, step by step: which ones the keyboard leaves out (blocked) or makes up (ghost keys)."), makeRollover(c));
    add("clickspeed", QStringLiteral("Click speed"), QStringLiteral("Clicks or presses a second, over 5, 10 or 30 seconds."), makeClickSpeed(c));
    add("reaction", QStringLiteral("Reaction"), QStringLiteral("Press as soon as the colour changes, five times. What's measured is the hand and the whole PC together."), makeReaction(c));
    group(QStringLiteral("Windows"));
    add("ontop", QStringLiteral("Keep on top"), QStringLiteral("A window stays above the others."), makeOnTop(c));
    add("size", QStringLiteral("Exact size"), QStringLiteral("A window to an exact size and place: for recording, or so that macros find their positions again."), makeSize(c));
    add("borderless", QStringLiteral("Borderless"), QStringLiteral("A game's window without its frame, as large as its monitor. Not for blocked games."), makeBorderless(c));
    add("framelimit", QStringLiteral("Frame rate limit"), QStringLiteral("A program's frames a second, capped by the graphics driver for as long as you want: no more heat and noise than needed, steadier frames."), makeFrameLimit(c));
    group(QStringLiteral("Time"));
    add("timer", QStringLiteral("Stopwatch and countdown"), QStringLiteral("With a sound at the end, a hotkey and a small window that stays on top."), makeTimer(c));
    add("awake", QStringLiteral("Keep awake"), QStringLiteral("The PC doesn't go to sleep, by asking Windows; nothing is pressed and the mouse isn't moved."), makeAwake(c));
    add("freekeys", QStringLiteral("Free hotkeys"), QStringLiteral("Press a combination: whether Windows, another program or one of Keyrondo's own macros has it already."), makeFreeKeys(c));
    group(QStringLiteral("Showing"));
    add("shown", QStringLiteral("Keys on screen"), QStringLiteral("What's pressed and clicked, shown on the screen: for recording a tutorial or streaming."), makeKeysShown(c));
    add("overlay", QStringLiteral("Input overlay"), QStringLiteral("The keyboard and mouse or the controller, live, in a window of its own to put into OBS or other recording programs."), makeInputOverlay(c));

    connect(m_list, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *it) {
        if (it && !it->data(0, Qt::UserRole).toString().isEmpty()) show_(it->data(0, Qt::UserRole).toString());
    });
    connect(c->engine, &Engine::panicked, this, [this] {
        for (Tool *t : std::as_const(m_tools)) t->stopAll();
    });
    QCoreApplication::instance()->installNativeEventFilter(this);
    select(QStringLiteral("clicker"));
}

ToolsPage::~ToolsPage() {
    QCoreApplication::instance()->removeNativeEventFilter(this);
    for (Tool *t : std::as_const(m_tools)) t->stopAll();
    hotkey(HotCopy, {});
}

void ToolsPage::group(const QString &name) {
    auto *head = new QTreeWidgetItem(m_list, {name});
    head->setFlags(Qt::ItemIsEnabled);
    head->setTextAlignment(0, Qt::AlignLeft | Qt::AlignBottom);
    head->setSizeHint(0, QSize(0, m_firstGroup ? 24 : 36));
    m_firstGroup = false;
    head->setFont(0, Theme::font(Theme::Type::Strong));
    head->setForeground(0, Theme::TEXT_DIM);
}

void ToolsPage::add(const char *key, const QString &name, const QString &tip, Tool *t) {
    const QString k = QLatin1String(key);
    auto *it = new QTreeWidgetItem(m_list, {name});
    it->setData(0, Qt::UserRole, k);
    it->setToolTip(0, tip);
    m_items.insert(k, it);
    m_names.insert(k, {name, tip});
    m_order << k;
    t->setObjectName(k);
    if (k != QLatin1String("keys")) t->setMaximumWidth(900);   // forms no wider than they need; the key tester's table takes the room
    auto *s = new QScrollArea;
    s->setFrameShape(QFrame::NoFrame);
    s->setWidgetResizable(true);
    s->setWidget(t);
    m_index.insert(k, m_stack->addWidget(s));
    m_tools.insert(k, t);
    connect(t, &Tool::said, this, [this](const QString &x) { m_said->setText(x); });
    connect(t, &Tool::useInMacro, this, &ToolsPage::useInMacro);
}

void ToolsPage::select(const QString &key) {
    if (QTreeWidgetItem *it = m_items.value(key)) m_list->setCurrentItem(it);
}

void ToolsPage::show_(const QString &key) {
    if (key == m_cur) return;
    if (Tool *was = m_tools.value(m_cur); was && isVisible()) was->shown(false);
    Motion::Change turn(m_title->parentWidget(), !m_cur.isEmpty());
    m_cur = key;
    m_stack->setCurrentIndex(m_index.value(key));
    m_title->setText(m_names.value(key).first);
    m_hint->setText(m_names.value(key).second);
    m_said->clear();
    turn.play(Motion::Way::Up);
    if (Tool *t = m_tools.value(key); t && isVisible()) t->shown(true);
    copyKey();
}

void ToolsPage::showEvent(QShowEvent *) {
    if (Tool *t = m_tools.value(m_cur)) t->shown(true);
    copyKey();
}

void ToolsPage::hideEvent(QHideEvent *) {
    if (Tool *t = m_tools.value(m_cur)) t->shown(false);
    copyKey();
}

// Ctrl+Shift+C belongs to the tool shown, and only while the page is shown.
void ToolsPage::copyKey() {
    Tool *t = m_tools.value(m_cur);
    const bool want = isVisible() && t && t->grabs();
    if (want == m_copyOn) return;
    m_copyOn = want;
    if (want && !hotkey(HotCopy, QStringLiteral("Ctrl+Shift+C"))) {
        m_copyOn = false;
        m_said->setText(QStringLiteral("Ctrl+Shift+C is taken by another program: use the buttons, or hold Ctrl to keep the values."));
    } else if (!want) hotkey(HotCopy, {});
}

bool ToolsPage::hotkey(int id, const QString &combo) {
    UnregisterHotKey(nullptr, id);
    if (combo.isEmpty() || Win::silent()) return true;   // tests take no keys from the PC
    const Keys::Combo c = Keys::Combo::parse(combo);
    if (!c.valid() || Keys::kind(c.code) != Keys::Keyboard) return false;
    UINT mods = MOD_NOREPEAT;
    if (c.mods & Keys::Ctrl) mods |= MOD_CONTROL;
    if (c.mods & Keys::Shift) mods |= MOD_SHIFT;
    if (c.mods & Keys::Alt) mods |= MOD_ALT;
    if (c.mods & Keys::Win) mods |= MOD_WIN;
    return RegisterHotKey(nullptr, id, mods, Keys::vk(c.code));
}

bool ToolsPage::nativeEventFilter(const QByteArray &, void *message, qintptr *) {
    const MSG *m = static_cast<const MSG *>(message);
    if (m->message != WM_HOTKEY || m->hwnd) return false;
    const int id = int(m->wParam);
    if (id == HotCopy) {
        if (Tool *t = m_tools.value(m_cur); t && m_copyOn) t->grab();
        return true;
    }
    for (Tool *t : std::as_const(m_tools))
        if (t->hot(id)) return true;
    return false;
}

// ================================================================================================ the auto clicker
namespace {
void setCap(Playback *p, const QJsonObject &o) {
    const QString cap = o.value("cap").toString();
    p->rate = int(o.value("rate").toDouble() * 2);  // a click is two inputs
    p->game = o.value("game").toBool(true);
    p->cap = cap == QLatin1String("own") ? Cap::Own : cap == QLatin1String("none") ? Cap::None : Cap::Auto;
}

// The start, the end and the pace that the clicker and the presser share.
void around(Macro &m, const QJsonObject &o, const Actions &body, double every, double held) {
    const QString until = o.value("until").toString();
    // (a wait that also holds at maximum speed)
    m.actions << makeAction(QStringLiteral("wait.until"), {{"cond", QJsonObject{{"kind", "expr"}, {"p", QJsonObject{{"e", QStringLiteral("epoch() >= %1").arg(double(QDateTime::currentMSecsSinceEpoch()) / 1000 + o.value("delay").toDouble(), 0, 'f', 3)}}}}}, {"timeout", 0}, {"every", 20}});
    if (until == QLatin1String("time")) m.actions << makeAction(QStringLiteral("var.set"), {{"var", "until"}, {"value", QStringLiteral("epoch() + %1").arg(o.value("secs").toDouble(60))}});
    if (until == QLatin1String("time")) m.actions << makeAction(QStringLiteral("flow.while"), {{"cond", QJsonObject{{"kind", "expr"}, {"p", QJsonObject{{"e", "epoch() < until"}}}}}});
    else m.actions << makeAction(QStringLiteral("flow.repeat"), {{"mode", until == QLatin1String("count") ? "n" : "forever"}, {"n", o.value("count").toDouble(100)}});
    m.actions << body;
    const double rest = qMax(0.0, every - held), vary = o.value("vary").toDouble();
    m.actions << makeAction(QStringLiteral("delay"), {{"ms", qMax(0.0, rest - vary)}, {"max", vary > 0 ? rest + vary : 0.0}});
    m.actions << Action(QStringLiteral("flow.end"));
}

class Repeater : public Tool {
public:
    Repeater(FormContext *c, const QString &setting, const QString &name, const QString &hotkey) : Tool(c), m_setting(setting), m_name(name), m_hotkey(hotkey) {}

protected:
    void build(const Params &params) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        m_def.params = params;
        m_form = new Form(m_c);
        m_form->setMaximumWidth(560);
        QJsonObject v;
        for (const Param &p : std::as_const(m_def.params)) v[p.id] = p.def;
        QJsonObject have = QJsonObject::fromVariantMap(m_c->lib->setting(m_setting).toMap());
        if (m_setting == QLatin1String("clicker") && !have.contains("cap") && have.value("rate").toDouble() > 0) have["cap"] = "own";  // from 1.1
        for (auto it = have.begin(); it != have.end(); ++it) v[it.key()] = it.value();
        m_form->setDef(&m_def, v);
        l->addWidget(m_form);
        m_start = button(QStringLiteral("Start"), true);
        m_start->setObjectName(QStringLiteral("start"));
        auto *make = button(QStringLiteral("Make it a macro"));
        make->setToolTip(QStringLiteral("A macro that %1 starts and stops").arg(m_hotkey));
        l->addWidget(row({m_start, make}));
        l->addStretch(1);
        connect(m_form, &Form::changed, this, [this](const QJsonObject &o) {
            const bool was = m_c->lib->setting(m_setting).toMap().value(QStringLiteral("pace")).toString() == QLatin1String("max");
            m_c->lib->setSetting(m_setting, o.toVariantMap());
            if (!was && o.value("pace").toString() == QLatin1String("max")) emit m_c->engine->wantMeasure();
        });
        connect(m_start, &QPushButton::clicked, this, [this] {
            if (m_run) return m_c->engine->stopRun(m_run);
            Macro m;
            m.id = m_setting;
            m.name = m_name;
            program(m, m_form->values());
            Engine::Opts op;
            op.source = m_name.toLower();
            m_run = m_c->engine->startProgram(std::make_shared<Program>(Program::compile(m)), op);
            if (m_run) m_start->setText(QStringLiteral("Stop"));
        });
        connect(make, &QPushButton::clicked, this, [this] {
            Macro m;
            m.id = newId();
            m.name = m_c->lib->uniqueName(m_name);
            asMacro(m, m_form->values());
            m.play.mode = PlayMode::Toggle;
            m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), triggerDefs().defaults(QStringLiteral("hotkey")), true}};
            m.triggers[0].p["keys"] = m_hotkey;
            m_c->lib->macros.append(m);
            m_c->lib->touch();
            emit said(QStringLiteral("Made the macro “%1”: %2 starts and stops it.").arg(m.name, m_hotkey));
        });
        connect(m_c->engine, &Engine::runEnded, this, [this](quint64 id) {
            if (id != m_run) return;
            m_run = 0;
            m_start->setText(QStringLiteral("Start"));
        }, Qt::QueuedConnection);
    }
    virtual void program(Macro &m, const QJsonObject &o) = 0;   // until stopped, with the start's wait
    virtual void asMacro(Macro &m, const QJsonObject &o) = 0;   // once round, for a macro that's toggled
    void stopAll() override {
        if (m_run) m_c->engine->stopRun(m_run);
    }
    Def m_def;
    Form *m_form = nullptr;
    QPushButton *m_start = nullptr;
    quint64 m_run = 0;
    QString m_setting, m_name, m_hotkey;
};

class Clicker : public Repeater {
public:
    explicit Clicker(FormContext *c) : Repeater(c, QStringLiteral("clicker"), QStringLiteral("Auto clicker"), QStringLiteral("F8")) {
        using namespace P;
        build({choice("button", "Button", {{"LButton", "Left"}, {"RButton", "Right"}, {"MButton", "Middle"}}), choice("times", "Click", {{"1", "Single"}, {"2", "Double"}}),
               choice("pace", "Speed", {{"every", "One every so often"}, {"max", "As fast as Windows allows"}}), choice("cap", "Limit", {{"auto", "Automatic for this PC"}, {"own", "My own"}, {"none", "None"}}).when("pace=max"),
               num("rate", "At most", 200).sfx("clicks/s").range(0, 1e6).when("pace=max&cap=own").hint("Many programs can't take more than a few hundred"),
               num("every", "Every", 100).sfx("ms").range(0.05, 1e8).when("pace=every"), num("vary", "Vary by ±", 0).sfx("ms").range(0, 1e8).when("pace=every"),
               choice("until", "Stop", {{"stop", "When stopped"}, {"count", "After a number of clicks"}, {"time", "After a while"}}), num("count", "Clicks", 100).range(1, 1e9).when("until=count"),
               num("secs", "Seconds", 60).range(0.1, 1e7).when("until=time"), choice("at", "Where", {{"here", "Where the pointer is"}, {"point", "At a position"}}), point("", "Position").when("at=point"),
               num("jitter", "Vary by", 0).sfx("px").range(0, 1000).when("at=point"), check("game", "Not faster than a game can take", true).hint("In a game that has been scanned (Macro › Speed of games)"),
               num("delay", "Start after", 3).sfx("s").range(0, 600)});
    }

private:
    Action click(const QJsonObject &o, double every) const {
        return makeAction(QStringLiteral("mouse.click"), {{"button", o["button"]}, {"at", o["at"]}, {"x", o["x"]}, {"y", o["y"]}, {"jitter", o["jitter"]}, {"times", qMax(1, o.value("times").toString().toInt())},
                                                          {"gap", qMin(60.0, every / 3)}, {"hold", qMin(20.0, every / 3)}});
    }
    void program(Macro &m, const QJsonObject &o) override {
        const double every = qMax(0.05, o.value("every").toDouble(100));
        m.play.max = o.value("pace").toString() == QLatin1String("max");
        setCap(&m.play, o);
        around(m, o, {click(o, every)}, every, qMin(20.0, every / 3));
    }
    void asMacro(Macro &m, const QJsonObject &o) override {
        const double every = o.value("every").toDouble(100), vary = o.value("vary").toDouble();
        m.actions = {click(o, every), makeAction(QStringLiteral("delay"), {{"ms", qMax(0.0, every - vary)}, {"max", vary > 0 ? every + vary : 0}})};
        m.play.max = o.value("pace").toString() == QLatin1String("max");
        setCap(&m.play, o);
    }
};

// The same for a key: tapped every so often, or held down.
class Presser : public Repeater {
public:
    explicit Presser(FormContext *c) : Repeater(c, QStringLiteral("presser"), QStringLiteral("Auto presser"), QStringLiteral("F9")) {
        using namespace P;
        build({of(PT::Combo, "key", "Key", QStringLiteral("Space")), choice("how", "Do", {{"tap", "Tap it, over and over"}, {"hold", "Hold it down"}}),
               num("hold", "Each tap lasts", 30).sfx("ms").range(1, 10000).when("how=tap"), num("every", "Every", 200).sfx("ms").range(1, 1e8).when("how=tap"),
               num("vary", "Vary by ±", 0).sfx("ms").range(0, 1e8).when("how=tap"),
               choice("until", "Stop", {{"stop", "When stopped"}, {"count", "After a number of taps"}, {"time", "After a while"}}), num("count", "Taps", 100).range(1, 1e9).when("until=count"),
               num("secs", "Seconds", 60).range(0.1, 1e7).when("until=time"), check("game", "Not faster than a game can take", true).hint("In a game that has been scanned (Macro › Speed of games)"),
               num("delay", "Start after", 3).sfx("s").range(0, 600)});
    }

private:
    void program(Macro &m, const QJsonObject &o) override {
        setCap(&m.play, o);
        const QString key = o.value("key").toString(QStringLiteral("Space"));
        if (o.value("how").toString() == QLatin1String("hold")) {   // down until stopped or the time is up; a stopped run lets go of what it holds
            m.actions << makeAction(QStringLiteral("wait.until"), {{"cond", QJsonObject{{"kind", "expr"}, {"p", QJsonObject{{"e", QStringLiteral("epoch() >= %1").arg(double(QDateTime::currentMSecsSinceEpoch()) / 1000 + o.value("delay").toDouble(), 0, 'f', 3)}}}}}, {"timeout", 0}, {"every", 20}});
            const Keys::Combo k = Keys::Combo::parse(key);
            for (const Keys::Code mod : k.modCodes()) m.actions << makeAction(QStringLiteral("key.down"), {{"key", Keys::name(mod)}});
            m.actions << makeAction(QStringLiteral("key.down"), {{"key", Keys::name(k.code)}});
            m.actions << makeAction(QStringLiteral("delay"), {{"ms", o.value("until").toString() == QLatin1String("time") ? o.value("secs").toDouble(60) * 1000 : 1e9}});
            m.actions << makeAction(QStringLiteral("key.up"), {{"key", Keys::name(k.code)}});
            for (const Keys::Code mod : k.modCodes()) m.actions << makeAction(QStringLiteral("key.up"), {{"key", Keys::name(mod)}});
            return;
        }
        const double every = qMax(1.0, o.value("every").toDouble(200)), hold = qMin(o.value("hold").toDouble(30), every);
        around(m, o, {makeAction(QStringLiteral("key.tap"), {{"keys", key}, {"hold", hold}, {"times", 1}})}, every, hold);
    }
    void asMacro(Macro &m, const QJsonObject &o) override {
        setCap(&m.play, o);
        const double every = qMax(1.0, o.value("every").toDouble(200)), hold = qMin(o.value("hold").toDouble(30), every), vary = o.value("vary").toDouble();
        m.actions = {makeAction(QStringLiteral("key.tap"), {{"keys", o.value("key").toString(QStringLiteral("Space"))}, {"hold", hold}, {"times", 1}}),
                     makeAction(QStringLiteral("delay"), {{"ms", qMax(0.0, every - hold - vary)}, {"max", vary > 0 ? every - hold + vary : 0}})};
    }
};

// ================================================================================================ under the pointer
class Pointer : public Tool {
public:
    explicit Pointer(FormContext *c) : Tool(c) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        auto *top = new QHBoxLayout;
        top->setSpacing(14);
        m_zoom = new QLabel;
        m_zoom->setFixedSize(176, 176);
        m_zoom->setStyleSheet(QStringLiteral("border: 1px solid %1;").arg(Theme::BORDER.name()));
        top->addWidget(m_zoom, 0, Qt::AlignTop);
        auto *f = new QFormLayout;
        f->setHorizontalSpacing(12);
        f->setVerticalSpacing(6);
        m_pos = mono();
        m_wpos = mono();
        m_hex = mono();
        m_rgb = mono();
        m_swatch = new QLabel;
        m_swatch->setFixedSize(48, 20);
        auto line = [this](QLabel *v, const char *what, const QString &tip) {
            auto *b = small(QStringLiteral("Copy"), tip);
            connect(b, &QPushButton::clicked, this, [this, what] { put(QLatin1String(what)); });
            return row({v, b});
        };
        f->addRow(Theme::dim(QStringLiteral("On the screen")), line(m_pos, "pos", QStringLiteral("Copy the position on the screen")));
        f->addRow(Theme::dim(QStringLiteral("In the window")), line(m_wpos, "wpos", QStringLiteral("Copy the position from the window's corner, with the window")));
        f->addRow(Theme::dim(QStringLiteral("Colour")), line(m_hex, "hex", QStringLiteral("Copy as #RRGGBB")));
        f->addRow(QString(), line(m_rgb, "rgb", QStringLiteral("Copy as r, g, b")));
        f->addRow(QString(), m_swatch);
        top->addLayout(f, 1);
        l->addLayout(top);
        l->addWidget(title(QStringLiteral("Window")));
        m_win = new QLabel;
        m_win->setWordWrap(true);
        m_win->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_win->setMinimumHeight(48);
        auto *cw = small(QStringLiteral("Copy"), QStringLiteral("Copy how a macro finds this window: part of its title, its program"));
        connect(cw, &QPushButton::clicked, this, [this] { put(QStringLiteral("window")); });
        l->addWidget(m_win);
        l->addWidget(cw);
        l->addWidget(title(QStringLiteral("Button or field")));
        m_elem = new QLabel;
        m_elem->setWordWrap(true);
        m_elem->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_elem->setMinimumHeight(36);
        auto *ce = small(QStringLiteral("Copy"), QStringLiteral("Copy its type, name and automation ID"));
        connect(ce, &QPushButton::clicked, this, [this] { put(QStringLiteral("element")); });
        l->addWidget(m_elem);
        l->addWidget(ce);
        l->addWidget(title(QStringLiteral("Copying")));
        m_as = new QComboBox;
        m_as->setAccessibleName(QStringLiteral("Positions are copied as"));
        m_as->addItem(QStringLiteral("Two numbers: 812, 440"), QStringLiteral("plain"));
        m_as->addItem(QStringLiteral("In braces: {x: 812, y: 440}"), QStringLiteral("braces"));
        m_as->addItem(QStringLiteral("Named: x=812 y=440"), QStringLiteral("named"));
        m_as->setCurrentIndex(qMax(0, m_as->findData(c->lib->setting(QStringLiteral("toolCopyAs"), QStringLiteral("plain")).toString())));
        m_key = new QComboBox;
        for (QComboBox *x : {m_as, m_key}) x->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);   // as wide as their words
        m_key->setAccessibleName(QStringLiteral("Ctrl+Shift+C copies"));
        m_key->addItem(QStringLiteral("the position on the screen"), QStringLiteral("pos"));
        m_key->addItem(QStringLiteral("the position in the window"), QStringLiteral("wpos"));
        m_key->addItem(QStringLiteral("the colour"), QStringLiteral("hex"));
        m_key->addItem(QStringLiteral("the window"), QStringLiteral("window"));
        m_key->setCurrentIndex(qMax(0, m_key->findData(c->lib->setting(QStringLiteral("toolCopyKey"), QStringLiteral("pos")).toString())));
        auto *ff = new QFormLayout;
        ff->addRow(QStringLiteral("Positions as"), m_as);
        ff->addRow(QStringLiteral("Ctrl+Shift+C copies"), m_key);
        l->addLayout(ff);
        m_freeze = new QCheckBox(QStringLiteral("Hold still"));
        l->addWidget(m_freeze);
        l->addWidget(title(QStringLiteral("Use in a macro")));
        auto *move = button(QStringLiteral("Move the pointer here"));
        auto *click = button(QStringLiteral("Click here"));
        m_inWin = new QCheckBox(QStringLiteral("From the window's corner"));
        m_inWin->setToolTip(QStringLiteral("Measured from the active window when the macro plays, so that it still fits when the window moves"));
        l->addWidget(row({move, click, m_inWin}));
        l->addWidget(note(QStringLiteral("Put into the macro or flow that's open, after what's selected.")));
        l->addStretch(1);
        connect(m_as, &QComboBox::activated, this, [this] { m_c->lib->setSetting(QStringLiteral("toolCopyAs"), m_as->currentData()); });
        connect(m_key, &QComboBox::activated, this, [this] { m_c->lib->setSetting(QStringLiteral("toolCopyKey"), m_key->currentData()); });
        connect(move, &QPushButton::clicked, this, [this] { emit useInMacro(action(QStringLiteral("mouse.move"))); });
        connect(click, &QPushButton::clicked, this, [this] { emit useInMacro(action(QStringLiteral("mouse.click"))); });
        connect(&m_timer, &QTimer::timeout, this, &Pointer::tick);
        set(QPoint(0, 0), QColor(Qt::black), {}, {});
    }
    bool grabs() const override { return true; }
    void grab() override {
        tick();
        put(m_key->currentData().toString());
    }
    void shown(bool on) override {
        Motion::everyFrame(m_timer, this);
        if (on) m_timer.start();
        else m_timer.stop();
    }
    // What a Copy button puts on the clipboard.
    QString text(const QString &what) const {
        const auto xy = [this](QPoint p) {
            const QString as = m_as->currentData().toString();
            return as == QLatin1String("braces") ? QStringLiteral("{x: %1, y: %2}").arg(p.x()).arg(p.y())
                 : as == QLatin1String("named")  ? QStringLiteral("x=%1 y=%2").arg(p.x()).arg(p.y())
                                                  : QStringLiteral("%1, %2").arg(p.x()).arg(p.y());
        };
        if (what == QLatin1String("pos")) return xy(m_p);
        if (what == QLatin1String("wpos")) return QStringLiteral("%1 in %2").arg(xy(m_p - m_w.rect.topLeft()), Win::specFor(m_w));
        if (what == QLatin1String("hex")) return m_col.name().toUpper();
        if (what == QLatin1String("rgb")) return QStringLiteral("%1, %2, %3").arg(m_col.red()).arg(m_col.green()).arg(m_col.blue());
        if (what == QLatin1String("window")) return Win::specFor(m_w);
        if (what == QLatin1String("element"))
            return m_e.name.isEmpty() && m_e.type.isEmpty() ? QString() : QStringLiteral("%1 “%2”%3").arg(m_e.type, m_e.name, m_e.id.isEmpty() ? QString() : QStringLiteral(" (automation ID %1)").arg(m_e.id));
        return {};
    }
    void hold() { m_freeze->setChecked(true); }
    // Tests: as if this were under the pointer.
    void set(QPoint p, const QColor &col, const Win::Info &w, const Win::Element &e) {
        m_p = p;
        m_col = col;
        m_w = w;
        m_e = e;
        const QPoint in = p - w.rect.topLeft();
        m_pos->setText(QStringLiteral("%1, %2").arg(p.x()).arg(p.y()));
        m_wpos->setText(QStringLiteral("%1, %2").arg(in.x()).arg(in.y()));
        m_hex->setText(col.name().toUpper());
        m_rgb->setText(QStringLiteral("%1, %2, %3").arg(col.red()).arg(col.green()).arg(col.blue()));
        m_swatch->setStyleSheet(QStringLiteral("background: %1; border-radius: 4px;").arg(col.name()));
        m_win->setText(w.exe.isEmpty() ? QStringLiteral("–")
                                       : Theme::rich(QStringLiteral("<b>%1</b><br>%2<br><span style='color:DIM'>class %3   ·   %4 × %5 at %6, %7</span>")
                                                         .arg(w.title.toHtmlEscaped().left(90), w.exe.toHtmlEscaped(), w.cls.toHtmlEscaped())
                                                         .arg(w.rect.width()).arg(w.rect.height()).arg(w.rect.x()).arg(w.rect.y())));
        const QString el = text(QStringLiteral("element"));
        m_elem->setText(el.isEmpty() ? QStringLiteral("–") : el.toHtmlEscaped());
    }

private:
    static QLabel *mono() {
        auto *x = new QLabel;
        x->setProperty("timecode", true);
        x->setTextInteractionFlags(Qt::TextSelectableByMouse);
        x->setMinimumWidth(120);
        return x;
    }
    void put(const QString &what) {
        const QString t = text(what);
        if (copy(t)) emit said(QStringLiteral("Copied %1").arg(t));
    }
    Action action(const QString &type) const {
        const bool win = m_inWin->isChecked();
        const QPoint at = win ? m_p - m_w.rect.topLeft() : m_p;
        QJsonObject p{{"x", at.x()}, {"y", at.y()}, {"rel", win ? "window" : "screen"}};
        if (type == QLatin1String("mouse.click")) p["at"] = "point";
        return makeAction(type, p);
    }
    void tick() {
        if (m_freeze->isChecked() || (QApplication::queryKeyboardModifiers() & Qt::ControlModifier)) return;
        const QPoint p = m_c->engine->out().cursor();
        if (ownWindowAt(p)) return;   // reaching for the buttons: the values stay
        // once a picture while the pointer moves; still, what is under it is looked at ten times a second
        const qint64 now = Clock::us();
        if (p == m_p && now - m_at < 100000) return;
        m_at = now;
        const QImage img = Screen::grab(QRect(p - QPoint(5, 5), QSize(11, 11)));
        if (img.isNull()) return;
        QPixmap pm(176, 176);
        pm.fill(Theme::FIELD);
        QPainter pt(&pm);
        pt.drawImage(QRect(0, 0, 176, 176), img);
        pt.setPen(QPen(Theme::ACCENT, 2));
        pt.drawRect(80, 80, 16, 16);
        pt.end();
        m_zoom->setPixmap(pm);
        const Win::Info w = Win::info(Win::at(p));
        Win::Element e = m_e;
        if (now - m_uiAt > 400000) {  // slow to ask
            m_uiAt = now;
            e = Win::uiAt(p);
        }
        set(p, img.pixelColor(5, 5), w, e);
    }
    QLabel *m_zoom, *m_pos, *m_wpos, *m_hex, *m_rgb, *m_swatch, *m_win, *m_elem;
    QComboBox *m_as, *m_key;
    QCheckBox *m_freeze, *m_inWin;
    QTimer m_timer;
    QPoint m_p;
    QColor m_col;
    Win::Info m_w;
    Win::Element m_e;
    qint64 m_at = 0, m_uiAt = 0;
};

// ================================================================================================ colours
class Colours : public Tool {
public:
    explicit Colours(FormContext *c) : Tool(c) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        m_now = new QLabel;
        m_now->setFixedSize(40, 24);
        m_nowText = new QLabel;
        m_nowText->setProperty("timecode", true);
        auto *pick = button(QStringLiteral("Pick on the screen…"));
        auto *clear = small(QStringLiteral("Clear"));
        l->addWidget(row({m_now, m_nowText, pick, clear}));
        m_list = new QTreeWidget;
        m_list->setObjectName(QStringLiteral("colours"));
        m_list->setRootIsDecorated(false);
        m_list->setHeaderLabels({QString(), QStringLiteral("#RRGGBB"), QStringLiteral("r, g, b"), QStringLiteral("AutoHotkey"), QStringLiteral("h, s, l")});
        m_list->setAccessibleName(QStringLiteral("Colours kept; a click on a cell copies it"));
        m_list->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
        m_list->setMinimumHeight(260);
        l->addWidget(m_list, 1);
        l->addWidget(note(QStringLiteral("AutoHotkey writes colours as 0xBBGGRR in some commands, which is why it's here. Keyrondo's own colour fields take #RRGGBB.")));
        for (const QString &x : c->lib->setting(QStringLiteral("toolColours")).toStringList()) addRow(QColor(x), false);
        connect(pick, &QPushButton::clicked, this, [this] {
            const Overlay::Result r = Overlay::pick(Overlay::Color, window());
            if (r.ok) keep(r.color);
        });
        connect(clear, &QPushButton::clicked, this, [this] {
            m_list->clear();
            store();
        });
        connect(m_list, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *it, int col) {
            const QString t = it->text(qMax(1, col));
            if (copy(t)) emit said(QStringLiteral("Copied %1").arg(t));
        });
        m_timer.setInterval(100);
        connect(&m_timer, &QTimer::timeout, this, [this] {
            const QPoint p = m_c->engine->out().cursor();
            if (ownWindowAt(p)) return;
            const QColor col = Screen::pixel(p);
            m_now->setStyleSheet(QStringLiteral("background: %1; border-radius: 4px;").arg(col.name()));
            m_nowText->setText(col.name().toUpper());
            m_under = col;
        });
    }
    bool grabs() const override { return true; }
    void grab() override { keep(Screen::pixel(m_c->engine->out().cursor())); }
    void shown(bool on) override {
        if (on) m_timer.start();
        else m_timer.stop();
    }
    void keep(const QColor &c) {
        addRow(c, true);
        store();
        emit said(QStringLiteral("Kept %1").arg(c.name().toUpper()));
    }

private:
    void addRow(const QColor &c, bool first) {
        if (!c.isValid()) return;
        QPixmap px(16, 16);
        px.fill(c);
        const QStringList cols = {QString(), c.name().toUpper(), QStringLiteral("%1, %2, %3").arg(c.red()).arg(c.green()).arg(c.blue()),
                                  QStringLiteral("0x%1%2%3").arg(c.blue(), 2, 16, QLatin1Char('0')).arg(c.green(), 2, 16, QLatin1Char('0')).arg(c.red(), 2, 16, QLatin1Char('0')).toUpper().replace(QLatin1String("0X"), QLatin1String("0x")),
                                  QStringLiteral("%1, %2 %, %3 %").arg(qMax(0, c.hslHue())).arg(qRound(c.hslSaturationF() * 100)).arg(qRound(c.lightnessF() * 100))};
        auto *it = new QTreeWidgetItem(cols);
        it->setIcon(0, QIcon(px));
        if (first) m_list->insertTopLevelItem(0, it);
        else m_list->addTopLevelItem(it);
        while (m_list->topLevelItemCount() > 50) delete m_list->takeTopLevelItem(m_list->topLevelItemCount() - 1);
    }
    void store() {
        QStringList l;
        for (int i = 0; i < m_list->topLevelItemCount(); ++i) l << m_list->topLevelItem(i)->text(1);
        m_c->lib->setSetting(QStringLiteral("toolColours"), l);
    }
    QLabel *m_now, *m_nowText;
    QTreeWidget *m_list;
    QTimer m_timer;
    QColor m_under;
};

// ================================================================================================ the screen ruler
class Ruler : public Tool {
public:
    explicit Ruler(FormContext *c) : Tool(c) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        l->addWidget(title(QStringLiteral("Between two points")));
        auto *a = button(QStringLiteral("First point…")), *b = button(QStringLiteral("Second point…"));
        l->addWidget(row({a, b}));
        l->addWidget(note(QStringLiteral("Or Ctrl+Shift+C over each of them, from anywhere while this is shown.")));
        m_two = new QLabel(QStringLiteral("–"));
        m_two->setObjectName(QStringLiteral("between"));
        m_two->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_two->setStyleSheet(QStringLiteral("font-weight: 600;"));
        auto *c2 = small(QStringLiteral("Copy"));
        l->addWidget(row({m_two, c2}));
        l->addWidget(title(QStringLiteral("Edges around the pointer")));
        m_edgesOn = new QCheckBox(QStringLiteral("Measure from the pointer to the edges around it"));
        m_edgesOn->setChecked(true);
        m_tol = new QSpinBox;
        m_tol->setRange(1, 200);
        m_tol->setValue(30);
        m_tol->setAccessibleName(QStringLiteral("Colour difference that counts as an edge"));
        l->addWidget(m_edgesOn);
        l->addWidget(row({Theme::dim(QStringLiteral("An edge is a colour difference of")), m_tol}));
        m_edges = new QLabel(QStringLiteral("–"));
        m_edges->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_edges->setStyleSheet(QStringLiteral("font-weight: 600;"));
        auto *ce = small(QStringLiteral("Copy"));
        l->addWidget(row({m_edges, ce}));
        l->addWidget(note(QStringLiteral("Over Keyrondo's own window it stays as it was. In physical pixels, as macros take positions.")));
        l->addStretch(1);
        const auto pickAt = [this](int i) {
            const Overlay::Result r = Overlay::pick(Overlay::Point, window());
            if (!r.ok) return;
            m_pt[i] = r.point;
            m_have[i] = true;
            showTwo();
        };
        connect(a, &QPushButton::clicked, this, [pickAt] { pickAt(0); });
        connect(b, &QPushButton::clicked, this, [pickAt] { pickAt(1); });
        connect(c2, &QPushButton::clicked, this, [this] {
            if (copy(m_twoText)) emit said(QStringLiteral("Copied %1").arg(m_twoText));
        });
        connect(ce, &QPushButton::clicked, this, [this] {
            if (copy(m_edgeText)) emit said(QStringLiteral("Copied %1").arg(m_edgeText));
        });
        m_timer.setInterval(120);
        connect(&m_timer, &QTimer::timeout, this, &Ruler::edges);
    }
    bool grabs() const override { return true; }
    void grab() override {
        const int i = m_have[0] && !m_have[1] ? 1 : 0;
        if (i == 0) m_have[1] = false;
        m_pt[i] = m_c->engine->out().cursor();
        m_have[i] = true;
        showTwo();
        emit said(i == 0 ? QStringLiteral("First point: %1, %2. Ctrl+Shift+C again over the second one.").arg(m_pt[0].x()).arg(m_pt[0].y()) : QStringLiteral("Measured: %1").arg(m_twoText));
    }
    void shown(bool on) override {
        if (on) m_timer.start();
        else m_timer.stop();
    }
    void setPoints(QPoint a, QPoint b) {   // tests
        m_pt[0] = a, m_pt[1] = b;
        m_have[0] = m_have[1] = true;
        showTwo();
    }
    // From the middle of a line of pixels, how far it goes each way before the colour changes.
    static QPair<int, int> reach(const QImage &line, bool across, int mid, int tol) {
        const int n = across ? line.width() : line.height();
        const auto at = [&](int i) { return across ? line.pixel(i, 0) : line.pixel(0, i); };
        const QRgb c0 = at(mid);
        int a = mid, b = mid;
        while (a > 0 && Screen::closeTo(at(a - 1), c0, tol)) --a;
        while (b < n - 1 && Screen::closeTo(at(b + 1), c0, tol)) ++b;
        return {mid - a, b - mid};
    }

private:
    void showTwo() {
        if (!m_have[0]) return;
        if (!m_have[1]) {
            m_two->setText(QStringLiteral("From %1, %2 to …").arg(m_pt[0].x()).arg(m_pt[0].y()));
            return;
        }
        const QPoint d = m_pt[1] - m_pt[0];
        m_twoText = QStringLiteral("%1 across, %2 down, %3 straight").arg(d.x()).arg(d.y()).arg(std::hypot(d.x(), d.y()), 0, 'f', 1);
        m_two->setText(QStringLiteral("From %1, %2 to %3, %4: %5").arg(m_pt[0].x()).arg(m_pt[0].y()).arg(m_pt[1].x()).arg(m_pt[1].y()).arg(m_twoText));
    }
    void edges() {
        if (!m_edgesOn->isChecked()) return;
        const QPoint p = m_c->engine->out().cursor();
        if (ownWindowAt(p)) return;
        const int r = 1200;
        const QImage h = Screen::grab(QRect(p.x() - r, p.y(), 2 * r + 1, 1)), v = Screen::grab(QRect(p.x(), p.y() - r, 1, 2 * r + 1));
        if (h.isNull() || v.isNull()) return;
        const auto x = reach(h, true, r, m_tol->value()), y = reach(v, false, r, m_tol->value());
        m_edgeText = QStringLiteral("%1 across, %2 down").arg(x.first + x.second + 1).arg(y.first + y.second + 1);
        m_edges->setText(QStringLiteral("%1   (left %2, right %3, up %4, down %5)").arg(m_edgeText).arg(x.first).arg(x.second).arg(y.first).arg(y.second));
    }
    QLabel *m_two, *m_edges;
    QCheckBox *m_edgesOn;
    QSpinBox *m_tol;
    QTimer m_timer;
    QPoint m_pt[2];
    bool m_have[2] = {false, false};
    QString m_twoText, m_edgeText;
};

// ================================================================================================ text from the screen
class Reader : public Tool {
public:
    explicit Reader(FormContext *c) : Tool(c) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        auto *choose = button(QStringLiteral("Choose an area…"), true);
        m_again = button(QStringLiteral("Read it again"));
        m_again->setEnabled(false);
        auto *cp = button(QStringLiteral("Copy"));
        l->addWidget(row({choose, m_again, cp}));
        m_text = new QPlainTextEdit;
        m_text->setObjectName(QStringLiteral("readText"));
        m_text->setAccessibleName(QStringLiteral("The text read"));
        m_text->setMinimumHeight(240);
        l->addWidget(m_text, 1);
        l->addWidget(note(QStringLiteral("In the languages Windows has text recognition for. Small or stylised writing may come out wrong: check before relying on it.")));
        connect(choose, &QPushButton::clicked, this, [this] {
            const Overlay::Result r = Overlay::pick(Overlay::Region, window());
            if (!r.ok || r.region.isEmpty()) return;
            m_area = r.region;
            m_again->setEnabled(true);
            read();
        });
        connect(m_again, &QPushButton::clicked, this, &Reader::read);
        connect(cp, &QPushButton::clicked, this, [this] {
            if (copy(m_text->toPlainText())) emit said(QStringLiteral("Copied the text"));
        });
    }

private:
    void read() {
        if (m_area.isEmpty()) return;
        const Screen::Ocr o = Screen::ocr(Screen::grab(m_area));
        m_text->setPlainText(o.error.isEmpty() ? o.text : QString());
        emit said(!o.error.isEmpty() ? QStringLiteral("Not read: %1").arg(o.error) : o.text.isEmpty() ? QStringLiteral("No text found there") : QStringLiteral("Read %1 words").arg(o.words.size()));
    }
    QPlainTextEdit *m_text;
    QPushButton *m_again;
    QRect m_area;
};

// ================================================================================================ watch a spot
class Watch : public Tool {
public:
    explicit Watch(FormContext *c) : Tool(c) {
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(0, 6, 0, 0);
        l->setSpacing(8);
        auto *choose = button(QStringLiteral("Choose an area…"));
        m_go = button(QStringLiteral("Start watching"), true);
        m_go->setObjectName(QStringLiteral("watchStart"));
        m_go->setEnabled(false);
        l->addWidget(row({choose, m_go}));
        m_where = Theme::dim(QStringLiteral("No area chosen."));
        l->addWidget(m_where);
        m_pic = new QLabel;
        m_pic->setFixedSize(240, 135);
        m_pic->setAlignment(Qt::AlignCenter);
        m_pic->setStyleSheet(QStringLiteral("border: 1px solid %1;").arg(Theme::BORDER.name()));
        l->addWidget(m_pic);
        m_tol = new QSpinBox;
        m_tol->setRange(0, 120);
        m_tol->setValue(24);
        m_share = new QSpinBox;
        m_share->setRange(0, 100);
        m_share->setSuffix(QStringLiteral(" %"));
        m_share->setValue(1);
        auto *f = new QFormLayout;
        f->addRow(QStringLiteral("Colour tolerance"), m_tol);
        f->addRow(QStringLiteral("Changed when more than"), m_share);
        l->addLayout(f);
        m_once = new QCheckBox(QStringLiteral("Stop at the first change"));
        m_once->setChecked(true);
        l->addWidget(m_once);
        m_log = new QListWidget;
        m_log->setAccessibleName(QStringLiteral("Changes seen"));
        m_log->setMinimumHeight(120);
        l->addWidget(m_log, 1);
        l->addWidget(note(QStringLiteral("It keeps watching while you use other programs or pages, until it's stopped. The same tolerance as a picture trigger's.")));
        connect(choose, &QPushButton::clicked, this, [this] {
            const Overlay::Result r = Overlay::pick(Overlay::Region, window());
            if (!r.ok || r.region.isEmpty()) return;
            setArea(r.region);
        });
        connect(m_go, &QPushButton::clicked, this, [this] { m_timer.isActive() ? stop() : start(); });
        m_timer.setInterval(150);
        connect(&m_timer, &QTimer::timeout, this, &Watch::look);
    }
    void stopAll() override { stop(); }
    void setArea(const QRect &r) {
        stop();
        m_area = r;
        m_where->setText(QStringLiteral("%1 × %2 at %3, %4").arg(r.width()).arg(r.height()).arg(r.x()).arg(r.y()));
        m_go->setEnabled(true);
        m_was = Screen::grab(r);
        m_pic->setPixmap(QPixmap::fromImage(m_was.scaled(m_pic->size() - QSize(2, 2), Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    }
    // How much of b differs from a, as a share.
    static double changed(const QImage &a, const QImage &b, int tol) {
        if (a.size() != b.size() || a.isNull()) return 1;
        qint64 n = 0;
        for (int y = 0; y < a.height(); ++y) {
            const QRgb *p = reinterpret_cast<const QRgb *>(a.constScanLine(y)), *q = reinterpret_cast<const QRgb *>(b.constScanLine(y));
            for (int x = 0; x < a.width(); ++x) n += !Screen::closeTo(p[x], q[x], tol);
        }
        return double(n) / (qint64(a.width()) * a.height());
    }

private:
    void start() {
        if (m_area.isEmpty()) return;
        m_was = Screen::grab(m_area);
        m_timer.start();
        m_go->setText(QStringLiteral("Stop"));
        emit said(QStringLiteral("Watching"));
    }
    void stop() {
        if (!m_timer.isActive()) return;
        m_timer.stop();
        m_go->setText(QStringLiteral("Start watching"));
    }
    void look() {
        const QImage now = Screen::grab(m_area);
        const double share = changed(m_was, now, m_tol->value());
        if (share * 100 <= m_share->value()) return;
        m_was = now;
        m_pic->setPixmap(QPixmap::fromImage(now.scaled(m_pic->size() - QSize(2, 2), Qt::KeepAspectRatio, Qt::SmoothTransformation)));
        m_log->insertItem(0, QStringLiteral("%1   %2 % changed").arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")), QString::number(share * 100, 'f', 1)));
        beep();
        emit said(QStringLiteral("It changed at %1").arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss"))));
        if (m_once->isChecked()) stop();
    }
    QPushButton *m_go;
    QLabel *m_where, *m_pic;
    QSpinBox *m_tol, *m_share;
    QCheckBox *m_once;
    QListWidget *m_log;
    QTimer m_timer;
    QRect m_area;
    QImage m_was;
};
}  // namespace

Tool *makeClicker(FormContext *c) { return new Clicker(c); }
Tool *makePresser(FormContext *c) { return new Presser(c); }
Tool *makePointer(FormContext *c) { return new Pointer(c); }
Tool *makeColours(FormContext *c) { return new Colours(c); }
Tool *makeRuler(FormContext *c) { return new Ruler(c); }
Tool *makeReader(FormContext *c) { return new Reader(c); }
Tool *makeWatch(FormContext *c) { return new Watch(c); }

// Tests reach these through the page.
QString toolPointerText(Tool *t, const QString &what) { auto *p = dynamic_cast<Pointer *>(t); return p ? p->text(what) : QString(); }
void toolPointerSet(Tool *t, QPoint p, const QColor &c, const Win::Info &w) {
    if (auto *x = dynamic_cast<Pointer *>(t)) x->hold(), x->set(p, c, w, {});   // held still: nothing of the real screen comes after
}
void toolRulerSet(Tool *t, QPoint a, QPoint b) {
    if (auto *x = dynamic_cast<Ruler *>(t)) x->setPoints(a, b);
}
QPair<int, int> toolRulerReach(const QImage &line, bool across, int mid, int tol) { return Ruler::reach(line, across, mid, tol); }
double toolWatchChanged(const QImage &a, const QImage &b, int tol) { return Watch::changed(a, b, tol); }
void toolColoursKeep(Tool *t, const QColor &c) {
    if (auto *x = dynamic_cast<Colours *>(t)) x->keep(c);
}
