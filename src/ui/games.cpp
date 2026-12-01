#include "ui/games.h"

#include <QCheckBox>
#include <QDirIterator>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QShortcut>
#include <QVBoxLayout>

#include "engine/engine.h"
#include "engine/winutil.h"
#include "ui/theme.h"

GamesDialog::GamesDialog(FormContext *c, QWidget *parent) : QDialog(parent), m_c(c) {
    setWindowTitle(QStringLiteral("Blocked games"));
    setAcceptDrops(true);
    resize(620, 620);
    auto *l = new QVBoxLayout(this);
    l->setSpacing(10);
    m_on = new QCheckBox(QStringLiteral("Turn macros off while one of these games is running"));
    QFont f = m_on->font();
    f.setPointSizeF(f.pointSizeF() + 1);
    f.setBold(true);
    m_on->setFont(f);
    l->addWidget(m_on);
    l->addWidget(Theme::dim(QStringLiteral("Running macros stop, hotkeys, bindings, text snippets, triggers and recording are off, and the keyboard and mouse hooks are taken out. It all comes back when the game closes."), true));
    m_state = new QLabel;
    m_state->setStyleSheet(QStringLiteral("color: %1; font-weight: 600;").arg(Theme::ACCENT.name()));
    l->addWidget(m_state);
    m_list = new QTreeWidget;
    m_list->setRootIsDecorated(false);
    m_list->setUniformRowHeights(true);
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_list->setHeaderLabels({QStringLiteral("Game"), QStringLiteral("Executable")});
    m_list->header()->setStretchLastSection(true);
    m_list->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    m_list->setColumnWidth(0, 260);
    m_list->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    m_list->setToolTip(QStringLiteral("Untick a game to leave macros on in it. Double-click its name to change it. Drop .exe files here."));
    l->addWidget(m_list, 1);
    auto *r = new QHBoxLayout;
    auto *file = new QPushButton(QStringLiteral("Add a game's .exe…"));
    file->setProperty("accent", true);
    auto *open = new QPushButton(QStringLiteral("Add a running program"));
    auto *name = new QPushButton(QStringLiteral("Add by name…"));
    m_remove = new QPushButton(QStringLiteral("Remove"));
    for (auto *b : {file, open, name, m_remove}) {
        b->setAutoDefault(false);
        r->addWidget(b);
    }
    l->addLayout(r);
    m_note = Theme::dim({}, true);
    l->addWidget(m_note);
    m_quit = new QCheckBox(QStringLiteral("Quit Keyrondo when one of these games starts"));
    m_quit->setToolTip(QStringLiteral("It has to be started again afterwards"));
    l->addWidget(m_quit);
    l->addWidget(Theme::dim(QStringLiteral("This keeps macros from going off by accident. It hides nothing: a game's anti-cheat can still see that Keyrondo is running. Quitting before a competitive game is the safest."), true));
    auto *b = new QHBoxLayout;
    auto *standard = new QPushButton(QStringLiteral("Bring back the standard list"));
    auto *close = new QPushButton(QStringLiteral("Close"));
    close->setDefault(true);
    standard->setAutoDefault(false);
    b->addWidget(standard);
    b->addStretch(1);
    b->addWidget(close);
    l->addLayout(b);

    m_on->setChecked(c->lib->blockGames());
    m_quit->setChecked(c->lib->setting(QStringLiteral("blockQuit")).toBool());
    fill(c->lib->games());
    state();
    connect(m_on, &QCheckBox::toggled, this, [this](bool on) {
        m_c->lib->setSetting(QStringLiteral("blockGames"), on);
        state();
    });
    connect(m_quit, &QCheckBox::toggled, this, [this](bool on) { m_c->lib->setSetting(QStringLiteral("blockQuit"), on); });
    connect(m_list, &QTreeWidget::itemChanged, this, [this] { store(); });
    connect(m_list, &QTreeWidget::itemSelectionChanged, this, [this] { m_remove->setEnabled(!m_list->selectedItems().isEmpty()); });
    m_remove->setEnabled(false);
    connect(file, &QPushButton::clicked, this, [this] {
        addFiles(QFileDialog::getOpenFileNames(this, QStringLiteral("Choose a game's executable"), {}, QStringLiteral("Programs and shortcuts (*.exe *.lnk)")));
    });
    connect(open, &QPushButton::clicked, this, [this, open] {
        QMenu menu;
        QStringList seen;
        for (const auto &w : Win::list()) {
            if (w.exe.isEmpty() || seen.contains(w.exe) || w.pid == quint32(QCoreApplication::applicationPid())) continue;
            seen << w.exe;
            menu.addAction(w.exe + QStringLiteral("     ") + w.title.left(45), this, [this, w] {
                if (!add({w.exe, w.title.left(60), true})) m_note->setText(QStringLiteral("%1 is on the list already.").arg(w.exe));
            });
        }
        if (menu.isEmpty()) menu.addAction(QStringLiteral("No programs with a window"))->setEnabled(false);
        menu.exec(open->mapToGlobal(QPoint(0, open->height())));
    });
    connect(name, &QPushButton::clicked, this, [this] {
        const QString e = Library::gameExe(QInputDialog::getText(this, QStringLiteral("Add a game"), QStringLiteral("The name of its executable, for example game.exe")));
        if (!e.isEmpty() && !add({e, QFileInfo(e).completeBaseName(), true})) m_note->setText(QStringLiteral("%1 is on the list already.").arg(e));
    });
    auto remove = [this] {
        const auto sel = m_list->selectedItems();
        qDeleteAll(sel);
        store();
    };
    connect(m_remove, &QPushButton::clicked, this, remove);
    connect(new QShortcut(QKeySequence::Delete, m_list, nullptr, nullptr, Qt::WidgetShortcut), &QShortcut::activated, this, remove);
    connect(standard, &QPushButton::clicked, this, [this] {
        int n = 0;
        for (const Game &g : Library::standardGames()) n += add(g);  // what you added yourself stays
        m_note->setText(n ? QStringLiteral("%1 games are back.").arg(n) : QStringLiteral("All of them are on the list."));
    });
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    connect(c->engine, &Engine::stateChanged, this, &GamesDialog::state, Qt::QueuedConnection);
}

void GamesDialog::fill(const QVector<Game> &games) {
    m_busy = true;
    m_list->clear();
    for (const Game &g : games) {
        auto *i = new QTreeWidgetItem(m_list, {g.name, g.exe});
        i->setFlags(i->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsEditable);
        i->setCheckState(0, g.on ? Qt::Checked : Qt::Unchecked);
    }
    m_busy = false;
}

void GamesDialog::store() {
    if (m_busy) return;
    QVector<Game> v;
    m_busy = true;
    for (int k = 0; k < m_list->topLevelItemCount(); ++k) {
        QTreeWidgetItem *i = m_list->topLevelItem(k);
        const QString exe = Library::gameExe(i->text(1));
        if (exe.isEmpty()) continue;
        if (exe != i->text(1)) i->setText(1, exe);
        v.append({exe, i->text(0).trimmed(), i->checkState(0) == Qt::Checked});
    }
    m_busy = false;
    m_c->lib->setGames(v);
    state();
}

void GamesDialog::state() {
    m_list->setEnabled(m_on->isChecked());
    m_quit->setEnabled(m_on->isChecked());
    m_state->setVisible(m_c->engine->blocked());
    if (m_c->engine->blocked()) m_state->setText(QStringLiteral("%1 is running: macros are off now.").arg(m_c->engine->blockedBy()));
}

bool GamesDialog::add(const Game &g) {
    for (int k = 0; k < m_list->topLevelItemCount(); ++k)
        if (m_list->topLevelItem(k)->text(1).compare(g.exe, Qt::CaseInsensitive) == 0) {
            m_list->setCurrentItem(m_list->topLevelItem(k));
            return false;
        }
    m_busy = true;
    auto *i = new QTreeWidgetItem(m_list, {g.name, g.exe});
    i->setFlags(i->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsEditable);
    i->setCheckState(0, g.on ? Qt::Checked : Qt::Unchecked);
    m_list->setCurrentItem(i);
    m_list->scrollToItem(i);
    m_busy = false;
    store();
    return true;
}

QVector<Game> GamesDialog::fromFile(const QString &path0) {
    QFileInfo fi(path0);
    if (fi.suffix().compare(QLatin1String("lnk"), Qt::CaseInsensitive) == 0) fi = QFileInfo(fi.symLinkTarget());
    QVector<Game> v;
    if (fi.suffix().compare(QLatin1String("exe"), Qt::CaseInsensitive) != 0) return v;
    v.append({fi.fileName(), fi.completeBaseName(), true});
    if (fi.fileName().contains(QLatin1String("-Shipping"), Qt::CaseInsensitive)) return v;
    // Unreal games start a small program that starts the real one, further down in the folder
    QElapsedTimer t;
    t.start();
    const int base = int(fi.absolutePath().count(QLatin1Char('/')));
    QDirIterator it(fi.absolutePath(), {QStringLiteral("*-Shipping.exe")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext() && t.elapsed() < 1500 && v.size() < 4) {
        const QFileInfo x(it.next());
        if (x.absolutePath().count(QLatin1Char('/')) - base > 6) continue;
        v.append({x.fileName(), fi.completeBaseName(), true});
    }
    return v;
}

int GamesDialog::addFiles(const QStringList &files) {
    int added = 0;
    QStringList also, old, bad;
    for (const QString &f : files) {
        const auto games = fromFile(f);
        if (games.isEmpty()) bad << QFileInfo(f).fileName();
        for (int i = 0; i < games.size(); ++i) {
            if (add(games[i])) {
                ++added;
                if (i) also << games[i].exe;
            } else if (!i) old << games[i].exe;
        }
    }
    QStringList n;
    if (added) n << QStringLiteral("%1 added.").arg(added);
    if (!also.isEmpty()) n << QStringLiteral("The chosen file only starts the game, so the game itself is on the list as well: %1.").arg(also.join(QStringLiteral(", ")));
    if (!old.isEmpty()) n << QStringLiteral("On the list already: %1.").arg(old.join(QStringLiteral(", ")));
    if (!bad.isEmpty()) n << QStringLiteral("Not a program: %1.").arg(bad.join(QStringLiteral(", ")));
    m_note->setText(n.join(QLatin1Char(' ')));
    return added;
}

void GamesDialog::dragEnterEvent(QDragEnterEvent *e) {
    if (e->mimeData()->hasUrls()) e->acceptProposedAction();
}

void GamesDialog::dropEvent(QDropEvent *e) {
    QStringList files;
    for (const QUrl &u : e->mimeData()->urls())
        if (u.isLocalFile()) files << u.toLocalFile();
    addFiles(files);
}
