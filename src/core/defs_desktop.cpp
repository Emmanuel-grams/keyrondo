// Actions: windows, programs, screen, clipboard, files, web and system.
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QSaveFile>
#include <QTimer>
#include <thread>

#include "core/defs.h"
#include "engine/run.h"
#include "engine/screen.h"
#include "engine/winutil.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

using namespace P;
using J = const QJsonObject &;
using LibP = const Library *;

static bool lit(J p, const char *k, const char *v) { return p.value(QLatin1String(k)).toString() == QLatin1String(v); }

static Win::Hwnd windowParam(Run &run, J p) {
    const QString spec = run.text(p, "win");
    const Win::Hwnd h = spec.trimmed().isEmpty() ? run.front() : Win::find(spec);
    if (!h) throw RunError{QStringLiteral("there's no window “%1”").arg(spec)};
    return h;
}

// Runs a program and waits for it, in a way that can be stopped.
static QByteArray runProcess(Run &run, QProcess &pr, double timeoutMs, int *code) {
    pr.setProcessChannelMode(QProcess::MergedChannels);
    pr.start();
    if (!pr.waitForStarted(10000)) throw RunError{QStringLiteral("%1 can't be started: %2").arg(pr.program(), pr.errorString())};
    const qint64 due = timeoutMs > 0 ? Clock::us() + qint64(timeoutMs * 1000) : -1;
    QByteArray out;
    while (!pr.waitForFinished(30)) {
        out += pr.readAll();
        if (pr.state() == QProcess::NotRunning) break;
        const bool late = due >= 0 && Clock::us() > due;
        if (run.stopped() || late) {
            pr.kill();
            pr.waitForFinished(2000);
            run.check();
            if (late) throw RunError{QStringLiteral("%1 took too long").arg(QFileInfo(pr.program()).fileName())};
        }
    }
    out += pr.readAll();
    if (code) *code = pr.exitCode();
    return out;
}

static QString decode(const QByteArray &b) {
    auto utf = QStringDecoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString s = utf(b);
    if (!utf.hasError()) return s;
    // console programs write in the PC's own code page
    const int n = MultiByteToWideChar(CP_OEMCP, 0, b.constData(), int(b.size()), nullptr, 0);
    QString w(n, Qt::Uninitialized);
    MultiByteToWideChar(CP_OEMCP, 0, b.constData(), int(b.size()), reinterpret_cast<wchar_t *>(w.data()), n);
    return w;
}

static QByteArray http(Run &run, const QString &method, const QUrl &url, const QString &headers, const QByteArray &body, double timeoutS, int *status) {
    if (!url.isValid() || (url.scheme() != QLatin1String("http") && url.scheme() != QLatin1String("https"))) throw RunError{QStringLiteral("“%1” isn't a web address").arg(url.toString())};
    QNetworkAccessManager nam;
    QNetworkRequest rq(url);
    rq.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Keyrondo"));
    rq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    rq.setTransferTimeout(int(qMax(1.0, timeoutS) * 1000));
    if (!body.isEmpty()) rq.setHeader(QNetworkRequest::ContentTypeHeader, body.trimmed().startsWith('{') || body.trimmed().startsWith('[') ? QStringLiteral("application/json") : QStringLiteral("application/x-www-form-urlencoded"));
    for (const QString &l : headers.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const int i = int(l.indexOf(QLatin1Char(':')));
        if (i > 0) rq.setRawHeader(l.left(i).trimmed().toUtf8(), l.mid(i + 1).trimmed().toUtf8());
    }
    QNetworkReply *rp = nam.sendCustomRequest(rq, method.toUtf8(), body);
    QEventLoop loop;
    QObject::connect(rp, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (run.stopped()) rp->abort();
    });
    poll.start(50);
    if (!rp->isFinished()) loop.exec();
    run.check();
    const int st = rp->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status) *status = st;
    const QByteArray data = rp->readAll();
    if (!st) throw RunError{rp->errorString()};
    return data;
}

void D::desktop(Registry &r) {
    using Exec = std::function<void(Run &, const Action &)>;
    auto add = [&](const char *id, const char *name, const char *cat, const char *icon, const Params &ps, const Summary &sum, const Exec &run, const char *tip = "") {
        Def d;
        d.id = QLatin1String(id);
        d.name = QString::fromUtf8(name);
        d.cat = QString::fromUtf8(cat);
        d.icon = QLatin1String(icon);
        d.tip = QString::fromUtf8(tip);
        d.params = ps;
        d.summary = sum;
        d.run = run;
        r.add(d);
    };
    const Param win = of(PT::Window, "win", "Window").hint("Part of its title, exe:name.exe, class:Name or re:pattern. Empty: the window in front");

    // ---- windows
    add("win.focus", "Bring a window to the front", "Windows", "window", {win}, [](J p, LibP) { return D::win(p); },
        [](Run &run, const Action &a) {
            if (!Win::activate(windowParam(run, a.p))) throw RunError{QStringLiteral("the window can't be brought to the front")};
        });
    add("win.wait", "Wait for a window", "Windows", "wait",
        {win, choice("for", "Until it", {{"exists", "Is open"}, {"active", "Is in front"}, {"closed", "Is closed"}}), num("timeout", "Give up after", 10).sfx("s").hint("0: wait for as long as it takes"), check("focus", "Then bring it to the front").when("for=exists")},
        [](J p, LibP) { return QStringLiteral("%1 %2").arg(D::win(p), lit(p, "for", "active") ? QStringLiteral("in front") : lit(p, "for", "closed") ? QStringLiteral("closed") : QStringLiteral("open")); },
        [](Run &run, const Action &a) {
            const QString spec = run.text(a.p, "win");
            const double t = run.num(a.p, "timeout", 10);
            const bool ok = run.waitUntil(t > 0 ? t * 1000 : -1, 60, [&] {
                if (lit(a.p, "for", "active")) return Win::matches(Win::info(Win::active()), spec);
                return (Win::find(spec) != 0) != lit(a.p, "for", "closed");
            });
            if (!ok) throw RunError{QStringLiteral("gave up waiting for “%1”").arg(spec)};
            if (run.flag(a.p, "focus") && lit(a.p, "for", "exists")) Win::activate(Win::find(spec));
        });
    add("win.state", "Minimise, maximise, close…", "Windows", "window",
        {win, choice("to", "Do", {{"minimize", "Minimise"}, {"maximize", "Maximise"}, {"restore", "Restore"}, {"close", "Close"}, {"hide", "Hide"}, {"show", "Show"}, {"top", "Keep on top"}, {"untop", "Don't keep on top"}, {"toggletop", "Keep on top: on / off"}})},
        [](J p, LibP) { return QStringLiteral("%1: %2").arg(D::pick(actionDefs(), "win.state", p, "to"), D::win(p)); },
        [](Run &run, const Action &a) {
            const Win::Hwnd h = windowParam(run, a.p);
            const QString t = run.raw(a.p, "to");
            if (t == QLatin1String("close")) Win::close(h);
            else if (t == QLatin1String("top") || t == QLatin1String("untop")) Win::setTop(h, t == QLatin1String("top"));
            else if (t == QLatin1String("toggletop")) Win::setTop(h, !Win::isTop(h));
            else Win::setState(h, t);
        });
    add("win.move", "Move or resize a window", "Windows", "resize",
        {win, choice("to", "Where", {{"custom", "These numbers"}, {"left", "Left half"}, {"right", "Right half"}, {"top", "Top half"}, {"bottom", "Bottom half"}, {"center", "Centre"}, {"full", "Whole screen"}}),
         num("x", "Left").when("to=custom"), num("y", "Top").when("to=custom"), num("w", "Width", 800).when("to=custom").hint("0: keep"), num("h", "Height", 600).when("to=custom").hint("0: keep")},
        [](J p, LibP) { return lit(p, "to", "custom") ? QStringLiteral("%1 → %2, %3").arg(D::win(p), D::n(p, "x"), D::n(p, "y")) : QStringLiteral("%1 → %2").arg(D::win(p), D::pick(actionDefs(), "win.move", p, "to").toLower()); },
        [](Run &run, const Action &a) {
            const Win::Hwnd h = windowParam(run, a.p);
            const QString t = run.raw(a.p, "to");
            const QRect now = Win::info(h).rect;
            MONITORINFO mi{};
            mi.cbSize = sizeof mi;
            GetMonitorInfoW(MonitorFromWindow(reinterpret_cast<HWND>(h), MONITOR_DEFAULTTONEAREST), &mi);
            const QRect s(QPoint(mi.rcWork.left, mi.rcWork.top), QSize(mi.rcWork.right - mi.rcWork.left, mi.rcWork.bottom - mi.rcWork.top));
            if (t == QLatin1String("custom")) {
                const int w = run.integer(a.p, "w"), hh = run.integer(a.p, "h");
                Win::moveTo(h, QRect(run.integer(a.p, "x"), run.integer(a.p, "y"), w > 0 ? w : now.width(), hh > 0 ? hh : now.height()), true, w > 0 || hh > 0);
                return;
            }
            QRect x = s;
            if (t == QLatin1String("left")) x.setWidth(s.width() / 2);
            else if (t == QLatin1String("right")) x.setLeft(s.x() + s.width() / 2);
            else if (t == QLatin1String("top")) x.setHeight(s.height() / 2);
            else if (t == QLatin1String("bottom")) x.setTop(s.y() + s.height() / 2);
            else if (t == QLatin1String("center")) x = QRect(s.center() - QPoint(now.width() / 2, now.height() / 2), now.size());
            Win::moveTo(h, x, true, t != QLatin1String("center"));
        });
    add("win.opacity", "Window opacity", "Windows", "window", {win, num("pct", "Opacity", 80).sfx("%").range(10, 100)}, [](J p, LibP) { return QStringLiteral("%1 → %2 %").arg(D::win(p), D::n(p, "pct")); },
        [](Run &run, const Action &a) { Win::setOpacity(windowParam(run, a.p), run.integer(a.p, "pct", 100)); });
    add("win.info", "Read a window's details", "Windows", "info", {win}, [](J p, LibP) { return D::win(p); },
        [](Run &run, const Action &a) {
            const auto i = Win::info(windowParam(run, a.p));
            run.setVar(QStringLiteral("win_title"), i.title);
            run.setVar(QStringLiteral("win_exe"), i.exe);
            run.setVar(QStringLiteral("win_x"), double(i.rect.x()));
            run.setVar(QStringLiteral("win_y"), double(i.rect.y()));
            run.setVar(QStringLiteral("win_w"), double(i.rect.width()));
            run.setVar(QStringLiteral("win_h"), double(i.rect.height()));
        },
        "Sets win_title, win_exe, win_x, win_y, win_w and win_h");
    add("win.send", "Type into a background window", "Windows", "text",
        {win, choice("what", "Send", {{"text", "Text"}, {"key", "A key"}}), lines("text", "Text").when("what=text"), of(PT::Key, "key", "Key").when("what=key")},
        [](J p, LibP) { return QStringLiteral("%1 ← %2").arg(D::win(p), lit(p, "what", "key") ? D::str(p, "key") : D::txt(p, "text")); },
        [](Run &run, const Action &a) {
            const Win::Hwnd h = windowParam(run, a.p);
            bool ok;
            if (lit(a.p, "what", "key")) {
                const Keys::Code c = Keys::fromName(run.raw(a.p, "key"));
                if (!c) throw RunError{QStringLiteral("no key was chosen")};
                ok = Win::postKeys(h, Keys::vk(c), true);
                run.sleep(20, false);
                ok &= Win::postKeys(h, Keys::vk(c), false);
            } else ok = Win::postText(h, run.text(a.p, "text"));
            if (!ok) throw RunError{QStringLiteral("the window doesn't accept it (it may run as administrator)")};
        },
        "Without bringing it to the front. Works with most ordinary programs; not with games");
    add("win.click", "Click in a background window", "Windows", "mouse", {win, choice("button", "Button", {{"LButton", "Left"}, {"RButton", "Right"}, {"MButton", "Middle"}}), point("", "Position"), num("times", "Clicks", 1).range(1, 1000)},
        [](J p, LibP) { return QStringLiteral("%1 at %2").arg(D::win(p), D::pt(p, "")); },
        [](Run &run, const Action &a) {
            const Win::Hwnd h = windowParam(run, a.p);
            // positions are measured from the window's corner, like everywhere else
            const QPoint c = QPoint(run.integer(a.p, "x"), run.integer(a.p, "y")) + Win::info(h).rect.topLeft() - Win::clientOrigin(h);
            if (!Win::postClick(h, c, run.raw(a.p, "button"), run.integer(a.p, "times", 1))) throw RunError{QStringLiteral("the window doesn't accept it (it may run as administrator)")};
        },
        "Without moving the pointer");
    const Param uiName = text("name", "Name").hint("The text on the button, link, box…"), uiType = [] {
        Param p = of(PT::Editable, "type", "Kind", QString());
        for (const char *t : {"", "Button", "Link", "CheckBox", "Edit", "MenuItem", "ListItem", "Tab", "ComboBox", "RadioButton", "TreeItem", "Text", "Image"}) p.options.append({QString::fromLatin1(t), QString::fromLatin1(t)});
        return p;
    }();
    add("ui.click", "Click a button or link by name", "Windows", "target",
        {of(PT::Pick, "pick", "", QJsonValue()), win, uiName, uiType, text("id", "Automation ID"), choice("how", "How", {{"press", "Press it directly"}, {"click", "Click it with the mouse"}}), num("timeout", "Give up after", 5).sfx("s")},
        [](J p, LibP) { return QStringLiteral("%1 in %2").arg(D::txt(p, "name"), D::win(p)); },
        [](Run &run, const Action &a) {
            QPoint at;
            QString err = QStringLiteral("the window isn't open");
            const bool press = !lit(a.p, "how", "click");
            const bool ok = run.waitUntil(run.num(a.p, "timeout", 5) * 1000, 200, [&] {
                const QString spec = run.text(a.p, "win");
                const Win::Hwnd h = spec.trimmed().isEmpty() ? run.front() : Win::find(spec);
                return h && Win::uiClick(h, run.text(a.p, "name"), run.raw(a.p, "type"), run.text(a.p, "id"), press, &at, &err);
            });
            if (!ok) throw RunError{QStringLiteral("“%1”: %2").arg(run.text(a.p, "name"), err)};
            if (!press) {
                run.out().moveTo(at.x(), at.y());
                run.sleep(20, false);
                run.press(Keys::mouse(Keys::LButton), true);
                run.sleep(20, false);
                run.press(Keys::mouse(Keys::LButton), false);
            }
        },
        "Finds it through Windows' accessibility features, so it works wherever it is");
    add("ui.text", "Read a box or label by name", "Windows", "text", {of(PT::Pick, "pick", "", QJsonValue()), win, uiName, uiType, text("id", "Automation ID"), of(PT::Var, "var", "Store it in", QStringLiteral("text"))},
        [](J p, LibP) { return QStringLiteral("%1 = %2").arg(D::str(p, "var"), D::txt(p, "name")); },
        [](Run &run, const Action &a) {
            QString out, err;
            if (!Win::uiText(windowParam(run, a.p), run.text(a.p, "name"), run.raw(a.p, "type"), run.text(a.p, "id"), &out, &err)) throw RunError{err};
            run.setVar(run.raw(a.p, "var"), out);
        });

    // ---- programs
    add("run.open", "Open a program, file or website", "Programs", "open",
        {of(PT::File, "path", "What").hint("A program, a file, a folder or an address"), text("args", "Arguments"), of(PT::Folder, "dir", "Start in"), choice("show", "Window", {{"normal", "Normal"}, {"min", "Minimised"}, {"max", "Maximised"}, {"hide", "Hidden"}}), check("admin", "As administrator"), check("wait", "Wait until it's closed")},
        [](J p, LibP) { return D::file(p, "path"); },
        [](Run &run, const Action &a) {
            const QString path = run.text(a.p, "path").trimmed(), args = run.text(a.p, "args"), dir = run.text(a.p, "dir");
            if (path.isEmpty()) throw RunError{QStringLiteral("nothing to open")};
            SHELLEXECUTEINFOW se{};
            se.cbSize = sizeof se;
            se.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
            se.lpVerb = run.flag(a.p, "admin") ? L"runas" : nullptr;
            se.lpFile = reinterpret_cast<const wchar_t *>(path.utf16());
            se.lpParameters = args.isEmpty() ? nullptr : reinterpret_cast<const wchar_t *>(args.utf16());
            se.lpDirectory = dir.isEmpty() ? nullptr : reinterpret_cast<const wchar_t *>(dir.utf16());
            se.nShow = lit(a.p, "show", "min") ? SW_SHOWMINNOACTIVE : lit(a.p, "show", "max") ? SW_SHOWMAXIMIZED : lit(a.p, "show", "hide") ? SW_HIDE : SW_SHOWNORMAL;
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            const BOOL ok = ShellExecuteExW(&se);
            const DWORD e = GetLastError();
            CoUninitialize();
            if (!ok) throw RunError{e == ERROR_CANCELLED ? QStringLiteral("cancelled") : QStringLiteral("“%1” can't be opened: %2").arg(path, qt_error_string(int(e)))};
            if (!se.hProcess) return;
            if (run.flag(a.p, "wait")) {
                HANDLE hs[2] = {se.hProcess, run.stopSig.handle()};
                WaitForMultipleObjects(2, hs, FALSE, INFINITE);
            }
            CloseHandle(se.hProcess);
            run.check();
        });
    add("run.command", "Run a command or script", "Programs", "terminal",
        {choice("shell", "With", {{"cmd", "Command Prompt"}, {"powershell", "PowerShell"}, {"python", "Python"}, {"ahk", "AutoHotkey"}}), of(PT::Code, "code", "Commands").hint("Taken as they are. Variables are in the environment as EG_name"),
         check("wait", "Wait for it and keep its output", true), of(PT::Var, "var", "Output in", QStringLiteral("output")).when("wait=true"), num("timeout", "Give up after", 60).sfx("s").when("wait=true").hint("0: wait for as long as it takes"), of(PT::Folder, "dir", "Start in"), check("fail", "An exit code other than 0 is an error").when("wait=true")},
        [](J p, LibP) { return QStringLiteral("%1: %2").arg(D::pick(actionDefs(), "run.command", p, "shell"), D::str(p, "code").section(QLatin1Char('\n'), 0, 0)); },
        [](Run &run, const Action &a) {
            const QString code = run.raw(a.p, "code"), shell = run.raw(a.p, "shell");
            const QString sys = qEnvironmentVariable("SystemRoot", QStringLiteral("C:/Windows")) + QStringLiteral("/System32");  // not whatever PATH finds first
            QString prog, ext;
            QStringList args;
            if (shell == QLatin1String("powershell")) prog = sys + QStringLiteral("/WindowsPowerShell/v1.0/powershell.exe"), ext = QStringLiteral("ps1"), args = QStringList{QStringLiteral("-NoProfile"), QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"), QStringLiteral("-File")};
            else if (shell == QLatin1String("python")) prog = QStringLiteral("python.exe"), ext = QStringLiteral("py"), args = QStringList{QStringLiteral("-X"), QStringLiteral("utf8")};
            else if (shell == QLatin1String("ahk")) {
                ext = QStringLiteral("ahk");
                const QString pf = qEnvironmentVariable("ProgramFiles");
                for (const QString &c : {pf + QStringLiteral("/AutoHotkey/v2/AutoHotkey64.exe"), pf + QStringLiteral("/AutoHotkey/AutoHotkey.exe"), pf + QStringLiteral("/AutoHotkey/AutoHotkeyU64.exe")})
                    if (prog.isEmpty() && QFileInfo::exists(c)) prog = c;
                if (prog.isEmpty()) throw RunError{QStringLiteral("AutoHotkey isn't installed")};
            } else prog = sys + QStringLiteral("/cmd.exe"), ext = QStringLiteral("cmd"), args = QStringList{QStringLiteral("/d"), QStringLiteral("/c")};
            // a file rather than an argument, so that no quoting can go wrong
            QDir tmp(QDir::tempPath() + QStringLiteral("/Keyrondo"));
            tmp.mkpath(QStringLiteral("."));
            const QString file = tmp.filePath(QStringLiteral("run-%1-%2.%3").arg(run.id).arg(Clock::us()).arg(ext));
            QFile f(file);
            if (!f.open(QIODevice::WriteOnly)) throw RunError{f.errorString()};
            if (ext == QLatin1String("ps1") || ext == QLatin1String("ahk")) f.write("\xEF\xBB\xBF");
            QString body = code;
            if (ext == QLatin1String("cmd")) body = QStringLiteral("@echo off\r\nchcp 65001 >nul\r\n") + body.replace(QLatin1Char('\n'), QLatin1String("\r\n"));
            if (ext == QLatin1String("ps1")) body.prepend(QStringLiteral("[Console]::OutputEncoding = [Text.Encoding]::UTF8\n"));
            f.write(body.toUtf8());
            f.close();
            args << QDir::toNativeSeparators(file);
            QProcess pr;
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
            const QVariantMap vars = run.variables();
            for (auto it = vars.begin(); it != vars.end(); ++it) env.insert(QStringLiteral("EG_") + it.key(), Expr::toStr(it.value()));
            pr.setProcessEnvironment(env);
            pr.setProgram(prog);
            pr.setArguments(args);
            if (const QString d = run.text(a.p, "dir"); !d.isEmpty()) pr.setWorkingDirectory(d);
            pr.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *c) { c->flags |= CREATE_NO_WINDOW; });
            if (!run.flag(a.p, "wait")) {
                if (!pr.startDetached()) throw RunError{QStringLiteral("%1 can't be started").arg(prog)};
                return;  // the script has to outlive this run; the folder is emptied when Keyrondo starts
            }
            struct Remove {
                QString f;
                ~Remove() { QFile::remove(f); }
            } rm{file};
            int rc = 0;
            const QString out = decode(runProcess(run, pr, run.num(a.p, "timeout", 60) * 1000, &rc)).replace(QLatin1String("\r\n"), QLatin1String("\n"));
            run.setVar(run.raw(a.p, "var"), out.endsWith(QLatin1Char('\n')) ? out.chopped(1) : out);
            run.setVar(QStringLiteral("exitcode"), double(rc));
            if (rc && run.flag(a.p, "fail")) throw RunError{QStringLiteral("the command failed (%1): %2").arg(rc).arg(out.trimmed().left(200))};
        });
    add("proc.kill", "Close a program", "Programs", "close", {of(PT::Exe, "exe", "Program"), check("force", "End it at once, without saving")}, [](J p, LibP) { return D::str(p, "exe"); },
        [](Run &run, const Action &a) {
            const QString exe = run.text(a.p, "exe").trimmed();
            if (exe.isEmpty()) throw RunError{QStringLiteral("no program was chosen")};
            Win::kill(exe, run.flag(a.p, "force"));
        });

    // ---- screen
    const Param area = of(PT::Region, "area", "Area").hint("Empty: all screens");
    const Param then = choice("then", "Then", {{"none", "Nothing"}, {"move", "Move there"}, {"click", "Click it"}, {"double", "Double-click it"}, {"right", "Right-click it"}});
    const Param fail = choice("fail", "If it isn't there", {{"error", "Stop with an error"}, {"continue", "Carry on"}, {"stop", "Stop quietly"}});
    const auto act = [](Run &run, J p, QPoint c) {
        run.setVar(QStringLiteral("found_x"), double(c.x()));
        run.setVar(QStringLiteral("found_y"), double(c.y()));
        const QString t = run.raw(p, "then");
        if (t == QLatin1String("none")) return;
        run.out().moveTo(c.x(), c.y());
        if (t == QLatin1String("move")) return;
        run.sleep(15, false);
        const Keys::Code b = Keys::mouse(t == QLatin1String("right") ? Keys::RButton : Keys::LButton);
        for (int i = 0; i < (t == QLatin1String("double") ? 2 : 1); ++i) {
            if (i) run.sleep(60, false);
            run.press(b, true);
            run.sleep(20, false);
            run.press(b, false);
        }
    };
    const auto missing = [](Run &, J p, const char *what) {
        if (lit(p, "fail", "stop")) throw StopRun{};
        if (!lit(p, "fail", "continue")) throw RunError{QString::fromUtf8(what)};
    };
    add("screen.image", "Find a picture", "Screen", "image",
        {of(PT::Image, "img", "Picture"), area, num("score", "Match", 90).sfx("%").range(10, 100), num("tol", "Tolerance", 25).range(0, 255).hint("How far the colours may be off"), check("scales", "Also other sizes"), num("timeout", "Keep looking for", 5).sfx("s"), then, fail, of(PT::Var, "var", "Store whether it's there in")},
        [](J p, LibP) { return QStringLiteral("Find a picture%1").arg(lit(p, "then", "click") ? QStringLiteral(" and click it") : QString()); },
        [act, missing](Run &run, const Action &a) {
            const QImage needle = imageParam(a.p, "img");
            const QRect reg = regionParam(run, a.p, "area");
            Screen::Match m;
            run.waitUntil(run.num(a.p, "timeout", 5) * 1000, 60, [&] {
                m = Screen::findImage(Screen::grab(reg), needle, run.num(a.p, "score", 90) / 100, run.integer(a.p, "tol", 25), run.flag(a.p, "scales"), run.stopFlag());
                return m.found();
            });
            run.setVar(run.raw(a.p, "var"), m.found());
            if (m.found()) act(run, a.p, m.rect.center() + reg.topLeft());
            else missing(run, a.p, "the picture isn't on the screen");
        },
        "Waits for it, then can move to it or click it. Sets found_x and found_y");
    add("screen.color", "Find a colour", "Screen", "color", {of(PT::Color, "color", "Colour", QStringLiteral("#FF7A3D")), area, num("tol", "Tolerance", 10).range(0, 255), num("timeout", "Keep looking for", 5).sfx("s"), then, fail, of(PT::Var, "var", "Store whether it's there in")},
        [](J p, LibP) { return QStringLiteral("Find %1").arg(D::str(p, "color")); },
        [act, missing](Run &run, const Action &a) {
            const QRgb c = colorParam(run, a.p, "color");
            const QRect reg = regionParam(run, a.p, "area");
            QPoint at;
            const bool ok = run.waitUntil(run.num(a.p, "timeout", 5) * 1000, 30, [&] { return Screen::findColor(Screen::grab(reg), c, run.integer(a.p, "tol", 10), &at); });
            run.setVar(run.raw(a.p, "var"), ok);
            if (ok) act(run, a.p, at + reg.topLeft());
            else missing(run, a.p, "the colour isn't on the screen");
        });
    add("screen.text", "Find text", "Screen", "text", {text("text", "Text"), area, num("timeout", "Keep looking for", 5).sfx("s"), then, fail, of(PT::Var, "var", "Store whether it's there in")},
        [](J p, LibP) { return QStringLiteral("Find %1").arg(D::txt(p, "text")); },
        [act, missing](Run &run, const Action &a) {
            const QString want = run.text(a.p, "text").simplified().toLower();
            if (want.isEmpty()) throw RunError{QStringLiteral("no text was given")};
            const QRect reg = regionParam(run, a.p, "area");
            const int words = int(want.count(QLatin1Char(' '))) + 1;
            QRect hit;
            run.waitUntil(run.num(a.p, "timeout", 5) * 1000, 250, [&] {
                const auto o = Screen::ocr(Screen::grab(reg));
                if (!o.error.isEmpty()) throw RunError{o.error};
                for (int i = 0; i < o.words.size(); ++i) {  // as many words in a row as the text has
                    QString s;
                    QRect rc;
                    for (int k = i; k < qMin<qsizetype>(o.words.size(), i + words); ++k) {
                        s += (s.isEmpty() ? QString() : QStringLiteral(" ")) + o.words[k].text.toLower();
                        rc = rc.united(o.words[k].rect);
                    }
                    if (s.contains(want)) {
                        hit = rc;
                        return true;
                    }
                }
                return false;
            });
            run.setVar(run.raw(a.p, "var"), !hit.isEmpty());
            if (!hit.isEmpty()) act(run, a.p, hit.center() + reg.topLeft());
            else missing(run, a.p, "the text isn't on the screen");
        },
        "Reads the screen with Windows' text recognition");
    add("screen.read", "Read text from the screen", "Screen", "text", {area, of(PT::Var, "var", "Store it in", QStringLiteral("text"))}, [](J p, LibP) { return QStringLiteral("%1 = text on screen").arg(D::str(p, "var")); },
        [](Run &run, const Action &a) {
            const auto o = Screen::ocr(Screen::grab(regionParam(run, a.p, "area")));
            if (!o.error.isEmpty()) throw RunError{o.error};
            run.setVar(run.raw(a.p, "var"), o.text);
        });
    add("screen.pixel", "Read a pixel's colour", "Screen", "color", {point("", "Position"), choice("rel", "Measured from", {{"screen", "The screen"}, {"window", "The active window"}, {"cursor", "The pointer"}}), of(PT::Var, "var", "Store it in", QStringLiteral("color"))},
        [](J p, LibP) { return QStringLiteral("%1 = pixel at %2").arg(D::str(p, "var"), D::pt(p, "")); },
        [](Run &run, const Action &a) { run.setVar(run.raw(a.p, "var"), Screen::pixel(run.where(a.p, "", "rel")).name().toUpper()); });
    add("screen.shot", "Take a screenshot", "Screen", "camera", {area, choice("to", "To", {{"file", "A file"}, {"clip", "The clipboard"}}), of(PT::SaveFile, "path", "File", QStringLiteral("{env('USERPROFILE')}\\Pictures\\{now('yyyy-MM-dd HH-mm-ss')}.png")).when("to=file")},
        [](J p, LibP) { return lit(p, "to", "clip") ? QStringLiteral("to the clipboard") : QStringLiteral("to %1").arg(D::file(p, "path")); },
        [](Run &run, const Action &a) {
            const QImage img = Screen::grab(regionParam(run, a.p, "area"));
            if (lit(a.p, "to", "clip")) {
                if (!Win::setClipImage(Screen::toDib(img))) throw RunError{QStringLiteral("the clipboard is busy")};
                return;
            }
            const QString path = run.text(a.p, "path");
            QDir().mkpath(QFileInfo(path).path());
            if (!img.save(path)) throw RunError{QStringLiteral("can't write %1").arg(path)};
        });

    // ---- clipboard
    add("clip.set", "Put text on the clipboard", "Clipboard", "copy", {lines("text", "Text")}, [](J p, LibP) { return D::txt(p, "text"); },
        [](Run &run, const Action &a) {
            if (!Win::setClipText(run.text(a.p, "text"))) throw RunError{QStringLiteral("the clipboard is busy")};
        });
    add("clip.copy", "Copy the selection", "Clipboard", "copy", {of(PT::Var, "var", "Store it in", QStringLiteral("selection")), check("keep", "Leave the clipboard as it was", true), num("timeout", "Wait up to", 1).sfx("s")},
        [](J p, LibP) { return QStringLiteral("%1 = selection").arg(D::str(p, "var")); },
        [](Run &run, const Action &a) {
            const bool keep = run.flag(a.p, "keep");
            const Win::ClipData old = keep ? Win::saveClip() : Win::ClipData();
            const quint32 before = Win::clipSerial();
            run.tap(Keys::Combo::parse(QStringLiteral("Ctrl+C")), 10);
            const bool ok = run.waitUntil(run.num(a.p, "timeout", 1) * 1000, 10, [&] { return Win::clipSerial() != before; });
            if (ok) run.sleep(30, false);
            run.setVar(run.raw(a.p, "var"), ok ? Win::clipText() : QString());
            if (keep && ok) Win::restoreClip(old);
        },
        "Presses Ctrl+C and keeps what it copied");
    add("clip.slot", "Named clipboard", "Clipboard", "copy", {choice("do", "Do", {{"save", "Keep the clipboard's text as"}, {"load", "Put back the text"}, {"paste", "Paste the text"}}), text("name", "Name", "1")},
        [](J p, LibP) { return QStringLiteral("%1 %2").arg(D::pick(actionDefs(), "clip.slot", p, "do"), D::str(p, "name")); },
        [](Run &run, const Action &a) {
            const QString var = QStringLiteral("clip_") + run.text(a.p, "name").trimmed().toLower();
            if (lit(a.p, "do", "save")) {
                run.host.setGlobal(var, Win::clipText());
                return;
            }
            QVariant v;
            run.host.global(var, &v);
            if (lit(a.p, "do", "paste")) run.paste(Expr::toStr(v));
            else Win::setClipText(Expr::toStr(v));
        },
        "As many clipboards as you like; they survive a restart");

    // ---- files
    add("file.read", "Read a text file", "Files", "file", {of(PT::File, "path", "File"), of(PT::Var, "var", "Store it in", QStringLiteral("text"))}, [](J p, LibP) { return QStringLiteral("%1 = %2").arg(D::str(p, "var"), D::file(p, "path")); },
        [](Run &run, const Action &a) {
            QFile f(run.text(a.p, "path"));
            if (!f.open(QIODevice::ReadOnly)) throw RunError{QStringLiteral("can't read %1").arg(f.fileName())};
            run.setVar(run.raw(a.p, "var"), decode(f.read(64 << 20)).replace(QLatin1String("\r\n"), QLatin1String("\n")));
        });
    add("file.write", "Write a text file", "Files", "file", {of(PT::SaveFile, "path", "File"), lines("text", "Text"), choice("how", "How", {{"append", "Add a line at the end"}, {"replace", "Replace the file"}})},
        [](J p, LibP) { return QStringLiteral("%1 → %2").arg(D::txt(p, "text"), D::file(p, "path")); },
        [](Run &run, const Action &a) {
            const QString path = run.text(a.p, "path");
            QDir().mkpath(QFileInfo(path).path());
            QFile f(path);
            const bool app = lit(a.p, "how", "append");
            if (!f.open(app ? QIODevice::WriteOnly | QIODevice::Append : QIODevice::WriteOnly)) throw RunError{QStringLiteral("can't write %1").arg(path)};
            f.write(run.text(a.p, "text").replace(QLatin1Char('\n'), QLatin1String("\r\n")).toUtf8() + (app ? "\r\n" : ""));
        });
    const auto into = [](const QString &from, const QString &to) {  // a folder as the target means "in there"
        return QFileInfo(to).isDir() || to.endsWith(QLatin1Char('\\')) || to.endsWith(QLatin1Char('/')) ? QDir(to).filePath(QFileInfo(from).fileName()) : to;
    };
    const Param over = check("over", "Replace a file that's there");
    add("file.copy", "Copy a file", "Files", "copy", {of(PT::File, "from", "File"), of(PT::SaveFile, "to", "To").hint("A file name, or a folder"), over}, [](J p, LibP) { return QStringLiteral("%1 → %2").arg(D::file(p, "from"), D::file(p, "to")); },
        [into](Run &run, const Action &a) {
            const QString f = run.text(a.p, "from"), t = into(f, run.text(a.p, "to"));
            if (QFileInfo(f) == QFileInfo(t)) return;
            QDir().mkpath(QFileInfo(t).path());
            if (QFile::exists(t) && run.flag(a.p, "over")) QFile::remove(t);
            if (!QFile::copy(f, t)) throw RunError{QStringLiteral("can't copy %1 to %2").arg(f, t)};
        });
    add("file.move", "Move or rename a file", "Files", "file", {of(PT::File, "from", "File"), of(PT::SaveFile, "to", "To").hint("A file name, or a folder"), over}, [](J p, LibP) { return QStringLiteral("%1 → %2").arg(D::file(p, "from"), D::file(p, "to")); },
        [into](Run &run, const Action &a) {
            const QString f = run.text(a.p, "from"), t = into(f, run.text(a.p, "to"));
            if (QFileInfo(f) == QFileInfo(t)) return;
            QDir().mkpath(QFileInfo(t).path());
            if (QFile::exists(t) && run.flag(a.p, "over")) QFile::remove(t);
            if (!QFile::rename(f, t)) throw RunError{QStringLiteral("can't move %1 to %2").arg(f, t)};
        });
    add("file.delete", "Delete a file or folder", "Files", "delete", {of(PT::File, "path", "File")}, [](J p, LibP) { return D::file(p, "path"); },
        [](Run &run, const Action &a) {
            const QString p = run.text(a.p, "path").trimmed();
            if (p.isEmpty() || QFileInfo(p).isRoot()) throw RunError{QStringLiteral("that can't be deleted")};
            if (QFileInfo::exists(p) && !Win::recycle(p)) throw RunError{QStringLiteral("can't delete %1").arg(p)};
        },
        "Moves it to the Recycle Bin");
    add("file.list", "List a folder", "Files", "list", {of(PT::Folder, "dir", "Folder"), text("filter", "Names", "*.*"), check("sub", "Also in subfolders"), of(PT::Var, "var", "Store the list in", QStringLiteral("files"))},
        [](J p, LibP) { return QStringLiteral("%1 = %2\\%3").arg(D::str(p, "var"), D::file(p, "dir"), D::str(p, "filter")); },
        [](Run &run, const Action &a) {
            QVariantList l;
            QDirIterator it(run.text(a.p, "dir"), run.text(a.p, "filter").split(QLatin1Char(';'), Qt::SkipEmptyParts), QDir::Files, run.flag(a.p, "sub") ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags);
            while (it.hasNext() && l.size() < 200000) {
                l << QDir::toNativeSeparators(it.next());
                run.check();
            }
            run.setVar(run.raw(a.p, "var"), l);
        });

    // ---- web
    add("web.request", "Web request", "Web", "globe",
        {choice("method", "Method", {{"GET", "GET"}, {"POST", "POST"}, {"PUT", "PUT"}, {"PATCH", "PATCH"}, {"DELETE", "DELETE"}}), text("url", "Address", "https://"), lines("headers", "Headers, one per line"), lines("body", "Body").when("method!=GET").hint("JSON braces are fine; {expr} is filled in"), num("timeout", "Give up after", 30).sfx("s"), of(PT::Var, "var", "Store the answer in", QStringLiteral("answer")), check("fail", "An error status is an error", true)},
        [](J p, LibP) { return QStringLiteral("%1 %2").arg(D::str(p, "method"), D::str(p, "url")); },
        [](Run &run, const Action &a) {
            int st = 0;
            const QByteArray d = http(run, run.raw(a.p, "method"), QUrl(run.text(a.p, "url").trimmed()), run.text(a.p, "headers"), lit(a.p, "method", "GET") ? QByteArray() : run.text(a.p, "body").toUtf8(), run.num(a.p, "timeout", 30), &st);
            run.setVar(run.raw(a.p, "var"), QString::fromUtf8(d));
            run.setVar(QStringLiteral("status"), double(st));
            if (st >= 400 && run.flag(a.p, "fail")) throw RunError{QStringLiteral("the server answered %1").arg(st)};
        });
    add("file.download", "Download a file", "Web", "download", {text("url", "Address", "https://"), of(PT::SaveFile, "path", "Save as"), num("timeout", "Give up after", 120).sfx("s")}, [](J p, LibP) { return QStringLiteral("%1 → %2").arg(D::str(p, "url"), D::file(p, "path")); },
        [](Run &run, const Action &a) {
            int st = 0;
            const QByteArray d = http(run, QStringLiteral("GET"), QUrl(run.text(a.p, "url").trimmed()), {}, {}, run.num(a.p, "timeout", 120), &st);
            if (st >= 400) throw RunError{QStringLiteral("the server answered %1").arg(st)};
            const QString path = run.text(a.p, "path");
            QDir().mkpath(QFileInfo(path).path());
            QSaveFile f(path);
            if (!f.open(QIODevice::WriteOnly) || f.write(d) != d.size() || !f.commit()) throw RunError{QStringLiteral("can't write %1").arg(path)};
        });

    // ---- system
    add("sys.osd", "Show a message on screen", "System", "comment", {lines("text", "Text", "Hello"), num("ms", "For", 2000).sfx("ms")}, [](J p, LibP) { return D::txt(p, "text"); },
        [](Run &run, const Action &a) { run.host.show({{"kind", "osd"}, {"text", run.text(a.p, "text")}, {"ms", run.num(a.p, "ms", 2000)}}); }, "Small, over everything, without taking the focus");
    add("sys.notify", "Notification", "System", "bell", {text("title", "Title", "Keyrondo"), text("text", "Text")}, [](J p, LibP) { return D::txt(p, "text"); },
        [](Run &run, const Action &a) { run.host.show({{"kind", "notify"}, {"title", run.text(a.p, "title")}, {"text", run.text(a.p, "text")}}); });
    add("sys.message", "Message box", "System", "info", {text("title", "Title", "Keyrondo"), lines("text", "Text"), choice("buttons", "Buttons", {{"ok", "OK"}, {"okcancel", "OK, Cancel"}, {"yesno", "Yes, No"}}), of(PT::Var, "var", "Store the answer in").hint("ok, cancel, yes or no")}, [](J p, LibP) { return D::txt(p, "text"); },
        [](Run &run, const Action &a) {
            const QVariant v = run.host.ask({{"kind", "message"}, {"title", run.text(a.p, "title")}, {"text", run.text(a.p, "text")}, {"buttons", run.raw(a.p, "buttons")}}, run);
            run.setVar(run.raw(a.p, "var"), v);
        });
    add("sys.sound", "Play a sound", "System", "volume", {choice("what", "Sound", {{"beep", "Beep"}, {"ok", "Windows: information"}, {"error", "Windows: error"}, {"file", "A .wav file"}}), num("hz", "Pitch", 800).sfx("Hz").range(37, 20000).when("what=beep"), num("ms", "Length", 150).sfx("ms").range(1, 60000).when("what=beep"), of(PT::File, "path", "File").when("what=file")}, [](J p, LibP) { return lit(p, "what", "file") ? D::file(p, "path") : D::pick(actionDefs(), "sys.sound", p, "what"); },
        [](Run &run, const Action &a) {
            run.host.show({{"kind", "sound"}, {"what", run.raw(a.p, "what")}, {"path", run.text(a.p, "path")}, {"hz", run.num(a.p, "hz", 800)}, {"ms", run.num(a.p, "ms", 150)}});
            if (lit(a.p, "what", "beep")) run.sleep(run.num(a.p, "ms", 150), false);
        });
    add("sys.speak", "Say something", "System", "speak", {text("text", "Text", "Done"), num("rate", "Speed", 0).range(-10, 10), check("wait", "Wait until it's said", true)}, [](J p, LibP) { return D::txt(p, "text"); },
        [](Run &run, const Action &a) {
            const QString t = run.text(a.p, "text");
            run.host.show({{"kind", "said"}, {"text", t}});
            if (run.flag(a.p, "wait")) {
                // the stop flag is only raised by the run itself, so watch the signal
                std::atomic<bool> stop{false}, done{false};
                std::thread watch([&] {
                    while (!done) {
                        if (run.stopped()) stop = true;
                        Sleep(40);
                    }
                });
                Win::speak(t, run.integer(a.p, "rate"), &stop);
                done = true;
                watch.join();
                run.check();
            } else {
                const int rate = run.integer(a.p, "rate");
                std::thread([t, rate] { Win::speak(t, rate, nullptr); }).detach();
            }
        });
    add("sys.volume", "Volume", "System", "volume", {choice("do", "Do", {{"set", "Set to"}, {"change", "Change by"}, {"mute", "Mute"}, {"unmute", "Unmute"}, {"toggle", "Mute / unmute"}}), num("pct", "Volume", 50).sfx("%").range(-100, 100).when("do=set|change")}, [](J p, LibP) { return QStringLiteral("%1 %2").arg(D::pick(actionDefs(), "sys.volume", p, "do"), lit(p, "do", "set") || lit(p, "do", "change") ? D::n(p, "pct") + QStringLiteral(" %") : QString()); },
        [](Run &run, const Action &a) {
            if (Win::silent()) return;
            if (lit(a.p, "do", "set") || lit(a.p, "do", "change")) Win::setVolume(run.num(a.p, "pct"), lit(a.p, "do", "change"));
            else Win::setMute(lit(a.p, "do", "mute") ? 1 : lit(a.p, "do", "unmute") ? 0 : 2);
        });
    add("sys.media", "Media key", "System", "play", {choice("key", "Key", {{"MediaPlay", "Play / pause"}, {"MediaNext", "Next"}, {"MediaPrev", "Previous"}, {"MediaStop", "Stop"}, {"VolumeUp", "Volume up"}, {"VolumeDown", "Volume down"}, {"VolumeMute", "Mute"}})}, [](J p, LibP) { return D::pick(actionDefs(), "sys.media", p, "key"); },
        [](Run &run, const Action &a) { run.tap(Keys::Combo::parse(run.raw(a.p, "key")), 10); });
    add("sys.power", "Lock, sleep, shut down…", "System", "power", {choice("do", "Do", {{"lock", "Lock"}, {"monitoroff", "Turn the screens off"}, {"sleep", "Sleep"}, {"hibernate", "Hibernate"}, {"signout", "Sign out"}, {"restart", "Restart"}, {"shutdown", "Shut down"}}), check("ask", "Ask first", true).when("do=signout|restart|shutdown")}, [](J p, LibP) { return D::pick(actionDefs(), "sys.power", p, "do"); },
        [](Run &run, const Action &a) {
            const QString w = run.raw(a.p, "do");
            if (run.flag(a.p, "ask") && (w == QLatin1String("signout") || w == QLatin1String("restart") || w == QLatin1String("shutdown"))) {
                const QVariant v = run.host.ask({{"kind", "message"}, {"title", "Keyrondo"}, {"text", QStringLiteral("This macro wants to %1 the PC. Go ahead?").arg(w == QLatin1String("signout") ? QStringLiteral("sign you out of") : w == QLatin1String("restart") ? QStringLiteral("restart") : QStringLiteral("shut down"))}, {"buttons", "yesno"}}, run);
                if (v.toString() != QLatin1String("yes")) throw StopRun{};
            }
            QString err;
            if (!Win::silent() && !Win::power(w, &err)) throw RunError{err};
        });
}
