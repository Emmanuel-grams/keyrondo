// Actions for files and folders, zip archives and PDF files.
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>
#include <algorithm>

#include "auto/autodefs.h"
#include "auto/exprlib.h"
#include "auto/pdf.h"
#include "engine/winutil.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

using namespace P;

static QFileInfoList findFiles(Run &run, const QString &folder, const QString &pattern, bool sub, bool dirs = false) {
    if (!QFileInfo(folder).isDir()) throw RunError{QStringLiteral("there's no folder %1").arg(folder)};
    QStringList ps;
    for (const QString &p : pattern.split(QRegularExpression(QStringLiteral("[;|]")), Qt::SkipEmptyParts)) ps << p.trimmed();
    QFileInfoList out;
    QDirIterator it(folder, ps.isEmpty() ? QStringList{QStringLiteral("*")} : ps, dirs ? QDir::Dirs | QDir::NoDotAndDotDot : QDir::Files | QDir::NoDotAndDotDot, sub ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags);
    while (it.hasNext()) {
        it.next();
        if (!it.fileName().startsWith(QLatin1String("~$"))) out << it.fileInfo();
        if (out.size() % 500 == 0) run.check();
        if (out.size() > 500000) throw RunError{QStringLiteral("more than 500 000 files")};
    }
    std::sort(out.begin(), out.end(), [](const QFileInfo &a, const QFileInfo &b) { return QString::localeAwareCompare(a.absoluteFilePath(), b.absoluteFilePath()) < 0; });
    return out;
}

static Table fileTable(const QFileInfoList &l) {
    Table t;
    t.cols = {QStringLiteral("Path"), QStringLiteral("Name"), QStringLiteral("Folder"), QStringLiteral("Type"), QStringLiteral("Size"), QStringLiteral("Changed")};
    for (const QFileInfo &f : l) t.rows.append({QDir::toNativeSeparators(f.absoluteFilePath()), f.fileName(), QDir::toNativeSeparators(f.absolutePath()), f.suffix().toLower(), double(f.size()), Dates::text(f.lastModified())});
    return t;
}

// A name that isn't taken: "Report (2).pdf".
static QString freeName(const QString &path) {
    if (!QFileInfo::exists(path)) return path;
    const QFileInfo f(path);
    for (int k = 2; k < 100000; ++k) {
        const QString n = f.absolutePath() + QLatin1Char('/') + f.completeBaseName() + QStringLiteral(" (%1)").arg(k) + (f.suffix().isEmpty() ? QString() : QLatin1Char('.') + f.suffix());
        if (!QFileInfo::exists(n)) return n;
    }
    return path;
}

static bool copyTree(const QString &from, const QString &to, QString *err) {
    if (!QDir().mkpath(to)) return *err = QStringLiteral("the folder %1 can't be made").arg(to), false;
    for (const QFileInfo &f : QDir(from).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden)) {
        const QString t = to + QLatin1Char('/') + f.fileName();
        if (f.isDir() && !f.isSymLink()) {
            if (!copyTree(f.absoluteFilePath(), t, err)) return false;
        } else {
            if (QFileInfo::exists(t)) QFile::remove(t);
            QFile x(f.absoluteFilePath());
            if (!x.copy(t)) return *err = QStringLiteral("%1: %2").arg(f.fileName(), x.errorString()), false;
        }
    }
    return true;
}

// Windows' own tar packs and unpacks zip archives.
static void tar(Run &run, const QStringList &args, const QString &dir) {
    QProcess p;
    p.setWorkingDirectory(dir);
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(qEnvironmentVariable("SystemRoot") + QStringLiteral("\\System32\\tar.exe"), args);
    if (!p.waitForStarted(10000)) throw RunError{QStringLiteral("Windows' tar can't be started: %1").arg(p.errorString())};
    while (!p.waitForFinished(50))
        if (run.stopped()) {
            p.kill();
            p.waitForFinished(1000);
            run.check();
        }
    if (p.exitCode()) throw RunError{QString::fromLocal8Bit(p.readAll()).simplified().left(300)};
}

void D::filesMore(Registry &r) {
    Adder add(r, "Files", "folder", "");
    const auto pattern = text("pattern", "Files", "*.*").hint("*.pdf, or several: *.jpg;*.png");

    add("fs.find", "Find files", {of(PT::Folder, "folder", "Folder"), pattern, check("sub", "In folders inside as well"), text("name", "Name contains"), num("days", "Changed in the last", 0).sfx("days").hint("0: whenever"), num("older", "Not changed for", 0).sfx("days").hint("0: it doesn't matter"), num("bigger", "Bigger than", 0).sfx("MB"),
         choice("sort", "In order of", {{"name", "Name"}, {"new", "Newest first"}, {"old", "Oldest first"}, {"big", "Biggest first"}}), choice("as", "As", {{"table", "A table"}, {"list", "A list of paths"}, {"first", "The first one's path"}}), A::var("Store it in", "files")},
        [](J p, LibP) { return QStringLiteral("%1 = %2 in %3").arg(D::str(p, "var"), D::str(p, "pattern"), D::file(p, "folder")); },
        [](Run &run, const Action &a) {
            QFileInfoList l = findFiles(run, A::path(run, a.p, "folder"), run.text(a.p, "pattern"), run.flag(a.p, "sub"));
            const QString name = run.text(a.p, "name").trimmed();
            const double days = run.num(a.p, "days"), older = run.num(a.p, "older"), big = run.num(a.p, "bigger") * 1048576;
            const QDateTime now = QDateTime::currentDateTime();
            l.removeIf([&](const QFileInfo &f) {
                return (!name.isEmpty() && !f.fileName().contains(name, Qt::CaseInsensitive)) || (days > 0 && f.lastModified() < now.addSecs(-qint64(days * 86400))) || (older > 0 && f.lastModified() > now.addSecs(-qint64(older * 86400))) || (big > 0 && double(f.size()) <= big);
            });
            const QString s = run.raw(a.p, "sort");
            if (s == QLatin1String("new")) std::stable_sort(l.begin(), l.end(), [](const QFileInfo &x, const QFileInfo &y) { return x.lastModified() > y.lastModified(); });
            else if (s == QLatin1String("old")) std::stable_sort(l.begin(), l.end(), [](const QFileInfo &x, const QFileInfo &y) { return x.lastModified() < y.lastModified(); });
            else if (s == QLatin1String("big")) std::stable_sort(l.begin(), l.end(), [](const QFileInfo &x, const QFileInfo &y) { return x.size() > y.size(); });
            if (A::lit(a.p, "as", "table")) A::store(run, a.p, "var", fileTable(l).toVariant());
            else {
                QVariantList out;
                for (const QFileInfo &f : std::as_const(l)) out << QDir::toNativeSeparators(f.absoluteFilePath());
                A::store(run, a.p, "var", A::lit(a.p, "as", "first") ? out.value(0, QString()) : QVariant(out));
            }
        });
    add("fs.rename", "Rename many files", {of(PT::Folder, "folder", "Folder"), pattern, text("to", "New name", "{base}-{n}.{ext}").hint("An expression in braces: base (the name), ext, n (a number), date (when it was changed), folder. {pad(n, 3)}, {upper(base)}, {replace(base, ' ', '_')}"), num("from", "Count from", 1), check("sub", "In folders inside as well"), check("test", "Only say what would happen"), A::var("Store what happened in", "")},
        [](J p, LibP) { return QStringLiteral("Rename %1 → %2").arg(D::str(p, "pattern"), D::str(p, "to")); },
        [](Run &run, const Action &a) {
            struct Env : Expr::Env {
                Run &run;
                QVariantMap v;
                explicit Env(Run &r) : run(r) {}
                QVariant var(const QString &n) override {
                    const auto i = v.constFind(n.toLower());
                    return i != v.constEnd() ? *i : run.var(n);
                }
                bool call(const QString &n, const QVariantList &args, QVariant &out, QString &err) override { return run.call(n, args, out, err); }
            } env(run);
            const bool test = run.flag(a.p, "test");
            double n = run.num(a.p, "from", 1);
            Table t;
            t.cols = {QStringLiteral("Before"), QStringLiteral("After")};
            QVector<QPair<QString, QString>> todo;
            QSet<QString> taken;
            for (const QFileInfo &f : findFiles(run, A::path(run, a.p, "folder"), run.text(a.p, "pattern"), run.flag(a.p, "sub"))) {
                env.v = {{"base", f.completeBaseName()}, {"ext", f.suffix()}, {"n", n++}, {"date", f.lastModified().toString(QStringLiteral("yyyy-MM-dd"))}, {"folder", f.dir().dirName()}, {"name", f.fileName()}};
                const QString to = ExprLib::safeName(Expr::interpolate(run.raw(a.p, "to"), env));
                const QString full = f.absolutePath() + QLatin1Char('/') + to;
                if (taken.contains(full.toLower())) throw RunError{QStringLiteral("two files would be called %1: use {n} in the name").arg(to)};
                taken.insert(full.toLower());
                todo.append({f.absoluteFilePath(), full});
                t.rows.append({f.fileName(), to});
            }
            if (!test) {
                // over names of their own, so that they can take each other's
                QVector<QPair<QString, QString>> mid;
                for (const auto &x : std::as_const(todo)) {
                    if (x.first == x.second) continue;
                    const QString tmp = x.first + QStringLiteral(".keyrondo-") + QUuid::createUuid().toString(QUuid::Id128).left(8);
                    if (!QFile::rename(x.first, tmp)) throw RunError{QStringLiteral("%1 can't be renamed: is it open?").arg(QFileInfo(x.first).fileName())};
                    mid.append({tmp, x.second});
                }
                for (const auto &x : std::as_const(mid)) {
                    const QString to = freeName(x.second);
                    if (!QFile::rename(x.first, to)) throw RunError{QStringLiteral("%1 can't be renamed").arg(QFileInfo(x.second).fileName())};
                }
            } else run.host.log(QStringLiteral("info"), QStringLiteral("Would be renamed:\n") + t.toText(), &run);
            A::store(run, a.p, "var", t.toVariant());
        });
    add("fs.many", "Copy, move or delete many files", {choice("do", "Do", {{"copy", "Copy"}, {"move", "Move"}, {"delete", "To the recycle bin"}}), of(PT::Folder, "folder", "From"), pattern, check("sub", "In folders inside as well"), text("to", "Into").when("do=copy|move").hint("A folder. Expressions in braces: ext, year, month, day (when it was changed): D:\\Sorted\\{year}\\{ext}"),
         choice("exists", "If it's there", {{"number", "Give it another name"}, {"replace", "Replace it"}, {"skip", "Leave it out"}}).when("do=copy|move"), num("older", "Only if not changed for", 0).sfx("days"), A::var("Store how many in", "")},
        [](J p, LibP) { return QStringLiteral("%1 %2 in %3").arg(D::pick(actionDefs(), "fs.many", p, "do"), D::str(p, "pattern"), D::file(p, "folder")); },
        [](Run &run, const Action &a) {
            struct Env : Expr::Env {
                Run &run;
                QVariantMap v;
                explicit Env(Run &r) : run(r) {}
                QVariant var(const QString &n) override {
                    const auto i = v.constFind(n.toLower());
                    return i != v.constEnd() ? *i : run.var(n);
                }
                bool call(const QString &n, const QVariantList &args, QVariant &out, QString &err) override { return run.call(n, args, out, err); }
            } env(run);
            const QString what = run.raw(a.p, "do"), ex = run.raw(a.p, "exists");
            const double older = run.num(a.p, "older");
            double n = 0;
            for (const QFileInfo &f : findFiles(run, A::path(run, a.p, "folder"), run.text(a.p, "pattern"), run.flag(a.p, "sub"))) {
                run.check();
                if (older > 0 && f.lastModified() > QDateTime::currentDateTime().addSecs(-qint64(older * 86400))) continue;
                if (what == QLatin1String("delete")) {
                    if (!Win::recycle(QDir::toNativeSeparators(f.absoluteFilePath()))) throw RunError{QStringLiteral("%1 can't be deleted").arg(f.fileName())};
                    ++n;
                    continue;
                }
                const QDate d = f.lastModified().date();
                env.v = {{"ext", f.suffix().isEmpty() ? QStringLiteral("other") : f.suffix().toLower()}, {"year", d.toString(QStringLiteral("yyyy"))}, {"month", d.toString(QStringLiteral("MM"))}, {"day", d.toString(QStringLiteral("dd"))}, {"base", f.completeBaseName()}, {"folder", f.dir().dirName()}};
                const QString to = Expr::interpolate(run.raw(a.p, "to"), env).trimmed();
                if (to.isEmpty()) throw RunError{QStringLiteral("no folder was chosen")};
                if (!QDir().mkpath(to)) throw RunError{QStringLiteral("the folder %1 can't be made").arg(to)};
                QString full = QDir(to).filePath(f.fileName());
                if (QFileInfo(full).absoluteFilePath() == f.absoluteFilePath()) continue;
                if (QFileInfo::exists(full)) {
                    if (ex == QLatin1String("skip")) continue;
                    if (ex == QLatin1String("replace")) QFile::remove(full);
                    else full = freeName(full);
                }
                QFile x(f.absoluteFilePath());
                if (!(what == QLatin1String("move") ? x.rename(full) : x.copy(full))) throw RunError{QStringLiteral("%1: %2").arg(f.fileName(), x.errorString())};
                ++n;
            }
            A::store(run, a.p, "var", n);
        },
        "Sorts a folder by kind or date, for example");
    add("fs.folder", "Folders", {choice("do", "Do", {{"make", "Make it"}, {"copy", "Copy it"}, {"move", "Move or rename it"}, {"empty", "Empty it, into the recycle bin"}, {"list", "List the folders in it"}}), of(PT::Folder, "path", "Folder"), of(PT::Folder, "to", "To").when("do=copy|move"), A::var("Store it in", "folders").when("do=list")},
        [](J p, LibP) { return QStringLiteral("%1: %2").arg(D::pick(actionDefs(), "fs.folder", p, "do"), D::file(p, "path")); },
        [](Run &run, const Action &a) {
            const QString p = A::path(run, a.p, "path"), k = run.raw(a.p, "do");
            QString err;
            if (k == QLatin1String("make")) {
                if (!QDir().mkpath(p)) throw RunError{QStringLiteral("the folder %1 can't be made").arg(p)};
                return;
            }
            if (!QFileInfo(p).isDir()) throw RunError{QStringLiteral("there's no folder %1").arg(p)};
            if (k == QLatin1String("copy")) {
                if (!copyTree(p, A::path(run, a.p, "to"), &err)) throw RunError{err};
            } else if (k == QLatin1String("move")) {
                const QString to = A::path(run, a.p, "to");
                A::makeFolderFor(to);
                if (!QDir().rename(p, to)) {  // another drive
                    if (!copyTree(p, to, &err)) throw RunError{err};
                    Win::recycle(p);
                }
            } else if (k == QLatin1String("empty")) {
                for (const QFileInfo &f : QDir(p).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden))
                    if (!Win::recycle(QDir::toNativeSeparators(f.absoluteFilePath()))) throw RunError{QStringLiteral("%1 can't be deleted").arg(f.fileName())};
            } else {
                QVariantList l;
                for (const QFileInfo &f : QDir(p).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) l << QDir::toNativeSeparators(f.absoluteFilePath());
                A::store(run, a.p, "var", l);
            }
        });
    add("fs.info", "About a file", {of(PT::File, "path", "File"), choice("what", "Its", {{"size", "Size in bytes"}, {"changed", "Time of the last change"}, {"made", "Time it was made"}, {"name", "Name"}, {"base", "Name without its ending"}, {"ext", "Ending"}, {"folder", "Folder"}, {"lines", "Number of lines"}, {"sha256", "Checksum (SHA-256)"}, {"md5", "Checksum (MD5)"}, {"all", "All of it, as a record"}}), A::var("Store it in", "info")},
        [](J p, LibP) { return QStringLiteral("%1 = %2 of %3").arg(D::str(p, "var"), D::pick(actionDefs(), "fs.info", p, "what").toLower(), D::file(p, "path")); },
        [](Run &run, const Action &a) {
            const QString f = A::existing(run, a.p, "path"), k = run.raw(a.p, "what");
            const QFileInfo i(f);
            QVariant v;
            if (k == QLatin1String("size")) v = double(i.size());
            else if (k == QLatin1String("changed")) v = Dates::text(i.lastModified());
            else if (k == QLatin1String("made")) v = Dates::text(i.birthTime());
            else if (k == QLatin1String("name")) v = i.fileName();
            else if (k == QLatin1String("base")) v = i.completeBaseName();
            else if (k == QLatin1String("ext")) v = i.suffix().toLower();
            else if (k == QLatin1String("folder")) v = QDir::toNativeSeparators(i.absolutePath());
            else if (k == QLatin1String("all")) v = QVariantMap{{"Path", QDir::toNativeSeparators(i.absoluteFilePath())}, {"Name", i.fileName()}, {"Folder", QDir::toNativeSeparators(i.absolutePath())}, {"Type", i.suffix().toLower()}, {"Size", double(i.size())}, {"Changed", Dates::text(i.lastModified())}, {"Made", Dates::text(i.birthTime())}};
            else {
                QFile x(f);
                if (!x.open(QIODevice::ReadOnly)) throw RunError{QStringLiteral("%1 can't be read: %2").arg(f, x.errorString())};
                if (k == QLatin1String("lines")) {
                    double n = 0;
                    while (!x.atEnd()) {
                        x.readLine();
                        ++n;
                    }
                    v = n;
                } else {
                    QCryptographicHash h(k == QLatin1String("md5") ? QCryptographicHash::Md5 : QCryptographicHash::Sha256);
                    h.addData(&x);
                    v = QString::fromLatin1(h.result().toHex());
                }
            }
            A::store(run, a.p, "var", v);
        });
    add("fs.wait", "Wait for a file", {of(PT::File, "path", "File").hint("A name with * is fine: C:\\Downloads\\report*.xlsx"), choice("for", "Until it", {{"exists", "Is there, and nobody writes to it"}, {"gone", "Is gone"}, {"changed", "Changes"}}), num("timeout", "Give up after", 60).sfx("s").hint("0: wait for as long as it takes"), A::var("Store its path in", "file")},
        [](J p, LibP) { return QStringLiteral("Wait for %1").arg(D::file(p, "path")); },
        [](Run &run, const Action &a) {
            const QString p = A::path(run, a.p, "path"), k = run.raw(a.p, "for");
            const bool wild = p.contains(QLatin1Char('*')) || p.contains(QLatin1Char('?'));
            const auto newest = [&] {
                if (!wild) return QFileInfo(p);
                const QFileInfo f(p);
                const auto l = QDir(f.absolutePath()).entryInfoList({f.fileName()}, QDir::Files, QDir::Time);
                return l.isEmpty() ? QFileInfo() : l.first();
            };
            const QDateTime was = newest().exists() ? newest().lastModified() : QDateTime();
            const double t = run.num(a.p, "timeout", 60);
            QString found;
            qint64 size = -1;
            const bool ok = run.waitUntil(t > 0 ? t * 1000 : -1, 300, [&] {
                QFileInfo f = newest();
                f.refresh();
                if (k == QLatin1String("gone")) return !f.exists();
                if (!f.exists() || (k == QLatin1String("changed") && f.lastModified() == was)) return false;
                // a download is done when it doesn't grow any more and can be opened
                const bool still = f.size() == size;
                size = f.size();
                if (!still) return false;
                const HANDLE h = CreateFileW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(f.absoluteFilePath()).utf16()), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
                if (h == INVALID_HANDLE_VALUE) return false;
                CloseHandle(h);
                found = QDir::toNativeSeparators(f.absoluteFilePath());
                return true;
            });
            if (!ok) throw RunError{QStringLiteral("gave up waiting for %1").arg(p)};
            A::store(run, a.p, "var", found);
        });
    add("fs.special", "Where a folder is", {choice("which", "Folder", {{"desktop", "Desktop"}, {"documents", "Documents"}, {"downloads", "Downloads"}, {"pictures", "Pictures"}, {"music", "Music"}, {"videos", "Videos"}, {"home", "Home"}, {"temp", "For temporary files"}}), A::var("Store it in", "folder")}, [](J p, LibP) { return QStringLiteral("%1 = %2").arg(D::str(p, "var"), D::pick(actionDefs(), "fs.special", p, "which")); },
        [](Run &run, const Action &a) { A::store(run, a.p, "var", ExprLib::special(run.raw(a.p, "which"))); });
    add("fs.doubles", "Find duplicate files", {of(PT::Folder, "folder", "Folder"), pattern, check("sub", "In folders inside as well", true), A::var("Store them in", "duplicates")}, [](J p, LibP) { return QStringLiteral("%1 = duplicates in %2").arg(D::str(p, "var"), D::file(p, "folder")); },
        [](Run &run, const Action &a) {
            QHash<qint64, QFileInfoList> bySize;
            for (const QFileInfo &f : findFiles(run, A::path(run, a.p, "folder"), run.text(a.p, "pattern"), run.flag(a.p, "sub")))
                if (f.size() > 0) bySize[f.size()] << f;
            Table t;
            t.cols = {QStringLiteral("Group"), QStringLiteral("Path"), QStringLiteral("Size"), QStringLiteral("Changed")};
            double g = 0;
            for (const auto &l : std::as_const(bySize)) {
                if (l.size() < 2) continue;
                QHash<QByteArray, QFileInfoList> same;
                for (const QFileInfo &f : l) {
                    run.check();
                    QFile x(f.absoluteFilePath());
                    if (!x.open(QIODevice::ReadOnly)) continue;
                    QCryptographicHash h(QCryptographicHash::Sha256);
                    h.addData(&x);
                    same[h.result()] << f;
                }
                for (const auto &s : std::as_const(same)) {
                    if (s.size() < 2) continue;
                    ++g;
                    for (const QFileInfo &f : s) t.rows.append({g, QDir::toNativeSeparators(f.absoluteFilePath()), double(f.size()), Dates::text(f.lastModified())});
                }
            }
            A::store(run, a.p, "var", t.toVariant());
        },
        "Files with the same contents, whatever they're called");
    add("zip.make", "Make a zip archive", {of(PT::File, "from", "Of").hint("A file or a folder. A name with * is fine"), of(PT::SaveFile, "to", "Archive").hint("backup.zip")}, [](J p, LibP) { return QStringLiteral("%1 → %2").arg(D::file(p, "from"), D::file(p, "to")); },
        [](Run &run, const Action &a) {
            const QString from = A::path(run, a.p, "from"), to = QFileInfo(A::path(run, a.p, "to")).absoluteFilePath();
            A::makeFolderFor(to);
            QStringList names;
            QString dir;
            if (QFileInfo(from).fileName().contains(QLatin1Char('*'))) {
                dir = QFileInfo(from).absolutePath();
                for (const QFileInfo &f : QDir(dir).entryInfoList({QFileInfo(from).fileName()}, QDir::Files))
                    if (f.absoluteFilePath() != to) names << f.fileName();
            } else if (QFileInfo(from).isDir()) {
                dir = from;
                for (const QFileInfo &f : QDir(from).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot))
                    if (f.absoluteFilePath() != to) names << f.fileName();
            } else if (QFileInfo::exists(from)) {
                dir = QFileInfo(from).absolutePath();
                names << QFileInfo(from).fileName();
            }
            if (names.isEmpty()) throw RunError{QStringLiteral("there's nothing at %1").arg(from)};
            if (QFileInfo::exists(to)) QFile::remove(to);
            tar(run, QStringList{QStringLiteral("-a"), QStringLiteral("-cf"), QDir::toNativeSeparators(to), QStringLiteral("--")} + names, dir);
        });
    add("zip.open", "Unpack an archive", {of(PT::File, "from", "Archive").hint("zip, tar, gz, 7z"), of(PT::Folder, "to", "Into").hint("Empty: a folder next to it"), A::var("Store the folder in", "folder")}, [](J p, LibP) { return QStringLiteral("Unpack %1").arg(D::file(p, "from")); },
        [](Run &run, const Action &a) {
            const QString from = QFileInfo(A::existing(run, a.p, "from")).absoluteFilePath();
            const QString to = run.text(a.p, "to").trimmed().isEmpty() ? QFileInfo(from).absolutePath() + QLatin1Char('/') + QFileInfo(from).completeBaseName() : A::path(run, a.p, "to");
            if (!QDir().mkpath(to)) throw RunError{QStringLiteral("the folder %1 can't be made").arg(to)};
            tar(run, {QStringLiteral("-xf"), QDir::toNativeSeparators(from)}, to);
            A::store(run, a.p, "var", QDir::toNativeSeparators(to));
        });

    Adder pdf(r, "PDF", "pdf");
    const auto guard = [](const std::function<void(Run &, const Action &)> &f) -> Exec {
        return [f](Run &run, const Action &a) {
            try {
                f(run, a);
            } catch (const Pdf::Error &e) {
                throw RunError{e.text};
            }
        };
    };
    pdf("pdf.text", "Read the text of a PDF", {of(PT::File, "file", "File"), text("pages", "Pages").hint("1-3, 7. Empty: all"), choice("as", "As", {{"text", "One text"}, {"list", "A list of pages"}}), A::var("Store it in", "text")}, [](J p, LibP) { return QStringLiteral("%1 = text of %2").arg(D::str(p, "var"), D::file(p, "file")); },
        guard([](Run &run, const Action &a) {
            const Pdf::File f(A::existing(run, a.p, "file"));
            QVariantList l;
            QStringList all;
            for (const int i : Pdf::range(run.text(a.p, "pages"), f.pages())) {
                run.check();
                const QString t = f.text(i);
                l << t;
                all << t;
            }
            A::store(run, a.p, "var", A::lit(a.p, "as", "list") ? QVariant(l) : QVariant(all.join(QStringLiteral("\n\n"))));
        }),
        "Columns are separated by tabs. A scanned PDF has no text: use “Read text from the screen” on it");
    pdf("pdf.table", "Read a table from a PDF", {of(PT::File, "file", "File"), text("pages", "Pages").hint("Empty: all"), text("from", "Begins at the line with").hint("Words of its heading. Empty: at the top"), text("to", "Ends before the line with"), check("header", "The first row has the names of the columns", true), A::var("Store it in", "data")}, [](J p, LibP) { return QStringLiteral("%1 = table in %2").arg(D::str(p, "var"), D::file(p, "file")); },
        guard([](Run &run, const Action &a) {
            const Pdf::File f(A::existing(run, a.p, "file"));
            const QString from = run.text(a.p, "from").trimmed(), to = run.text(a.p, "to").trimmed();
            QStringList lines;
            bool on = from.isEmpty();
            for (const int i : Pdf::range(run.text(a.p, "pages"), f.pages()))
                for (const QString &l : f.text(i).split(QLatin1Char('\n'))) {
                    if (on && !to.isEmpty() && l.contains(to, Qt::CaseInsensitive)) on = false;
                    else if (on && l.contains(QLatin1Char('\t'))) lines << l;
                    else if (!on && !from.isEmpty() && l.contains(from, Qt::CaseInsensitive)) {
                        on = true;
                        if (l.contains(QLatin1Char('\t')) && run.flag(a.p, "header")) lines << l;  // the heading itself
                    }
                }
            for (QString &l : lines) {
                QStringList c = l.split(QLatin1Char('\t'));
                for (QString &x : c) x = x.trimmed();
                l = c.join(QLatin1Char('\t'));
            }
            if (lines.isEmpty()) throw RunError{QStringLiteral("no table was found in the PDF")};
            A::store(run, a.p, "var", Table::fromCsv(lines.join(QLatin1Char('\n')), QStringLiteral("\t"), run.flag(a.p, "header")).toVariant());
        }));
    pdf("pdf.join", "Put PDFs together", {lines("files", "Files, one per line").hint("A name with * is fine. Pages after a bar: C:\\a.pdf | 1-3"), of(PT::Expr, "list", "Or a list of files"), of(PT::SaveFile, "to", "Into")}, [](J p, LibP) { return QStringLiteral("PDFs → %1").arg(D::file(p, "to")); },
        guard([](Run &run, const Action &a) {
            QVector<Pdf::Part> ps;
            for (const QString &l : run.text(a.p, "files").split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
                const QString f = l.section(QLatin1Char('|'), 0, 0).trimmed().remove(QLatin1Char('"')), pages = l.section(QLatin1Char('|'), 1).trimmed();
                if (f.isEmpty()) continue;
                if (f.contains(QLatin1Char('*'))) {
                    for (const QFileInfo &x : QDir(QFileInfo(f).absolutePath()).entryInfoList({QFileInfo(f).fileName()}, QDir::Files, QDir::Name)) ps.append({x.absoluteFilePath(), pages});
                } else ps.append({f, pages});
            }
            if (!run.raw(a.p, "list").trimmed().isEmpty())
                for (const QVariant &v : A::value(run, a.p, "list").toList()) ps.append({Expr::toStr(v.typeId() == QMetaType::QVariantMap ? v.toMap().value(QStringLiteral("Path")) : v), {}});
            if (ps.isEmpty()) throw RunError{QStringLiteral("there are no files")};
            const QString to = A::path(run, a.p, "to");
            A::makeFolderFor(to);
            Pdf::join(ps, to);
        }));
    pdf("pdf.pages", "Take pages out of a PDF", {of(PT::File, "file", "File"), choice("how", "Make", {{"one", "One file of some pages"}, {"each", "A file of every page"}}), text("pages", "Pages", "1").when("how=one"), of(PT::SaveFile, "to", "Into").when("how=one"), of(PT::Folder, "dir", "Into the folder").when("how=each"), A::var("Store the files in", "")}, [](J p, LibP) { return A::lit(p, "how", "each") ? QStringLiteral("Every page of %1").arg(D::file(p, "file")) : QStringLiteral("Pages %1 of %2").arg(D::str(p, "pages"), D::file(p, "file")); },
        guard([](Run &run, const Action &a) {
            const QString f = A::existing(run, a.p, "file");
            QVariantList out;
            if (A::lit(a.p, "how", "one")) {
                const QString to = A::path(run, a.p, "to");
                A::makeFolderFor(to);
                Pdf::join({{f, run.text(a.p, "pages")}}, to);
                out << to;
            } else {
                const QString dir = A::path(run, a.p, "dir");
                QDir().mkpath(dir);
                const int n = Pdf::File(f).pages();
                for (int i = 1; i <= n; ++i) {
                    run.check();
                    const QString to = QDir::toNativeSeparators(QDir(dir).filePath(QStringLiteral("%1-%2.pdf").arg(QFileInfo(f).completeBaseName()).arg(i, n > 99 ? 3 : 2, 10, QLatin1Char('0'))));
                    Pdf::join({{f, QString::number(i)}}, to);
                    out << to;
                }
            }
            A::store(run, a.p, "var", out);
        }));
    pdf("pdf.info", "About a PDF", {of(PT::File, "file", "File"), choice("what", "Its", {{"pages", "Number of pages"}, {"Title", "Title"}, {"Author", "Author"}, {"Subject", "Subject"}}), A::var("Store it in", "pages")}, [](J p, LibP) { return QStringLiteral("%1 = %2 of %3").arg(D::str(p, "var"), D::pick(actionDefs(), "pdf.info", p, "what").toLower(), D::file(p, "file")); },
        guard([](Run &run, const Action &a) {
            const Pdf::File f(A::existing(run, a.p, "file"));
            A::store(run, a.p, "var", A::lit(a.p, "what", "pages") ? QVariant(double(f.pages())) : QVariant(f.info().value(run.raw(a.p, "what"))));
        }));
}
