// Finds, downloads, verifies and starts a newer installer. The same sources as EG Player's updater:
//   a GitHub repository   "owner/repo" (its latest release, with Keyrondo-Setup-<version>.exe attached)
//   a manifest            "https://example.com/latest.json"
//   a folder              "D:\releases", "\\server\share" (latest.json in it, or the newest installer)
// What comes from Keyrondo's own releases has to be signed with its release key (core/signing.h); from elsewhere a
// signature is checked when there is one.
#pragma once
#include <QCryptographicHash>
#include <QFile>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QVector>
#include <atomic>
#include <functional>

class QNetworkAccessManager;
class QNetworkReply;

struct UpdateInfo {
    QString version;
    QString location;  // an address or a path
    QString sha256, notes, date, source;
    qint64 size = 0;
    QString signedBy;  // the release key's name; "" when it isn't signed
    bool isUrl() const;
    bool newer() const;  // than this program
};
Q_DECLARE_METATYPE(UpdateInfo)

class Updater : public QObject {
    Q_OBJECT
public:
    enum Kind { None, GitHub, Url, Folder };
    explicit Updater(QObject *parent = nullptr);
    ~Updater() override;

    void check(const QString &source);
    void download(const UpdateInfo &info, const QString &toDir);
    void cancel();
    bool busy() const { return m_reply || m_copying; }

    static Kind classify(const QString &source, QString *value);
    static QVector<int> version(const QString &v);
    static bool newerThan(const QString &a, const QString &b);
    static UpdateInfo fromManifest(const QJsonObject &o, const QString &base, const QString &source, QString *err);
    static UpdateInfo fromGitHub(const QJsonObject &release, const QString &repo, QUrl *manifest, QUrl *signature, QString *err);
    // latest.json as it was published, and what was beside it in latest.json.sig (null: nothing)
    static UpdateInfo fromSigned(const QByteArray &manifest, const QByteArray *signature, bool mustBeSigned, const QString &base, const QString &source, QString *err);
    static bool ownReleases(const QString &source);  // Keyrondo's own repository on GitHub
    static UpdateInfo fromFolder(const QString &folder, QString *err);
    static QString installerName(const QString &nameOrPath);  // "" when it isn't one of ours
    static QString current();

    // ---- installing
    static QString installedDir();   // "" for a copy that wasn't installed
    static QStringList installerArgs(const QStringList &extra);
    // Starts the installer. The handle is for exitCode(); null and an error when Windows refused.
    static void *launch(const QString &installer, const QStringList &extra, QString *err);
    static QString commandLine(const QString &installer, const QStringList &args);
    static bool exitCode(void *process, int *code);  // false: still running
    static void closeProcess(void *process);

signals:
    void checked(const UpdateInfo &info, const QString &error);
    void progress(qint64 done, qint64 total);
    void downloaded(const QString &path, const QString &error);

private:
    void fetch(const QUrl &url, const QByteArray &accept, const std::function<void(const QByteArray &, int, const QString &)> &done);
    void checkGitHub(const QString &repo);
    void finishDownload(const QString &error);
    static bool allowed(const QUrl &url);
    QNetworkAccessManager *m_net;
    QNetworkReply *m_reply = nullptr;
    QFile m_file;
    QCryptographicHash m_hash{QCryptographicHash::Sha256};
    UpdateInfo m_info;
    QString m_dest;
    std::atomic<bool> m_cancel{false}, m_copying{false}, m_inThread{false};
    qint64 m_done = 0;
};
