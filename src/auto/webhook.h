// Other programs on this PC can start a flow by calling an address. Only from this PC, and only with the key.
#pragma once
#include <QObject>
#include <QTcpServer>
#include <QVariantMap>

class Monitors;
class Engine;

class WebHook : public QObject {
public:
    WebHook(Engine *e, Monitors *m);
    QString address(const QString &name) const;
    static QString key(class Library *lib);          // made the first time

private:
    struct Request {
        QByteArray method, path, host, body;
        QVariantMap query;
        bool complete = false, bad = false;
    };
    static Request parse(const QByteArray &in);
    void serve(QTcpSocket *s);
    static void reply(QTcpSocket *s, int code, const QJsonObject &o);
    Engine *m_e;
    Monitors *m_m;
    QTcpServer m_server;
};
