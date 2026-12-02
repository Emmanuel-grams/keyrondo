// The library of ready-made macros: assets/library.json, written by tools/library.
#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QRegularExpression>

#include "auto/recipes.h"

static Param paramOf(const QJsonObject &o) {
    static const QHash<QString, PT> types = {{"text", PT::Text}, {"lines", PT::Lines}, {"num", PT::Num}, {"check", PT::Check}, {"choice", PT::Choice}, {"combo", PT::Combo}, {"key", PT::Key}, {"point", PT::Point}, {"region", PT::Region},
                                             {"color", PT::Color}, {"file", PT::File}, {"save", PT::SaveFile}, {"folder", PT::Folder}, {"window", PT::Window}, {"exe", PT::Exe}};
    Param p;
    p.id = o.value("id").toString();
    p.label = o.value("label").toString();
    p.type = types.value(o.value("t").toString(), PT::Text);
    p.def = o.value("def");
    p.suffix = o.value("sfx").toString();
    p.tip = o.value("tip").toString();
    if (o.contains("min")) p.min = o.value("min").toDouble();
    if (o.contains("max")) p.max = o.value("max").toDouble();
    for (const QJsonValue &v : o.value("options").toArray()) {
        const QJsonArray a = v.toArray();
        p.options.append({a.at(0).toString(), a.at(1).toString()});
    }
    return p;
}

static QStringList strings(const QJsonValue &v) {
    QStringList l;
    for (const QJsonValue &x : v.toArray()) l << x.toString();
    return l;
}

const QVector<Recipe> &library() {
    static const QVector<Recipe> all = [] {
        QVector<Recipe> l;
        QFile f(QCoreApplication::applicationDirPath() + QStringLiteral("/assets/library.json"));
        if (!f.exists()) f.setFileName(QCoreApplication::applicationDirPath() + QStringLiteral("/../assets/library.json"));
        if (!f.open(QIODevice::ReadOnly)) return l;
        for (const QJsonValue &v : QJsonDocument::fromJson(f.readAll()).object().value("items").toArray()) {
            const QJsonObject o = v.toObject();
            Recipe r;
            r.id = o.value("id").toString();
            r.name = o.value("name").toString();
            r.cat = o.value("cat").toString();
            r.icon = o.value("icon").toString();
            r.text = o.value("text").toString();
            r.tip = o.value("tip").toString();
            r.side = o.value("side").toString();
            r.needs = strings(o.value("needs"));
            r.games = strings(o.value("games"));
            r.rules = o.value("rules").toString();
            r.samples = o.value("samples").toBool();
            r.json = o.value("macro").toObject();
            for (const QJsonValue &p : o.value("params").toArray()) r.params.append(paramOf(p.toObject()));
            if (r.side == QLatin1String("game")) {
                Param only;
                only.id = QStringLiteral("only");
                only.label = QStringLiteral("Only in this game (empty: everywhere)");
                only.type = PT::Window;
                only.def = QString();
                only.tip = QStringLiteral("The game it's for. Empty: it works everywhere");
                r.params.append(only);
            }
            l.append(r);
        }
        return l;
    }();
    return all;
}

QVector<const Recipe *> ready(const QString &side) {
    QVector<const Recipe *> l;
    if (side == QLatin1String("auto"))
        for (const Recipe &r : recipes()) l.append(&r);
    for (const Recipe &r : library())
        if (r.side == side) l.append(&r);
    return l;
}

const Recipe *readyById(const QString &id) {
    for (const QString &s : {QStringLiteral("auto"), QStringLiteral("game")})
        for (const Recipe *r : ready(s))
            if (r->id == id) return r;
    return nullptr;
}

QStringList readyCategories(const QString &side) {
    QStringList l;
    for (const Recipe *r : ready(side))
        if (!l.contains(r->cat)) l << r->cat;
    return l;
}

QJsonObject readyDefaults(const Recipe &r) {
    QJsonObject o;
    for (const Param &p : r.params) {
        if (p.type != PT::Point) {
            o.insert(p.id, p.def);
            continue;
        }
        const QJsonArray a = p.def.toArray();
        o.insert(p.id + QLatin1Char('x'), a.at(0).toDouble());
        o.insert(p.id + QLatin1Char('y'), a.at(1).toDouble());
    }
    return o;
}

static QString plain(const QJsonValue &v) {
    if (v.isBool()) return v.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    return v.toVariant().toString();
}

static QJsonValue fill(const QJsonValue &v, const QJsonObject &with) {
    static const QRegularExpression re(QStringLiteral("@@(\\w+)@@"));
    if (v.isObject()) {
        QJsonObject o;
        const QJsonObject in = v.toObject();
        for (auto i = in.begin(); i != in.end(); ++i) o.insert(i.key(), fill(i.value(), with));
        return o;
    }
    if (v.isArray()) {
        QJsonArray a;
        for (const QJsonValue &x : v.toArray()) a.append(fill(x, with));
        return a;
    }
    if (!v.isString()) return v;
    const QString s = v.toString();
    if (!s.contains(QLatin1String("@@"))) return v;
    const auto whole = re.match(s);
    if (whole.hasMatch() && whole.capturedLength() == s.size() && with.contains(whole.captured(1))) return with.value(whole.captured(1));
    QString out;
    qsizetype at = 0;
    for (auto it = re.globalMatch(s); it.hasNext();) {
        const auto m = it.next();
        if (!with.contains(m.captured(1))) continue;
        out += s.mid(at, m.capturedStart() - at) + plain(with.value(m.captured(1)));
        at = m.capturedEnd();
    }
    return out + s.mid(at);
}

bool startsItself(const Trigger &t) {
    return t.kind != QLatin1String("hotkey") && t.kind != QLatin1String("sequence") && t.kind != QLatin1String("typed") && t.kind != QLatin1String("pad");
}

bool typedWith(const QString &keys) {
    const Keys::Combo c = Keys::Combo::parse(keys);
    if (!c.valid() || c.hold || (c.mods & ~quint8(Keys::Shift))) return false;
    const quint32 v = Keys::vk(c.code);
    if (Keys::kind(c.code) == Keys::Mouse) return v != Keys::XButton1 && v != Keys::XButton2;
    if (Keys::kind(c.code) != Keys::Keyboard) return false;
    return v == 0x08 || v == 0x09 || v == 0x0D || v == 0x1B || (v >= 0x20 && v <= 0x2E) || (v >= 0x30 && v <= 0x5A) || (v >= 0x60 && v <= 0x6F) || (v >= 0xBA && v <= 0xE2) || Keys::modOf(c.code);
}

Macro readyMacro(const Recipe &r, const QJsonObject &values, bool self) {
    if (r.json.isEmpty()) return r.make();
    QJsonObject with = readyDefaults(r);
    for (auto i = values.begin(); i != values.end(); ++i) with[i.key()] = i.value();
    Macro m = Macro::fromJson(fill(r.json, with).toObject());
    m.id.clear();
    m.name = r.name;
    m.side = r.side == QLatin1String("auto") ? QStringLiteral("auto") : QString();
    if (m.note.isEmpty()) m.note = r.tip;
    QVector<Trigger> triggers;
    for (Trigger t : std::as_const(m.triggers)) {
        // without a key there's nothing to start it
        if ((t.kind == QLatin1String("hotkey") || t.kind == QLatin1String("sequence")) && t.p.value("keys").toString().trimmed().isEmpty()) continue;
        if (t.kind == QLatin1String("typed") && t.p.value("text").toString().trimmed().isEmpty()) continue;
        QJsonObject p = triggerDefs().defaults(t.kind);
        for (auto i = t.p.begin(); i != t.p.end(); ++i) p[i.key()] = i.value();
        t.p = p;
        t.id = newId();
        t.on = self || !startsItself(t);
        triggers.append(t);
    }
    m.triggers = triggers;
    for (Action &a : m.actions)  // what isn't said is as it always is
        if (const Def *d = actionDefs().find(a.type)) {
            QJsonObject p = actionDefs().defaults(d->id);
            for (auto i = a.p.begin(); i != a.p.end(); ++i) p[i.key()] = i.value();
            for (const Param &q : d->params)  // a number that goes where an expression or a text is
                if (q.type != PT::Num && q.type != PT::Point && p.value(q.id).isDouble()) p[q.id] = plain(p.value(q.id));
            a.p = p;
        }
    const QString only = with.value("only").toString().trimmed();
    if (!only.isEmpty()) m.constraints.append({QStringLiteral("active"), {{"win", only}}, false});
    return m;
}
