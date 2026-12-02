// Keyrondo: macros and automation for Windows.
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMessageBox>
#include <QStandardPaths>
#include <QStatusBar>

#include "core/model.h"
#include "engine/engine.h"
#include "engine/takeover.h"
#include "ui/access.h"
#include "ui/mainwindow.h"
#include "ui/theme.h"
#include "version.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <wtsapi32.h>
#include <shlobj.h>

static void firstRun(Library &lib) {  // a few examples to look at; everything is off, so that nothing surprises
    if (lib.setting(QStringLiteral("examples")).toBool() || !lib.macros.isEmpty()) return;
    lib.setSetting(QStringLiteral("examples"), true);
    QFile f(QCoreApplication::applicationDirPath() + QStringLiteral("/assets/examples.keyrondo"));
    if (!f.open(QIODevice::ReadOnly)) return;
    for (Macro m : Library::importMacros(QJsonDocument::fromJson(f.readAll()).object(), nullptr)) {
        m.folder = QStringLiteral("Examples");
        for (Trigger &t : m.triggers) t.on = false;
        lib.macros.append(m);
    }
    lib.touch();
}

// The folder from --data, or nothing: needed before there's a QApplication, for the size of everything.
static QString dataFolder() {
    int n = 0;
    wchar_t **a = CommandLineToArgvW(GetCommandLineW(), &n);
    QString d;
    for (int i = 1; a && i + 1 < n; ++i)
        if (!wcscmp(a[i], L"--data")) d = QDir(QString::fromWCharArray(a[i + 1])).absolutePath();
    LocalFree(a);
    return d;
}

int main(int argc, char **argv) {
    SetCurrentProcessExplicitAppUserModelID(L"Keyrondo.Keyrondo");
    const QByteArray scaleWas = qgetenv("QT_SCALE_FACTOR");
    const QString own = dataFolder();
    // what EG Macros, the name until 1.3, left behind; not with a data folder of one's own
    bool oldRuns = false;
    Takeover::Copied copied = Takeover::Nothing;
    if (own.isEmpty()) {
        oldRuns = !Takeover::quitOld(Takeover::oldData(), 8000);  // two of them would press everything twice
        copied = Takeover::copyData(Takeover::oldData(), Takeover::newData());
    }
    const Access::Look look = Access::load(own.isEmpty() ? Takeover::newData() : own);
    Access::scale(look);
    QApplication app(argc, argv);
    if (scaleWas.isEmpty()) qunsetenv("QT_SCALE_FACTOR");  // not for what macros start
    app.setApplicationName(QStringLiteral("Keyrondo"));
    app.setApplicationVersion(QStringLiteral(EG_VERSION));
    app.setQuitOnLastWindowClosed(false);
    QStringList args = app.arguments().mid(1);

    // --data <folder>: another set of macros (and its own running copy), for trying things out
    QString data = Takeover::newData();
    if (const int i = int(args.indexOf(QStringLiteral("--data"))); i >= 0 && i + 1 < args.size()) {
        data = QDir(args[i + 1]).absolutePath();
        app.setProperty("dataArg", data);
        args.remove(i, 2);
    }
    while (copied == Takeover::Failed) {
        const auto a = QMessageBox::warning(nullptr, QStringLiteral("Keyrondo"), QStringLiteral("Your macros from EG Macros couldn't be copied. They are still in\n%1\n\nTry again, or start without them?").arg(QDir::toNativeSeparators(Takeover::oldData())), QMessageBox::Retry | QMessageBox::Ignore | QMessageBox::Cancel, QMessageBox::Retry);
        if (a == QMessageBox::Cancel) return 1;  // the next start tries again
        if (a == QMessageBox::Ignore) break;
        copied = Takeover::copyData(Takeover::oldData(), Takeover::newData());
    }
    const QString server = QStringLiteral("Keyrondo-") + QString::number(qHash(QDir(data).absolutePath().toLower()), 16) + QLatin1Char('-') + qEnvironmentVariable("USERNAME");

    // ---- one copy at a time: a second start hands over its arguments
    QLocalSocket sock;
    sock.connectToServer(server);
    if (sock.waitForConnected(400)) {
        QStringList send = args;
        for (QString &a : send)
            if (!a.startsWith(QLatin1String("--")) && QFileInfo::exists(a)) a = QFileInfo(a).absoluteFilePath();
        const bool replace = send.removeAll(QStringLiteral("--replace")) > 0;
        if (!replace) {
            AllowSetForegroundWindow(ASFW_ANY);
            sock.write(QJsonDocument(QJsonArray::fromStringList(send)).toJson(QJsonDocument::Compact) + '\n');
            sock.waitForBytesWritten(1000);
            sock.disconnectFromServer();
            if (sock.state() != QLocalSocket::UnconnectedState) sock.waitForDisconnected(1000);
            return 0;
        }
        sock.write(QJsonDocument(QJsonArray{QStringLiteral("--quit")}).toJson(QJsonDocument::Compact) + '\n');
        sock.waitForBytesWritten(1000);
        sock.disconnectFromServer();
        for (int i = 0; i < 40; ++i) {  // until it's gone
            QThread::msleep(150);
            QLocalSocket again;
            again.connectToServer(server);
            if (!again.waitForConnected(150)) break;
        }
        QThread::msleep(300);
    }
    args.removeAll(QStringLiteral("--replace"));
    QLocalServer::removeServer(server);
    QLocalServer srv;
    srv.setSocketOptions(QLocalServer::UserAccessOption);
    srv.listen(server);

    Theme::style(Theme::loadStyle(data));
    Access::install(app, look);
    Theme::apply(app);
    app.setWindowIcon(Theme::appIcon());
    Library lib(data);
    if (!lib.load())
        QMessageBox::warning(nullptr, QStringLiteral("Keyrondo"), QStringLiteral("The file with your macros is damaged. It has been kept as “library-damaged-…” in\n%1\nand Keyrondo starts empty. Earlier copies are in the backups folder there.").arg(QDir::toNativeSeparators(data)));
    if (own.isEmpty()) {
        Takeover::autostart();
        if (copied == Takeover::Done) Takeover::shortcuts(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation), QCoreApplication::applicationFilePath());
        if (oldRuns) QMessageBox::warning(nullptr, QStringLiteral("Keyrondo"), QStringLiteral("EG Macros, the old name of this program, is still running. Quit it (its icon in the notification area, Quit), or every hotkey works twice."));
    }
    firstRun(lib);
    Engine engine(&lib);
    MainWindow w(&lib, &engine, true);
    engine.start(true);
    WTSRegisterSessionNotification(reinterpret_cast<HWND>(w.winId()), NOTIFY_FOR_THIS_SESSION);
    Theme::darkTitleBar(&w);
    QObject::connect(&srv, &QLocalServer::newConnection, &w, [&] {
        while (QLocalSocket *s = srv.nextPendingConnection()) {
            QObject::connect(s, &QLocalSocket::readyRead, &w, [s, &w] {
                if (!s->canReadLine()) return;
                QStringList a;
                for (const auto &x : QJsonDocument::fromJson(s->readLine()).array()) a << x.toString();
                w.command(a);
            });
            QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
        }
    });
    if (copied == Takeover::Done) engine.log(QStringLiteral("info"), QStringLiteral("Your macros and settings from EG Macros were taken over (%1)").arg(QDir::toNativeSeparators(Takeover::oldData())), nullptr);
    if (copied == Takeover::Done) w.statusBar()->showMessage(QStringLiteral("Your macros and settings from EG Macros are here"), 20000);
    w.setIntro(true);   // no other copy was running: this is a fresh start
    w.command(args);    // shows the window, unless it starts in the notification area
    w.setIntro(false);  // opened from there later, it was running all along
    w.macros()->list()->setFocus();
    const int rc = app.exec();
    lib.save();
    return rc;
}
