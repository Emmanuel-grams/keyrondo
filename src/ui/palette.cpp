#include "ui/palette.h"

#include <QAbstractListModel>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPainter>
#include <QScreen>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

#include "ui/access.h"
#include "ui/theme.h"

int fuzzyScore(const QString &query, const QString &text, QVector<int> *hits) {
    if (hits) hits->clear();
    const QString q = query.simplified();
    if (q.isEmpty()) return 1;
    // each word of the query on its own, in any order: "macro new" finds "New macro"
    const QStringList words = q.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    int total = 0;
    QVector<int> all;
    for (const QString &w : words) {
        int best = 0;
        QVector<int> bestHits;
        // every place the word's first letter is could be the start; the best one counts
        for (int start = 0; start < text.size(); ++start) {
            if (text[start].toLower() != w[0].toLower()) continue;
            int score = 0, at = start, run = 0;
            QVector<int> h;
            bool ok = true;
            for (int k = 0; k < w.size(); ++k) {
                while (at < text.size() && text[at].toLower() != w[k].toLower()) ++at, run = 0;
                if (at >= text.size()) {
                    ok = false;
                    break;
                }
                const bool wordStart = at == 0 || !text[at - 1].isLetterOrNumber() || (text[at].isUpper() && text[at - 1].isLower());
                score += 1 + (wordStart ? 8 : 0) + run * 4;
                ++run;
                h << at++;
            }
            if (!ok) break;   // later starts can't find it either
            score -= start / 4;                              // earlier is better
            if (h.size() == w.size() && h.last() - h.first() + 1 == w.size()) score += 10;  // all of it together
            if (score > best) best = score, bestHits = h;
        }
        if (!best) return 0;
        total += best;
        all += bestHits;
    }
    if (text.startsWith(q, Qt::CaseInsensitive)) total += 30;
    if (hits) *hits = all;
    return qMax(1, total);
}

class PaletteModel : public QAbstractListModel {
public:
    using QAbstractListModel::QAbstractListModel;
    QVector<const PaletteItem *> items;
    QString filter;
    int rowCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : int(items.size()); }
    QVariant data(const QModelIndex &i, int role) const override {
        if (!i.isValid() || i.row() >= items.size()) return {};
        const PaletteItem &it = *items[i.row()];
        if (role == Qt::DisplayRole) return it.title;
        if (role == Qt::AccessibleTextRole) return it.title + (it.detail.isEmpty() ? QString() : QStringLiteral(", ") + it.detail) + (it.keys.isEmpty() ? QString() : QStringLiteral(", ") + it.keys);
        return {};
    }
    void set(const QVector<const PaletteItem *> &v, const QString &f) {
        beginResetModel();
        items = v;
        filter = f;
        endResetModel();
    }
};

namespace {
constexpr int ROW = 36;

// "Ctrl+Shift+R" as small rounded caps, right-aligned in r; how wide they were
int caps(QPainter *p, const QRect &r, const QString &keys, bool draw) {
    const QFont f = Theme::font(Theme::Type::Caption);
    const QFontMetrics fm(f);
    const QStringList parts = keys.split(QLatin1Char('+'), Qt::SkipEmptyParts);
    int w = 0;
    for (const QString &k : parts) w += fm.horizontalAdvance(k) + 12 + 4;
    w = qMax(0, w - 4);
    if (!draw) return w;
    p->save();
    p->setFont(f);
    p->setRenderHint(QPainter::Antialiasing);
    int x = r.right() - w;
    const int h = fm.height() + 4;
    for (const QString &k : parts) {
        const int kw = fm.horizontalAdvance(k) + 12;
        const QRectF c(x + 0.5, r.center().y() - h / 2 + 0.5, kw, h);
        p->setPen(Theme::high() ? Theme::TEXT : Theme::BORDER);
        p->setBrush(Theme::PANEL_2);
        p->drawRoundedRect(c, 4, 4);
        p->setPen(Theme::TEXT_DIM);
        p->drawText(c, Qt::AlignCenter, k);
        x += kw + 4;
    }
    p->restore();
    return w;
}

class Rows : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override { return {200, ROW}; }
    void paint(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &i) const override {
        const auto *m = static_cast<const PaletteModel *>(i.model());
        const PaletteItem &it = *m->items[i.row()];
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRect r = o.rect.adjusted(6, 1, -6, -1);
        const bool sel = o.state & QStyle::State_Selected;
        if (sel || (o.state & QStyle::State_MouseOver)) {
            p->setPen(Theme::high() && sel ? QPen(Theme::ACCENT, 2) : Qt::NoPen);
            p->setBrush(sel ? Theme::accentSoft() : Theme::hover());
            p->drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), Theme::R_CONTROL, Theme::R_CONTROL);
        }
        if (sel) {  // the mark of the chosen row, as in the lists
            p->setPen(Qt::NoPen);
            p->setBrush(Theme::ACCENT);
            p->drawRoundedRect(QRectF(r.left() + 1, r.center().y() - 7, 3, 14), 1.5, 1.5);
        }
        int x = r.left() + 12;
        if (!it.icon.isNull()) {
            it.icon.paint(p, QRect(x, r.center().y() - 8, 16, 16), Qt::AlignCenter, QIcon::Normal, sel ? QIcon::On : QIcon::Off);
            x += 28;
        }
        int right = r.right() - 10;
        if (!it.keys.isEmpty()) right -= caps(p, QRect(r.left(), r.top(), right - r.left(), r.height()), it.keys, true) + 14;
        QVector<int> hit;
        const bool inTitle = fuzzyScore(m->filter, it.title, &hit) > 0 && !m->filter.trimmed().isEmpty();
        const QFont body = Theme::font(Theme::Type::Body);
        p->setFont(body);
        const QFontMetrics fm(body);
        const QString title = fm.elidedText(it.title, Qt::ElideRight, qMax(40, right - x));
        // the letters that fit what was typed, in the accent
        QString run;
        bool runOn = false;
        const auto flush = [&] {
            if (run.isEmpty()) return;
            QFont f = body;
            if (runOn) f.setWeight(QFont::DemiBold);
            p->setFont(f);
            p->setPen(runOn ? Theme::ACCENT : Theme::TEXT);
            p->drawText(QRect(x, r.top(), 2000, r.height()), Qt::AlignVCenter | Qt::AlignLeft, run);
            x += QFontMetrics(f).horizontalAdvance(run);
            run.clear();
        };
        for (int c = 0; c < title.size(); ++c) {
            const bool on = inTitle && hit.contains(c);
            if (on != runOn) flush(), runOn = on;
            run += title[c];
        }
        flush();
        if (!it.detail.isEmpty() && right - x > 50) {
            const QFont cap = Theme::font(Theme::Type::Caption);
            p->setFont(cap);
            p->setPen(Theme::TEXT_3);
            p->drawText(QRect(x + 10, r.top(), right - x - 10, r.height()), Qt::AlignVCenter, QFontMetrics(cap).elidedText(it.detail, Qt::ElideRight, right - x - 10));
        }
        p->restore();
    }
};
}  // namespace

CommandPalette::CommandPalette(QWidget *window, const Source &source) : FloatFrame(window, Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint), m_source(source) {
    setObjectName(QStringLiteral("popup"));
    setAttribute(Qt::WA_TranslucentBackground);
    setAccessibleName(QStringLiteral("Find anything"));
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(1, 1, 1, 6);
    v->setSpacing(0);
    auto *top = new QHBoxLayout;
    top->setContentsMargins(16, 8, 12, 8);
    top->setSpacing(10);
    auto *icon = new QLabel;
    icon->setPixmap(Theme::icon(QStringLiteral("search"), 16).pixmap(16, 16));
    top->addWidget(icon);
    m_field = new QLineEdit;
    m_field->setObjectName(QStringLiteral("paletteField"));
    m_field->setPlaceholderText(QStringLiteral("Find a command, page, tool, macro or flow"));
    m_field->setAccessibleName(QStringLiteral("Find anything"));
    QFont f = Theme::font(Theme::Type::Subtitle);
    f.setWeight(QFont::Normal);
    m_field->setFont(f);
    top->addWidget(m_field, 1);
    v->addLayout(top);
    auto *line = new QFrame;
    line->setObjectName(QStringLiteral("hline"));
    line->setFixedHeight(1);
    line->setStyleSheet(QStringLiteral("background: %1;").arg(Theme::LINE.name()));
    v->addWidget(line);
    v->addSpacing(6);
    m_model = new PaletteModel(this);
    m_list = new QListView;
    m_list->setObjectName(QStringLiteral("palette"));
    m_list->setModel(m_model);
    m_list->setItemDelegate(new Rows(m_list));
    m_list->setUniformItemSizes(true);
    m_list->setFocusPolicy(Qt::NoFocus);
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setMouseTracking(true);
    m_list->setAccessibleName(QStringLiteral("What fits"));
    v->addWidget(m_list);
    m_none = Theme::label(QStringLiteral("Nothing fits"), Theme::Type::Body, true);
    m_none->setAlignment(Qt::AlignCenter);
    m_none->setFixedHeight(70);
    v->addWidget(m_none);
    m_hint = Theme::label(QStringLiteral("↑↓ to choose    Enter to go    Esc to close"), Theme::Type::Caption, true);
    m_hint->setContentsMargins(16, 6, 16, 2);
    m_hint->setStyleSheet(QStringLiteral("color: %1;").arg(Theme::TEXT_3.name()));
    v->addWidget(m_hint);
    m_field->installEventFilter(this);
    m_list->viewport()->installEventFilter(this);
    connect(m_field, &QLineEdit::textChanged, this, &CommandPalette::refresh);
    connect(m_list, &QListView::clicked, this, [this](const QModelIndex &i) {
        m_list->setCurrentIndex(i);
        accept();
    });
    connect(m_list->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex &i) {
        if (i.isValid() && isVisible()) Access::announce(m_field, i.data(Qt::AccessibleTextRole).toString());
    });
}

void CommandPalette::open(const QString &initial) {
    m_all = m_source();
    {
        const QSignalBlocker b(m_field);
        m_field->setText(initial);
    }
    QWidget *w = parentWidget()->window();
    const int width = qBound(320, w->width() - 80, 640);
    setFixedWidth(width);
    refresh();
    const QPoint at = w->mapToGlobal(QPoint((w->width() - width) / 2, qMin(64, w->height() / 6)));
    const QScreen *s = QGuiApplication::screenAt(at);
    const QRect room = s ? s->availableGeometry() : QRect(at, QSize(width, 600));
    move(qBound(room.left(), at.x(), room.right() - width), qBound(room.top(), at.y(), room.bottom() - height()));
    show();
    raise();
    if (!testAttribute(Qt::WA_DontShowOnScreen)) activateWindow();  // pictures of it (tests) change nothing on the screen
    m_field->setFocus();
}

void CommandPalette::hideEvent(QHideEvent *e) {
    FloatFrame::hideEvent(e);
    QTimer::singleShot(0, this, [this] {
        if (!isVisible()) {  // what it holds may point at what's gone by the next time
            m_model->set({}, {});
            m_all.clear();
        }
    });
}

void CommandPalette::refresh() {
    const QString filter = m_field->text();
    struct Hit {
        int score;
        int i;
    };
    QVector<Hit> order;
    for (int i = 0; i < m_all.size(); ++i) {
        const PaletteItem &it = m_all[i];
        const QString id = it.id.isEmpty() ? it.title + QLatin1Char('|') + it.detail : it.id;
        const int used = int(m_recent.indexOf(id));
        if (filter.trimmed().isEmpty()) {
            // nothing typed: what was used last, then the commands, then the rest
            order.append({(used >= 0 ? 10000 - used : 0) + it.boost * 10, i});
            continue;
        }
        int s = fuzzyScore(filter, it.title);
        if (!s) s = fuzzyScore(filter, it.detail) / 3;
        if (!s) continue;
        order.append({s + it.boost + (used >= 0 ? 20 - qMin(19, used) : 0), i});
    }
    std::stable_sort(order.begin(), order.end(), [](const Hit &a, const Hit &b) { return a.score > b.score; });
    QVector<const PaletteItem *> out;
    for (const Hit &h : order) {
        out << &m_all[h.i];
        if (out.size() >= 300) break;
    }
    m_model->set(out, filter);
    const int rows = qMin<int>(11, int(out.size()));
    m_list->setVisible(rows > 0);
    m_list->setFixedHeight(qMax(1, rows) * ROW + 2);
    m_none->setVisible(rows == 0);
    if (rows) m_list->setCurrentIndex(m_model->index(0));
    m_list->scrollToTop();
    adjustSize();
}

int CommandPalette::shownCount() const { return m_model->rowCount(); }
QString CommandPalette::titleAt(int r) const { return r >= 0 && r < m_model->items.size() ? m_model->items[r]->title : QString(); }
QString CommandPalette::detailAt(int r) const { return r >= 0 && r < m_model->items.size() ? m_model->items[r]->detail : QString(); }

void CommandPalette::accept() {
    const int r = m_list->currentIndex().row();
    if (r < 0 || r >= m_model->items.size()) return;
    const PaletteItem &it = *m_model->items[r];
    const QString id = it.id.isEmpty() ? it.title + QLatin1Char('|') + it.detail : it.id;
    m_recent.removeAll(id);
    m_recent.prepend(id);
    while (m_recent.size() > 12) m_recent.removeLast();
    emit used(id);
    const auto f = it.act;
    hide();
    if (f) QTimer::singleShot(0, parentWidget(), f);
}

bool CommandPalette::eventFilter(QObject *o, QEvent *e) {
    if (o == m_field && e->type() == QEvent::KeyPress) {
        auto *k = static_cast<QKeyEvent *>(e);
        const int n = m_model->rowCount(), r = m_list->currentIndex().row();
        const auto go = [&](int to) {
            if (n) m_list->setCurrentIndex(m_model->index(qBound(0, to, n - 1)));
            return true;
        };
        switch (k->key()) {
        case Qt::Key_Down: return n && go(r + 1 >= n ? 0 : r + 1);
        case Qt::Key_Up: return n && go(r - 1 < 0 ? n - 1 : r - 1);
        case Qt::Key_PageDown: return go(r + 10);
        case Qt::Key_PageUp: return go(r - 10);
        case Qt::Key_Return:
        case Qt::Key_Enter: accept(); return true;
        case Qt::Key_Escape: hide(); return true;
        default: break;
        }
    }
    return FloatFrame::eventFilter(o, e);
}
