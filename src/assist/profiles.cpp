#include "assist/profiles.h"

#include "assist/defs.h"
#include "core/model.h"

namespace Assist {

QJsonObject Profile::toJson() const {
    QJsonObject o{{"id", id}, {"name", name}, {"on", on}, {"apps", QJsonArray::fromStringList(apps)}, {"f", f}};
    if (!title.isEmpty()) o["title"] = title;
    return o;
}

Profile Profile::fromJson(const QJsonObject &o) {
    Profile p;
    p.id = o.value("id").toString();
    if (p.id.isEmpty()) p.id = newId();
    p.name = o.value("name").toString();
    p.on = o.value("on").toBool(true);
    for (const auto &a : o.value("apps").toArray())
        if (!a.toString().trimmed().isEmpty()) p.apps << a.toString().trimmed();
    p.title = o.value("title").toString();
    p.f = o.value("f").toObject();
    return p;
}

bool Profile::any() const {
    for (auto it = f.constBegin(); it != f.constEnd(); ++it)
        if (it.value().toObject().value("on").toBool() && def(it.key())) return true;
    return false;
}

QJsonObject Settings::toJson() const {
    QJsonArray a;
    for (const Profile &p : profiles) a.append(p.toJson());
    return {{"on", on}, {"profiles", a}, {"single", QJsonArray::fromStringList(single)}, {"told", told}, {"key", key}};
}

Settings Settings::fromJson(const QJsonObject &o) {
    Settings s;
    s.on = o.value("on").toBool(false);
    for (const auto &x : o.value("profiles").toArray()) s.profiles.append(Profile::fromJson(x.toObject()));
    if (s.profiles.isEmpty() || !s.profiles[0].apps.isEmpty()) {
        Profile all;
        all.id = newId();
        all.name = QStringLiteral("Every program");
        s.profiles.prepend(all);
    }
    for (const auto &x : o.value("single").toArray()) s.single << x.toString();
    s.told = o.value("told").toBool();
    if (o.contains("key")) s.key = o.value("key").toString();
    return s;
}

int Settings::pick(const QString &exe, const QString &title) const {
    for (int i = 1; i < profiles.size(); ++i) {
        const Profile &p = profiles[i];
        if (!p.on) continue;
        bool app = false;
        for (const QString &a : p.apps) app |= a.compare(exe, Qt::CaseInsensitive) == 0;
        if (app && (p.title.isEmpty() || title.contains(p.title, Qt::CaseInsensitive))) return i;
    }
    return 0;
}

static QJsonObject on(QJsonObject o = {}) {
    o["on"] = true;
    return o;
}

const QVector<Preset> &presets() {
    static const QVector<Preset> p = {
        {QStringLiteral("fighting"), QStringLiteral("Fighting games"), QStringLiteral("SOCD on the directions, neither wins; taps long enough to be seen."),
         {{"socd", on({{"pairs", "A D; W S; Left Right; Up Down"}, {"mode", "neutral"}})}, {"longer", on({{"hold", 20}})}}},
        {QStringLiteral("platformer"), QStringLiteral("Platformers"), QStringLiteral("SOCD, the last direction wins; clean diagonals."),
         {{"socd", on({{"pairs", "A D; Left Right"}, {"mode", "last"}})}, {"together", on({{"keys", "W A S D Up Down Left Right"}, {"ms", 10}})}}},
        {QStringLiteral("shooter"), QStringLiteral("Shooters, single-player"), QStringLiteral("SOCD for strafing, the Windows key off, aim help."),
         {{"socd", on({{"pairs", "A D"}, {"mode", "last"}})}, {"blocked", on()}, {"aim", on()}, {"keepin", on()}}},
        {QStringLiteral("strategy"), QStringLiteral("Strategy"), QStringLiteral("The pointer stays in the game; edges of monitors; the Windows key off."),
         {{"keepin", on()}, {"blocked", on({{"keys", "LWin RWin Menu"}})}, {"clicks", on({{"freeze", 120}, {"px", 6}, {"second", false}})}}},
        {QStringLiteral("drawing"), QStringLiteral("Drawing"), QStringLiteral("A pulled string for lines, straight lines while a button is held, still while clicking."),
         {{"steady", on({{"kind", "string"}, {"length", 15}})}, {"snap", on({{"key", "XButton2"}, {"angles", "45"}})}, {"clicks", on({{"second", false}})}}},
        {QStringLiteral("tremor"), QStringLiteral("Shaking hands"), QStringLiteral("Steady pointer and clicks, slower on wobble, bumps and double presses left out."),
         {{"steady", on({{"kind", "tremor"}, {"strength", 60}})}, {"wobble", on()}, {"clicks", on()}, {"bumps", on()}, {"bounce", on({{"ms", 80}})},
          {"through", on({{"ms", 30}})}, {"overlap", on()}}},
        {QStringLiteral("onehand"), QStringLiteral("One hand"), QStringLiteral("The one-handed keyboard, modifiers one after another, toggles instead of holding."),
         {{"onehand", on()}, {"oneshot", on()}, {"toggle", on({{"keys", "LShift"}})}, {"drag", on()}}},
        {QStringLiteral("wornkeys"), QStringLiteral("Worn keyboard"), QStringLiteral("Keys that come twice, or let go for a moment while held."),
         {{"bounce", on({{"ms", 40}})}, {"through", on({{"ms", 20}})}}},
        {QStringLiteral("oldgame"), QStringLiteral("Old game, 1:1 mouse"), QStringLiteral("The numbers raw input would give, for an old game that reads the pointer: Windows' speed at 6 of 11 and precision off while it's in front."),
         {{"oneone", on()}}},
        {QStringLiteral("wornmouse"), QStringLiteral("Worn mouse"), QStringLiteral("Double clicks, jumps and a wheel that goes the wrong way."),
         {{"mbounce", on()}, {"paths", on()}, {"wheel", on({{"reverse", 80}})}}},
    };
    return p;
}

Features withPreset(const Features &f, const Preset &p) {
    Features out = f;
    for (auto it = p.f.constBegin(); it != p.f.constEnd(); ++it) {
        QJsonObject o = defaults(it.key());
        const QJsonObject own = it.value().toObject();
        for (auto k = own.constBegin(); k != own.constEnd(); ++k) o[k.key()] = k.value();
        out[it.key()] = o;
    }
    return out;
}

QString onText(const Features &f, int most) {
    QStringList l;
    for (const Def &d : defs())
        if (f.value(d.id).toObject().value("on").toBool()) l << d.name;
    if (l.isEmpty()) return QStringLiteral("nothing");
    if (l.size() > most) return QStringLiteral("%1 and %2 more").arg(l.mid(0, most).join(QStringLiteral(", "))).arg(l.size() - most);
    return l.join(QStringLiteral(", "));
}
}  // namespace Assist
