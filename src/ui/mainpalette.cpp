// What "Find anything" offers: the commands of the menus, the pages, the tools, the macros and flows,
// the ready-made ones and recipes, and the actions to put into what's open.
#include <QMenu>
#include <QPointer>
#include <QSettings>

#include "auto/recipes.h"
#include "core/defs.h"
#include "ui/custom.h"
#include "ui/mainwindow.h"
#include "ui/theme.h"

static QSettings paletteSettings(Library *lib) { return QSettings(lib->dir() + QStringLiteral("/window.ini"), QSettings::IniFormat); }

void MainWindow::findAnything() {
    if (!m_palette) {
        m_palette = new CommandPalette(this, [this] { return paletteItems(); });
        m_palette->setRecent(paletteSettings(m_lib).value(QStringLiteral("palette/recent")).toStringList());
        connect(m_palette, &CommandPalette::used, this, [this] { paletteSettings(m_lib).setValue(QStringLiteral("palette/recent"), m_palette->recent()); });
    }
    if (m_palette->isVisible()) return m_palette->hide();
    bringUp();
    m_palette->open();
}

QVector<PaletteItem> MainWindow::paletteItems() {
    QVector<PaletteItem> out;
    const auto plain = [](QString t) {
        t = t.section(QLatin1Char('\t'), 0, 0);
        t.remove(QLatin1Char('&'));
        if (t.endsWith(QStringLiteral("…"))) t.chop(1);
        return t.trimmed();
    };

    // ---- the menus: every command there is, with its keys
    static const QHash<QString, QString> menuIcon = {{"File", "file"}, {"Edit", "edit"}, {"Macro", "bolt"}, {"View", "window"}, {"Help", "question"}};
    for (QAction *top : m_mainMenu->actions()) {
        QMenu *menu = top->menu();
        if (!menu) continue;
        emit menu->aboutToShow();  // what's ticked, as it is now
        const QString where = plain(top->text());
        const std::function<void(QMenu *, const QString &)> walk = [&](QMenu *m, const QString &path) {
            for (QAction *a : m->actions()) {
                if (a->isSeparator() || !a->isVisible()) continue;
                if (a->menu()) {
                    walk(a->menu(), path + QStringLiteral(" › ") + plain(a->text()));
                    continue;
                }
                if (!a->isEnabled()) continue;
                PaletteItem it;
                it.title = plain(a->text());
                if (it.title.isEmpty()) continue;
                const QString tab = a->text().section(QLatin1Char('\t'), 1);
                it.keys = !a->shortcut().isEmpty() ? a->shortcut().toString(QKeySequence::NativeText) : tab;
                it.detail = path + (a->isCheckable() ? (a->isChecked() ? QStringLiteral(" · on") : QStringLiteral(" · off")) : QString());
                it.icon = Theme::icon(menuIcon.value(where, QStringLiteral("menu")), 16);
                it.boost = 6;
                it.id = QStringLiteral("menu:") + path + QLatin1Char('/') + it.title;
                QPointer<QAction> act(a);
                it.act = [act] {
                    if (act) act->trigger();
                };
                if (it.title == QLatin1String("Find anything")) continue;
                out << it;
            }
        };
        walk(menu, where);
    }

    // ---- the tools
    if (QTreeWidget *t = m_tools->list())
        for (int g = 0; g < t->topLevelItemCount(); ++g) {
            QTreeWidgetItem *group = t->topLevelItem(g);
            const auto one = [&](QTreeWidgetItem *x, const QString &groupName) {
                const QString key = x->data(0, Qt::UserRole).toString();
                if (key.isEmpty()) return;
                PaletteItem it;
                it.title = x->text(0);
                it.detail = groupName.isEmpty() ? QStringLiteral("Tool") : QStringLiteral("Tool · ") + groupName;
                it.icon = Theme::icon(QStringLiteral("tools"), 16);
                it.boost = 4;
                it.id = QStringLiteral("tool:") + key;
                it.act = [this, key] {
                    setPage(QStringLiteral("tools"));
                    m_tools->select(key);
                };
                out << it;
            };
            if (group->childCount() == 0) one(group, {});
            for (int k = 0; k < group->childCount(); ++k) one(group->child(k), group->text(0));
        }

    // ---- the macros and flows: open one, or run it
    for (const Macro &m : std::as_const(m_lib->macros)) {
        const bool flow = m.flow();
        const QString id = m.id, kind = flow ? QStringLiteral("Flow") : QStringLiteral("Macro");
        PaletteItem open;
        open.title = m.name;
        open.detail = kind + (m.folder.isEmpty() ? QString() : QStringLiteral(" · ") + m.folder) + (m.on ? QString() : QStringLiteral(" · off"));
        open.icon = Theme::icon(flow ? QStringLiteral("branch") : QStringLiteral("bolt"), 16);
        open.boost = 3;
        open.id = QStringLiteral("open:") + id;
        open.act = [this, id] { openMacro(id); };
        out << open;
        PaletteItem run = open;
        run.title = QStringLiteral("Run “%1”").arg(m.name);
        run.detail = kind + QStringLiteral(" · run it now");
        run.icon = Theme::icon(QStringLiteral("play"), 16);
        run.boost = 0;
        run.id = QStringLiteral("run:") + id;
        run.act = [this, id] {
            Engine::Opts o;
            o.source = QStringLiteral("Find anything");
            m_e->startMacro(id, o);
        };
        out << run;
    }

    // ---- ready-made macros and recipes
    for (const QString &side : {QStringLiteral("game"), QStringLiteral("auto")}) {
        const bool game = side == QLatin1String("game");
        for (const Recipe *r : ready(side)) {
            PaletteItem it;
            it.title = r->name;
            it.detail = (game ? QStringLiteral("Ready-made · ") : QStringLiteral("Recipe · ")) + r->cat;
            it.icon = Theme::icon(QStringLiteral("library"), 16);
            it.boost = -2;
            it.id = (game ? QStringLiteral("ready:") : QStringLiteral("recipe:")) + r->id;
            const QString rid = r->id;
            it.act = [this, rid, game] {
                setPage(game ? QStringLiteral("ready") : QStringLiteral("recipes"));
                (game ? m_ready : m_recipes)->choose(rid);
            };
            out << it;
        }
    }

    // ---- actions, into the macro or flow that's open
    for (const Def &d : actionDefs().all()) {
        if (d.id.isEmpty() || d.id == QLatin1String("flow.end") || d.id == QLatin1String("br.pick")) continue;
        PaletteItem it;
        it.title = QStringLiteral("Add “%1”").arg(d.name);
        it.detail = QStringLiteral("Action · ") + d.cat;
        it.icon = Theme::icon(d.icon, 16, Theme::category(d.cat), Theme::category(d.cat));
        it.boost = -4;
        it.id = QStringLiteral("action:") + d.id;
        const QString type = d.id;
        const bool autoOnly = d.side == QLatin1String("auto");
        it.act = [this, type, autoOnly] {
            if (autoOnly && !automation()) setSide(true);
            setPage(automation() ? QStringLiteral("flows") : QStringLiteral("macros"));
            cur()->insertAction(type);
        };
        out << it;
    }
    return out;
}
