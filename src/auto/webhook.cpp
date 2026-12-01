#include "auto/webhook.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include "auto/exprlib.h"
#include "engine/engine.h"
#include "engine/monitors.h"

QString WebHook::key(Library *lib) {
    QString k = lib->setting(QStringLiteral("hookKey")).toString();
    if (k.size() >= 16) return k;
    QByteArray b(18, 0);
    QRandomGenerator::system()->generate(reinterpret_cast<quint32 *>(b.data()), reinterpret_cast<quint32 *>(b.data()) + b.size() / 4);
    k = QString::fromLatin1(b.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    lib->settings[QStringLiteral("hookKey")] = k;
    QMetaObject::invokeMethod(lib, [lib] { lib->save(); }, Qt::QueuedConnection);
    return k;
}

WebHook::WebHook(Engine *e, Monitors *m) : QObject(m), m_e(e), m_m(m) {
    key(e->library());
    const int port = qBound(1024, e->library()->setting(QStringLiteral("hookPort"), 48651).toInt(), 65000);
    bool ok = false;
    for (int k = 0; k < 10 && !ok; ++k) ok = m_server.listen(QHostAddress::LocalHost, quint16(port + k));
    if (!ok) e->log(QStringLiteral("error"), QStringLiteral("Flows can't be called from outside: %1").arg(m_server.errorString()), nullptr);
    connect(&m_server, &QTcpServer::newConnection, this, [this] {
        while (QTcpSocket *s = m_server.nextPendingConnection()) {
            connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            connect(s, &QTcpSocket::readyRead, this, [this, s] { serve(s); });
            QTimer::singleShot(20000, s, [s] {
                if (!s->property("busy").toBool()) s->abort();
            });
        }
    });
}

QString WebHook::address(const QString &name) const {
    return m_server.isListening() ? QStringLiteral("http://127.0.0.1:%1/run/%2?key=%3").arg(m_server.serverPort()).arg(QString::fromLatin1(QUrl::toPercentEncoding(name)), key(m_e->library())) : QString();
}

WebHook::Request WebHook::parse(const QByteArray &in) {
    Request r;
    const qsizetype end = in.indexOf("\r\n\r\n");
    if (end < 0) {
        r.bad = in.size() > 32768;
        return r;
    }
    const QList<QByteArray> lines = in.left(end).split('\n');
    const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
    if (first.size() < 3) {
        r.bad = true;
        return r;
    }
    r.method = first[0];
    qint64 length = 0;
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray l = lines[i].trimmed();
        const qsizetype c = l.indexOf(':');
        const QByteArray name = l.left(c).trimmed().toLower(), v = l.mid(c + 1).trimmed();
        if (name == "content-length") length = v.toLongLong();
        else if (name == "host") r.host = v;
        else if (name == "x-keyrondo-key") r.query.insert(QStringLiteral("key"), QString::fromUtf8(v));
    }
    if (length < 0 || length > 8 * 1024 * 1024) {
        r.bad = true;
        return r;
    }
    if (in.size() - end - 4 < length) return r;
    r.body = in.mid(end + 4, length);
    const QUrl u = QUrl::fromEncoded(first[1]);
    r.path = u.path(QUrl::FullyDecoded).toUtf8();
    const auto items = QUrlQuery(u).queryItems(QUrl::FullyDecoded);
    for (const auto &q : items) r.query.insert(q.first, QString(q.second).replace(QLatin1Char('+'), QLatin1Char(' ')));
    r.complete = true;
    return r;
}

void WebHook::reply(QTcpSocket *s, int code, const QJsonObject &o) {
    const QByteArray b = QJsonDocument(o).toJson(QJsonDocument::Compact);
    const char *text = code == 200 ? "OK" : code == 202 ? "Accepted" : code == 403 ? "Forbidden" : code == 404 ? "Not Found" : code == 409 ? "Conflict" : code == 500 ? "Failed" : "Bad Request";
    s->write("HTTP/1.1 " + QByteArray::number(code) + ' ' + text + "\r\nContent-Type: application/json; charset=utf-8\r\nContent-Length: " + QByteArray::number(b.size()) + "\r\nConnection: close\r\n\r\n" + b);
    s->disconnectFromHost();
}

void WebHook::serve(QTcpSocket *s) {
    if (s->property("busy").toBool()) return;
    const QByteArray in = s->property("in").toByteArray() + s->readAll();
    s->setProperty("in", in);
    const Request r = parse(in);
    if (r.bad) return reply(s, 400, {{"error", "this isn't a request"}});
    if (!r.complete) return;
    s->setProperty("busy", true);
    // only under this PC's own name: a web page can't get here with a name of its own
    const QByteArray host = r.host.left(r.host.lastIndexOf(':') < 0 ? r.host.size() : r.host.lastIndexOf(':'));
    if (host != "127.0.0.1" && host != "localhost") return reply(s, 403, {{"error", "only from this PC"}});
    const QString given = r.query.value(QStringLiteral("key")).toString(), want = key(m_e->library());
    bool same = given.size() == want.size();
    for (int i = 0; i < want.size() && i < given.size(); ++i) same &= given[i] == want[i];
    if (!same) return reply(s, 403, {{"error", "the key is missing or wrong"}});
    if (!r.path.startsWith("/run/")) return reply(s, 404, {{"error", "/run/name"}});
    QVariantMap query = r.query;
    query.remove(QStringLiteral("key"));
    const bool wait = query.take(QStringLiteral("wait")).toString() == QLatin1String("1");
    QVariant body;
    QJsonParseError e;
    const QJsonDocument d = QJsonDocument::fromJson(r.body, &e);
    if (e.error == QJsonParseError::NoError) body = ExprLib::fromJson(d.isArray() ? QJsonValue(d.array()) : QJsonValue(d.object()));
    else body = QString::fromUtf8(r.body);
    QString err;
    const QString name = QString::fromUtf8(r.path.mid(5));
    // it may be over before one could listen for its end
    auto over = std::make_shared<QHash<quint64, QString>>();
    auto mine = std::make_shared<quint64>(0);
    QObject *ctx = wait ? new QObject(s) : nullptr;
    const auto done = [this, s](quint64 run, const QString &error) {
        if (!error.isEmpty()) return reply(s, 500, {{"run", double(run)}, {"error", error}});
        reply(s, 200, {{"run", double(run)}, {"done", true}, {"result", ExprLib::toJson(m_e->resultOf(run))}});
    };
    if (wait)
        connect(m_e, &Engine::runEnded, ctx, [over, mine, done, ctx](quint64 run, const QString &, const QString &error) {
            if (*mine == run) {
                ctx->deleteLater();
                done(run, error);
            } else if (!*mine) over->insert(run, error);
        }, Qt::QueuedConnection);
    const quint64 id = m_m->called(name, {{QStringLiteral("query"), query}, {QStringLiteral("body"), body}}, &err);
    if (!id) {
        delete ctx;
        return reply(s, err.startsWith(QLatin1String("no flow")) ? 404 : 409, {{"error", err}});
    }
    *mine = id;
    if (!wait) return reply(s, 202, {{"run", double(id)}, {"started", true}});
    if (over->contains(id)) {
        ctx->deleteLater();
        done(id, over->value(id));
    }
}
