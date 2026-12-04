// Mail on any mail server without a mail program: IMAP, as mail programs read it. Passwords come from the vault.
// Outlook.com and Microsoft 365 only let programs in with a Microsoft sign-in (OAuth), which this doesn't do.
#pragma once
#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>
#include <memory>

namespace Imap {
struct Server {
    QString host;
    int port = 993;
    QString security = QStringLiteral("tls");  // tls, starttls, none (none: only on this PC)
    QString user, secret;
    QString entry;                              // the vault entry the password is from, for a mail's Id
};

// A part of a mail, as the server describes it.
struct Part {
    QString section;      // "1", "2.1"
    QString type;         // "text/plain"
    QString charset, encoding, name, contentId, disposition;
    qint64 size = 0;
    bool attachment() const;
};

struct Mail {
    quint32 uid = 0, validity = 0;
    QString folder;
    QString from, address, to, cc, subject, messageId, keywords;
    QDateTime received;
    bool unread = false, flagged = false;
    qint64 size = 0;
    QVector<Part> parts;
    QString text;         // when it was asked for
    QStringList files() const;
    const Part *textPart() const;          // the text to read: plain if there is, else HTML
    QString id(const Server &s) const;     // imap://entry@host:port/folder?…: where it is, never the password
};

// What a mail's Id says.
struct Where {
    Server server;
    QString folder;
    quint32 validity = 0, uid = 0;
};
bool parseId(const QString &id, Where *out);

class Session {
public:
    using Go = std::function<bool()>;   // false: stop now
    explicit Session(Go go = {});
    ~Session();
    Session(const Session &) = delete;
    Session &operator=(const Session &) = delete;

    QString open(const Server &s);                         // "": logged in; else why not
    // "Inbox", "Sent", "Trash", "Archive/2026": by their names, and the usual ones by their use as well
    QString folder(const QString &path);
    QStringList folders();
    QString select(const QString &folder, bool write);    // "": it's open
    quint32 validity() const;
    quint32 next() const;                                  // the Id the next mail will have
    struct Search {
        bool unread = false;
        QDate since;
        QString from, subject, text;
        quint32 fromUid = 0;
    };
    QVector<quint32> search(const Search &q, QString *err);
    QString fetch(const QVector<quint32> &uids, bool text, QVector<Mail> *out);
    QString part(quint32 uid, const Part &p, QByteArray *data);    // decoded
    QString flag(quint32 uid, const QString &flag, bool on);       // \Seen, \Flagged, or a word of one's own
    QString copy(quint32 uid, const QString &folder, bool move);
    QString remove(quint32 uid);                                   // to the trash if there is one; else deleted
    void close();
    QString host() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

// What's new in a folder since the last look (with its text); the first look only takes note of what's there.
struct Watch {
    quint32 validity = 0, next = 0;
    QString look(Session &s, const QString &folder, QVector<Mail> *fresh);
};

// MIME and IMAP's own ways of writing
QString decodeHeader(const QByteArray &h);                    // "=?UTF-8?B?…?=" words
QByteArray decodeBody(const QByteArray &data, const QString &encoding);
QString toText(const QByteArray &data, const QString &charset);
QString htmlText(const QString &html);
QByteArray encodeFolder(const QString &name);                 // modified UTF-7
QString decodeFolder(const QByteArray &name);
}  // namespace Imap
