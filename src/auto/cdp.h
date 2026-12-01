// Edge or Chrome, remote-controlled the way their own developer tools do it. A browser of its own with a profile of its own:
// the one someone uses every day isn't touched.
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QTcpSocket>
#include <functional>
#include <memory>

#include "engine/run.h"

namespace Cdp {
struct Error {
    QString text;
};

// A conversation with one page.
class Page {
public:
    using Tick = std::function<void()>;   // called while waiting; throws to give up
    Page(const QString &wsUrl, Tick tick, bool ofPage = true);
    QJsonObject call(const QString &method, const QJsonObject &params = {}, int timeoutMs = 30000);
    // Runs JavaScript in the page and gives back what it returns.
    QJsonValue js(const QString &expression, int timeoutMs = 30000, bool await = true);
    // What the page does with elements: see the script in cdp.cpp. Waits until there is such an element.
    QJsonValue on(const QString &element, const QString &what, const QJsonArray &args, double timeoutS);
    void pump(int ms);                    // events
    bool waitEvent(const QString &name, int ms);
    int loads = 0;                        // how often a page was loaded
    QString id;

private:
    void send(const QByteArray &text);
    bool receive(QByteArray *text, int ms);
    void event(const QJsonObject &o);
    QTcpSocket m_s;
    Tick m_tick;
    QByteArray m_in, m_part;
    int m_next = 1;
    QStringList m_events;
};

class Browser : public Resource {
public:
    static std::shared_ptr<Browser> open(Run &run, const QString &kind, const QString &profile, bool hidden, const QString &dataDir);
    ~Browser() override;
    Page &page();                         // the one that's worked on
    void newTab(const QString &url);
    QJsonArray tabs();                    // title, url, id
    void use(const QString &id);
    void closeTab();
    void close();
    static QString find(const QString &kind);   // the program; "" when there is none
    bool leave = false;                   // open when the flow ends
    bool force = false;                   // closed by the flow itself: also one that was left open before
    QString version;

private:
    QByteArray http(const QString &method, const QString &path);
    quint16 m_port = 0;
    Page::Tick m_tick;
    std::unique_ptr<Page> m_page;
    bool m_closed = false;
    qint64 m_pid = 0;
    QString m_dir;                        // the profile's folder
};
}  // namespace Cdp
