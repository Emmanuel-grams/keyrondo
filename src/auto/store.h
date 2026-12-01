// What Automation keeps: passwords (in Windows' own vault), work lists, and the history of what ran.
#pragma once
#include <QDateTime>
#include <QJsonObject>
#include <QMutex>
#include <QString>
#include <QVector>

#include "auto/table.h"

// ---- passwords: in the Windows Credential Manager, for this Windows user only. Never in macros, files or the log.
namespace Vault {
struct Entry {
    QString name, user, secret;
};
bool get(const QString &name, Entry *out);
bool set(const Entry &e, QString *err = nullptr);
bool remove(const QString &name);
QVector<Entry> list();      // without the secrets
}  // namespace Vault

// ---- work lists: what is still to do, what is done and what failed; kept between runs
class Queue {
public:
    struct Item {
        QString id;
        QVariantMap data;
        QString state = QStringLiteral("new");  // new, working, done, failed
        QString note;
        int tries = 0;
        QDateTime added, changed;
    };
    Queue(const QString &dir, const QString &name);
    static QStringList names(const QString &dir);
    static bool erase(const QString &dir, const QString &name);

    int add(const QVariant &items, const QString &key);   // how many were new; key: a column that says which are the same
    bool next(Item *out);                                  // the next one to do, which is being worked on now
    bool mark(const QString &id, const QString &state, const QString &note, int tries = 1);  // failed: tried again up to `tries` times
    int reset(const QString &state);                       // to be done again
    int clear(const QString &state);                       // "": all
    int count(const QString &state) const;
    Table table() const;
    QVector<Item> items() const { return m_items; }

private:
    void load();
    void save() const;
    QString m_file;
    QVector<Item> m_items;
};

// ---- history: every run of a flow, for good (the last few thousand)
struct Past {
    QString macroId, name, source, result, error;   // result: done, failed, stopped
    QDateTime at;
    double seconds = 0;
    int failedRows = 0;
    QString failedAt;                                // the action that failed
    QVector<QPair<QString, double>> steps;           // what they were called, and when they began
    QString picture;                                 // of the screen, when it failed
    QJsonObject toJson() const;
    static Past fromJson(const QJsonObject &o);
};
class History {
public:
    explicit History(const QString &dir);
    void add(const Past &p);
    QVector<Past> list() const;                      // the newest first
    QVector<Past> of(const QString &macroId) const;
    void clear();
    QString pictures() const;                        // the folder

private:
    mutable QMutex m_lock;
    QString m_dir;
    QVector<Past> m_all;
};

// ---- versions of a flow, so that an earlier one can be had back
class Versions {
public:
    explicit Versions(const QString &dir) : m_dir(dir + QStringLiteral("/versions")) {}
    struct V {
        QDateTime at;
        QString file;
        int actions = 0;
    };
    void keep(const QString &id, const QJsonObject &macro);   // at most one every few minutes, and only when it's another
    QVector<V> list(const QString &id) const;                 // the newest first
    QJsonObject load(const V &v) const;

private:
    QString m_dir;
};
