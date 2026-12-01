// What an action sends, worked out before the macro runs. Only for actions that always send the same.
#include "core/schema.h"

static bool number(const QJsonObject &p, const char *k, double def, double *out) {
    const QJsonValue v = p.value(QLatin1String(k));
    if (v.isUndefined() || v.isNull()) {
        *out = def;
        return true;
    }
    if (v.isDouble()) {
        *out = v.toDouble();
        return true;
    }
    const QString s = v.toString().trimmed();
    bool ok = true;
    *out = s.isEmpty() ? def : s.toDouble(&ok);
    return ok;
}

Program::Fast Program::fastOf(const Action &a) {
    Fast f;
    const QString &t = a.type;
    const QJsonObject &p = a.p;
    constexpr int most = 20000;  // inputs in one action
    auto str = [&](const char *k) { return p.value(QLatin1String(k)).toString(); };
    auto key = [&](Keys::Code c, bool down) {
        if (Keys::kind(c) == Keys::Mouse) {
            if (down || !Keys::isWheel(c)) f.ev.append({OutEv::Button, down, c});
        } else f.ev.append({OutEv::Key, down, c});
    };
    if (t == QLatin1String("delay") || t == QLatin1String("flow.comment") || t == QLatin1String("flow.label") || t == QLatin1String("flow.section")) {
        f.ok = true;  // nothing to send, nothing to wait for
    } else if (t == QLatin1String("key.tap")) {
        const Keys::Combo c = Keys::Combo::parse(str("keys"));
        double n;
        if (!c.valid() || !number(p, "times", 1, &n)) return f;
        const auto mods = c.modCodes();
        const int times = qMax(0, qRound(n));
        if (qint64(times) * (2 + 2 * mods.size()) > most) return f;
        for (int i = 0; i < times; ++i) {
            for (const Keys::Code m : mods) key(m, true);
            key(c.code, true);
            key(c.code, false);
            for (int k = int(mods.size()) - 1; k >= 0; --k) key(mods[k], false);
        }
        f.ok = true;
    } else if (t == QLatin1String("key.down") || t == QLatin1String("key.up") || t == QLatin1String("mouse.down") || t == QLatin1String("mouse.up")) {
        const Keys::Code c = Keys::fromName(str(t.startsWith(QLatin1Char('k')) ? "key" : "button"));
        if (!c) return f;
        key(c, t.endsWith(QLatin1String("down")));
        f.ok = true;
        f.holds = !Keys::isWheel(c);
    } else if (t == QLatin1String("mouse.click")) {
        const Keys::Code c = Keys::fromName(str("button"));
        double n, x, y, j;
        if (!c || !number(p, "times", 1, &n) || qRound(n) * 2 > most) return f;
        if (str("at") == QLatin1String("point")) {
            if ((str("rel") != QLatin1String("screen") && !str("rel").isEmpty()) || p.value(QStringLiteral("back")).toBool()) return f;
            if (!number(p, "x", 0, &x) || !number(p, "y", 0, &y) || !number(p, "jitter", 0, &j) || j > 0) return f;
            f.ev.append({OutEv::MoveTo, true, 0, qRound(x), qRound(y)});
        }
        for (int i = 0; i < qRound(n); ++i) {
            key(c, true);
            key(c, false);
        }
        f.ok = true;
    } else if (t == QLatin1String("mouse.move")) {
        double x, y, j;
        if ((str("rel") != QLatin1String("screen") && !str("rel").isEmpty()) || !number(p, "x", 0, &x) || !number(p, "y", 0, &y) || !number(p, "jitter", 0, &j) || j > 0) return f;
        f.ev.append({OutEv::MoveTo, true, 0, qRound(x), qRound(y)});
        f.ok = true;
    } else if (t == QLatin1String("mouse.turn")) {
        double x, y;
        if (!number(p, "x", 0, &x) || !number(p, "y", 0, &y)) return f;
        f.ev.append({OutEv::MoveBy, true, 0, qRound(x), qRound(y)});
        f.ok = true;
    } else if (t == QLatin1String("mouse.scroll")) {
        double n;
        if (!number(p, "n", 1, &n) || n > most) return f;
        const QString d = str("dir");
        const bool hor = d == QLatin1String("left") || d == QLatin1String("right");
        const int sign = d == QLatin1String("up") || d == QLatin1String("right") ? 1 : -1;
        for (double left = n; left > 1e-6; left -= 1) {
            const int v = qRound(120 * qMin(1.0, left)) * sign;
            f.ev.append({OutEv::Wheel, true, 0, hor ? v : 0, hor ? 0 : v});
        }
        f.ok = true;
    } else if (t == QLatin1String("text.type")) {
        const QString s = str("text");
        if (str("how") == QLatin1String("paste") || s.contains(QLatin1Char('{')) || s.contains(QLatin1String("}}")) || s.size() > most) return f;
        for (const QChar c : s) f.ev.append({OutEv::Text, true, c.unicode()});
        f.ok = true;
    }
    return f;
}

void Program::prepareFast() {
    fast.clear();
    fast.reserve(a.size());
    for (const Action &x : std::as_const(a)) fast.append(fastOf(x));
}

bool Program::sends(Keys::Code c) const {
    for (const Fast &f : fast)
        for (const OutEv &e : f.ev)
            if (e.type <= OutEv::Button && e.code == c) return true;
    return false;
}
