#include "core/defs.h"

#include "auto/autodefs.h"

#include <QFileInfo>

namespace D {
bool isNum(const QJsonObject &p, const char *k) {
    const QJsonValue v = p.value(QLatin1String(k));
    bool ok = v.isDouble();
    if (!ok) v.toString().toDouble(&ok);
    return ok;
}

QString n(const QJsonObject &p, const char *k) {
    const QJsonValue v = p.value(QLatin1String(k));
    return v.isDouble() ? QString::number(v.toDouble(), 'g', 10) : v.toString();
}

QString str(const QJsonObject &p, const char *k, const char *empty) {
    const QString s = p.value(QLatin1String(k)).toVariant().toString().trimmed();
    return s.isEmpty() ? QString::fromUtf8(empty) : s;
}

QString txt(const QJsonObject &p, const char *k) {
    QString s = p.value(QLatin1String(k)).toString().simplified();
    if (s.size() > 80) s = s.left(78) + QStringLiteral("…");
    return QStringLiteral("“%1”").arg(s);
}

QString code(const QJsonObject &p, const char *k) { return str(p, k).simplified(); }
QString pt(const QJsonObject &p, const char *k) { return n(p, (QByteArray(k) + 'x').constData()) + QStringLiteral(", ") + n(p, (QByteArray(k) + 'y').constData()); }

QString win(const QJsonObject &p, const char *k) {
    const QString s = p.value(QLatin1String(k)).toString().trimmed();
    if (s.isEmpty()) return QStringLiteral("the active window");
    if (s.startsWith(QLatin1String("exe:"))) return s.mid(4);
    return QStringLiteral("“%1”").arg(s);
}

QString file(const QJsonObject &p, const char *k) {
    const QString s = p.value(QLatin1String(k)).toString();
    if (s.isEmpty()) return QStringLiteral("…");
    if (s.contains(QLatin1String("://"))) return s;
    const QString f = QFileInfo(s).fileName();
    return f.isEmpty() ? s : f;
}

QString macro(const QJsonObject &p, const Library *l, const char *k) {
    const QString id = p.value(QLatin1String(k)).toString();
    if (l)
        for (const Macro &m : l->macros)
            if (m.id == id) return m.name;
    return id.isEmpty() ? QStringLiteral("…") : l ? QStringLiteral("(missing macro)") : id;
}

QString profile(const QJsonObject &p, const Library *l) {
    const QString id = p.value(QStringLiteral("profile")).toString();
    if (l)
        for (const Profile &x : l->profiles)
            if (x.id == id) return x.name;
    return id.isEmpty() ? QStringLiteral("…") : QStringLiteral("(missing profile)");
}

QString pick(const Registry &r, const char *def, const QJsonObject &p, const char *k) {
    const QString v = p.value(QLatin1String(k)).toString();
    if (const Def *d = r.find(QLatin1String(def)))
        for (const Param &x : d->params)
            if (x.id == QLatin1String(k))
                for (const auto &o : x.options)
                    if (o.first == v) return o.second;
    return v;
}

QString ms(double v) {
    if (v < 1000) return QStringLiteral("%1 ms").arg(QString::number(v, 'g', 6));
    if (v < 60000) return QStringLiteral("%1 s").arg(QString::number(v / 1000, 'g', 5));
    return QStringLiteral("%1 min").arg(QString::number(v / 60000, 'g', 4));
}
}  // namespace D

Registry &actionDefs() {
    static Registry r = [] {
        Registry x;
        D::input(x);
        D::flow(x);
        D::desktop(x);
        D::office(x);
        D::mailActions(x);
        D::browser(x);
        D::elements(x);
        D::data(x);
        D::texts(x);
        D::filesMore(x);
        D::scripts(x);
        D::dialogs(x);
        D::systemMore(x);
        return x;
    }();
    return r;
}
