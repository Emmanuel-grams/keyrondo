#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QHeaderView>
#include <QMutex>
#include <QPointer>
#include <QRegularExpression>
#include <QScreen>
#include <QVBoxLayout>
#include <thread>

#include "auto/uia.h"
#include "engine/screen.h"
#include "engine/winutil.h"
#include "ui/autopages.h"
#include "ui/popups.h"
#include "ui/theme.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace {
// A frame around what's pointed at, made of four strips that the pointer goes through.
class Frame {
public:
    Frame() {
        for (HWND &h : m_h) {
            h = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE, L"Static", L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, nullptr, nullptr);
            SetLayeredWindowAttributes(h, 0, 230, LWA_ALPHA);
        }
        m_brush = CreateSolidBrush(RGB(Theme::ACCENT.red(), Theme::ACCENT.green(), Theme::ACCENT.blue()));
    }
    ~Frame() {
        for (const HWND h : m_h) DestroyWindow(h);
        DeleteObject(m_brush);
    }
    void at(const QRect &r) {
        if (r == m_r) return;
        m_r = r;
        const int w = 3;
        const QRect s[4] = {QRect(r.left() - w, r.top() - w, r.width() + 2 * w, w), QRect(r.left() - w, r.bottom() + 1, r.width() + 2 * w, w), QRect(r.left() - w, r.top(), w, r.height()), QRect(r.right() + 1, r.top(), w, r.height())};
        for (int i = 0; i < 4; ++i) {
            SetWindowPos(m_h[i], HWND_TOPMOST, s[i].x(), s[i].y(), s[i].width(), s[i].height(), SWP_NOACTIVATE | SWP_SHOWWINDOW);
            const HDC dc = GetDC(m_h[i]);
            RECT c{0, 0, s[i].width(), s[i].height()};
            FillRect(dc, &c, m_brush);
            ReleaseDC(m_h[i], dc);
        }
    }

private:
    HWND m_h[4] = {};
    HBRUSH m_brush = nullptr;
    QRect m_r;
};

// What's under the pointer is asked for on a thread of its own: a program may take its time to answer.
struct Asker {
    std::atomic<bool> quit{false};
    QMutex lock;
    QPoint want;
    Uia::Info info;
    quintptr window = 0;
    bool ok = false;
    std::thread t;
    Asker() {
        t = std::thread([this] {
            QPoint last(-99999, 0);
            while (!quit) {
                Sleep(35);
                QPoint p;
                {
                    QMutexLocker l(&lock);
                    p = want;
                }
                if (p == last) continue;
                last = p;
                Uia::Info i;
                quintptr w = 0;
                const bool good = Uia::at(p, &i, &w);
                QMutexLocker l(&lock);
                ok = good;
                info = i;
                window = w;
            }
        });
    }
    ~Asker() {
        quit = true;
        t.join();
    }
};

PickedElement from(const Uia::Info &i, quintptr window) {
    PickedElement p;
    p.ok = true;
    const Win::Info w = Win::info(window);
    p.win = Win::specFor(w);
    p.type = i.type == QLatin1String("Custom") ? QString() : i.type;
    static const QRegularExpression numbers(QStringLiteral("^\\d+$|^[0-9a-f-]{20,}$|:\\d+|_\\d{4,}"), QRegularExpression::CaseInsensitiveOption);
    const bool stable = !i.id.isEmpty() && !numbers.match(i.id).hasMatch();
    const bool box = i.type == QLatin1String("Edit") || i.type == QLatin1String("Document") || i.type == QLatin1String("ComboBox");
    if (stable && (box || i.name.trimmed().isEmpty() || i.name.size() > 60)) p.id = i.id;
    else if (!i.name.trimmed().isEmpty()) p.name = i.name.left(120);
    else p.id = i.id;
    return p;
}

PickedElement point() {
    // out of the way, without Qt noticing: a dialog stays open
    QVector<HWND> hidden;
    for (QWidget *w : QApplication::topLevelWidgets())
        if (w->isVisible() && w->windowType() != Qt::ToolTip && w->internalWinId()) {
            const HWND h = reinterpret_cast<HWND>(w->winId());
            hidden.append(h);
            ShowWindow(h, SW_HIDE);
        }
    PickedElement out;
    {
        Frame frame;
        Asker ask;
        FloatFrame hud(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus);
        hud.setObjectName(QStringLiteral("hud"));
        hud.setAttribute(Qt::WA_TranslucentBackground);
        hud.setAttribute(Qt::WA_ShowWithoutActivating);
        auto *l = new QVBoxLayout(&hud);
        l->setContentsMargins(18, 10, 18, 10);
        auto *t = new QLabel(QStringLiteral("Point at what you want and press Ctrl.   Esc: cancel"));
        auto *what = Theme::dim({});
        l->addWidget(t);
        l->addWidget(what);
        hud.setFixedWidth(520);
        const QRect s = QGuiApplication::primaryScreen()->availableGeometry();
        hud.move(s.center().x() - 260, s.top() + 24);
        hud.show();
        QEventLoop loop;
        QTimer tick;
        tick.setInterval(40);
        while (GetAsyncKeyState(VK_CONTROL) & 0x8000) Sleep(10);  // it was let go first
        QObject::connect(&tick, &QTimer::timeout, &loop, [&] {
            POINT p;
            GetCursorPos(&p);
            Uia::Info i;
            quintptr win = 0;
            bool ok;
            {
                QMutexLocker lk(&ask.lock);
                ask.want = QPoint(p.x, p.y);
                i = ask.info;
                win = ask.window;
                ok = ask.ok;
            }
            // out of the pointer's way
            const QRect g = hud.geometry();
            if (g.adjusted(-30, -30, 30, 30).contains(QCursor::pos())) hud.move(g.x(), g.y() < s.center().y() ? s.bottom() - hud.height() - 40 : s.top() + 24);
            if (ok) {
                frame.at(i.rect);
                what->setText(QStringLiteral("%1  %2%3").arg(i.type, i.name.isEmpty() ? QStringLiteral("(no name)") : QStringLiteral("“%1”").arg(i.name.simplified().left(48)), i.id.isEmpty() ? QString() : QStringLiteral("   %1").arg(i.id.left(30))));
            }
            if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) loop.quit();
            else if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) && ok) {
                out = from(i, win);
                loop.quit();
            }
        });
        tick.start();
        loop.exec();
        while (GetAsyncKeyState(VK_ESCAPE) & 0x8000) Sleep(10);
    }
    for (const HWND h : hidden) ShowWindow(h, SW_SHOWNA);
    return out;
}
}  // namespace

PickedElement pickElement(QWidget *parent) {
    QDialog d(parent);
    d.setWindowTitle(QStringLiteral("Pick an element"));
    d.resize(720, 540);
    auto *l = new QVBoxLayout(&d);
    l->addWidget(Theme::dim(QStringLiteral("Point at it on the screen, or find it in the tree of a window. Elements inside menus and lists that are closed only appear once those are open."), true));
    auto *top = new QHBoxLayout;
    auto *go = new QPushButton(QStringLiteral("Point at it…"));
    go->setProperty("accent", true);
    auto *wins = new QComboBox;
    wins->setAccessibleName(QStringLiteral("Window"));
    for (const auto &w : Win::list())
        if (w.pid != quint32(QCoreApplication::applicationPid())) wins->addItem(w.title.left(70) + QStringLiteral("   ") + w.exe, double(w.hwnd));
    auto *find = new QLineEdit;
    find->setPlaceholderText(QStringLiteral("Search"));
    find->setClearButtonEnabled(true);
    top->addWidget(go);
    top->addWidget(wins, 1);
    top->addWidget(find);
    l->addLayout(top);
    auto *t = new QTreeWidget;
    t->setHeaderLabels({QStringLiteral("Element"), QStringLiteral("Kind"), QStringLiteral("Automation ID")});
    t->setUniformRowHeights(true);
    t->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    l->addWidget(t, 1);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    l->addWidget(b);
    QVector<Uia::Node> nodes;
    const auto load = [&] {
        t->clear();
        nodes.clear();
        const quintptr w = quintptr(wins->currentData().toDouble());
        if (!w) return;
        QApplication::setOverrideCursor(Qt::WaitCursor);
        nodes = Uia::tree(w);
        QVector<QTreeWidgetItem *> up;
        for (int i = 0; i < nodes.size(); ++i) {
            const Uia::Node &n = nodes[i];
            up.resize(n.depth);
            auto *x = new QTreeWidgetItem({n.info.name.simplified().isEmpty() ? QStringLiteral("–") : n.info.name.simplified().left(90), n.info.type, n.info.id});
            x->setData(0, Qt::UserRole, i);
            x->setForeground(1, Theme::TEXT_DIM);
            x->setForeground(2, Theme::TEXT_DIM);
            if (n.info.off || !n.info.enabled) x->setForeground(0, Theme::TEXT_DIM);
            if (up.isEmpty()) t->addTopLevelItem(x);
            else up.last()->addChild(x);
            up.append(x);
        }
        t->expandAll();
        QApplication::restoreOverrideCursor();
    };
    QObject::connect(wins, &QComboBox::currentIndexChanged, &d, load);
    QObject::connect(find, &QLineEdit::textChanged, &d, [&](const QString &s) {
        const QString want = s.trimmed().toLower();
        std::function<bool(QTreeWidgetItem *)> walk = [&](QTreeWidgetItem *x) {
            bool any = want.isEmpty() || (x->text(0) + QLatin1Char(' ') + x->text(1) + QLatin1Char(' ') + x->text(2)).toLower().contains(want);
            for (int i = 0; i < x->childCount(); ++i) any |= walk(x->child(i));
            x->setHidden(!any);
            return any;
        };
        for (int i = 0; i < t->topLevelItemCount(); ++i) walk(t->topLevelItem(i));
    });
    PickedElement out;
    const auto take = [&] {
        const QTreeWidgetItem *x = t->currentItem();
        if (!x) return;
        out = from(nodes[x->data(0, Qt::UserRole).toInt()].info, quintptr(wins->currentData().toDouble()));
        d.accept();
    };
    QObject::connect(b, &QDialogButtonBox::accepted, &d, take);
    QObject::connect(t, &QTreeWidget::itemDoubleClicked, &d, take);
    QObject::connect(b, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    QObject::connect(go, &QPushButton::clicked, &d, [&] {
        const PickedElement p = point();
        if (!p.ok) return;
        out = p;
        d.accept();
    });
    QTimer::singleShot(0, &d, load);
    return d.exec() == QDialog::Accepted ? out : PickedElement();
}

QString pickOnPage(FormContext *c, QWidget *parent, const QString &start) {
    QDialog d(parent);
    d.setWindowTitle(QStringLiteral("Pick on a page"));
    d.setMinimumWidth(520);
    auto *l = new QVBoxLayout(&d);
    l->addWidget(Theme::dim(QStringLiteral("Keyrondo's own browser opens the page. Sign in or go where you need to, then click the element. To go somewhere else first, press Esc on the page: clicks work as usual until you press “Pick” again."), true));
    auto *h = new QHBoxLayout;
    auto *url = new QLineEdit(start);
    url->setPlaceholderText(QStringLiteral("Address. Empty: the page that's open"));
    auto *go = new QPushButton(QStringLiteral("Pick"));
    go->setProperty("accent", true);
    go->setDefault(true);
    h->addWidget(url, 1);
    h->addWidget(go);
    l->addLayout(h);
    auto *say = Theme::dim({}, true);
    l->addWidget(say);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Cancel);
    l->addWidget(b);
    QString out;
    quint64 run = 0;
    bool first = true;
    QObject::connect(b, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    QObject::connect(go, &QPushButton::clicked, &d, [&] {
        if (run) return;
        Macro m;
        m.id = QStringLiteral("pick-") + newId();
        m.name = QStringLiteral("Pick on a page");
        const QString u = url->text().trimmed();
        m.actions = {makeAction(QStringLiteral("br.open"), {{"url", first && !u.isEmpty() ? u : QString()}, {"end", "leave"}}), makeAction(QStringLiteral("br.pick"), {{"var", "found"}}), makeAction(QStringLiteral("flow.return"), {{"value", "found"}})};
        first = false;
        say->setText(QStringLiteral("Click the element in the browser…"));
        go->setEnabled(false);
        run = c->engine->startProgram(std::make_shared<Program>(Program::compile(m)), {});
        if (!run) {
            say->setText(QStringLiteral("It can't be started now"));
            go->setEnabled(true);
        }
    });
    QObject::connect(c->engine, &Engine::runEnded, &d, [&](quint64 id, const QString &, const QString &err, quint32) {
        if (id != run || !run) return;
        run = 0;
        go->setEnabled(true);
        const QString v = Expr::toStr(c->engine->resultOf(id));
        if (!err.isEmpty()) say->setText(err);
        else if (v.isEmpty()) say->setText(QStringLiteral("Nothing was picked. Go where you need to, then press “Pick”."));
        else {
            out = v;
            d.accept();
        }
    }, Qt::QueuedConnection);
    d.exec();
    if (run) c->engine->stopRun(run);
    return out;
}
