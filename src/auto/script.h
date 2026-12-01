// Scripts in other languages: AutoHotkey, PowerShell, Python and so on. Run once with their output, or left running.
#pragma once
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QVariantMap>
#include <QVector>
#include <functional>
#include <memory>

#include "core/model.h"

namespace Scripts {
struct Lang {
    QString id, name, ext;
    QString program;             // "" when it isn't installed
    QString get;                 // where it can be had
};
QVector<Lang> langs();           // all; what isn't there has no program
Lang lang(const QString &id);
QString guess(const QString &code, const QString &file = {});   // which language it's written in

// What is put in front of a script, so that it has these values as variables; and how it gives some back.
QString prelude(const QString &lang, const QVariantMap &vars);
QString hint(const QString &lang);

struct Result {
    int code = 0;
    QString out;
    QVariantMap vars;            // what it gave back: lines "KEYRONDO:name=value"
    QString error;               // it couldn't be started, took too long, was stopped
};
// Runs it and waits. `tick` is asked now and then whether to go on; output comes in pieces.
Result run(const QString &lang, const QString &code, const QVariantMap &vars, const QStringList &args, const QString &dir, double timeoutS, const std::function<bool()> &tick, const std::function<void(const QString &)> &onOut = {});
}  // namespace Scripts

// Scripts that stay on. They end with Keyrondo, and when everything is stopped.
class ScriptHost : public QObject {
    Q_OBJECT
public:
    explicit ScriptHost(QObject *parent = nullptr) : QObject(parent) {}
    ~ScriptHost() override;
    bool start(const Script &s, QString *err = nullptr);
    void stop(const QString &id);
    void stopAll();
    bool running(const QString &id) const;
    QStringList all() const;

signals:
    void changed();
    void ended(const QString &id, int code, const QString &out);

private:
    struct One {
        std::shared_ptr<QProcess> p;
        QString file;
    };
    mutable QMutex m_lock;
    QHash<QString, One> m_on;
};
