#include "core/updater.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QThread>
#include <QThreadPool>

#include "core/signing.h"
#include "version.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

static constexpr qint64 MOST = 400ll << 20;      // no installer is this big
static constexpr qint64 MOST_JSON = 2ll << 20;
static constexpr qint64 MOST_SIG = 64 << 10;
static const QLatin1String OWN_REPO("Emmanuel-grams/keyrondo");  // where Keyrondo's releases are, signed

static const QRegularExpression &installerRe() {
    static const QRegularExpression re(QStringLiteral("^Keyrondo-Setup-(\\d+(?:\\.\\d+){0,3})\\.exe$"), QRegularExpression::CaseInsensitiveOption);
    return re;
}

QString Updater::current() { return QStringLiteral(EG_VERSION); }
bool UpdateInfo::isUrl() const { return location.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) || location.startsWith(QLatin1String("https://"), Qt::CaseInsensitive); }
bool UpdateInfo::newer() const { return Updater::newerThan(version, Updater::current()); }

Updater::Updater(QObject *parent) : QObject(parent), m_net(new QNetworkAccessManager(this)) {
    qRegisterMetaType<UpdateInfo>();
    m_net->setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
}

Updater::~Updater() {
    disconnect();
    cancel();
    while (m_inThread) QThread::msleep(5);
}

// ------------------------------------------------------------------------------------------------ parsing
QVector<int> Updater::version(const QString &v) {
    QVector<int> out;
    static const QRegularExpression num(QStringLiteral("\\d+"));
    auto it = num.globalMatch(v);
    while (it.hasNext() && out.size() < 4) out.append(it.next().captured().left(9).toInt());
    while (out.size() < 4) out.append(0);
    return out;
}

bool Updater::newerThan(const QString &a, const QString &b) { return version(a) > version(b); }

QString Updater::installerName(const QString &s) {
    const QString n = s.mid(qMax(s.lastIndexOf(QLatin1Char('/')), s.lastIndexOf(QLatin1Char('\\'))) + 1);
    return installerRe().match(n).hasMatch() ? n : QString();
}

Updater::Kind Updater::classify(const QString &source, QString *value) {
    QString s = source.trimmed();
    if (s.size() > 1 && s.startsWith(QLatin1Char('"')) && s.endsWith(QLatin1Char('"'))) s = s.mid(1, s.size() - 2).trimmed();
    *value = s;
    if (s.isEmpty()) return None;
    static const QRegularExpression gh(QStringLiteral("^(?:github:|https?://(?:www\\.)?github\\.com/)([\\w.-]+)/([\\w.-]+?)(?:\\.git)?/?$"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression plain(QStringLiteral("^[\\w.-]+/[\\w.-]+$"));
    const auto m = gh.match(s);
    if (m.hasMatch()) {
        *value = m.captured(1) + QLatin1Char('/') + m.captured(2);
        return GitHub;
    }
    if (plain.match(s).hasMatch() && !QFileInfo::exists(s)) return GitHub;
    if (s.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) || s.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) return Url;
    return Folder;
}

UpdateInfo Updater::fromManifest(const QJsonObject &o, const QString &base, const QString &source, QString *err) {
    UpdateInfo i;
    i.version = o.value(QStringLiteral("version")).toString().trimmed();
    const QString inst = o.value(QStringLiteral("installer")).toString().trimmed();
    static const QRegularExpression ver(QStringLiteral("^\\d+(\\.\\d+){0,3}$"));
    if (!ver.match(i.version).hasMatch() || inst.isEmpty()) {
        *err = QStringLiteral("latest.json has no version or no installer.");
        return {};
    }
    const auto named = installerRe().match(installerName(inst));
    if (!named.hasMatch()) {
        *err = QStringLiteral("latest.json names “%1”, which isn't a Keyrondo installer.").arg(inst.left(80));
        return {};
    }
    if (version(named.captured(1)) != version(i.version)) {  // would be offered again and again
        *err = QStringLiteral("latest.json says version %1, but its installer is %2.").arg(i.version, named.captured(1));
        return {};
    }
    const QUrl b(base);
    if (b.scheme() == QLatin1String("http") || b.scheme() == QLatin1String("https")) {
        i.location = b.resolved(QUrl(inst)).toString(QUrl::FullyEncoded);
        if (!i.isUrl()) {  // a manifest from the internet has no business with files on this PC
            *err = QStringLiteral("latest.json names an installer that isn't on the internet.");
            return {};
        }
    } else i.location = QDir::isAbsolutePath(inst) ? inst : QDir(base).filePath(inst);
    i.sha256 = o.value(QStringLiteral("sha256")).toString().trimmed().toLower();
    i.notes = o.value(QStringLiteral("notes")).toString();
    i.date = o.value(QStringLiteral("date")).toString().left(10);
    i.size = qint64(o.value(QStringLiteral("size")).toDouble());
    i.source = source;
    return i;
}

bool Updater::ownReleases(const QString &source) {
    QString v;
    return classify(source, &v) == GitHub && v.compare(OWN_REPO, Qt::CaseInsensitive) == 0;
}

// The signature is over latest.json exactly as it was published; only then is it read.
UpdateInfo Updater::fromSigned(const QByteArray &manifest, const QByteArray *signature, bool mustBeSigned, const QString &base, const QString &source, QString *err) {
    if (signature && !Signing::isSignature(*signature)) signature = nullptr;  // a web page where it would be: none
    QString who, e;
    if (signature && !Signing::check(manifest, *signature, Signing::trusted(), &who, &e)) {
        *err = QStringLiteral("This update can't be trusted, so it isn't installed. %1").arg(e);
        return {};
    }
    if (!signature && mustBeSigned) {
        *err = QStringLiteral("This update isn't signed with Keyrondo's release key, so it isn't installed.");
        return {};
    }
    QByteArray b = manifest;
    if (b.startsWith("\xEF\xBB\xBF")) b = b.mid(3);
    QJsonParseError pe;
    const auto d = QJsonDocument::fromJson(b, &pe);
    if (pe.error != QJsonParseError::NoError) {
        *err = QStringLiteral("latest.json can't be read: %1").arg(pe.errorString());
        return {};
    }
    UpdateInfo i = fromManifest(d.object(), base, source, err);
    if (err->isEmpty()) i.signedBy = who;
    return i;
}

UpdateInfo Updater::fromFolder(const QString &folder, QString *err) {
    QFileInfo fi(folder);
    QString manifest = folder + QStringLiteral("/latest.json"), dir = folder;
    if (fi.isFile() && fi.suffix().compare(QLatin1String("json"), Qt::CaseInsensitive) == 0) {
        manifest = folder;
        dir = fi.absolutePath();
    }
    if (!QFileInfo(dir).isDir()) {
        *err = QStringLiteral("The folder with updates wasn't found:\n%1").arg(QDir::toNativeSeparators(folder));
        return {};
    }
    const QString shown = QDir::toNativeSeparators(dir);
    QFile f(manifest);
    if (f.open(QIODevice::ReadOnly)) {
        const QByteArray b = f.read(MOST_JSON);
        QFile s(manifest + QStringLiteral(".sig"));
        QByteArray sig;
        const bool has = s.open(QIODevice::ReadOnly) && (sig = s.read(MOST_SIG), true);
        return fromSigned(b, has ? &sig : nullptr, false, dir, shown, err);
    }
    UpdateInfo best;
    for (const QFileInfo &x : QDir(dir).entryInfoList({QStringLiteral("Keyrondo-Setup-*.exe")}, QDir::Files)) {
        const auto m = installerRe().match(x.fileName());
        if (m.hasMatch() && (best.version.isEmpty() || newerThan(m.captured(1), best.version))) best = {m.captured(1), x.absoluteFilePath(), {}, {}, x.lastModified().toString(QStringLiteral("yyyy-MM-dd")), shown, x.size(), {}};
    }
    if (best.version.isEmpty()) *err = QStringLiteral("There's no Keyrondo-Setup-<version>.exe in\n%1").arg(shown);
    return best;
}

// ----------------------------------------------------------------------------------------------- checking
// Over the internet only encrypted; this PC itself is fine (tests).
bool Updater::allowed(const QUrl &u) {
    const QString h = u.host();
    return u.scheme() == QLatin1String("https") || (u.scheme() == QLatin1String("http") && (h == QLatin1String("127.0.0.1") || h == QLatin1String("localhost")));
}

void Updater::fetch(const QUrl &url, const QByteArray &accept, const std::function<void(const QByteArray &, int, const QString &)> &done) {
    if (!allowed(url)) return done({}, 0, QStringLiteral("Updates are only taken from https:// addresses."));
    QNetworkRequest rq(url);
    rq.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Keyrondo-Updater"));
    rq.setRawHeader("Accept", accept);
    rq.setTransferTimeout(20000);
    m_reply = m_net->get(rq);
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 n) {
        if (n > MOST_JSON && m_reply) m_reply->abort();
    });
    connect(m_reply, &QNetworkReply::finished, this, [this, done] {
        QNetworkReply *r = m_reply;
        m_reply = nullptr;
        r->deleteLater();
        const int st = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (st >= 400) return done({}, st, QStringLiteral("The server answered %1.").arg(st));
        if (r->error() != QNetworkReply::NoError) return done({}, st, QStringLiteral("Couldn't connect: %1.").arg(r->errorString()));
        done(r->readAll(), st, {});
    });
}

void Updater::check(const QString &source) {
    if (busy()) return;
    QString v;
    switch (classify(source, &v)) {
    case None: emit checked({}, QStringLiteral("No update source is set.")); return;
    case GitHub: checkGitHub(v); return;
    case Url: {
        QUrl url(v);
        if (v.endsWith(QLatin1Char('/'))) url = QUrl(v + QStringLiteral("latest.json"));
        fetch(url, "application/json", [this, url](const QByteArray &b, int, const QString &e) {
            if (!e.isEmpty()) return emit checked({}, e);
            QByteArray plain = b;
            if (plain.startsWith("\xEF\xBB\xBF")) plain = plain.mid(3);
            QJsonParseError pe;
            QJsonDocument::fromJson(plain, &pe);
            if (pe.error != QJsonParseError::NoError) return emit checked({}, QStringLiteral("What's at that address isn't an update manifest."));
            QUrl sig = url;
            sig.setPath(url.path() + QStringLiteral(".sig"));
            fetch(sig, "application/octet-stream", [this, url, b](const QByteArray &sb, int st, const QString &se) {
                if (!se.isEmpty() && st < 400) return emit checked({}, QStringLiteral("The signature beside latest.json can't be fetched: %1").arg(se));
                QString err;
                const UpdateInfo i = fromSigned(b, st < 400 ? &sb : nullptr, false, url.toString(), url.toString(), &err);
                emit checked(i, err);
            });
        });
        return;
    }
    case Folder: {
        // a folder on a network can take its time
        QPointer<Updater> self(this);
        QThreadPool::globalInstance()->start([self, v] {
            QString err;
            const UpdateInfo i = fromFolder(v, &err);
            QMetaObject::invokeMethod(qApp, [self, i, err] {
                if (self) emit self->checked(i, err);
            }, Qt::QueuedConnection);
        });
        return;
    }
    }
}

UpdateInfo Updater::fromGitHub(const QJsonObject &rel, const QString &repo, QUrl *manifest, QUrl *signature, QString *err) {
    UpdateInfo i;
    for (const auto &x : rel.value(QStringLiteral("assets")).toArray()) {
        const QJsonObject a = x.toObject();
        const QString name = a.value(QStringLiteral("name")).toString(), url = a.value(QStringLiteral("browser_download_url")).toString();
        const auto m = installerRe().match(name);
        if (m.hasMatch()) {
            i.location = url;
            i.size = qint64(a.value(QStringLiteral("size")).toDouble());
            const QString dg = a.value(QStringLiteral("digest")).toString().toLower();
            i.sha256 = dg.startsWith(QLatin1String("sha256:")) ? dg.mid(7) : QString();
            i.version = m.captured(1);  // not the release's name: what's offered has to be what's installed
        } else if (name == QLatin1String("latest.json")) *manifest = QUrl(url);
        else if (name == QLatin1String("latest.json.sig")) *signature = QUrl(url);
    }
    if (i.location.isEmpty()) {
        *err = QStringLiteral("The latest release of %1 has no Keyrondo-Setup-<version>.exe.").arg(repo);
        return {};
    }
    i.notes = rel.value(QStringLiteral("body")).toString();
    i.date = rel.value(QStringLiteral("published_at")).toString().left(10);
    i.source = QStringLiteral("GitHub · ") + repo;
    return i;
}

void Updater::checkGitHub(const QString &repo) {
    fetch(QUrl(QStringLiteral("https://api.github.com/repos/%1/releases/latest").arg(repo)), "application/vnd.github+json", [this, repo](const QByteArray &b, int st, const QString &e) {
        if (st == 404) return emit checked({}, QStringLiteral("There's no published release in the GitHub repository %1.").arg(repo));
        if (st == 403 || st == 429) return emit checked({}, QStringLiteral("GitHub doesn't answer more update checks from this network just now. Try again in an hour."));
        if (!e.isEmpty()) return emit checked({}, e);
        QUrl manifest, sig;
        QString err;
        const UpdateInfo i = fromGitHub(QJsonDocument::fromJson(b).object(), repo, &manifest, &sig, &err);
        if (!err.isEmpty()) return emit checked(i, err);
        const bool must = ownReleases(repo);
        if (!must && sig.isEmpty()) {  // a repository of someone else's, as it always was
            if (!i.sha256.isEmpty() || manifest.isEmpty()) return emit checked(i, err);
            fetch(manifest, "application/json", [this, i](const QByteArray &mb, int, const QString &) {
                UpdateInfo j = i;
                j.sha256 = QJsonDocument::fromJson(mb).object().value(QStringLiteral("sha256")).toString().trimmed().toLower();
                emit checked(j, {});
            });
            return;
        }
        // signed: what's offered is what latest.json says, notes and all; the release's page isn't signed
        if (manifest.isEmpty()) return emit checked({}, QStringLiteral("The latest release of %1 has no latest.json, so it can't be verified and isn't installed.").arg(repo));
        fetch(manifest, "application/json", [this, i, sig, must, manifest](const QByteArray &mb, int, const QString &me) {
            if (!me.isEmpty()) return emit checked({}, me);
            auto finish = [this, i, mb, must, manifest](const QByteArray *sb) {
                QString e;
                UpdateInfo j = fromSigned(mb, sb, must, manifest.toString(), i.source, &e);
                if (!e.isEmpty()) return emit checked({}, e);
                if (installerName(j.location).compare(installerName(i.location), Qt::CaseInsensitive) != 0)
                    return emit checked({}, QStringLiteral("latest.json names another installer than the release has, so nothing is installed."));
                j.location = i.location;
                if (j.date.isEmpty()) j.date = i.date;
                emit checked(j, {});
            };
            if (sig.isEmpty()) return finish(nullptr);
            fetch(sig, "application/octet-stream", [this, finish](const QByteArray &sb, int, const QString &se) {
                if (!se.isEmpty()) return emit checked({}, QStringLiteral("The release's signature can't be fetched: %1").arg(se));
                finish(&sb);
            });
        });
    });
}

// -------------------------------------------------------------------------------------------- downloading
void Updater::download(const UpdateInfo &info, const QString &toDir) {
    if (busy()) return;
    m_info = info;
    m_cancel = false;
    m_done = 0;
    m_hash.reset();
    static const QRegularExpression sha(QStringLiteral("^[0-9a-f]{64}$"));
    if (info.isUrl() && !sha.match(info.sha256).hasMatch()) return emit downloaded({}, QStringLiteral("This update has no checksum, so it can't be verified and isn't installed."));
    if (info.isUrl() && !allowed(QUrl(info.location))) return emit downloaded({}, QStringLiteral("Updates are only taken from https:// addresses."));
    QDir dir(toDir);
    if (!dir.mkpath(QStringLiteral("."))) return emit downloaded({}, QStringLiteral("%1 can't be created.").arg(toDir));
    QString name = installerName(info.isUrl() ? QUrl(info.location).path() : info.location);
    if (name.isEmpty()) name = QStringLiteral("Keyrondo-Setup-%1.exe").arg(info.version);
    for (const QString &old : dir.entryList({QStringLiteral("Keyrondo-Setup-*")}, QDir::Files)) dir.remove(old);  // earlier ones
    m_dest = dir.filePath(name);
    m_file.setFileName(m_dest + QStringLiteral(".part"));
    if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return emit downloaded({}, QStringLiteral("Can't write %1: %2").arg(m_file.fileName(), m_file.errorString()));

    if (!info.isUrl()) {
        m_copying = m_inThread = true;
        QThreadPool::globalInstance()->start([this] {
            QFile src(m_info.location);
            QString err;
            if (!src.open(QIODevice::ReadOnly)) err = QStringLiteral("The installer isn't there:\n%1").arg(QDir::toNativeSeparators(m_info.location));
            const qint64 total = src.size();
            while (err.isEmpty() && !src.atEnd()) {
                if (m_cancel) {
                    err = QStringLiteral("Cancelled.");
                    break;
                }
                const QByteArray c = src.read(1 << 20);
                if (c.isEmpty() || m_done > MOST) {
                    err = QStringLiteral("The installer can't be read: %1").arg(src.errorString());
                    break;
                }
                if (m_file.write(c) != c.size()) err = m_file.errorString();
                m_hash.addData(c);
                m_done += c.size();
                emit progress(m_done, total);
            }
            QMetaObject::invokeMethod(this, [this, err] {
                m_copying = false;
                finishDownload(err);
            }, Qt::QueuedConnection);
            m_inThread = false;
        });
        return;
    }
    QNetworkRequest rq((QUrl(info.location)));
    rq.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Keyrondo-Updater"));
    rq.setTransferTimeout(30000);
    m_reply = m_net->get(rq);
    connect(m_reply, &QNetworkReply::readyRead, this, [this] {
        const QByteArray c = m_reply->readAll();
        m_hash.addData(c);
        m_done += c.size();
        if (m_file.write(c) != c.size() || m_done > MOST) {
            m_cancel = true;
            m_reply->abort();
        }
    });
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 d, qint64 t) { emit progress(d, t > 0 ? t : m_info.size); });
    connect(m_reply, &QNetworkReply::finished, this, [this] {
        QNetworkReply *r = m_reply;
        m_reply = nullptr;
        r->deleteLater();
        const int st = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        QString err;
        if (m_cancel) err = QStringLiteral("Cancelled.");
        else if (st >= 400) err = QStringLiteral("The download failed: the server answered %1.").arg(st);
        else if (r->error() != QNetworkReply::NoError) err = QStringLiteral("The download failed: %1.").arg(r->errorString());
        finishDownload(err);
    });
}

void Updater::finishDownload(const QString &error) {
    QString err = error;
    m_file.close();
    if (err.isEmpty() && m_file.error() != QFileDevice::NoError) err = m_file.errorString();
    if (err.isEmpty() && !m_info.sha256.isEmpty() && QString::fromLatin1(m_hash.result().toHex()) != m_info.sha256)
        err = QStringLiteral("The installer isn't the one that was published (its SHA-256 is another one), so it has been thrown away.");
    if (err.isEmpty() && m_done < 1 << 20) err = QStringLiteral("The installer is too small to be one.");
    if (!err.isEmpty()) {
        m_file.remove();
        return emit downloaded({}, err);
    }
    QFile::remove(m_dest);
    if (!m_file.rename(m_dest)) return emit downloaded({}, QStringLiteral("Can't write %1: %2").arg(m_dest, m_file.errorString()));
    emit downloaded(m_dest, {});
}

void Updater::cancel() {
    m_cancel = true;
    if (m_reply) m_reply->abort();
}

// --------------------------------------------------------------------------------------------- installing
QString Updater::installedDir() {
    const QString d = QCoreApplication::applicationDirPath();
    return QDir(d).entryList({QStringLiteral("unins*.exe")}, QDir::Files).isEmpty() ? QString() : d;
}

QStringList Updater::installerArgs(const QStringList &extra) {
    QString scope = QStringLiteral("/CURRENTUSER");
    const QString d = QDir::cleanPath(installedDir()).toLower();
    if (!d.isEmpty())
        for (const char *e : {"ProgramFiles", "ProgramW6432", "ProgramFiles(x86)"}) {
            const QString pf = QDir::cleanPath(qEnvironmentVariable(e)).toLower();
            if (!pf.isEmpty() && d.startsWith(pf + QLatin1Char('/'))) scope = QStringLiteral("/ALLUSERS");
        }
    QStringList a{QStringLiteral("/SILENT"), QStringLiteral("/SP-"), QStringLiteral("/SUPPRESSMSGBOXES"), QStringLiteral("/NORESTART"), QStringLiteral("/CLOSEAPPLICATIONS"), scope};
    if (!d.isEmpty()) a << QStringLiteral("/DIR=") + QDir::toNativeSeparators(installedDir());  // where this copy is
    return a + extra;
}

QString Updater::commandLine(const QString &installer, const QStringList &args) {
    QString cmd = QLatin1Char('"') + QDir::toNativeSeparators(installer) + QLatin1Char('"');
    for (const QString &a : args) {
        const int eq = int(a.indexOf(QLatin1Char('=')));
        cmd += QLatin1Char(' ') + (a.contains(QLatin1Char(' ')) && eq > 0 ? a.left(eq + 1) + QLatin1Char('"') + a.mid(eq + 1) + QLatin1Char('"') : a);
    }
    return cmd;
}

void *Updater::launch(const QString &installer, const QStringList &extra, QString *err) {
    const QString cmd = commandLine(installer, installerArgs(extra));
    const QString cwd = QDir::toNativeSeparators(QFileInfo(installer).absolutePath());
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    std::wstring line = cmd.toStdWString();
    if (CreateProcessW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(installer).utf16()), line.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP, nullptr,
                       reinterpret_cast<const wchar_t *>(cwd.utf16()), &si, &pi)) {
        CloseHandle(pi.hThread);
        return pi.hProcess;
    }
    const DWORD e = GetLastError();
    // access denied, virus found, blocked by policy: what security software answers with
    if (e == 5 || e == 225 || e == 1260 || e == 4551 || e == 4556)
        *err = QStringLiteral("Your antivirus or Windows security blocked the installer. It's a new program that isn't code-signed, so some products (Avast's CyberCapture, for example) hold it back to analyse it first. "
                              "Allow it there, or wait until it has been checked, then try again. You can also click Show installer and run it yourself.");
    else if (e == 740) *err = QStringLiteral("The installer needs administrator rights. Click Show installer and run it yourself.");
    else *err = QStringLiteral("The installer can't be started: %1").arg(qt_error_string(int(e)));
    return nullptr;
}

bool Updater::exitCode(void *p, int *code) {
    DWORD c = 0;
    if (WaitForSingleObject(p, 0) == WAIT_TIMEOUT) return false;
    GetExitCodeProcess(p, &c);
    *code = int(c);
    return true;
}

void Updater::closeProcess(void *p) {
    if (p) CloseHandle(p);
}
