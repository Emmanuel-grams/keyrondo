#include "auto/store.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>
#include <QUuid>

#include "auto/exprlib.h"
#include "core/expr.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincred.h>

// =================================================================================================== Vault
namespace Vault {
static const QString PRE = QStringLiteral("Keyrondo/");

static const wchar_t *W(const QString &s) { return reinterpret_cast<const wchar_t *>(s.utf16()); }

bool get(const QString &name, Entry *out) {
    PCREDENTIALW c = nullptr;
    if (!CredReadW(W(PRE + name.trimmed()), CRED_TYPE_GENERIC, 0, &c)) return false;
    if (out) {
        out->name = name.trimmed();
        out->user = c->UserName ? QString::fromWCharArray(c->UserName) : QString();
        out->secret = QString::fromUtf16(reinterpret_cast<const char16_t *>(c->CredentialBlob), int(c->CredentialBlobSize / 2));
    }
    CredFree(c);
    return true;
}

bool set(const Entry &e, QString *err) {
    const QString target = PRE + e.name.trimmed();
    if (e.name.trimmed().isEmpty()) {
        if (err) *err = QStringLiteral("it needs a name");
        return false;
    }
    if (e.secret.size() * 2 > CRED_MAX_CREDENTIAL_BLOB_SIZE) {
        if (err) *err = QStringLiteral("it's too long");
        return false;
    }
    CREDENTIALW c{};
    c.Type = CRED_TYPE_GENERIC;
    c.TargetName = const_cast<wchar_t *>(W(target));
    c.CredentialBlobSize = DWORD(e.secret.size() * 2);
    c.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<ushort *>(e.secret.utf16()));
    c.Persist = CRED_PERSIST_LOCAL_MACHINE;
    c.UserName = const_cast<wchar_t *>(W(e.user));
    if (CredWriteW(&c, 0)) return true;
    if (err) *err = QStringLiteral("Windows didn't take it (error %1)").arg(GetLastError());
    return false;
}

bool remove(const QString &name) { return CredDeleteW(W(PRE + name.trimmed()), CRED_TYPE_GENERIC, 0); }

QVector<Entry> list() {
    QVector<Entry> v;
    DWORD n = 0;
    PCREDENTIALW *c = nullptr;
    const QString filter = PRE + QLatin1Char('*');
    if (!CredEnumerateW(W(filter), 0, &n, &c)) return v;
    for (DWORD i = 0; i < n; ++i) {
        Entry e;
        e.name = QString::fromWCharArray(c[i]->TargetName).mid(PRE.size());
        e.user = c[i]->UserName ? QString::fromWCharArray(c[i]->UserName) : QString();
        v.append(e);
    }
    CredFree(c);
    return v;
}
}  // namespace Vault

// =================================================================================================== Queue
static QString queueFile(const QString &dir, const QString &name) { return dir + QStringLiteral("/queues/") + ExprLib::safeName(name.trimmed().isEmpty() ? QStringLiteral("work") : name.trimmed()) + QStringLiteral(".json"); }

Queue::Queue(const QString &dir, const QString &name) : m_file(queueFile(dir, name)) { load(); }

QStringList Queue::names(const QString &dir) {
    QStringList l;
    for (const QFileInfo &f : QDir(dir + QStringLiteral("/queues")).entryInfoList({QStringLiteral("*.json")}, QDir::Files, QDir::Name)) l << f.completeBaseName();
    return l;
}

bool Queue::erase(const QString &dir, const QString &name) { return QFile::remove(queueFile(dir, name)); }

void Queue::load() {
    m_items.clear();
    QFile f(m_file);
    if (!f.open(QIODevice::ReadOnly)) return;
    for (const auto &x : QJsonDocument::fromJson(f.readAll()).array()) {
        const QJsonObject o = x.toObject();
        Item i;
        i.id = o["id"].toString();
        i.data = ExprLib::fromJson(o["data"]).toMap();
        i.state = o["state"].toString();
        i.note = o["note"].toString();
        i.tries = o["tries"].toInt();
        i.added = QDateTime::fromString(o["added"].toString(), Qt::ISODate);
        i.changed = QDateTime::fromString(o["changed"].toString(), Qt::ISODate);
        m_items.append(i);
    }
}

void Queue::save() const {
    QDir().mkpath(QFileInfo(m_file).absolutePath());
    QJsonArray a;
    for (const Item &i : m_items) a.append(QJsonObject{{"id", i.id}, {"data", ExprLib::toJson(i.data)}, {"state", i.state}, {"note", i.note}, {"tries", i.tries}, {"added", i.added.toString(Qt::ISODate)}, {"changed", i.changed.toString(Qt::ISODate)}});
    QSaveFile f(m_file);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(QJsonDocument(a).toJson(QJsonDocument::Compact));
    f.commit();
}

// two flows may use one list: each change is made on what's on the disk
#define LOCKED                               \
    QDir().mkpath(QFileInfo(m_file).absolutePath()); \
    QLockFile lock(m_file + QStringLiteral(".lock")); \
    lock.setStaleLockTime(20000);            \
    lock.tryLock(10000);                     \
    load();

int Queue::add(const QVariant &items, const QString &key) {
    LOCKED
    const Table t = Table::from(items);
    const int k = key.trimmed().isEmpty() ? -1 : t.col(key);
    if (!key.trimmed().isEmpty() && k < 0) throw Expr::Error{QStringLiteral("there's no column “%1”").arg(key)};
    QSet<QString> have;
    if (k >= 0)
        for (const Item &i : std::as_const(m_items)) have.insert(Expr::toStr(i.data.value(t.cols[k])).trimmed().toLower());
    int n = 0;
    for (int r = 0; r < t.rows.size(); ++r) {
        Item i;
        i.data = t.row(r);
        if (k >= 0) {
            const QString v = Expr::toStr(t.at(r, k)).trimmed().toLower();
            if (have.contains(v)) continue;
            have.insert(v);
        }
        i.id = QUuid::createUuid().toString(QUuid::Id128).left(12);
        i.added = i.changed = QDateTime::currentDateTime();
        m_items.append(i);
        ++n;
    }
    save();
    return n;
}

bool Queue::next(Item *out) {
    LOCKED
    for (Item &i : m_items) {
        // one that has been worked on for an hour was left behind by a run that broke off
        const bool left = i.state == QLatin1String("working") && i.changed.secsTo(QDateTime::currentDateTime()) > 3600;
        if (i.state != QLatin1String("new") && !left) continue;
        i.state = QStringLiteral("working");
        ++i.tries;
        i.changed = QDateTime::currentDateTime();
        *out = i;
        save();
        return true;
    }
    return false;
}

bool Queue::mark(const QString &id, const QString &state, const QString &note, int tries) {
    LOCKED
    for (Item &i : m_items) {
        if (i.id != id) continue;
        i.state = state == QLatin1String("failed") && i.tries < tries ? QStringLiteral("new") : state;
        i.note = note;
        i.changed = QDateTime::currentDateTime();
        save();
        return true;
    }
    return false;
}

int Queue::reset(const QString &state) {
    LOCKED
    int n = 0;
    for (Item &i : m_items)
        if (i.state == state) {
            i.state = QStringLiteral("new");
            i.tries = 0;
            i.note.clear();
            ++n;
        }
    save();
    return n;
}

int Queue::clear(const QString &state) {
    LOCKED
    const int n = int(m_items.size());
    m_items.removeIf([&](const Item &i) { return state.isEmpty() || i.state == state; });
    save();
    return n - int(m_items.size());
}

int Queue::count(const QString &state) const {
    int n = 0;
    for (const Item &i : m_items) n += state.isEmpty() || i.state == state;
    return n;
}

Table Queue::table() const {
    Table t;
    t.cols = {QStringLiteral("State"), QStringLiteral("Tries"), QStringLiteral("Note"), QStringLiteral("Changed")};
    for (const Item &i : m_items) {
        QVariantMap m = i.data;
        m.insert(QStringLiteral("State"), i.state);
        m.insert(QStringLiteral("Tries"), double(i.tries));
        m.insert(QStringLiteral("Note"), i.note);
        m.insert(QStringLiteral("Changed"), Dates::text(i.changed));
        t.addRow(m);
    }
    return t;
}

// ================================================================================================= History
QJsonObject Past::toJson() const {
    QJsonArray s;
    for (const auto &x : steps) s.append(QJsonArray{x.first, x.second});
    QJsonObject o{{"id", macroId}, {"name", name}, {"source", source}, {"result", result}, {"at", at.toString(Qt::ISODateWithMs)}, {"s", seconds}};
    if (!error.isEmpty()) o["error"] = error;
    if (failedRows) o["rows"] = failedRows;
    if (!failedAt.isEmpty()) o["where"] = failedAt;
    if (!s.isEmpty()) o["steps"] = s;
    if (!picture.isEmpty()) o["picture"] = picture;
    return o;
}

Past Past::fromJson(const QJsonObject &o) {
    Past p;
    p.macroId = o["id"].toString();
    p.name = o["name"].toString();
    p.source = o["source"].toString();
    p.result = o["result"].toString();
    p.error = o["error"].toString();
    p.at = QDateTime::fromString(o["at"].toString(), Qt::ISODateWithMs);
    p.seconds = o["s"].toDouble();
    p.failedRows = o["rows"].toInt();
    p.failedAt = o["where"].toString();
    p.picture = o["picture"].toString();
    for (const auto &x : o["steps"].toArray()) p.steps.append({x.toArray().at(0).toString(), x.toArray().at(1).toDouble()});
    return p;
}

History::History(const QString &dir) : m_dir(dir) {
    QFile f(m_dir + QStringLiteral("/history.jsonl"));
    if (!f.open(QIODevice::ReadOnly)) return;
    while (!f.atEnd()) {
        const QJsonObject o = QJsonDocument::fromJson(f.readLine()).object();
        if (!o.isEmpty()) m_all.append(Past::fromJson(o));
    }
    f.close();
    if (m_all.size() > 4000) {  // the oldest ones go
        m_all.remove(0, m_all.size() - 3000);
        QSaveFile s(m_dir + QStringLiteral("/history.jsonl"));
        if (s.open(QIODevice::WriteOnly)) {
            for (const Past &p : std::as_const(m_all)) s.write(QJsonDocument(p.toJson()).toJson(QJsonDocument::Compact) + '\n');
            s.commit();
        }
    }
}

void History::add(const Past &p) {
    QMutexLocker l(&m_lock);
    m_all.append(p);
    QDir().mkpath(m_dir);
    QFile f(m_dir + QStringLiteral("/history.jsonl"));
    if (f.open(QIODevice::Append)) f.write(QJsonDocument(p.toJson()).toJson(QJsonDocument::Compact) + '\n');
}

QVector<Past> History::list() const {
    QMutexLocker l(&m_lock);
    QVector<Past> v = m_all;
    std::reverse(v.begin(), v.end());
    return v;
}

QVector<Past> History::of(const QString &id) const {
    QVector<Past> v;
    for (const Past &p : list())
        if (p.macroId == id) v.append(p);
    return v;
}

void History::clear() {
    QMutexLocker l(&m_lock);
    m_all.clear();
    QFile::remove(m_dir + QStringLiteral("/history.jsonl"));
    QDir(pictures()).removeRecursively();
}

QString History::pictures() const { return m_dir + QStringLiteral("/failures"); }

// ================================================================================================ Versions
void Versions::keep(const QString &id, const QJsonObject &macro) {
    const QString dir = m_dir + QLatin1Char('/') + ExprLib::safeName(id);
    QJsonObject kept = macro;  // how often it ran isn't another version
    kept.remove(QStringLiteral("runs"));
    kept.remove(QStringLiteral("lastRun"));
    const QByteArray now = QJsonDocument(kept).toJson(QJsonDocument::Compact);
    const auto l = list(id);
    if (!l.isEmpty()) {
        QFile f(l.first().file);
        if (f.open(QIODevice::ReadOnly) && f.readAll() == now) return;
        f.close();
        if (l.size() > 1 && l[1].at.secsTo(QDateTime::currentDateTime()) < 180) QFile::remove(l.first().file);  // still the same sitting
    }
    QDir().mkpath(dir);
    QSaveFile f(dir + QLatin1Char('/') + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz")) + QStringLiteral(".json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(now);
        f.commit();
    }
    for (int i = 60; i < l.size(); ++i) QFile::remove(l[i].file);
}

QVector<Versions::V> Versions::list(const QString &id) const {
    QVector<V> out;
    for (const QFileInfo &f : QDir(m_dir + QLatin1Char('/') + ExprLib::safeName(id)).entryInfoList({QStringLiteral("*.json")}, QDir::Files, QDir::Name | QDir::Reversed)) {
        V v;
        v.at = QDateTime::fromString(f.completeBaseName(), QStringLiteral("yyyyMMdd-HHmmss-zzz"));
        v.file = f.absoluteFilePath();
        v.actions = int(load(v)["actions"].toArray().size());
        if (v.at.isValid()) out.append(v);
    }
    return out;
}

QJsonObject Versions::load(const V &v) const {
    QFile f(v.file);
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}
