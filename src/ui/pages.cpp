#include "ui/pages.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include "engine/monitors.h"
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QMenu>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSplitter>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include "core/defs.h"
#include "engine/engine.h"
#include "engine/screen.h"
#include "engine/winutil.h"
#include "ui/access.h"
#include "ui/custom.h"
#include "ui/games.h"
#include "ui/speed.h"
#include "ui/theme.h"
#include "ui/widgets.h"

// ------------------------------------------------------------------------------------------------ TextPage
TextPage::TextPage(FormContext *c, QWidget *parent) : QWidget(parent), m_c(c) {
    auto *lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    auto *split = new QSplitter(Qt::Horizontal);
    lay->addWidget(split);
    auto *side = new QWidget;
    side->setObjectName(QStringLiteral("browserSide"));
    side->setAttribute(Qt::WA_StyledBackground);
    auto *sl = new QVBoxLayout(side);
    sl->setContentsMargins(8, 10, 8, 10);
    sl->setSpacing(8);
    m_search = new QLineEdit;
    m_search->setPlaceholderText(QStringLiteral("Search snippets"));
    m_search->setClearButtonEnabled(true);
    sl->addWidget(m_search);
    m_list = new QListWidget;
    m_list->setStyleSheet(QStringLiteral("background: transparent;"));
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sl->addWidget(m_list, 1);
    auto *add = new QPushButton(QStringLiteral("New snippet"));
    auto *del = new QPushButton(QStringLiteral("Delete"));
    for (auto *b : {add, del}) {
        b->setFocusPolicy(Qt::TabFocus);
        sl->addWidget(b);
    }
    split->addWidget(side);

    auto *right = new QWidget;
    auto *rl = new QVBoxLayout(right);
    rl->setContentsMargins(18, 12, 18, 12);
    rl->setSpacing(10);
    auto *head = new QHBoxLayout;
    auto *title = new QLabel(QStringLiteral("Text snippets"));
    title->setObjectName(QStringLiteral("browserTitle"));
    m_count = Theme::dim({});
    head->addWidget(title);
    head->addWidget(m_count);
    head->addStretch(1);
    rl->addLayout(head);
    rl->addWidget(Theme::dim(QStringLiteral("Type the abbreviation anywhere, and it turns into the text. “btw” becomes “by the way”; “Btw” becomes “By the way”."), true));
    m_editor = new QWidget;
    auto *el = new QVBoxLayout(m_editor);
    el->setContentsMargins(0, 0, 0, 0);
    el->setSpacing(10);
    auto *r1 = new QHBoxLayout;
    m_on = new QCheckBox(QStringLiteral("On"));
    m_abbr = new QLineEdit;
    m_abbr->setPlaceholderText(QStringLiteral("Abbreviation"));
    m_abbr->setFixedWidth(240);
    QFont mono(QStringLiteral("Consolas"));
    mono.setPointSizeF(11);
    m_abbr->setFont(mono);
    m_problem = new QLabel;
    m_problem->setProperty("error", true);
    r1->addWidget(m_abbr);
    r1->addWidget(m_on);
    r1->addWidget(m_problem, 1);
    el->addLayout(r1);
    m_text = new QPlainTextEdit;
    m_text->setPlaceholderText(QStringLiteral("Text"));
    el->addWidget(m_text, 1);
    auto *tokens = new QHBoxLayout;
    tokens->addWidget(Theme::dim(QStringLiteral("Put in")));
    for (const auto &[label, tok] : {std::pair{"Date", "{date:yyyy-MM-dd}"}, std::pair{"Time", "{time:HH:mm}"}, std::pair{"Clipboard", "{clipboard}"}, std::pair{"Cursor", "{cursor}"}, std::pair{"Ask", "{input:Name}"}, std::pair{"Choose", "{choice:one|two}"}, std::pair{"Expression", "{upper(env('USERNAME'))}"}}) {
        auto *b = new QPushButton(QString::fromLatin1(label));
        b->setObjectName(QStringLiteral("chip"));
        connect(b, &QPushButton::clicked, this, [this, t = QString::fromLatin1(tok)] {
            m_text->insertPlainText(t);
            m_text->setFocus();
        });
        tokens->addWidget(b);
    }
    tokens->addStretch(1);
    el->addLayout(tokens);
    m_now = new QCheckBox(QStringLiteral("At once, without a space or other ending after it"));
    m_inside = new QCheckBox(QStringLiteral("Also inside a word"));
    m_case = new QCheckBox(QStringLiteral("Only with exactly these capitals"));
    m_regex = new QCheckBox(QStringLiteral("The abbreviation is a pattern (regex). Its groups are {g1}, {g2}…"));
    m_paste = new QCheckBox(QStringLiteral("Paste instead of typing (faster for long texts; the clipboard is put back)"));
    for (auto *b : {m_now, m_inside, m_case, m_regex, m_paste}) el->addWidget(b);
    auto *r2 = new QHBoxLayout;
    r2->addWidget(Theme::dim(QStringLiteral("Only in")));
    m_apps = new QLineEdit;
    m_apps->setPlaceholderText(QStringLiteral("Every program. Or: chrome.exe, outlook.exe"));
    r2->addWidget(m_apps, 1);
    el->addLayout(r2);
    rl->addWidget(m_editor, 1);
    split->addWidget(right);
    split->setStretchFactor(1, 1);
    split->setSizes({300, 900});

    connect(m_search, &QLineEdit::textChanged, this, &TextPage::refresh);
    connect(m_list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *i) {
        if (m_busy || !i) return;
        m_id = i->data(Qt::UserRole).toString();
        load();
    });
    connect(add, &QPushButton::clicked, this, [this] {
        Snippet s;
        s.id = newId();
        m_c->lib->snippets.append(s);
        m_id = s.id;
        m_search->clear();
        m_c->lib->touch();
        refresh();
        m_abbr->setFocus();
    });
    connect(del, &QPushButton::clicked, this, [this] {
        const QString id = m_id;
        m_c->lib->snippets.removeIf([&](const Snippet &s) { return s.id == id; });
        m_id.clear();
        m_c->lib->touch();
        refresh();
    });
    auto save = [this] {
        Snippet *s = current();
        if (m_busy || !s) return;
        s->abbr = m_abbr->text();
        s->text = m_text->toPlainText();
        s->on = m_on->isChecked();
        s->immediate = m_now->isChecked();
        s->insideWord = m_inside->isChecked();
        s->matchCase = m_case->isChecked();
        s->regex = m_regex->isChecked();
        s->paste = m_paste->isChecked();
        s->apps = m_apps->text();
        m_c->lib->touch();
        refresh();
    };
    connect(m_abbr, &QLineEdit::textEdited, this, save);
    connect(m_apps, &QLineEdit::textEdited, this, save);
    connect(m_text, &QPlainTextEdit::textChanged, this, save);
    for (auto *b : {m_on, m_now, m_inside, m_case, m_regex, m_paste}) connect(b, &QCheckBox::clicked, this, save);
    refresh();
}

Snippet *TextPage::current() {
    for (Snippet &s : m_c->lib->snippets)
        if (s.id == m_id) return &s;
    return nullptr;
}

void TextPage::refresh() {
    const bool was = m_busy;
    m_busy = true;
    m_list->clear();
    auto &ss = m_c->lib->snippets;
    if (!current()) m_id = ss.isEmpty() ? QString() : ss.first().id;
    const QString q = m_search->text().toLower();
    for (const Snippet &s : std::as_const(ss)) {
        if (!q.isEmpty() && !(s.abbr + QLatin1Char(' ') + s.text).toLower().contains(q)) continue;
        auto *i = new QListWidgetItem(QStringLiteral("%1     %2").arg(s.abbr.isEmpty() ? QStringLiteral("(new)") : s.abbr, s.text.simplified().left(60)), m_list);
        i->setData(Qt::UserRole, s.id);
        if (!s.on) i->setForeground(Theme::TEXT_DIM);
        if (s.id == m_id) m_list->setCurrentItem(i);
    }
    m_count->setText(QStringLiteral("%1 snippets").arg(ss.size()));
    m_busy = was;
    load();
}

void TextPage::load() {
    Snippet *s = current();
    m_editor->setEnabled(s);
    const bool was = m_busy;
    m_busy = true;
    const Snippet e;
    const Snippet &x = s ? *s : e;
    if (m_abbr->text() != x.abbr) m_abbr->setText(x.abbr);
    if (m_text->toPlainText() != x.text) m_text->setPlainText(x.text);
    if (m_apps->text() != x.apps) m_apps->setText(x.apps);
    m_on->setChecked(x.on);
    m_now->setChecked(x.immediate || x.regex);
    m_now->setEnabled(!x.regex);
    m_inside->setChecked(x.insideWord);
    m_inside->setEnabled(!x.regex);
    m_case->setChecked(x.matchCase);
    m_regex->setChecked(x.regex);
    m_paste->setChecked(x.paste);
    QString bad;
    if (x.regex) {
        const QRegularExpression re(x.abbr);
        if (!re.isValid()) bad = re.errorString();
    }
    for (const Snippet &o : std::as_const(m_c->lib->snippets))
        if (s && o.id != x.id && o.on && !x.abbr.isEmpty() && o.abbr == x.abbr && o.apps == x.apps) bad = QStringLiteral("Another snippet has this abbreviation");
    m_problem->setText(bad);
    m_busy = was;
}

// -------------------------------------------------------------------------------------------- ActivityPage
static QTreeWidget *table(const QStringList &cols) {
    auto *t = new QTreeWidget;
    t->setRootIsDecorated(false);
    t->setUniformRowHeights(true);
    t->setHeaderLabels(cols);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->header()->setStretchLastSection(false);
    t->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int i = 1; i < cols.size(); ++i) t->header()->setSectionResizeMode(i, QHeaderView::ResizeToContents);
    return t;
}

ActivityPage::ActivityPage(FormContext *c, QWidget *parent) : QWidget(parent), m_c(c) {
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(8, 2, 8, 8);  // its tables are wells: room around them
    auto *split = new QSplitter(Qt::Vertical);
    lay->addWidget(split);
    auto *upper = new QSplitter(Qt::Horizontal);
    auto box = [](const QString &title, QWidget *w, QToolButton *b = nullptr) {
        auto *x = new QWidget;
        auto *l = new QVBoxLayout(x);
        l->setContentsMargins(0, 0, 0, 0);
        l->setSpacing(0);
        auto *h = new QHBoxLayout;
        h->addWidget(Theme::panelTitle(title));
        h->addStretch(1);
        if (b) h->addWidget(b);
        l->addLayout(h);
        l->addWidget(w, 1);
        return x;
    };
    m_runs = table({QStringLiteral("Macro"), QStringLiteral("Started by"), QStringLiteral("Time")});
    auto *stopAll = Theme::iconButton(QStringLiteral("stop"), QStringLiteral("Stop all"));
    emptyHint(m_runs, QStringLiteral("Nothing is playing"));
    upper->addWidget(box(QStringLiteral("Running"), m_runs, stopAll));
    m_triggers = table({QStringLiteral("Macro"), QStringLiteral("Trigger"), QStringLiteral("When")});
    emptyHint(m_triggers, QStringLiteral("No macro starts by itself yet"));
    upper->addWidget(box(QStringLiteral("Triggers"), m_triggers));
    m_vars = table({QStringLiteral("Variable"), QStringLiteral("Value")});
    m_vars->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    emptyHint(m_vars, QStringLiteral("Variables a macro keeps between plays show here"));
    upper->addWidget(box(QStringLiteral("Kept variables"), m_vars));
    upper->setSizes({340, 560, 340});
    split->addWidget(upper);
    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(2000);
    m_log->setProperty("well", true);
    QFont mono(QStringLiteral("Consolas"));
    mono.setPointSizeF(9.5);
    m_log->setFont(mono);
    auto *clear = Theme::iconButton(QStringLiteral("delete"), QStringLiteral("Clear"));
    split->addWidget(box(QStringLiteral("Log"), m_log, clear));
    split->setSizes({360, 300});
    connect(stopAll, &QToolButton::clicked, c->engine, &Engine::stopAll);
    connect(clear, &QToolButton::clicked, this, [this] {
        m_c->engine->clearLog();
        m_shown = -1;
        refreshLog();
    });
    m_runs->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_runs, &QWidget::customContextMenuRequested, this, [this](const QPoint &p) {
        QTreeWidgetItem *i = m_runs->itemAt(p);
        if (!i) return;
        const quint64 id = i->data(0, Qt::UserRole).toULongLong();
        QMenu m;
        m.addAction(QStringLiteral("Stop"), this, [this, id] { m_c->engine->stopRun(id); });
        m.addAction(QStringLiteral("Pause / go on"), this, [this, id] {
            if (auto r = m_c->engine->run(id)) r->setPaused(!r->paused());
        });
        m.exec(m_runs->viewport()->mapToGlobal(p));
    });
    m_vars->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_vars, &QWidget::customContextMenuRequested, this, [this](const QPoint &p) {
        QTreeWidgetItem *i = m_vars->itemAt(p);
        if (!i) return;
        QMenu m;
        const QString n = i->text(0);
        m.addAction(QStringLiteral("Copy the value"), this, [i] { QApplication::clipboard()->setText(i->data(1, Qt::UserRole).toString()); });
        m.addAction(QStringLiteral("Delete"), this, [this, n] {
            m_c->engine->deleteGlobal(n);
            refresh();
        });
        m.exec(m_vars->viewport()->mapToGlobal(p));
    });
    connect(m_triggers, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *i, int col) {
        if (col != 0) return;
        Macro *m = m_c->lib->macro(i->data(0, Qt::UserRole).toString());
        if (!m) return;
        for (Trigger &t : m->triggers)
            if (t.id == i->data(1, Qt::UserRole).toString()) t.on = i->checkState(0) == Qt::Checked;
        m_c->lib->touch();
    });
    m_timer.setInterval(400);
    connect(&m_timer, &QTimer::timeout, this, &ActivityPage::refresh);
    m_logTimer.setSingleShot(true);
    m_logTimer.setInterval(120);
    connect(&m_logTimer, &QTimer::timeout, this, &ActivityPage::refreshLog);
    connect(c->engine, &Engine::logged, this, [this] {
        if (isVisible() && !m_logTimer.isActive()) m_logTimer.start();
    }, Qt::QueuedConnection);
    connect(c->lib, &Library::changed, this, [this] {
        if (isVisible()) m_triggers->setProperty("stale", true);
    });
}

void ActivityPage::showEvent(QShowEvent *) {
    m_triggers->setProperty("stale", true);
    refresh();
    refreshLog();
    m_timer.start();
}

void ActivityPage::hideEvent(QHideEvent *) { m_timer.stop(); }

void ActivityPage::refresh() {
    const auto runs = m_c->engine->runs();
    while (m_runs->topLevelItemCount() > runs.size()) delete m_runs->takeTopLevelItem(m_runs->topLevelItemCount() - 1);
    for (int k = 0; k < runs.size(); ++k) {
        QTreeWidgetItem *i = m_runs->topLevelItem(k);
        if (!i) i = new QTreeWidgetItem(m_runs);
        i->setData(0, Qt::UserRole, runs[k].id);
        i->setText(0, runs[k].name + (runs[k].paused ? QStringLiteral("  (paused)") : QString()));
        i->setIcon(0, Theme::icon(QStringLiteral("play"), 13, Theme::PLAYHEAD));
        i->setText(1, runs[k].source);
        i->setText(2, QStringLiteral("%1 s").arg(double(runs[k].elapsedMs) / 1000, 0, 'f', 1));
    }
    if (m_triggers->property("stale").toBool()) {
        m_triggers->setProperty("stale", false);
        const QSignalBlocker b(m_triggers);
        m_triggers->clear();
        for (const Macro &m : std::as_const(m_c->lib->macros))
            for (const Trigger &t : m.triggers) {
                const Def *d = triggerDefs().find(t.kind);
                auto *i = new QTreeWidgetItem(m_triggers, {m.name, d ? d->name : t.kind, triggerDefs().summary(t.kind, t.p, m_c->lib) + (m.devices.empty() ? QString() : QStringLiteral("  (%1)").arg(m.devices.text()))});
                i->setData(0, Qt::UserRole, m.id);
                i->setData(1, Qt::UserRole, t.id);
                i->setCheckState(0, t.on ? Qt::Checked : Qt::Unchecked);
                if (!m.on) i->setForeground(0, Theme::TEXT_DIM);
                i->setIcon(1, Theme::icon(d ? d->icon : QString(), 13));
            }
    }
    const QVariantMap vars = m_c->engine->globals();
    m_vars->clear();
    for (auto it = vars.begin(); it != vars.end(); ++it) {
        auto *i = new QTreeWidgetItem(m_vars, {it.key(), Expr::toStr(it.value()).simplified().left(120)});
        i->setData(1, Qt::UserRole, Expr::toStr(it.value()));
    }
}

void ActivityPage::refreshLog() {
    const auto l = m_c->engine->logLines();
    if (m_shown < 0 || m_shown > l.size()) {
        m_log->clear();
        m_shown = 0;
    }
    for (; m_shown < l.size(); ++m_shown) {
        const LogLine &x = l[m_shown];
        const QString col = x.level == QLatin1String("error") ? Theme::ERROR_.name() : x.level == QLatin1String("log") ? Theme::hex("#ffb08a") : x.level == QLatin1String("start") ? Theme::hex("#d8d8dc") : Theme::hex("#8b8b93");
        const QString what = x.level == QLatin1String("start") ? QStringLiteral("started") + (x.text.isEmpty() ? QString() : QStringLiteral(" by ") + x.text) : x.text;
        m_log->appendHtml(Theme::rich(QStringLiteral("<span style='color:DIM'>%1</span>&nbsp;&nbsp;<span style='color:%2'>%3%4</span>").arg(x.at.toString(QStringLiteral("HH:mm:ss.zzz")), col, x.macro.isEmpty() ? QString() : x.macro.toHtmlEscaped() + QStringLiteral(":&nbsp; "), what.toHtmlEscaped().replace(QLatin1Char('\n'), QLatin1String("<br>")))));
    }
}

// ------------------------------------------------------------------------------------------ SettingsDialog
SettingsDialog::SettingsDialog(FormContext *c, QWidget *parent) : QDialog(parent), m_c(c) {
    setWindowTitle(QStringLiteral("Settings"));
    setMinimumWidth(500);
    auto *l = new QVBoxLayout(this);
    l->setSpacing(10);
    Library *lib = c->lib;
    auto *g1 = new QGroupBox(QStringLiteral("Starting"));
    auto *v1 = new QVBoxLayout(g1);
    auto *start = new QCheckBox(QStringLiteral("Start with Windows, in the notification area"));
    start->setChecked(Win::startWithWindows());
    connect(start, &QCheckBox::toggled, this, [](bool on) { Win::setStartWithWindows(on); });
    auto check = [&](const char *key, bool def, const QString &text) {
        auto *b = new QCheckBox(text);
        b->setChecked(lib->setting(QLatin1String(key), def).toBool());
        connect(b, &QCheckBox::toggled, this, [lib, k = QString::fromLatin1(key)](bool on) { lib->setSetting(k, on); });
        return b;
    };
    v1->addWidget(start);
    v1->addWidget(check("closeToTray", true, QStringLiteral("Closing the window keeps Keyrondo running in the notification area")));
    QCheckBox *intro = check("intro", true, QStringLiteral("Play the start-up animation"));
    intro->setToolTip(QStringLiteral("Keyrondo's icon and name, then the window opens. A key or a click skips it. "
                                     "Never when Accessibility › Movement is Less, or is As in Windows with Windows' animation effects off."));
    v1->addWidget(intro);
    l->addWidget(g1);
    auto *g2 = new QGroupBox(QStringLiteral("Keys that work everywhere"));
    auto *f2 = new QFormLayout(g2);
    auto key = [&](const char *k, const char *def, const QString &name) {
        auto *e = new KeyField(c, true);
        e->setValue(lib->setting(QLatin1String(k), QLatin1String(def)).toString());
        connect(e, &KeyField::changed, this, [lib, k = QString::fromLatin1(k)](const QString &s) { lib->setSetting(k, s); });
        f2->addRow(name, e);
    };
    key("hkPanic", "Ctrl+Alt+Esc", QStringLiteral("Stop every macro"));
    key("hkSuspend", "Ctrl+Alt+Pause", QStringLiteral("Hotkeys on / off"));
    key("hkRecord", "Ctrl+Alt+F9", QStringLiteral("Record: start and stop"));
    key("hkQuick", "Ctrl+Alt+Space", QStringLiteral("Run a macro by name"));
    key("hkScan", "Ctrl+Alt+F8", QStringLiteral("Find out how fast the game in front is"));
    l->addWidget(g2);
    auto *ge = new QGroupBox(QStringLiteral("Emergency stop"));
    auto *ve = new QVBoxLayout(ge);
    auto *fon = check("failOn", true, QStringLiteral("Stop every macro and flow with this key, whatever is going on"));
    ve->addWidget(fon);
    auto *fe = new QFormLayout;
    auto *fkey = new KeyField(c, true);
    fkey->setValue(lib->setting(QStringLiteral("failKeys"), QStringLiteral("Esc")).toString());
    connect(fkey, &KeyField::changed, this, [lib](const QString &s) { lib->setSetting(QStringLiteral("failKeys"), s); });
    fe->addRow(QStringLiteral("Key, or several together"), fkey);
    Access::name(fkey, QStringLiteral("Emergency stop key"));
    auto *how = new QComboBox;
    how->addItem(QStringLiteral("When it has been held"), QStringLiteral("hold"));
    how->addItem(QStringLiteral("As soon as it's pressed"), QStringLiteral("press"));
    how->setCurrentIndex(lib->setting(QStringLiteral("failHow")).toString() == QLatin1String("press") ? 1 : 0);
    fe->addRow(QStringLiteral("Stops"), how);
    Access::name(how, QStringLiteral("When the emergency stop works"));
    Param ps;
    ps.min = 0.2, ps.max = 600;
    auto *secs = new NumField(ps);
    secs->setValue(lib->setting(QStringLiteral("failSecs"), 15).toDouble());
    connect(secs, &NumField::edited, this, [lib, secs] { lib->setSetting(QStringLiteral("failSecs"), secs->value().toDouble()); });
    fe->addRow(QStringLiteral("Seconds to hold it"), secs);
    Access::name(secs, QStringLiteral("Seconds to hold the emergency stop"));
    ve->addLayout(fe);
    auto *fhint = Theme::dim({}, true);
    ve->addWidget(fhint);
    const auto showFail = [=] {
        const bool on = fon->isChecked(), press = how->currentIndex() == 1;
        fkey->setEnabled(on);
        how->setEnabled(on);
        secs->setEnabled(on && !press);
        fhint->setText(!on ? QStringLiteral("Off. “Stop every macro” above still works.")
                       : press ? QStringLiteral("One press stops everything that runs. A key you use often, such as Esc, then ends macros by accident: several keys together are safer.")
                               : QStringLiteral("Held without a break, only by hand: a macro that presses the key itself doesn't count. It also works while hotkeys are off."));
    };
    connect(fon, &QCheckBox::toggled, this, showFail);
    connect(how, &QComboBox::activated, this, [=](int i) {
        lib->setSetting(QStringLiteral("failHow"), i == 1 ? QStringLiteral("press") : QStringLiteral("hold"));
        showFail();
    });
    showFail();
    l->addWidget(ge);
    auto *g3 = new QGroupBox(QStringLiteral("Playing from the editor"));
    auto *v3 = new QVBoxLayout(g3);
    v3->addWidget(check("testBack", true, QStringLiteral("Bring the window you were in before to the front first")));
    auto *f3 = new QFormLayout;
    Param p;
    p.min = 0, p.max = 60;
    auto *delay = new NumField(p);
    delay->setValue(lib->setting(QStringLiteral("testDelay"), 0.5).toDouble());
    connect(delay, &NumField::edited, this, [lib, delay] { lib->setSetting(QStringLiteral("testDelay"), delay->value().toDouble()); });
    f3->addRow(QStringLiteral("Seconds before it starts"), delay);
    v3->addLayout(f3);
    l->addWidget(g3);
    auto *g4 = new QGroupBox(QStringLiteral("Input"));
    auto *v4 = new QVBoxLayout(g4);
    v4->addWidget(check("scanCodes", false, QStringLiteral("Send scan codes only (for a game that ignores keys)")));
    v4->addWidget(check("errorOsd", true, QStringLiteral("Show a message on screen when a macro fails")));
    v4->addWidget(check("gestureTrail", true, QStringLiteral("Show the line of a mouse gesture while it's drawn")));
    l->addWidget(g4);
    auto *gsp = new QGroupBox(QStringLiteral("Spoken commands"));
    auto *fv = new QFormLayout(gsp);
    QCheckBox *voiceOn = check("voiceOn", true, QStringLiteral("Listen for the spoken commands of macros and flows"));
    voiceOn->setToolTip(QStringLiteral("Only while a macro or flow has a spoken command as its trigger. Windows' own speech recognition, on this PC"));
    fv->addRow(voiceOn);
    auto *voiceKey = new KeyField(c, false);
    voiceKey->setValue(lib->setting(QStringLiteral("voiceKey")).toString());
    voiceKey->setToolTip(QStringLiteral("Empty: always, while there's a spoken command"));
    connect(voiceKey, &KeyField::changed, this, [lib](const QString &k) { lib->setSetting(QStringLiteral("voiceKey"), k); });
    fv->addRow(QStringLiteral("Only while this key is held"), voiceKey);
    const QString state = c->engine && c->engine->monitors() ? c->engine->monitors()->voiceState() : QString();
    auto *said = Theme::dim(state.isEmpty() ? QStringLiteral("No macro or flow has a spoken command now; the microphone isn't used.") : state + QLatin1Char('.'), true);
    said->setObjectName(QStringLiteral("voiceState"));
    fv->addRow(said);
    l->addWidget(gsp);
    auto *r = new QHBoxLayout;
    auto *gb = new QGroupBox(QStringLiteral("Games"));
    auto *gv = new QVBoxLayout(gb);
    auto *block = check("blockGames", true, QStringLiteral("Turn macros off while a blocked game is running"));
    gv->addWidget(block);
    auto *games = new QPushButton(QStringLiteral("Blocked games…"));
    games->setAutoDefault(false);
    connect(games, &QPushButton::clicked, this, [this, block] {
        GamesDialog d(m_c, this);
        d.exec();
        block->setChecked(m_c->lib->blockGames());
    });
    gv->addWidget(games, 0, Qt::AlignLeft);
    l->insertWidget(l->count(), gb);
    auto *gs = new QGroupBox(QStringLiteral("Speed and updates"));
    auto *sv = new QVBoxLayout(gs);
    auto *cap = check("autoCap", true, QStringLiteral("Find the fastest speed cap for this PC by itself"));
    auto *capRow = new QHBoxLayout;
    capRow->addWidget(cap, 1);
    sv->addLayout(capRow);
    sv->addWidget(check("updateAuto", true, QStringLiteral("Look for updates by itself, at the start and once a day")));
    auto *speed = new QPushButton(QStringLiteral("Speed…"));
    speed->setAutoDefault(false);
    connect(speed, &QPushButton::clicked, this, [this, cap] {
        SpeedDialog d(m_c, false, this);
        d.exec();
        cap->setChecked(m_c->lib->autoCap());
    });
    capRow->addWidget(speed);
    auto *gcap = check("gameCaps", true, QStringLiteral("In a game, don't play faster than the game can take"));
    auto *gcRow = new QHBoxLayout;
    gcRow->addWidget(gcap, 1);
    auto *gspeed = new QPushButton(QStringLiteral("Speed of games…"));
    gspeed->setAutoDefault(false);
    connect(gspeed, &QPushButton::clicked, this, [this, gcap] {
        emit m_c->engine->wantGameSpeeds();
        gcap->setChecked(m_c->lib->gameCaps());
    });
    gcRow->addWidget(gspeed);
    sv->insertLayout(1, gcRow);
    sv->insertWidget(2, check("liveFrames", true, QStringLiteral("Macros in frames follow the pictures a game really draws, where they can")));
    l->insertWidget(l->count(), gs);
    auto *acc = new QPushButton(QStringLiteral("Accessibility…"));
    acc->setAutoDefault(false);
    connect(acc, &QPushButton::clicked, this, [this] { AccessDialog(m_c, this).exec(); });
    auto *cust = new QPushButton(QStringLiteral("Customise…"));
    cust->setAutoDefault(false);
    connect(cust, &QPushButton::clicked, this, [this] { CustomDialog(m_c, this).exec(); });
    r->addWidget(cust);
    r->addWidget(acc);
    auto *folder = new QPushButton(QStringLiteral("Open the data folder"));
    connect(folder, &QPushButton::clicked, this, [lib] { QDesktopServices::openUrl(QUrl::fromLocalFile(lib->dir())); });
    r->addWidget(folder);
    r->addStretch(1);
    auto *close = new QPushButton(QStringLiteral("Close"));
    close->setDefault(true);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    r->addWidget(close);
    l->addLayout(r);
}
