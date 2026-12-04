#include "core/schema.h"

#include <QSet>

void Registry::add(const Def &given) {
    Def d = given;
    // about games, frames and keys on the keyboard: not offered in flows unless they're looked for
    static const QSet<QString> games{"wait.frame", "flow.section", "mouse.turn", "mouse.path", "mouse.pos", "eg.profile", "eg.layer", "eg.speed", "key.lock", "flow.random"};
    if (games.contains(d.id)) d.side = QStringLiteral("game");
    m_index.insert(d.id, int(m_all.size()));
    m_all.append(d);
    if (!d.cat.isEmpty() && !m_cats.contains(d.cat)) m_cats.append(d.cat);
}

const Def *Registry::find(const QString &id) const {
    const auto it = m_index.constFind(id);
    return it == m_index.constEnd() ? nullptr : &m_all[*it];
}

QStringList Registry::categories() const { return m_cats; }

QJsonObject Registry::defaults(const QString &id) const {
    QJsonObject o;
    if (const Def *d = find(id))
        for (const Param &p : d->params) {
            if (p.type == PT::Point) {
                o[p.id + QLatin1Char('x')] = 0;
                o[p.id + QLatin1Char('y')] = 0;
            } else if (p.type == PT::Pick || p.type == PT::Midi) continue;
            else if (!p.def.isUndefined() && !p.def.isNull()) o[p.id] = p.def;
        }
    return o;
}

QString Registry::summary(const QString &id, const QJsonObject &p, const Library *lib) const {
    const Def *d = find(id);
    if (!d) return id.isEmpty() ? QString() : QStringLiteral("Unknown: ") + id;
    return d->summary ? d->summary(p, lib) : d->name;
}

bool paramVisible(const Param &p, const QJsonObject &v) {
    if (p.showIf.isEmpty()) return true;
    for (const QString &clause : p.showIf.split(QLatin1Char('&'))) {
        const bool neg = clause.contains(QLatin1String("!="));
        const QStringList kv = clause.split(neg ? QLatin1String("!=") : QLatin1String("="));
        if (kv.size() != 2) continue;
        const QJsonValue x = v.value(kv[0]);
        const QString s = x.isBool() ? (x.toBool() ? QStringLiteral("true") : QStringLiteral("false")) : x.toVariant().toString();
        if (kv[1].split(QLatin1Char('|')).contains(s) == neg) return false;
    }
    return true;
}

Action makeAction(const QString &type, const QJsonObject &p) {
    Action a(type, actionDefs().defaults(type));
    for (auto it = p.begin(); it != p.end(); ++it) a.p[it.key()] = it.value();
    return a;
}

namespace P {
static QString u(const char *s) { return QString::fromUtf8(s); }

Param of(PT type, const char *id, const char *label, const QJsonValue &def) {
    Param p;
    p.id = u(id);
    p.label = u(label);
    p.type = type;
    p.def = def;
    return p;
}
Param text(const char *id, const char *label, const char *def) { return of(PT::Text, id, label, u(def)); }
Param lines(const char *id, const char *label, const char *def) { return of(PT::Lines, id, label, u(def)); }
Param num(const char *id, const char *label, double def) { return of(PT::Num, id, label, def); }
Param check(const char *id, const char *label, bool def) { return of(PT::Check, id, label, def); }
Param choice(const char *id, const char *label, const QVector<QPair<const char *, const char *>> &opts, const char *def) {
    Param p = of(PT::Choice, id, label, u(def ? def : opts.first().first));
    for (const auto &o : opts) p.options.append({u(o.first), u(o.second)});
    return p;
}
Param point(const char *id, const char *label) { return of(PT::Point, id, label, QJsonValue()); }
}  // namespace P

// ------------------------------------------------------------------------------------------------ structure
static Block blockOf(const Action &a) {
    const Def *d = actionDefs().find(a.type);
    return d ? d->block : Block::None;
}

QVector<int> depths(const Actions &a) {
    QVector<int> out(a.size());
    int d = 0;
    for (int i = 0; i < a.size(); ++i) {
        const Block b = blockOf(a[i]);
        if (b == Block::Close || b == Block::Mid) out[i] = qMax(0, d - 1);
        else out[i] = d;
        if (b == Block::Open) ++d;
        if (b == Block::Close) d = qMax(0, d - 1);
    }
    return out;
}

static void analyse(const Actions &a, Program *pr, QString &err, int &at) {
    struct Level {
        int open, last;
        QString group;
        bool hasElse;
    };
    QVector<Level> st;
    auto fail = [&](int i, const QString &e) {
        if (err.isEmpty()) err = e, at = i;
    };
    if (pr) {
        pr->next.fill(-1, a.size());
        pr->end.fill(-1, a.size());
        pr->open.fill(-1, a.size());
        pr->depth = depths(a);
    }
    for (int i = 0; i < a.size(); ++i) {
        const Def *d = actionDefs().find(a[i].type);
        if (!d) {
            fail(i, QStringLiteral("“%1” is an unknown action").arg(a[i].type));
            continue;
        }
        switch (d->block) {
        case Block::Open: st.append({i, i, d->group, false}); break;
        case Block::Mid:
            if (st.isEmpty() || st.last().group != d->group) {
                fail(i, QStringLiteral("“%1” is outside its block").arg(d->name));
                break;
            }
            if (st.last().hasElse) fail(i, QStringLiteral("“%1” comes after Else").arg(d->name));
            if (a[i].type != QLatin1String("flow.elseif")) st.last().hasElse = true;
            if (pr) {
                pr->next[st.last().last] = i;
                pr->open[i] = st.last().open;
            }
            st.last().last = i;
            break;
        case Block::Close:
            if (st.isEmpty()) {
                fail(i, QStringLiteral("This End has nothing to close"));
                break;
            }
            if (pr) {
                pr->next[st.last().last] = i;
                pr->open[i] = st.last().open;
                for (int k = st.last().open; k != i; k = pr->next[k]) pr->end[k] = i;
            }
            st.removeLast();
            break;
        default:
            if (a[i].type == QLatin1String("flow.section") && !st.isEmpty()) fail(i, QStringLiteral("A section can't be inside a block"));
            if (pr && a[i].type == QLatin1String("flow.label")) pr->labels.insert(a[i].p.value("name").toString().trimmed().toLower(), i);
            break;
        }
    }
    if (!st.isEmpty()) fail(st.last().open, QStringLiteral("This block has no End"));
}

QString structureError(const Actions &a, int *at) {
    QString e;
    int i = -1;
    analyse(a, nullptr, e, i);
    if (at) *at = i;
    return e;
}

Program Program::compile(const Macro &m) {
    Program p;
    p.macroId = m.id;
    p.name = m.name;
    p.a = m.actions;
    p.play = m.play;
    p.constraints = m.constraints;
    p.profiles = m.profiles;
    p.devices = m.devices;
    p.on = m.on;
    p.side = m.side;
    p.onFail = m.onFail;
    p.limit = m.limit;
    p.picture = m.picture;
    analyse(p.a, &p, p.error, p.errorAt);
    p.def.reserve(p.a.size());
    for (const Action &a : std::as_const(p.a)) p.def.append(actionDefs().find(a.type));
    if (p.play.max) p.prepareFast();
    int from = 0;
    QString role;
    bool any = false;
    for (int i = 0; i <= p.a.size(); ++i) {
        const bool mark = i < p.a.size() && p.a[i].type == QLatin1String("flow.section") && p.a[i].on;
        if (!mark && i < p.a.size()) continue;
        if (i > from || any) p.sections.append({role, from, i});
        if (mark) {
            role = p.a[i].p.value("role").toString();
            from = i + 1;
            any = true;
        }
    }
    if (p.sections.isEmpty()) p.sections.append({QString(), 0, int(p.a.size())});
    return p;
}

const Program::Section *Program::section(const QString &role) const {
    for (const Section &s : sections)
        if (s.role == role) return &s;
    return nullptr;
}
