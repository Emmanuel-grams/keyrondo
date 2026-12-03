#include "ui/autopages.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScrollArea>
#include <QScrollBar>
#include <QStringDecoder>
#include <QUrl>
#include <QVBoxLayout>

#include "auto/check.h"
#include "auto/exprlib.h"
#include "auto/samples.h"
#include "auto/script.h"
#include "core/defs.h"
#include "ui/access.h"
#include "ui/motion.h"
#include "ui/theme.h"
#include "ui/widgets.h"

static QFont mono(double pt = 9.5) {
    QFont f(QStringLiteral("Consolas"));
    f.setPointSizeF(pt);
    return f;
}

static QTreeWidget *tree(const QStringList &cols) {
    auto *t = new QTreeWidget;
    t->setHeaderLabels(cols);
    t->setRootIsDecorated(false);
    t->setUniformRowHeights(true);
    t->setAlternatingRowColors(true);
    t->setContextMenuPolicy(Qt::CustomContextMenu);
    t->setAccessibleName(cols.first());
    return t;
}

static QWidget *titled(const QString &title, QWidget *w, const QList<QWidget *> &buttons = {}) {
    auto *x = new QWidget;
    auto *l = new QVBoxLayout(x);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(0);
    auto *h = new QHBoxLayout;
    h->addWidget(Theme::panelTitle(title));
    h->addStretch(1);
    for (QWidget *b : buttons) h->addWidget(b);
    l->addLayout(h);
    l->addWidget(w, 1);
    return x;
}

// In one line. A table: its columns, and what its first row says.
static QString brief(const QVariant &v, int most) {
    if (v.typeId() == qMetaTypeId<Table>()) {
        const Table t = v.value<Table>();
        QStringList first;
        if (!t.rows.isEmpty())
            for (const QVariant &x : t.rows.first()) first << Expr::toStr(x);
        return (t.cols.join(QStringLiteral(", ")) + (first.isEmpty() ? QString() : QStringLiteral("  →  ") + first.join(QStringLiteral(", ")))).simplified().left(most);
    }
    if (v.typeId() == QMetaType::QVariantMap) {
        QStringList l;
        const QVariantMap m = v.toMap();
        for (auto i = m.begin(); i != m.end() && l.size() < 12; ++i) l << i.key() + QStringLiteral(": ") + Expr::toStr(i.value()).simplified().left(40);
        return l.join(QStringLiteral(", ")).left(most);
    }
    return Expr::toStr(v).simplified().left(most);
}

static QString kindOf(const QVariant &v) {
    if (!v.isValid()) return QStringLiteral("empty");
    if (v.typeId() == qMetaTypeId<Table>()) return QStringLiteral("table, %1 rows").arg(v.value<Table>().rows.size());
    switch (v.typeId()) {
    case QMetaType::QVariantList: return QStringLiteral("list, %1").arg(v.toList().size());
    case QMetaType::QVariantMap: return QStringLiteral("record");
    case QMetaType::Double: return QStringLiteral("number");
    case QMetaType::Bool: return QStringLiteral("true / false");
    case QMetaType::QDateTime: return QStringLiteral("date");
    default: return QStringLiteral("text");
    }
}

// A variable in a window of its own.
static void look(const QString &name, const QVariant &v, QWidget *parent) {
    if (Table::is(v) && (v.typeId() == qMetaTypeId<Table>() || v.typeId() == QMetaType::QVariantList || v.typeId() == QMetaType::QVariantMap)) {
        Table t;
        if (v.typeId() == QMetaType::QVariantMap) {
            t.cols = {QStringLiteral("Name"), QStringLiteral("Value")};
            const QVariantMap m = v.toMap();
            for (auto i = m.begin(); i != m.end(); ++i) t.rows.append({i.key(), i.value()});
        } else t = Table::from(v);
        auto *d = new TableDialog(name, t, parent);
        d->setAttribute(Qt::WA_DeleteOnClose);
        d->show();
        return;
    }
    auto *d = new QDialog(parent);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(name);
    d->resize(640, 380);
    auto *l = new QVBoxLayout(d);
    auto *e = new QPlainTextEdit(v.typeId() == QMetaType::QVariantMap || v.typeId() == QMetaType::QVariantList ? ExprLib::jsonText(v, true) : Expr::toStr(v));
    e->setReadOnly(true);
    e->setFont(mono());
    l->addWidget(e);
    d->show();
}

// ================================================================================================ RunPanel
RunPanel::RunPanel(FormContext *c, QWidget *parent) : QWidget(parent), m_c(c) {
    setObjectName(QStringLiteral("bottomPanel"));
    setAttribute(Qt::WA_StyledBackground);
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(8, 0, 8, 8);
    auto *s = new QSplitter(Qt::Horizontal);
    l->addWidget(s);
    m_vars = tree({QStringLiteral("Variable"), QStringLiteral("Kind"), QStringLiteral("Value")});
    m_vars->header()->setStretchLastSection(true);
    m_vars->setToolTip(QStringLiteral("Double-click to see all of it"));
    emptyHint(m_vars, QStringLiteral("The flow's variables show here while it runs"));
    s->addWidget(titled(QStringLiteral("Variables"), m_vars));
    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(1000);
    m_log->setFont(mono());
    m_log->setProperty("well", true);
    m_log->setAccessibleName(QStringLiteral("What it said"));
    auto *clear = Theme::iconButton(QStringLiteral("delete"), QStringLiteral("Clear"), 13);
    m_log->setPlaceholderText(QStringLiteral("Each step shows here while the flow runs"));
    s->addWidget(titled(QStringLiteral("Steps and messages"), m_log, {clear}));
    s->setSizes({520, 620});
    connect(clear, &QToolButton::clicked, this, [this] {
        m_from = QDateTime::currentDateTime();
        m_shown = -1;
        refreshLog();
    });
    connect(m_vars, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *i) { look(i->text(0), m_now.value(i->text(0)), window()); });
    connect(m_vars, &QWidget::customContextMenuRequested, this, [this](const QPoint &p) {
        QTreeWidgetItem *i = m_vars->itemAt(p);
        if (!i) return;
        const QString n = i->text(0);
        QMenu m;
        m.addAction(QStringLiteral("Look at it"), this, [this, n] { look(n, m_now.value(n), window()); });
        m.addAction(QStringLiteral("Copy the value"), this, [this, n] { QApplication::clipboard()->setText(Expr::toStr(m_now.value(n))); });
        m.addAction(QStringLiteral("Copy the name"), this, [n] { QApplication::clipboard()->setText(n); });
        m.exec(m_vars->viewport()->mapToGlobal(p));
    });
    m_timer.setSingleShot(true);
    m_timer.setInterval(120);
    connect(&m_timer, &QTimer::timeout, this, &RunPanel::refreshLog);
    connect(c->engine, &Engine::logged, this, [this] {
        if (!m_timer.isActive()) m_timer.start();
    }, Qt::QueuedConnection);
}

void RunPanel::setFlow(const QString &name) {
    if (name == m_name) return;
    m_name = name;
    m_shown = -1;
    m_now.clear();
    m_vars->clear();
    refreshLog();
}

void RunPanel::began() {
    m_from = QDateTime::currentDateTime().addMSecs(-400);
    m_shown = -1;
}

void RunPanel::show(const QVariantMap &vars) {
    if (vars.isEmpty()) return;  // they stay to be looked at
    m_now = vars;
    QHash<QString, QTreeWidgetItem *> have;
    for (int i = m_vars->topLevelItemCount() - 1; i >= 0; --i) {
        QTreeWidgetItem *x = m_vars->topLevelItem(i);
        if (!vars.contains(x->text(0))) delete x;
        else have.insert(x->text(0), x);
    }
    for (auto i = vars.begin(); i != vars.end(); ++i) {
        if (i.key().startsWith(QLatin1Char('_'))) continue;
        QTreeWidgetItem *x = have.value(i.key());
        const QString v = brief(i.value(), 160), k = kindOf(i.value());
        if (!x) x = new QTreeWidgetItem(m_vars, {i.key(), k, v});
        else if (x->text(2) != v || x->text(1) != k) {
            x->setText(1, k);
            x->setText(2, v);
            x->setForeground(2, Theme::ACCENT);  // it has changed
            continue;
        }
        x->setForeground(1, Theme::TEXT_DIM);
        x->setForeground(2, Theme::TEXT);
    }
}

void RunPanel::refreshLog() {
    const auto all = m_c->engine->logLines();
    QStringList out;
    for (const LogLine &l : all) {
        if (l.macro != m_name || m_name.isEmpty() || (m_from.isValid() && l.at < m_from)) continue;
        const QString mark = l.level == QLatin1String("error") ? QStringLiteral("✗ ") : l.level == QLatin1String("step") ? QStringLiteral("▸ ") : l.level == QLatin1String("start") ? QStringLiteral("● ") : l.level == QLatin1String("end") ? QStringLiteral("✓ ") : QStringLiteral("  ");
        const QString what = l.level == QLatin1String("start") ? QStringLiteral("Started (%1)").arg(l.text) : l.text;
        out << l.at.toString(QStringLiteral("HH:mm:ss.zzz  ")) + mark + what;
    }
    if (out.size() == m_shown) return;
    m_shown = int(out.size());
    m_log->setPlainText(out.join(QLatin1Char('\n')));
    m_log->verticalScrollBar()->setValue(m_log->verticalScrollBar()->maximum());
}

// ============================================================================================== RecipePage
// Cards beside each other, as many as fit.
class FlowGrid : public QLayout {
public:
    explicit FlowGrid(QWidget *w) : QLayout(w) { setContentsMargins(18, 4, 18, 18); }
    ~FlowGrid() override {
        while (QLayoutItem *i = takeAt(0)) delete i;
    }
    void addItem(QLayoutItem *i) override { m_l.append(i); }
    int count() const override { return int(m_l.size()); }
    QLayoutItem *itemAt(int i) const override { return m_l.value(i); }
    QLayoutItem *takeAt(int i) override { return i >= 0 && i < m_l.size() ? m_l.takeAt(i) : nullptr; }
    QSize sizeHint() const override { return {600, 300}; }
    QSize minimumSize() const override { return {CARD_W + 40, 120}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override { return place(QRect(0, 0, w, 0), true); }
    void setGeometry(const QRect &r) override {
        QLayout::setGeometry(r);
        place(r, false);
    }
    static constexpr int CARD_W = 250, CARD_H = 144, GAP = 10;

private:
    int place(const QRect &r, bool test) const {
        const QMargins m = contentsMargins();
        const int room = r.width() - m.left() - m.right(), n = qMax(1, (room + GAP) / (CARD_W + GAP)), w = (room - (n - 1) * GAP) / n;
        int k = 0;
        for (QLayoutItem *i : m_l) {
            if (i->widget() && i->widget()->isHidden()) continue;
            if (!test) i->setGeometry(QRect(r.x() + m.left() + (k % n) * (w + GAP), r.y() + m.top() + (k / n) * (CARD_H + GAP), w, CARD_H));
            ++k;
        }
        return m.top() + m.bottom() + ((k + n - 1) / n) * (CARD_H + GAP);
    }
    QList<QLayoutItem *> m_l;
};

namespace {
class Card : public QPushButton {
public:
    Card(const Recipe &r, const QStringList &gone) : m_r(r), m_gone(gone) {
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setAccessibleName(r.name);
        setAccessibleDescription(r.text);
        setToolTip(gone.isEmpty() ? r.text : r.text + QStringLiteral("\n\nNot on this PC: ") + gone.join(QStringLiteral(", ")));
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const double rad = 7 * Theme::corners();
        p.setPen(QPen(isChecked() ? Theme::ACCENT : underMouse() ? Theme::TEXT_DIM : Theme::BORDER, isChecked() ? 1.6 : 1));
        p.setBrush(isChecked() ? Theme::SELECTED : underMouse() ? Theme::PANEL_2 : Theme::PANEL);
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), rad, rad);
        const QColor c = Theme::category(m_r.cat);
        p.setPen(m_gone.isEmpty() ? c : Theme::TEXT_DIM);
        p.setFont(Theme::iconFont(17));
        p.drawText(QRectF(14, 12, 24, 24), Qt::AlignCenter, Theme::glyph(m_r.icon));
        QFont b = font();
        b.setPixelSize(13);
        b.setWeight(QFont::DemiBold);
        p.setFont(b);
        p.setPen(m_gone.isEmpty() ? Theme::TEXT : Theme::TEXT_DIM);
        p.drawText(QRectF(44, 10, width() - 56, 28), Qt::AlignVCenter, QFontMetrics(b).elidedText(m_r.name, Qt::ElideRight, width() - 56));
        QFont f = font();
        f.setPixelSize(12);
        p.setFont(f);
        p.setPen(Theme::TEXT_DIM);
        p.drawText(QRectF(14, 42, width() - 28, 68), Qt::TextWordWrap | Qt::AlignTop, m_r.text);
        // what it's for and what it needs
        double x = 14;
        f.setPixelSize(10);
        p.setFont(f);
        QStringList chips = m_r.needs;
        if (m_r.rules == QLatin1String("alone")) chips.prepend(QStringLiteral("playing alone"));
        else if (m_r.rules == QLatin1String("online")) chips.prepend(QStringLiteral("online: look at the rules"));
        chips += m_r.games;
        if (chips.isEmpty()) chips << (m_r.side == QLatin1String("game") ? QStringLiteral("any game") : QStringLiteral("needs nothing"));
        for (const QString &n : std::as_const(chips)) {
            const double w = QFontMetricsF(f).horizontalAdvance(n) + 14;
            if (x + w > width() - 10) break;
            const bool gone = m_gone.contains(n);
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::FIELD);
            p.drawRoundedRect(QRectF(x, height() - 28, w, 17), 8, 8);
            p.setPen(gone ? Theme::ERROR_ : Theme::TEXT_DIM);
            p.drawText(QRectF(x, height() - 28, w, 17), Qt::AlignCenter, n);
            x += w + 5;
        }
    }

private:
    const Recipe &m_r;
    QStringList m_gone;
};
}  // namespace

RecipePage::RecipePage(FormContext *c, const QString &side, QWidget *parent) : QWidget(parent), m_c(c), m_side(side), m_all(ready(side)) {
    const bool game = side == QLatin1String("game");
    auto *lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    auto *split = new QSplitter(Qt::Horizontal);
    lay->addWidget(split);
    auto *bar = new QWidget;
    bar->setObjectName(QStringLiteral("browserSide"));
    bar->setAttribute(Qt::WA_StyledBackground);
    auto *sl = new QVBoxLayout(bar);
    sl->setContentsMargins(8, 10, 8, 10);
    sl->setSpacing(8);
    m_search = new QLineEdit;
    m_search->setPlaceholderText(game ? QStringLiteral("Search macros") : QStringLiteral("Search recipes"));
    m_search->setClearButtonEnabled(true);
    sl->addWidget(m_search);
    m_cats = new QListWidget;
    m_cats->setStyleSheet(QStringLiteral("background: transparent;"));
    m_cats->setAccessibleName(game ? QStringLiteral("Kinds of macros") : QStringLiteral("Kinds of recipes"));
    m_cats->addItem(QStringLiteral("All   %1").arg(m_all.size()));
    for (const QString &k : readyCategories(side)) {
        int n = 0;
        for (const Recipe *r : m_all) n += r->cat == k;
        auto *i = new QListWidgetItem(QStringLiteral("%1   %2").arg(k).arg(n));
        i->setData(Qt::UserRole, k);
        m_cats->addItem(i);
    }
    m_cats->setCurrentRow(0);
    sl->addWidget(m_cats, 1);
    split->addWidget(bar);

    auto *mid = new QWidget;
    auto *ml = new QVBoxLayout(mid);
    ml->setContentsMargins(0, 12, 0, 0);
    ml->setSpacing(6);
    auto *t = new QLabel(game ? QStringLiteral("Ready-made macros") : QStringLiteral("Recipes"));
    t->setObjectName(QStringLiteral("browserTitle"));
    t->setContentsMargins(18, 0, 0, 0);
    auto *d = Theme::dim(game ? QStringLiteral("Choose one, set it to your keys on the right, and add it. Many online games forbid macros: look at their rules first.") : QStringLiteral("Finished flows. Set one up on the right and add it; what needs files can be tried on sample files first."), true);
    d->setContentsMargins(18, 0, 18, 4);
    ml->addWidget(t);
    ml->addWidget(d);
    m_none = Theme::dim(QStringLiteral("Nothing fits. Fewer words, or another kind?"), true);
    m_none->setContentsMargins(18, 10, 18, 4);
    m_none->hide();
    ml->addWidget(m_none);
    auto *area = new QScrollArea;
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_grid = new QWidget;
    m_grid->setObjectName(QStringLiteral("scrollBody"));
    m_lay = new FlowGrid(m_grid);
    area->setWidget(m_grid);
    ml->addWidget(area, 1);
    split->addWidget(mid);

    auto *right = new QWidget;
    right->setObjectName(QStringLiteral("inspector"));
    right->setAttribute(Qt::WA_StyledBackground);
    right->setMinimumWidth(300);
    auto *rl = new QVBoxLayout(right);
    rl->setContentsMargins(16, 16, 16, 16);
    rl->setSpacing(10);
    m_title = new QLabel;
    m_title->setObjectName(QStringLiteral("browserTitle"));
    m_title->setWordWrap(true);
    m_text = Theme::dim({}, true);
    m_needs = new QLabel;
    m_needs->setWordWrap(true);
    m_rules = new QLabel;
    m_rules->setWordWrap(true);
    m_form = new Form(c);
    m_taken = new QLabel;
    m_taken->setWordWrap(true);
    m_steps = new QListWidget;
    m_steps->setSelectionMode(QAbstractItemView::NoSelection);
    m_steps->setFocusPolicy(Qt::NoFocus);
    m_steps->setAccessibleName(QStringLiteral("What it does"));
    m_steps->setMinimumHeight(120);
    m_samples = new QCheckBox(QStringLiteral("With sample files in Documents"));
    m_samples->setToolTip(QStringLiteral("Puts example workbooks, documents and lists into Documents › Keyrondo samples, so that it can be tried right away. What is there isn't changed"));
    m_samples->setChecked(true);
    m_self = new QCheckBox;
    m_self->setToolTip(QStringLiteral("Off: it's added, but only runs when you start it. The trigger can be turned on later"));
    m_add = new QPushButton(game ? QStringLiteral("Add it to my macros") : QStringLiteral("Add it to my flows"));
    m_add->setProperty("accent", true);
    auto *body = new QWidget;
    body->setObjectName(QStringLiteral("scrollBody"));
    auto *bl = new QVBoxLayout(body);
    bl->setContentsMargins(0, 0, 6, 0);
    bl->setSpacing(10);
    for (QWidget *w : {static_cast<QWidget *>(m_text), static_cast<QWidget *>(m_rules), static_cast<QWidget *>(m_needs), static_cast<QWidget *>(m_form), static_cast<QWidget *>(m_taken)}) bl->addWidget(w);
    bl->addWidget(m_steps, 1);
    auto *ra = new QScrollArea;
    ra->setWidgetResizable(true);
    ra->setFrameShape(QFrame::NoFrame);
    ra->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ra->setFocusPolicy(Qt::NoFocus);
    ra->setWidget(body);
    rl->addWidget(m_title);
    rl->addWidget(ra, 1);
    rl->addWidget(m_samples);
    rl->addWidget(m_self);
    rl->addWidget(m_add);
    split->addWidget(right);
    split->setStretchFactor(1, 1);
    split->setSizes({180, 780, 340});
    connect(m_search, &QLineEdit::textChanged, this, &RecipePage::build);
    connect(m_cats, &QListWidget::currentRowChanged, this, &RecipePage::build);
    connect(m_form, &Form::changed, this, &RecipePage::preview);
    connect(m_add, &QPushButton::clicked, this, [this] { addRecipe(m_id, m_samples->isVisibleTo(this) && m_samples->isChecked(), m_form->values(), m_self->isVisibleTo(this) && m_self->isChecked()); });
    if (!m_all.isEmpty()) choose(m_all.first()->id);
}

void RecipePage::showEvent(QShowEvent *e) {
    QWidget::showEvent(e);
    fill();
}

// Hundreds of cards take a moment, and whoever never looks here needn't wait for them.
void RecipePage::fill() {
    if (!m_cards.isEmpty()) return;
    m_grid->setUpdatesEnabled(false);
    for (const Recipe *r : m_all) {
        auto *card = new Card(*r, ::missing(*r));
        card->setChecked(r->id == m_id);
        m_cards.append(card);
        m_lay->addWidget(card);
        connect(card, &QPushButton::clicked, this, [this, id = r->id] { choose(id); });
    }
    build();
    m_grid->setUpdatesEnabled(true);
}

int RecipePage::shownCount() const {
    int n = 0;
    for (const QPushButton *c : m_cards) n += !c->isHidden();
    return n;
}

void RecipePage::build() {
    const QString cat = m_cats->currentItem() ? m_cats->currentItem()->data(Qt::UserRole).toString() : QString();
    const QStringList words = m_search->text().toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    int n = 0;
    for (int i = 0; i < m_cards.size(); ++i) {
        const Recipe &r = *m_all[i];
        const QString hay = (r.name + QLatin1Char(' ') + r.text + QLatin1Char(' ') + r.cat + QLatin1Char(' ') + r.needs.join(QLatin1Char(' ')) + QLatin1Char(' ') + r.games.join(QLatin1Char(' ')) + QLatin1Char(' ') + r.tip).toLower();
        bool ok = cat.isEmpty() || r.cat == cat || !words.isEmpty();
        for (const QString &w : words) ok &= hay.contains(w);
        m_cards[i]->setVisible(ok);
        n += ok;
    }
    m_none->setVisible(!n && !m_cards.isEmpty());
    m_lay->invalidate();
    m_grid->updateGeometry();
}

void RecipePage::choose(const QString &id) {
    Motion::Change turn(m_title->parentWidget(), !m_id.isEmpty() && id != m_id);  // another one's details, in their place
    m_id = id;
    for (int i = 0; i < m_all.size(); ++i) {
        const Recipe &r = *m_all[i];
        if (i < m_cards.size()) m_cards[i]->setChecked(r.id == id);
        if (r.id != id) continue;
        m_title->setText(r.name);
        m_text->setText(r.tip.isEmpty() ? r.text : r.text + QStringLiteral("\n\n") + r.tip);
        const QStringList gone = ::missing(r);
        m_needs->setText(r.needs.isEmpty() ? QStringLiteral("Needs nothing else.") : gone.isEmpty() ? QStringLiteral("Uses %1.").arg(r.needs.join(QStringLiteral(", "))) : QStringLiteral("Uses %1. Not on this PC: %2.").arg(r.needs.join(QStringLiteral(", ")), gone.join(QStringLiteral(", "))));
        m_needs->setStyleSheet(gone.isEmpty() ? QString() : QStringLiteral("color: %1;").arg(Theme::ERROR_.name()));
        m_needs->setVisible(m_side == QLatin1String("auto"));
        m_rules->setText(r.rules == QLatin1String("alone") ? QStringLiteral("For playing alone: it plays for you, which online games forbid.") : r.rules == QLatin1String("online") ? QStringLiteral("Online, look at the game's rules first: many forbid this.") : QString());
        m_rules->setVisible(!r.rules.isEmpty());
        m_rules->setStyleSheet(QStringLiteral("color: %1;").arg(Theme::ACCENT_2.name()));
        m_def = Def();
        m_def.id = r.id;
        m_def.params = r.params;
        m_form->setDef(&m_def, readyDefaults(r));
        m_form->setVisible(!r.params.isEmpty());
        m_samples->setVisible(r.samples);
        m_self->setChecked(false);
        preview();
    }
    turn.play(Motion::Way::Fade);
}

QString RecipePage::taken(const QString &keys) const {
    const Keys::Combo want = Keys::Combo::parse(keys);
    if (!want.valid()) return {};
    for (const Macro &m : std::as_const(m_c->lib->macros))
        if (m.on)
            for (const Trigger &t : m.triggers)
                if (t.on && t.kind == QLatin1String("hotkey") && Keys::Combo::parse(t.p.value("keys").toString()).toString() == want.toString()) return m.name;
    return {};
}

// What it does with what is set now.
void RecipePage::preview() {
    const Recipe *r = readyById(m_id);
    if (!r) return;
    const Macro m = readyMacro(*r, m_form->values());
    m_steps->clear();
    const QVector<int> depth = depths(m.actions);
    for (int k = 0; k < m.actions.size(); ++k) {
        const Action &a = m.actions[k];
        const Def *d = actionDefs().find(a.type);
        if (!d || a.type == QLatin1String("flow.end")) continue;
        const QString s = actionDefs().summary(a.type, a.p, m_c->lib);
        auto *it = new QListWidgetItem(Theme::icon(d->icon, 13, Theme::category(d->cat)), QString(depth.value(k) * 3, QLatin1Char(' ')) + (s.startsWith(d->name) || d->block != Block::None ? s : d->name + QStringLiteral(": ") + s));
        it->setToolTip(s);
        if (a.type == QLatin1String("flow.step")) {
            QFont f = m_steps->font();
            f.setBold(true);
            it->setFont(f);
        }
        m_steps->addItem(it);
    }
    QStringList self, used;
    for (const Trigger &t : m.triggers) {
        if (startsItself(t)) self << triggerDefs().summary(t.kind, t.p, m_c->lib);
        else if (t.kind == QLatin1String("hotkey"))
{
            const QString keys = t.p.value("keys").toString(), n = taken(keys);
            if (!n.isEmpty()) used << QStringLiteral("%1 already starts “%2”: choose another key, or it stays switched off here.").arg(keys, n);
            else if (typedWith(keys) && m.constraints.isEmpty()) used << QStringLiteral("%1 is a key you also write or click with. Choose the game it's for, or another key; until then it stays switched off.").arg(keys);
        }
    }
    m_self->setVisible(!self.isEmpty());
    m_self->setText(QStringLiteral("Starts by itself: %1").arg(self.join(QStringLiteral("; "))));
    m_taken->setText(used.join(QLatin1Char('\n')));
    m_taken->setVisible(!used.isEmpty());
    m_taken->setStyleSheet(QStringLiteral("color: %1;").arg(Theme::ACCENT_2.name()));
}

bool RecipePage::addRecipe(const QString &id, bool withSamples, const QJsonObject &values, bool self) {
    const Recipe *r = readyById(id);
    if (!r) return false;
    if (withSamples && r->samples && Samples::make(Samples::folder()) < 0) QMessageBox::warning(this, QStringLiteral("Keyrondo"), QStringLiteral("The sample files can't be written to %1.").arg(Samples::folder()));
    Macro m = readyMacro(*r, values, self);
    m.id = newId();
    m.name = m_c->lib->uniqueName(r->name);
    m.folder = r->cat;
    m.created = QDateTime::currentSecsSinceEpoch();
    for (Trigger &t : m.triggers)
        if (t.kind == QLatin1String("hotkey") && (!taken(t.p.value("keys").toString()).isEmpty() || (m.constraints.isEmpty() && typedWith(t.p.value("keys").toString())))) t.on = false;
    m_c->lib->macros.append(m);
    m_c->lib->touch();
    emit openFlow(m.id);
    return true;
}

// ============================================================================================== ScriptPage
namespace {
struct Template {
    const char *lang, *name, *code;
    bool background;
};
const Template TEMPLATES[] = {
    {"ahk2", "Hotkeys and hotstrings", "#Requires AutoHotkey v2\n#SingleInstance Force\n\n; Ctrl+Alt+D types today's date\n^!d::SendText(FormatTime(, \"yyyy-MM-dd\"))\n\n; an abbreviation\n::mfg::Kind regards\n\n; Ctrl+Alt+Space keeps the window in front on top\n^!Space:: {\n    WinSetAlwaysOnTop(-1, \"A\")\n    on := WinGetExStyle(\"A\") & 0x8\n    ToolTip(on ? \"On top\" : \"Not on top any more\")\n    SetTimer(() => ToolTip(), -1200)\n}\n", true},
    {"ahk2", "Caps Lock as a second Ctrl", "#Requires AutoHotkey v2\n#SingleInstance Force\nSetCapsLockState(\"AlwaysOff\")\n\nCapsLock & c::Send(\"^c\")\nCapsLock & v::Send(\"^v\")\nCapsLock & x::Send(\"^x\")\nCapsLock & z::Send(\"^z\")\nCapsLock & a::Send(\"^a\")\nCapsLock & s::Send(\"^s\")\n\n; the arrows under the fingers\nCapsLock & h::Send(\"{Left}\")\nCapsLock & j::Send(\"{Down}\")\nCapsLock & k::Send(\"{Up}\")\nCapsLock & l::Send(\"{Right}\")\n", true},
    {"ahk2", "Volume with the wheel on the taskbar", "#Requires AutoHotkey v2\n#SingleInstance Force\n\n#HotIf MouseIsOver(\"ahk_class Shell_TrayWnd\")\nWheelUp::Send(\"{Volume_Up}\")\nWheelDown::Send(\"{Volume_Down}\")\nMButton::Send(\"{Volume_Mute}\")\n#HotIf\n\nMouseIsOver(title) {\n    MouseGetPos(, , &win)\n    return WinExist(title \" ahk_id \" win)\n}\n", true},
    {"ahk2", "Windows into the corners", "#Requires AutoHotkey v2\n#SingleInstance Force\n\n; Win+Alt with the numbers of the keypad puts the window in front there\n#!Numpad7::Put(0, 0, 0.5, 0.5)\n#!Numpad9::Put(0.5, 0, 0.5, 0.5)\n#!Numpad1::Put(0, 0.5, 0.5, 0.5)\n#!Numpad3::Put(0.5, 0.5, 0.5, 0.5)\n#!Numpad4::Put(0, 0, 0.5, 1)\n#!Numpad6::Put(0.5, 0, 0.5, 1)\n#!Numpad5::Put(0.15, 0.1, 0.7, 0.8)\n\nPut(x, y, w, h) {\n    MonitorGetWorkArea(, &l, &t, &r, &b)\n    WinRestore(\"A\")\n    WinMove(l + x * (r - l), t + y * (b - t), w * (r - l), h * (b - t), \"A\")\n}\n", true},
    {"ahk2", "Ask and give back", "; Given to a flow with “Run a saved script”: its variables are here as well\nbox := InputBox(\"Which customer?\", \"Keyrondo\")\nif (box.Result != \"OK\")\n    ExitApp(1)\nGive(\"customer\", box.Value)\nOut(\"Chosen: \" box.Value)\n", false},
    {"powershell", "Report of the drives", "Get-CimInstance Win32_LogicalDisk -Filter 'DriveType=3' |\n    Select-Object DeviceID,\n        @{n='SizeGB';e={[math]::Round($_.Size / 1GB)}},\n        @{n='FreeGB';e={[math]::Round($_.FreeSpace / 1GB)}} |\n    ConvertTo-Json\n", false},
    {"powershell", "Files that were changed today", "$folder = [Environment]::GetFolderPath('MyDocuments')\nGet-ChildItem $folder -Recurse -File -ErrorAction SilentlyContinue |\n    Where-Object LastWriteTime -gt (Get-Date).Date |\n    Sort-Object LastWriteTime -Descending |\n    Select-Object Name, LastWriteTime, DirectoryName |\n    Format-Table -AutoSize\n", false},
    {"powershell", "Installed programs", "$keys = 'HKLM:\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\*', 'HKLM:\\Software\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\*', 'HKCU:\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\*'\nGet-ItemProperty $keys -ErrorAction SilentlyContinue |\n    Where-Object DisplayName |\n    Sort-Object DisplayName -Unique |\n    Select-Object DisplayName, DisplayVersion, Publisher |\n    Format-Table -AutoSize\n", false},
    {"python", "Statistics of a CSV file", "import csv, statistics, sys, pathlib\n\npath = sys.argv[1] if len(sys.argv) > 1 else str(pathlib.Path.home() / 'Documents' / 'Keyrondo samples' / 'orders.csv')\nwith open(path, encoding='utf-8-sig', newline='') as f:\n    rows = list(csv.DictReader(f))\nOut(len(rows), 'rows,', ', '.join(rows[0]))\nfor name in rows[0]:\n    try:\n        values = [float(r[name]) for r in rows]\n    except ValueError:\n        continue\n    Out(f'{name}: {min(values):g} to {max(values):g}, mean {statistics.mean(values):.2f}')\n", false},
    {"python", "Rename by a pattern", "import pathlib, re, sys\n\nfolder = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path.home() / 'Downloads'\nfor f in sorted(folder.glob('*.*')):\n    new = re.sub(r'\\s+', '_', f.name.lower())\n    if new != f.name:\n        Out(f.name, '->', new)\n        # f.rename(f.with_name(new))      # take the # away once it looks right\n", false},
    {"batch", "Network check", "ipconfig | findstr /i \"IPv4 Gateway\"\nping -n 2 1.1.1.1\nnslookup example.com\n", false},
    {"vbs", "Word without showing it", "Set word = CreateObject(\"Word.Application\")\nword.Visible = False\nOut \"Word \" & word.Version\nword.Quit\n", false},
    {"js", "Excel without showing it", "var excel = new ActiveXObject('Excel.Application');\nOut('Excel ' + excel.Version);\nexcel.Quit();\n", false},
};
}  // namespace

ScriptPage::ScriptPage(FormContext *c, QWidget *parent) : QWidget(parent), m_c(c) {
    auto *lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    auto *split = new QSplitter(Qt::Horizontal);
    lay->addWidget(split);
    auto *side = new QWidget;
    side->setObjectName(QStringLiteral("browserSide"));
    side->setAttribute(Qt::WA_StyledBackground);
    auto *sl = new QVBoxLayout(side);
    sl->setContentsMargins(8, 10, 8, 8);
    sl->setSpacing(8);
    auto *imp = Theme::iconButton(QStringLiteral("import"), QStringLiteral("Import scripts…"));
    auto *add = newButton(QStringLiteral("New script"), QStringLiteral("New script"));
    sl->addWidget(sideHeading(QStringLiteral("Scripts"), nullptr, {imp, add}));
    m_search = new QLineEdit;
    m_search->setPlaceholderText(QStringLiteral("Search scripts"));
    m_search->setClearButtonEnabled(true);
    sl->addWidget(m_search);
    m_list = new QListWidget;
    m_list->setStyleSheet(QStringLiteral("background: transparent;"));
    m_list->setAccessibleName(QStringLiteral("Scripts"));
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    sl->addWidget(m_list, 1);
    split->addWidget(side);

    auto *right = new QWidget;
    auto *rl = new QVBoxLayout(right);
    rl->setContentsMargins(10, 8, 10, 0);
    rl->setSpacing(6);
    m_empty = new QWidget;
    auto *el = new QVBoxLayout(m_empty);
    el->addStretch(1);
    auto *ei = new QLabel(Theme::glyph(QStringLiteral("terminal")));
    ei->setObjectName(QStringLiteral("emptyIcon"));
    ei->setFont(Theme::iconFont(32));
    ei->setAlignment(Qt::AlignCenter);
    el->addWidget(ei);
    auto *et = new QLabel(QStringLiteral("Scripts"));
    et->setObjectName(QStringLiteral("welcomeTitle"));
    et->setAlignment(Qt::AlignCenter);
    auto *ed = Theme::dim(QStringLiteral("AutoHotkey, PowerShell, Python, batch, VBScript and JavaScript in one place: write, run and stop them here, let them stay on in the background, or use them in flows with the flow's variables."), true);
    ed->setAlignment(Qt::AlignCenter);
    ed->setFixedWidth(560);
    auto *eb = new QPushButton(QStringLiteral("New script"));
    eb->setObjectName(QStringLiteral("welcomeButton"));
    eb->setProperty("accent", true);
    // centred between stretches rather than by alignment, so that the lines it wraps into are given the height they need
    const auto centred = [](QWidget *x) {
        auto *r = new QHBoxLayout;
        r->addStretch(1);
        r->addWidget(x);
        r->addStretch(1);
        return r;
    };
    el->addWidget(et);
    el->addLayout(centred(ed));
    el->addSpacing(14);
    el->addWidget(eb, 0, Qt::AlignCenter);
    auto *es = Theme::dim({}, true);
    QStringList have, gone;
    for (const auto &l : Scripts::langs()) (l.program.isEmpty() ? gone : have) << l.name;
    es->setText(QStringLiteral("On this PC: %1%2").arg(have.join(QStringLiteral(", ")), gone.isEmpty() ? QString() : QStringLiteral("\nNot installed: ") + gone.join(QStringLiteral(", "))));
    es->setAlignment(Qt::AlignCenter);
    es->setFixedWidth(560);
    el->addSpacing(10);
    el->addLayout(centred(es));
    el->addStretch(2);
    rl->addWidget(m_empty, 1);

    m_editor = new QWidget;
    auto *v = new QVBoxLayout(m_editor);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);
    auto *head = new QHBoxLayout;
    m_name = new QLineEdit;
    m_name->setObjectName(QStringLiteral("macroName"));
    m_name->setPlaceholderText(QStringLiteral("Name"));
    m_lang = new QComboBox;
    m_lang->setAccessibleName(QStringLiteral("Language"));
    for (const auto &l : Scripts::langs()) m_lang->addItem(l.program.isEmpty() ? l.name + QStringLiteral(" (not installed)") : l.name, l.id);
    m_state = Theme::dim({});
    m_run = new QPushButton(QStringLiteral("Run"));
    m_run->setProperty("accent", true);
    m_run->setToolTip(QStringLiteral("Run it (F5)"));
    head->addWidget(m_name, 1);
    head->addWidget(m_state);
    head->addWidget(m_lang);
    head->addWidget(m_run);
    v->addLayout(head);
    auto *opts = new QHBoxLayout;
    m_bg = new QCheckBox(QStringLiteral("Stays on"));
    m_bg->setToolTip(QStringLiteral("A script with hotkeys of its own: it runs until it's stopped. It ends with Keyrondo, with the emergency stop, and while a blocked game runs"));
    m_start = new QCheckBox(QStringLiteral("Start with Keyrondo"));
    m_args = new QLineEdit;
    m_args->setPlaceholderText(QStringLiteral("Arguments, for trying it out"));
    auto *flow = new QPushButton(QStringLiteral("Make a flow of it"));
    flow->setObjectName(QStringLiteral("linkButton"));
    opts->addWidget(m_bg);
    opts->addWidget(m_start);
    opts->addWidget(m_args, 1);
    opts->addWidget(flow);
    v->addLayout(opts);
    auto *down = new QSplitter(Qt::Vertical);
    m_code = new CodeEdit;
    m_code->setAccessibleName(QStringLiteral("Script"));
    down->addWidget(m_code);
    auto *lower = new QWidget;
    auto *ll = new QVBoxLayout(lower);
    ll->setContentsMargins(0, 0, 0, 0);
    ll->setSpacing(4);
    m_hint = Theme::dim({}, true);
    ll->addWidget(m_hint);
    m_out = new QPlainTextEdit;
    m_out->setReadOnly(true);
    m_out->setMaximumBlockCount(5000);
    m_out->setFont(mono());
    m_out->setPlaceholderText(QStringLiteral("What it writes appears here"));
    m_out->setAccessibleName(QStringLiteral("Output"));
    auto *clear = Theme::iconButton(QStringLiteral("delete"), QStringLiteral("Clear"), 13);
    m_out->setPlaceholderText(QStringLiteral("What the script writes shows here"));
    ll->addWidget(titled(QStringLiteral("Output"), m_out, {clear}), 1);
    m_note = new QPlainTextEdit;
    m_note->setPlaceholderText(QStringLiteral("Notes"));
    m_note->setFixedHeight(46);
    ll->addWidget(m_note);
    down->addWidget(lower);
    down->setStretchFactor(0, 1);
    down->setSizes({420, 240});
    v->addWidget(down, 1);
    rl->addWidget(m_editor, 1);
    split->addWidget(right);
    split->setStretchFactor(1, 1);
    split->setSizes({250, 900});

    connect(add, &QPushButton::clicked, this, &ScriptPage::newMenu);
    connect(eb, &QPushButton::clicked, this, &ScriptPage::newMenu);
    connect(imp, &QAbstractButton::clicked, this, [this] { importFiles(); });
    connect(m_search, &QLineEdit::textChanged, this, &ScriptPage::refresh);
    connect(clear, &QToolButton::clicked, m_out, &QPlainTextEdit::clear);
    connect(m_list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *i) {
        if (!m_busy && i) open(i->data(Qt::UserRole).toString());
    });
    connect(m_list, &QWidget::customContextMenuRequested, this, [this](const QPoint &p) {
        QListWidgetItem *i = m_list->itemAt(p);
        QMenu m;
        if (i) {
            const QString id = i->data(Qt::UserRole).toString();
            m.addAction(QStringLiteral("Duplicate"), this, [this, id] {
                if (const Script *s = m_c->lib->script(id)) add_(*s);
            });
            m.addAction(QStringLiteral("Export…"), this, [this, id] {
                const Script *s = m_c->lib->script(id);
                if (!s) return;
                const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Export"), ExprLib::safeName(s->name) + QLatin1Char('.') + Scripts::lang(s->lang).ext);
                QSaveFile x(f);
                if (!f.isEmpty() && x.open(QIODevice::WriteOnly)) x.write((s->lang.startsWith(QLatin1String("ahk")) ? QByteArray("\xEF\xBB\xBF") : QByteArray()) + s->code.toUtf8()), x.commit();
            });
            m.addSeparator();
            m.addAction(QStringLiteral("Delete…"), this, [this, id] {
                const Script *s = m_c->lib->script(id);
                if (!s || QMessageBox::question(this, QStringLiteral("Delete"), QStringLiteral("Delete “%1”? This can't be undone.").arg(s->name)) != QMessageBox::Yes) return;
                m_c->engine->stopScript(id);
                m_c->lib->scripts.removeIf([&](const Script &y) { return y.id == id; });
                if (m_id == id) m_id.clear();
                m_c->lib->touch();
                refresh();
            });
        } else {
            m.addAction(QStringLiteral("New script"), this, &ScriptPage::newMenu);
            m.addAction(QStringLiteral("Import…"), this, [this] { importFiles(); });
        }
        m.exec(m_list->viewport()->mapToGlobal(p));
    });
    const auto edit = [this](const std::function<void(Script &)> &f) {
        if (m_busy) return;
        if (Script *s = current()) {
            f(*s);
            m_c->lib->touch();
        }
    };
    connect(m_name, &QLineEdit::textEdited, this, [this, edit](const QString &t) {
        edit([&](Script &s) { s.name = t; });
        if (m_list->currentItem()) m_list->currentItem()->setText(t);
    });
    connect(m_lang, &QComboBox::currentIndexChanged, this, [this, edit] {
        edit([&](Script &s) { s.lang = m_lang->currentData().toString(); });
        m_code->setLang(m_lang->currentData().toString());
        m_hint->setText(Scripts::hint(m_lang->currentData().toString()));
        state();
    });
    connect(m_code, &QPlainTextEdit::textChanged, this, [this, edit] { edit([&](Script &s) { s.code = m_code->toPlainText(); }); });
    connect(m_note, &QPlainTextEdit::textChanged, this, [this, edit] { edit([&](Script &s) { s.note = m_note->toPlainText(); }); });
    connect(m_bg, &QCheckBox::toggled, this, [this, edit](bool on) {
        edit([&](Script &s) { s.background = on; });
        m_start->setVisible(on);
        m_args->setVisible(!on);
        state();
    });
    connect(m_start, &QCheckBox::toggled, this, [edit](bool on) { edit([&](Script &s) { s.atStart = on; }); });
    connect(m_run, &QPushButton::clicked, this, &ScriptPage::run);
    connect(flow, &QPushButton::clicked, this, [this] {
        const Script *s = current();
        if (!s) return;
        Macro m;
        m.id = newId();
        m.side = QStringLiteral("auto");
        m.name = m_c->lib->uniqueName(s->name);
        m.actions = s->background ? Actions{makeAction(QStringLiteral("sc.host"), {{"script", s->id}})} : Actions{makeAction(QStringLiteral("sc.saved"), {{"script", s->id}})};
        m.created = QDateTime::currentSecsSinceEpoch();
        m_c->lib->macros.append(m);
        m_c->lib->touch();
        emit openFlow(m.id);
    });
    connect(c->engine, &Engine::scriptsChanged, this, [this] {
        refresh();
        state();
    });
    connect(c->engine, &Engine::scriptEnded, this, [this](const QString &id, int code, const QString &out) {
        if (id != m_id) return;
        said(out + QStringLiteral("\n[ended with %1]\n").arg(code));
    });
    refresh();
    load();
}

ScriptPage::~ScriptPage() {
    if (m_go) *m_go = false;
    if (m_thread.joinable()) m_thread.join();
}

void ScriptPage::add_(const Script &s) { add(s.lang, s.name, s.code, s.background); }

Script *ScriptPage::current() { return m_c->lib->script(m_id); }

void ScriptPage::newMenu() {
    QMenu menu;
    for (const auto &l : Scripts::langs()) {
        if (l.program.isEmpty()) continue;
        QMenu *m = menu.addMenu(l.name);
        m->addAction(QStringLiteral("Empty"), this, [this, l] { add(l.id, QStringLiteral("Script"), l.id == QLatin1String("ahk2") ? QStringLiteral("#Requires AutoHotkey v2\n\n") : QString()); });
        m->addSeparator();
        for (const Template &t : TEMPLATES)
            if (l.id == QLatin1String(t.lang)) m->addAction(QString::fromUtf8(t.name), this, [this, &t] { add(QString::fromLatin1(t.lang), QString::fromUtf8(t.name), QString::fromUtf8(t.code), t.background); });
    }
    menu.exec(QCursor::pos());
}

QString ScriptPage::add(const QString &lang, const QString &name, const QString &code, bool background) {
    Script s;
    s.id = newId();
    s.lang = lang;
    s.code = code;
    s.background = background;
    QStringList used;
    for (const Script &x : m_c->lib->scripts) used << x.name.toLower();
    s.name = name;
    for (int i = 2; used.contains(s.name.toLower()); ++i) s.name = QStringLiteral("%1 %2").arg(name).arg(i);
    m_c->lib->scripts.append(s);
    m_c->lib->touch();
    refresh();
    open(s.id);
    return s.id;
}

void ScriptPage::importFiles(QStringList files) {
    if (files.isEmpty()) files = QFileDialog::getOpenFileNames(this, QStringLiteral("Import scripts"), {}, QStringLiteral("Scripts (*.ahk *.ps1 *.py *.cmd *.bat *.vbs *.js *.mjs);;All files (*)"));
    QString last;
    for (const QString &f : std::as_const(files)) {
        QFile x(f);
        if (!x.open(QIODevice::ReadOnly)) continue;
        const QByteArray b = x.read(8 << 20);
        QString t;
        if (const auto enc = QStringConverter::encodingForData(b)) t = QStringDecoder(*enc)(b);
        else {
            QStringDecoder u(QStringDecoder::Utf8);
            t = u(b);
            if (u.hasError()) t = QString::fromLocal8Bit(b);
        }
        t.remove(QChar(0xFEFF)).replace(QLatin1String("\r\n"), QLatin1String("\n"));
        const QString lang = Scripts::guess(t, f);
        // one with hotkeys stays on
        static const QRegularExpression hot(QStringLiteral("^[^;\\s\"][^\"\\n]*::|^\\s*Persistent\\b|#Persistent"), QRegularExpression::MultilineOption);
        last = add(lang, QFileInfo(f).completeBaseName(), t, lang.startsWith(QLatin1String("ahk")) && hot.match(t).hasMatch());
    }
    if (!last.isEmpty()) open(last);
}

void ScriptPage::refresh() {
    m_busy = true;
    const QString want = m_id;
    m_list->clear();
    const QStringList words = m_search->text().toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QStringList on = m_c->engine->runningScripts();
    QVector<const Script *> all;
    for (const Script &s : std::as_const(m_c->lib->scripts)) all.append(&s);
    std::sort(all.begin(), all.end(), [](const Script *a, const Script *b) { return a->name.compare(b->name, Qt::CaseInsensitive) < 0; });
    for (const Script *s : std::as_const(all)) {
        bool ok = true;
        for (const QString &w : words) ok &= (s->name + QLatin1Char(' ') + s->code + QLatin1Char(' ') + Scripts::lang(s->lang).name).toLower().contains(w);
        if (!ok) continue;
        auto *i = new QListWidgetItem(Theme::icon(on.contains(s->id) ? QStringLiteral("play") : QStringLiteral("terminal"), 13, on.contains(s->id) ? Theme::PLAYHEAD : Theme::ACCENT), s->name);
        i->setData(Qt::UserRole, s->id);
        i->setToolTip(Scripts::lang(s->lang).name + (s->note.isEmpty() ? QString() : QStringLiteral("\n") + s->note));
        m_list->addItem(i);
        if (s->id == want) m_list->setCurrentItem(i);
    }
    m_busy = false;
    m_empty->setVisible(!current());
    m_editor->setVisible(current());
    state();
}

void ScriptPage::open(const QString &id) {
    m_id = id;
    load();
    m_busy = true;
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->data(Qt::UserRole).toString() == id) m_list->setCurrentRow(i);
    m_busy = false;
}

void ScriptPage::load() {
    const Script *s = current();
    m_empty->setVisible(!s);
    m_editor->setVisible(s);
    if (!s) return;
    m_busy = true;
    m_name->setText(s->name);
    m_lang->setCurrentIndex(qMax(0, m_lang->findData(s->lang)));
    m_code->setPlainText(s->code);
    m_code->setLang(s->lang);
    m_note->setPlainText(s->note);
    m_bg->setChecked(s->background);
    m_start->setChecked(s->atStart);
    m_start->setVisible(s->background);
    m_args->setVisible(!s->background);
    m_hint->setText(Scripts::hint(s->lang));
    m_out->clear();
    m_busy = false;
    state();
}

void ScriptPage::state() {
    const Script *s = current();
    if (!s) return;
    const bool on = s->background ? m_c->engine->scriptRunning(s->id) : m_go != nullptr;
    const auto l = Scripts::lang(s->lang);
    m_run->setText(on ? QStringLiteral("Stop") : s->background ? QStringLiteral("Start") : QStringLiteral("Run"));
    m_run->setEnabled(on || !l.program.isEmpty());
    m_state->setText(l.program.isEmpty() ? QStringLiteral("%1 isn't installed").arg(l.name) : on ? QStringLiteral("running") : QString());
    m_state->setStyleSheet(l.program.isEmpty() ? QStringLiteral("color: %1;").arg(Theme::ERROR_.name()) : QString());
}

void ScriptPage::said(const QString &t) {
    m_out->moveCursor(QTextCursor::End);
    m_out->insertPlainText(t);
    m_out->verticalScrollBar()->setValue(m_out->verticalScrollBar()->maximum());
}

void ScriptPage::run() {
    const Script *s = current();
    if (!s) return;
    if (s->background) {
        if (m_c->engine->scriptRunning(s->id)) return m_c->engine->stopScript(s->id);
        m_c->engine->rebuild();  // as it is now
        if (const QString err = m_c->engine->startScript(s->id); !err.isEmpty()) said(err + QLatin1Char('\n'));
        else said(QStringLiteral("[started]\n"));
        return;
    }
    if (m_go) {
        *m_go = false;
        return;
    }
    if (m_c->engine->blocked()) return said(QStringLiteral("Not while %1 runs.\n").arg(m_c->engine->blockedBy()));
    if (m_thread.joinable()) m_thread.join();
    m_out->clear();
    m_code->mark(0);
    m_go = std::make_shared<std::atomic<bool>>(true);
    const QStringList args = QProcess::splitCommand(m_args->text());
    m_thread = std::thread([this, go = m_go, lang = s->lang, code = s->code, args] {
        const auto r = Scripts::run(lang, code, {}, args, {}, 0, [go] { return go->load(); }, [this](const QString &t) { QMetaObject::invokeMethod(this, [this, t] { said(t); }, Qt::QueuedConnection); });
        QMetaObject::invokeMethod(this, [this, r] {
            m_go.reset();
            QStringList given;
            for (auto i = r.vars.begin(); i != r.vars.end(); ++i) given << QStringLiteral("%1 = %2").arg(i.key(), Expr::toStr(i.value()));
            if (!given.isEmpty()) said(QStringLiteral("\n[gives back: %1]").arg(given.join(QStringLiteral(", "))));
            said(r.error.isEmpty() ? QStringLiteral("\n[ended with %1]\n").arg(r.code) : QStringLiteral("\n[%1]\n").arg(r.error));
            static const QRegularExpression line(QStringLiteral("(?:[Ll]ine |script:|script\\()(\\d+)"));
            if (r.code)
                if (const auto m = line.match(r.out); m.hasMatch()) m_code->mark(m.captured(1).toInt());
            state();
        }, Qt::QueuedConnection);
    });
    state();
}

// ================================================================================================ DataPage
DataPage::DataPage(FormContext *c, QWidget *parent) : QWidget(parent), m_c(c) {
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    m_tabs = new QTabBar;
    m_tabs->setObjectName(QStringLiteral("innerTabs"));
    m_tabs->setProperty("rule", true);
    m_tabs->setAttribute(Qt::WA_StyledBackground);
    m_tabs->setDrawBase(false);
    m_tabs->setExpanding(false);
    m_tabs->addTab(QStringLiteral("Variables"));
    m_tabs->addTab(QStringLiteral("Passwords"));
    m_tabs->addTab(QStringLiteral("Work lists"));
    lay->addWidget(m_tabs);
    m_stack = new QStackedWidget;
    lay->addWidget(m_stack, 1);
    connect(m_tabs, &QTabBar::currentChanged, this, [this](int i) {
        m_stack->setCurrentIndex(i);
        refresh();
    });
    const auto page = [&](const QString &text, QWidget *body, const QList<QPushButton *> &buttons) {
        auto *w = new QWidget;
        auto *l = new QVBoxLayout(w);
        l->setContentsMargins(18, 12, 18, 12);
        l->setSpacing(10);
        l->addWidget(Theme::dim(text, true));
        l->addWidget(body, 1);
        auto *h = new QHBoxLayout;
        for (QPushButton *b : buttons) h->addWidget(b);
        h->addStretch(1);
        l->addLayout(h);
        m_stack->addWidget(w);
    };
    // ---- variables
    m_vars = tree({QStringLiteral("Variable"), QStringLiteral("Kind"), QStringLiteral("Value")});
    m_vars->header()->setStretchLastSection(true);
    emptyHint(m_vars, QStringLiteral("No global variables yet"));
    auto *va = new QPushButton(QStringLiteral("New variable")), *ve = new QPushButton(QStringLiteral("Change…")), *vl = new QPushButton(QStringLiteral("Look at it")), *vd = new QPushButton(QStringLiteral("Delete"));
    page(QStringLiteral("Global variables are kept between runs and can be used in every flow and macro: {name}. For settings that several flows share, and for what one flow hands to the next."), m_vars, {va, ve, vl, vd});
    const auto name = [this] { return m_vars->currentItem() ? m_vars->currentItem()->text(0) : QString(); };
    connect(va, &QPushButton::clicked, this, [this] { editVariable({}); });
    connect(ve, &QPushButton::clicked, this, [this, name] {
        if (!name().isEmpty()) editVariable(name());
    });
    connect(vl, &QPushButton::clicked, this, [this, name] {
        if (!name().isEmpty()) look(name(), m_c->engine->globals().value(name()), window());
    });
    connect(vd, &QPushButton::clicked, this, [this, name] {
        if (name().isEmpty()) return;
        m_c->engine->deleteGlobal(name());
        refresh();
    });
    connect(m_vars, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *i) { look(i->text(0), m_c->engine->globals().value(i->text(0)), window()); });
    // ---- passwords
    m_vault = tree({QStringLiteral("Password"), QStringLiteral("User name")});
    m_vault->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    emptyHint(m_vault, QStringLiteral("No passwords kept yet"));
    auto *pa = new QPushButton(QStringLiteral("New password")), *pe = new QPushButton(QStringLiteral("Change…")), *pd = new QPushButton(QStringLiteral("Delete…"));
    page(QStringLiteral("Kept in the Windows Credential Manager, for your Windows user only. Flows use them by name: the password itself is never in a flow, in a file, in the log or among the variables."), m_vault, {pa, pe, pd});
    const auto entry = [this] { return m_vault->currentItem() ? m_vault->currentItem()->text(0) : QString(); };
    connect(pa, &QPushButton::clicked, this, [this] { editPassword({}); });
    connect(pe, &QPushButton::clicked, this, [this, entry] {
        if (!entry().isEmpty()) editPassword(entry());
    });
    connect(m_vault, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *i) { editPassword(i->text(0)); });
    connect(pd, &QPushButton::clicked, this, [this, entry] {
        if (entry().isEmpty() || QMessageBox::question(this, QStringLiteral("Delete"), QStringLiteral("Delete the password “%1”? This can't be undone.").arg(entry())) != QMessageBox::Yes) return;
        Vault::remove(entry());
        refresh();
    });
    // ---- work lists
    auto *ws = new QSplitter(Qt::Horizontal);
    m_lists = new QListWidget;
    m_lists->setAccessibleName(QStringLiteral("Work lists"));
    m_work = new TableView;
    ws->addWidget(m_lists);
    auto *wr = new QWidget;
    auto *wl = new QVBoxLayout(wr);
    wl->setContentsMargins(0, 0, 0, 0);
    m_workText = Theme::dim({});
    wl->addWidget(m_workText);
    wl->addWidget(m_work, 1);
    ws->addWidget(wr);
    ws->setStretchFactor(1, 1);
    ws->setSizes({220, 800});
    auto *wt = new QPushButton(QStringLiteral("Failed ones again")), *wc = new QPushButton(QStringLiteral("Remove what's done")), *wa = new QPushButton(QStringLiteral("Delete the list…"));
    page(QStringLiteral("What flows still have to do, what is done and what failed. A flow that was stopped goes on where it left off."), ws, {wt, wc, wa});
    const auto list = [this] { return m_lists->currentItem() ? m_lists->currentItem()->text() : QString(); };
    connect(m_lists, &QListWidget::currentTextChanged, this, [this](const QString &n) {
        if (n.isEmpty()) {
            m_work->set({});
            m_workText->clear();
            return;
        }
        const Queue q(m_c->lib->dir(), n);
        m_work->set(q.table());
        m_workText->setText(QStringLiteral("%1 to do, %2 done, %3 failed").arg(q.count(QStringLiteral("new")) + q.count(QStringLiteral("working"))).arg(q.count(QStringLiteral("done"))).arg(q.count(QStringLiteral("failed"))));
    });
    connect(wt, &QPushButton::clicked, this, [this, list] {
        if (!list().isEmpty()) Queue(m_c->lib->dir(), list()).reset(QStringLiteral("failed"));
        refresh();
    });
    connect(wc, &QPushButton::clicked, this, [this, list] {
        if (!list().isEmpty()) Queue(m_c->lib->dir(), list()).clear(QStringLiteral("done"));
        refresh();
    });
    connect(wa, &QPushButton::clicked, this, [this, list] {
        if (list().isEmpty() || QMessageBox::question(this, QStringLiteral("Delete"), QStringLiteral("Delete the work list “%1”? This can't be undone.").arg(list())) != QMessageBox::Yes) return;
        Queue::erase(m_c->lib->dir(), list());
        refresh();
    });
    auto *timer = new QTimer(this);
    timer->setInterval(1500);
    connect(timer, &QTimer::timeout, this, [this] {
        if (isVisible() && m_tabs->currentIndex() != 1 && !m_c->engine->runs().isEmpty()) refresh();
    });
    timer->start();
}

void DataPage::refresh() {
    const QString v = m_vars->currentItem() ? m_vars->currentItem()->text(0) : QString();
    m_vars->clear();
    const QVariantMap g = m_c->engine->globals();
    for (auto i = g.begin(); i != g.end(); ++i) {
        auto *x = new QTreeWidgetItem(m_vars, {i.key(), kindOf(i.value()), brief(i.value(), 300)});
        x->setForeground(1, Theme::TEXT_DIM);
        if (i.key() == v) m_vars->setCurrentItem(x);
    }
    for (int c = 0; c < 2; ++c) m_vars->resizeColumnToContents(c);
    if (m_tabs->currentIndex() == 1) {
        m_vault->clear();
        for (const Vault::Entry &e : Vault::list()) new QTreeWidgetItem(m_vault, {e.name, e.user});
    }
    if (m_tabs->currentIndex() == 2) {
        const QString was = m_lists->currentItem() ? m_lists->currentItem()->text() : QString();
        const QSignalBlocker b(m_lists);
        m_lists->clear();
        m_lists->addItems(Queue::names(m_c->lib->dir()));
        const auto same = m_lists->findItems(was, Qt::MatchExactly);
        m_lists->setCurrentRow(same.isEmpty() ? 0 : m_lists->row(same.first()));
        emit m_lists->currentTextChanged(m_lists->currentItem() ? m_lists->currentItem()->text() : QString());
    }
}

void DataPage::editVariable(const QString &name) {
    QDialog d(this);
    d.setWindowTitle(name.isEmpty() ? QStringLiteral("New variable") : name);
    d.resize(520, 320);
    auto *f = new QFormLayout(&d);
    auto *n = new QLineEdit(name);
    n->setEnabled(name.isEmpty());
    const QVariant old = m_c->engine->globals().value(name);
    const bool json = old.typeId() == QMetaType::QVariantList || old.typeId() == QMetaType::QVariantMap || old.typeId() == qMetaTypeId<Table>();
    auto *t = new QPlainTextEdit(json ? ExprLib::jsonText(old, true) : Expr::toStr(old));
    t->setFont(mono());
    auto *k = new QComboBox;
    k->addItem(QStringLiteral("Text"), 0);
    k->addItem(QStringLiteral("Number"), 1);
    k->addItem(QStringLiteral("True or false"), 2);
    k->addItem(QStringLiteral("List, record or table (JSON)"), 3);
    k->setCurrentIndex(json ? 3 : old.typeId() == QMetaType::Double ? 1 : old.typeId() == QMetaType::Bool ? 2 : 0);
    f->addRow(QStringLiteral("Name"), n);
    f->addRow(QStringLiteral("Kind"), k);
    f->addRow(QStringLiteral("Value"), t);
    auto *bad = new QLabel;
    bad->setProperty("error", true);
    f->addRow(bad);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    f->addRow(b);
    connect(b, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    connect(b, &QDialogButtonBox::accepted, &d, [&] {
        const QString nm = n->text().trimmed().toLower();
        static const QRegularExpression ok(QStringLiteral("^[\\p{L}_]\\w*$"));
        if (!ok.match(nm).hasMatch()) return bad->setText(QStringLiteral("A name has letters, digits and _"));
        const QString s = t->toPlainText();
        QVariant v = s;
        if (k->currentIndex() == 1) {
            bool good = false;
            v = s.trimmed().toDouble(&good);
            if (!good) return bad->setText(QStringLiteral("That isn't a number"));
        } else if (k->currentIndex() == 2) v = Expr::truthy(s.trimmed().compare(QLatin1String("false"), Qt::CaseInsensitive) == 0 ? QVariant(false) : QVariant(s));
        else if (k->currentIndex() == 3) {
            QJsonParseError e;
            const QJsonDocument j = QJsonDocument::fromJson(s.toUtf8(), &e);
            if (e.error != QJsonParseError::NoError) return bad->setText(QStringLiteral("JSON: ") + e.errorString());
            v = ExprLib::fromJson(j.isArray() ? QJsonValue(j.array()) : QJsonValue(j.object()));
        }
        m_c->engine->setGlobal(nm, v);
        d.accept();
    });
    d.exec();
    refresh();
}

void DataPage::editPassword(const QString &name) {
    Vault::Entry e;
    if (!name.isEmpty()) Vault::get(name, &e);
    QDialog d(this);
    d.setWindowTitle(name.isEmpty() ? QStringLiteral("New password") : name);
    d.setMinimumWidth(420);
    auto *f = new QFormLayout(&d);
    auto *n = new QLineEdit(name), *u = new QLineEdit(e.user), *p = new QLineEdit;
    n->setEnabled(name.isEmpty());
    n->setPlaceholderText(QStringLiteral("What flows call it, such as “portal”"));
    p->setEchoMode(QLineEdit::Password);
    p->setPlaceholderText(name.isEmpty() ? QString() : QStringLiteral("Empty: stays as it is"));
    f->addRow(QStringLiteral("Name"), n);
    f->addRow(QStringLiteral("User name"), u);
    f->addRow(QStringLiteral("Password"), p);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    f->addRow(b);
    connect(b, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    connect(b, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    if (d.exec() != QDialog::Accepted || n->text().trimmed().isEmpty()) return;
    QString err;
    if (!Vault::set({n->text().trimmed(), u->text().trimmed(), p->text().isEmpty() ? e.secret : p->text()}, &err)) QMessageBox::warning(this, QStringLiteral("Keyrondo"), err);
    refresh();
}

// ================================================================================================ RunsPage
// The steps of a run, one under the other, as long as they took.
class StepBars : public QWidget {
public:
    StepBars() { setMinimumHeight(40); }
    void set(const Past &p) {
        m_p = p;
        setMinimumHeight(qMax(40, int(p.steps.size()) * 26 + 8));
        update();
    }
    QSize sizeHint() const override { return {300, minimumHeight()}; }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (m_p.steps.isEmpty()) {
            p.setPen(Theme::TEXT_DIM);
            p.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWordWrap, QStringLiteral("No steps. “Step” actions name the parts of a flow, and then their times are shown here."));
            return;
        }
        const double all = qMax(0.001, m_p.seconds);
        const double lw = qMin(200.0, width() * 0.4), bw = width() - lw - 76;
        for (int i = 0; i < m_p.steps.size(); ++i) {
            const double from = m_p.steps[i].second, to = i + 1 < m_p.steps.size() ? m_p.steps[i + 1].second : m_p.seconds;
            const QRectF r(0, 4 + i * 26, width(), 22);
            p.setPen(Theme::TEXT);
            p.drawText(QRectF(0, r.top(), lw - 8, r.height()), Qt::AlignVCenter, fontMetrics().elidedText(m_p.steps[i].first, Qt::ElideRight, int(lw - 8)));
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::FIELD);
            p.drawRoundedRect(QRectF(lw, r.top() + 5, bw, 12), 3, 3);
            const bool last = i + 1 == m_p.steps.size() && m_p.result == QLatin1String("failed");
            p.setBrush(last ? Theme::ERROR_ : Theme::ACCENT);
            p.drawRoundedRect(QRectF(lw + bw * qBound(0.0, from / all, 1.0), r.top() + 5, qMax(3.0, bw * qBound(0.0, (to - from) / all, 1.0)), 12), 3, 3);
            p.setPen(Theme::TEXT_DIM);
            p.drawText(QRectF(lw + bw + 6, r.top(), 70, r.height()), Qt::AlignVCenter, QStringLiteral("%1 s").arg(to - from, 0, 'f', to - from < 10 ? 2 : 0));
        }
    }

private:
    Past m_p;
};

RunsPage::RunsPage(FormContext *c, QWidget *parent) : QWidget(parent), m_c(c) {
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(18, 12, 18, 12);
    lay->setSpacing(10);
    auto *top = new QHBoxLayout;
    top->setSpacing(10);
    static const char *names[] = {"Runs", "Went well", "Failed", "Time, on average"};
    for (int i = 0; i < 4; ++i) {
        auto *card = new QFrame;
        card->setProperty("panel", true);
        auto *l = new QVBoxLayout(card);
        l->setContentsMargins(14, 8, 14, 8);
        l->setSpacing(0);
        m_stats[i] = new QLabel;
        Theme::type(m_stats[i], Theme::Type::Title);
        l->addWidget(Theme::dim(QString::fromLatin1(names[i])));
        l->addWidget(m_stats[i]);
        top->addWidget(card, 1);
    }
    lay->addLayout(top);
    auto *bar = new QHBoxLayout;
    m_flow = new QComboBox;
    m_flow->setAccessibleName(QStringLiteral("Flow"));
    m_flow->setMinimumWidth(240);
    m_result = new QComboBox;
    m_result->setAccessibleName(QStringLiteral("Result"));
    m_result->addItem(QStringLiteral("Every result"), QString());
    m_result->addItem(QStringLiteral("Done"), QStringLiteral("done"));
    m_result->addItem(QStringLiteral("Failed"), QStringLiteral("failed"));
    m_result->addItem(QStringLiteral("Stopped"), QStringLiteral("stopped"));
    auto *ex = new QPushButton(QStringLiteral("Export…")), *cl = new QPushButton(QStringLiteral("Clear…"));
    bar->addWidget(m_flow);
    bar->addWidget(m_result);
    bar->addStretch(1);
    bar->addWidget(ex);
    bar->addWidget(cl);
    lay->addLayout(bar);
    auto *split = new QSplitter(Qt::Horizontal);
    m_list = tree({QStringLiteral("When"), QStringLiteral("Flow"), QStringLiteral("Result"), QStringLiteral("Took"), QStringLiteral("Started by")});
    m_list->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    emptyHint(m_list, QStringLiteral("No runs to show. A flow's runs show here once it has run"));
    split->addWidget(m_list);
    auto *area = new QScrollArea;
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    m_detail = new QWidget;
    m_detail->setObjectName(QStringLiteral("scrollBody"));
    auto *dl = new QVBoxLayout(m_detail);
    dl->setContentsMargins(14, 0, 4, 0);
    dl->setSpacing(10);
    m_title = new QLabel;
    m_title->setObjectName(QStringLiteral("browserTitle"));
    m_title->setWordWrap(true);
    m_error = new QLabel;
    m_error->setWordWrap(true);
    m_error->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_error->setProperty("error", true);
    m_steps = new StepBars;
    m_pic = new QLabel;
    auto *go = new QPushButton(QStringLiteral("Open the flow")), *again = new QPushButton(QStringLiteral("Run it again")), *pic = new QPushButton(QStringLiteral("Picture…"));
    pic->setObjectName(QStringLiteral("linkButton"));
    auto *bl = new QHBoxLayout;
    bl->addWidget(go);
    bl->addWidget(again);
    bl->addStretch(1);
    dl->addWidget(m_title);
    dl->addWidget(m_error);
    dl->addWidget(m_steps);
    dl->addWidget(m_pic);
    dl->addWidget(pic, 0, Qt::AlignLeft);
    dl->addLayout(bl);
    dl->addStretch(1);
    area->setWidget(m_detail);
    split->addWidget(area);
    split->setStretchFactor(0, 1);
    split->setSizes({700, 420});
    lay->addWidget(split, 1);
    pic->setVisible(false);
    connect(pic, &QPushButton::clicked, this, [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(m_picFile)); });
    connect(m_flow, &QComboBox::currentIndexChanged, this, &RunsPage::refresh);
    connect(m_result, &QComboBox::currentIndexChanged, this, &RunsPage::refresh);
    connect(m_list, &QTreeWidget::itemSelectionChanged, this, [this, pic] {
        details();
        pic->setVisible(!m_picFile.isEmpty());
    });
    const auto chosen = [this]() -> const Past * {
        const int i = m_list->currentItem() ? m_list->currentItem()->data(0, Qt::UserRole).toInt() : -1;
        return i >= 0 && i < m_now.size() ? &m_now[i] : nullptr;
    };
    connect(go, &QPushButton::clicked, this, [this, chosen] {
        if (const Past *p = chosen()) emit openFlow(p->macroId);
    });
    connect(again, &QPushButton::clicked, this, [this, chosen] {
        const Past *p = chosen();
        if (!p) return;
        Engine::Opts o;
        o.source = QStringLiteral("run again");
        m_c->engine->startMacro(p->macroId, o);
    });
    connect(ex, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Export"), QStringLiteral("runs.csv"), QStringLiteral("CSV (*.csv)"));
        if (f.isEmpty()) return;
        Table t;
        t.cols = {QStringLiteral("When"), QStringLiteral("Flow"), QStringLiteral("Result"), QStringLiteral("Seconds"), QStringLiteral("Started by"), QStringLiteral("Error"), QStringLiteral("Where"), QStringLiteral("Failed rows")};
        for (const Past &p : std::as_const(m_now)) t.rows.append({p.at.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")), p.name, p.result, p.seconds, p.source, p.error, p.failedAt, double(p.failedRows)});
        QSaveFile x(f);
        if (x.open(QIODevice::WriteOnly)) x.write("\xEF\xBB\xBF" + t.toCsv().toUtf8()), x.commit();
    });
    connect(cl, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, QStringLiteral("Clear"), QStringLiteral("Delete the history of all runs, with its pictures? This can't be undone.")) != QMessageBox::Yes) return;
        m_c->engine->history().clear();
        refresh();
    });
    connect(c->engine, &Engine::historyChanged, this, [this] {
        if (isVisible()) refresh();
    }, Qt::QueuedConnection);
}

void RunsPage::showFlow(const QString &id) {
    refresh();
    m_flow->setCurrentIndex(qMax(0, m_flow->findData(id)));
}

void RunsPage::refresh() {
    const QString flow = m_flow->currentData().toString(), result = m_result->currentData().toString();
    const QVector<Past> all = m_c->engine->history().list();
    {
        const QSignalBlocker b(m_flow);
        m_flow->clear();
        m_flow->addItem(QStringLiteral("Every flow"), QString());
        QStringList seen;
        for (const Past &p : all)
            if (!seen.contains(p.macroId)) {
                seen << p.macroId;
                m_flow->addItem(p.name, p.macroId);
            }
        m_flow->setCurrentIndex(qMax(0, m_flow->findData(flow)));
    }
    m_now.clear();
    for (const Past &p : all)
        if ((flow.isEmpty() || p.macroId == flow) && (result.isEmpty() || p.result == result)) m_now.append(p);
    int ok = 0, bad = 0;
    double secs = 0;
    for (const Past &p : std::as_const(m_now)) {
        ok += p.result == QLatin1String("done");
        bad += p.result == QLatin1String("failed");
        secs += p.seconds;
    }
    m_stats[0]->setText(QString::number(m_now.size()));
    m_stats[1]->setText(m_now.isEmpty() ? QStringLiteral("–") : QStringLiteral("%1 %").arg(qRound(100.0 * ok / double(m_now.size()))));
    m_stats[2]->setText(QString::number(bad));
    m_stats[3]->setText(m_now.isEmpty() ? QStringLiteral("–") : secs / double(m_now.size()) < 60 ? QStringLiteral("%1 s").arg(secs / double(m_now.size()), 0, 'f', 1) : QStringLiteral("%1 min").arg(secs / double(m_now.size()) / 60, 0, 'f', 1));
    const QSignalBlocker b(m_list);
    const QString was = m_list->currentItem() ? m_list->currentItem()->text(0) + m_list->currentItem()->text(1) : QString();
    m_list->clear();
    QTreeWidgetItem *cur = nullptr;
    for (int i = 0; i < m_now.size() && i < 1000; ++i) {
        const Past &p = m_now[i];
        const QString res = p.result == QLatin1String("done") ? (p.failedRows ? QStringLiteral("done, %1 items failed").arg(p.failedRows) : QStringLiteral("done")) : p.result;
        auto *x = new QTreeWidgetItem(m_list, {p.at.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")), p.name, res, QStringLiteral("%1 s").arg(p.seconds, 0, 'f', 1), p.source});
        x->setData(0, Qt::UserRole, i);
        x->setIcon(2, Theme::icon(p.result == QLatin1String("failed") ? QStringLiteral("close") : p.result == QLatin1String("stopped") ? QStringLiteral("stop") : QStringLiteral("check"), 12, p.result == QLatin1String("failed") ? Theme::ERROR_ : p.result == QLatin1String("stopped") ? Theme::TEXT_DIM : Theme::GOOD));
        x->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
        x->setForeground(4, Theme::TEXT_DIM);
        if (x->text(0) + x->text(1) == was) cur = x;
    }
    for (const int c : {0, 2, 3, 4}) m_list->resizeColumnToContents(c);
    if (!cur && m_list->topLevelItemCount()) cur = m_list->topLevelItem(0);
    if (cur) m_list->setCurrentItem(cur);
    details();
}

void RunsPage::details() {
    const int i = m_list->currentItem() ? m_list->currentItem()->data(0, Qt::UserRole).toInt() : -1;
    const bool any = i >= 0 && i < m_now.size();
    m_detail->setEnabled(any);
    m_picFile.clear();
    if (!any) {
        m_title->setText(QStringLiteral("Nothing has run yet"));
        m_error->hide();
        m_steps->hide();
        m_pic->hide();
        return;
    }
    const Past &p = m_now[i];
    m_title->setText(p.name);
    QString e = p.error;
    if (!p.failedAt.isEmpty()) e += QStringLiteral("\n\nAt: ") + p.failedAt;
    if (p.failedRows) e += QStringLiteral("%1%2 items of a loop failed").arg(e.isEmpty() ? QString() : QStringLiteral("\n")).arg(p.failedRows);
    m_error->setText(e);
    m_error->setVisible(!e.isEmpty());
    m_steps->show();
    m_steps->set(p);
    const QPixmap pm(p.picture);
    m_pic->setVisible(!pm.isNull());
    if (!pm.isNull()) {
        m_pic->setPixmap(pm.scaled(QSize(380, 240), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        m_picFile = p.picture;
    }
}
