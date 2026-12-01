// Sending a mail without a mail program.
#pragma once
#include <QString>
#include <QStringList>
#include <functional>

namespace Smtp {
struct Mail {
    QString from, fromName, subject, text, html;
    QStringList to, cc, bcc, files;
};
struct Server {
    QString host;
    int port = 587;
    QString security = QStringLiteral("starttls");   // starttls, tls, none
    QString user, secret;
};
QByteArray mime(const Mail &m, QString *err);
QString send(const Server &s, const Mail &m, const std::function<bool()> &go);   // "": sent
QStringList addresses(const QString &list);          // "a@b.c; Name <d@e.f>"
QString address(const QString &one);
}  // namespace Smtp
