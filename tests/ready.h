// What every ready-made macro has to fulfil.
#pragma once
#include <QRegularExpression>

#include "auto/check.h"
#include "auto/recipes.h"
#include "core/defs.h"
#include "core/expr.h"

namespace Ready {
inline QString values(const Registry &reg, const QString &type, const QJsonObject &p, const QString &where);

inline QString braces(const QString &s, const QString &where) {
    static const QRegularExpression re(QStringLiteral("(?<!\\{)\\{([^{}]+)\\}(?!\\})"));
    for (auto it = re.globalMatch(s); it.hasNext();) {
        const QString e = it.next().captured(1);
        if (const QString err = Expr::check(e); !err.isEmpty()) return QStringLiteral("%1 {%2}: %3").arg(where, e, err);
    }
    return {};
}

inline QString condition(const QJsonObject &o, const QString &where) {
    const QString kind = o.value("kind").toString();
    if (!conditionDefs().find(kind)) return where + QStringLiteral(": no condition ") + kind;
    return values(conditionDefs(), kind, o.value("p").toObject(), where + QStringLiteral(" › ") + kind);
}

inline QString values(const Registry &reg, const QString &type, const QJsonObject &p, const QString &where) {
    const Def *d = reg.find(type);
    if (!d) return QStringLiteral("there is no ") + type;
    for (auto i = p.begin(); i != p.end(); ++i) {
        const Param *q = nullptr;
        for (const Param &x : d->params)
            if (x.id == i.key() || (x.type == PT::Point && (i.key() == x.id + QLatin1Char('x') || i.key() == x.id + QLatin1Char('y')))) q = &x;
        const QString at = where + QLatin1Char('.') + i.key(), s = i.value().toString();
        if (!q) return at + QStringLiteral(" isn't a parameter");
        if (s.contains(QLatin1String("@@"))) return at + QStringLiteral(" is still open: ") + s;
        switch (q->type) {
        case PT::Key:
            if (!s.isEmpty() && !Keys::fromName(s)) return at + QStringLiteral(" is no key: ") + s;
            break;
        case PT::Combo:
            if (!s.isEmpty() && !s.contains(QLatin1Char('{')) && !Keys::Combo::parse(s).valid()) return at + QStringLiteral(" is no key: ") + s;
            break;
        case PT::Choice: {
            bool ok = false;
            for (const auto &o : q->options) ok |= o.first == s;
            if (!ok) return at + QStringLiteral(" can't be ") + s;
            break;
        }
        case PT::Expr:
            if (!s.trimmed().isEmpty())
                if (const QString err = Expr::check(s); !err.isEmpty()) return at + QStringLiteral(" ") + s + QStringLiteral(": ") + err;
            break;
        case PT::Num: {
            if (!i.value().isString()) break;
            if (s.startsWith(QLatin1Char('{'))) {
                if (const QString err = braces(s, at); !err.isEmpty()) return err;
            } else if (!s.isEmpty()) {
                if (const QString err = Expr::check(s); !err.isEmpty()) return at + QStringLiteral(" ") + s + QStringLiteral(": ") + err;
            }
            break;
        }
        case PT::Cond:
            if (!i.value().toObject().isEmpty())
                if (const QString err = condition(i.value().toObject(), at); !err.isEmpty()) return err;
            break;
        case PT::Text: case PT::Lines: case PT::File: case PT::Folder: case PT::SaveFile:
            if (type != QLatin1String("fs.rename") && type != QLatin1String("ol.files") && i.key() != QLatin1String("pattern") && i.key() != QLatin1String("find") && i.key() != QLatin1String("sql"))
                if (const QString err = braces(s, at); !err.isEmpty()) return err;
            break;
        default: break;
        }
    }
    return {};
}

// Empty: it's fine.
inline QString check(const Recipe &r, const QJsonObject &with = {}) {
    if (r.id.isEmpty() || r.name.isEmpty() || r.cat.isEmpty() || r.text.isEmpty()) return QStringLiteral("something to say about it is missing");
    if (r.name.size() > 60) return QStringLiteral("a long name");
    if (!r.text.endsWith(QLatin1Char('.')) && !r.text.endsWith(QLatin1Char('!')) && !r.text.endsWith(QLatin1Char('?')) && !r.text.endsWith(QChar(0x2026))) return QStringLiteral("the text has no end");
    const Macro m = readyMacro(r, with);
    if (m.actions.isEmpty()) return QStringLiteral("it does nothing");
    int at = -1;
    if (const QString err = structureError(m.actions, &at); !err.isEmpty()) return err;
    for (const Action &a : m.actions) {
        if (const QString err = values(actionDefs(), a.type, a.p, a.type); !err.isEmpty()) return err;
        const Def *d = actionDefs().find(a.type);
        if (d->block == Block::None && actionDefs().summary(a.type, a.p, nullptr).contains(QLatin1String("@@"))) return a.type + QStringLiteral(": a parameter is open");
    }
    for (const Trigger &t : m.triggers) {
        if (const QString err = values(triggerDefs(), t.kind, t.p, t.kind); !err.isEmpty()) return err;
        if (t.on == startsItself(t)) return QStringLiteral("starts by itself: ") + t.kind;
        if (t.kind == QLatin1String("hotkey") && !Keys::Combo::parse(t.p.value("keys").toString()).valid()) return QStringLiteral("no hotkey: ") + t.p.value("keys").toString();
    }
    for (const Condition &c : m.constraints)
        if (const QString err = condition(c.toJson(), QStringLiteral("only if")); !err.isEmpty()) return err;
    for (const Param &p : r.params) {
        if (p.label.isEmpty()) return QStringLiteral("a parameter without a name: ") + p.id;
        if (p.type == PT::Choice) {
            bool ok = false;
            for (const auto &o : p.options) ok |= o.first == p.def.toString();
            if (!ok) return p.id + QStringLiteral(" can't be ") + p.def.toString();
        }
    }
    if (m.play.mode == PlayMode::Cycle || m.play.mode == PlayMode::Sequence) {
        bool any = false;
        for (const Action &a : m.actions) any |= a.type == QLatin1String("flow.section");
        if (!any) return QStringLiteral("has no parts");
    }
    return {};
}
}  // namespace Ready
