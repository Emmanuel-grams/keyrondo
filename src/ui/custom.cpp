#include "ui/custom.h"

#include <QColorDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QSlider>
#include <QTabBar>
#include <QTabWidget>
#include <QVBoxLayout>

#include "core/defs.h"
#include "engine/engine.h"
#include "ui/access.h"
#include "ui/framehud.h"

namespace Custom {
QStringList allPages() {
    return {QStringLiteral("macros"), QStringLiteral("bindings"), QStringLiteral("text"), QStringLiteral("tools"), QStringLiteral("activity"), QStringLiteral("devices"), QStringLiteral("flows"), QStringLiteral("recipes"), QStringLiteral("scripts"), QStringLiteral("data"), QStringLiteral("runs"), QStringLiteral("ready"),
            QStringLiteral("assist"), QStringLiteral("akeys"), QStringLiteral("amouse"), QStringLiteral("apad"), QStringLiteral("atry"), QStringLiteral("aprof")};
}

QStringList standardPages() {
    QStringList l = allPages();
    l.removeAll(QStringLiteral("ready"));
    l.insert(1, QStringLiteral("ready"));
    return l;
}

static bool assistPage(const QString &k) { return allPages().indexOf(k) >= 12; }

bool onSide(const QString &k, const QString &side) {
    const QString s = pageSide(k);
    if (side == QLatin1String("assist")) return s == QLatin1String("assist") || k == QLatin1String("devices") || k == QLatin1String("activity");
    return s.isEmpty() || s == side;
}

QString pageSide(const QString &k) {
    if (assistPage(k)) return QStringLiteral("assist");
    if (k == QLatin1String("text") || k == QLatin1String("activity") || k == QLatin1String("devices")) return {};
    if (k == QLatin1String("ready")) return QStringLiteral("game");
    return allPages().indexOf(k) >= 6 ? QStringLiteral("auto") : QStringLiteral("game");
}

QString pageName(const QString &k) {
    static const QHash<QString, QString> names = {{"ready", "Ready-made"}, {"assist", "Overview"}, {"akeys", "Keyboard"}, {"amouse", "Mouse"}, {"apad", "Controller"}, {"atry", "Try it"}, {"aprof", "Profiles"}};
    return names.value(k, k.left(1).toUpper() + k.mid(1));
}

QString pageIcon(const QString &k) {
    static const char *icons[] = {"bolt", "keyboard", "text", "tools", "activity", "game", "branch", "library", "terminal", "variable", "history", "library",
                                  "shield", "keyboard", "mouse", "game", "target", "profile"};
    const int i = int(allPages().indexOf(k));
    return i < 0 ? QString() : QString::fromLatin1(icons[i]);
}

QStringList pages(const Library *lib) {
    QStringList l;
    for (const QString &k : lib->setting(QStringLiteral("custPages")).toStringList())
        if (allPages().contains(k) && !l.contains(k)) l << k;
    if (l.isEmpty()) return standardPages();
    if (!l.contains(QStringLiteral("macros"))) l.prepend(QStringLiteral("macros"));  // without it there's no way to anything
    bool any = false;
    for (const QString &k : std::as_const(l)) any |= pageSide(k) == QLatin1String("auto");
    if (!any) l += allPages().mid(6, 5);  // from a version before there were these
    bool assist = false;
    for (const QString &k : std::as_const(l)) assist |= assistPage(k);
    if (!assist) l += allPages().mid(12);  // … and before Assistance
    if (!l.contains(QStringLiteral("ready")) && !lib->setting(QStringLiteral("custReady")).toBool()) l.insert(l.indexOf(QStringLiteral("macros")) + 1, QStringLiteral("ready"));
    if (!l.contains(QStringLiteral("flows"))) l.insert(l.contains(QStringLiteral("recipes")) ? l.indexOf(QStringLiteral("recipes")) : l.size(), QStringLiteral("flows"));
    return l;
}

QStringList statusItems() { return {QStringLiteral("state"), QStringLiteral("running"), QStringLiteral("profile"), QStringLiteral("front"), QStringLiteral("version")}; }
bool status(const Library *lib, const QString &item) { return !lib->setting(QStringLiteral("custStatusOff")).toStringList().contains(item); }

QStringList standardQuick() {
    return {QStringLiteral("key.tap"), QStringLiteral("key.down"), QStringLiteral("key.up"), QStringLiteral("mouse.click"), QStringLiteral("mouse.move"), QStringLiteral("text.type"), QStringLiteral("delay"), QStringLiteral("flow.repeat"), QStringLiteral("flow.if"), QStringLiteral("run.open"), QStringLiteral("screen.image")};
}

QStringList quickFlows() {
    return {QStringLiteral("xl.open"), QStringLiteral("wd.open"), QStringLiteral("br.open"), QStringLiteral("ol.read"), QStringLiteral("csv.read"), QStringLiteral("el.set"), QStringLiteral("flow.foreach"), QStringLiteral("flow.if"), QStringLiteral("sc.run"), QStringLiteral("sys.notify")};
}

QStringList quick(const Library *lib) {
    const QVariant v = lib->setting(QStringLiteral("custQuick"));
    if (!v.isValid()) return standardQuick();
    QStringList l;
    for (const QString &t : v.toStringList())
        if (actionDefs().find(t) && !l.contains(t) && l.size() < 16) l << t;
    return l;
}

void apply(const Library *lib, Action *a) {
    const double hold = lib->setting(QStringLiteral("newHold"), -1).toDouble(), delay = lib->setting(QStringLiteral("newDelay"), -1).toDouble();
    if (hold >= 0 && (a->type == QLatin1String("key.tap") || a->type == QLatin1String("mouse.click")) && a->p.contains("hold")) a->p["hold"] = hold;
    if (delay >= 0 && a->type == QLatin1String("delay")) a->p["ms"] = delay;
}

void apply(const Library *lib, Macro *m) {
    QJsonObject o = m->play.toJson();
    const auto put = [&](const char *key, const char *to) {
        const QString v = lib->setting(QLatin1String(key)).toString();
        if (!v.isEmpty()) o[QLatin1String(to)] = v;
    };
    put("newMode", "mode");
    put("newAgain", "again");
    put("newUnit", "unit");
    put("newFps", "fpsFrom");
    m->play = Playback::fromJson(o);
    if (m->folder.isEmpty()) m->folder = lib->setting(QStringLiteral("newFolder")).toString().trimmed();
}
}  // namespace Custom

// -------------------------------------------------------------------------------------------- StylePreview
StylePreview::StylePreview(QWidget *parent) : QWidget(parent) {
    setMinimumHeight(180);
    setAccessibleName(QStringLiteral("Preview"));
}

void StylePreview::paintEvent(QPaintEvent *) {
    const Theme::Tones t = Theme::tones(m_s);
    const bool light = m_s.base == QLatin1String("light");
    const double k = m_s.corners == QLatin1String("square") ? 0 : m_s.corners == QLatin1String("round") ? 1.9 : 1;
    const int row = m_s.spacing == QLatin1String("compact") ? 20 : m_s.spacing == QLatin1String("roomy") ? 30 : 25;
    const QColor onAccent = light ? QColor(0xf5, 0xf5, 0xf7) : QColor(0x14, 0x14, 0x14);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
    p.setClipPath(clip);
    p.fillRect(rect(), t.bg);
    QFont f(QStringLiteral("Segoe UI")), b = f;
    f.setPixelSize(12);
    b.setPixelSize(12);
    b.setWeight(QFont::DemiBold);
    // tabs
    const char *tabs[] = {"Macros", "Bindings", "Devices"};
    double x = 12;
    p.setFont(b);
    for (int i = 0; i < 3; ++i) {
        const QString s = QString::fromLatin1(tabs[i]);
        const double w = QFontMetricsF(b).horizontalAdvance(s) + 20;
        p.setPen(i ? t.dim : t.text);
        p.drawText(QRectF(x, 4, w, 24), Qt::AlignCenter, s);
        if (!i) p.fillRect(QRectF(x, 29, w, 2), t.accent);
        x += w + 4;
    }
    p.fillRect(QRectF(0, 31, width(), 1), t.border);
    // the list at the left
    p.fillRect(QRectF(0, 32, 170, height()), t.panel);
    const char *names[] = {"Rapid fire", "Key combo", "Take a break", "Paste as plain text"};
    p.setFont(f);
    for (int i = 0; i < 4; ++i) {
        const QRectF r(8, 40 + i * row, 154, row - 2);
        if (i == 1) {
            p.setPen(Qt::NoPen);
            p.setBrush(t.selected);
            p.drawRoundedRect(r, 4 * k, 4 * k);
        }
        p.setPen(i == 1 ? t.accent : t.text);
        p.drawText(r.adjusted(8, 0, 0, 0), Qt::AlignVCenter, QString::fromLatin1(names[i]));
        p.setPen(t.dim);
        p.drawText(r.adjusted(0, 0, -6, 0), Qt::AlignVCenter | Qt::AlignRight, i == 0 ? QStringLiteral("F8") : i == 1 ? QStringLiteral("M4") : QString());
    }
    // actions
    const double ax = 186;
    for (int i = 0; i < 3; ++i) {
        const QRectF r(ax, 42 + i * (row + 6), 200, row);
        p.setPen(t.dim);
        p.drawText(r, Qt::AlignVCenter, QString::number(i + 1));
        p.setPen(t.text);
        p.drawText(r.adjusted(24, 0, 0, 0), Qt::AlignVCenter, i == 1 ? QStringLiteral("Delay") : QStringLiteral("Press a key"));
        const QRectF cap(ax + 120, r.top() + 2, i == 1 ? 46 : 26, row - 4);
        p.setPen(QPen(t.border, 1));
        p.setBrush(t.panel2);
        p.drawRoundedRect(cap, 4 * k, 4 * k);
        p.setPen(t.text);
        p.drawText(cap, Qt::AlignCenter, i == 0 ? QStringLiteral("Q") : i == 1 ? QStringLiteral("80 ms") : QStringLiteral("E"));
    }
    // controls
    const double cx = 400;
    const auto button = [&](double y, const QString &s, bool main) {
        const QRectF r(cx, y, 100, row + 4);
        p.setPen(QPen(main ? t.accent : t.border, 1));
        p.setBrush(main ? t.accent : t.panel2);
        p.drawRoundedRect(r, qMin(12.0, 4 * k), qMin(12.0, 4 * k));
        p.setPen(main ? onAccent : t.text);
        p.setFont(main ? b : f);
        p.drawText(r, Qt::AlignCenter, s);
    };
    button(42, QStringLiteral("Record"), true);
    button(42 + row + 12, QStringLiteral("Insert"), false);
    p.setFont(f);
    const double cy = 42 + 2 * (row + 12);
    p.setPen(QPen(t.accent, 1));
    p.setBrush(t.accent);
    p.drawRoundedRect(QRectF(cx, cy, 14, 14), 3 * k, 3 * k);
    p.setPen(t.text);
    p.drawText(QRectF(cx + 20, cy - 4, 120, 22), Qt::AlignVCenter, QStringLiteral("On"));
    p.setPen(QPen(t.border, 1));
    p.setBrush(t.field);
    p.drawRoundedRect(QRectF(cx, cy + 22, 100, row), 4 * k, 4 * k);
    p.setPen(t.dim);
    p.drawText(QRectF(cx + 8, cy + 22, 92, row), Qt::AlignVCenter, QStringLiteral("Search"));
    p.setPen(QPen(t.border, 1));
    p.setBrush(Qt::NoBrush);
    p.setClipping(false);
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
}

// ----------------------------------------------------------------------------------------------- OrderList
OrderList::OrderList(const QString &name, bool ticks, QWidget *parent) : QWidget(parent), m_ticks(ticks) {
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    m_list = new QListWidget;
    m_list->setAccessibleName(name);
    l->addWidget(m_list, 1);
    m_buttons = new QVBoxLayout;
    auto *up = Theme::iconButton(QStringLiteral("up"), QStringLiteral("Up"));
    auto *down = Theme::iconButton(QStringLiteral("down"), QStringLiteral("Down"));
    m_buttons->addWidget(up);
    m_buttons->addWidget(down);
    m_buttons->addStretch(1);
    l->addLayout(m_buttons);
    connect(up, &QToolButton::clicked, this, [this] { move(-1); });
    connect(down, &QToolButton::clicked, this, [this] { move(1); });
    connect(m_list, &QListWidget::itemChanged, this, &OrderList::changed);
}

void OrderList::add(const QString &key, const QString &text, const QIcon &icon, bool on) {
    const QSignalBlocker b(m_list);
    auto *i = new QListWidgetItem(icon, text, m_list);
    i->setData(Qt::UserRole, key);
    i->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | (m_ticks ? Qt::ItemIsUserCheckable : Qt::NoItemFlags));
    if (m_ticks) i->setCheckState(on ? Qt::Checked : Qt::Unchecked);
}

QStringList OrderList::keys(bool ticked) const {
    QStringList l;
    for (int i = 0; i < m_list->count(); ++i)
        if (!ticked || !m_ticks || m_list->item(i)->checkState() == Qt::Checked) l << m_list->item(i)->data(Qt::UserRole).toString();
    return l;
}

void OrderList::move(int d) {
    const int r = m_list->currentRow();
    if (r < 0 || r + d < 0 || r + d >= m_list->count()) return;
    {
        const QSignalBlocker b(m_list);
        QListWidgetItem *i = m_list->takeItem(r);
        m_list->insertItem(r + d, i);
        m_list->setCurrentRow(r + d);
    }
    emit changed();
}

// -------------------------------------------------------------------------------------------- CustomDialog
static const struct {
    const char *name, *hex;
} COLOURS[] = {{"Orange", "#ff7a3d"}, {"Red", "#ff5d5d"}, {"Pink", "#ff6fae"}, {"Purple", "#b394ff"}, {"Blue", "#5a9cff"}, {"Cyan", "#3fc7e6"}, {"Teal", "#46c2b0"}, {"Green", "#5fc48a"}, {"Yellow", "#f0c23c"}, {"Grey", "#c8c8d0"}};

CustomDialog::CustomDialog(FormContext *c, QWidget *parent) : QDialog(parent), m_c(c), m_was(Theme::loadStyle(c->lib->dir())), m_now(m_was) {
    setWindowTitle(QStringLiteral("Customise"));
    setMinimumWidth(620);
    Library *lib = c->lib;
    auto *l = new QVBoxLayout(this);
    l->setSpacing(10);
    auto *tabs = new QTabWidget;
    tabs->setDocumentMode(true);
    tabs->tabBar()->setObjectName(QStringLiteral("innerTabs"));
    tabs->tabBar()->setDrawBase(false);
    l->addWidget(tabs);

    QFormLayout *f = nullptr;
    QVBoxLayout *v = nullptr;
    const auto page = [&](const QString &title) {
        auto *w = new QWidget;
        v = new QVBoxLayout(w);
        v->setContentsMargins(4, 12, 4, 4);
        v->setSpacing(10);
        f = new QFormLayout;
        f->setHorizontalSpacing(18);
        f->setVerticalSpacing(10);
        v->addLayout(f);
        tabs->addTab(w, title);
    };
    const auto row = [&](const QString &label, QWidget *w) {
        f->addRow(label, w);
        Access::name(w, label);
    };
    using Choices = QVector<QPair<QString, QString>>;
    const auto combo = [&](const QString &label, const Choices &cs, const QString &now, const std::function<void(const QString &)> &set) {
        auto *b = new QComboBox;
        for (const auto &x : cs) b->addItem(x.second, x.first);
        b->setCurrentIndex(qMax(0, b->findData(now)));
        connect(b, &QComboBox::activated, this, [b, set] { set(b->currentData().toString()); });
        row(label, b);
        return b;
    };
    const auto choose = [&](const QString &label, const char *key, const char *def, const Choices &cs) {
        return combo(label, cs, lib->setting(QLatin1String(key), QLatin1String(def)).toString(), [lib, k = QString::fromLatin1(key)](const QString &x) { lib->setSetting(k, x); });
    };
    const auto tick = [&](const QString &text, const char *key, bool def) {
        auto *b = new QCheckBox(text);
        b->setChecked(lib->setting(QLatin1String(key), def).toBool());
        connect(b, &QCheckBox::toggled, this, [lib, k = QString::fromLatin1(key)](bool on) { lib->setSetting(k, on); });
        f->addRow(b);
        return b;
    };
    const auto number = [&](const QString &label, const char *key, const QString &what) {
        auto *w = new QWidget;
        auto *r = new QHBoxLayout(w);
        r->setContentsMargins(0, 0, 0, 0);
        Param p;
        p.min = -1, p.max = 600000;
        auto *n = new NumField(p);
        const double now = lib->setting(QLatin1String(key), -1).toDouble();
        if (now >= 0) n->setValue(now);
        else n->clear();
        n->setPlaceholderText(QStringLiteral("standard"));
        connect(n, &QLineEdit::textEdited, this, [lib, n, k = QString::fromLatin1(key)](const QString &s) {
            bool ok = false;
            const double x = s.trimmed().toDouble(&ok);
            Q_UNUSED(n)
            lib->setSetting(k, ok && x >= 0 ? qMin(x, 600000.0) : -1.0);
        });
        r->addWidget(n);
        r->addWidget(Theme::dim(what));
        r->addStretch(1);
        row(label, w);
    };
    const auto percent = [&](const QString &label, const char *key, int def) {
        auto *w = new QWidget;
        auto *r = new QHBoxLayout(w);
        r->setContentsMargins(0, 0, 0, 0);
        auto *s = new QSlider(Qt::Horizontal);
        s->setRange(20, 100);
        s->setValue(lib->setting(QLatin1String(key), def).toInt());
        auto *t = Theme::dim(QStringLiteral("%1 %").arg(s->value()));
        t->setMinimumWidth(44);
        connect(s, &QSlider::valueChanged, this, [lib, t, k = QString::fromLatin1(key)](int x) {
            t->setText(QStringLiteral("%1 %").arg(x));
            lib->setSetting(k, x);
        });
        r->addWidget(s, 1);
        r->addWidget(t);
        row(label, w);
    };

    // ---- look
    page(QStringLiteral("Look"));
    combo(QStringLiteral("Background"), {{"dark", QStringLiteral("Dark")}, {"black", QStringLiteral("Black")}, {"soft", QStringLiteral("Soft grey")}, {"light", QStringLiteral("Light")}}, m_now.base, [this](const QString &x) { m_now.base = x, store(); });
    auto *sw = new QWidget;
    auto *sr = new QHBoxLayout(sw);
    sr->setContentsMargins(0, 0, 0, 0);
    sr->setSpacing(4);
    for (const auto &x : COLOURS) {
        auto *b = new QToolButton;
        b->setCheckable(true);
        b->setToolTip(QString::fromLatin1(x.name));
        b->setAccessibleName(QString::fromLatin1(x.name));
        b->setFocusPolicy(Qt::TabFocus);
        b->setProperty("colour", QString::fromLatin1(x.hex));
        b->setFixedSize(26, 26);
        connect(b, &QToolButton::clicked, this, [this, h = QString::fromLatin1(x.hex)] { this->choose(QColor(h)); });
        sr->addWidget(b);
        m_swatches.append(b);
    }
    auto *own = new QPushButton(QStringLiteral("Own…"));
    own->setAutoDefault(false);
    sr->addSpacing(6);
    sr->addWidget(own);
    sr->addStretch(1);
    connect(own, &QPushButton::clicked, this, [this] {
        const QColor x = QColorDialog::getColor(m_now.accent, this, QStringLiteral("Colour"));
        if (x.isValid()) this->choose(x);
    });
    f->addRow(QStringLiteral("Colour"), sw);
    combo(QStringLiteral("Corners"), {{"square", QStringLiteral("Square")}, {"normal", QStringLiteral("Slightly round")}, {"round", QStringLiteral("Round")}}, m_now.corners, [this](const QString &x) { m_now.corners = x, store(); });
    combo(QStringLiteral("Spacing"), {{"compact", QStringLiteral("Compact")}, {"normal", QStringLiteral("Standard")}, {"roomy", QStringLiteral("Roomy")}}, m_now.spacing, [this](const QString &x) { m_now.spacing = x, store(); });
    m_preview = new StylePreview;
    v->addWidget(m_preview);
    v->addWidget(Theme::dim(QStringLiteral("A colour that couldn't be read is shown a little lighter or darker. Size, font, contrast and movement: File › Accessibility."), true));
    v->addStretch(1);

    // ---- window
    page(QStringLiteral("Window"));
    Choices starts{{"macros", QStringLiteral("Macros")}, {"last", QStringLiteral("Where you were last")}};
    for (const QString &k : Custom::allPages().mid(1)) starts.append({k, Custom::pageName(k)});
    choose(QStringLiteral("Sides"), "custSides", "", {{"", QStringLiteral("Gaming and Automation")}, {"game", QStringLiteral("Only Gaming")}, {"auto", QStringLiteral("Only Automation")}});
    choose(QStringLiteral("Page at the start"), "custStart", "macros", starts);
    auto *po = new OrderList(QStringLiteral("Pages"), true);
    po->list()->setFixedHeight(188);
    const QStringList shown = Custom::pages(lib);
    QStringList order = shown;
    for (const QString &k : Custom::allPages())
        if (!order.contains(k)) order << k;
    for (const QString &k : std::as_const(order)) po->add(k, Custom::pageName(k) + (Custom::pageSide(k) == QLatin1String("auto") ? QStringLiteral("   Automation") : QString()), Theme::icon(Custom::pageIcon(k), 14), shown.contains(k));
    connect(po, &OrderList::changed, this, [lib, po] {
        lib->setSetting(QStringLiteral("custReady"), true);
        lib->setSetting(QStringLiteral("custPages"), po->keys(true));
    }, Qt::QueuedConnection);
    row(QStringLiteral("Pages"), po);
    auto *st = new QWidget;
    auto *stl = new QHBoxLayout(st);
    stl->setContentsMargins(0, 0, 0, 0);
    const QPair<const char *, const char *> items[] = {{"state", "Hotkeys"}, {"running", "Running"}, {"profile", "Profile"}, {"front", "Program in front"}, {"version", "Version"}};
    for (const auto &x : items) {
        auto *b = new QCheckBox(QString::fromLatin1(x.second));
        const QString k = QString::fromLatin1(x.first);
        b->setChecked(Custom::status(lib, k));
        connect(b, &QCheckBox::toggled, this, [lib, k](bool on) {
            QStringList off = lib->setting(QStringLiteral("custStatusOff")).toStringList();
            off.removeAll(k);
            if (!on) off << k;
            lib->setSetting(QStringLiteral("custStatusOff"), off);
        });
        stl->addWidget(b);
    }
    stl->addStretch(1);
    f->addRow(QStringLiteral("Line at the bottom"), st);
    tick(QStringLiteral("Always in front of other windows"), "custTop", false);
    choose(QStringLiteral("Click on the tray icon"), "custTray", "open", {{"open", QStringLiteral("Opens Keyrondo")}, {"hotkeys", QStringLiteral("Turns hotkeys on and off")}, {"quick", QStringLiteral("Runs a macro by name")}, {"record", QStringLiteral("Records a macro, and stops recording")}, {"stop", QStringLiteral("Stops every macro")}});
    choose(QStringLiteral("Macros in the tray menu"), "custTraySort", "fav", {{"fav", QStringLiteral("Favourites, then the last played")}, {"recent", QStringLiteral("The last played")}, {"name", QStringLiteral("By name")}, {"only", QStringLiteral("Only favourites")}});
    choose(QStringLiteral("How many"), "custTrayRuns", "20", {{"5", QStringLiteral("5")}, {"10", QStringLiteral("10")}, {"20", QStringLiteral("20")}, {"40", QStringLiteral("40")}});
    v->addStretch(1);

    // ---- macros
    page(QStringLiteral("Macros"));
    choose(QStringLiteral("Sorted by"), "custSort", "name", {{"name", QStringLiteral("Name")}, {"last", QStringLiteral("Last played")}, {"plays", QStringLiteral("Played most")}, {"new", QStringLiteral("Newest")}});
    choose(QStringLiteral("Beside the name"), "custColumn", "key", {{"key", QStringLiteral("Its key")}, {"plays", QStringLiteral("How often it was played")}, {"actions", QStringLiteral("How many actions it has")}, {"none", QStringLiteral("Nothing")}});
    tick(QStringLiteral("Favourites also at the top"), "custFavs", true);
    tick(QStringLiteral("Numbers in front of the actions"), "custNumbers", true);
    tick(QStringLiteral("Ask before a macro is deleted"), "askDelete", true);
    auto *qo = new OrderList(QStringLiteral("Buttons above a macro"), false);
    qo->list()->setFixedHeight(210);
    const auto fill = [qo, lib] {
        qo->list()->clear();
        for (const QString &t : Custom::quick(lib))
            if (const Def *d = actionDefs().find(t)) qo->add(t, d->name, Theme::icon(d->icon, 14, Theme::category(d->cat)), true);
    };
    fill();
    auto *qa = Theme::iconButton(QStringLiteral("add"), QStringLiteral("Add an action"));
    auto *qd = Theme::iconButton(QStringLiteral("close"), QStringLiteral("Remove it"), 12);
    auto *qr = Theme::iconButton(QStringLiteral("undo"), QStringLiteral("As it was at first"));
    qo->buttons()->insertWidget(0, qa);
    qo->buttons()->insertWidget(1, qd);
    qo->buttons()->insertWidget(4, qr);
    const auto save = [lib, qo] { lib->setSetting(QStringLiteral("custQuick"), qo->keys(false)); };
    connect(qo, &OrderList::changed, this, save, Qt::QueuedConnection);
    connect(qa, &QToolButton::clicked, this, [qa, qo, save] {
        if (qo->list()->count() >= 16) return;
        QMenu menu;
        QMenu *sub = nullptr;
        QString cat;
        for (const Def &d : actionDefs().all()) {
            if (d.id.startsWith(QLatin1String("eg.")) || d.block == Block::Close || qo->keys(false).contains(d.id)) continue;
            if (d.cat != cat) sub = menu.addMenu(cat = d.cat);
            sub->addAction(Theme::icon(d.icon, 14, Theme::category(d.cat)), d.name, qa, [qo, save, d] {
                qo->add(d.id, d.name, Theme::icon(d.icon, 14, Theme::category(d.cat)), true);
                save();
            });
        }
        menu.exec(qa->mapToGlobal(QPoint(0, qa->height())));
    });
    connect(qd, &QToolButton::clicked, this, [qo, save] {
        delete qo->list()->currentItem();
        save();
    });
    connect(qr, &QToolButton::clicked, this, [lib, fill] {
        lib->setSetting(QStringLiteral("custQuick"), Custom::standardQuick());
        fill();
    });
    row(QStringLiteral("Buttons above a macro"), qo);
    v->addStretch(1);

    // ---- new things
    page(QStringLiteral("New macros"));
    choose(QStringLiteral("Play"), "newMode", "", {{"", QStringLiteral("Once")}, {"count", QStringLiteral("A number of times")}, {"hold", QStringLiteral("While pressed")}, {"toggle", QStringLiteral("Press to start, press to stop")}});
    choose(QStringLiteral("Started again while running"), "newAgain", "", {{"", QStringLiteral("Ignore it")}, {"restart", QStringLiteral("Start over")}, {"stop", QStringLiteral("Stop")}, {"queue", QStringLiteral("Run again afterwards")}, {"parallel", QStringLiteral("Run side by side")}});
    choose(QStringLiteral("Timing"), "newUnit", "", {{"", QStringLiteral("Milliseconds")}, {"frames", QStringLiteral("Frames")}});
    choose(QStringLiteral("Frame rate"), "newFps", "", {{"", QStringLiteral("The game's")}, {"live", QStringLiteral("Real pictures")}, {"own", QStringLiteral("My own")}});
    auto *folder = new QComboBox;
    folder->addItem(QStringLiteral("The one that's selected"), QString());
    for (const QString &x : lib->allFolders()) folder->addItem(x, x);
    folder->setCurrentIndex(qMax(0, folder->findData(lib->setting(QStringLiteral("newFolder")).toString())));
    connect(folder, &QComboBox::activated, this, [lib, folder] { lib->setSetting(QStringLiteral("newFolder"), folder->currentData().toString()); });
    row(QStringLiteral("Folder"), folder);
    number(QStringLiteral("A key or click is held for"), "newHold", QStringLiteral("ms"));
    number(QStringLiteral("A delay takes"), "newDelay", QStringLiteral("ms"));
    v->addWidget(Theme::dim(QStringLiteral("For what's added from now on; nothing that's there changes. Recordings keep the times that were recorded."), true));
    v->addStretch(1);

    // ---- on the screen
    page(QStringLiteral("On screen"));
    const Choices faces{{"panel", QStringLiteral("Like the window")}, {"dark", QStringLiteral("Dark")}, {"light", QStringLiteral("Light")}, {"accent", QStringLiteral("In the colour")}};
    choose(QStringLiteral("Messages"), "osdFace", "panel", faces);
    percent(QStringLiteral("Opacity of messages"), "osdOpacity", 94);
    auto *test = new QPushButton(QStringLiteral("Try it"));
    test->setAutoDefault(false);
    connect(test, &QPushButton::clicked, this, [this] { emit m_c->engine->showRequested({{"kind", "osd"}, {"text", "This is what a message looks like"}, {"ms", 2500}}); });
    f->addRow(QString(), test);
    const Choices corners{{"topleft", QStringLiteral("Top left")}, {"topright", QStringLiteral("Top right")}, {"bottomleft", QStringLiteral("Bottom left")}, {"bottomright", QStringLiteral("Bottom right")}};
    choose(QStringLiteral("Frame display"), "hudPos", "topleft", corners);
    choose(QStringLiteral("Its size"), "hudSize", "normal", {{"small", QStringLiteral("Small")}, {"normal", QStringLiteral("Standard")}, {"large", QStringLiteral("Large")}});
    choose(QStringLiteral("Its colours"), "hudFace", "panel", faces);
    percent(QStringLiteral("Its opacity"), "hudOpacity", 94);
    auto *hw = new QWidget;
    auto *hl = new QHBoxLayout(hw);
    hl->setContentsMargins(0, 0, 0, 0);
    const QPair<const char *, const char *> parts[] = {{"fps", "Frame rate"}, {"frame", "Frame number"}, {"missed", "Missed frames"}};
    for (const auto &x : parts) {
        auto *b = new QCheckBox(QString::fromLatin1(x.second));
        const QString k = QString::fromLatin1(x.first);
        b->setChecked(!lib->setting(QStringLiteral("hudOff")).toStringList().contains(k));
        connect(b, &QCheckBox::toggled, this, [lib, k](bool on) {
            QStringList off = lib->setting(QStringLiteral("hudOff")).toStringList();
            off.removeAll(k);
            if (!on) off << k;
            lib->setSetting(QStringLiteral("hudOff"), off);
        });
        hl->addWidget(b);
    }
    hl->addStretch(1);
    f->addRow(QStringLiteral("It shows"), hw);
    Choices rec{{"top", QStringLiteral("At the top")}, {"bottom", QStringLiteral("At the bottom")}};
    rec += corners;
    choose(QStringLiteral("Recording panel"), "recPos", "top", rec);
    v->addWidget(Theme::dim(QStringLiteral("Where messages are, how big and how long: File › Accessibility. When the frame display is shown: Macro › Speed of games."), true));
    v->addStretch(1);

    m_note = Theme::dim(QStringLiteral("The look changes when Keyrondo starts again; everything else at once."), true);
    m_again = new QPushButton(QStringLiteral("Start again now"));
    m_again->setAutoDefault(false);
    auto *reset = new QPushButton(QStringLiteral("Standard look"));
    reset->setAutoDefault(false);
    auto *close = new QPushButton(QStringLiteral("Close"));
    close->setProperty("accent", true);
    auto *b = new QHBoxLayout;
    b->addWidget(reset);
    b->addWidget(m_note, 100);
    b->addStretch(1);
    b->addWidget(m_again);
    b->addWidget(close);
    l->addLayout(b);
    connect(reset, &QPushButton::clicked, this, [this, tabs] {
        m_now = Theme::Style();
        const QStringList now{m_now.base, m_now.corners, m_now.spacing};
        int k = 0;
        for (auto *x : tabs->widget(0)->findChildren<QComboBox *>()) x->setCurrentIndex(qMax(0, x->findData(now.value(k++))));
        tabs->setCurrentIndex(0);
        store();
    });
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_again, &QPushButton::clicked, this, [this] {
        accept();
        emit m_c->engine->wantRestart();
    });
    store();
}

void CustomDialog::choose(const QColor &accent) {
    m_now.accent = accent;
    store();
}

void CustomDialog::swatches() {
    for (QToolButton *b : std::as_const(m_swatches)) {
        const QString h = b->property("colour").toString();
        const bool on = QColor(h) == m_now.accent;
        b->setChecked(on);
        b->setStyleSheet(QStringLiteral("QToolButton, QToolButton:checked { background: %1; border: %2px solid %3; border-radius: 13px; }").arg(h).arg(on ? 3 : 1).arg(on ? Theme::TEXT.name() : Theme::BORDER.name()));
    }
}

void CustomDialog::store() {
    if (!(m_now == Theme::loadStyle(m_c->lib->dir()))) Theme::saveStyle(m_c->lib->dir(), m_now);
    swatches();
    m_preview->set(m_now);
    m_note->setVisible(!(m_now == m_was));
    m_again->setVisible(!(m_now == m_was));
}
