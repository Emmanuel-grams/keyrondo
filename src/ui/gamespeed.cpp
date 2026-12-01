#include "ui/gamespeed.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLocale>
#include <QShortcut>
#include <QVBoxLayout>

#include "engine/engine.h"
#include "engine/winutil.h"
#include "ui/theme.h"

static QString ms(int us) { return QLocale(QLocale::English).toString(us / 1000.0, 'f', us < 10000 ? 1 : 0) + QStringLiteral(" ms"); }

QString gameRateText(const GameSpeed &g) {
    if (g.rate() <= 0) return QStringLiteral("–");
    if (g.fpsOwn > 0) return QStringLiteral("%1 fps (by hand)").arg(Frames::rate(g.fpsOwn));
    return g.isSteady() ? QStringLiteral("%1 fps").arg(Frames::rate(g.fps)) : QStringLiteral("%1 fps (varies %2–%3)").arg(Frames::rate(g.fps)).arg(qRound(g.fpsLow)).arg(qRound(g.fpsHigh));
}

QString gameFoundText(const GameSpeed &g) {
    QStringList l;
    if (g.rate() > 0) l << gameRateText(g);
    if (g.limits()) l << QStringLiteral("up to ") + gameSpeedText(g);
    return l.join(QStringLiteral(", "));
}

QString gameSpeedText(const GameSpeed &g) {
    if (!g.limits()) return QStringLiteral("–");
    const double n = g.presses();
    return QStringLiteral("%1 presses/s").arg(n < 10 ? QLocale(QLocale::English).toString(n, 'f', 1) : QLocale(QLocale::English).toString(int(n)));
}

// ------------------------------------------------------------------------------------------ GameSpeedEdit
GameSpeedEdit::GameSpeedEdit(FormContext *, const GameSpeed &g, QWidget *parent) : QDialog(parent), m_g(g) {
    setWindowTitle(QStringLiteral("What a game can take"));
    setMinimumWidth(460);
    auto *l = new QVBoxLayout(this);
    auto *f = new QFormLayout;
    m_name = new QLineEdit(g.name);
    m_exe = new QLineEdit(g.exe);
    m_exe->setPlaceholderText(QStringLiteral("game.exe"));
    m_exe->setEnabled(g.exe.isEmpty());
    Param p;
    p.min = 0, p.max = 5000;
    m_hold = new NumField(p);
    m_gap = new NumField(p);
    m_hold->setValue((g.exe.isEmpty() ? 20000 : g.hold) / 1000.0);
    m_gap->setValue((g.exe.isEmpty() ? 20000 : g.gap) / 1000.0);
    p.max = 1000;
    m_fps = new NumField(p);
    m_fps->setValue(g.fpsOwn);
    m_fps->setToolTip(QStringLiteral("What you capped the game at, in its settings or your graphics driver's. 0: as measured"));
    f->addRow(QStringLiteral("Game"), m_name);
    f->addRow(QStringLiteral("Executable"), m_exe);
    f->addRow(QStringLiteral("A key is down for at least (ms)"), m_hold);
    f->addRow(QStringLiteral("and up for at least (ms)"), m_gap);
    f->addRow(QStringLiteral("Capped at (frames a second, 0: as measured)"), m_fps);
    l->addLayout(f);
    m_live = new QCheckBox(QStringLiteral("Macros may follow its real pictures"));
    m_live->setToolTip(QStringLiteral("For macros whose frame rate is “Real pictures”. Off: they use the number above in this game"));
    m_live->setChecked(g.live);
    l->addWidget(m_live);
    m_rate = Theme::dim({}, true);
    l->addWidget(m_rate);
    m_result = Theme::dim({}, true);
    l->addWidget(m_result);
    l->addWidget(Theme::dim(QStringLiteral("A game that looks at the keys once per picture needs a bit more than one picture for each: 20 ms at 60 pictures a second, 9 ms at 144."), true));
    auto *b = new QHBoxLayout;
    m_ok = new QPushButton(QStringLiteral("OK"));
    m_ok->setDefault(true);
    auto *no = new QPushButton(QStringLiteral("Cancel"));
    b->addStretch(1);
    b->addWidget(m_ok);
    b->addWidget(no);
    l->addLayout(b);
    connect(m_ok, &QPushButton::clicked, this, &QDialog::accept);
    connect(no, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_exe, &QLineEdit::textChanged, this, &GameSpeedEdit::show_);
    connect(m_hold, &NumField::edited, this, &GameSpeedEdit::show_);
    connect(m_gap, &NumField::edited, this, &GameSpeedEdit::show_);
    connect(m_fps, &NumField::edited, this, &GameSpeedEdit::show_);
    show_();
}

GameSpeed GameSpeedEdit::value() const {
    GameSpeed g = m_g;
    g.exe = Library::gameExe(m_exe->text());
    g.name = m_name->text().trimmed();
    if (g.name.isEmpty()) g.name = QFileInfo(g.exe).completeBaseName();
    const int hold = qRound(m_hold->value().toDouble() * 1000), gap = qRound(m_gap->value().toDouble() * 1000);
    if (hold != g.hold || gap != g.gap || g.how.isEmpty()) g.how = QStringLiteral("hand");
    g.hold = hold;
    g.gap = gap;
    g.fpsOwn = qMax(0.0, m_fps->value().toDouble());
    g.live = m_live->isChecked();
    return g;
}

void GameSpeedEdit::show_() {
    const GameSpeed g = value();
    m_ok->setEnabled(g.valid());
    m_result->setText(g.limits() ? QStringLiteral("Up to %1 of one key.").arg(gameSpeedText(g)) : QStringLiteral("Macros play at any speed in it."));
    const FrameRate r{g.fps, g.fps, g.fpsLow, g.fpsHigh, g.steady, false, {}};
    m_rate->setText(g.fpsOwn > 0 ? QStringLiteral("One frame: %1 ms.").arg(1000 / g.fpsOwn, 0, 'f', 2) : g.fps > 0 ? QStringLiteral("Measured: %1.").arg(r.text()) : QStringLiteral("Its frame rate isn't known."));
}

// ------------------------------------------------------------------------------------------ GameSpeedDialog
GameSpeedDialog::GameSpeedDialog(FormContext *c, GameTest *t, QWidget *parent) : QDialog(parent), m_c(c), m_t(t) {
    setWindowTitle(QStringLiteral("Speed of games"));
    resize(880, 780);
    auto *l = new QVBoxLayout(this);
    l->setSpacing(9);
    m_on = new QCheckBox(QStringLiteral("In a game, don't play faster than the game can take"));
    QFont f = m_on->font();
    f.setPointSizeF(f.pointSizeF() + 1);
    f.setBold(true);
    m_on->setFont(f);
    m_on->setChecked(c->lib->gameCaps());
    l->addWidget(m_on);
    l->addWidget(Theme::dim(QStringLiteral("While one of these games is in front, macros, turbo and the auto clicker keep every key down, and up, for as long as that game needs to notice it. Macros that are slower anyway stay as they are. A macro can be excepted under Playback."), true));
    m_list = new QTreeWidget;
    m_list->setRootIsDecorated(false);
    m_list->setUniformRowHeights(true);
    m_list->setHeaderLabels({QStringLiteral("Game"), QStringLiteral("At most"), QStringLiteral("Down"), QStringLiteral("Up"), QStringLiteral("Frame rate"), QStringLiteral("How it's known")});
    m_list->setColumnWidth(0, 190);
    m_list->setColumnWidth(1, 110);
    m_list->setColumnWidth(2, 62);
    m_list->setColumnWidth(3, 62);
    m_list->setColumnWidth(4, 150);
    m_list->setAccessibleName(QStringLiteral("Games"));
    m_list->setToolTip(QStringLiteral("Untick a game to play at any speed in it. Double-click it to change its numbers."));
    l->addWidget(m_list, 1);
    auto *r = new QHBoxLayout;
    auto *add = new QPushButton(QStringLiteral("Add by hand…"));
    m_edit = new QPushButton(QStringLiteral("Change…"));
    m_remove = new QPushButton(QStringLiteral("Remove"));
    for (auto *b : {add, m_edit, m_remove}) {
        b->setAutoDefault(false);
        r->addWidget(b);
    }
    r->addStretch(1);
    l->addLayout(r);

    auto *lg = new QGroupBox(QStringLiteral("Macros timed in frames"));
    auto *ll = new QVBoxLayout(lg);
    ll->setSpacing(7);
    auto *lr = new QHBoxLayout;
    m_live = new QCheckBox(QStringLiteral("Follow the pictures a game really draws"));
    m_live->setToolTip(QStringLiteral("For macros whose frame rate is “Real pictures”: 16 frames are 16 pictures of the game, also when its frame rate changes"));
    m_live->setChecked(c->lib->liveFrames());
    lr->addWidget(m_live, 1);
    lr->addWidget(Theme::dim(QStringLiteral("Show the frame rate")));
    m_hud = new QComboBox;
    m_hud->setAccessibleName(QStringLiteral("Show the frame rate"));
    m_hud->addItem(QStringLiteral("Never"), QStringLiteral("off"));
    m_hud->addItem(QStringLiteral("While such a macro runs"), QStringLiteral("macro"));
    m_hud->addItem(QStringLiteral("Always in games"), QStringLiteral("always"));
    m_hud->setCurrentIndex(qMax(0, m_hud->findData(c->lib->setting(QStringLiteral("liveHud"), QStringLiteral("macro")).toString())));
    lr->addWidget(m_hud);
    ll->addLayout(lr);
    auto *lr2 = new QHBoxLayout;
    m_events = new QCheckBox(QStringLiteral("Use Windows' report of pictures where nothing else works (as administrator)"));
    m_events->setToolTip(QStringLiteral("Keyrondo has to run as administrator for it (File › Restart as administrator). New, and not tried on many PCs"));
    m_events->setChecked(c->lib->setting(QStringLiteral("liveEvents")).toBool());
    lr2->addWidget(m_events, 1);
    lr2->addWidget(Theme::dim(QStringLiteral("If a game stands still, go on after")));
    Param stall;
    stall.min = 50, stall.max = 10000;
    m_stall = new NumField(stall);
    m_stall->setAccessibleName(QStringLiteral("If a game stands still, go on after so many ms"));
    m_stall->setToolTip(QStringLiteral("So that no key stays down when a game freezes"));
    m_stall->setFixedWidth(64);
    m_stall->setValue(c->lib->setting(QStringLiteral("liveStall"), 250).toInt());
    lr2->addWidget(m_stall);
    lr2->addWidget(Theme::dim(QStringLiteral("ms")));
    ll->addLayout(lr2);
    l->addWidget(lg);
    connect(m_live, &QCheckBox::toggled, this, [this](bool on) { m_c->lib->setSetting(QStringLiteral("liveFrames"), on); });
    connect(m_events, &QCheckBox::toggled, this, [this](bool on) { m_c->lib->setSetting(QStringLiteral("liveEvents"), on); });
    connect(m_hud, &QComboBox::currentIndexChanged, this, [this] { m_c->lib->setSetting(QStringLiteral("liveHud"), m_hud->currentData().toString()); });
    connect(m_stall, &NumField::edited, this, [this] {
        const int v = m_stall->value().toInt();
        if (v >= 50) m_c->lib->setSetting(QStringLiteral("liveStall"), v);
    });

    auto *g = new QGroupBox(QStringLiteral("Scan a game"));
    auto *gl = new QVBoxLayout(g);
    gl->setSpacing(7);
    auto *form = new QFormLayout;
    m_game = new QComboBox;
    m_game->setAccessibleName(QStringLiteral("Game to scan"));
    auto *again = Theme::iconButton(QStringLiteral("refresh"), QStringLiteral("Look again which programs are running"), 13);
    auto *gr = new QHBoxLayout;
    gr->addWidget(m_game, 1);
    gr->addWidget(again);
    form->addRow(QStringLiteral("Game"), gr);
    m_way = new QComboBox;
    m_way->setAccessibleName(QStringLiteral("How to scan"));
    m_way->addItem(QStringLiteral("Only the frame rate: nothing is pressed"), QStringLiteral("rate"));
    m_way->addItem(QStringLiteral("Only look: frame rate and an estimate, nothing is pressed"), QStringLiteral("look"));
    m_way->addItem(QStringLiteral("Test with a key that switches or goes round"), QStringLiteral("round"));
    m_way->addItem(QStringLiteral("Test with a key, and one that undoes it"), QStringLiteral("undo"));
    form->addRow(QStringLiteral("How"), m_way);
    gl->addLayout(form);
    auto keyRow = [&](KeyField **k, const QString &label) {
        auto *w = new QWidget;
        auto *h = new QFormLayout(w);
        h->setContentsMargins(0, 0, 0, 0);
        *k = new KeyField(c, false);
        h->addRow(label, *k);
        return w;
    };
    m_keyRow = keyRow(&m_key, QStringLiteral("Key to test with"));
    m_backRow = keyRow(&m_back, QStringLiteral("Key that undoes it"));
    auto *kr = new QHBoxLayout;
    kr->addWidget(m_keyRow, 1);
    kr->addWidget(m_backRow, 1);
    gl->addLayout(kr);
    m_hint = Theme::dim({}, true);
    gl->addWidget(m_hint);
    m_bar = new QProgressBar;
    m_bar->setRange(0, 100);
    m_bar->hide();
    gl->addWidget(m_bar);
    m_state = new QLabel;
    m_state->setWordWrap(true);
    m_state->hide();
    gl->addWidget(m_state);
    auto *hk = new QHBoxLayout;
    m_go = new QPushButton(QStringLiteral("Scan"));
    m_go->setProperty("accent", true);
    m_go->setAutoDefault(false);
    hk->addWidget(m_go);
    hk->addStretch(1);
    hk->addWidget(Theme::dim(QStringLiteral("In the game itself:")));
    auto *key = new KeyField(c, true);
    key->setAccessibleName(QStringLiteral("Hotkey that scans the game in front"));
    key->setToolTip(QStringLiteral("Scans the game in front, the way it's set here"));
    key->setValue(c->lib->setting(QStringLiteral("hkScan"), QStringLiteral("Ctrl+Alt+F8")).toString());
    hk->addWidget(key);
    gl->addLayout(hk);
    l->addWidget(g);

    auto *b = new QHBoxLayout;
    b->addWidget(Theme::dim(QStringLiteral("Only use macros where a game allows them. Scan online games in a private match or a training area."), true), 1);
    auto *close = new QPushButton(QStringLiteral("Close"));
    close->setAutoDefault(false);
    b->addWidget(close);
    l->addLayout(b);

    const Library *lib = c->lib;
    const QString w = lib->setting(QStringLiteral("gameScanWay"), QStringLiteral("round")).toString();
    m_way->setCurrentIndex(qMax(0, m_way->findData(w)));
    m_key->setValue(lib->setting(QStringLiteral("gameScanKey")).toString());
    m_back->setValue(lib->setting(QStringLiteral("gameScanBack"), QStringLiteral("Backspace")).toString());
    fill();
    programs();
    way();

    connect(m_on, &QCheckBox::toggled, this, [this](bool on) { m_c->lib->setSetting(QStringLiteral("gameCaps"), on); });
    // later: a tick that was clicked is still being worked on, and filling the list takes it away
    connect(c->lib, &Library::changed, this, &GameSpeedDialog::fill, Qt::QueuedConnection);
    connect(m_list, &QTreeWidget::itemSelectionChanged, this, [this] {
        m_edit->setEnabled(m_list->currentItem() && m_list->currentItem()->isSelected());
        m_remove->setEnabled(m_edit->isEnabled());
    });
    m_edit->setEnabled(false);
    m_remove->setEnabled(false);
    connect(m_list, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *i, int col) {
        if (m_busy || col != 0) return;
        GameSpeed x = m_c->lib->gameSpeed(i->data(0, Qt::UserRole).toString());
        const bool on = i->checkState(0) == Qt::Checked;
        if (!x.valid() || x.on == on) return;
        x.on = on;
        m_c->lib->putGameSpeed(x);
    });
    auto edit = [this] {
        if (!m_list->currentItem()) return;
        GameSpeedEdit d(m_c, m_c->lib->gameSpeed(m_list->currentItem()->data(0, Qt::UserRole).toString()), this);
        if (d.exec() == QDialog::Accepted) m_c->lib->putGameSpeed(d.value());
    };
    connect(m_edit, &QPushButton::clicked, this, edit);
    connect(m_list, &QTreeWidget::itemDoubleClicked, this, edit);
    connect(add, &QPushButton::clicked, this, [this] {
        GameSpeedEdit d(m_c, {}, this);
        if (d.exec() == QDialog::Accepted) m_c->lib->putGameSpeed(d.value());
    });
    auto remove = [this] {
        if (!m_list->currentItem()) return;
        const QString exe = m_list->currentItem()->data(0, Qt::UserRole).toString();
        QVector<GameSpeed> v = m_c->lib->gameSpeeds();
        v.removeIf([&](const GameSpeed &x) { return x.exe.compare(exe, Qt::CaseInsensitive) == 0; });
        m_c->lib->setGameSpeeds(v);
    };
    connect(m_remove, &QPushButton::clicked, this, remove);
    connect(new QShortcut(QKeySequence::Delete, m_list, nullptr, nullptr, Qt::WidgetShortcut), &QShortcut::activated, this, remove);
    connect(again, &QToolButton::clicked, this, &GameSpeedDialog::programs);
    connect(m_way, &QComboBox::currentIndexChanged, this, [this] {
        m_c->lib->setSetting(QStringLiteral("gameScanWay"), m_way->currentData().toString());
        way();
    });
    connect(m_key, &KeyField::changed, this, [this](const QString &s) { m_c->lib->setSetting(QStringLiteral("gameScanKey"), s); });
    connect(m_back, &KeyField::changed, this, [this](const QString &s) { m_c->lib->setSetting(QStringLiteral("gameScanBack"), s); });
    connect(m_game, &QComboBox::activated, this, [this] {  // the way this game was scanned before
        const GameSpeed x = m_c->lib->gameSpeed(Win::exeOf(Win::Hwnd(m_game->currentData().toULongLong())));
        if (x.way.isEmpty()) return;
        m_way->setCurrentIndex(qMax(0, m_way->findData(x.way)));
        if (!x.key.isEmpty()) m_key->setValue(x.key);
        if (!x.back.isEmpty()) m_back->setValue(x.back);
    });
    connect(key, &KeyField::changed, this, [this](const QString &s) { m_c->lib->setSetting(QStringLiteral("hkScan"), s); });
    connect(m_go, &QPushButton::clicked, this, &GameSpeedDialog::go);
    connect(close, &QPushButton::clicked, this, &GameSpeedDialog::reject);
    connect(m_t, &GameTest::progress, this, [this](int p, const QString &what) {
        m_bar->show();
        m_bar->setValue(p);
        m_bar->setFormat(what.isEmpty() ? QStringLiteral("%p %") : what + QStringLiteral(" …  %p %"));
        m_bar->setTextVisible(true);
        m_go->setText(QStringLiteral("Cancel"));
    }, Qt::QueuedConnection);
    connect(m_t, &GameTest::finished, this, [this](const GameSpeed &x, const QString &err, const QString &note) {
        m_bar->hide();
        m_go->setText(QStringLiteral("Scan"));
        m_state->setStyleSheet(QStringLiteral("color: %1;").arg(err.isEmpty() ? Theme::GOOD.name() : Theme::ERROR_.name()));
        m_state->setText(err.isEmpty() ? QStringLiteral("%1: %2 (%3).").arg(x.name, gameFoundText(x), note) : err);
        m_state->show();
        fill();
        if (err.isEmpty())
            for (int i = 0; i < m_list->topLevelItemCount(); ++i)
                if (m_list->topLevelItem(i)->data(0, Qt::UserRole).toString().compare(x.exe, Qt::CaseInsensitive) == 0) m_list->setCurrentItem(m_list->topLevelItem(i));
    }, Qt::QueuedConnection);
}

void GameSpeedDialog::fill() {
    m_busy = true;
    const QString was = m_list->currentItem() ? m_list->currentItem()->data(0, Qt::UserRole).toString() : QString();
    m_list->clear();
    for (const GameSpeed &g : m_c->lib->gameSpeeds()) {
        const QString when = g.when ? QDateTime::fromSecsSinceEpoch(g.when).toString(QStringLiteral("d MMM yyyy")) : QString();
        QString how = g.how == QLatin1String("test") ? QStringLiteral("Tested with %1, %2").arg(g.back.isEmpty() ? g.key : g.key + QStringLiteral(" and ") + g.back, when)
                      : g.how == QLatin1String("look") ? QStringLiteral("Estimated by looking, %1").arg(when)
                      : g.how.isEmpty() ? QStringLiteral("Frame rate measured, %1").arg(QDateTime::fromSecsSinceEpoch(g.fpsWhen).toString(QStringLiteral("d MMM yyyy"))) : QStringLiteral("Set by hand");
        auto *i = new QTreeWidgetItem(m_list, {g.name, gameSpeedText(g), g.limits() ? ms(g.hold) : QStringLiteral("–"), g.limits() ? ms(g.gap) : QStringLiteral("–"), gameRateText(g), how});
        if (!g.isSteady() && g.rate() > 0) i->setForeground(4, Theme::ERROR_);
        i->setFlags(i->flags() | Qt::ItemIsUserCheckable);
        i->setCheckState(0, g.on ? Qt::Checked : Qt::Unchecked);
        i->setData(0, Qt::UserRole, g.exe);
        QString tip = g.exe;
        if (g.lag) tip += QStringLiteral("\nA press shows after %1 ms").arg(g.lag);
        if (g.frame) tip += QStringLiteral("\n%1 ms per picture, rarely more").arg(g.frame / 1000.0, 0, 'f', 1);
        if (g.fps > 0) tip += QLatin1Char('\n') + FrameRate{g.fps, g.fps, g.fpsLow, g.fpsHigh, g.steady, false, {}}.text() + (g.isSteady() ? QString() : QStringLiteral(". Cap the game there, so that frames in macros and in the game are the same"));
        for (int k = 0; k < 6; ++k) i->setToolTip(k, tip);
        if (g.exe.compare(was, Qt::CaseInsensitive) == 0) m_list->setCurrentItem(i);
    }
    if (!m_list->topLevelItemCount()) {
        auto *i = new QTreeWidgetItem(m_list, {QStringLiteral("No game has been scanned yet")});
        i->setFlags(Qt::NoItemFlags);
        i->setFirstColumnSpanned(true);
    }
    m_on->setChecked(m_c->lib->gameCaps());
    m_live->setChecked(m_c->lib->liveFrames());
    m_edit->setEnabled(m_list->currentItem() && m_list->currentItem()->isSelected() && !was.isEmpty());
    m_remove->setEnabled(m_edit->isEnabled());
    m_busy = false;
}

// What could be a game: full screen ones first.
void GameSpeedDialog::programs() {
    const QString was = m_last.isEmpty() ? Win::exeOf(Win::Hwnd(m_game->currentData().toULongLong())) : m_last;
    m_game->clear();
    QVector<QPair<qint64, Win::Info>> v;
    QStringList seen;
    for (const auto &w : Win::list()) {
        if (w.exe.isEmpty() || seen.contains(w.exe, Qt::CaseInsensitive) || w.pid == quint32(QCoreApplication::applicationPid())) continue;
        seen << w.exe;
        v.append({qint64(w.rect.width()) * w.rect.height(), w});
    }
    std::stable_sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    for (const auto &x : std::as_const(v)) m_game->addItem(x.second.title.left(48) + QStringLiteral("   ") + x.second.exe, qulonglong(x.second.hwnd));
    if (!m_game->count()) m_game->addItem(QStringLiteral("No programs with a window"), qulonglong(0));
    choose(was);
}

void GameSpeedDialog::choose(const QString &exe) {
    m_last = exe;
    for (int i = 0; i < m_game->count() && !exe.isEmpty(); ++i)
        if (m_game->itemText(i).endsWith(QStringLiteral("   ") + exe, Qt::CaseInsensitive)) m_game->setCurrentIndex(i);
}

void GameSpeedDialog::way() {
    const QString w = m_way->currentData().toString();
    m_keyRow->setVisible(w == QLatin1String("round") || w == QLatin1String("undo"));
    m_backRow->setVisible(w == QLatin1String("undo"));
    m_hint->setText(w == QLatin1String("rate") ? QStringLiteral("Watches for 8 seconds, for macros that are timed in frames. Finds the rate the game runs at; where it varies, one that it always reaches: cap the game there. Look while the game is playing. Its other numbers stay as they are. A cap you know can be entered with Change….")
                    : w == QLatin1String("look") ? QStringLiteral("Watches for 8 seconds how often the game draws and how often it asks for input. Most games notice a key once per picture, so that is a good estimate. Look while the game is playing, not in a menu that stands still.")
                    : w == QLatin1String("round") ? QStringLiteral("Takes 1 to 2 minutes. Choose a key whose effect shows on the screen and comes back by itself: one that opens and closes the inventory or the map, crouches, or goes through the weapons. Without a long animation the result is better. Go to a calm place, then hands off.")
                                                  : QStringLiteral("Takes 1 to 2 minutes. For example a letter and Backspace while the chat box is open, or Down and Up in a menu of at least four entries. Nothing is sent or confirmed. Then hands off."));
}

GameScan GameSpeedDialog::scan() const {
    GameScan s;
    s.window = Win::Hwnd(m_game->currentData().toULongLong());
    s.way = m_way->currentData().toString();
    s.key = Keys::fromName(m_key->value());
    s.back = Keys::fromName(m_back->value());
    return s;
}

void GameSpeedDialog::scanFrom(const Library *lib, const QString &exe, GameScan *s) {
    const GameSpeed g = lib->gameSpeed(exe);
    s->way = g.way.isEmpty() ? lib->setting(QStringLiteral("gameScanWay"), QStringLiteral("round")).toString() : g.way;
    s->key = Keys::fromName(g.key.isEmpty() ? lib->setting(QStringLiteral("gameScanKey")).toString() : g.key);
    s->back = Keys::fromName(g.back.isEmpty() ? lib->setting(QStringLiteral("gameScanBack"), QStringLiteral("Backspace")).toString() : g.back);
    if (s->way != QLatin1String("look") && s->way != QLatin1String("rate") && !s->key) s->way = QStringLiteral("look");  // no key was chosen: just look
}

void GameSpeedDialog::go() {
    if (m_t->running()) return m_t->cancel();
    m_state->hide();
    GameScan s = scan();
    s.seconds = 5;
    m_last = Win::exeOf(s.window);
    m_bar->setValue(0);
    m_t->start(s);
}

void GameSpeedDialog::reject() {
    if (m_t->running()) return m_t->cancel();
    QDialog::reject();
}
