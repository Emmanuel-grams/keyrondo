#include "ui/macropage.h"

#include <algorithm>
#include <cmath>
#include <QApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDropEvent>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonDocument>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QStyledItemDelegate>
#include <QPainter>
#include <QCursor>
#include <QToolTip>
#include <QTreeWidgetItemIterator>
#include <QMouseEvent>
#include <utility>
#include <QVBoxLayout>

#include "core/defs.h"
#include "core/interchange.h"
#include "engine/winutil.h"
#include "auto/check.h"
#include "auto/store.h"
#include "ui/access.h"
#include "ui/autopages.h"
#include "ui/custom.h"
#include "ui/motion.h"
#include "ui/overlay.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace {
enum { IdRole = Qt::UserRole, FolderRole, SectionRole, KeyRole, RunRole };
constexpr int PLAY_COL = 2, PLAY_W = 24;  // ▶ on every macro, ■ while it runs: plays it without a trigger

// Where a drop puts the macros: a folder, its macros, the "All" heading, a macro in no folder or the empty space below.
static bool dropFolder(QTreeWidgetItem *i, QString *folder) {
    folder->clear();
    if (!i) return true;
    if (i->data(0, FolderRole).isValid()) return *folder = i->data(0, FolderRole).toString(), true;
    if (QTreeWidgetItem *p = i->parent()) return p->data(0, FolderRole).isValid() ? (*folder = p->data(0, FolderRole).toString(), true) : false;
    return i->data(0, IdRole).isValid();
}

// The second column: a hotkey as a key cap, anything else (plays, a count, "off") as quiet small text.
class LibraryDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    std::function<QModelIndex()> hot;  // the cell under the pointer
    void paint(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &ix) const override {
        if (ix.column() == PLAY_COL) return paintPlay(p, o, ix);
        const QString t = ix.column() == 1 ? ix.data().toString() : QString();
        if (t.isEmpty()) return QStyledItemDelegate::paint(p, o, ix);
        const QFont f = Theme::font(Theme::Type::Caption);
        const QFontMetrics fm(f);
        const bool sel = o.state & QStyle::State_Selected, off = ix.siblingAtColumn(0).data(Qt::ForegroundRole).isValid();
        p->save();
        p->setFont(f);
        if (ix.data(KeyRole).toBool()) {
            const int w = fm.horizontalAdvance(t) + 12, h = fm.height() + 4;
            const QRectF r(o.rect.right() - 2 - w + 0.5, o.rect.center().y() - h / 2 + 0.5, w, h);  // ▶'s column is the gap
            p->setRenderHint(QPainter::Antialiasing);
            p->setPen(Theme::high() ? Theme::TEXT : Theme::BORDER);
            p->setBrush(Theme::PANEL_2);
            p->drawRoundedRect(r, 4, 4);
            p->setPen(off ? Theme::TEXT_3 : sel ? Theme::TEXT : Theme::TEXT_DIM);
            p->drawText(r, Qt::AlignCenter, t);
        } else {
            p->setPen(off && !sel ? Theme::TEXT_3 : Theme::TEXT_DIM);
            p->drawText(QRect(o.rect).adjusted(0, 0, -4, 0), Qt::AlignRight | Qt::AlignVCenter, t);
        }
        p->restore();
    }
    // Shown on the row under the pointer, the selected ones and those that run; brighter under the pointer itself.
    void paintPlay(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &ix) const {
        const QModelIndex first = ix.siblingAtColumn(0);
        if (first.data(IdRole).toString().isEmpty()) return;
        const QModelIndex hi = hot ? hot() : QModelIndex();
        const bool row = hi.isValid() && hi.row() == ix.row() && hi.parent() == ix.parent(), on = row && hi.column() == PLAY_COL;
        const bool run = first.data(RunRole).toBool(), sel = o.state & QStyle::State_Selected;
        if (!row && !sel && !run) return;
        const int side = qMin(o.rect.height() - 2, 24);
        const QRectF r(o.rect.center().x() - side / 2.0 + 0.5, o.rect.center().y() - side / 2.0 + 0.5, side - 1, side - 1);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (on) {
            p->setPen(Theme::high() ? QPen(Theme::TEXT, 1) : QPen(Qt::NoPen));
            p->setBrush(Theme::hover());
            p->drawRoundedRect(r, Theme::R_CONTROL, Theme::R_CONTROL);
        }
        const QColor c = run ? Theme::PLAYHEAD : on || sel ? Theme::TEXT : Theme::TEXT_DIM;
        const int px = 12;
        Theme::icon(run ? QStringLiteral("stop") : QStringLiteral("play"), px, c).paint(p, QRect(int(r.center().x()) - px / 2, int(r.center().y()) - px / 2, px, px));
        p->restore();
    }
    QSize sizeHint(const QStyleOptionViewItem &o, const QModelIndex &ix) const override {
        QSize s = QStyledItemDelegate::sizeHint(o, ix);
        if (ix.column() == 1 && !ix.data().toString().isEmpty())
            s.setWidth(QFontMetrics(Theme::font(Theme::Type::Caption)).horizontalAdvance(ix.data().toString()) + (ix.data(KeyRole).toBool() ? 20 : 10));
        return s;
    }
};

class MacroTree : public QTreeWidget {  // drag macros into folders
public:
    std::function<void(const QStringList &, const QString &)> moved;
    std::function<QString()> open;   // the macro in the editor
    std::function<void(const QString &)> playStop;  // ▶ or ■ was clicked
    QModelIndex hot() const { return m_hot.x() < 0 ? QModelIndex() : indexAt(m_hot); }
    // The macro whose ▶ or ■ is at this place of the viewport, if any.
    QString playAt(const QPoint &pos) const {
        const QModelIndex ix = indexAt(pos);
        return ix.isValid() && ix.column() == PLAY_COL ? ix.siblingAtColumn(0).data(IdRole).toString() : QString();
    }
    QStringList ids() const {
        QStringList l;
        for (QTreeWidgetItem *i : selectedItems())
            if (const QString id = i->data(0, IdRole).toString(); !id.isEmpty()) l << id;
        return l;
    }

protected:
    void drawRow(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &ix) const override {
        if (!ix.data(SectionRole).toBool()) {
            const bool sel = selectionModel() && selectionModel()->isSelected(ix);
            const QModelIndex at = viewport()->underMouse() ? indexAt(viewport()->mapFromGlobal(QCursor::pos())) : QModelIndex();
            const bool hov = at.isValid() && at.row() == ix.row() && at.parent() == ix.parent();
            if (sel || hov) {
                const QRectF r = QRectF(0, o.rect.y(), viewport()->width(), o.rect.height()).adjusted(2.5, 1.5, -2.5, -1.5);
                p->save();
                p->setRenderHint(QPainter::Antialiasing);
                p->setPen(Theme::high() ? QPen(sel ? Theme::ACCENT : Theme::BORDER, 1) : QPen(Qt::NoPen));
                p->setBrush(sel ? Theme::accentSoft() : Theme::hover());
                p->drawRoundedRect(r, Theme::R_ROW, Theme::R_ROW);
                if (sel && open && ix.data(IdRole).toString() == open()) {
                    p->setPen(Qt::NoPen);
                    p->setBrush(Theme::ACCENT);
                    p->drawRoundedRect(QRectF(r.left() + 2, r.center().y() - 7, 3, 14), 1.5, 1.5);
                }
                p->restore();
            }
        }
        QTreeWidget::drawRow(p, o, ix);
    }
    // Resting on a macro tells only what its row doesn't: the note, or a name that is cut off. Nothing for the open
    // one, whose name and note are in the editor already, so a click is never followed by a box saying it again.
    bool viewportEvent(QEvent *e) override {
        if (e->type() == QEvent::Leave) {  // the ▶ of the row that was under the pointer goes
            m_hot = {-1, -1};
            viewport()->update();
        }
        if (e->type() != QEvent::ToolTip) return QTreeWidget::viewportEvent(e);
        auto *he = static_cast<QHelpEvent *>(e);
        QTreeWidgetItem *i = itemAt(he->pos());
        const QString id = i ? i->data(0, IdRole).toString() : QString();
        QString tip;
        if (!playAt(he->pos()).isEmpty()) {
            const QRect r = visualRect(indexAt(he->pos()));
            QToolTip::showText(he->globalPos(), i->data(0, RunRole).toBool() ? QStringLiteral("Stop") : QStringLiteral("Play   ·   in the window you were in before"), viewport(), r);
            return true;
        }
        if (i && !(open && id == open())) {
            tip = i->toolTip(0);
            const QRect r = visualItemRect(i);
            if (tip.isEmpty() && fontMetrics().horizontalAdvance(i->text(0)) + qMax(iconSize().width(), 16) + 12 > r.width()) tip = i->text(0);
        }
        if (tip.isEmpty()) {
            QToolTip::hideText();
        } else {
            const QRect r = visualItemRect(i);
            QToolTip::showText(he->globalPos(), tip, viewport(), QRect(0, r.top(), viewport()->width(), r.height()));
        }
        return true;
    }
    // ▶ and ■ act like buttons: on letting go over the one pressed, without selecting or dragging anything
    void mousePressEvent(QMouseEvent *e) override {
        m_pressed = e->button() == Qt::LeftButton ? playAt(e->position().toPoint()) : QString();
        if (!m_pressed.isEmpty()) return e->accept();
        QTreeWidget::mousePressEvent(e);
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        if (!playAt(e->position().toPoint()).isEmpty()) {  // a double click is one click: the first one did it
            m_swallow = true;
            return e->accept();
        }
        QTreeWidget::mouseDoubleClickEvent(e);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        const QModelIndex was = hot();
        m_hot = e->position().toPoint();
        if (hot() != was) viewport()->update();  // the ▶ follows the pointer from row to row
        if (!m_pressed.isEmpty()) return e->accept();
        QTreeWidget::mouseMoveEvent(e);
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        const QString id = std::exchange(m_pressed, QString());
        if (std::exchange(m_swallow, false)) return e->accept();
        if (id.isEmpty()) return QTreeWidget::mouseReleaseEvent(e);
        e->accept();
        if (playAt(e->position().toPoint()) == id && playStop) playStop(id);
    }
    void dragMoveEvent(QDragMoveEvent *e) override {
        QTreeWidget::dragMoveEvent(e);
        QString f;
        if (dropFolder(itemAt(e->position().toPoint()), &f)) e->acceptProposedAction();
        else e->ignore();
    }
    void dropEvent(QDropEvent *e) override {
        QString f;
        if (dropFolder(itemAt(e->position().toPoint()), &f) && moved) moved(ids(), f);
        e->setDropAction(Qt::IgnoreAction);
        e->accept();
    }

private:
    QString m_pressed;
    QPoint m_hot{-1, -1};
    bool m_swallow = false;
};
}  // namespace

MacroPage::MacroPage(FormContext *c, RecordHud *hud, const QString &side_, QWidget *parent) : QWidget(parent), m_side(side_), m_c(c), m_hud(hud) {
    m_doc = new Document(c->lib, this);
    if (flows()) {
        c->side = m_side;
        c->vars = [d = m_doc] {
            const Macro *m = d->macro();
            return m ? FlowCheck::used(*m, QStringLiteral("variables")) : QStringList();
        };
        c->page = [d = m_doc] {
            QString u;
            for (const Action &a : d->actions())
                if (a.on && (a.type == QLatin1String("br.open") || a.type == QLatin1String("br.go")))
                    if (const QString x = a.p.value("url").toString(); !x.isEmpty() && x != QLatin1String("https://") && !x.contains(QLatin1Char('{'))) u = x;
            return u;
        };
    } else c->inFrames = [d = m_doc] { return d->play().frames && !d->play().max; };
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    // ---- left: the library
    auto *side = new QWidget;
    side->setObjectName(QStringLiteral("browserSide"));
    side->setAttribute(Qt::WA_StyledBackground);
    auto *sl = new QVBoxLayout(side);
    sl->setContentsMargins(8, 10, 8, 8);
    sl->setSpacing(8);
    auto *bRec = flows() ? Theme::iconButton(QStringLiteral("library"), QStringLiteral("From a recipe…"))
                         : Theme::iconButton(QStringLiteral("record"), QStringLiteral("Record a new macro (Ctrl+Shift+R)"));
    if (!flows()) bRec->setStyleSheet(QStringLiteral("QToolButton { color: %1; }").arg(Theme::PLAYHEAD.name()));
    auto *bImp = Theme::iconButton(QStringLiteral("import"), flows() ? QStringLiteral("Import flows…") : QStringLiteral("Import macros…"));
    auto *bNew = newButton(flows() ? QStringLiteral("New flow") : QStringLiteral("New macro"), flows() ? QStringLiteral("New flow (Ctrl+N)") : QStringLiteral("New macro (Ctrl+N)"));
    sl->addWidget(sideHeading(flows() ? QStringLiteral("Flows") : QStringLiteral("Macros"), &m_count, {bRec, bImp, bNew}));
    m_count->setAccessibleName(flows() ? QStringLiteral("Number of flows") : QStringLiteral("Number of macros"));
    m_search = new QLineEdit;
    m_search->setPlaceholderText(flows() ? QStringLiteral("Search flows  (Ctrl+F)") : QStringLiteral("Search macros  (Ctrl+F)"));
    m_search->setClearButtonEnabled(true);
    sl->addWidget(m_search);
    auto *tree = new MacroTree;
    m_tree = tree;
    m_tree->setObjectName(QStringLiteral("browserTree"));
    m_tree->setProperty("library", true);
    auto *rows = new LibraryDelegate(m_tree);
    rows->hot = [tree] { return tree->hot(); };
    m_tree->setItemDelegate(rows);
    m_tree->setHeaderHidden(true);
    m_tree->setColumnCount(3);
    m_tree->setIndentation(14);
    emptyHint(m_tree, flows() ? QStringLiteral("No flows to show") : QStringLiteral("No macros to show"));
    m_tree->header()->setStretchLastSection(false);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(PLAY_COL, QHeaderView::Fixed);
    m_tree->header()->resizeSection(PLAY_COL, PLAY_W);
    m_tree->setMouseTracking(true);
    m_tree->viewport()->setMouseTracking(true);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tree->setDragEnabled(true);
    m_tree->setAcceptDrops(true);
    m_tree->setDragDropMode(QAbstractItemView::DragDrop);
    m_tree->setDropIndicatorShown(true);
    tree->open = [d = m_doc] { return d->id(); };
    tree->playStop = [this](const QString &id) { playOrStop(id); };
    tree->moved = [this](const QStringList &ids, const QString &folder) {
        for (const QString &id : ids)
            if (Macro *m = lib()->macro(id)) m->folder = folder;
        lib()->touch();
    };
    sl->addWidget(m_tree, 1);
    connect(bNew, &QPushButton::clicked, this, [this] {
        newMacro();
        m_name->setFocus();
        m_name->selectAll();
    });
    connect(bRec, &QPushButton::clicked, this, [this] {
        if (flows()) emit wantRecipes();
        else recordNew();
    });
    connect(bImp, &QPushButton::clicked, this, [this] { importFiles(); });

    // ---- middle: the editor
    m_center = new QWidget;
    buildCenter(m_center);
    // ---- right: the inspector
    m_inspector = new Inspector(c, m_doc);
    m_inspector->setMinimumWidth(270);

    m_top = new QSplitter(Qt::Horizontal);
    m_top->addWidget(side);
    m_top->addWidget(m_center);
    m_top->addWidget(m_inspector);
    m_top->setStretchFactor(1, 1);
    m_top->setSizes({280, 790, 320});
    m_top->setCollapsible(1, false);
    m_timeline = new TimelinePanel(m_doc);
    m_main = new QSplitter(Qt::Vertical);
    m_main->addWidget(m_top);
    m_main->addWidget(m_timeline);
    if (flows()) {
        m_timeline->hide();
        m_panel = new RunPanel(c);
        m_main->addWidget(m_panel);
    }
    m_main->setStretchFactor(0, 1);
    if (flows()) m_main->setSizes({600, 0, 200});
    else m_main->setSizes({600, 210});
    m_main->setCollapsible(0, false);
    lay->addWidget(m_main, 1);

    // ---- transport: the bottom of the bottom panel
    auto *bar = new QWidget;
    bar->setObjectName(QStringLiteral("transport"));
    bar->setAttribute(Qt::WA_StyledBackground);
    auto *bl = new QHBoxLayout(bar);
    bl->setContentsMargins(8, 3, 8, 5);
    bl->setSpacing(2);
    m_playBtn = Theme::iconButton(QStringLiteral("play"), QStringLiteral("Play (F5)   ·   the window you were in before comes back to the front first"), 18);
    m_pauseBtn = Theme::iconButton(QStringLiteral("pause"), QStringLiteral("Pause / go on (F6)"));
    m_stopBtn = Theme::iconButton(QStringLiteral("stop"), QStringLiteral("Stop (Shift+F5)   ·   Ctrl+Alt+Esc stops everything, from anywhere"));
    m_stepBtn = Theme::iconButton(QStringLiteral("step"), QStringLiteral("Run one action (F10)"));
    for (auto *b : {m_playBtn, m_pauseBtn, m_stopBtn, m_stepBtn}) bl->addWidget(b);
    bl->addSpacing(8);
    m_time = new QLabel;
    m_time->setProperty("timecode", true);
    m_time->setFont(Theme::figures(13));
    bl->addWidget(m_time);
    bl->addSpacing(12);
    m_vars = Theme::dim({});
    m_vars->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    bl->addWidget(m_vars, 1);
    auto *speedLabel = Theme::dim(QStringLiteral("Speed")), *pctLabel = Theme::dim(QStringLiteral("%"));
    bl->addWidget(speedLabel);
    Param sp;
    sp.min = 1, sp.max = 10000;
    m_speed = new NumField(sp);
    m_speed->setFixedWidth(64);
    m_speed->setAccessibleName(QStringLiteral("Speed in percent"));
    m_speed->setValue(100);
    m_speed->setAlignment(Qt::AlignRight);
    m_speed->setToolTip(QStringLiteral("The macro's playback speed in percent, also while it runs"));
    bl->addWidget(m_speed);
    bl->addWidget(pctLabel);
    m_max = Theme::iconButton(QStringLiteral("speed"), QStringLiteral("As fast as Windows allows: no delays, no holding"), 16, true);
    bl->addWidget(m_max);
    if (flows())
        for (QWidget *w : {static_cast<QWidget *>(speedLabel), static_cast<QWidget *>(m_speed), static_cast<QWidget *>(pctLabel), static_cast<QWidget *>(m_max)}) w->hide();
    connect(m_max, &QToolButton::clicked, this, [this](bool on) {
        if (Macro *m = m_doc->macro()) {
            m->play.max = on;
            lib()->touch();
            m_inspector->reloadMacro();
            if (on) emit m_c->engine->wantMeasure();
        }
    });
    lay->addWidget(bar);
    connect(m_playBtn, &QToolButton::clicked, this, [this] { play(); });
    connect(m_pauseBtn, &QToolButton::clicked, this, &MacroPage::pause);
    connect(m_stopBtn, &QToolButton::clicked, this, &MacroPage::stop);
    connect(m_stepBtn, &QToolButton::clicked, this, &MacroPage::stepOnce);
    connect(m_speed, &NumField::edited, this, [this] {
        const double v = m_speed->value().toDouble();
        if (v < 1) return;
        if (Macro *m = m_doc->macro()) m->play.speed = v, lib()->touch();
        if (auto r = m_c->engine->run(m_run)) r->speed = v;
    });

    connect(m_inspector, &Inspector::wantAction, this, [this](quint32 uid) {
        m_list->select({uid});
        m_list->scrollTo(m_list->model()->index(m_doc->rowOf(uid)));
    });
    m_insert = new InsertPopup(this);
    m_insert->setSide(m_side);
    connect(m_insert, &InsertPopup::chosen, this, &MacroPage::insertAction);
    connect(m_search, &QLineEdit::textChanged, this, &MacroPage::refreshTree);
    connect(m_tree, &QTreeWidget::itemSelectionChanged, this, [this] {
        if (m_building) return;
        QTreeWidgetItem *i = m_tree->currentItem();
        if (!i) return;
        const QString id = i->data(0, IdRole).toString();
        if (!id.isEmpty() && id != m_doc->id()) open(id);
    });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *i) {
        if (!i->data(0, IdRole).toString().isEmpty()) {
            m_name->setFocus();
            m_name->selectAll();
        }
    });
    connect(m_tree, &QWidget::customContextMenuRequested, this, &MacroPage::treeMenu);
    connect(m_list, &ActionList::selectionMade, this, [this] {
        const auto r = m_list->rows();
        m_inspector->setRows(r);
        m_timeline->view->setSelected(r);
        if (!r.isEmpty()) {
            if (!m_doc->quiet()) m_inspector->showAction();
            if (!m_run) m_timeline->view->setPlayhead(m_timeline->view->timeOf(r.first()));
        }
    });
    connect(m_list, &ActionList::message, this, &MacroPage::status);
    connect(m_list, &ActionList::insertRequested, this, &MacroPage::showInsert);
    connect(m_list, &ActionList::contextMenu, this, &MacroPage::listMenu);
    connect(m_timeline->view, &TimelineView::message, this, &MacroPage::status);
    connect(m_timeline->view, &TimelineView::selected, this, [this](int row, bool add) {
        QSet<quint32> s;
        if (add)
            for (const int r : m_list->rows()) s.insert(m_doc->actions()[r].uid);
        if (row >= 0) s.insert(m_doc->actions()[row].uid);
        m_list->select(s);
    });
    connect(m_timeline->view, &TimelineView::playFrom, this, [this](int row) {
        if (row >= 0) play(row);
    });
    connect(m_doc, &Document::changed, this, &MacroPage::updateHeader);
    connect(m_doc, &Document::opened, this, &MacroPage::updateHeader);
    m_checkTimer.setSingleShot(true);
    m_checkTimer.setInterval(350);
    connect(&m_checkTimer, &QTimer::timeout, this, &MacroPage::recheck);
    m_versionTimer.setSingleShot(true);
    m_versionTimer.setInterval(4000);
    connect(&m_versionTimer, &QTimer::timeout, this, [this] {
        if (const Macro *m = m_doc->macro()) Versions(lib()->dir()).keep(m->id, m->toJson());
    });
    connect(m_doc, &Document::changed, this, [this] {
        m_checkTimer.start();
        m_versionTimer.start();
    });
    connect(m_doc, &Document::opened, this, [this] { m_checkTimer.start(); });
    m_treeTimer.setSingleShot(true);
    m_treeTimer.setInterval(60);
    connect(&m_treeTimer, &QTimer::timeout, this, [this] {
        refreshTree();
        updateHeader();
        buildQuick();
        m_list->setNumbers(lib()->setting(QStringLiteral("custNumbers"), true).toBool());
    });
    m_list->setNumbers(lib()->setting(QStringLiteral("custNumbers"), true).toBool());
    connect(lib(), &Library::changed, this, [this] { m_treeTimer.start(); });
    connect(m_hud, &RecordHud::finished, this, [this](const Actions &a) {
        if (!m_recording) return;  // the other page's
        m_recording = false;
        onRecorded(a);
    });
    connect(m_hud, &RecordHud::cancelled, this, [this] {
        m_recording = false;
        recordButton(false);
    });
    connect(c->engine, &Engine::runStarted, this, [this](quint64 id, const QString &macro) {
        if (macro == m_doc->id() && !m_run) {
            m_run = id;
            m_list->setFailed(0, {});
            if (m_panel) m_panel->began();
            follow();
        }
        if (Macro *m = lib()->macro(macro); m && m->side == m_side) {
            ++m->runs;
            m->lastRun = QDateTime::currentSecsSinceEpoch();
        }
        m_treeTimer.start();
    }, Qt::QueuedConnection);
    connect(c->engine, &Engine::runEnded, this, [this](quint64 id, const QString &macro, const QString &err, quint32 uid) {
        m_treeTimer.start();
        if (macro == m_doc->id() && !err.isEmpty()) {
            m_list->setFailed(uid, err);
            emit status(err);
        }
        if (id != m_run) return;
        m_run = 0;
        poll();
    }, Qt::QueuedConnection);
    connect(&m_poll, &QTimer::timeout, this, &MacroPage::poll);
    refreshTree();
    updateHeader();
}

// The actions with a button of their own.
void MacroPage::buildQuick() {
    const QStringList want = flows() ? Custom::quickFlows() : Custom::quick(lib());
    if (want == m_quickNow && m_quick->count()) return;
    m_quickNow = want;
    while (QLayoutItem *i = m_quick->takeAt(0)) {
        if (i->widget()) i->widget()->deleteLater();
        delete i;
    }
    for (const QString &t : want) {
        const Def *d = actionDefs().find(t);
        if (!d) continue;
        auto *b = Theme::iconButton(d->icon, d->name, 15);
        connect(b, &QToolButton::clicked, this, [this, t] { insertAction(t); });
        m_quick->addWidget(b);
    }
}

void MacroPage::buildCenter(QWidget *w) {
    auto *l = new QVBoxLayout(w);
    l->setContentsMargins(12, 8, 12, 12);  // the step list is a well: room on every side
    l->setSpacing(6);
    auto *head = m_head = new QHBoxLayout;
    head->setSpacing(4);
    m_enabled = Theme::iconButton(QStringLiteral("check"), QStringLiteral("On: its triggers work"), 15, true);
    m_star = Theme::iconButton(QStringLiteral("star"), QStringLiteral("Favourite"), 15);
    m_name = new QLineEdit;
    m_name->setObjectName(QStringLiteral("macroName"));
    m_name->setPlaceholderText(QStringLiteral("Name"));
    m_name->setMinimumWidth(80);  // gives way before the chips do: its own minimum is the font's widest sign
    m_triggerChip = new QPushButton;
    m_triggerChip->setObjectName(QStringLiteral("chip"));
    m_triggerChip->setToolTip(QStringLiteral("What starts it"));
    m_playChip = new QPushButton;
    m_playChip->setObjectName(QStringLiteral("chip"));
    m_playChip->setToolTip(flows() ? QStringLiteral("What the check found. Click for the details") : QStringLiteral("How it plays"));
    m_intoChip = new QPushButton;
    m_intoChip->setObjectName(QStringLiteral("chip"));
    m_info = Theme::dim({});
    head->addWidget(m_enabled);
    head->addWidget(m_name, 1);
    head->addWidget(m_triggerChip);
    head->addWidget(m_playChip);
    head->addWidget(m_intoChip);
    head->addWidget(m_info);
    head->addWidget(m_star);
    l->addLayout(head);

    auto *tools = new QHBoxLayout;
    tools->setSpacing(4);
    m_recBtn = new QPushButton(QStringLiteral("Record"));
    m_recBtn->setIcon(Theme::icon(QStringLiteral("record"), 14, Theme::PLAYHEAD, Theme::PLAYHEAD));
    m_recBtn->setToolTip(QStringLiteral("Record into this macro, after the selected action (Ctrl+R)\nCtrl+Alt+F9 starts and stops it from anywhere"));
    auto *recOpt = Theme::iconButton(QStringLiteral("settings"), QStringLiteral("Recording options…"), 14);
    auto *ins = new QPushButton(QStringLiteral("Insert"));
    ins->setIcon(Theme::icon(QStringLiteral("add"), 14, Theme::TEXT, Theme::TEXT));
    ins->setToolTip(QStringLiteral("Any action (Ctrl+I, or Enter in the list)"));
    tools->addWidget(m_recBtn);
    tools->addWidget(recOpt);
    tools->addSpacing(6);
    tools->addWidget(ins);
    m_quick = new QHBoxLayout;
    m_quick->setSpacing(4);
    tools->addLayout(m_quick);
    buildQuick();
    tools->addStretch(1);
    auto *undo = Theme::iconButton(QStringLiteral("undo"), QStringLiteral("Undo (Ctrl+Z)"));
    auto *redo = Theme::iconButton(QStringLiteral("redo"), QStringLiteral("Redo (Ctrl+Y)"));
    auto *del = Theme::iconButton(QStringLiteral("delete"), QStringLiteral("Delete (Del)"));
    for (auto *b : {undo, redo, del}) tools->addWidget(b);
    l->addLayout(tools);
    m_list = new ActionList(m_doc);
    if (flows()) m_list->setEmptyText(QStringLiteral("Start from a recipe, or make a new flow."), QStringLiteral("Nothing in here yet.\n\nAdd actions with Insert, or press Record and do it once."));
    l->addWidget(m_list, 1);

    connect(m_recBtn, &QPushButton::clicked, this, [this] { m_hud->busy() ? m_hud->stop() : record(); });
    connect(recOpt, &QToolButton::clicked, this, &MacroPage::recordOptions);
    connect(ins, &QPushButton::clicked, this, [this, ins] { m_insert->popup(ins->mapToGlobal(QPoint(0, ins->height() + 4))); });
    connect(undo, &QToolButton::clicked, m_doc->undo(), &QUndoStack::undo);
    connect(redo, &QToolButton::clicked, m_doc->undo(), &QUndoStack::redo);
    connect(del, &QToolButton::clicked, this, [this] { m_doc->remove(m_list->rows()); });
    connect(m_doc->undo(), &QUndoStack::canUndoChanged, undo, &QWidget::setEnabled);
    connect(m_doc->undo(), &QUndoStack::canRedoChanged, redo, &QWidget::setEnabled);
    undo->setEnabled(false);
    redo->setEnabled(false);
    connect(m_name, &QLineEdit::editingFinished, this, [this] {
        Macro *m = m_doc->macro();
        const QString n = m_name->text().trimmed();
        if (!m || n.isEmpty() || n == m->name) return;
        m->name = n;
        lib()->touch();
    });
    connect(m_name, &QLineEdit::returnPressed, m_list, qOverload<>(&QWidget::setFocus));
    connect(m_star, &QToolButton::clicked, this, [this] {
        if (Macro *m = m_doc->macro()) m->favourite = !m->favourite, lib()->touch();
    });
    connect(m_enabled, &QToolButton::clicked, this, [this](bool on) {
        if (Macro *m = m_doc->macro()) {
            m->on = on;
            lib()->touch();
            m_inspector->reloadMacro();
        }
    });
    connect(m_triggerChip, &QPushButton::clicked, this, [this] { m_inspector->showMacro(); });
    connect(m_playChip, &QPushButton::clicked, this, [this] { m_inspector->showMacro(); });
    connect(m_intoChip, &QPushButton::clicked, this, &MacroPage::intoMenu);
}

// Where it sends: the window in front, as real input, or a window or program in the background.
static QString intoText(const QString &spec) {
    if (spec.isEmpty()) return QStringLiteral("To the window in front");
    QString s = spec.startsWith(QLatin1String("exe:")) ? spec.mid(4).remove(QLatin1Char('"')) : spec;
    if (s.size() > 24) s = s.left(23).trimmed() + QChar(0x2026);
    return QStringLiteral("To ") + s;
}

void MacroPage::intoMenu() {
    Macro *m = m_doc->macro();
    if (!m) return;
    const QString id = m->id, now = m->play.into;
    auto set = [this, id](const QString &spec) {
        Macro *x = m_doc->macro();
        if (!x || x->id != id || x->play.into == spec) return;
        x->play.into = spec;
        lib()->touch();
        m_inspector->reloadMacro();
        updateHeader();
    };
    QMenu menu(this);
    QAction *front = menu.addAction(QStringLiteral("The window in front"), this, [set] { set({}); });
    front->setCheckable(true);
    front->setChecked(now.isEmpty());
    front->setToolTip(QStringLiteral("Real input, as if you typed it"));
    if (!now.isEmpty()) {
        QAction *cur = menu.addAction(intoText(now) + QStringLiteral(", in the background"));
        cur->setCheckable(true);
        cur->setChecked(true);
    }
    menu.addSeparator();
    QMenu *wins = menu.addMenu(QStringLiteral("A window in the background"));
    QMenu *apps = menu.addMenu(QStringLiteral("A program in the background"));
    QStringList seen;
    const quint32 self = quint32(QCoreApplication::applicationPid());
    for (const Win::Info &w : Win::list()) {
        if (w.pid == self) continue;
        QString t = w.title;
        if (t.size() > 60) t = t.left(59).trimmed() + QChar(0x2026);
        QAction *a = wins->addAction(t + QStringLiteral("   ") + w.exe, this, [set, w] { set(w.title); });
        a->setCheckable(true);
        a->setChecked(now == w.title);
        if (w.exe.isEmpty() || seen.contains(w.exe, Qt::CaseInsensitive)) continue;
        seen << w.exe;
        const QString spec = Win::specFor({0, {}, w.exe, {}, {}, 0});
        QAction *b = apps->addAction(w.exe, this, [set, spec] { set(spec); });
        b->setCheckable(true);
        b->setChecked(now.compare(spec, Qt::CaseInsensitive) == 0);
    }
    wins->setEnabled(!wins->isEmpty());
    apps->setEnabled(!apps->isEmpty());
    menu.addAction(Theme::icon(QStringLiteral("target"), 14), QStringLiteral("Pick it on the screen…"), this, [this, set] {
        const auto r = Overlay::pick(Overlay::Window, this);
        if (r.ok && !r.window.isEmpty()) set(r.window);
    });
    menu.addAction(QStringLiteral("Type its name…"), this, [this] { m_inspector->showMacro(); });
    menu.exec(m_intoChip->mapToGlobal(QPoint(0, m_intoChip->height() + 4)));
}

void MacroPage::updateHeader() {
    const Macro *m = m_doc->macro();
    for (QWidget *w : {static_cast<QWidget *>(m_enabled), static_cast<QWidget *>(m_star), static_cast<QWidget *>(m_triggerChip), static_cast<QWidget *>(m_playChip), static_cast<QWidget *>(m_intoChip)}) w->setVisible(m);
    m_name->setEnabled(m);
    for (auto *b : {m_playBtn, m_pauseBtn, m_stopBtn, m_stepBtn}) b->setEnabled(m);
    if (!m) {
        m_name->clear();
        m_info->clear();
        return;
    }
    if (!m_name->hasFocus()) m_name->setText(m->name);
    m_enabled->setChecked(m->on);
    Theme::setGlyph(m_star, m->favourite ? QStringLiteral("starred") : QStringLiteral("star"));
    if (const QString css = m->favourite ? QStringLiteral("color: %1;").arg(Theme::ACCENT.name()) : QString(); m_star->styleSheet() != css) m_star->setStyleSheet(css);
    QStringList t;
    for (const Trigger &x : m->triggers)
        if (x.on) t << triggerDefs().summary(x.kind, x.p, lib());
    m_triggerChip->setText(t.isEmpty() ? QStringLiteral("No trigger") : t.size() > 1 ? QStringLiteral("%1  +%2").arg(t.first().left(26)).arg(t.size() - 1) : t.first().left(34));
    if (!flows()) m_playChip->setText(m->play.text());
    const QString into = m->play.into;
    m_intoChip->setText(intoText(into));
    if (const QString css = into.isEmpty() ? QString() : QStringLiteral("color: %1;").arg(Theme::ACCENT.name()); m_intoChip->styleSheet() != css) m_intoChip->setStyleSheet(css);
    m_intoChip->setToolTip(into.isEmpty() ? QStringLiteral("Where its keys, text and clicks go: now to the window in front, as real input.\nClick to send them to a window or program in the background instead")
                                          : QStringLiteral("Its keys, text and clicks go to “%1” in the background: it doesn't have to be in front, and your keyboard and mouse stay yours.\nWorks with most ordinary programs; most games don't take it").arg(into));
    m_intoChip->setAccessibleDescription(into.isEmpty() ? QStringLiteral("Sends to the window in front, as real input") : QStringLiteral("Sends to %1 in the background").arg(into));
    m_head->invalidate();  // the chips' new texts: their sizes are asked again, not taken from before
    if (m_panel) m_panel->setFlow(m->name);
    m_info->setText(QStringLiteral("%1 actions").arg(m->actions.size()));
    if (!m_speed->hasFocus()) m_speed->setValue(m->play.speed);
    m_speed->setEnabled(!m->play.max);
    m_max->setChecked(m->play.max);
    if (!m_run && flows()) m_time->setText(QStringLiteral("00:00.000"));
    else if (!m_run) m_time->setText(m->play.max ? QStringLiteral("00:00.000 / max speed") : m->play.frames ? QStringLiteral("frame 1 / %1").arg(qRound64(m_timeline->view->duration()) + 1) : QStringLiteral("00:00.000 / ") + TimelineView::timecode(m_timeline->view->duration() * 100 / qMax(1.0, m->play.speed)));
}

// ------------------------------------------------------------------------------------------------- library
void MacroPage::refreshTree() {
    m_building = true;
    const QString current = m_doc->id();
    QSet<QString> closed;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
        if (QTreeWidgetItem *t = m_tree->topLevelItem(i); t->childCount() && !t->isExpanded()) closed.insert(t->text(0));
    const int scroll = m_tree->verticalScrollBar()->value();
    m_tree->clear();
    const QStringList words = m_search->text().toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QSet<QString> running;
    for (const RunInfo &r : m_c->engine->runs()) running.insert(r.macroId);
    const QString column = lib()->setting(QStringLiteral("custColumn")).toString(), sort = lib()->setting(QStringLiteral("custSort")).toString();
    QFont headFont = Theme::font(Theme::Type::Caption);
    headFont.setWeight(QFont::DemiBold);
    auto section = [&](const QString &t) {
        auto *i = new QTreeWidgetItem(m_tree, {t});
        i->setFlags(Qt::ItemIsEnabled);
        i->setData(0, SectionRole, true);
        i->setFont(0, headFont);
        i->setTextAlignment(0, Qt::AlignLeft | Qt::AlignBottom);
        i->setSizeHint(0, QSize(0, 28));
        i->setData(0, Qt::ForegroundRole, QBrush(Theme::TEXT_DIM));
        i->setData(1, Qt::AccessibleTextRole, t);
        return i;
    };
    auto add = [&](QTreeWidgetItem *parent, const Macro &m) {
        auto *i = parent ? new QTreeWidgetItem(parent, {m.name}) : new QTreeWidgetItem(m_tree, {m.name});
        i->setData(0, IdRole, m.id);
        const bool run = running.contains(m.id);
        // quiet icons: the mark of the open one, a playing one and the key caps carry the colour
        i->setIcon(0, Theme::icon(run ? QStringLiteral("play") : flows() ? QStringLiteral("branch") : QStringLiteral("bolt"), 13, run ? Theme::PLAYHEAD : m.on ? Theme::TEXT_DIM : Theme::TEXT_3));
        if (!m.on) i->setForeground(0, Theme::TEXT_3);
        QString key;
        for (const Trigger &t : m.triggers)
            if (t.on && t.kind == QLatin1String("hotkey") && key.isEmpty()) key = t.p.value("keys").toString();
        const bool isKey = !key.isEmpty();
        if (flows() && key.isEmpty())
            for (const Trigger &t : m.triggers)
                if (t.on && key.isEmpty()) {
                    const Def *d = triggerDefs().find(t.kind);
                    key = t.kind == QLatin1String("time") || t.kind == QLatin1String("schedule") ? t.p.value("at").toString() : d ? d->name : QString();
                    if (key.size() > 14) key = key.left(13) + QStringLiteral("…");
                }
        i->setText(1, column == QLatin1String("plays") ? (m.runs ? QStringLiteral("%1×").arg(m.runs) : QString()) : column == QLatin1String("actions") ? QString::number(m.actions.size()) : column == QLatin1String("none") ? QString() : key);
        i->setData(1, KeyRole, isKey && column != QLatin1String("plays") && column != QLatin1String("actions") && column != QLatin1String("none"));
        i->setForeground(1, Theme::TEXT_DIM);
        i->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        i->setToolTip(0, m.note.simplified());   // a long name shows whole when it's cut off: MacroTree
        i->setData(0, Qt::AccessibleTextRole, m.name + (m.on ? QString() : QStringLiteral(", off")) + (run ? QStringLiteral(", running") : QString()));
        i->setData(0, RunRole, run);
        i->setData(PLAY_COL, Qt::AccessibleTextRole, run ? QStringLiteral("Stop") : QStringLiteral("Play"));
        i->setData(1, Qt::AccessibleTextRole, key.isEmpty() ? QStringLiteral("No hotkey") : key);
        return i;
    };
    QVector<const Macro *> all;
    for (const Macro &m : std::as_const(lib()->macros)) {
        if (m.side != m_side) continue;
        const QString hay = (m.name + QLatin1Char(' ') + m.folder + QLatin1Char(' ') + m.note).toLower();
        bool ok = true;
        for (const QString &w : words) ok &= hay.contains(w);
        if (ok) all.append(&m);
    }
    std::sort(all.begin(), all.end(), [&](const Macro *a, const Macro *b) {
        if (sort == QLatin1String("last") && a->lastRun != b->lastRun) return a->lastRun > b->lastRun;
        if (sort == QLatin1String("plays") && a->runs != b->runs) return a->runs > b->runs;
        if (sort == QLatin1String("new") && a->created != b->created) return a->created > b->created;
        return a->name.compare(b->name, Qt::CaseInsensitive) < 0;
    });
    QTreeWidgetItem *cur = nullptr;
    auto keep = [&](QTreeWidgetItem *i, const Macro *m) {
        if (m->id == current) cur = i;
    };
    if (lib()->setting(QStringLiteral("custFavs"), true).toBool() && std::any_of(all.begin(), all.end(), [](const Macro *m) { return m->favourite; })) {
        auto *f = section(QStringLiteral("Favourites"));
        for (const Macro *m : all)
            if (m->favourite) add(f, *m);
        f->setExpanded(!closed.contains(f->text(0)));
    }
    if (m_tree->topLevelItemCount()) {  // under the favourites, a heading for the rest; dropped on it, macros leave their folder
        auto *rest = section(flows() ? QStringLiteral("All flows") : QStringLiteral("All macros"));
        rest->setData(0, FolderRole, QString());
    }
    for (const QString &f : lib()->allFolders(m_side)) {
        auto *i = new QTreeWidgetItem(m_tree, {f});
        i->setIcon(0, Theme::icon(QStringLiteral("folder"), 13, Theme::TEXT_DIM));
        i->setData(0, FolderRole, f);
        int n = 0, on = 0;
        for (const Macro *m : all)
            if (m->folder == f) {
                keep(add(i, *m), m);
                ++n;
                on += m->on;
            }
        i->setText(1, n && !on ? QStringLiteral("off") : QString::number(n));
        i->setForeground(1, Theme::TEXT_DIM);
        i->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        i->setExpanded(!closed.contains(f) || !words.isEmpty());
        if (!n && !words.isEmpty()) i->setHidden(true);
    }
    for (const Macro *m : all)  // after the folders, as files after folders
        if (m->folder.isEmpty()) keep(add(nullptr, *m), m);
    const qsizetype total = std::count_if(lib()->macros.cbegin(), lib()->macros.cend(), [this](const Macro &m) { return m.side == m_side; });
    m_count->setText(words.isEmpty() ? QString::number(total) : QStringLiteral("%1 of %2").arg(all.size()).arg(total));
    if (cur) m_tree->setCurrentItem(cur);
    m_tree->verticalScrollBar()->setValue(scroll);
    m_building = false;
}

QString MacroPage::selectedFolder() const {
    QTreeWidgetItem *i = m_tree->currentItem();
    if (i && !i->data(0, FolderRole).isValid()) i = i->parent();
    return i ? i->data(0, FolderRole).toString() : QString();
}

void MacroPage::open(const QString &id) {
    if (m_run) m_poll.stop();
    m_run = 0;
    m_list->setRunning(0);
    m_doc->open(id);
    if (auto *m = m_doc->macro()) {
        for (const RunInfo &r : m_c->engine->runs())
            if (r.macroId == id) {
                m_run = r.id;
                follow();
            }
        Q_UNUSED(m)
    }
    refreshTree();
    updateHeader();
}

QString MacroPage::newMacro(const Actions &a, const QString &name) {
    Macro m;
    m.id = newId();
    m.name = lib()->uniqueName(name.isEmpty() ? (flows() ? QStringLiteral("Flow") : QStringLiteral("Macro")) : name);
    m.side = m_side;
    m.folder = selectedFolder();
    m.actions = a;
    m.created = QDateTime::currentSecsSinceEpoch();
    if (!flows()) Custom::apply(lib(), &m);
    if (!a.isEmpty()) m.play.frames = false;  // a recording's times are milliseconds
    lib()->macros.append(m);
    lib()->touch();
    open(m.id);
    return m.id;
}

void MacroPage::duplicate() {
    const Macro *m = m_doc->macro();
    if (!m) return;
    Macro c = *m;
    c.id = newId();
    c.name = lib()->uniqueName(m->name);
    for (Action &a : c.actions) a.uid = Action::nextUid();
    for (Trigger &t : c.triggers) t.id = newId();
    c.triggers.clear();  // two macros on one key is never what's wanted
    c.runs = c.lastRun = 0;
    lib()->macros.append(c);
    lib()->touch();
    open(c.id);
}

void MacroPage::removeMacro() {
    QStringList ids = static_cast<MacroTree *>(m_tree)->ids();
    if (ids.isEmpty() && m_doc->macro()) ids << m_doc->id();
    if (ids.isEmpty()) return;
    const Macro *first = lib()->macro(ids.first());
    const QString what = ids.size() == 1 && first ? QStringLiteral("“%1”").arg(first->name) : QStringLiteral("%1 %2").arg(ids.size()).arg(flows() ? QStringLiteral("flows") : QStringLiteral("macros"));
    if (lib()->setting(QStringLiteral("askDelete"), true).toBool() && QMessageBox::question(this, QStringLiteral("Delete"), QStringLiteral("Delete %1? This can't be undone.").arg(what)) != QMessageBox::Yes) return;
    for (const QString &id : ids) {
        m_c->engine->stopMacro(id);
        lib()->macros.removeIf([&](const Macro &m) { return m.id == id; });
    }
    lib()->touch();
    if (ids.contains(m_doc->id())) openFirst();
}

void MacroPage::openFirst() {
    for (const Macro &m : std::as_const(lib()->macros))
        if (m.side == m_side) return open(m.id);
    open({});
}

// What the check says, in the header.
void MacroPage::recheck() {
    if (!flows()) return;
    const Macro *m = m_doc->macro();
    if (!m) return;
    int e = 0, w = 0, h = 0;
    for (const Finding &f : FlowCheck::check(*m, lib())) (f.level == Finding::Error ? e : f.level == Finding::Warning ? w : h)++;
    QStringList l;
    if (e) l << (e == 1 ? QStringLiteral("1 mistake") : QStringLiteral("%1 mistakes").arg(e));
    if (w) l << (w == 1 ? QStringLiteral("1 warning") : QStringLiteral("%1 warnings").arg(w));
    if (h && !e && !w) l << (h == 1 ? QStringLiteral("1 hint") : QStringLiteral("%1 hints").arg(h));
    m_playChip->setText(l.isEmpty() ? QStringLiteral("Looks fine") : l.join(QStringLiteral(", ")));
    // only when it changes: a style sheet set again on every update can leave the chips beside it squeezed
    if (const QString css = e ? QStringLiteral("color: %1;").arg(Theme::ERROR_.name()) : w ? QStringLiteral("color: %1;").arg(Theme::ACCENT.name()) : QString(); m_playChip->styleSheet() != css) m_playChip->setStyleSheet(css);
    m_inspector->showFindings();
}

void MacroPage::exportDocument() {
    const Macro *m = m_doc->macro();
    if (!m) return;
    const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Write documentation"), QDir::homePath() + QLatin1Char('/') + m->name + QStringLiteral(".html"), QStringLiteral("Web page (*.html)"));
    if (f.isEmpty()) return;
    QSaveFile x(f);
    if (x.open(QIODevice::WriteOnly) && x.write(FlowCheck::document(*m, lib(), m_c->engine->history().of(m->id)).toUtf8()) > 0 && x.commit()) QDesktopServices::openUrl(QUrl::fromLocalFile(f));
    else QMessageBox::warning(this, QStringLiteral("Keyrondo"), QStringLiteral("%1 can't be written: %2").arg(f, x.errorString()));
}

void MacroPage::restoreVersion() {
    Macro *m = m_doc->macro();
    if (!m) return;
    Versions vs(lib()->dir());
    const auto all = vs.list(m->id);
    QDialog d(this);
    d.setWindowTitle(QStringLiteral("Earlier versions of %1").arg(m->name));
    d.resize(760, 480);
    auto *l = new QVBoxLayout(&d);
    l->addWidget(Theme::dim(all.isEmpty() ? QStringLiteral("There are none yet. While you change it, a version is kept every few minutes, the last 60 of them.") : QStringLiteral("What it was like before. The one you go back from is kept as well."), true));
    auto *s = new QSplitter;
    auto *list = new QListWidget, *what = new QListWidget;
    for (const auto &v : all) list->addItem(QStringLiteral("%1   %2 actions").arg(v.at.toString(QStringLiteral("d MMM yyyy, HH:mm"))).arg(v.actions));
    s->addWidget(list);
    s->addWidget(what);
    s->setSizes({280, 480});
    l->addWidget(s, 1);
    auto *b = new QHBoxLayout;
    auto *back = new QPushButton(QStringLiteral("Go back to this one")), *copy = new QPushButton(QStringLiteral("Open it as a copy")), *no = new QPushButton(QStringLiteral("Close"));
    b->addWidget(back);
    b->addWidget(copy);
    b->addStretch(1);
    b->addWidget(no);
    l->addLayout(b);
    back->setEnabled(false);
    copy->setEnabled(false);
    connect(list, &QListWidget::currentRowChanged, &d, [&](int i) {
        what->clear();
        back->setEnabled(i >= 0);
        copy->setEnabled(i >= 0);
        if (i < 0) return;
        const Macro x = Macro::fromJson(vs.load(all[i]));
        const QVector<int> depth = depths(x.actions);
        for (int k = 0; k < x.actions.size(); ++k) {
            const Def *def = actionDefs().find(x.actions[k].type);
            what->addItem(new QListWidgetItem(Theme::icon(def ? def->icon : QString(), 13, Theme::category(def ? def->cat : QString())), QString(depth.value(k) * 3, QLatin1Char(' ')) + actionDefs().summary(x.actions[k].type, x.actions[k].p, lib())));
        }
    });
    connect(no, &QPushButton::clicked, &d, &QDialog::reject);
    connect(back, &QPushButton::clicked, &d, [&] {
        const Macro x = Macro::fromJson(vs.load(all[list->currentRow()]));
        vs.keep(m->id, m->toJson());
        Macro *now = m_doc->macro();
        now->name = x.name;
        now->note = x.note;
        now->triggers = x.triggers;
        now->constraints = x.constraints;
        now->onFail = x.onFail;
        now->limit = x.limit;
        m_doc->apply(QStringLiteral("Earlier version"), x.actions);  // can be undone
        lib()->touch();
        m_inspector->reloadMacro();
        d.accept();
    });
    connect(copy, &QPushButton::clicked, &d, [&] {
        Macro x = Macro::fromJson(vs.load(all[list->currentRow()]));
        x.id = newId();
        x.name = lib()->uniqueName(x.name);
        x.triggers.clear();
        lib()->macros.append(x);
        lib()->touch();
        open(x.id);
        d.accept();
    });
    d.exec();
}

void MacroPage::treeMenu(const QPoint &p) {
    QTreeWidgetItem *i = m_tree->itemAt(p);
    const QStringList ids = static_cast<MacroTree *>(m_tree)->ids();
    QMenu menu;
    if (i && !i->data(0, IdRole).toString().isEmpty()) {
        const QString id = i->data(0, IdRole).toString();
        if (i->data(0, RunRole).toBool()) menu.addAction(QStringLiteral("Stop"), this, [this, id] { m_c->engine->stopMacro(id); });
        else menu.addAction(QStringLiteral("Play"), this, [this, id] { playOrStop(id); });
        menu.addAction(QStringLiteral("Duplicate"), this, &MacroPage::duplicate);
        QMenu *mv = menu.addMenu(QStringLiteral("Move to"));
        auto moveTo = [this, ids](const QString &f) {
            for (const QString &id : ids)
                if (Macro *m = lib()->macro(id)) m->folder = f;
            lib()->touch();
        };
        mv->addAction(QStringLiteral("No folder"), this, [moveTo] { moveTo({}); });
        for (const QString &f : lib()->allFolders(m_side)) mv->addAction(f, this, [moveTo, f] { moveTo(f); });
        mv->addSeparator();
        mv->addAction(QStringLiteral("New folder…"), this, [this, moveTo] {
            const QString f = QInputDialog::getText(this, QStringLiteral("New folder"), QStringLiteral("Name")).trimmed();
            if (!f.isEmpty()) moveTo(f);
        });
        menu.addAction(QStringLiteral("Turn on / off"), this, [this, ids] {
            for (const QString &id : ids)
                if (Macro *m = lib()->macro(id)) m->on = !m->on;
            lib()->touch();
            m_inspector->reloadMacro();
        });
        menu.addSeparator();
        menu.addAction(QStringLiteral("Earlier versions…"), this, &MacroPage::restoreVersion);
        if (flows()) {
            menu.addAction(QStringLiteral("Its runs"), this, [this] { emit wantRuns(m_doc->id()); });
            menu.addAction(QStringLiteral("Write documentation…"), this, &MacroPage::exportDocument);
        }
        menu.addAction(flows() ? QStringLiteral("Move to Gaming") : QStringLiteral("Move to Automation"), this, [this, ids] {
            for (const QString &id : ids)
                if (Macro *m = lib()->macro(id)) m->side = flows() ? QString() : QStringLiteral("auto");
            lib()->touch();
            if (!ids.isEmpty()) emit openOther(ids.first());
            openFirst();
        });
        menu.addSeparator();
        menu.addAction(QStringLiteral("Export…"), this, &MacroPage::exportMacros);
        menu.addAction(QStringLiteral("Export as AutoHotkey script…"), this, &MacroPage::exportAhk);
        menu.addAction(QStringLiteral("Make a desktop shortcut"), this, &MacroPage::makeShortcut);
        menu.addSeparator();
        menu.addAction(QStringLiteral("Delete…"), this, &MacroPage::removeMacro);
    } else {
        menu.addAction(flows() ? QStringLiteral("New flow") : QStringLiteral("New macro"), this, [this] { newMacro(); });
        menu.addAction(QStringLiteral("New folder…"), this, [this] {
            const QString f = QInputDialog::getText(this, QStringLiteral("New folder"), QStringLiteral("Name")).trimmed();
            QStringList own = lib()->ownFolders(m_side);
            if (f.isEmpty() || own.contains(f)) return;
            own.append(f);
            lib()->setOwnFolders(m_side, own);
        });
        const QString f = i ? i->data(0, FolderRole).toString() : QString();
        if (!f.isEmpty()) {
            menu.addSeparator();
            auto all = [this, f](bool on) {
                for (Macro &m : lib()->macros)
                    if (m.folder == f && m.side == m_side) m.on = on;
                lib()->touch();
                m_inspector->reloadMacro();
            };
            menu.addAction(QStringLiteral("Turn all on"), this, [all] { all(true); });
            menu.addAction(QStringLiteral("Turn all off"), this, [all] { all(false); });
            menu.addAction(QStringLiteral("Rename…"), this, [this, f] {
                const QString n = QInputDialog::getText(this, QStringLiteral("Rename folder"), QStringLiteral("Name"), QLineEdit::Normal, f).trimmed();
                if (n.isEmpty()) return;
                for (Macro &m : lib()->macros)
                    if (m.folder == f && m.side == m_side) m.folder = n;
                QStringList own = lib()->ownFolders(m_side);
                own.removeAll(f);
                own.append(n);
                lib()->setOwnFolders(m_side, own);
            });
            menu.addAction(QStringLiteral("Remove folder (keeps its macros)"), this, [this, f] {
                for (Macro &m : lib()->macros)
                    if (m.folder == f && m.side == m_side) m.folder.clear();
                QStringList own = lib()->ownFolders(m_side);
                own.removeAll(f);
                lib()->setOwnFolders(m_side, own);
            });
        }
    }
    menu.exec(m_tree->viewport()->mapToGlobal(p));
}

// ------------------------------------------------------------------------------------------------- editing
void MacroPage::showInsert() {
    const auto r = m_list->rows();
    const QRect v = r.isEmpty() ? QRect(0, 0, 10, 10) : m_list->visualRect(m_list->model()->index(r.last()));
    m_insert->popup(m_list->viewport()->mapToGlobal(QPoint(60, v.bottom() + 4)));
}

void MacroPage::insertAction(const QString &type) {
    if (!m_doc->macro()) newMacro();
    const Def *d = actionDefs().find(type);
    if (!d) return;
    const auto rows = m_list->rows();
    if (d->block == Block::Open && rows.size() > 1) return m_doc->wrap(rows, type);  // around what's selected
    Actions add = Document::withEnd(type);
    for (Action &a : add) Custom::apply(lib(), &a);
    if (m_doc->play().frames)
        for (Action &a : add) a = Frames::converted(a, true, m_doc->play().fps);
    m_doc->insert(m_list->insertRow(), add, QStringLiteral("Insert ") + d->name.toLower());
    m_inspector->showAction();
    m_list->setFocus();
}

void MacroPage::insertMade(const Action &made) {
    if (!m_doc->macro()) newMacro();
    Action a = made;
    if (m_doc->play().frames) a = Frames::converted(a, true, m_doc->play().fps);
    m_doc->insert(m_list->insertRow(), {a}, QStringLiteral("Insert from Tools"));
    m_inspector->showAction();
    m_list->setFocus();
}

void MacroPage::listMenu(const QPoint &g) {
    const auto r = m_list->rows();
    QMenu menu;
    menu.addAction(QStringLiteral("Insert…\tEnter"), this, &MacroPage::showInsert);
    if (!r.isEmpty()) {
        menu.addAction(QStringLiteral("Play from here"), this, [this, r] { play(r.first()); });
        menu.addAction(r.size() == 1 ? QStringLiteral("Play only this") : QStringLiteral("Play only these"), this, [this, r] { play(r.first(), r.last() + 1); });
        menu.addSeparator();
        menu.addAction(QStringLiteral("Cut\tCtrl+X"), m_list, &ActionList::cut);
        menu.addAction(QStringLiteral("Copy\tCtrl+C"), m_list, &ActionList::copy);
    }
    menu.addAction(QStringLiteral("Paste\tCtrl+V"), m_list, &ActionList::paste);
    if (!r.isEmpty()) {
        menu.addAction(QStringLiteral("Duplicate\tCtrl+D"), this, [this, r] {
            Actions a;
            for (const int i : r) {
                Action x = m_doc->actions()[i];
                x.uid = Action::nextUid();
                a.append(x);
            }
            m_doc->insert(r.last() + 1, a, QStringLiteral("Duplicate"));
        });
        menu.addAction(QStringLiteral("Delete\tDel"), this, [this, r] { m_doc->remove(r); });
        menu.addSeparator();
        QMenu *w = menu.addMenu(QStringLiteral("Wrap in"));
        for (const char *t : {"flow.repeat", "flow.foreach", "flow.if", "flow.while", "flow.group", "flow.try", "flow.retry", "flow.random"}) {
            const Def *d = actionDefs().find(QString::fromLatin1(t));
            w->addAction(Theme::icon(d->icon, 14, Theme::category(d->cat)), d->name, this, [this, r, d] { m_doc->wrap(r, d->id); });
        }
        menu.addAction(QStringLiteral("Turn on / off\tCtrl+/"), this, [this, r] { m_doc->toggle(r); });
        menu.addAction(QStringLiteral("Breakpoint\tF9"), this, [this, r] {
            Actions a = m_doc->actions();
            for (const int i : r) a[i].bp = !a[i].bp;
            m_doc->apply(QStringLiteral("Breakpoint"), a);
        });
        if (flows()) {
            menu.exec(g);
            return;
        }
        menu.addSeparator();
        menu.addAction(QStringLiteral("Select all delays"), this, [this] {
            QSet<quint32> s;
            for (const Action &a : m_doc->actions())
                if (a.type == QLatin1String("delay")) s.insert(a.uid);
            m_list->select(s);
        });
        menu.addAction(QStringLiteral("Split into press and release"), this, [this, r] {
            Actions a = m_doc->actions();
            QSet<quint32> sel;
            for (int k = int(r.size()) - 1; k >= 0; --k) {
                const Action x = a[r[k]];
                Actions n;
                if (x.type == QLatin1String("key.tap")) {
                    const Keys::Combo c = Keys::Combo::parse(x.p.value("keys").toString());
                    if (!c.valid()) continue;
                    const auto mods = c.modCodes();
                    for (const Keys::Code m : mods) n.append(Action(QStringLiteral("key.down"), {{"key", Keys::name(m)}}));
                    n.append(Action(QStringLiteral("key.down"), {{"key", Keys::name(c.code)}}));
                    n.append(makeAction(QStringLiteral("delay"), {{"ms", x.p["hold"]}}));
                    n.append(Action(QStringLiteral("key.up"), {{"key", Keys::name(c.code)}}));
                    for (int m = int(mods.size()) - 1; m >= 0; --m) n.append(Action(QStringLiteral("key.up"), {{"key", Keys::name(mods[m])}}));
                } else if (x.type == QLatin1String("mouse.click")) {
                    if (x.p.value("at").toString() == QLatin1String("point")) n.append(makeAction(QStringLiteral("mouse.move"), {{"x", x.p["x"]}, {"y", x.p["y"]}, {"rel", x.p["rel"]}}));
                    n.append(Action(QStringLiteral("mouse.down"), {{"button", x.p["button"]}}));
                    n.append(makeAction(QStringLiteral("delay"), {{"ms", x.p["hold"]}}));
                    n.append(Action(QStringLiteral("mouse.up"), {{"button", x.p["button"]}}));
                } else continue;
                a.removeAt(r[k]);
                for (int i = 0; i < n.size(); ++i) {
                    a.insert(r[k] + i, n[i]);
                    sel.insert(n[i].uid);
                }
            }
            if (!sel.isEmpty()) m_doc->apply(QStringLiteral("Split"), a, sel);
        });
    }
    menu.exec(g);
}

// ------------------------------------------------------------------------------------------------ recording
static RecordOptions storedOptions(Library *l) { return RecordOptions::fromJson(QJsonObject::fromVariantMap(l->setting(QStringLiteral("record")).toMap())); }

void MacroPage::recordButton(bool on) {
    m_recBtn->setText(on ? QStringLiteral("Stop") : QStringLiteral("Record"));
    m_recBtn->setProperty("recording", on);
    m_recBtn->style()->unpolish(m_recBtn);
    m_recBtn->style()->polish(m_recBtn);
}

void MacroPage::record() {
    if (m_hud->busy()) return m_hud->stop();
    m_recordNew = !m_doc->macro();
    m_recording = true;
    recordButton(true);
    m_hud->begin(storedOptions(lib()));
}

void MacroPage::recordNew() {
    if (m_hud->busy()) return m_hud->stop();
    record();
    m_recordNew = true;
}

void MacroPage::recordOptions() {
    RecordDialog d(storedOptions(lib()), this, m_c->engine);
    if (d.exec() == QDialog::Accepted) lib()->setSetting(QStringLiteral("record"), d.options().toJson().toVariantMap());
}

void MacroPage::onRecorded(const Actions &a) {
    recordButton(false);
    if (a.isEmpty()) return emit status(QStringLiteral("Nothing was recorded"));
    const double game = m_c->engine->gameFps();  // of the program in front: the one that was recorded in
    if (m_recordNew) {
        const bool frames = storedOptions(lib()).frames;
        Actions x = a;
        if (frames) {
            Frames::convert(x, true, game > 0 ? game : 60);
            x.removeIf([](const Action &d) { return d.type == QLatin1String("delay") && d.p.value("ms").toDouble() <= 0 && d.p.value("max").toDouble() <= 0; });
        }
        newMacro(x, QStringLiteral("Recording %1").arg(QTime::currentTime().toString(QStringLiteral("HH.mm"))));
        if (Macro *m = m_doc->macro(); m && frames) {
            m->play.frames = true;
            m->play.fps = game > 0 ? game : 60;
            m->play.fpsLive = lib()->liveFrames();
            lib()->touch();
            m_doc->refresh();
            m_inspector->reloadMacro();
        }
    } else {
        Actions x = a;
        if (m_doc->play().frames) Frames::convert(x, true, m_doc->play().fps);
        m_doc->insert(m_list->insertRow(), x, QStringLiteral("Record"));
    }
    emit status(QStringLiteral("%1 actions recorded").arg(a.size()));
    window()->showNormal();
    window()->activateWindow();
}

// ------------------------------------------------------------------------------------------------- playing
void MacroPage::play(int from, int to, bool step) {
    const Macro *m = m_doc->macro();
    if (!m) return;
    if (m_c->engine->blocked()) return emit status(QStringLiteral("%1 is running: macros are off (Macro › Blocked games)").arg(m_c->engine->blockedBy()));
    if (auto r = m_c->engine->run(m_run)) {
        if (r->paused()) r->setPaused(false);
        return;
    }
    m_list->setFailed(0, {});
    const QString id = m->id;
    Engine::Opts o;
    o.source = QStringLiteral("editor");
    o.from = from;
    o.to = to;
    o.debug = true;
    o.startPaused = step;
    // holding a key and letting go of it doesn't exist here: one pass, or the repeats that end by themselves
    o.single = m->play.mode != PlayMode::Count && m->play.mode != PlayMode::Toggle;
    bool hands = !flows();  // a flow that presses nothing needs no window in front
    for (const Action &a : m->actions)
        if (const Def *d = actionDefs().find(a.type)) hands |= d->cat == QLatin1String("Keyboard") || d->cat == QLatin1String("Mouse") || a.type == QLatin1String("clip.copy") || a.type == QLatin1String("va.type");
    if (!m->play.into.isEmpty()) hands = false;  // it sends to its window in the background: Keyrondo may stay in front
    if (m_panel) m_panel->began();
    const double delay = hands ? lib()->setting(QStringLiteral("testDelay"), 0.5).toDouble() : 0;
    const bool back = hands && lib()->setting(QStringLiteral("testBack"), true).toBool() && m_lastWindow;
    if (back) Win::activate(m_lastWindow);
    QTimer::singleShot(int(delay * 1000), this, [this, id, o] {
        m_run = m_c->engine->startMacro(id, o);
        follow();
    });
}

// ▶ or ■ in the list: stops it if it runs, or opens it and plays it as Play (F5) does, with no trigger needed.
void MacroPage::playOrStop(const QString &id) {
    for (const RunInfo &r : m_c->engine->runs())
        if (r.macroId == id) return m_c->engine->stopMacro(id);
    if (id != m_doc->id()) {
        for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
            if ((*it)->data(0, IdRole).toString() == id) {
                m_tree->setCurrentItem(*it);  // opens it
                break;
            }
        if (id != m_doc->id()) open(id);
    }
    play();
}

void MacroPage::pause() {
    if (auto r = m_c->engine->run(m_run)) r->setPaused(!r->paused());
}

void MacroPage::stop() {
    if (m_doc->macro()) m_c->engine->stopMacro(m_doc->id());
}

void MacroPage::stepOnce() {
    if (auto r = m_c->engine->run(m_run)) {
        if (r->paused()) {
            if (m_lastWindow && lib()->setting(QStringLiteral("testBack"), true).toBool()) Win::activate(m_lastWindow);
            r->step();
        } else r->setPaused(true);
    } else play(0, -1, true);
}

// While it runs: the playhead once for each picture of the screen, so that it glides; the rest about 30 times a second.
void MacroPage::follow() {
    Motion::everyFrame(m_poll, this);
    m_poll.start();
}

void MacroPage::poll() {
    const auto r = m_c->engine->run(m_run);
    if (!r) {
        m_poll.stop();
        m_run = 0;
        m_lastUid = 0;
        m_list->setRunning(0);
        m_vars->clear();
        Theme::setGlyph(m_playBtn, QStringLiteral("play"));
        m_timeline->view->setPlayhead(0);
        updateHeader();
        return;
    }
    const quint32 uid = r->currentUid();
    if (uid != m_lastUid) {
        m_lastUid = uid;
        m_uidSince = Clock::us();
    }
    m_list->setRunning(uid);
    const int row = m_doc->rowOf(uid);
    if (row >= 0) {
        const Action &a = m_doc->actions()[row];
        const Def *d = actionDefs().find(a.type);
        Q_UNUSED(d)
        const double dur = Frames::duration(a, m_doc->play());
        double in = r->paused() ? 0 : double(Clock::us() - m_uidSince) / 1000 * r->speed / 100;
        if (m_timeline->view->inFrames()) in = Frames::frames(in, r->shownFps());
        if (!Access::lessMotion()) m_timeline->view->setPlayhead(m_timeline->view->timeOf(row) + qMin(dur, in));
    }
    const qint64 now = Clock::us();
    if (now - m_textAt < 33000) return;
    m_textAt = now;
    if (flows()) m_time->setText(TimelineView::timecode(double(r->elapsedUs()) / 1000));
    else if (m_timeline->view->inFrames()) m_time->setText(QStringLiteral("frame %1 / %2   ·   %3 a second%4").arg(r->frame()).arg(qRound64(m_timeline->view->duration()) + 1).arg(Frames::rate(r->onPictures() ? std::round(r->shownFps()) : r->shownFps()), r->onPictures() ? QStringLiteral(", read") : QString()));
    else m_time->setText(TimelineView::timecode(double(r->elapsedUs()) / 1000) + QStringLiteral(" / ") + TimelineView::timecode(m_timeline->view->duration() * 100 / qMax(1.0, r->speed.load())));
    Theme::setGlyph(m_playBtn, r->paused() ? QStringLiteral("play") : QStringLiteral("loop"));
    QStringList v;
    const QVariantMap vars = r->variables();
    if (m_panel) {
        m_panel->show(vars);
        const auto st = r->stages();
        m_vars->setText((r->paused() ? QStringLiteral("Paused   ") : QString()) + (st.isEmpty() ? QString() : st.last().name));
        return;
    }
    for (auto it = vars.begin(); it != vars.end(); ++it) v << QStringLiteral("%1 = %2").arg(it.key(), Expr::toStr(it.value()).simplified().left(40));
    m_vars->setText((r->paused() ? QStringLiteral("Paused   ") : QString()) + v.join(QStringLiteral("    ")));
}

// ---------------------------------------------------------------------------------------------- import/export
void MacroPage::importFiles(QStringList files) {
    if (files.isEmpty())
        files = QFileDialog::getOpenFileNames(this, QStringLiteral("Import macros"), {},
                                              QStringLiteral("Macros (*.keyrondo *.egmacro *.json *.xml *.cueprofile *.rec *.db);;Keyrondo (*.keyrondo *.egmacro *.json);;Razer Synapse (*.xml);;"
                                                             "Logitech G HUB (settings.db);;Corsair iCUE (*.cueprofile);;TinyTask (*.rec);;All files (*)"));
    QVector<Macro> all;
    QVector<Script> scripts;
    QStringList errors;
    for (const QString &f : std::as_const(files)) {
        QFile file(f);
        QString err;
        if (!file.open(QIODevice::ReadOnly)) {
            errors << QStringLiteral("%1: %2").arg(QFileInfo(f).fileName(), file.errorString());
            continue;
        }
        const QByteArray b = file.read(64 << 20);
        // from other programs too: Razer Synapse, Logitech G HUB, Corsair iCUE, TinyTask
        const QString kind = Interchange::kindOf(f, b);
        QVector<Macro> ms;
        if (kind == QLatin1String("synapse")) ms = Interchange::fromSynapse(b, &err);
        else if (kind == QLatin1String("ghub")) ms = Interchange::fromGHub(f, &err);
        else if (kind == QLatin1String("icue")) ms = Interchange::fromICue(b, &err);
        else if (kind == QLatin1String("tinytask")) ms = Interchange::fromTinyTask(b, QFileInfo(f).completeBaseName(), &err);
        else ms = Library::importMacros(QJsonDocument::fromJson(b).object(), &err, &scripts);
        if (ms.isEmpty()) errors << QStringLiteral("%1: %2").arg(QFileInfo(f).fileName(), err);
        else if (!kind.isEmpty() && !err.isEmpty()) errors << QStringLiteral("%1: %2").arg(QFileInfo(f).fileName(), err);
        all += ms;
    }
    QStringList risky;
    for (const Macro &m : std::as_const(all))
        if (const QStringList r = Library::risks(m); !r.isEmpty()) risky << QStringLiteral("%1 %2.").arg(m.name, r.join(QStringLiteral(", ")));
    if (!risky.isEmpty()) {
        const auto a = QMessageBox::warning(this, QStringLiteral("Import macros"), QStringLiteral("Only import macros you trust. These can do more than press keys:\n\n%1\n\nImport them? They are turned off until you've looked at them.").arg(risky.mid(0, 12).join(QLatin1Char('\n'))), QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        if (a != QMessageBox::Yes) return;
    }
    for (Macro &m : all) {
        m.name = lib()->uniqueName(m.name);
        m.folder = m.folder.isEmpty() ? selectedFolder() : m.folder;
        if (!Library::risks(m).isEmpty()) m.on = false;
        lib()->macros.append(m);
    }
    if (!all.isEmpty()) lib()->scripts += scripts;
    if (!all.isEmpty()) {
        lib()->touch();
        if (all.first().side == m_side) open(all.first().id);
        else emit openOther(all.first().id);
        emit status(QStringLiteral("%1 macros imported").arg(all.size()));
    }
    if (!errors.isEmpty()) QMessageBox::information(this, QStringLiteral("Import macros"), errors.join(QStringLiteral("\n\n")));
}

void MacroPage::importGHub() {
    const QString path = Interchange::ghubSettings();
    if (path.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("Import from Logitech G HUB"),
                                 QStringLiteral("Logitech G HUB's settings weren't found on this PC. If G HUB keeps them somewhere else, choose its settings.db with Import."));
        return;
    }
    importFiles({path});
}

static bool writeFile(QWidget *w, const QString &path, const QByteArray &b) {
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly) && f.write(b) == b.size() && f.commit()) return true;
    QMessageBox::warning(w, QStringLiteral("Keyrondo"), QStringLiteral("%1 can't be written: %2").arg(path, f.errorString()));
    return false;
}

static QString fileName(QString n) { return n.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")), QStringLiteral("_")); }

void MacroPage::exportMacros() {
    QStringList ids = static_cast<MacroTree *>(m_tree)->ids();
    if (ids.isEmpty() && m_doc->macro()) ids << m_doc->id();
    QVector<Macro> ms;
    for (const QString &id : ids)
        if (const Macro *m = lib()->macro(id)) ms.append(*m);
    if (ms.isEmpty()) return;
    const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Export"), QDir::homePath() + QLatin1Char('/') + fileName(ms.size() == 1 ? ms.first().name : QStringLiteral("macros")) + QStringLiteral(".keyrondo"), QStringLiteral("Keyrondo (*.keyrondo)"));
    if (!f.isEmpty() && writeFile(this, f, QJsonDocument(Library::exportMacros(ms, lib()->scripts)).toJson())) emit status(QStringLiteral("Exported to %1").arg(f));
}

void MacroPage::exportAhk() {
    const Macro *m = m_doc->macro();
    if (!m) return;
    const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Export"), QDir::homePath() + QLatin1Char('/') + fileName(m->name) + QStringLiteral(".ahk"), QStringLiteral("AutoHotkey v2 (*.ahk)"));
    if (f.isEmpty()) return;
    int skipped = 0;
    const QString s = Interchange::toAutoHotkey(*m, &skipped);
    if (!writeFile(this, f, "\xEF\xBB\xBF" + s.toUtf8())) return;
    emit status(skipped ? QStringLiteral("Exported; %1 actions have no equivalent and became comments").arg(skipped) : QStringLiteral("Exported to %1").arg(f));
}

void MacroPage::makeShortcut() {
    const Macro *m = m_doc->macro();
    if (!m) return;
    const QString f = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation) + QLatin1Char('/') + fileName(m->name) + QStringLiteral(".lnk");
    if (Win::shortcut(f, QCoreApplication::applicationFilePath(), QStringLiteral("--run \"%1\"").arg(m->id), QStringLiteral("Runs the macro “%1”").arg(m->name))) emit status(QStringLiteral("There's a shortcut on the desktop now"));
}

void MacroPage::saveUi(QSettings &s) {
    const QString k = flows() ? QStringLiteral("flows/") : QStringLiteral("macros/");
    s.setValue(k + QStringLiteral("top"), m_top->saveState());
    s.setValue(k + QStringLiteral("main"), m_main->saveState());
    s.setValue(k + QStringLiteral("open"), m_doc->id());
    s.setValue(k + QStringLiteral("timeline"), timelineVisible());
}

void MacroPage::restoreUi(QSettings &s) {
    const QString k = flows() ? QStringLiteral("flows/") : QStringLiteral("macros/");
    m_top->restoreState(s.value(k + QStringLiteral("top")).toByteArray());
    m_main->restoreState(s.value(k + QStringLiteral("main")).toByteArray());
    setTimelineVisible(s.value(k + QStringLiteral("timeline"), true).toBool());
    const QString id = s.value(k + QStringLiteral("open")).toString();
    if (const Macro *m = lib()->macro(id); m && m->side == m_side) open(id);
    else openFirst();
}

void MacroPage::setTimelineVisible(bool on) {
    QWidget *panel = m_panel ? static_cast<QWidget *>(m_panel) : static_cast<QWidget *>(m_timeline);
    // it comes up from the bottom edge and goes down over it again
    Motion::Change slide(m_main, panel->isVisibleTo(this) != on);
    const QRect was = panel->geometry();
    panel->setVisible(on);
    if (on) slide.panel(Qt::BottomEdge, [panel] { return panel->geometry(); }, true);
    else slide.panel(Qt::BottomEdge, [was] { return was; }, false);
}

bool MacroPage::timelineVisible() const { return m_panel ? m_panel->isVisibleTo(this) : m_timeline->isVisibleTo(this); }
