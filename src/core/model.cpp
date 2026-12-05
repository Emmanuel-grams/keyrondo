#include "core/model.h"

#include "engine/speedtest.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <QUuid>
#include <atomic>

QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces).left(13).remove(QLatin1Char('-')); }

quint32 Action::nextUid() {
    static std::atomic<quint32> n{1};
    return n++;
}

QJsonObject Action::toJson() const {
    QJsonObject o{{"type", type}};
    if (!p.isEmpty()) o["p"] = p;
    if (!on) o["on"] = false;
    if (bp) o["bp"] = true;
    if (!note.isEmpty()) o["note"] = note;
    return o;
}

Action Action::fromJson(const QJsonObject &o) {
    Action a(o.value("type").toString(), o.value("p").toObject());
    a.on = o.value("on").toBool(true);
    a.bp = o.value("bp").toBool();
    a.note = o.value("note").toString();
    return a;
}

QJsonObject Condition::toJson() const {
    QJsonObject o{{"kind", kind}, {"p", p}};
    if (negate) o["not"] = true;
    return o;
}

Condition Condition::fromJson(const QJsonObject &o) {
    return {o.value("kind").toString(), o.value("p").toObject(), o.value("not").toBool()};
}

QJsonObject Trigger::toJson() const {
    QJsonObject o{{"id", id}, {"kind", kind}, {"p", p}};
    if (!on) o["on"] = false;
    return o;
}

Trigger Trigger::fromJson(const QJsonObject &o) {
    Trigger t{o.value("id").toString(), o.value("kind").toString(), o.value("p").toObject(), o.value("on").toBool(true)};
    if (t.id.isEmpty()) t.id = newId();
    return t;
}

static const char *playNames[] = {"once", "count", "hold", "toggle", "sequence", "cycle"};
static const char *againNames[] = {"ignore", "restart", "stop", "queue", "parallel"};

template <int N>
static int indexOf(const char *(&names)[N], const QString &s) {
    for (int i = 0; i < N; ++i)
        if (s == QLatin1String(names[i])) return i;
    return 0;
}

QJsonObject Playback::toJson() const {
    QJsonObject o{{"mode", playNames[int(mode)]}};
    const Playback d;
    if (count != d.count) o["count"] = count;
    if (speed != d.speed) o["speed"] = speed;
    if (gapMin) o["gapMin"] = gapMin;
    if (gapMax) o["gapMax"] = gapMax;
    if (again != d.again) o["again"] = againNames[int(again)];
    if (finishPass) o["finishPass"] = true;
    if (!releaseMods) o["releaseMods"] = false;
    if (max) o["max"] = true;
    if (light) o["light"] = true;
    if (rate) o["rate"] = rate;
    if (!game) o["game"] = false;
    if (frames) o["unit"] = "frames";
    if (fpsOwn) o["fpsFrom"] = "own";
    if (fpsLive) o["fpsFrom"] = "live";
    if (fps != d.fps) o["fps"] = fps;
    if (cap != Cap::Auto || rate) o["cap"] = cap == Cap::Own ? "own" : cap == Cap::None ? "none" : "auto";
    if (!into.isEmpty()) o["into"] = into;
    return o;
}

Playback Playback::fromJson(const QJsonObject &o) {
    Playback p;
    p.mode = PlayMode(indexOf(playNames, o.value("mode").toString()));
    p.count = qBound(1, o.value("count").toInt(p.count), 1000000);
    p.speed = qBound(1.0, o.value("speed").toDouble(100), 10000.0);
    p.gapMin = qMax(0, o.value("gapMin").toInt());
    p.gapMax = qMax(0, o.value("gapMax").toInt());
    p.again = Again(indexOf(againNames, o.value("again").toString()));
    p.finishPass = o.value("finishPass").toBool();
    p.releaseMods = o.value("releaseMods").toBool(true);
    p.max = o.value("max").toBool();
    p.light = o.value("light").toBool();
    p.rate = qBound(0, o.value("rate").toInt(), 10000000);
    p.game = o.value("game").toBool(true);
    p.frames = o.value("unit").toString() == QLatin1String("frames");
    p.fpsOwn = o.value("fpsFrom").toString() == QLatin1String("own");
    p.fpsLive = o.value("fpsFrom").toString() == QLatin1String("live");
    p.fps = qBound(1.0, o.value("fps").toDouble(p.fps), 1000.0);
    const QString cap = o.value("cap").toString();
    p.cap = cap == QLatin1String("own") ? Cap::Own : cap == QLatin1String("none") ? Cap::None : Cap::Auto;
    if (cap.isEmpty() && p.rate > 0) p.cap = Cap::Own;  // from 1.1
    p.into = o.value("into").toString().trimmed();
    return p;
}

QString Playback::text() const {
    if (max) {
        Playback p = *this;
        p.max = false;
        return p.text() + QStringLiteral(", max speed");
    }
    if (frames) {
        Playback p = *this;
        p.frames = false;
        return p.text() + QStringLiteral(", in frames");
    }
    switch (mode) {
    case PlayMode::Once: return QStringLiteral("Play once");
    case PlayMode::Count: return QStringLiteral("Play %1 times").arg(count);
    case PlayMode::Hold: return QStringLiteral("While held");
    case PlayMode::Toggle: return QStringLiteral("Toggle");
    case PlayMode::Sequence: return QStringLiteral("Press / hold / release");
    case PlayMode::Cycle: return QStringLiteral("Next step per press");
    }
    return {};
}

static QJsonArray actionsJson(const Actions &as) {
    QJsonArray a;
    for (const Action &x : as) a.append(x.toJson());
    return a;
}

QJsonObject Macro::toJson() const {
    QJsonObject o{{"id", id}, {"name", name}, {"actions", actionsJson(actions)}, {"play", play.toJson()}};
    if (!folder.isEmpty()) o["folder"] = folder;
    if (!note.isEmpty()) o["note"] = note;
    if (!side.isEmpty()) o["side"] = side;
    if (!onFail.isEmpty()) o["onFail"] = onFail;
    if (limit > 0) o["limit"] = limit;
    if (picture) o["picture"] = true;
    if (!on) o["on"] = false;
    if (favourite) o["favourite"] = true;
    QJsonArray t, c, pr;
    for (const Trigger &x : triggers) t.append(x.toJson());
    for (const Condition &x : constraints) c.append(x.toJson());
    for (const QString &x : profiles) pr.append(x);
    if (!t.isEmpty()) o["triggers"] = t;
    if (!c.isEmpty()) o["constraints"] = c;
    if (!pr.isEmpty()) o["profiles"] = pr;
    if (!devices.empty()) o["devices"] = devices.toJson();
    o["created"] = double(created);
    if (runs) o["runs"] = double(runs);
    if (lastRun) o["lastRun"] = double(lastRun);
    return o;
}

Macro Macro::fromJson(const QJsonObject &o) {
    Macro m;
    m.id = o.value("id").toString();
    if (m.id.isEmpty()) m.id = newId();
    m.name = o.value("name").toString(QStringLiteral("Macro"));
    m.folder = o.value("folder").toString();
    m.note = o.value("note").toString();
    m.on = o.value("on").toBool(true);
    m.favourite = o.value("favourite").toBool();
    m.side = o.value("side").toString() == QLatin1String("auto") ? QStringLiteral("auto") : QString();
    m.onFail = o.value("onFail").toString();
    m.limit = qBound(0.0, o.value("limit").toDouble(), 1e7);
    m.picture = o.value("picture").toBool();
    for (const auto &x : o.value("actions").toArray()) m.actions.append(Action::fromJson(x.toObject()));
    m.play = Playback::fromJson(o.value("play").toObject());
    for (const auto &x : o.value("triggers").toArray()) m.triggers.append(Trigger::fromJson(x.toObject()));
    for (const auto &x : o.value("constraints").toArray()) m.constraints.append(Condition::fromJson(x.toObject()));
    for (const auto &x : o.value("profiles").toArray()) m.profiles.append(x.toString());
    m.devices = DeviceRules::fromJson(o.value("devices").toObject());
    m.created = qint64(o.value("created").toDouble());
    m.runs = qint64(o.value("runs").toDouble());
    m.lastRun = qint64(o.value("lastRun").toDouble());
    return m;
}

QJsonObject Function::toJson() const { return {{"kind", kind}, {"p", p}}; }
Function Function::fromJson(const QJsonObject &o) { return {o.value("kind").toString(), o.value("p").toObject()}; }

QJsonObject Profile::toJson() const {
    QJsonObject o{{"id", id}, {"name", name}, {"title", title}};
    if (!on) o["on"] = false;
    QJsonArray a, l;
    for (const QString &x : apps) a.append(x);
    for (const Layer &x : layers) {
        QJsonObject m;
        for (auto it = x.map.begin(); it != x.map.end(); ++it)
            if (!it->kind.isEmpty()) m[Keys::name(it.key())] = it->toJson();
        l.append(QJsonObject{{"name", x.name}, {"map", m}});
    }
    o["apps"] = a;
    o["layers"] = l;
    return o;
}

Profile Profile::fromJson(const QJsonObject &o) {
    Profile p;
    p.id = o.value("id").toString();
    if (p.id.isEmpty()) p.id = newId();
    p.name = o.value("name").toString(QStringLiteral("Profile"));
    p.title = o.value("title").toString();
    p.on = o.value("on").toBool(true);
    for (const auto &x : o.value("apps").toArray()) p.apps.append(x.toString());
    for (const auto &x : o.value("layers").toArray()) {
        Layer l;
        l.name = x.toObject()["name"].toString();
        const QJsonObject m = x.toObject()["map"].toObject();
        for (auto it = m.begin(); it != m.end(); ++it)
            if (const Keys::Code c = Keys::fromName(it.key())) l.map.insert(c, Function::fromJson(it.value().toObject()));
        p.layers.append(l);
    }
    if (p.layers.isEmpty()) p.layers.append(Layer{QStringLiteral("Base"), {}});
    return p;
}

QJsonObject Snippet::toJson() const {
    QJsonObject o{{"id", id}, {"abbr", abbr}, {"text", text}};
    if (!folder.isEmpty()) o["folder"] = folder;
    if (!on) o["on"] = false;
    if (immediate) o["immediate"] = true;
    if (insideWord) o["insideWord"] = true;
    if (matchCase) o["matchCase"] = true;
    if (regex) o["regex"] = true;
    if (paste) o["paste"] = true;
    if (!apps.isEmpty()) o["apps"] = apps;
    return o;
}

Snippet Snippet::fromJson(const QJsonObject &o) {
    Snippet s;
    s.id = o.value("id").toString();
    if (s.id.isEmpty()) s.id = newId();
    s.abbr = o.value("abbr").toString();
    s.text = o.value("text").toString();
    s.folder = o.value("folder").toString();
    s.on = o.value("on").toBool(true);
    s.immediate = o.value("immediate").toBool();
    s.insideWord = o.value("insideWord").toBool();
    s.matchCase = o.value("matchCase").toBool();
    s.regex = o.value("regex").toBool();
    s.paste = o.value("paste").toBool();
    s.apps = o.value("apps").toString();
    return s;
}

// ------------------------------------------------------------------------------------------------ library
Library::Library(const QString &dir, QObject *parent) : QObject(parent), m_dir(dir) {
    m_save.setSingleShot(true);
    m_save.setInterval(700);
    connect(&m_save, &QTimer::timeout, this, &Library::save);
}

bool Library::load() {
    QDir().mkpath(m_dir);
    const QString path = m_dir + QStringLiteral("/library.json");
    QFile f(path);
    bool ok = true;
    if (f.open(QIODevice::ReadOnly)) {
        QJsonParseError e;
        const QJsonObject o = QJsonDocument::fromJson(f.readAll(), &e).object();
        f.close();
        if (e.error != QJsonParseError::NoError) {
            // never overwrite what couldn't be read
            QFile::rename(path, m_dir + QStringLiteral("/library-damaged-%1.json").arg(QDateTime::currentSecsSinceEpoch()));
            ok = false;
        }
        for (const auto &x : o.value("macros").toArray()) macros.append(Macro::fromJson(x.toObject()));
        for (const auto &x : o.value("profiles").toArray()) profiles.append(Profile::fromJson(x.toObject()));
        for (const auto &x : o.value("snippets").toArray()) snippets.append(Snippet::fromJson(x.toObject()));
        for (const auto &x : o.value("scripts").toArray()) scripts.append(Script::fromJson(x.toObject()));
        for (const auto &x : o.value("folders").toArray()) folders.append(x.toString());
        settings = o.value("settings").toObject();
        globals = o.value("globals").toObject();
    }
    if (profiles.isEmpty()) {
        Profile p;
        p.id = newId();
        p.name = QStringLiteral("Default");
        p.layers = {Layer{QStringLiteral("Base"), {}}, Layer{QStringLiteral("Layer 1"), {}}};
        profiles.append(p);
    }
    return ok;
}

void Library::save() {
    m_save.stop();
    QJsonArray m, p, s, f, sc;
    for (const Script &x : scripts) sc.append(x.toJson());
    for (const Macro &x : macros) m.append(x.toJson());
    for (const Profile &x : profiles) p.append(x.toJson());
    for (const Snippet &x : snippets) s.append(x.toJson());
    for (const QString &x : folders) f.append(x);
    const QJsonObject o{{"app", "Keyrondo"}, {"format", 1}, {"macros", m}, {"profiles", p}, {"snippets", s}, {"scripts", sc},
                        {"folders", f}, {"settings", settings}, {"globals", globals}};
    QDir().mkpath(m_dir);
    const QString path = m_dir + QStringLiteral("/library.json");
    // one backup a day, the last ten kept
    const QString day = QDate::currentDate().toString(Qt::ISODate);
    if (day != m_lastBackup && QFile::exists(path)) {
        QDir b(m_dir + QStringLiteral("/backups"));
        b.mkpath(QStringLiteral("."));
        const QString copy = b.filePath(QStringLiteral("library-%1.json").arg(day));
        if (!QFile::exists(copy)) QFile::copy(path, copy);
        QStringList old = b.entryList({QStringLiteral("library-*.json")}, QDir::Files, QDir::Name);
        while (old.size() > 10) b.remove(old.takeFirst());
        m_lastBackup = day;
    }
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly) || out.write(QJsonDocument(o).toJson(QJsonDocument::Compact)) < 0 || !out.commit())
        emit saveFailed(out.errorString());
}

void Library::touch() {
    m_save.start();
    emit changed();
}

Macro *Library::macro(const QString &id) {
    for (Macro &m : macros)
        if (m.id == id) return &m;
    return nullptr;
}

Macro *Library::macroByName(const QString &name) {
    for (Macro &m : macros)
        if (m.name.compare(name, Qt::CaseInsensitive) == 0) return &m;
    return nullptr;
}

Profile *Library::profile(const QString &id) {
    for (Profile &p : profiles)
        if (p.id == id) return &p;
    return nullptr;
}

Script *Library::script(const QString &id) {
    for (Script &s : scripts)
        if (s.id == id) return &s;
    return nullptr;
}

QString Library::scriptName(const QString &id) const {
    for (const Script &s : scripts)
        if (s.id == id) return s.name;
    return id.isEmpty() ? QStringLiteral("…") : QStringLiteral("(missing script)");
}

QString Library::deviceName(const QString &id) const {
    for (const auto &x : settings.value(QStringLiteral("knownDevices")).toArray())
        if (const QJsonObject o = x.toObject(); o.value("id").toString() == id.section(QLatin1Char('@'), 0, 0)) return o.value("name").toString();
    return id;
}

QStringList Library::ownFolders(const QString &side) const { return side.isEmpty() ? folders : setting(QStringLiteral("autoFolders")).toStringList(); }

void Library::setOwnFolders(const QString &side, const QStringList &l) {
    if (side.isEmpty()) folders = l;
    else settings[QStringLiteral("autoFolders")] = QJsonArray::fromStringList(l);
    touch();
}

QStringList Library::allFolders(const QString &side) const {
    const QStringList own = ownFolders(side);
    QSet<QString> s(own.begin(), own.end());
    for (const Macro &m : macros)
        if (!m.folder.isEmpty() && m.side == side) s.insert(m.folder);
    QStringList l(s.begin(), s.end());
    l.sort(Qt::CaseInsensitive);
    return l;
}

QString Library::uniqueName(const QString &base) const {
    QSet<QString> used;
    for (const Macro &m : macros) used.insert(m.name.toLower());
    if (!used.contains(base.toLower())) return base;
    for (int i = 2;; ++i) {
        const QString n = QStringLiteral("%1 %2").arg(base).arg(i);
        if (!used.contains(n.toLower())) return n;
    }
}

QVariant Library::setting(const QString &key, const QVariant &def) const {
    const auto it = settings.constFind(key);
    return it == settings.constEnd() ? def : it->toVariant();
}

void Library::setSetting(const QString &key, const QVariant &v) {
    const QJsonValue j = QJsonValue::fromVariant(v);
    if (settings.value(key) == j) return;
    settings[key] = j;
    touch();
}

SpeedProfile Library::speed() const { return SpeedProfile::fromJson(settings.value(QStringLiteral("speed")).toObject()); }

void Library::setSpeed(const SpeedProfile &p) {
    if (p.valid()) settings[QStringLiteral("speed")] = p.toJson();
    else settings.remove(QStringLiteral("speed"));
    touch();
}

QJsonObject GameSpeed::toJson() const {
    QJsonObject o{{"exe", exe}, {"name", name}, {"on", on}, {"hold", hold}, {"gap", gap}, {"how", how}, {"when", double(when)}};
    if (frame) o["frame"] = frame;
    if (lag) o["lag"] = lag;
    if (!way.isEmpty()) o["way"] = way;
    if (!key.isEmpty()) o["key"] = key;
    if (!back.isEmpty()) o["back"] = back;
    if (fps > 0) o["fps"] = fps, o["fpsLow"] = fpsLow, o["fpsHigh"] = fpsHigh, o["steady"] = steady, o["fpsWhen"] = double(fpsWhen);
    if (fpsOwn > 0) o["fpsOwn"] = fpsOwn;
    if (!live) o["live"] = false;
    return o;
}

GameSpeed GameSpeed::fromJson(const QJsonObject &o) {
    GameSpeed g;
    g.exe = Library::gameExe(o.value("exe").toString());
    g.name = o.value("name").toString();
    g.on = o.value("on").toBool(true);
    g.hold = qBound(0, o.value("hold").toInt(), 5000000);
    g.gap = qBound(0, o.value("gap").toInt(), 5000000);
    g.how = o.value("how").toString();
    g.when = qint64(o.value("when").toDouble());
    g.frame = qBound(0, o.value("frame").toInt(), 5000000);
    g.lag = qBound(0, o.value("lag").toInt(), 60000);
    g.way = o.value("way").toString();
    g.key = o.value("key").toString();
    g.back = o.value("back").toString();
    const auto rate = [&](const char *k) { return qBound(0.0, o.value(QLatin1String(k)).toDouble(), 2000.0); };
    g.fps = rate("fps"), g.fpsLow = rate("fpsLow"), g.fpsHigh = rate("fpsHigh"), g.fpsOwn = rate("fpsOwn");
    g.steady = qBound(0, o.value("steady").toInt(), 100);
    g.live = o.value("live").toBool(true);
    g.fpsWhen = qint64(o.value("fpsWhen").toDouble());
    return g;
}

QVector<GameSpeed> Library::gameSpeeds() const {
    QVector<GameSpeed> v;
    for (const auto &x : settings.value(QStringLiteral("gameSpeeds")).toArray()) {
        const GameSpeed g = GameSpeed::fromJson(x.toObject());
        if (g.valid()) v.append(g);
    }
    return v;
}

void Library::setGameSpeeds(const QVector<GameSpeed> &games) {
    QJsonArray a;
    for (const GameSpeed &g : games)
        if (g.valid()) a.append(g.toJson());
    if (settings.value(QStringLiteral("gameSpeeds")).toArray() == a) return;
    settings[QStringLiteral("gameSpeeds")] = a;
    touch();
}

GameSpeed Library::gameSpeed(const QString &exe) const {
    for (const GameSpeed &g : gameSpeeds())
        if (g.exe.compare(exe, Qt::CaseInsensitive) == 0) return g;
    return {};
}

void Library::putGameSpeed(const GameSpeed &g) {
    QVector<GameSpeed> v = gameSpeeds();
    for (GameSpeed &x : v)
        if (x.exe.compare(g.exe, Qt::CaseInsensitive) == 0) {
            x = g;
            return setGameSpeeds(v);
        }
    v.append(g);
    setGameSpeeds(v);
}

QVector<Game> Library::standardGames() {
    // online games with anti-cheat, or with rules against automation. Executables as they're named in the games'
    // own folders or in their crash reports
    static const QPair<const char *, const char *> g[] = {
        {"VALORANT-Win64-Shipping.exe", "VALORANT"}, {"cs2.exe", "Counter-Strike 2"}, {"FortniteClient-Win64-Shipping.exe", "Fortnite"},
        {"r5apex.exe", "Apex Legends"}, {"r5apex_dx12.exe", "Apex Legends"}, {"RainbowSix.exe", "Rainbow Six Siege"}, {"cod.exe", "Call of Duty"},
        {"Overwatch.exe", "Overwatch 2"}, {"Marvel-Win64-Shipping.exe", "Marvel Rivals"}, {"bf6.exe", "Battlefield 6"}, {"deadlock.exe", "Deadlock"},
        {"League of Legends.exe", "League of Legends"}, {"dota2.exe", "Dota 2"}, {"RocketLeague.exe", "Rocket League"}, {"TslGame.exe", "PUBG"},
        {"EscapeFromTarkov.exe", "Escape from Tarkov"}, {"RustClient.exe", "Rust"}, {"DeadByDaylight-Win64-Shipping.exe", "Dead by Daylight"},
        {"DeadByDaylight-WinGDK-Shipping.exe", "Dead by Daylight (Store)"}, {"destiny2.exe", "Destiny 2"}, {"GenshinImpact.exe", "Genshin Impact"},
        {"ffxiv_dx11.exe", "Final Fantasy XIV"},
    };
    QVector<Game> v;
    for (const auto &x : g) v.append({QString::fromLatin1(x.first), QString::fromLatin1(x.second), true});
    return v;
}

QString Library::gameExe(const QString &s) {
    QString e = s.trimmed();
    if (e.startsWith(QLatin1Char('"')) && e.endsWith(QLatin1Char('"')) && e.size() > 1) e = e.mid(1, e.size() - 2);
    e = e.mid(qMax(e.lastIndexOf(QLatin1Char('\\')), e.lastIndexOf(QLatin1Char('/'))) + 1).trimmed();
    if (!e.isEmpty() && !e.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive)) e += QLatin1String(".exe");
    return e;
}

QVector<Game> Library::games() const {
    const auto it = settings.constFind(QStringLiteral("games"));
    if (it == settings.constEnd()) return standardGames();
    QVector<Game> v;
    for (const auto &x : it->toArray()) {
        const QJsonObject o = x.toObject();
        Game g{gameExe(o.value("exe").toString()), o.value("name").toString(), o.value("on").toBool(true)};
        if (!g.exe.isEmpty()) v.append(g);
    }
    return v;
}

void Library::setGames(const QVector<Game> &games) {
    QJsonArray a;
    for (const Game &g : games) a.append(QJsonObject{{"exe", g.exe}, {"name", g.name}, {"on", g.on}});
    settings[QStringLiteral("games")] = a;
    touch();
}

QJsonObject Library::exportMacros(const QVector<Macro> &ms, const QVector<Script> &all) {
    QJsonArray a, sc;
    for (const Script &s : all) {
        bool used = false;
        for (const Macro &m : ms)
            for (const Action &x : m.actions) used |= x.p.value("script").toString() == s.id;
        if (used) sc.append(s.toJson());
    }
    for (Macro m : ms) {
        m.runs = m.lastRun = 0;
        m.profiles.clear();
        a.append(m.toJson());
    }
    QJsonObject o{{"app", "Keyrondo"}, {"format", 1}, {"macros", a}};
    if (!sc.isEmpty()) o["scripts"] = sc;
    return o;
}

QVector<Macro> Library::importMacros(const QJsonObject &o, QString *err, QVector<Script> *scripts) {
    QVector<Macro> out;
    const QString app = o.value("app").toString();
    if (app != QLatin1String("Keyrondo") && app != QLatin1String("EG Macros")) {  // its name until 1.3
        if (err) *err = QStringLiteral("This isn't a Keyrondo file.");
        return out;
    }
    QHash<QString, QString> ids;  // calls between the imported macros keep working
    for (const auto &x : o.value("macros").toArray()) {
        Macro m = Macro::fromJson(x.toObject());
        const QString id = newId();
        ids.insert(m.id, id);
        m.id = id;
        for (Trigger &t : m.triggers) t.id = newId();
        out.append(m);
    }
    QHash<QString, QString> scriptIds;
    if (scripts)
        for (const auto &x : o.value("scripts").toArray()) {
            Script s = Script::fromJson(x.toObject());
            const QString id = newId();
            scriptIds.insert(s.id, id);
            s.id = id;
            s.atStart = false;  // nothing starts by itself just because it was imported
            scripts->append(s);
        }
    for (Macro &m : out)
        for (Action &a : m.actions) {
            if (const QString s = a.p.value("script").toString(); scriptIds.contains(s)) a.p["script"] = scriptIds.value(s);
            const QString ref = a.p.value("macro").toString();
            if (ids.contains(ref)) a.p["macro"] = ids.value(ref);
        }
    for (Macro &m : out) {
        m.onFail = ids.value(m.onFail);
        for (Trigger &t : m.triggers)
            if (t.kind == QLatin1String("after")) t.p["macro"] = ids.value(t.p.value("macro").toString());
    }
    if (out.isEmpty() && err) *err = QStringLiteral("There are no macros in this file.");
    return out;
}

QStringList Library::risks(const Macro &m) {
    static const QHash<QString, QString> what = {
        {"run.open", "opens programs, files or websites"}, {"run.command", "runs commands or scripts"},
        {"proc.kill", "closes programs"}, {"file.write", "writes files"}, {"file.copy", "copies files"},
        {"file.move", "moves files"}, {"file.delete", "deletes files"}, {"file.download", "downloads files"},
        {"web.request", "sends data over the internet"}, {"sys.power", "can shut down or lock the PC"},
        {"sc.run", "runs scripts"}, {"sc.saved", "runs scripts"}, {"sc.host", "runs scripts"}, {"br.js", "runs scripts in web pages"}, {"xl.macro", "runs macros of a workbook"},
        {"ol.send", "writes mails with Outlook"}, {"ol.reply", "writes mails with Outlook"}, {"sm.send", "sends mails"}, {"ol.read", "reads mails"}, {"ol.change", "changes mails"},
        {"va.type", "uses saved passwords"}, {"va.web", "uses saved passwords"}, {"va.get", "reads saved passwords"},
        {"fs.many", "moves, copies or deletes files"}, {"fs.folder", "changes folders"}, {"fs.rename", "renames files"}, {"zip.open", "writes files"}, {"br.open", "opens websites"}, {"br.upload", "uploads files"}, {"br.download", "downloads files"},
        {"sy.service", "starts or stops services"}, {"sy.reg", "reads or changes the registry"}, {"sy.env", "changes environment variables"}, {"db.run", "changes databases"}, {"sy.print", "prints"},
    };
    QStringList l;
    for (const Action &a : m.actions)
        if (what.contains(a.type) && !l.contains(what[a.type])) l << what[a.type];
    return l;
}
