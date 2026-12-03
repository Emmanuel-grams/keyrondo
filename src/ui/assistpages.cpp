#include "ui/assistpages.h"

#include <QApplication>
#include <QCursor>
#include <QDateTime>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>
#include <utility>

#include "assist/defs.h"
#include "engine/assistant.h"
#include "engine/compat.h"
#include "engine/engine.h"
#include "ui/padbind.h"
#include "ui/motion.h"
#include "ui/theme.h"

using namespace Assist;

// ------------------------------------------------------------------------------------------------ small parts, one look
namespace {
constexpr int Reading = 640;    // the widest a text or a form gets: lines stay readable
constexpr int Margin = 16, Gap = 12;

QLabel *heading(const QString &text) {  // a section's name: semibold, secondary, in sentence case, as elsewhere in Keyrondo
    auto *l = new QLabel(text);
    l->setProperty("panelTitle", true);
    l->setContentsMargins(0, 0, 0, 0);
    l->setStyleSheet(QStringLiteral("padding: 0 0 2px 0;"));
    return l;
}

QLabel *text(const QString &t, bool dim = true) {
    auto *l = dim ? Theme::dim(t, true) : new QLabel(t);
    l->setWordWrap(true);
    l->setMaximumWidth(Reading);
    return l;
}

QPushButton *button(const QString &t, bool accent = false) {  // as wide as its words
    auto *b = new QPushButton(t);
    b->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    if (accent) b->setProperty("accent", true);
    return b;
}

QPushButton *link(const QString &t) {
    auto *b = new QPushButton(t);
    b->setObjectName(QStringLiteral("linkButton"));
    b->setCursor(Qt::PointingHandCursor);
    b->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    return b;
}

QScrollArea *scroller(QWidget *w) {
    auto *s = new QScrollArea;
    s->setFrameShape(QFrame::NoFrame);
    s->setWidgetResizable(true);
    s->setWidget(w);
    return s;
}

// The groups of each page, in the order they're shown.
struct Group {
    const char *name;
    QStringList ids;
};
QVector<Group> groups(const QString &cat) {
    if (cat == QLatin1String("keys"))
        return {{"Opposite and grouped keys", {"socd", "group", "cut", "together"}},
                {"Timing", {"longer", "through", "bounce", "slow", "overlap", "repeat"}},
                {"Holding", {"toggle", "hold", "oneshot", "caps", "taphold"}},
                {"Layout", {"onehand", "place"}},
                {"Keys off and stuck keys", {"blocked", "stuck"}},
                {"For everything", {"letthrough", "strain"}}};
    if (cat == QLatin1String("mouse"))
        return {{"Movement", {"steady", "snap", "axis", "hand", "wobble", "precision", "landing", "paths", "bumps"}},
                {"Aiming", {"aim", "target", "rawfix"}},
                {"Buttons and wheel", {"clicks", "mbounce", "drag", "wheel"}},
                {"Screen", {"edges", "keepin", "speed"}},
                {"Old games", {"oneone"}},
                {"Desktop", {"dwell", "glide"}},
                {"Tools", {"*sensitivity"}}};
    return {{"Keyboard and mouse", {"padmap", "copilot", "padhand"}}, {"Sticks and triggers", {"stick", "trigger", "gyro"}},
            {"Buttons", {"padsocd", "padtoggle", "padbounce"}}};
}

QString disclaimerShort() {
    return QStringLiteral(
        "<p style='margin:0 0 8px 0'><b>Most features</b> work in every program and in most games.</p>"
        "<p style='margin:0 0 8px 0'><b>Games that read the mouse directly</b> (raw input), such as Valorant, Counter-Strike 2 and Apex Legends: the "
        "pointer's features only reach them as corrections, with <i>In games that read the mouse directly</i> on. Some games ignore those.</p>"
        "<p style='margin:0 0 8px 0'><b>Controllers</b> are never changed inside games; <i>Controller as keyboard and mouse</i> plays them as keys and "
        "pointer instead.</p>"
        "<p style='margin:0'><b>Online:</b> SOCD and aim help break the rules of many competitive games. Assistance is off while a blocked game "
        "runs.</p>");
}

QString disclaimerLong() {
    return QStringLiteral(
        "Games that only take raw input read the mouse directly, past every program. Valorant, Counter-Strike 2 and Apex Legends are some; most "
        "shooters are. There the pointer's features only work with “In games that read the mouse directly” on, as a correction from software, which "
        "some games ignore. Controllers are never changed inside games. In Minecraft (Java) raw input is an option.\n\n"
        "SOCD, aim help and the slowdown over targets go against the rules of many competitive games. Assistance stays off while a blocked game "
        "runs; don't turn it on for games you play against others.");
}
}  // namespace

// ================================================================================================ the shared state
AssistModel::AssistModel(FormContext *c, QObject *parent) : QObject(parent), m_c(c) {
    connect(a(), &Assistant::changed, this, &AssistModel::changed);
}

Assistant *AssistModel::a() const { return m_c->engine->assistant(); }
Settings AssistModel::s() const { return a()->settings(); }
int AssistModel::selected() const { return qBound(0, m_sel, int(s().profiles.size()) - 1); }

void AssistModel::select(int i) {
    if (i == m_sel) return;
    m_sel = i;
    emit changed();
}

void AssistModel::edit(const std::function<void(Settings &)> &f) {
    Settings s = a()->settings();
    f(s);
    a()->setSettings(s);
}

void AssistModel::setFeature(const QString &id, const QJsonObject &v) {
    const int i = selected();
    edit([&](Settings &s) {
        if (i < s.profiles.size()) s.profiles[i].f[id] = v;
    });
}

QJsonObject AssistModel::feature(const QString &id) const {
    const Settings x = s();
    const int i = selected();
    return i < x.profiles.size() ? Assist::feature(x.profiles[i].f, id.toLatin1().constData()).p : defaults(id);
}

// ================================================================================================ the chooser of profiles
ProfilePick::ProfilePick(AssistModel *m, QWidget *parent) : QWidget(parent), m_m(m) {
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(8);
    l->addWidget(new QLabel(QStringLiteral("Profile")));
    m_combo = new QComboBox;
    m_combo->setAccessibleName(QStringLiteral("Profile"));
    m_combo->setMinimumWidth(200);
    m_combo->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    l->addWidget(m_combo);
    m_for = Theme::dim({});
    l->addWidget(m_for);
    l->addStretch(1);
    auto *edit = link(QStringLiteral("Edit profiles"));
    l->addWidget(edit);
    connect(edit, &QPushButton::clicked, m_m, [this] { emit m_m->wantPage(QStringLiteral("aprof")); });
    connect(m_combo, &QComboBox::activated, this, [this](int i) { m_m->select(i); });
    connect(m_m, &AssistModel::changed, this, &ProfilePick::fill);
    fill();
}

void ProfilePick::fill() {
    const Settings s = m_m->s();
    const QSignalBlocker b(m_combo);
    m_combo->clear();
    for (const Assist::Profile &p : s.profiles) m_combo->addItem(p.name);
    m_combo->setCurrentIndex(m_m->selected());
    const Assist::Profile &p = s.profiles.value(m_m->selected());
    m_for->setText(p.apps.isEmpty() ? QStringLiteral("every program without a profile of its own") : p.apps.join(QStringLiteral(", ")));
}

// ================================================================================================ overview
int whyPage(Why w) {
    switch (w) {
    case Why::SecondButton: case Why::FastClick: case Why::Steady: case Why::Snap: case Why::Wobble: case Why::Precision: case Why::Landing:
    case Why::Jump: case Why::Doubled: case Why::Bump: case Why::Typing: case Why::Freeze: case Why::Wheel: case Why::Edge: case Why::Target:
    case Why::Dwell:
        return 1;
    case Why::Pad: return 2;
    default: return 0;
    }
}

bool readsRawOnly(const QString &exe) {
    static const QStringList games = {QStringLiteral("valorant-win64-shipping.exe"), QStringLiteral("valorant.exe"), QStringLiteral("cs2.exe"),
                                      QStringLiteral("r5apex.exe"), QStringLiteral("r5apex_dx12.exe")};
    return games.contains(exe.toLower());
}

AssistTile::AssistTile(const QString &title, QWidget *parent) : QFrame(parent), m_title(title) {
    setProperty("panel", true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    setMinimumWidth(170);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(14, 10, 14, 12);
    l->setSpacing(3);
    l->addWidget(heading(title));
    m_value = new QLabel;
    Theme::type(m_value, Theme::Type::Subtitle);
    m_line = Theme::dim({});
    m_last = Theme::dim({});
    m_last->setWordWrap(true);
    m_last->setMinimumHeight(m_last->fontMetrics().height() * 2);
    m_last->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    for (QLabel *x : {m_value, m_line, m_last}) l->addWidget(x);
    setAccessibleName(title);
}

void AssistTile::set(const QString &value, const QString &line, const QString &last) {
    m_value->setText(value);
    m_line->setText(line);
    m_last->setText(last);
    setAccessibleDescription(text());
    setToolTip(QStringLiteral("Opens %1").arg(m_title == QLatin1String("Profile") ? QStringLiteral("Profiles") : m_title));
}

QString AssistTile::text() const { return QStringList{m_title, m_value->text(), m_line->text(), m_last->text()}.join(QStringLiteral(". ")); }

void AssistTile::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Space) emit clicked();
    else QFrame::keyPressEvent(e);
}

ChangeBars::ChangeBars(QWidget *parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Changes by kind"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void ChangeBars::set(const QVector<QPair<QString, int>> &bars) {
    if (bars == m_bars) return;
    m_bars = bars;
    QStringList t;
    for (const auto &b : bars) t << QStringLiteral("%1 %2").arg(b.first).arg(b.second);
    setAccessibleDescription(t.join(QStringLiteral(", ")));
    setFixedHeight(sizeHint().height());
    update();
}

void ChangeBars::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (m_bars.isEmpty()) {
        p.setPen(Theme::TEXT_DIM);
        p.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("Nothing changed yet in this session."));
        return;
    }
    int most = 1, nameW = 0;
    const QFontMetrics fm = fontMetrics();
    for (const auto &b : m_bars) {
        most = qMax(most, b.second);
        nameW = qMax(nameW, fm.horizontalAdvance(b.first));
    }
    nameW = qMin(nameW + 10, width() / 2);
    const int numW = fm.horizontalAdvance(QStringLiteral("00000")) + 6;
    for (int i = 0; i < m_bars.size(); ++i) {
        const QRect row(0, 2 + i * 20, width(), 18);
        p.setPen(Theme::TEXT_DIM);
        p.drawText(QRect(row.left(), row.top(), nameW - 8, row.height()), Qt::AlignRight | Qt::AlignVCenter, fm.elidedText(m_bars[i].first, Qt::ElideRight, nameW - 8));
        const double full = qMax(1, row.width() - nameW - numW);
        const double w = qMax(2.0, full * m_bars[i].second / most);
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::ACCENT);
        p.drawRoundedRect(QRectF(nameW, row.top() + 4, w, row.height() - 8), 2, 2);
        p.setPen(Theme::TEXT);
        p.drawText(QRect(int(nameW + w + 6), row.top(), numW, row.height()), Qt::AlignLeft | Qt::AlignVCenter, QString::number(m_bars[i].second));
    }
}

AssistOverview::AssistOverview(AssistModel *m, QWidget *parent) : QWidget(parent), m_m(m) {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto *page = new QWidget;
    outer->addWidget(scroller(page));
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(Margin, Margin, Margin, Margin);
    l->setSpacing(Gap);

    // ---- the state, the switch, a pause
    auto *head = new QHBoxLayout;
    head->setSpacing(Gap);
    auto *titles = new QVBoxLayout;
    titles->setSpacing(2);
    auto *title = new QLabel(QStringLiteral("Assistance"));
    Theme::type(title, Theme::Type::Title);
    titles->addWidget(title);
    auto *stateRow = new QHBoxLayout;
    stateRow->setSpacing(6);
    m_dot = new QLabel;
    m_dot->setFixedSize(10, 10);
    stateRow->addWidget(m_dot, 0, Qt::AlignVCenter);
    m_state = new QLabel;
    m_state->setWordWrap(true);
    stateRow->addWidget(m_state, 1);
    titles->addLayout(stateRow);
    head->addLayout(titles, 1);
    m_pause = button(QStringLiteral("Pause for 5 minutes"));
    m_pause->setToolTip(QStringLiteral("Assistance rests for five minutes and comes back by itself"));
    head->addWidget(m_pause, 0, Qt::AlignVCenter);
    m_onBtn = button({});
    m_onBtn->setCheckable(true);
    m_onBtn->setMinimumWidth(110);
    m_onBtn->setAccessibleName(QStringLiteral("Assistance on or off"));
    head->addWidget(m_onBtn, 0, Qt::AlignVCenter);
    l->addLayout(head);
    m_key = text({});
    m_key->setMaximumWidth(QWIDGETSIZE_MAX);
    l->addWidget(m_key);

    // ---- four tiles
    auto *tiles = new QHBoxLayout;
    tiles->setSpacing(Gap);
    const char *names[] = {"Keyboard", "Mouse", "Controller", "Profile"};
    const char *pages[] = {"akeys", "amouse", "apad", "aprof"};
    for (int i = 0; i < 4; ++i) {
        m_tiles[i] = new AssistTile(QString::fromLatin1(names[i]));
        tiles->addWidget(m_tiles[i]);
        connect(m_tiles[i], &AssistTile::clicked, this, [this, k = QString::fromLatin1(pages[i])] { emit m_m->wantPage(k); });
    }
    l->addLayout(tiles);

    auto *cols = new QHBoxLayout;
    cols->setSpacing(Gap * 2);
    // ---- left: on now, live, changes
    auto *left = new QVBoxLayout;
    left->setSpacing(8);
    left->addWidget(heading(QStringLiteral("On now")));
    m_onNow = new QLabel;
    m_onNow->setWordWrap(true);
    m_onNow->setTextFormat(Qt::RichText);
    m_onNow->setMaximumWidth(Reading + 120);
    m_onNow->setAccessibleName(QStringLiteral("Features on now"));
    connect(m_onNow, &QLabel::linkActivated, this, [this](const QString &link) {
        const QString page = link.section(QLatin1Char(':'), 0, 0), id = link.section(QLatin1Char(':'), 1);
        emit m_m->wantFeature(page, id);
    });
    left->addWidget(m_onNow);
    left->addSpacing(6);
    left->addWidget(heading(QStringLiteral("Live")));
    auto *lf = new QFormLayout;
    lf->setHorizontalSpacing(16);
    lf->setVerticalSpacing(5);
    lf->setLabelAlignment(Qt::AlignLeft);
    m_hand = new QLabel;
    m_sent = new QLabel;
    m_pointer = new QLabel;
    m_rates = new QLabel;
    m_delay = new QLabel;
    for (QLabel *x : {m_hand, m_sent}) {
        QFont mono(QStringLiteral("Consolas"));
        mono.setPointSizeF(10);
        x->setFont(mono);
    }
    lf->addRow(Theme::dim(QStringLiteral("Your hand holds")), m_hand);
    lf->addRow(Theme::dim(QStringLiteral("Programs see")), m_sent);
    lf->addRow(Theme::dim(QStringLiteral("Pointer")), m_pointer);
    lf->addRow(Theme::dim(QStringLiteral("Pressed")), m_rates);
    lf->addRow(Theme::dim(QStringLiteral("Delay it added")), m_delay);
    left->addLayout(lf);
    left->addSpacing(6);
    auto *changes = new QHBoxLayout;
    changes->addWidget(heading(QStringLiteral("Changes in this session")));
    changes->addStretch(1);
    m_filter = new QComboBox;
    m_filter->setAccessibleName(QStringLiteral("Show changes of"));
    m_filter->addItem(QStringLiteral("All kinds"), -1);
    for (int i = 0; i < int(Why::Count); ++i) m_filter->addItem(whyName(Why(i)), i);
    m_filter->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    changes->addWidget(m_filter);
    m_logPause = link(QStringLiteral("Pause"));
    m_logPause->setCheckable(true);
    auto *clear = link(QStringLiteral("Clear"));
    changes->addWidget(m_logPause);
    changes->addWidget(clear);
    left->addLayout(changes);
    m_bars = new ChangeBars;
    left->addWidget(m_bars);
    m_log = new QListWidget;
    m_log->setProperty("well", true);
    m_log->setAccessibleName(QStringLiteral("What Assistance changed"));
    m_log->setUniformItemSizes(true);
    m_log->setMinimumHeight(160);
    left->addWidget(m_log, 1);
    cols->addLayout(left, 1);
    connect(clear, &QPushButton::clicked, this, [this] {
        m_m->a()->notes()->clear();
        m_history.clear();
        m_log->clear();
        pull();
    });
    connect(m_filter, &QComboBox::currentIndexChanged, this, &AssistOverview::fillLog);
    connect(m_logPause, &QPushButton::toggled, this, [this](bool on) {
        m_logPause->setText(on ? QStringLiteral("Go on") : QStringLiteral("Pause"));
        if (!on) fillLog();
    });

    // ---- right: to look at, profiles, quick, where it works
    auto *rightW = new QFrame;  // a panel beside the live part: what to look at, profiles, quick, where it works
    rightW->setProperty("panel", true);
    rightW->setFixedWidth(360);
    auto *right = new QVBoxLayout(rightW);
    right->setContentsMargins(16, 12, 16, 14);
    right->setSpacing(8);
    right->addWidget(heading(QStringLiteral("To look at")));
    m_lookText = new QLabel;
    m_lookText->setWordWrap(true);
    m_lookText->setTextFormat(Qt::RichText);
    right->addWidget(m_lookText);
    right->addSpacing(6);
    auto *ph = new QHBoxLayout;
    ph->addWidget(heading(QStringLiteral("Profiles")));
    ph->addStretch(1);
    auto *editP = link(QStringLiteral("Edit"));
    ph->addWidget(editP);
    right->addLayout(ph);
    m_profiles = new QTreeWidget;
    m_profiles->setRootIsDecorated(false);
    m_profiles->setHeaderLabels({QStringLiteral("Profile"), QStringLiteral("Programs"), QStringLiteral("On")});
    m_profiles->setAccessibleName(QStringLiteral("Profiles"));
    m_profiles->setSelectionMode(QAbstractItemView::NoSelection);
    m_profiles->header()->setStretchLastSection(false);
    m_profiles->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_profiles->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_profiles->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_profiles->setMaximumHeight(150);
    right->addWidget(m_profiles);
    connect(editP, &QPushButton::clicked, m_m, [this] { emit m_m->wantPage(QStringLiteral("aprof")); });
    connect(m_profiles, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *it) {
        m_m->select(m_profiles->indexOfTopLevelItem(it));
        emit m_m->wantPage(QStringLiteral("aprof"));
    });
    right->addSpacing(6);
    right->addWidget(heading(QStringLiteral("Quick")));
    auto *q1 = new QHBoxLayout;
    q1->setSpacing(8);
    auto *tryIt = button(QStringLiteral("Try it"));
    auto *measure = button(QStringLiteral("Measure me"));
    q1->addWidget(tryIt);
    q1->addWidget(measure);
    q1->addStretch(1);
    right->addLayout(q1);
    auto *lock = link(QStringLiteral("Lock keyboard and mouse for a minute, for cleaning"));
    lock->setToolTip(QStringLiteral("Ctrl, Alt and Shift held together end it sooner."));
    right->addWidget(lock);
    m_noAssist = link({});
    m_noAssist->setToolTip(QStringLiteral("A profile with nothing on, for the program in front"));
    right->addWidget(m_noAssist);
    connect(tryIt, &QPushButton::clicked, m_m, [this] { emit m_m->wantPage(QStringLiteral("atry")); });
    connect(measure, &QPushButton::clicked, m_m, [this] { emit m_m->wantMeasure(); });
    connect(lock, &QPushButton::clicked, this, [this] { m_m->a()->lockFor(60); });
    connect(m_noAssist, &QPushButton::clicked, this, [this] {
        const QString exe = m_m->a()->frontExe();
        if (exe.isEmpty()) return;
        m_m->edit([&](Settings &s) {
            Assist::Profile p;
            p.id = newId();
            p.name = QStringLiteral("No Assistance: %1").arg(exe);
            p.apps = {exe};
            s.profiles.insert(qMin(1, int(s.profiles.size())), p);   // before the others, so that it's the one that counts
        });
    });
    right->addSpacing(6);
    right->addWidget(heading(QStringLiteral("Where it works")));
    auto *where = new QLabel(Theme::rich(disclaimerShort()));
    where->setWordWrap(true);
    where->setTextFormat(Qt::RichText);
    right->addWidget(where);
    right->addStretch(1);
    cols->addWidget(rightW, 0, Qt::AlignTop);
    l->addLayout(cols, 1);

    connect(m_onBtn, &QPushButton::clicked, this, [this](bool on) {
        if (on && !firstTime()) {
            m_onBtn->setChecked(false);
            return;
        }
        m_m->a()->setOn(on);
    });
    connect(m_pause, &QPushButton::clicked, this, [this] { m_m->a()->pauseFor(m_m->a()->pausedFor() ? 0 : 300); });
    connect(m_m, &AssistModel::changed, this, &AssistOverview::refresh);
    m_timer.setInterval(400);
    connect(&m_timer, &QTimer::timeout, this, &AssistOverview::pull);
    m_liveTimer.setInterval(250);
    connect(&m_liveTimer, &QTimer::timeout, this, &AssistOverview::live);
    refresh();
}

// The first time it's turned on: what it is and isn't, once.
bool AssistOverview::firstTime() {
    if (m_m->s().told) return true;
    QMessageBox box(QMessageBox::Information, QStringLiteral("Assistance"),
                    QStringLiteral("Assistance changes what your keyboard, mouse and controllers send, in every program, as the profile for the program in front says."),
                    QMessageBox::Ok | QMessageBox::Cancel, this);
    box.setInformativeText(disclaimerLong() + QStringLiteral("\n\n%1 turns it on and off from anywhere, and the emergency stop turns it off.").arg(m_m->s().key));
    box.button(QMessageBox::Ok)->setText(QStringLiteral("Turn it on"));
    if (box.exec() != QMessageBox::Ok) return false;
    m_m->edit([](Settings &s) { s.told = true; });
    return true;
}

void AssistOverview::refresh() {
    Assistant *a = m_m->a();
    const Settings s = a->settings();
    {
        const QSignalBlocker sb(m_onBtn);
        m_onBtn->setChecked(a->on());
    }
    m_onBtn->setText(a->on() ? QStringLiteral("On") : QStringLiteral("Off"));
    m_onBtn->setToolTip(a->on() ? QStringLiteral("Turn Assistance off") : QStringLiteral("Turn Assistance on"));
    m_onBtn->setProperty("accent", a->on());
    m_onBtn->style()->unpolish(m_onBtn);
    m_onBtn->style()->polish(m_onBtn);
    const bool paused = a->pausedFor() > 0;
    m_pause->setText(paused ? QStringLiteral("Go on now") : QStringLiteral("Pause for 5 minutes"));
    m_pause->setEnabled(a->on());
    const bool working = a->active() || a->padRunning();
    const QColor dot = !a->on() ? Theme::TEXT_DIM : working ? Theme::GOOD : Theme::ACCENT;
    m_dot->setStyleSheet(QStringLiteral("background: %1; border-radius: 5px;").arg(dot.name()));
    m_state->setText(a->state());
    m_key->setText(QStringLiteral("%1 turns it on and off from anywhere; the emergency stop turns it off as well.").arg(s.key));

    // ---- on now, by page
    const Assist::Profile &p = s.profiles.value(a->profileIndex());
    const char *cats[] = {"keys", "mouse", "pad"};
    const char *catNames[] = {"Keyboard", "Mouse", "Controller"};
    const char *catPages[] = {"akeys", "amouse", "apad"};
    QStringList rows;
    int counts[3] = {};
    for (int i = 0; i < 3; ++i) {
        QStringList chips;
        for (const Def &d : defs()) {
            const bool here = d.cat == QLatin1String(cats[i]) || (i == 0 && d.cat == QLatin1String("all"));
            if (!here || !p.f.value(d.id).toObject().value("on").toBool()) continue;
            chips << QStringLiteral("<a href='%1:%2' style='text-decoration:none; color:ACCENT'>%3</a>").arg(QLatin1String(catPages[i]), d.id, d.name.toHtmlEscaped());
            ++counts[i];
        }
        if (!chips.isEmpty()) rows << QStringLiteral("<span style='color:DIM'>%1</span>&nbsp;&nbsp; %2").arg(QLatin1String(catNames[i]), chips.join(QStringLiteral(" &nbsp;·&nbsp; ")));
    }
    for (QString &r : rows) r.replace(QLatin1String("color:ACCENT"), QStringLiteral("color:") + Theme::ACCENT.name());
    m_onNow->setText(Theme::rich(rows.isEmpty() ? QStringLiteral("<span style='color:DIM'>Nothing is on in “%1”, the profile for the program in front.</span>").arg(p.name.toHtmlEscaped())
                                                : rows.join(QStringLiteral("<br>"))));

    // ---- profiles
    m_profiles->clear();
    for (int i = 0; i < s.profiles.size(); ++i) {
        const Assist::Profile &x = s.profiles[i];
        int n = 0;
        for (auto it = x.f.begin(); it != x.f.end(); ++it) n += it.value().toObject().value("on").toBool() && def(it.key());
        auto *it = new QTreeWidgetItem(m_profiles, {x.name + (i == a->profileIndex() ? QStringLiteral("  ← now") : QString()),
                                                    i == 0 ? QStringLiteral("every other program") : x.apps.join(QStringLiteral(", ")),
                                                    !x.on ? QStringLiteral("off") : n ? QString::number(n) : QStringLiteral("none")});
        it->setToolTip(0, onText(x.f, 12));
        if (i == a->profileIndex()) {
            QFont f = it->font(0);
            f.setBold(true);
            it->setFont(0, f);
        }
    }
    const QString exe = a->frontExe();
    m_noAssist->setText(exe.isEmpty() ? QStringLiteral("No Assistance in the program in front") : QStringLiteral("No Assistance in %1").arg(exe));
    m_noAssist->setEnabled(!exe.isEmpty() && a->profileIndex() == 0);
    pull();
    live();
}

void AssistOverview::pull() {
    Assistant *a = m_m->a();
    const QVector<Note> n = a->notes()->take();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (const Note &x : n) m_history.append({now, x});
    if (m_history.size() > 500) m_history.remove(0, m_history.size() - 500);
    if (!n.isEmpty() && !m_logPause->isChecked()) {
        const int want = m_filter->currentData().toInt();
        for (const Note &x : n) {
            if (want >= 0 && int(x.why) != want) continue;
            m_log->insertItem(0, QStringLiteral("%1   %2").arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")), noteText(x)));
            if (m_log->count() > 300) delete m_log->takeItem(m_log->count() - 1);
        }
    }
    // the bars: every kind in this session
    const QVector<int> c = a->notes()->counts();
    QVector<QPair<QString, int>> bars;
    for (int i = 0; i < c.size(); ++i)
        if (c[i]) bars.append({whyName(Why(i)), c[i]});
    std::sort(bars.begin(), bars.end(), [](const auto &x, const auto &y) { return x.second > y.second; });
    if (bars.size() > 8) bars.resize(8);
    m_bars->set(bars);

    // ---- the tiles
    const Settings s = a->settings();
    const Assist::Profile &p = s.profiles.value(a->profileIndex());
    int on[3] = {}, minute[3] = {};
    QString last[3];
    for (const Def &d : defs())
        if (p.f.value(d.id).toObject().value("on").toBool()) ++on[d.cat == QLatin1String("mouse") ? 1 : d.cat == QLatin1String("pad") ? 2 : 0];
    for (const Seen &x : std::as_const(m_history)) {
        const int k = whyPage(x.n.why);
        if (now - x.ms <= 60000) ++minute[k];
        last[k] = noteText(x.n);
    }
    const bool working = a->active();
    const auto first = [](const QString &t) { return t.isEmpty() ? QStringLiteral("Nothing changed yet") : QStringLiteral("Last: ") + t; };
    m_tiles[0]->set(QStringLiteral("%1 on").arg(on[0]), QStringLiteral("%1 changes in the last minute").arg(minute[0]), first(last[0]));
    const std::shared_ptr<AssistLive> al = a->live();
    const QString how = !on[1] ? QStringLiteral("nothing on") : al && al->raw ? QStringLiteral("as corrections, for raw input") : QStringLiteral("on the pointer");
    m_tiles[1]->set(QStringLiteral("%1 on").arg(on[1]), QStringLiteral("%1 · %2 changes in the last minute").arg(how).arg(minute[1]), first(last[1]));
    int pads = 0;
    for (const Device &d : m_m->ctx()->engine->devices().list()) pads += d.kind == Device::Pad;
    const bool mapping = feature(p.f, "padmap").on();
    m_tiles[2]->set(pads == 1 ? QStringLiteral("1 connected") : QStringLiteral("%1 connected").arg(pads),
                    QStringLiteral("%1 on · %2").arg(on[2]).arg(mapping ? (a->padRunning() ? QStringLiteral("played as keyboard and mouse") : QStringLiteral("as keyboard and mouse, waiting")) : QStringLiteral("not played as keys")),
                    first(last[2]));
    const QString exe = a->frontExe();
    m_tiles[3]->set(p.name, exe.isEmpty() ? QStringLiteral("no program in front yet") : QStringLiteral("for %1").arg(exe),
                    !a->on() ? QStringLiteral("Assistance is off") : working || a->padRunning() ? QStringLiteral("Working") : QStringLiteral("Nothing on for it"));
    lookAt();
}

void AssistOverview::fillLog() {
    m_log->clear();
    const int want = m_filter->currentData().toInt();
    for (const Seen &x : std::as_const(m_history)) {
        if (want >= 0 && int(x.n.why) != want) continue;
        m_log->insertItem(0, QStringLiteral("%1   %2").arg(QDateTime::fromMSecsSinceEpoch(x.ms).toString(QStringLiteral("HH:mm:ss")), noteText(x.n)));
    }
}

// What's worth a look, and only that.
void AssistOverview::lookAt() {
    Assistant *a = m_m->a();
    Engine *e = m_m->ctx()->engine;
    const Settings s = a->settings();
    const Assist::Profile &p = s.profiles.value(a->profileIndex());
    const auto on = [&](const char *id) { return feature(p.f, id).on(); };
    QStringList l;
    if (a->on()) {
        if (m_m->ctx()->engine->hook().working() == false && e->hook().light() == false)
            l << QStringLiteral("Keyrondo's keyboard hook isn't working, so Assistance can't act. Restarting Keyrondo usually brings it back.");
        if (qApp->activeWindow() && e->hook().rawKeysOn())
            l << QStringLiteral("Keyrondo's own window is in front and reads the keyboard directly (Devices, or macros limited to devices): Windows leaves "
                                "Keyrondo's hook out then, so Assistance can't change keys here.");
        bool mouseOn = false;
        for (const Def &d : defs()) mouseOn |= d.cat == QLatin1String("mouse") && d.group == QLatin1String("pointer") && on(d.id.toLatin1().constData());
        if (readsRawOnly(a->frontExe()) && mouseOn && !on("rawfix"))
            l << QStringLiteral("%1 reads the mouse directly: the pointer's features only reach it with “In games that read the mouse directly” on.").arg(a->frontExe());
        if (on("padmap")) {
            int pads = 0;
            for (const Device &d : e->devices().list()) pads += d.kind == Device::Pad;
            if (!pads) l << QStringLiteral("“Controller as keyboard and mouse” is on, but no controller is connected.");
        }
        if (on("target")) {
            bool single = false;
            for (const QString &x : s.single) single |= x.compare(a->frontExe(), Qt::CaseInsensitive) == 0;
            if (!single || !feature(p.f, "target").check("single", false))
                l << QStringLiteral("The slowdown over targets waits for this game to be confirmed as played alone or with friends (Profiles).");
        }
        if (a->speedSet()) l << QStringLiteral("Windows' pointer speed is this profile's for now; it's put back when another program comes to the front.");
        if (a->reads() == Assistant::Reads::Pointer && !on("oneone") && Assistant::precisionOn())
            l << QStringLiteral("%1 reads the pointer while Enhance pointer precision is on: “Raw input for old games” would give it the mouse's own numbers.").arg(a->frontExe());
        if (on("strain") && a->strainMinutes() >= int(feature(p.f, "strain").num("minutes", 50)) - 5)
            l << QStringLiteral("You've been at it for %1 minutes: a break is due soon.").arg(a->strainMinutes());
        for (const QString &x : a->problems()) l << QStringLiteral("In the profile's settings: ") + x + QLatin1Char('.');
    } else
        l << QStringLiteral("Assistance is off. Profiles can be made ready while it is; nothing changes until it's turned on.");
    if (l == m_look && !m_lookText->text().isEmpty()) return;
    m_look = l;
    QStringList html;
    for (const QString &x : l) html << QStringLiteral("<p style='margin:0 0 6px 0'>• %1</p>").arg(x.toHtmlEscaped());
    m_lookText->setText(Theme::rich(l.isEmpty() ? QStringLiteral("<span style='color:DIM'>Nothing to look at.</span>") : html.join(QString())));
}

void AssistOverview::live() {
    Hook &h = m_m->ctx()->engine->hook();
    const qint64 now = Clock::us();
    // held keys: by the hand, and as programs get them after Assistance
    QStringList hand, sent;
    for (const Keys::Code c : Keys::all()) {
        if (Keys::kind(c) == Keys::Pad || Keys::isWheel(c)) continue;
        if (h.handHeld(c)) hand << Keys::label(c);
        if (h.sentHeld(c)) sent << Keys::label(c);
    }
    const bool assisted = m_m->a()->active();
    m_hand->setText(hand.isEmpty() ? QStringLiteral("–") : hand.join(QLatin1Char(' ')));
    m_sent->setText(!assisted ? QStringLiteral("the same: Assistance isn't changing keys now") : sent.isEmpty() ? QStringLiteral("–") : sent.join(QLatin1Char(' ')));
    // speeds, over the last moments
    const QPoint pos = QCursor::pos();
    if (m_liveAt) {
        const double dt = qMax(0.05, (now - m_liveAt) / 1e6);
        const auto ease = [](double &v, double x) { v += (x - v) * 0.35; };
        ease(m_speed, std::hypot(pos.x() - m_posWas.x(), pos.y() - m_posWas.y()) / dt);
        ease(m_keyRate, (h.counts.keys - m_keysWas) / dt);
        ease(m_clickRate, (h.counts.clicks - m_clicksWas) / dt);
    }
    m_liveAt = now;
    m_posWas = pos;
    m_keysWas = h.counts.keys;
    m_clicksWas = h.counts.clicks;
    const quint32 moves = h.counts.moves, moved = h.counts.moved;
    m_pointer->setText(QStringLiteral("%1 px a second%2").arg(qRound(m_speed)).arg(moves ? QStringLiteral("  ·  %1 of %2 movements changed").arg(moved).arg(moves) : QString()));
    m_rates->setText(QStringLiteral("%1 keys and %2 clicks a second  ·  %3 of %4 changed").arg(m_keyRate, 0, 'f', 1).arg(m_clickRate, 0, 'f', 1).arg(h.counts.changed.load()).arg(h.counts.in.load()));
    // the delay of what was held back: measured, not promised
    const quint32 n = qMin<quint32>(h.counts.delays, Hook::Counts::Kept);
    if (!n) m_delay->setText(QStringLiteral("none so far: nothing was held back"));
    else {
        QVector<int> d;
        for (quint32 i = 0; i < n; ++i) d << h.counts.delay[i];
        const int lastI = int((h.counts.delays - 1) % Hook::Counts::Kept);
        const int lastUs = h.counts.delay[lastI];
        std::sort(d.begin(), d.end());
        const auto ms = [](int us) { return QString::number(us / 1000.0, 'f', us < 10000 ? 1 : 0); };
        m_delay->setText(QStringLiteral("last %1 ms  ·  middle %2  ·  most %3, of the last %4 held back  ·  work %5 µs a key")
                             .arg(ms(lastUs), ms(d[d.size() / 2]), ms(d.last()))
                             .arg(n)
                             .arg(h.counts.costNs / 1000.0, 0, 'f', 2));
    }
}

QString AssistOverview::liveText() const {
    return QStringList{m_hand->text(), m_sent->text(), m_pointer->text(), m_rates->text(), m_delay->text()}.join(QStringLiteral(" | "));
}

void AssistOverview::showEvent(QShowEvent *) {
    refresh();
    m_timer.start();
    m_liveTimer.start();
}

void AssistOverview::hideEvent(QHideEvent *) {
    m_timer.stop();
    m_liveTimer.stop();
}

// ================================================================================================ the features of a page
AssistFeatures::AssistFeatures(AssistModel *m, const QString &cat, QWidget *parent) : QWidget(parent), m_m(m), m_cat(cat) {
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(Margin, Margin, Margin, Margin);
    l->setSpacing(Gap);
    l->addWidget(new ProfilePick(m));
    // the page's own note, once, under the profile
    QString note;
    if (cat == QLatin1String("mouse"))
        note = QStringLiteral("In games that read the mouse directly, the pointer's features only work with “In games that read the mouse directly” on. To find out: "
                              "angle snapping at full strength, look around in the game, see whether it's different.");
    else if (cat == QLatin1String("pad"))
        note = QStringLiteral("Games read controllers themselves. With “Controller as keyboard and mouse” on, the controller plays keys and pointer, and the rest works on "
                              "that; the game still sees the controller too. Drift and noise are measured on Devices.");
    else note = QStringLiteral("Works before hotkeys, bindings and text snippets. Keys held back or sent again count as sent by a program; a few games ignore those.");
    QLabel *noteLabel = Theme::dim(note, true);
    noteLabel->setMaximumWidth(300 + Gap * 2 + Reading);   // as wide as the list and the settings beside it
    l->addWidget(noteLabel);

    auto *body = new QHBoxLayout;
    body->setSpacing(Gap * 2);
    // the list, in groups
    m_tree = new QTreeWidget;
    m_tree->setObjectName(QStringLiteral("browserTree"));
    m_tree->setHeaderHidden(true);
    m_tree->setRootIsDecorated(false);
    m_tree->setIndentation(0);
    m_tree->setFixedWidth(300);
    m_tree->setAccessibleName(cat == QLatin1String("keys") ? QStringLiteral("Keyboard features") : cat == QLatin1String("mouse") ? QStringLiteral("Mouse features") : QStringLiteral("Controller features"));
    m_tree->setStyleSheet(QStringLiteral("QTreeWidget::item { padding: 3px 4px; }"));  // the ticks come from the theme, as every other one
    m_tree->setFixedWidth(300 - 12);
    bool firstGroup = true;
    for (const Group &g : groups(cat)) {
        auto *head = new QTreeWidgetItem(m_tree, {QString::fromLatin1(g.name)});
        head->setFlags(Qt::ItemIsEnabled);
        head->setTextAlignment(0, Qt::AlignLeft | Qt::AlignBottom);
        head->setSizeHint(0, QSize(0, firstGroup ? 24 : 36));   // room above each group but the first
        firstGroup = false;
        head->setFont(0, Theme::font(Theme::Type::Strong));
        head->setForeground(0, Theme::TEXT_DIM);
        for (const QString &id : g.ids) {
            if (id.startsWith(QLatin1Char('*'))) {
                auto *it = new QTreeWidgetItem(m_tree, {QStringLiteral("Sensitivity help")});
                it->setData(0, Qt::UserRole, id);
                it->setToolTip(0, QStringLiteral("Centimetres per turn, and the same feel in another game"));
                m_items.insert(id, it);
                continue;
            }
            const Def *d = def(id);
            if (!d) continue;
            auto *it = new QTreeWidgetItem(m_tree, {d->name});
            it->setData(0, Qt::UserRole, id);
            it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            it->setCheckState(0, Qt::Unchecked);
            it->setToolTip(0, d->tip);
            m_items.insert(id, it);
        }
    }
    auto *listCard = new QFrame;  // the list on its own surface, beside what it chooses
    listCard->setProperty("panel", true);
    listCard->setFixedWidth(300);
    auto *lc = new QVBoxLayout(listCard);
    lc->setContentsMargins(6, 4, 6, 6);
    lc->addWidget(m_tree);
    body->addWidget(listCard);

    // the one chosen
    m_right = new QStackedWidget;
    auto *detail = new QWidget;
    auto *dl = new QVBoxLayout(detail);
    dl->setContentsMargins(0, 0, 0, 0);
    dl->setSpacing(8);
    auto *top = new QHBoxLayout;
    m_title = new QLabel;
    Theme::type(m_title, Theme::Type::Subtitle);
    top->addWidget(m_title);
    top->addSpacing(12);
    m_on = new QCheckBox(QStringLiteral("On in this profile"));
    top->addWidget(m_on);
    top->addStretch(1);
    dl->addLayout(top);
    m_tip = text({}, false);
    dl->addWidget(m_tip);
    m_reach = text({});
    dl->addWidget(m_reach);
    dl->addSpacing(4);
    if (cat == QLatin1String("pad")) {   // the controller's buttons, bound on its picture
        m_bind = new PadBind(m);
        m_bind->hide();
        dl->addWidget(m_bind);
    }
    m_form = new Form(m->ctx());
    m_form->setMaximumWidth(Reading);
    dl->addWidget(m_form);
    if (m_bind) {
        m_form->hideParam(QStringLiteral("buttons"), true);
        connect(m_bind, &PadBind::typeIt, this, [this](bool on) { m_form->hideParam(QStringLiteral("buttons"), !on); });
    }
    if (cat == QLatin1String("mouse")) {
        m_old = oldGames();
        m_old->hide();
        dl->addWidget(m_old);
    }
    dl->addStretch(1);
    m_right->addWidget(scroller(detail));
    if (cat == QLatin1String("mouse")) {
        m_tool = sensitivity();
        m_right->addWidget(scroller(m_tool));
    }
    body->addWidget(m_right, 1);
    l->addLayout(body, 1);

    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *it) {
        if (it && !it->data(0, Qt::UserRole).toString().isEmpty()) show_(it->data(0, Qt::UserRole).toString());
    });
    connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *it) {
        if (m_filling) return;
        const QString id = it->data(0, Qt::UserRole).toString();
        if (!def(id)) return;
        setOn(id, it->checkState(0) == Qt::Checked);
    });
    connect(m_on, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_filling && def(m_cur)) setOn(m_cur, on);
    });
    connect(m_form, &Form::changed, this, [this](const QJsonObject &v) {
        if (m_filling || !def(m_cur)) return;
        QJsonObject o = v;
        o["on"] = m_on->isChecked();
        m_m->setFeature(m_cur, o);
    });
    connect(m_m, &AssistModel::changed, this, &AssistFeatures::refresh);
    refresh();
    select(groups(cat).value(0).ids.value(0));
}

bool AssistFeatures::isOn(const QString &id) const { return m_m->feature(id).value("on").toBool(); }

void AssistFeatures::setOn(const QString &id, bool on) {
    if (on && id == QLatin1String("target") && !m_m->feature(id).value("single").toBool())
        QMessageBox::information(this, QStringLiteral("Slowdown over targets"),
                                 QStringLiteral("Tick “I play this game alone or with friends” as well, and add the game on Profiles under games played alone "
                                                "or with friends. It never works in a blocked game."));
    QJsonObject o = m_m->feature(id);
    if (id == m_cur) {
        const QJsonObject v = m_form->values();
        for (auto it = v.begin(); it != v.end(); ++it) o[it.key()] = it.value();
    }
    o["on"] = on;
    m_m->setFeature(id, o);
}

void AssistFeatures::select(const QString &id) {
    if (QTreeWidgetItem *it = m_items.value(id)) m_tree->setCurrentItem(it);
}

void AssistFeatures::show_(const QString &id) {
    Motion::Change turn(m_right, !m_cur.isEmpty() && id != m_cur);
    m_cur = id;
    if (id.startsWith(QLatin1Char('*'))) {
        if (m_tool) m_right->setCurrentIndex(1);
        turn.play(Motion::Way::Up);
        return;
    }
    m_right->setCurrentIndex(0);
    const Def *d = def(id);
    if (!d) return;
    m_filling = true;
    const QJsonObject v = m_m->feature(id);
    m_title->setText(d->name);
    m_tip->setText(d->tip);
    m_reach->setText(QStringLiteral("Works in: ") + reach(*d).left(1).toLower() + reach(*d).mid(1));
    m_on->setChecked(v.value("on").toBool());
    m_form->setDef(d, v);
    m_form->setVisible(!d->params.isEmpty());
    if (m_bind) m_bind->setVisible(id == QLatin1String("padmap"));
    if (m_old) {
        m_old->setVisible(id == QLatin1String("oneone"));
        if (id == QLatin1String("oneone")) showReads();
    }
    m_filling = false;
    turn.play(Motion::Way::Up);
}

void AssistFeatures::refresh() {
    m_filling = true;
    for (auto it = m_items.begin(); it != m_items.end(); ++it)
        if (def(it.key())) it.value()->setCheckState(0, isOn(it.key()) ? Qt::Checked : Qt::Unchecked);
    if (const Def *d = def(m_cur)) {
        const QJsonObject v = m_m->feature(m_cur);
        m_on->setChecked(v.value("on").toBool());
        if (m_form->values() != v) m_form->setDef(d, v);
    }
    m_filling = false;
    if (m_old && m_cur == QLatin1String("oneone")) showReads();
}

void AssistFeatures::showEvent(QShowEvent *) {
    if (m_old) m_readsTimer.start(1000);
}

void AssistFeatures::hideEvent(QHideEvent *) { m_readsTimer.stop(); }

// Raw input for old games: what the game reads as far as can be seen, and Windows' scaling of its picture.
QWidget *AssistFeatures::oldGames() {
    auto *w = new QWidget;
    w->setMaximumWidth(Reading);   // as wide as its words: their height is reckoned at this width
    auto *l = new QVBoxLayout(w);
    l->setContentsMargins(0, 8, 0, 0);
    l->setSpacing(8);
    l->addWidget(heading(QStringLiteral("The game")));
    m_oldExe = new QComboBox;
    m_oldExe->setAccessibleName(QStringLiteral("Which program of the profile"));
    m_oldExe->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    l->addWidget(m_oldExe);
    m_reads = text({}, false);
    m_reads->setAccessibleName(QStringLiteral("What the game reads"));
    l->addWidget(m_reads);
    l->addWidget(text(QStringLiteral("Seen from outside only: DirectInput in what the game has loaded; the pointer when the game hides it and keeps putting it back in "
                                     "the middle of its window. Raw input can't be seen, and games that read it often do the same with the pointer, so it's a guess.")));
    l->addSpacing(6);
    l->addWidget(heading(QStringLiteral("Windows' scaling")));
    l->addWidget(text(QStringLiteral("At a display scale above 100 %, Windows may stretch an old game's picture, and the pointer then moves by more or less than one "
                                     "pixel a count. Windows' own setting for that is in the game's Properties, Compatibility, Change high DPI settings: "
                                     "“Override high DPI scaling behaviour”, by the application. Keyrondo can set it for you and take it away again.")));
    m_dpiText = text({}, false);
    l->addWidget(m_dpiText);
    auto *row = new QHBoxLayout;
    row->setSpacing(8);
    m_dpiSet = button(QStringLiteral("Set it for this game"));
    m_dpiUndo = button(QStringLiteral("Take it away"));
    row->addWidget(m_dpiSet);
    row->addWidget(m_dpiUndo);
    row->addStretch(1);
    l->addLayout(row);
    connect(m_oldExe, &QComboBox::currentIndexChanged, this, &AssistFeatures::showReads);
    connect(&m_readsTimer, &QTimer::timeout, this, [this] {
        if (m_old && m_old->isVisible()) showReads();
    });
    const auto dpi = [this](bool on) {
        const QString path = oldPath(true);
        if (path.isEmpty()) return;
        if (on) {
            QMessageBox box(QMessageBox::Question, QStringLiteral("Windows' scaling"),
                            QStringLiteral("Let the game draw its picture itself, without Windows stretching it?"), QMessageBox::Ok | QMessageBox::Cancel, this);
            box.setInformativeText(QStringLiteral("This writes the same setting as the game's Properties, Compatibility, Change high DPI settings, for you only:\n\n%1\n\n"
                                                  "The game may look smaller at a high display scale. “Take it away” undoes it; it counts from the game's next start.")
                                       .arg(QDir::toNativeSeparators(path)));
            box.button(QMessageBox::Ok)->setText(QStringLiteral("Set it"));
            if (box.exec() != QMessageBox::Ok) return;
        }
        QString err;
        if (!Compat::setHighDpi(path, on, Compat::LayersKey, &err)) QMessageBox::warning(this, QStringLiteral("Windows' scaling"), QStringLiteral("Not changed: %1.").arg(err));
        showReads();
    };
    connect(m_dpiSet, &QPushButton::clicked, this, [dpi] { dpi(true); });
    connect(m_dpiUndo, &QPushButton::clicked, this, [dpi] { dpi(false); });
    return w;
}

// The game's file: from the running program, else the one remembered, else (choose) asked for.
QString AssistFeatures::oldPath(bool choose) {
    const QString exe = m_oldExe->currentText();
    if (exe.isEmpty()) return {};
    QSettings st;
    const QString key = QStringLiteral("assist/paths/") + exe.toLower();
    QString path;
    if (const quint32 pid = Compat::pidOf(exe)) path = Compat::exePath(pid);
    if (path.isEmpty()) path = st.value(key).toString();
    if (path.isEmpty() && choose) {
        path = QFileDialog::getOpenFileName(this, QStringLiteral("Where is %1?").arg(exe), {}, QStringLiteral("%1 (%1)").arg(exe));
        if (!path.isEmpty() && QFileInfo(path).fileName().compare(exe, Qt::CaseInsensitive) != 0) {
            QMessageBox::information(this, QStringLiteral("Windows' scaling"), QStringLiteral("That's not %1.").arg(exe));
            return {};
        }
    }
    if (!path.isEmpty()) st.setValue(key, QDir::fromNativeSeparators(path));
    return QDir::toNativeSeparators(path);
}

void AssistFeatures::showReads() {
    if (!m_oldExe) return;
    const Assist::Profile p = m_m->s().profiles.value(m_m->selected());
    QStringList have;
    for (int i = 0; i < m_oldExe->count(); ++i) have << m_oldExe->itemText(i);
    if (have != p.apps) {
        const QSignalBlocker b(m_oldExe);
        m_oldExe->clear();
        m_oldExe->addItems(p.apps);
    }
    m_oldExe->setVisible(p.apps.size() > 1);
    const QString exe = m_oldExe->currentText();
    if (exe.isEmpty()) {
        m_reads->setText(QStringLiteral("This works for one game at a time: make a profile for the game on Profiles, then turn it on there."));
        m_dpiText->setText({});
        m_dpiSet->setEnabled(false);
        m_dpiUndo->setEnabled(false);
        return;
    }
    const Assistant::Reads r = m_m->a()->readsOf(exe);
    m_reads->setText(QStringLiteral("%1 reads %2.").arg(exe, Assistant::readsText(r)) +
                     (r == Assistant::Reads::DirectInput ? QStringLiteral(" This feature changes nothing for it then.") : QString()) +
                     (readsRawOnly(exe) ? QStringLiteral(" It's known to read raw input: the feature isn't needed there.") : QString()));
    const QString path = oldPath(false);
    const bool set = !path.isEmpty() && Compat::highDpi(path, Compat::LayersKey);
    m_dpiText->setText(path.isEmpty() ? QStringLiteral("Not known yet whether it's set: start the game once, or choose its file with a button.")
                                      : set ? QStringLiteral("Set: Windows leaves the picture of %1 alone.").arg(exe)
                                            : QStringLiteral("Not set: Windows may stretch the picture of %1.").arg(exe));
    m_dpiSet->setEnabled(!set);
    m_dpiUndo->setEnabled(set || path.isEmpty());
}

// Centimetres per turn, and the same feel in another game.
QWidget *AssistFeatures::sensitivity() {
    auto *w = new QWidget;
    auto *l = new QVBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(8);
    auto *t = new QLabel(QStringLiteral("Sensitivity help"));
    Theme::type(t, Theme::Type::Subtitle);
    l->addWidget(t);
    l->addWidget(text(QStringLiteral("Works for every game, raw input or not: it only calculates. Enter what you know."), false));
    auto *f = new QFormLayout;
    f->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
    const auto spin = [](double max, double v, int dec) {
        auto *s = new QDoubleSpinBox;
        s->setRange(0, max);
        s->setDecimals(dec);
        s->setValue(v);
        s->setMinimumWidth(110);
        return s;
    };
    auto *dpi = spin(100000, 800, 0), *sens = spin(1000, 1, 4), *yaw = spin(10, 0.022, 5), *yaw2 = spin(10, 0.07, 5);
    auto *counts = spin(1e7, 0, 0), *mm = spin(10000, 0, 1);
    dpi->setAccessibleName(QStringLiteral("Mouse DPI"));
    f->addRow(QStringLiteral("Mouse DPI"), dpi);
    f->addRow(QStringLiteral("Sensitivity in the game"), sens);
    f->addRow(QStringLiteral("Degrees one count turns, at 1"), yaw);
    f->addRow(QStringLiteral("… in the other game"), yaw2);
    f->addRow(QStringLiteral("To measure the DPI: counts"), counts);
    f->addRow(QStringLiteral("… over millimetres"), mm);
    l->addLayout(f);
    auto *out = new QLabel;
    out->setWordWrap(true);
    out->setMaximumWidth(Reading);
    out->setStyleSheet(QStringLiteral("font-weight: 600;"));
    l->addWidget(out);
    l->addWidget(text(QStringLiteral("0.022 is what Source games use (Counter-Strike, Apex Legends), 0.07 Valorant; look up others before relying on them.")));
    l->addStretch(1);
    const auto calc = [=] {
        QStringList r;
        if (counts->value() > 0 && mm->value() > 0) r << QStringLiteral("Your mouse: %1 DPI.").arg(qRound(dpiFrom(counts->value(), mm->value())));
        if (yaw->value() > 0 && sens->value() > 0 && dpi->value() > 0) {
            const double c360 = 360.0 / (yaw->value() * sens->value());
            r << QStringLiteral("One turn takes %1 cm.").arg(cmPer360(c360, dpi->value()), 0, 'f', 1);
            if (yaw2->value() > 0) r << QStringLiteral("The same in the other game: sensitivity %1.").arg(sameFeel(sens->value(), yaw->value(), yaw2->value()), 0, 'f', 4);
        }
        out->setText(r.join(QLatin1Char(' ')));
    };
    for (auto *s : {dpi, sens, yaw, yaw2, counts, mm}) connect(s, &QDoubleSpinBox::valueChanged, this, calc);
    calc();
    return w;
}

// ================================================================================================ trying it
class TryArea : public QWidget {
public:
    explicit TryArea(QWidget *parent = nullptr) : QWidget(parent) {
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        setMinimumHeight(260);
        setAccessibleName(QStringLiteral("Try it out here"));
        m_timer.setInterval(4);
        QObject::connect(&m_timer, &QTimer::timeout, this, [this] { tick(); });
    }
    void use(const Features &f) {
        QStringList bad;
        m_keys = KeyFilter::make(f, &bad);
        m_keys->keyAt = [](quint32 s) { return usAt(s); };
        m_pointer = PointerFilter::make(f, false);
        m_pointer->held = [this](Code c) { return m_held.contains(c); };
        m_raw.clear();
        m_out.clear();
        m_before.clear();
        m_after.clear();
        m_timer.start();
        update();
    }
    void stop() { m_timer.stop(); }
    Measure measure;
    bool measuring = false;

protected:
    void keyPressEvent(QKeyEvent *e) override { key(e, true); }
    void keyReleaseEvent(QKeyEvent *e) override { key(e, false); }
    void mousePressEvent(QMouseEvent *e) override { button(e->button(), true); }
    void mouseReleaseEvent(QMouseEvent *e) override { button(e->button(), false); }
    void mouseMoveEvent(QMouseEvent *e) override {
        const QPointF p = e->position();
        const qint64 us = Clock::us();
        if (!m_raw.isEmpty()) {
            const QPointF d = p - m_raw.last();
            if (measuring) measure.move(d.x(), d.y(), us);
            const QPointF o = m_pointer ? m_pointer->move(d.x(), d.y(), us) : d;
            m_out.append((m_out.isEmpty() ? p : m_out.last()) + o);
        } else m_out.append(p);
        m_raw.append(p);
        if (m_raw.size() > 800) m_raw.removeFirst(), m_out.removeFirst();
        update();
    }
    void wheelEvent(QWheelEvent *e) override {
        if (measuring) measure.wheel(e->angleDelta().y(), Clock::us());
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QPainterPath frame;
        frame.addRoundedRect(r, 6, 6);
        p.fillPath(frame, Theme::FIELD);
        p.setPen(hasFocus() ? Theme::ACCENT : Theme::BORDER);
        p.drawPath(frame);
        const auto path = [&](const QVector<QPointF> &v, const QColor &c) {
            if (v.size() < 2) return;
            QPainterPath pp(v[0]);
            for (int i = 1; i < v.size(); ++i) pp.lineTo(v[i]);
            p.setPen(QPen(c, 2));
            p.drawPath(pp);
        };
        path(m_raw, Theme::TEXT_DIM);
        path(m_out, Theme::ACCENT);
        const QRect in = rect().adjusted(14, 10, -14, -10);
        p.setPen(Theme::TEXT_DIM);
        p.drawText(in, Qt::AlignTop | Qt::AlignLeft, QStringLiteral("Move the pointer and type here.   ") + QStringLiteral("Grey: your hand   ·   Orange: what comes out"));
        const int lineH = fontMetrics().height() + 4;
        p.setPen(Theme::TEXT_DIM);
        p.drawText(in.adjusted(0, 0, 0, -lineH), Qt::AlignBottom | Qt::AlignLeft, QStringLiteral("Pressed      ") + m_before.mid(qMax(0, int(m_before.size()) - 18)).join(QLatin1Char(' ')));
        p.setPen(Theme::ACCENT);
        p.drawText(in, Qt::AlignBottom | Qt::AlignLeft, QStringLiteral("Comes out   ") + m_after.mid(qMax(0, int(m_after.size()) - 18)).join(QLatin1Char(' ')));
    }
    void focusInEvent(QFocusEvent *) override { update(); }
    void focusOutEvent(QFocusEvent *) override { update(); }

private:
    void key(QKeyEvent *e, bool down) {
        const quint32 vk = e->nativeVirtualKey(), scan = e->nativeScanCode();
        if (!vk) return;
        const Code c = Keys::fromHook(vk, scan & 0x100);
        const qint64 us = Clock::us();
        if (measuring) measure.key(c, down, us, scan);
        m_before << (down ? QStringLiteral("+") : QStringLiteral("−")) + Keys::label(c);
        if (m_keys) add(m_keys->feed({c, down, us, scan & 0x1ff, true, e->isAutoRepeat()}));
        update();
    }
    void button(Qt::MouseButton b, bool down) {
        const Code c = Keys::mouse(b == Qt::RightButton ? Keys::RButton : b == Qt::MiddleButton ? Keys::MButton : Keys::LButton);
        const qint64 us = Clock::us();
        if (down) m_held.insert(c);
        else m_held.remove(c);
        if (measuring) measure.key(c, down, us);
        if (down && m_pointer) m_pointer->buttonDown(us);
        m_before << (down ? QStringLiteral("+") : QStringLiteral("−")) + Keys::label(c);
        if (m_keys) add(m_keys->feed({c, down, us}));
        update();
    }
    void add(const QVector<Ev> &v) {
        for (const Ev &e : v) m_after << (e.down ? QStringLiteral("+") : QStringLiteral("−")) + Keys::label(e.c);
        if (m_before.size() > 200) m_before = m_before.mid(100);
        if (m_after.size() > 200) m_after = m_after.mid(100);
    }
    void tick() {
        const qint64 us = Clock::us();
        if (m_keys && m_keys->due() && m_keys->due() <= us) {
            add(m_keys->tick(us));
            update();
        }
        if (m_pointer && m_pointer->due() && m_pointer->due() <= us && !m_out.isEmpty()) {
            m_out.append(m_out.last() + m_pointer->tick(us));
            update();
        }
    }
    std::unique_ptr<KeyFilter> m_keys;
    std::unique_ptr<PointerFilter> m_pointer;
    QVector<QPointF> m_raw, m_out;
    QStringList m_before, m_after;
    QSet<Code> m_held;
    QTimer m_timer;
};

AssistTry::AssistTry(AssistModel *m, QWidget *parent) : QWidget(parent), m_m(m) {
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(Margin, Margin, Margin, Margin);
    l->setSpacing(Gap);
    auto *top = new QHBoxLayout;
    top->addWidget(new ProfilePick(m), 1);
    l->addLayout(top);
    l->addWidget(Theme::dim(QStringLiteral("Assistance rests while this page is open: what you do here is exactly what your hand did, and the profile chosen above shows what it would make of it.")));
    auto *cols = new QHBoxLayout;
    cols->setSpacing(Gap * 2);
    m_area = new TryArea;
    cols->addWidget(m_area, 1);

    auto *side = new QWidget;
    side->setFixedWidth(320);
    auto *s = new QVBoxLayout(side);
    s->setContentsMargins(0, 0, 0, 0);
    s->setSpacing(8);
    s->addWidget(heading(QStringLiteral("Measure me")));
    s->addWidget(text(QStringLiteral("Type a few sentences, click and move the pointer in the area; then stop. It looks for double presses, overlaps, very short "
                                     "taps, movement while clicking and shaking, and only suggests.")));
    m_measureBtn = button(QStringLiteral("Start measuring"));
    m_measureBtn->setCheckable(true);
    s->addWidget(m_measureBtn);
    m_summary = Theme::dim({});
    s->addWidget(m_summary);
    m_sugg = new QListWidget;
    m_sugg->setAccessibleName(QStringLiteral("Suggestions"));
    m_sugg->setWordWrap(true);
    s->addWidget(m_sugg, 1);
    m_use = button(QStringLiteral("Use"));
    m_use->setToolTip(QStringLiteral("Turns on the suggestion selected, with its settings, in the profile chosen above"));
    m_use->setEnabled(false);
    s->addWidget(m_use, 0, Qt::AlignRight);
    s->addSpacing(8);
    s->addWidget(heading(QStringLiteral("Does a game read the mouse directly?")));
    s->addWidget(text(QStringLiteral("Angle snapping at full strength in the game's profile, look around in the game: if nothing is different, it does. Then turn on "
                                     "“In games that read the mouse directly”.")));
    cols->addWidget(side);
    l->addLayout(cols, 1);

    connect(m_measureBtn, &QPushButton::toggled, this, [this](bool on) {
        m_area->measuring = on;
        if (on) m_area->measure.clear();
        m_measureBtn->setText(on ? QStringLiteral("Stop and suggest") : QStringLiteral("Start measuring"));
        m_measureBtn->setProperty("accent", on);
        m_measureBtn->style()->unpolish(m_measureBtn);
        m_measureBtn->style()->polish(m_measureBtn);
        if (!on) showSuggestions();
        m_area->setFocus();
    });
    connect(m_sugg, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *i) { m_use->setEnabled(i && !i->data(Qt::UserRole).toString().isEmpty()); });
    connect(m_use, &QPushButton::clicked, this, [this] {
        QListWidgetItem *i = m_sugg->currentItem();
        if (!i || i->data(Qt::UserRole).toString().isEmpty()) return;
        const QJsonObject o = i->data(Qt::UserRole + 1).toJsonObject();
        const QString id = i->data(Qt::UserRole).toString();
        QJsonObject v = m_m->feature(id);
        for (auto it = o.begin(); it != o.end(); ++it) v[it.key()] = it.value();
        m_m->setFeature(id, v);
        i->setText(i->text() + QStringLiteral("  ✓"));
    });
    connect(m_m, &AssistModel::changed, this, [this] {
        if (isVisible()) m_area->use(m_m->s().profiles.value(m_m->selected()).f);
    });
}

void AssistTry::startMeasuring() {
    if (!m_measureBtn->isChecked()) m_measureBtn->setChecked(true);
    m_area->setFocus();
}

void AssistTry::showSuggestions() {
    m_sugg->clear();
    m_summary->setText(m_area->measure.summary());
    const QVector<Suggestion> s = m_area->measure.suggestions();
    for (const Suggestion &x : s) {
        const Def *d = def(x.feature);
        auto *i = new QListWidgetItem(QStringLiteral("%1 — %2").arg(d ? d->name : x.feature, x.why));
        i->setData(Qt::UserRole, x.feature);
        i->setData(Qt::UserRole + 1, x.p);
        m_sugg->addItem(i);
    }
    if (s.isEmpty()) m_sugg->addItem(QStringLiteral("Nothing to suggest: nothing out of the ordinary was seen."));
}

void AssistTry::showEvent(QShowEvent *) {
    m_m->a()->setPaused(true);
    m_area->use(m_m->s().profiles.value(m_m->selected()).f);
    m_area->setFocus();
}

void AssistTry::hideEvent(QHideEvent *) {
    m_area->stop();
    m_m->a()->setPaused(false);
}

// ================================================================================================ profiles
AssistProfiles::AssistProfiles(AssistModel *m, QWidget *parent) : QWidget(parent), m_m(m) {
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(Margin, Margin, Margin, Margin);
    l->setSpacing(Gap * 2);

    // left: the profiles
    auto *left = new QWidget;
    left->setFixedWidth(300);
    auto *a = new QVBoxLayout(left);
    a->setContentsMargins(0, 0, 0, 0);
    a->setSpacing(6);
    auto *lh = new QHBoxLayout;
    lh->addWidget(heading(QStringLiteral("Profiles")));
    lh->addStretch(1);
    QToolButton *add = Theme::iconButton(QStringLiteral("add"), QStringLiteral("New profile"));
    QToolButton *copy = Theme::iconButton(QStringLiteral("copy"), QStringLiteral("Copy this profile"));
    m_del = Theme::iconButton(QStringLiteral("delete"), QStringLiteral("Delete this profile"));
    for (auto *b : {add, copy, m_del}) lh->addWidget(b);
    a->addLayout(lh);
    m_list = new QListWidget;
    m_list->setAccessibleName(QStringLiteral("Profiles"));
    a->addWidget(m_list, 1);
    a->addWidget(Theme::dim(QStringLiteral("The first one that fits the program in front counts; “Every program” for the rest."), true));
    l->addWidget(left);

    // right: the one chosen
    auto *rightW = new QWidget;
    auto *r = new QVBoxLayout(rightW);
    r->setContentsMargins(0, 0, 0, 0);
    r->setSpacing(8);
    r->addWidget(heading(QStringLiteral("This profile")));
    auto *f = new QFormLayout;
    f->setHorizontalSpacing(14);
    f->setVerticalSpacing(8);
    m_name = new QLineEdit;
    m_on = new QCheckBox(QStringLiteral("On"));
    m_apps = new QLineEdit;
    m_apps->setPlaceholderText(QStringLiteral("game.exe, other.exe"));
    m_title = new QLineEdit;
    m_title->setPlaceholderText(QStringLiteral("Part of the window title; may be empty"));
    m_addFront = button({});
    auto *apps = new QHBoxLayout;
    apps->setSpacing(8);
    apps->addWidget(m_apps, 1);
    apps->addWidget(m_addFront);
    f->addRow(QStringLiteral("Name"), m_name);
    f->addRow(QString(), m_on);
    f->addRow(QStringLiteral("Programs"), apps);
    f->addRow(QStringLiteral("Window title"), m_title);
    auto *form = new QWidget;
    form->setLayout(f);
    form->setMaximumWidth(Reading);
    r->addWidget(form);
    r->addSpacing(10);

    r->addWidget(heading(QStringLiteral("Presets")));
    r->addWidget(text(QStringLiteral("Turns on what a preset needs in this profile; the rest stays as it is.")));
    m_presets = new QListWidget;
    m_presets->setAccessibleName(QStringLiteral("Presets"));
    m_presets->setMaximumWidth(Reading);
    for (const Preset &p : presets()) {
        auto *i = new QListWidgetItem(p.name);
        i->setToolTip(p.text);
        i->setData(Qt::UserRole, p.id);
        m_presets->addItem(i);
    }
    m_presets->setFixedHeight(m_presets->sizeHintForRow(0) * 5 + 8);
    r->addWidget(m_presets);
    auto *presetText = text({});
    presetText->hide();
    r->addWidget(presetText);
    auto *usePreset = button(QStringLiteral("Add to this profile"));
    usePreset->setEnabled(false);
    r->addWidget(usePreset);
    r->addSpacing(10);

    r->addWidget(heading(QStringLiteral("Games played alone or with friends")));
    r->addWidget(text(QStringLiteral("Only these get the slowdown over targets, and never one of the blocked games.")));
    m_single = new QListWidget;
    m_single->setAccessibleName(QStringLiteral("Games played alone or with friends"));
    m_single->setMaximumWidth(Reading);
    m_single->setFixedHeight(80);
    r->addWidget(m_single);
    auto *srow = new QHBoxLayout;
    srow->setSpacing(8);
    auto *sAdd = button(QStringLiteral("Add the game in front…"));
    auto *sDel = button(QStringLiteral("Remove"));
    srow->addWidget(sAdd);
    srow->addWidget(sDel);
    srow->addStretch(1);
    r->addLayout(srow);
    r->addSpacing(10);

    r->addWidget(heading(QStringLiteral("On and off")));
    auto *kr = new QHBoxLayout;
    kr->addWidget(new QLabel(QStringLiteral("Key that turns Assistance on and off")));
    m_key = new KeyField(m->ctx(), true);
    kr->addWidget(m_key);
    kr->addStretch(1);
    r->addLayout(kr);
    r->addStretch(1);
    l->addWidget(scroller(rightW), 1);

    connect(m_list, &QListWidget::currentRowChanged, this, [this](int i) {
        if (!m_filling && i >= 0) m_m->select(i);
    });
    connect(add, &QToolButton::clicked, this, [this] {
        Assist::Profile p;
        p.id = newId();
        p.name = QStringLiteral("New profile");
        p.apps = {m_m->a()->frontExe().isEmpty() ? QStringLiteral("game.exe") : m_m->a()->frontExe()};
        m_m->edit([&](Settings &s) { s.profiles.append(p); });
        m_m->select(int(m_m->s().profiles.size()) - 1);
    });
    connect(copy, &QToolButton::clicked, this, [this] {
        const int i = m_m->selected();
        m_m->edit([&](Settings &s) {
            Assist::Profile p = s.profiles.value(i);
            p.id = newId();
            p.name += QStringLiteral(" (copy)");
            if (p.apps.isEmpty()) p.apps = {QStringLiteral("game.exe")};
            s.profiles.append(p);
        });
        m_m->select(int(m_m->s().profiles.size()) - 1);
    });
    connect(m_del, &QToolButton::clicked, this, [this] {
        const int i = m_m->selected();
        if (i <= 0) return;
        if (QMessageBox::question(this, QStringLiteral("Keyrondo"), QStringLiteral("Delete the profile “%1”?").arg(m_m->s().profiles.value(i).name)) != QMessageBox::Yes) return;
        m_m->edit([&](Settings &s) { s.profiles.removeAt(i); });
        m_m->select(i - 1);
    });
    for (auto *w : {m_name, m_apps, m_title}) connect(w, &QLineEdit::editingFinished, this, &AssistProfiles::store);
    connect(m_on, &QCheckBox::toggled, this, &AssistProfiles::store);
    connect(m_addFront, &QPushButton::clicked, this, [this] {
        const QString exe = m_m->a()->frontExe();
        if (exe.isEmpty()) return;
        QStringList list = m_apps->text().split(QLatin1Char(','), Qt::SkipEmptyParts);
        for (QString &x : list) x = x.trimmed();
        if (!list.contains(exe, Qt::CaseInsensitive)) list << exe;
        m_apps->setText(list.join(QStringLiteral(", ")));
        store();
    });
    connect(m_presets, &QListWidget::currentItemChanged, this, [presetText, usePreset](QListWidgetItem *it) {
        usePreset->setEnabled(it);
        presetText->setText(it ? it->toolTip() : QString());
        presetText->setVisible(it);
    });
    connect(usePreset, &QPushButton::clicked, this, [this] {
        QListWidgetItem *it = m_presets->currentItem();
        if (!it) return;
        const int i = m_m->selected();
        for (const Preset &p : presets())
            if (p.id == it->data(Qt::UserRole).toString()) m_m->edit([&](Settings &s) { s.profiles[i].f = withPreset(s.profiles[i].f, p); });
    });
    connect(sAdd, &QPushButton::clicked, this, [this] {
        const QString exe = m_m->a()->frontExe();
        if (exe.isEmpty()) return;
        if (m_m->a()->isBlocked && m_m->a()->isBlocked(exe)) {
            QMessageBox::warning(this, QStringLiteral("Keyrondo"), QStringLiteral("%1 is one of the blocked games: the slowdown over targets never works there.").arg(exe));
            return;
        }
        if (QMessageBox::question(this, QStringLiteral("Keyrondo"),
                                  QStringLiteral("Do you play %1 alone or with friends, and never against other people?\n\nThe slowdown over targets goes against the rules of "
                                                 "competitive games.").arg(exe)) != QMessageBox::Yes)
            return;
        m_m->edit([&](Settings &s) {
            if (!s.single.contains(exe, Qt::CaseInsensitive)) s.single << exe;
        });
    });
    connect(sDel, &QPushButton::clicked, this, [this] {
        if (!m_single->currentItem()) return;
        const QString exe = m_single->currentItem()->text();
        m_m->edit([&](Settings &s) { s.single.removeAll(exe); });
    });
    connect(m_key, &KeyField::changed, this, [this](const QString &k) {
        m_m->edit([&](Settings &s) { s.key = k; });
    });
    connect(m_m, &AssistModel::changed, this, &AssistProfiles::refresh);
    refresh();
}

void AssistProfiles::refresh() {
    m_filling = true;
    const Settings s = m_m->s();
    const int sel = m_m->selected();
    m_list->clear();
    for (const Assist::Profile &p : s.profiles) {
        auto *i = new QListWidgetItem(p.name + (p.on ? QString() : QStringLiteral("  (off)")));
        i->setToolTip(onText(p.f, 12));
        m_list->addItem(i);
    }
    m_list->setCurrentRow(sel);
    const Assist::Profile &p = s.profiles.value(sel);
    m_name->setText(p.name);
    m_on->setChecked(p.on);
    const bool all = sel == 0;
    m_apps->setText(all ? QStringLiteral("every program without a profile of its own") : p.apps.join(QStringLiteral(", ")));
    m_apps->setEnabled(!all);
    m_title->setText(p.title);
    m_title->setEnabled(!all);
    m_on->setEnabled(!all);
    m_del->setEnabled(!all);
    const QString exe = m_m->a()->frontExe();
    m_addFront->setText(exe.isEmpty() ? QStringLiteral("Add the program in front") : QStringLiteral("Add %1").arg(exe));
    m_addFront->setEnabled(!all && !exe.isEmpty());
    m_single->clear();
    m_single->addItems(s.single);
    m_key->setValue(s.key);
    m_filling = false;
}

void AssistProfiles::store() {
    if (m_filling) return;
    const int i = m_m->selected();
    m_m->edit([&](Settings &s) {
        if (i >= s.profiles.size()) return;
        Assist::Profile &p = s.profiles[i];
        p.name = m_name->text().trimmed().isEmpty() ? p.name : m_name->text().trimmed();
        if (i == 0) return;
        p.on = m_on->isChecked();
        p.apps.clear();
        for (const QString &x : m_apps->text().split(QLatin1Char(','), Qt::SkipEmptyParts))
            if (!x.trimmed().isEmpty()) p.apps << Library::gameExe(x.trimmed());
        p.title = m_title->text().trimmed();
    });
}
