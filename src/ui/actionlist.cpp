#include "ui/actionlist.h"

#include <QClipboard>
#include <QDrag>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QMimeData>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>

#include "core/defs.h"
#include "ui/theme.h"

static const char *MIME = "application/x-eg-actions";

// ------------------------------------------------------------------------------------------------ Document
class SetActions : public QUndoCommand {
public:
    SetActions(Document *d, const QString &what, const Actions &before, const Actions &after, const QSet<quint32> &sel, int merge)
        : QUndoCommand(what), m_d(d), m_before(before), m_after(after), m_sel(sel), m_merge(merge) {}
    void undo() override { m_d->set(m_before, {}, m_unit ? &m_playBefore : nullptr); }
    void redo() override { m_d->set(m_after, m_sel, m_unit ? &m_playAfter : nullptr); }
    void setUnit(const Playback &before, const Playback &after) { m_unit = true, m_playBefore = before, m_playAfter = after; }
    int id() const override { return m_merge; }
    bool mergeWith(const QUndoCommand *o) override {
        const auto *x = static_cast<const SetActions *>(o);
        m_after = x->m_after;
        m_sel = x->m_sel;
        return true;
    }

private:
    Document *m_d;
    Actions m_before, m_after;
    QSet<quint32> m_sel;
    int m_merge;
    bool m_unit = false;   // the unit of time changed as well
    Playback m_playBefore, m_playAfter;
};

Document::Document(Library *lib, QObject *parent) : QObject(parent), m_lib(lib) { m_undo.setUndoLimit(300); }

void Document::open(const QString &id) {
    m_id = id;
    const Macro *m = macro();
    m_actions = m ? m->actions : Actions();
    m_undo.clear();
    emit opened();
    emit changed({});
}

void Document::set(const Actions &a, const QSet<quint32> &select, const Playback *unit) {
    m_actions = a;
    if (Macro *m = macro()) {
        m->actions = a;
        if (unit) {
            m->play.frames = unit->frames;
            m->play.fpsLive = unit->fpsLive;
            m->play.gapMin = unit->gapMin;
            m->play.gapMax = unit->gapMax;
        }
        m_lib->touch();
    }
    m_quiet = unit;
    emit changed(select);
    m_quiet = false;
    if (unit) emit unitChanged();
}

void Document::setFrames(bool on) {
    const Macro *m = macro();
    if (!m || m->play.frames == on) return;
    Actions a = m_actions;
    Frames::convert(a, on, m->play.fps);
    Playback p = m->play;
    p.frames = on;
    if (on && !p.fpsOwn && m_lib->liveFrames()) p.fpsLive = true;  // what is most exact, where it can be
    Frames::convert(p, on, p.fps);
    auto *c = new SetActions(this, on ? QStringLiteral("Time in frames") : QStringLiteral("Time in ms"), m_actions, a, {}, -1);
    c->setUnit(m->play, p);
    m_undo.push(c);
}

void Document::apply(const QString &what, const Actions &a, const QSet<quint32> &select, int mergeId) {
    if (macro()) m_undo.push(new SetActions(this, what, m_actions, a, select, mergeId));
}

int Document::rowOf(quint32 uid) const {
    for (int i = 0; i < m_actions.size(); ++i)
        if (m_actions[i].uid == uid) return i;
    return -1;
}

static QSet<quint32> uidsOf(const Actions &a) {
    QSet<quint32> s;
    for (const Action &x : a) s.insert(x.uid);
    return s;
}

Actions Document::withEnd(const QString &type) {
    Actions a{makeAction(type)};
    const Def *d = actionDefs().find(type);
    if (!d || d->block != Block::Open) return a;
    if (type == QLatin1String("flow.try")) a.append(makeAction(QStringLiteral("flow.catch")));
    a.append(Action(QStringLiteral("flow.end")));
    return a;
}

void Document::insert(int row, const Actions &add, const QString &what) {
    Actions a = m_actions;
    row = qBound(0, row, int(a.size()));
    for (int i = 0; i < add.size(); ++i) a.insert(row + i, add[i]);
    // a new block is selected by its first row only, so that the next action goes inside it
    QSet<quint32> sel = uidsOf(add);
    const Def *d = add.isEmpty() ? nullptr : actionDefs().find(add.first().type);
    if (d && d->block == Block::Open && add.size() <= 3) sel = {add.first().uid};
    apply(what, a, sel);
}

QVector<int> Document::whole(const Actions &a, QVector<int> rows) {
    Macro m;
    m.actions = a;
    const Program p = Program::compile(m);
    QSet<int> s(rows.begin(), rows.end());
    for (const int r : std::as_const(rows)) {
        if (r < 0 || r >= a.size()) continue;
        const Def *d = actionDefs().find(a[r].type);
        if (!d) continue;
        int open = d->block == Block::Open ? r : d->block == Block::Close ? p.open[r] : -1;
        if (open < 0) continue;
        s.insert(open);
        for (int k = p.next[open]; k > open && k < a.size(); k = p.next[k]) {  // its Else and End
            s.insert(k);
            if (actionDefs().find(a[k].type)->block == Block::Close) break;
        }
    }
    QVector<int> out(s.begin(), s.end());
    std::sort(out.begin(), out.end());
    return out;
}

void Document::remove(QVector<int> rows) {
    rows = whole(m_actions, rows);
    if (rows.isEmpty()) return;
    Actions a = m_actions;
    for (int i = int(rows.size()) - 1; i >= 0; --i) a.removeAt(rows[i]);
    QSet<quint32> sel;
    const int next = qMin(rows.first(), int(a.size()) - 1);
    if (next >= 0) sel.insert(a[next].uid);
    apply(rows.size() == 1 ? QStringLiteral("Delete action") : QStringLiteral("Delete %1 actions").arg(rows.size()), a, sel);
}

bool Document::move(QVector<int> rows, int to) {
    if (rows.isEmpty()) return false;
    // dragging an If alone takes everything inside along
    Macro m;
    m.actions = m_actions;
    const Program p = Program::compile(m);
    QSet<int> s(rows.begin(), rows.end());
    for (const int r : std::as_const(rows)) {
        const Def *d = actionDefs().find(m_actions[r].type);
        if (d && d->block == Block::Open && p.end[r] > r && !s.contains(p.end[r]))
            for (int k = r; k <= p.end[r]; ++k) s.insert(k);
    }
    rows = QVector<int>(s.begin(), s.end());
    std::sort(rows.begin(), rows.end());
    Actions a = m_actions, moved;
    int at = to;
    for (int i = int(rows.size()) - 1; i >= 0; --i) {
        moved.prepend(a[rows[i]]);
        a.removeAt(rows[i]);
        if (rows[i] < to) --at;
    }
    for (int i = 0; i < moved.size(); ++i) a.insert(at + i, moved[i]);
    if (structureError(m_actions).isEmpty() && !structureError(a).isEmpty()) return false;
    bool same = true;
    for (int i = 0; i < a.size(); ++i) same &= a[i].uid == m_actions[i].uid;
    if (same) return true;
    apply(QStringLiteral("Move"), a, uidsOf(moved));
    return true;
}

void Document::wrap(QVector<int> rows, const QString &type) {
    if (rows.isEmpty()) return;
    Actions a = m_actions;
    const Actions block = withEnd(type);
    const int first = rows.first(), last = rows.last();
    for (int i = int(block.size()) - 1; i >= 1; --i) a.insert(last + 1, block[i]);
    a.insert(first, block.first());
    if (structureError(m_actions).isEmpty() && !structureError(a).isEmpty()) return;
    apply(QStringLiteral("Wrap"), a, {block.first().uid});
}

void Document::toggle(QVector<int> rows) {
    if (rows.isEmpty()) return;
    Actions a = m_actions;
    bool anyOn = false;
    for (const int r : rows) anyOn |= a[r].on;
    QSet<quint32> sel;
    for (const int r : rows) {
        a[r].on = !anyOn;
        sel.insert(a[r].uid);
    }
    apply(anyOn ? QStringLiteral("Turn off") : QStringLiteral("Turn on"), a, sel);
}

void Document::setParams(int row, const QJsonObject &p) {
    if (row < 0 || row >= m_actions.size() || m_actions[row].p == p) return;
    Actions a = m_actions;
    a[row].p = p;
    apply(QStringLiteral("Edit"), a, {a[row].uid}, int(a[row].uid & 0x7fffffff));
}

// ------------------------------------------------------------------------------------------------- model
ActionModel::ActionModel(Document *d) : m_d(d) {}

void ActionModel::reload() {
    beginResetModel();
    m_depth = depths(m_d->actions());
    const Playback p = m_d->play();
    m_inFrames = p.frames && !p.max;
    m_times = m_inFrames ? Frames::times(m_d->actions(), p) : QVector<double>();
    m_error = structureError(m_d->actions(), &m_errorRow);
    endResetModel();
}

QVariant ActionModel::data(const QModelIndex &i, int role) const {
    if (!i.isValid() || i.row() >= m_d->actions().size()) return {};
    const Action &a = m_d->actions()[i.row()];
    if (role == Qt::DisplayRole) return Frames::summary(a, m_d->play(), m_d->library());
    if (role == Qt::AccessibleTextRole) {  // what a screen reader says
        const Def *d = actionDefs().find(a.type);
        const QString sum = Frames::summary(a, m_d->play(), m_d->library());
        QString t = QStringLiteral("%1: %2").arg(i.row() + 1).arg(d ? d->name : a.type);
        if (!sum.isEmpty()) t += QStringLiteral(", ") + sum;
        if (const int f = frameOf(i.row()); f > 0 && a.type != QLatin1String("delay")) t += QStringLiteral(", frame %1").arg(f);
        if (depth(i.row()) > 0) t += QStringLiteral(", level %1").arg(depth(i.row()) + 1);
        if (!a.on) t += QStringLiteral(", off");
        if (a.bp) t += QStringLiteral(", breakpoint");
        if (!a.note.isEmpty()) t += QStringLiteral(", note: ") + a.note;
        if (i.row() == m_errorRow) t += QStringLiteral(", error: ") + m_error;
        return t;
    }
    if (role == Qt::ToolTipRole) {
        QString t = a.note;
        if (i.row() == m_errorRow) t = m_error;
        return t.isEmpty() ? QVariant() : t;
    }
    return {};
}

Qt::ItemFlags ActionModel::flags(const QModelIndex &i) const {
    return i.isValid() ? Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled : Qt::ItemIsDropEnabled | Qt::ItemIsEnabled;
}

// ---------------------------------------------------------------------------------------------- delegate
class ActionDelegate : public QStyledItemDelegate {
public:
    explicit ActionDelegate(ActionList *l) : QStyledItemDelegate(l), m_l(l) {}

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &i) const override {
        const int d = Theme::spacing();
        if (i.row() >= m_l->m_d->actions().size()) return {200, d < 0 ? 25 : d > 0 ? 39 : 31};  // another macro is just being opened
        const Action &a = m_l->m_d->actions()[i.row()];
        if (a.type == QLatin1String("delay")) return {200, d < 0 ? 19 : d > 0 ? 30 : 23};
        if (a.type == QLatin1String("flow.end")) return {200, d < 0 ? 17 : d > 0 ? 25 : 20};
        return {200, d < 0 ? 25 : d > 0 ? 39 : 31};
    }

    void paint(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &i) const override {
        const Action &a = m_l->m_d->actions()[i.row()];
        const Def *d = actionDefs().find(a.type);
        const bool sel = o.state & QStyle::State_Selected, hover = o.state & QStyle::State_MouseOver;
        const bool run = a.uid == m_l->m_running, bad = a.uid == m_l->m_failed || i.row() == m_l->m_model->errorRow();
        const int depth = m_l->m_model->depth(i.row());
        const QColor cat = d ? Theme::category(d->cat) : Theme::ERROR_;
        const bool isDelay = a.type == QLatin1String("delay"), isEnd = a.type == QLatin1String("flow.end"), isSection = a.type == QLatin1String("flow.section");
        const QRect r = o.rect;
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        // ---- background
        QRect row = r.adjusted(4, 1, -6, -1);
        if (run) p->fillRect(row, QColor(255, 77, 61, 40));
        else if (sel) {
            p->setPen(Qt::NoPen);
            p->setBrush(Theme::SELECTED);
            p->drawRoundedRect(row, 4, 4);
        } else if (hover) {
            p->setPen(Qt::NoPen);
            p->setBrush(Theme::PANEL);
            p->drawRoundedRect(row, 4, 4);
        }
        if (run) p->fillRect(QRect(row.left(), row.top(), 3, row.height()), Theme::PLAYHEAD);
        else if (bad) p->fillRect(QRect(row.left(), row.top(), 3, row.height()), Theme::ERROR_);
        // ---- line number / breakpoint
        QFont f(QStringLiteral("Consolas"));
        f.setPixelSize(10);
        p->setFont(f);
        p->setPen(Theme::tone(0x5a, 0x5a, 0x62));
        const QRect gutter(r.left() + 8, r.top(), 30, r.height());
        if (a.bp) {
            p->setBrush(Theme::PLAYHEAD);
            p->setPen(Qt::NoPen);
            p->drawEllipse(QPointF(gutter.center()) + QPointF(4, 0.5), 5, 5);
        } else if (m_l->m_numbers) p->drawText(gutter, Qt::AlignRight | Qt::AlignVCenter, QString::number(i.row() + 1));
        // ---- block guides
        int x = r.left() + 50;
        for (int k = 0; k < depth; ++k) {
            p->fillRect(QRect(x + 7, r.top(), 2, r.height()), QColor(179, 148, 255, 46));
            x += 20;
        }
        p->setOpacity(a.on ? 1.0 : 0.38);
        if (isSection) {
            p->fillRect(QRect(x, r.center().y(), r.right() - x - 10, 1), [] {
                QColor c = Theme::ACCENT;
                c.setAlpha(90);
                return c;
            }());
            QFont s = o.font;
            s.setPixelSize(10);
            s.setBold(true);
            s.setLetterSpacing(QFont::AbsoluteSpacing, 1);
            p->setFont(s);
            const QString t = i.data().toString();
            const int w = QFontMetrics(s).horizontalAdvance(t) + 16;
            p->fillRect(QRect(x, r.top() + 4, w, r.height() - 8), sel ? Theme::SELECTED : Theme::BG);
            p->setPen(Theme::ACCENT);
            p->drawText(QRect(x, r.top(), w, r.height()), Qt::AlignCenter, t);
            p->restore();
            return;
        }
        // ---- icon
        const bool flow = d && d->cat == QLatin1String("Flow");
        if (!isEnd) {
            p->setFont(Theme::iconFont(isDelay ? 11 : 14));
            p->setPen(isDelay ? Theme::tone(0x6a, 0x6a, 0x72) : cat);
            p->drawText(QRect(x, r.top(), 22, r.height()), Qt::AlignCenter, Theme::glyph(d ? d->icon : QStringLiteral("warning")));
        }
        x += 30;
        // ---- name and summary
        QFont nf = o.font;
        nf.setPixelSize(isDelay || isEnd ? 11 : 12);
        const QString sum = i.data().toString();
        int right = r.right() - 14;
        if (const int frame = m_l->m_model->frameOf(i.row()); frame > 0) {  // when it happens
            if (!isDelay && !isEnd) {
                QFont mono(QStringLiteral("Consolas"));
                mono.setPixelSize(11);
                p->setFont(mono);
                p->setPen(Theme::tone(0xc9, 0x8a, 0x66));
                p->drawText(QRect(right - 76, r.top(), 76, r.height()), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("frame %1").arg(frame));
            }
            right -= 84;
        }
        const bool own = flow && a.type != QLatin1String("flow.comment");  // "If …", "Repeat …": the summary says it all
        if (isDelay || isEnd) {
            p->setFont(nf);
            p->setPen(Theme::tone(0x7a, 0x7a, 0x82));
            p->drawText(QRect(x, r.top(), right - x, r.height()), Qt::AlignVCenter, sum);
        } else if (own) {
            nf.setWeight(QFont::DemiBold);
            p->setFont(nf);
            p->setPen(cat);
            p->drawText(QRect(x, r.top(), right - x, r.height()), Qt::AlignVCenter, QFontMetrics(nf).elidedText(sum, Qt::ElideRight, right - x));
        } else if (a.type == QLatin1String("flow.comment")) {
            nf.setItalic(true);
            p->setFont(nf);
            p->setPen(Theme::TEXT_DIM);
            p->drawText(QRect(x, r.top(), right - x, r.height()), Qt::AlignVCenter, QFontMetrics(nf).elidedText(sum, Qt::ElideRight, right - x));
        } else {
            p->setFont(nf);
            p->setPen(Theme::TEXT_DIM);
            const QString name = d ? d->name : a.type;
            const int nw = qMin(150, QFontMetrics(nf).horizontalAdvance(name) + 12);
            p->drawText(QRect(x, r.top(), nw, r.height()), Qt::AlignVCenter, QFontMetrics(nf).elidedText(name, Qt::ElideRight, nw));
            x += qMax(nw, 118);
            nf.setWeight(QFont::DemiBold);
            p->setFont(nf);
            p->setPen(Theme::TEXT);
            const bool key = a.type.startsWith(QLatin1String("key.")) && a.type != QLatin1String("key.lock");
            if (key) {  // drawn as key caps
                const QStringList caps = sum.section(QStringLiteral("  "), 0, 0).split(QLatin1Char('+'), Qt::SkipEmptyParts);
                for (const QString &c : caps) {
                    const int w = qMax(22, QFontMetrics(nf).horizontalAdvance(c) + 12);
                    if (x + w > right) break;
                    const QRectF cap(x, r.center().y() - 9.5, w, 20);
                    p->setPen(QPen(Theme::tone(0x4a, 0x4a, 0x52), 1));
                    p->setBrush(Theme::tone(0x2a, 0x2a, 0x2f));
                    p->drawRoundedRect(cap, 4, 4);
                    p->setPen(Theme::TEXT);
                    p->drawText(cap, Qt::AlignCenter, c);
                    x += w + 4;
                }
                const QString more = sum.section(QStringLiteral("  "), 1);
                p->setPen(Theme::TEXT_DIM);
                p->drawText(QRect(x + 4, r.top(), right - x, r.height()), Qt::AlignVCenter, more);
                x += QFontMetrics(nf).horizontalAdvance(more) + 8;
            } else {
                int tx = x;
                if (a.type.startsWith(QLatin1String("screen.color")) || a.type == QLatin1String("screen.pixel")) {
                    const QColor c(a.p.value("color").toString());
                    if (c.isValid()) {
                        p->fillRect(QRect(tx, r.center().y() - 6, 13, 13), c);
                        tx += 20;
                    }
                }
                const QString e = QFontMetrics(nf).elidedText(sum, Qt::ElideRight, qMax(20, right - tx - (a.note.isEmpty() ? 0 : 120)));
                p->drawText(QRect(tx, r.top(), right - tx, r.height()), Qt::AlignVCenter, e);
                x = tx + QFontMetrics(nf).horizontalAdvance(e) + 10;
            }
        }
        if (!a.note.isEmpty() && right - x > 40) {
            QFont n = o.font;
            n.setPixelSize(11);
            n.setItalic(true);
            p->setFont(n);
            p->setPen(Theme::tone(0x7a, 0x7a, 0x82));
            p->drawText(QRect(x + 8, r.top(), right - x - 8, r.height()), Qt::AlignVCenter | Qt::AlignRight, QFontMetrics(n).elidedText(a.note.simplified(), Qt::ElideRight, right - x - 8));
        }
        p->restore();
    }

private:
    ActionList *m_l;
};

// ------------------------------------------------------------------------------------------------- list
ActionList::ActionList(Document *d, QWidget *parent) : QListView(parent), m_d(d), m_model(new ActionModel(d)) {
    setAccessibleName(QStringLiteral("Actions of the macro"));
    m_model->setParent(this);
    setObjectName(QStringLiteral("actionList"));
    setModel(m_model);
    setItemDelegate(new ActionDelegate(this));
    setSelectionMode(ExtendedSelection);
    setMouseTracking(true);
    setDragEnabled(true);
    setAcceptDrops(true);
    setDropIndicatorShown(false);
    setVerticalScrollMode(ScrollPerPixel);
    setContextMenuPolicy(Qt::CustomContextMenu);
    setFrameShape(QFrame::NoFrame);
    setResizeMode(Adjust);
    connect(this, &QWidget::customContextMenuRequested, this, [this](const QPoint &p) { emit contextMenu(viewport()->mapToGlobal(p)); });
    connect(this, &QAbstractItemView::doubleClicked, this, [this] { emit editRequested(); });
    connect(d, &Document::changed, this, [this](const QSet<quint32> &sel) {
        const int scroll = verticalScrollBar()->value();
        QSet<quint32> keep = sel;
        if (keep.isEmpty() && sender())
            for (const int r : rows())
                if (r < m_d->actions().size()) keep.insert(m_d->actions()[r].uid);
        {
            const QSignalBlocker b(this);
            m_model->reload();
        }
        verticalScrollBar()->setValue(scroll);
        select(keep);
        viewport()->update();
    });
    connect(d, &Document::opened, this, [this] {
        m_running = m_failed = 0;
        m_model->reload();
        clearSelection();
    });
}

QVector<int> ActionList::rows() const {
    QVector<int> v;
    for (const QModelIndex &i : selectionModel()->selectedIndexes()) v.append(i.row());
    std::sort(v.begin(), v.end());
    return v;
}

void ActionList::select(const QSet<quint32> &uids) {
    QItemSelection s;
    int first = -1;
    for (int i = 0; i < m_d->actions().size(); ++i)
        if (uids.contains(m_d->actions()[i].uid)) {
            const QModelIndex x = m_model->index(i);
            s.select(x, x);
            if (first < 0) first = i;
        }
    selectionModel()->select(s, QItemSelectionModel::ClearAndSelect);
    if (first >= 0) {
        selectionModel()->setCurrentIndex(m_model->index(first), QItemSelectionModel::NoUpdate);
        scrollTo(m_model->index(first));
    }
    emit selectionMade();
}

void ActionList::setRunning(quint32 uid) {
    if (m_running == uid) return;
    m_running = uid;
    const int r = uid ? m_d->rowOf(uid) : -1;
    if (r >= 0) scrollTo(m_model->index(r));
    viewport()->update();
}

void ActionList::setFailed(quint32 uid, const QString &why) {
    m_failed = uid;
    m_failure = why;
    viewport()->update();
    const int r = uid ? m_d->rowOf(uid) : -1;
    if (r >= 0) scrollTo(m_model->index(r));
}

int ActionList::insertRow() const {
    const auto r = rows();
    return r.isEmpty() ? int(m_d->actions().size()) : r.last() + 1;
}

void ActionList::selectionChanged(const QItemSelection &a, const QItemSelection &b) {
    QListView::selectionChanged(a, b);
    emit selectionMade();
}

static QByteArray pack(const Actions &a, const Playback &p) {
    QJsonArray j;
    for (const Action &x : a) j.append(x.toJson());
    return QJsonDocument(QJsonObject{{"actions", j}, {"fps", p.frames ? p.fps : 0}}).toJson(QJsonDocument::Compact);
}

// In the unit of time of the macro they go into.
static Actions unpack(const QByteArray &b, const Playback &to) {
    Actions a;
    const QJsonDocument d = QJsonDocument::fromJson(b);
    for (const auto &x : d.isArray() ? d.array() : d.object().value("actions").toArray()) a.append(Action::fromJson(x.toObject()));
    const double fps = d.object().value("fps").toDouble();
    if (fps > 0 && !to.frames) Frames::convert(a, false, fps);
    if (fps <= 0 && to.frames) Frames::convert(a, true, to.fps);
    return a;
}

void ActionList::copy() {
    const auto r = rows();
    if (r.isEmpty()) return;
    Actions a;
    QStringList t;
    for (const int i : r) {
        a.append(m_d->actions()[i]);
        const Def *d = actionDefs().find(m_d->actions()[i].type);
        t << (d ? d->name : QString()) + QStringLiteral(": ") + Frames::summary(m_d->actions()[i], m_d->play(), m_d->library());
    }
    auto *md = new QMimeData;
    md->setData(QString::fromLatin1(MIME), pack(a, m_d->play()));
    md->setText(t.join(QLatin1Char('\n')));
    QGuiApplication::clipboard()->setMimeData(md);
}

void ActionList::cut() {
    copy();
    m_d->remove(rows());
}

void ActionList::paste() {
    const QMimeData *md = QGuiApplication::clipboard()->mimeData();
    if (!md || !md->hasFormat(QString::fromLatin1(MIME))) {
        // a column of numbers: new delays, or new times for the selected ones
        QVector<double> n;
        const QStringList parts = md ? md->text().split(QRegularExpression(QStringLiteral("[\\s,;]+")), Qt::SkipEmptyParts) : QStringList();
        for (const QString &s : parts) {
            bool ok;
            const double v = s.toDouble(&ok);
            if (!ok || v < 0) return;
            n.append(v);
        }
        if (n.isEmpty()) return;
        Actions a = m_d->actions();
        QSet<quint32> sel;
        int k = 0;
        for (const int i : rows())
            if (a[i].type == QLatin1String("delay") && k < n.size()) {
                a[i].p["ms"] = n[k++];
                a[i].p["max"] = 0;
                sel.insert(a[i].uid);
            }
        if (k) m_d->apply(QStringLiteral("Paste delays"), a, sel);
        return;
    }
    const Actions a = unpack(md->data(QString::fromLatin1(MIME)), m_d->play());
    if (a.isEmpty()) return;
    Actions b = m_d->actions();
    const int at = insertRow();
    for (int i = 0; i < a.size(); ++i) b.insert(at + i, a[i]);
    if (structureError(m_d->actions()).isEmpty() && !structureError(b).isEmpty()) emit message(QStringLiteral("What was pasted has only half of a block"));
    m_d->insert(at, a, QStringLiteral("Paste"));
}

void ActionList::startDrag(Qt::DropActions) {
    const auto r = rows();
    if (r.isEmpty()) return;
    Actions a;
    for (const int i : r) a.append(m_d->actions()[i]);
    auto *md = new QMimeData;
    md->setData(QString::fromLatin1(MIME), pack(a, m_d->play()));
    auto *drag = new QDrag(this);
    drag->setMimeData(md);
    QPixmap pm(150, 24);
    pm.fill(Theme::ACCENT);
    QPainter p(&pm);
    p.setPen(Theme::tone(0x14, 0x14, 0x14));
    p.drawText(pm.rect(), Qt::AlignCenter, r.size() == 1 ? m_model->index(r.first()).data().toString().left(22) : QStringLiteral("%1 actions").arg(r.size()));
    p.end();
    drag->setPixmap(pm);
    drag->exec(Qt::MoveAction | Qt::CopyAction, Qt::MoveAction);
    m_drop = -1;
    viewport()->update();
}

int ActionList::dropRow(const QPoint &p) const {
    const QModelIndex i = indexAt(p);
    if (!i.isValid()) return p.y() < 5 ? 0 : int(m_d->actions().size());
    const QRect r = visualRect(i);
    return p.y() > r.center().y() ? i.row() + 1 : i.row();
}

void ActionList::dragEnterEvent(QDragEnterEvent *e) {
    if (e->mimeData()->hasFormat(QString::fromLatin1(MIME))) e->acceptProposedAction();
}

void ActionList::dragMoveEvent(QDragMoveEvent *e) {
    if (!e->mimeData()->hasFormat(QString::fromLatin1(MIME))) return e->ignore();
    QListView::dragMoveEvent(e);
    m_drop = dropRow(e->position().toPoint());
    e->setDropAction(e->source() == this && !(e->modifiers() & Qt::ControlModifier) ? Qt::MoveAction : Qt::CopyAction);
    e->accept();
    viewport()->update();
}

void ActionList::dragLeaveEvent(QDragLeaveEvent *e) {
    QListView::dragLeaveEvent(e);
    m_drop = -1;
    viewport()->update();
}

void ActionList::dropEvent(QDropEvent *e) {
    const int to = dropRow(e->position().toPoint());
    m_drop = -1;
    if (e->source() == this && !(e->modifiers() & Qt::ControlModifier)) {
        if (!m_d->move(rows(), to)) emit message(QStringLiteral("That would tear a block apart"));
    } else m_d->insert(to, unpack(e->mimeData()->data(QString::fromLatin1(MIME)), m_d->play()), QStringLiteral("Copy"));
    e->setDropAction(Qt::CopyAction);  // the model has already moved them
    e->accept();
    viewport()->update();
}

void ActionList::paintEvent(QPaintEvent *e) {
    QListView::paintEvent(e);
    QPainter p(viewport());
    if (m_d->actions().isEmpty()) {
        p.setPen(Theme::TEXT_DIM);
        p.setFont(Theme::iconFont(34));
        p.drawText(viewport()->rect().adjusted(0, -70, 0, 0), Qt::AlignCenter, Theme::glyph(m_d->macro() ? QStringLiteral("record") : QStringLiteral("bolt")));
        p.setFont(font());
        p.drawText(viewport()->rect().adjusted(0, 30, 0, 0), Qt::AlignCenter,
                   m_d->macro() ? m_nothing : m_none);
    }
    if (m_drop >= 0) {
        int y = 0;
        if (m_drop < m_model->rowCount()) y = visualRect(m_model->index(m_drop)).top();
        else if (m_model->rowCount()) y = visualRect(m_model->index(m_model->rowCount() - 1)).bottom();
        p.setPen(QPen(Theme::ACCENT_2, 3));
        p.drawLine(48, y, viewport()->width() - 10, y);
    }
}

void ActionList::mousePressEvent(QMouseEvent *e) {
    const QModelIndex i = indexAt(e->position().toPoint());
    if (e->button() == Qt::LeftButton && i.isValid() && e->position().x() < 44) {  // the gutter: breakpoints
        Actions a = m_d->actions();
        a[i.row()].bp = !a[i.row()].bp;
        m_d->apply(a[i.row()].bp ? QStringLiteral("Set breakpoint") : QStringLiteral("Remove breakpoint"), a);
        return;
    }
    if (e->button() == Qt::LeftButton && !i.isValid()) clearSelection();
    QListView::mousePressEvent(e);
}

void ActionList::keyPressEvent(QKeyEvent *e) {
    if (e->matches(QKeySequence::Copy)) copy();
    else if (e->matches(QKeySequence::Cut)) cut();
    else if (e->matches(QKeySequence::Paste)) paste();
    else if (e->key() == Qt::Key_Delete) m_d->remove(rows());
    else if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) emit insertRequested();
    else if ((e->key() == Qt::Key_Up || e->key() == Qt::Key_Down) && (e->modifiers() & Qt::AltModifier)) {
        const auto r = rows();
        if (!r.isEmpty() && !m_d->move(r, e->key() == Qt::Key_Up ? qMax(0, r.first() - 1) : qMin(int(m_d->actions().size()), r.last() + 2))) emit message(QStringLiteral("That would tear a block apart"));
    } else QListView::keyPressEvent(e);
}
