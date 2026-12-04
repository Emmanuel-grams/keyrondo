#include "engine/engine.h"

#include "core/gesture.h"

#include "engine/assistant.h"

#include "auto/exprlib.h"
#include "auto/script.h"
#include "auto/store.h"

#include "core/frames.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QThread>

#include "engine/monitors.h"
#include "engine/screen.h"
#include "engine/winutil.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

Engine::Engine(Library *lib, QObject *parent) : QObject(parent), m_lib(lib), m_out(new WinOutput), m_snap(std::make_shared<Snapshot>()), m_history(new History(lib->dir())) {
    m_scriptThread = new QThread(this);
    m_scripts = new ScriptHost;
    m_scripts->moveToThread(m_scriptThread);
    connect(m_scriptThread, &QThread::finished, m_scripts, &QObject::deleteLater);
    connect(m_scripts, &ScriptHost::changed, this, &Engine::scriptsChanged, Qt::QueuedConnection);
    connect(m_scripts, &ScriptHost::ended, this, [this](const QString &id, int code, const QString &out) {
        const QString name = m_lib->scriptName(id);
        if (code) log(QStringLiteral("error"), QStringLiteral("The script %1 ended with %2%3").arg(name).arg(code).arg(out.trimmed().isEmpty() ? QString() : QStringLiteral(": ") + out.right(600).trimmed()), nullptr);
        emit scriptEnded(id, code, out);
    }, Qt::QueuedConnection);
    m_scriptThread->start();
    m_limits.setInterval(1000);
    connect(&m_limits, &QTimer::timeout, this, [this] {
        QMutexLocker l(&m_runLock);
        for (const auto &r : std::as_const(m_runs))
            if (r->prog->limit > 0 && !r->timedOut && r->elapsedUs() > qint64(r->prog->limit * 1e6)) r->timeOut();
    });
    qRegisterMetaType<std::shared_ptr<AskRequest>>();
    qRegisterMetaType<HookEvent>();
    m_pool.setMaxThreadCount(128);
    m_pool.setThreadPriority(QThread::HighestPriority);
    for (auto it = lib->globals.begin(); it != lib->globals.end(); ++it) m_globals.insert(it.key(), it.value().toVariant());
    connect(this, &Engine::wantMacroOn, this, [this](const QString &id, const QString &to) {
        if (Macro *m = m_lib->macro(id)) {
            m->on = to == QLatin1String("toggle") ? !m->on : to == QLatin1String("on");
            m_lib->touch();
        }
    });
    connect(lib, &Library::changed, this, &Engine::rebuild);
    m_hook.who = [this](quint64 handle) { return m_devices.index(handle); };
    m_hook.fits = [this](int dev, const QStringList &rules) {
        if (dev < 0) return false;
        const Device d = m_devices.at(dev);
        for (const QString &r : rules)
            if (d.is(r)) return true;
        return false;
    };
    m_pads.onState = [this](quint32 all) { m_padDown = all; };
    m_pads.onPress = [this](const PadPress &p) { padEvent(p.code, p.down, p.device); };
    connect(&m_devices, &Devices::changed, this, &Engine::checkDevices, Qt::QueuedConnection);
    m_assist = new Assistant(lib, &m_hook, &m_pads, this);
    m_assist->isBlocked = [this](const QString &exe) {
        for (const Game &g : m_lib->games())
            if (g.on && g.exe.compare(exe, Qt::CaseInsensitive) == 0) return true;
        return false;
    };
    m_assist->macrosRun = [this] { return anythingRuns(); };
}

Engine::~Engine() {
    delete m_assist;  // it uses the hook and the controllers' reader
    m_assist = nullptr;
    stopAll();
    m_quit = true;
    m_pads.stop();  // what it calls is about to go
    delete m_monitors;  // its threads use what is about to go
    m_monitors = nullptr;
    m_hook.ready().set();
    if (m_dispatcher.joinable()) m_dispatcher.join();
    if (m_guard.joinable()) m_guard.join();
    m_hook.stop();
    m_pool.waitForDone(5000);
    m_scriptThread->quit();  // the scripts end with it
    m_scriptThread->wait(5000);
}

void Engine::start(bool hooks) {
    m_hooks = hooks;
    // scripts that macros left behind
    QDir tmp(QDir::tempPath() + QStringLiteral("/Keyrondo"));
    for (const QFileInfo &f : tmp.entryInfoList({QStringLiteral("run-*")}, QDir::Files))  // another copy may be running some just now
        if (f.lastModified().secsTo(QDateTime::currentDateTime()) > 3600) tmp.remove(f.fileName());
    WinOutput::scanCodesOnly = m_lib->setting(QStringLiteral("scanCodes")).toBool();
    if (hooks) {
        m_fgExe = Win::exeOf(Win::active());
        m_fgTitle = Win::title(Win::active());
    }
    setFront(m_fgExe);
    if (hooks) m_devices.start();
    m_monitors = new Monitors(this);
    rebuild();
    m_dispatcher = std::thread([this] { dispatch(); });
    if (hooks) m_guard = std::thread([this] { guard(); });
    if (hooks) {
        m_starting = true;
        m_monitors->start();  // looks for blocked games first: then the hooks are never put in
        m_starting = false;
        if (!m_blocked) m_hook.start();
    }
    m_assist->front(m_fgExe, m_fgTitle);
    m_assist->setBlocked(m_blocked);
    m_assist->start(hooks);
    if (hooks && !m_blocked)
        for (const Script &s : std::as_const(m_lib->scripts))
            if (s.atStart && s.background)
                if (const QString err = startScript(s.id); !err.isEmpty()) log(QStringLiteral("error"), QStringLiteral("%1: %2").arg(s.name, err), nullptr);
    emit stateChanged();
}

// ------------------------------------------------------------------------------------------------ snapshot
static Keys::Combo comboSetting(Library *lib, const char *key, const char *def) {
    return Keys::Combo::parse(lib->setting(QLatin1String(key), QLatin1String(def)).toString());
}

void Engine::rebuild() {
    WinOutput::scanCodesOnly = m_lib->setting(QStringLiteral("scanCodes")).toBool();
    if (m_assist) m_assist->reload();
    auto s = std::make_shared<Snapshot>();
    auto t = std::make_shared<Hook::Table>();
    s->gen = t->gen = ++m_gen;
    m_liveMacros = false;
    for (const Macro &m : m_lib->macros) m_liveMacros |= m.on && m.play.frames && m.play.fpsLive && !m.play.max;
    setFront(m_fgExe);
    if (m_lib->autoCap()) s->speed = m_lib->speed();
    if (s->speed.machine != SpeedProfile::thisMachine()) s->speed = SpeedProfile();
    if (m_active.isEmpty() || !m_lib->profile(m_active)) m_active = pickProfile(m_fgExe, m_fgTitle);
    if (!m_forced.isEmpty() && m_lib->profile(m_forced)) m_active = m_forced;
    s->profileId = m_active;
    s->holdToggle = m_lib->setting(QStringLiteral("accHoldToggle")).toBool();
    s->slowUs = qBound(0, m_lib->setting(QStringLiteral("accSlow")).toInt(), 3000) * 1000ll;
    s->times = qBound(1.0, m_lib->setting(QStringLiteral("accTimes"), 1).toDouble(), 5.0);
    t->bounceMs = qBound(0, m_lib->setting(QStringLiteral("accBounce")).toInt(), 3000);
    const QString sticky = m_lib->setting(QStringLiteral("accSticky"), QStringLiteral("windows")).toString();
    t->sticky = sticky == QLatin1String("on") || (sticky == QLatin1String("windows") && Win::stickyKeys());

    {
        QMutexLocker l(&m_lightLock);
        m_panicCombo = comboSetting(m_lib, "hkPanic", "Ctrl+Alt+Esc");
    }
    Keys::Combo failKeys = comboSetting(m_lib, "failKeys", "Esc");
    if (!failKeys.valid()) failKeys = Keys::Combo::parse(QStringLiteral("Esc"));
    const bool failPress = m_lib->setting(QStringLiteral("failHow")).toString() == QLatin1String("press");
    {
        QMutexLocker l(&m_failLock);
        m_fail.on = m_lib->setting(QStringLiteral("failOn"), true).toBool();
        m_fail.press = failPress;
        m_fail.holdUs = qint64(qBound(0.2, m_lib->setting(QStringLiteral("failSecs"), 15).toDouble(), 600.0) * 1e6);
        m_failCombo = failKeys;
    }
    auto addHot = [&](const HotRef &r, const Keys::Combo &c, bool block, bool any, bool system) {
        if (!c.valid()) return;
        HotRef x = r;
        x.combo = c;
        s->hots.append(x);
        Hook::Hot h;
        h.combo = c;
        h.block = block;
        h.any = any;
        h.system = system;
        t->hots.append(h);
    };
    addHot({HotRef::Panic, {}, {}, {}, 0, {}}, comboSetting(m_lib, "hkPanic", "Ctrl+Alt+Esc"), true, false, true);
    // pressed: the hook sees even the shortest tap. The program in front gets the key as well
    if (failPress && m_lib->setting(QStringLiteral("failOn"), true).toBool()) addHot({HotRef::Fail, {}, {}, {}, 0, {}}, failKeys, false, true, true);
    addHot({HotRef::Suspend, {}, {}, {}, 0, {}}, comboSetting(m_lib, "hkSuspend", "Ctrl+Alt+Pause"), true, false, true);
    addHot({HotRef::Record, {}, {}, {}, 0, {}}, comboSetting(m_lib, "hkRecord", "Ctrl+Alt+F9"), true, false, true);
    addHot({HotRef::Quick, {}, {}, {}, 0, {}}, comboSetting(m_lib, "hkQuick", "Ctrl+Alt+Space"), true, false, false);
    addHot({HotRef::Scan, {}, {}, {}, 0, {}}, comboSetting(m_lib, "hkScan", "Ctrl+Alt+F8"), true, false, false);

    const QVector<Device> connected = m_devices.list();
    bool pads = false;
    if (m_hooks) m_front = Win::info(Win::active());
    m_waiting.clear();
    for (const Macro &m : m_lib->macros) {
        const bool waits = m.on && waitsForWindow(m);
        if (waits) m_waiting << m.id;
        auto p = std::make_shared<Program>(Program::compile(m));
        s->programs.insert(m.id, p);
        if (!s->byName.contains(m.name.toLower())) s->byName.insert(m.name.toLower(), m.id);
        if (!m.on || (!m.profiles.isEmpty() && !m.profiles.contains(m_active))) continue;
        if (!pads) pads = usesPad(m);
        if (!m.devices.ready(connected)) continue;
        const QStringList from = m.devices.from();
        for (const Trigger &tr : m.triggers) {
            if (!tr.on || (waits && tr.kind == QLatin1String("hotkey"))) continue;
            const QString gesture = tr.p.value("gesture").toString(QStringLiteral("press"));
            HotRef r{HotRef::Macro, m.id, tr.id, gesture, int(qMax(50, tr.p.value("ms").toInt(350)) * s->times), {}, from};
            if (tr.kind == QLatin1String("hotkey")) {
                const Keys::Combo c = Keys::Combo::parse(tr.p.value("keys").toString());
                addHot(r, c, tr.p.value("block").toBool(true), tr.p.value("any").toBool(), false);
                if (c.valid() && !from.isEmpty()) {
                    Hook::Hot &h = t->hots.last();
                    h.from = from;
                    h.late = m.devices.late;
                    const Device::Kind kind = Keys::kind(c.code) == Keys::Mouse ? Device::Mouse : Device::Keyboard;
                    int any = 0, mine = 0;
                    for (const Device &d : connected)
                        if (d.kind == kind) ++any, mine += m.devices.takes(d);
                    h.sure = any && any == mine;
                }
            } else if (tr.kind == QLatin1String("pad")) {
                const Keys::Code c = Keys::fromName(tr.p.value("key").toString());
                if (!c) continue;
                r.combo.code = c;
                s->pads[c].append(int(s->hots.size()));
                s->hots.append(r);
                Hook::Hot h;
                h.combo = r.combo;
                h.block = false;
                h.any = true;
                t->hots.append(h);
            } else if (tr.kind == QLatin1String("sequence")) {
                Seq q{m.id, tr.id, {}, int(qMax(50, tr.p.value("ms").toInt(800)) * s->times)};
                for (const QString &k : tr.p.value("keys").toString().split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                    const Keys::Combo c = Keys::Combo::parse(k);
                    if (c.valid()) q.keys.append(c);
                }
                q.from = from;
                t->typingDevs |= !from.isEmpty();
                if (!q.keys.isEmpty()) s->seqs.append(q);
            } else if (tr.kind == QLatin1String("typed")) {
                Typed y;
                y.text = tr.p.value("text").toString();
                y.macroId = m.id;
                y.triggerId = tr.id;
                y.erase = tr.p.value("erase").toBool(true);
                y.inside = tr.p.value("inside").toBool();
                y.from = from;
                t->typingDevs |= !from.isEmpty();
                if (!y.text.isEmpty()) s->typed.append(y);
            } else if (tr.kind == QLatin1String("corner")) t->moves = true;
            else if (tr.kind == QLatin1String("gesture")) {
                const Keys::Code b = Keys::fromName(tr.p.value("button").toString(QStringLiteral("RButton")));
                const QStringList want = ::Gesture::parse(tr.p.value("shape").toString());
                if (!b || Keys::kind(b) != Keys::Mouse || want.isEmpty()) continue;
                s->gestures.append({m.id, tr.id, b, want});
                t->gestures.insert(b);
                t->mouse = true;
            }
        }
    }
    bool limits = false;
    for (const Macro &m : std::as_const(m_lib->macros)) {
        limits |= m.limit > 0;
        if (!m.on) continue;
        for (const Trigger &tr : m.triggers)
            if (tr.on && tr.kind == QLatin1String("after")) s->after.append({m.id, tr.id, tr.p.value("macro").toString(), tr.p.value("how").toString()});
    }
    limits ? m_limits.start() : m_limits.stop();
    for (const Script &x : std::as_const(m_lib->scripts)) s->scripts.insert(x.id, x);
    s->snippets = m_lib->snippets;
    for (int i = 0; i < s->snippets.size(); ++i) {
        const Snippet &sn = s->snippets[i];
        if (!sn.on || sn.abbr.isEmpty()) continue;
        Typed y;
        y.text = sn.abbr;
        y.snippet = i;
        y.inside = sn.insideWord;
        y.immediate = sn.immediate || sn.regex;
        s->typed.append(y);
    }
    if (const Profile *p = m_lib->profile(m_active)) {
        s->profileName = p->name;
        for (const Layer &l : p->layers) {
            s->layerNames.append(l.name);
            s->layers.append(l.map);
            QSet<Keys::Code> codes;
            for (auto it = l.map.begin(); it != l.map.end(); ++it)
                if (!it->kind.isEmpty()) codes.insert(it.key());
            t->layers.append(codes);
        }
    }
    t->typing = !s->seqs.isEmpty() || !s->typed.isEmpty();
    if (t->typing) t->mouse = true;  // a click ends a word
    t->index();
    {
        QMutexLocker l(&m_snapLock);
        m_snap = s;
    }
    m_hook.setTable(t);
    if (m_monitors) m_monitors->rebuild();
    m_padWanted = pads;
    updatePads();
}

// Controllers are read while a macro has to do with one, and not while a blocked game runs.
void Engine::updatePads() {
    const bool want = m_padWanted && m_hooks && !m_blocked;
    if (want == m_padUsed) return;
    m_padUsed = want;
    want ? m_pads.acquire(false) : m_pads.release(false);
}

// --------------------------------------------------------------------------------------------------- devices
static bool namesPad(const QJsonValue &v) {
    if (v.isString()) {
        const QString s = v.toString();
        return s.startsWith(QLatin1String("Pad")) && Keys::kind(Keys::fromName(s)) == Keys::Pad;
    }
    if (v.isArray()) {
        for (const auto &x : v.toArray())
            if (namesPad(x)) return true;
    } else if (v.isObject()) {
        const QJsonObject o = v.toObject();
        for (const auto &x : o)
            if (namesPad(x)) return true;
    }
    return false;
}

// A trigger, a condition or an action that looks at a controller.
bool Engine::usesPad(const Macro &m) {
    for (const Trigger &t : m.triggers)
        if (t.on && t.kind == QLatin1String("pad")) return true;
    for (const Condition &c : m.constraints)
        if (namesPad(c.p)) return true;
    for (const Action &a : m.actions)
        if (a.on && namesPad(a.p)) return true;
    return false;
}

void Engine::checkDevices() {
    const QVector<Device> now = m_devices.list();
    QVector<std::shared_ptr<Run>> runs;
    {
        QMutexLocker l(&m_runLock);
        for (const auto &r : std::as_const(m_runs)) runs.append(r);
    }
    for (const auto &r : std::as_const(runs)) {
        const QString gone = r->prog ? r->prog->devices.missing(now) : QString();
        if (gone.isEmpty() || r->finished) continue;
        r->stop();
        log(QStringLiteral("info"), QStringLiteral("Stopped: %1 isn't connected any more").arg(gone), r.get());
    }
    // remembered, so that a macro can be set up for one that isn't there at the moment
    QJsonArray known = QJsonArray::fromVariantList(m_lib->setting(QStringLiteral("knownDevices")).toList());
    const QJsonArray before = known;
    for (const Device &d : now) {
        bool have = false;
        for (int i = 0; i < known.size(); ++i) {
            QJsonObject o = known[i].toObject();
            if (o.value("id").toString() != d.id) continue;
            have = true;
            break;
        }
        if (!have) known.append(QJsonObject{{"id", d.id}, {"name", d.name}});
    }
    while (known.size() > 60) known.removeFirst();
    if (known != before) m_lib->setSetting(QStringLiteral("knownDevices"), known.toVariantList());
    rebuild();
    if (m_monitors) m_monitors->devicesNow();
    emit devicesChanged();
}

QVector<Device> Engine::knownDevices() const {
    QVector<Device> v = m_devices.list();
    for (const auto &x : QJsonArray::fromVariantList(m_lib->setting(QStringLiteral("knownDevices")).toList())) {
        const QJsonObject o = x.toObject();
        Device d;
        d.id = d.unit = o.value("id").toString();
        d.name = o.value("name").toString();
        d.kind = Device::kindOf(d.id);
        bool have = d.id.isEmpty();
        for (const Device &y : std::as_const(v)) have |= y.is(d.id);  // also what is only a part of another one
        if (!have) v.append(d);
    }
    return v;
}

// ------------------------------------------------------------------------------------------------ profiles
QString Engine::pickProfile(const QString &exe, const QString &title) const {
    QString best;
    for (const Profile &p : m_lib->profiles) {
        if (!p.on || (p.apps.isEmpty() && p.title.isEmpty())) continue;
        bool hit = p.apps.isEmpty();
        for (const QString &a : p.apps)
            if (exe.compare(a, Qt::CaseInsensitive) == 0) hit = true;
        if (hit && !p.title.isEmpty() && !title.contains(p.title, Qt::CaseInsensitive)) hit = false;
        if (hit && (best.isEmpty() || !p.title.isEmpty())) best = p.id;
    }
    return best.isEmpty() && !m_lib->profiles.isEmpty() ? m_lib->profiles.first().id : best;
}

// A macro that's only for one program leaves its key alone in all the others.
bool Engine::waitsForWindow(const Macro &m) const {
    if (!m_front.hwnd) return false;
    for (const Condition &c : m.constraints) {
        const QString w = c.p.value("win").toString().trimmed();
        if (c.kind == QLatin1String("active") && !w.isEmpty() && !w.contains(QLatin1Char('{')) && Win::matches(m_front, w) == c.negate) return true;
    }
    return false;
}

void Engine::setFrontWindow(const Win::Info &i) {
    m_front = i;
    QStringList now;
    for (const Macro &m : std::as_const(m_lib->macros))
        if (m.on && waitsForWindow(m)) now << m.id;
    if (now != m_waiting) rebuild();
}

void Engine::onForeground() {
    const Win::Hwnd h = Win::active();
    if (m_hooks) setFrontWindow(Win::info(h));
    const QString exe = Win::exeOf(h), title = Win::title(h);
    const bool exeChanged = exe != m_fgExe;
    m_fgExe = exe;
    m_fgTitle = title;
    setFront(exe);
    m_assist->front(exe, title);
    emit foregroundChanged(exe, title);
    if (!m_forced.isEmpty()) return;
    // looking at Keyrondo itself doesn't change the profile
    if (exe.compare(QFileInfo(QCoreApplication::applicationFilePath()).fileName(), Qt::CaseInsensitive) == 0) return;
    Q_UNUSED(exeChanged)
    const QString p = pickProfile(exe, title);
    if (p == m_active) return;
    m_active = p;
    m_hook.setLayer(0);
    m_hook.setOneShot(-1);
    rebuild();
    emit stateChanged();
}

QString Engine::profileId() const { return m_active; }

QString Engine::profileName() const {
    const Profile *p = m_lib->profile(m_active);
    return p ? p->name : QString();
}

void Engine::forceProfile(const QString &id) {
    m_forced = m_lib->profile(id) ? id : QString();
    m_active = m_forced.isEmpty() ? pickProfile(m_fgExe, m_fgTitle) : m_forced;
    m_hook.setLayer(0);
    m_hook.setOneShot(-1);
    rebuild();
    emit stateChanged();
}

void Engine::stepProfile(int d) {
    const auto &ps = m_lib->profiles;
    int at = 0;
    for (int i = 0; i < ps.size(); ++i)
        if (ps[i].id == m_active) at = i;
    if (!ps.isEmpty()) forceProfile(ps[(at + d + int(ps.size())) % int(ps.size())].id);
}

QString Engine::layerName() const {
    const Profile *p = m_lib->profile(m_active);
    const int l = m_hook.layer();
    return p && l >= 0 && l < p->layers.size() ? p->layers[l].name : QString();
}

void Engine::setLayer(int l) {
    m_hook.setLayer(qMax(0, l));
    emit stateChanged();
}

void Engine::setSuspended(bool on) {
    if (m_suspended == on) return;
    m_suspended = on;
    m_hook.setSuspended(on);
    emit stateChanged();
}

void Engine::setCapture(bool on) {
    m_captures = qMax(0, m_captures + (on ? 1 : -1));
    m_hook.setCapture(m_captures > 0);
}

void Engine::setWatch(const void *who, bool on, bool quiet) {
    if (on) m_watchers.insert(who, quiet);
    else m_watchers.remove(who);
    bool q = false;
    for (const bool x : std::as_const(m_watchers)) q |= x;
    m_watched = !m_watchers.isEmpty();
    m_hook.setWatch(!m_watchers.isEmpty(), q);
}

void Engine::setSee(const void *who, bool on) {
    if (on) m_seers.insert(who);
    else m_seers.remove(who);
    m_hook.setSee(!m_seers.isEmpty());
}

// --------------------------------------------------------------------------------------------- blocked games
QString Engine::blockingGame(const QVector<Game> &games, const QSet<QString> &running) {
    for (const Game &g : games)
        if (g.on && running.contains(g.exe.toLower())) return g.name.isEmpty() ? g.exe : g.name;
    return {};
}

void Engine::setBlockedBy(const QString &game) {
    if (game == m_blockedBy) return;
    const bool was = m_blocked;
    m_blockedBy = game;
    m_blocked = !game.isEmpty();
    if (m_blocked && !was) {
        m_scriptsBefore = runningScripts();
        stopAll();
        if (m_hooks) m_hook.stop();
        HookEvent e{HookEvent::Flush};
        m_hook.post(e);  // whatever a binding holds down is let go
        log(QStringLiteral("info"), QStringLiteral("Macros are off: %1 is running").arg(game), nullptr);
        emit gameBlocked(game, m_starting);
    } else if (!m_blocked && was) {
        if (m_hooks && !m_starting) m_hook.start();
        log(QStringLiteral("info"), QStringLiteral("The game has ended: macros are on again"), nullptr);
        for (const QString &id : std::as_const(m_scriptsBefore)) startScript(id);
        m_scriptsBefore.clear();
        emit gameOver();
    }
    if (m_monitors && m_blocked != was) m_monitors->rebuild();
    if (m_assist) m_assist->setBlocked(m_blocked);
    updatePads();
    if (m_blocked != was) setFront(m_fgExe);  // the reader of pictures
    emit stateChanged();
}

void Engine::panic() {
    if (m_assist) m_assist->panic();
    stopAll();
    for (const Turbo &t : std::as_const(m_turbos))
        if (t.isDown) pressCombo(t.combo, false);
    m_turbos.clear();
    log(QStringLiteral("info"), QStringLiteral("Everything stopped with the panic key"), nullptr);
    emit showRequested({{"kind", "osd"}, {"text", "Everything stopped"}, {"ms", 1200}});
    emit panicked();
}

bool Engine::anythingRuns() const {
    QMutexLocker l(&m_runLock);
    if (!m_runs.isEmpty()) return true;
    for (const int n : m_queued)
        if (n > 0) return true;
    return false;
}

bool Engine::failDown() const {
    Keys::Combo c;
    {
        QMutexLocker l(&m_failLock);
        c = m_failCombo;
    }
    if (!c.valid()) return false;
    const bool hook = m_hook.working();
    const auto down = [&](Keys::Code k) {
        if (Keys::kind(k) == Keys::Pad) return bool(m_padDown.load() & padBit(k));
        if (Keys::kind(k) == Keys::Mouse && !m_hook.seesMouse()) {
            static const int vk[] = {0, VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2};
            return Keys::vk(k) < 6 && (GetAsyncKeyState(vk[Keys::vk(k)]) & 0x8000);
        }
        if (hook) return m_hook.isDown(k);  // what a hand holds, not what a macro sends
        return bool(GetAsyncKeyState(int(Keys::vk(k))) & 0x8000);
    };
    const auto either = [&](int a, int b) { return down(Keys::make(0, quint32(a))) || down(Keys::make(0, quint32(b))); };
    if ((c.mods & Keys::Ctrl) && !either(VK_LCONTROL, VK_RCONTROL)) return false;
    if ((c.mods & Keys::Shift) && !either(VK_LSHIFT, VK_RSHIFT)) return false;
    if ((c.mods & Keys::Alt) && !either(VK_LMENU, VK_RMENU)) return false;
    if ((c.mods & Keys::Win) && !either(VK_LWIN, VK_RWIN)) return false;
    if (c.hold && !down(c.hold)) return false;
    return down(c.code);
}

// On a thread of its own, so that neither a macro nor the window can keep it from working.
void Engine::guard() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    while (!m_quit) {
        const bool busy = anythingRuns();
        Sleep(busy ? 15 : 60);
        FailSafe::Act act;
        qint64 left;
        QString keys;
        const bool down = failDown();
        {
            QMutexLocker l(&m_failLock);
            act = m_fail.tick(Clock::us(), down, busy);
            left = m_fail.left;
            keys = m_failCombo.toString();
        }
        if (act == FailSafe::Stop) {
            stopAll();
            log(QStringLiteral("info"), QStringLiteral("Everything stopped: %1 was held").arg(keys), nullptr);
            emit showRequested({{"kind", "osd"}, {"text", "Everything stopped"}, {"ms", 1500}});
            HookEvent e{HookEvent::Panic};  // and what bindings repeat
            e.us = Clock::us();
            m_hook.post(e);
        } else if (act == FailSafe::Say) emit showRequested({{"kind", "osd"}, {"text", QStringLiteral("Keep holding %1: everything stops in %2 s").arg(keys).arg(qint64(std::ceil(double(left) / 1e6)))}, {"ms", 1100}});
    }
}

SpeedProfile Engine::speedProfile() {
    QMutexLocker l(&m_snapLock);
    return m_snap->speed;
}

void Engine::setFront(const QString &exe) {
    const GameSpeed g = exe.isEmpty() ? GameSpeed() : m_lib->gameSpeed(exe);
    const bool on = m_lib->gameCaps() && g.limits() && g.on;
    {
        QMutexLocker l(&m_globalLock);
        m_limitOf = on || g.rate() > 0 ? (g.name.isEmpty() ? g.exe : g.name) : QString();
    }
    m_gameFps = g.rate();
    m_gameSteady = g.isSteady();
    m_liveOn = m_lib->liveFrames() && g.live;
    m_liveStall = qBound(50, m_lib->setting(QStringLiteral("liveStall"), 250).toInt(), 10000);
    m_watch.setEvents(m_lib->setting(QStringLiteral("liveEvents")).toBool() && Win::selfElevated());
    // in a game it knows the reader runs beforehand, so that a macro begins at once
    const bool warm = m_hooks && m_liveOn && m_liveMacros && g.rate() > 0 && !m_blocked;
    if (warm != m_warm) {
        m_warm = warm;
        warm ? m_watch.acquire() : m_watch.release();
    }
    m_gameLimit = on ? quint64(g.hold) << 32 | quint64(g.gap) : 0;
}

// Several macros can want this at the same time: the hook comes back after the last one.
bool Engine::light(bool on) {
    QMutexLocker l(&m_lightLock);
    if (on) {
        if (m_blocked || (m_lights == 0 && !m_hook.setLight(true, m_panicCombo))) return false;
        ++m_lights;
        return true;
    }
    if (m_lights > 0 && --m_lights == 0) m_hook.setLight(false, {});
    return true;
}

// On the dispatcher's thread.
void Engine::flush() {
    m_slow.clear();
    for (const Turbo &t : std::as_const(m_turbos))
        if (t.isDown) pressCombo(t.combo, false);
    m_turbos.clear();
    const auto multis = m_multis;
    m_multis.clear();
    for (auto it = multis.begin(); it != multis.end(); ++it)
        if (it->state == 2 || it->state == 4) execFunction(it->active, it.key(), false, false);
    const auto binds = m_activeBind;
    m_activeBind.clear();
    for (auto it = binds.begin(); it != binds.end(); ++it)
        if (it->kind != QLatin1String("multi")) execFunction(it.value(), it.key(), false, false);
    m_gestures.clear();
    m_buffer.clear();
    m_layerBefore.clear();
    m_hook.setLayer(0);
    m_hook.setOneShot(-1);
}

// ------------------------------------------------------------------------------------------------- running
std::shared_ptr<const Program> Engine::program(const QString &k) {
    QMutexLocker l(&m_snapLock);
    auto it = m_snap->programs.constFind(k);
    if (it == m_snap->programs.constEnd()) it = m_snap->programs.constFind(m_snap->byName.value(k.toLower()));
    return it == m_snap->programs.constEnd() ? nullptr : *it;
}

quint64 Engine::startMacro(const QString &id, const Opts &o) {
    const auto p = program(id);
    return p ? startProgram(p, o) : 0;
}

quint64 Engine::startProgram(std::shared_ptr<const Program> p, const Opts &o) {
    if (const QString gone = p->devices.missing(m_devices.list()); !gone.isEmpty()) {
        log(QStringLiteral("info"), QStringLiteral("%1 wasn't started: %2 isn't connected").arg(p->name, gone), nullptr);
        if (o.triggerId.isEmpty()) emit showRequested({{"kind", "osd"}, {"text", QStringLiteral("%1 needs %2").arg(p->name, gone)}, {"ms", 2500}});
        return 0;
    }
    if (o.play) {
        auto c = std::make_shared<Program>(*p);
        c->play = *o.play;
        c->play.frames = p->play.frames;  // how long its times are belongs to the macro
        c->play.fpsOwn = p->play.fpsOwn;
        c->play.fps = p->play.fps;
        if (c->play.max && c->fast.isEmpty()) c->prepareFast();
        p = c;
    }
    auto r = std::make_shared<Run>(*this, p);
    r->source = o.source;
    r->triggerId = o.triggerId;
    r->from = o.from;
    r->to = o.to;
    r->debug = o.debug;
    r->single = o.single;
    r->releaseFirst = o.releaseFirst;
    r->key = o.key;
    r->chain = o.chain;
    for (auto it = o.vars.begin(); it != o.vars.end(); ++it) r->setVar(it.key(), it.value());
    if (o.startPaused) r->step();
    {
        QMutexLocker l(&m_runLock);
        if (m_blocked) {
            l.unlock();
            log(QStringLiteral("info"), QStringLiteral("Not started: %1 is running").arg(m_blockedBy), r.get());
            return 0;
        }
        if (m_runs.size() >= 120) return 0;  // something triggers itself
        if (p->play.mode == PlayMode::Cycle) r->sectionIndex = m_cycle[p->macroId]++;
        m_runs.insert(r->id, r);
    }
    log(QStringLiteral("start"), o.source, r.get());
    if (p->play.frames && !p->play.max) sayFrames(*p, r.get());
    emit runStarted(r->id, p->macroId);
    const bool watch = p->play.frames && p->play.fpsLive && !p->play.max && m_hooks;
    if (watch) m_watch.acquire();
    m_pool.start([this, r, watch] {
        r->execute();
        if (watch) m_watch.release();
        finishRun(r);
    });
    return r->id;
}

// Once for a macro and a rate: what its frames are.
void Engine::sayFrames(const Program &p, const Run *r) {
    if (p.play.fpsLive && liveFrames() && liveFrames()->live()) return;  // the game itself says
    const double game = p.play.fpsOwn ? 0 : gameFps();
    QString name;
    bool steady = true;
    {
        QMutexLocker l(&m_globalLock);
        if (game > 0) name = m_limitOf, steady = m_gameSteady;
        const QString k = p.macroId + QStringLiteral("|frames|") + name + QString::number(game > 0 ? game : p.play.fps);
        if (m_limitTold.contains(k)) return;
        m_limitTold.insert(k);
    }
    log(QStringLiteral("info"), game > 0 ? QStringLiteral("Timed in frames: %1 a second, as %2 was scanned").arg(Frames::rate(game), name) + (steady ? QString() : QStringLiteral(". Its frame rate isn't steady: cap the game at that rate, or frames and pictures don't match"))
                                         : QStringLiteral("Timed in frames: %1 a second, as set in the macro").arg(Frames::rate(p.play.fps)), r);
}

void Engine::finishRun(const std::shared_ptr<Run> &r) {
    const QString id = r->prog->macroId;
    bool again = false;
    {
        QMutexLocker l(&m_runLock);
        m_runs.remove(r->id);
        if (!r->stopSig.isSet() && m_queued.value(id) > 0) {
            --m_queued[id];
            again = true;
        }
    }
    if (r->slowed) {
        QString game;
        {
            QMutexLocker l(&m_globalLock);
            const QString k = id + QLatin1Char('|') + m_limitOf;
            if (!m_limitOf.isEmpty() && !m_limitTold.contains(k)) {
                m_limitTold.insert(k);
                game = m_limitOf;
            }
        }
        if (!game.isEmpty()) log(QStringLiteral("info"), QStringLiteral("Slowed down to what %1 can take (see “Speed of games”)").arg(game), r.get());
    }
    if (r->missed > 0 || r->frozen > 0 || r->unread > 0) {
        QStringList l;
        if (r->missed > 0) l << QStringLiteral("%1 of the game's pictures went by before it could act").arg(r->missed.load());
        if (r->frozen > 0) l << QStringLiteral("the game stood still %1 times, and it went on without").arg(r->frozen.load());
        if (r->unread > 0) l << QStringLiteral("the game's pictures couldn't be read any more %1 times (another window in front?), and it went on at the known rate").arg(r->unread.load());
        log(QStringLiteral("info"), QStringLiteral("Frames: ") + l.join(QStringLiteral("; ")), r.get());
        if (r->missed > 0 || r->frozen > 0) emit framesMissed(r->missed, r->frozen);
    }
    const bool stopped = r->stopSig.isSet() && r->error.isEmpty();
    if (r->prog->side == QLatin1String("auto")) {
        Past p;
        p.macroId = id;
        p.name = r->prog->name;
        p.source = r->source;
        p.result = !r->error.isEmpty() ? QStringLiteral("failed") : stopped ? QStringLiteral("stopped") : QStringLiteral("done");
        p.error = r->error;
        p.failedAt = r->mask(r->failedAt);
        p.failedRows = r->failedRows;
        p.picture = r->picture;
        p.seconds = double(r->elapsedUs()) / 1e6;
        p.at = QDateTime::currentDateTime().addMSecs(-r->elapsedUs() / 1000);
        for (const Run::Stage &s : r->stages()) p.steps.append({s.name, double(s.us) / 1e6});
        m_history->add(p);
        emit historyChanged();
    }
    {
        QMutexLocker l(&m_runLock);
        m_results.append({r->id, r->result()});
        if (m_results.size() > 64) m_results.removeFirst();
    }
    if (!stopped) chained(r);
    if (r->error.isEmpty())
        log(QStringLiteral("end"), QStringLiteral("%1 after %2 s").arg(r->stopSig.isSet() ? QStringLiteral("stopped") : QStringLiteral("done")).arg(double(r->elapsedUs()) / 1e6, 0, 'f', 2), r.get());
    emit runEnded(r->id, id, r->error, r->errorUid);
    if (again) {
        Opts o;
        o.source = QStringLiteral("queue");
        startMacro(id, o);
    }
}

// Flows that are to run because this one has ended.
void Engine::chained(const std::shared_ptr<Run> &r) {
    const QString id = r->prog->macroId;
    const bool bad = !r->error.isEmpty();
    QVector<QPair<QString, QString>> next;
    if (bad && !r->prog->onFail.isEmpty() && r->prog->onFail != id) next.append({r->prog->onFail, QString()});
    {
        QMutexLocker l(&m_snapLock);
        for (const auto &a : std::as_const(m_snap->after))
            if (a.of == id && (a.how == QLatin1String("any") || (a.how == QLatin1String("failed")) == bad)) next.append({a.macroId, a.triggerId});
    }
    if (next.isEmpty() || m_suspended) return;
    if (r->chain >= 20) {
        log(QStringLiteral("error"), QStringLiteral("Flows start each other without end: no more are started"), r.get());
        return;
    }
    for (const auto &n : std::as_const(next)) {
        Opts o;
        o.source = QStringLiteral("after ") + r->prog->name;
        o.triggerId = n.second;
        o.chain = r->chain + 1;
        o.vars = {{QStringLiteral("flow"), r->prog->name}, {QStringLiteral("error"), r->error}, {QStringLiteral("failed_at"), r->mask(r->failedAt)}, {QStringLiteral("picture"), r->picture}, {QStringLiteral("result"), r->result()}};
        startMacro(n.first, o);
    }
}

QVariant Engine::resultOf(quint64 run) const {
    QMutexLocker l(&m_runLock);
    for (const auto &r : m_results)
        if (r.first == run) return r.second;
    return {};
}

// ------------------------------------------------------------------------------------------------- scripts
QString Engine::startScript(const QString &id) {
    if (m_blocked) return QStringLiteral("not while %1 runs").arg(m_blockedBy);
    Script s;
    {
        QMutexLocker l(&m_snapLock);
        s = m_snap->scripts.value(id);
    }
    if (s.id.isEmpty()) return QStringLiteral("the script doesn't exist");
    QString err;
    QMetaObject::invokeMethod(m_scripts, [&] { m_scripts->start(s, &err); }, Qt::BlockingQueuedConnection);
    return err;
}

void Engine::stopScript(const QString &id) {
    QMetaObject::invokeMethod(m_scripts, [this, id] { m_scripts->stop(id); }, Qt::QueuedConnection);
}

void Engine::stopScripts() {
    QMetaObject::invokeMethod(m_scripts, [this] { m_scripts->stopAll(); }, Qt::QueuedConnection);
}

bool Engine::scriptRunning(const QString &id) const { return m_scripts->running(id); }
QStringList Engine::runningScripts() const { return m_scripts->all(); }

QString Engine::hookAddress(const QString &name) const { return m_monitors ? m_monitors->hookAddress(name) : QString(); }

bool Engine::holdToggle() const {
    QMutexLocker l(&m_snapLock);
    return m_snap && m_snap->holdToggle;
}

void Engine::trigger(const QString &id, const QString &trig, bool down, const QString &source, const QVector<Keys::Code> &mods, const Playback *play, const QVariantMap &vars, Keys::Code key) {
    const auto p = program(id);
    if (!p) return;
    Playback pb = play ? *play : p->play;
    if (pb.mode == PlayMode::Hold && holdToggle()) {
        pb.mode = PlayMode::Toggle;
        play = &pb;
    }
    QVector<std::shared_ptr<Run>> mine;
    {
        QMutexLocker l(&m_runLock);
        for (const auto &r : std::as_const(m_runs))
            if (r->prog->macroId == id && !r->finished) mine.append(r);
    }
    if (!down) {
        for (const auto &r : std::as_const(mine)) {
            if (r->triggerId != trig) continue;
            if (pb.mode == PlayMode::Sequence) r->released.set();
            else if (pb.mode == PlayMode::Hold) {
                r->released.set();
                if (!pb.finishPass) r->stop();
            }
        }
        return;
    }
    if (!p->on || m_suspended || m_blocked) return;
    if (!p->devices.ready(m_devices.list())) return;
    if (!mine.isEmpty()) {
        if (pb.mode == PlayMode::Toggle) {
            for (const auto &r : std::as_const(mine)) {
                if (pb.finishPass) r->released.set();
                else r->stop();
            }
            return;
        }
        switch (pb.again) {
        case Again::Ignore: return;
        case Again::Stop:
            for (const auto &r : std::as_const(mine)) r->stop();
            return;
        case Again::Restart:
            for (const auto &r : std::as_const(mine)) r->stop();
            break;
        case Again::Queue: {
            QMutexLocker l(&m_runLock);
            if (m_queued[id] < 50) ++m_queued[id];
            return;
        }
        case Again::Parallel: break;
        }
    }
    Opts o;
    o.source = source;
    o.triggerId = trig;
    o.play = play;
    o.vars = vars;
    o.key = key;
    if (pb.releaseMods) o.releaseFirst = mods;
    startMacro(id, o);
}

void Engine::stopRun(quint64 id) {
    if (const auto r = run(id)) r->stop();
}

void Engine::stopMacro(const QString &id) {
    QMutexLocker l(&m_runLock);
    m_queued.remove(id);
    for (const auto &r : std::as_const(m_runs))
        if (r->prog->macroId == id) r->stop();
}

void Engine::stopAll() {
    QMutexLocker l(&m_runLock);
    m_queued.clear();
    for (const auto &r : std::as_const(m_runs)) r->stop();
    Win::hush();
    stopScripts();
}

std::shared_ptr<Run> Engine::run(quint64 id) const {
    QMutexLocker l(&m_runLock);
    return m_runs.value(id);
}

QVector<RunInfo> Engine::runs() const {
    QVector<RunInfo> v;
    QMutexLocker l(&m_runLock);
    for (const auto &r : m_runs) v.append({r->id, r->prog->macroId, r->prog->name, r->source, r->elapsedUs() / 1000, r->paused()});
    std::sort(v.begin(), v.end(), [](const RunInfo &a, const RunInfo &b) { return a.id < b.id; });
    return v;
}

bool Engine::macroRunning(const QString &id) const {
    QMutexLocker l(&m_runLock);
    for (const auto &r : m_runs)
        if (r->prog->macroId == id && !r->finished) return true;
    return false;
}

// ---------------------------------------------------------------------------------------------------- host
bool Engine::global(const QString &name, QVariant *v) {
    QMutexLocker l(&m_globalLock);
    const auto it = m_globals.constFind(name);
    if (it == m_globals.constEnd()) return false;
    *v = *it;
    return true;
}

void Engine::setGlobal(const QString &name, const QVariant &v) {
    {
        QMutexLocker l(&m_globalLock);
        m_globals.insert(name, v);
    }
    QMetaObject::invokeMethod(this, [this, name, v] {
        m_lib->globals[name] = ExprLib::toJson(v);
        m_lib->save();
    }, Qt::QueuedConnection);
}

QVariantMap Engine::globals() const {
    QMutexLocker l(&m_globalLock);
    return m_globals;
}

void Engine::deleteGlobal(const QString &name) {
    {
        QMutexLocker l(&m_globalLock);
        m_globals.remove(name);
    }
    m_lib->globals.remove(name);
    m_lib->save();
}

QVariant Engine::ask(const QJsonObject &request, Run &run) {
    auto r = std::make_shared<AskRequest>();
    r->what = request;
    r->what["macro"] = run.prog ? run.prog->name : QString();
    emit asked(r);
    while (!Clock::waitFor(r->done, &run.stopSig, 500))
        if (run.stopped() || m_quit) break;
    if (run.stopped()) {
        r->cancelled = true;
        run.check();
    }
    return r->reply;
}

void Engine::show(const QJsonObject &r) { emit showRequested(r); }

void Engine::log(const QString &level, const QString &said, const Run *run) {
    const QString text = run ? run->mask(said) : said;
    {
        QMutexLocker l(&m_logLock);
        m_log.append({QDateTime::currentDateTime(), level, text, run && run->prog ? run->prog->name : QString()});
        if (m_log.size() > 2000) m_log.remove(0, 500);
    }
    emit logged();
}

QVector<LogLine> Engine::logLines() const {
    QMutexLocker l(&m_logLock);
    return m_log;
}

void Engine::clearLog() {
    {
        QMutexLocker l(&m_logLock);
        m_log.clear();
    }
    emit logged();
}

QVariant Engine::command(const QString &what, const QJsonObject &a, Run *run) {
    if (what == QLatin1String("profileName") || what == QLatin1String("profileId") || what == QLatin1String("layerName")) {
        QMutexLocker l(&m_snapLock);
        if (what == QLatin1String("profileId")) return m_snap->profileId;
        if (what == QLatin1String("profileName")) return m_snap->profileName;
        return m_snap->layerNames.value(m_hook.layer());
    }
    if (what == QLatin1String("dataDir")) return m_lib->dir();
    if (what == QLatin1String("script")) {
        QMutexLocker l(&m_snapLock);
        const Script s = m_snap->scripts.value(a["id"].toString());
        return s.id.isEmpty() ? QVariant(QJsonObject()) : QVariant(s.toJson());
    }
    if (what == QLatin1String("scriptHost")) {
        const QString id = a["id"].toString(), to = a["to"].toString();
        if (to == QLatin1String("stop") || (to == QLatin1String("toggle") && scriptRunning(id))) stopScript(id);
        else return startScript(id);
        return QString();
    }
    if (what == QLatin1String("picture")) {
        const QString dir = m_history->pictures();
        QDir().mkpath(dir);
        const QString f = QDir::toNativeSeparators(dir + QDateTime::currentDateTime().toString(QStringLiteral("/yyyyMMdd-HHmmss-zzz'.png'")));
        QDir d(dir);  // the last hundred
        QStringList old = d.entryList({QStringLiteral("*.png")}, QDir::Files, QDir::Name);
        while (old.size() > 100) d.remove(old.takeFirst());
        return Screen::grab(Screen::desktop()).save(f) ? f : QString();
    }
    if (what == QLatin1String("device")) return m_devices.connected(a["id"].toString());
    if (what == QLatin1String("start")) {
        Opts o;
        o.source = run && run->prog ? run->prog->name : QString();
        startMacro(a["macro"].toString(), o);
    } else if (what == QLatin1String("stop")) {
        if (a["what"].toString() == QLatin1String("one")) stopMacro(a["macro"].toString());
        else {
            QMutexLocker l(&m_runLock);
            for (const auto &r : std::as_const(m_runs))
                if (r.get() != run || a["what"].toString() == QLatin1String("all")) r->stop();
        }
    } else if (what == QLatin1String("profile")) {
        QMetaObject::invokeMethod(this, [this, id = a["profile"].toString()] { forceProfile(id); }, Qt::QueuedConnection);
    } else if (what == QLatin1String("layer")) {
        const int l = a["layer"].toInt();
        const QString how = a["how"].toString();
        if (how == QLatin1String("once")) m_hook.setOneShot(l);
        else m_hook.setLayer(how == QLatin1String("toggle") && m_hook.layer() == l ? 0 : l);
        emit stateChanged();
    } else if (what == QLatin1String("enable")) {
        emit wantMacroOn(a["macro"].toString(), a["to"].toString());
    } else if (what == QLatin1String("hotkeys")) {
        const QString to = a["to"].toString();
        const bool off = to == QLatin1String("toggle") ? !m_suspended : to == QLatin1String("off");
        QMetaObject::invokeMethod(this, [this, off] { setSuspended(off); }, Qt::QueuedConnection);
    }
    return {};
}

// ---------------------------------------------------------------------------------------------- dispatcher
void Engine::dispatch() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    while (!m_quit) {
        const qint64 due = nextDue();
        if (due < 0) Clock::waitFor(m_hook.ready(), nullptr, -1);
        else Clock::waitUntil(due, &m_hook.ready());
        {
            QMutexLocker l(&m_snapLock);
            if (m_lastSnap != m_snap) {
                // keys that are held now belong to the one before
                if (m_lastSnap) m_oldSnaps.append(m_lastSnap);
                if (m_oldSnaps.size() > 40) m_oldSnaps.removeFirst();
                m_lastSnap = m_snap;
                m_corner = -1;
                m_cornerDue = 0;
            }
        }
        timers(Clock::us());
        HookEvent e;
        while (m_hook.take(e)) {
            if (m_quit) return;
            timers(e.us);
            handle(e);
        }
    }
}

qint64 Engine::nextDue() const {
    qint64 d = -1;
    auto min = [&](qint64 x) {
        if (x > 0 && (d < 0 || x < d)) d = x;
    };
    for (const Gesture &g : m_gestures) min(g.due);
    for (const Turbo &t : m_turbos) min(t.next);
    for (const Slow &s : m_slow) min(s.due);
    for (const Multi &m : m_multis) min(m.due);
    min(m_cornerDue);
    return d;
}

void Engine::timers(qint64 now) {
    for (int i = 0; i < m_slow.size();) {
        if (now < m_slow[i].due) {
            ++i;
            continue;
        }
        HookEvent e = m_slow.takeAt(i).e;  // held long enough
        e.us = now;
        hot(e.index, true, e);
    }
    for (auto it = m_gestures.begin(); it != m_gestures.end(); ++it) {
        Gesture &g = it.value();
        if (!g.due || now < g.due) continue;
        g.due = 0;
        const QString &k = g.ref.gesture;
        if (k == QLatin1String("long") && g.isDown) {
            g.fired = true;
            fire(g.ref, true, g.ref.combo.modCodes());
        } else if (k == QLatin1String("single") && g.count == 1) {
            fire(g.ref, true, {});
            if (!g.isDown) fire(g.ref, false, {});
            g.fired = g.isDown;
            g.count = 0;
        } else g.count = 0;
    }
    for (Turbo &t : m_turbos) {
        if (now < t.next) continue;
        t.isDown = !t.isDown;
        pressCombo(t.combo, t.isDown);
        const GameLimit g = gameLimit();
        t.next = qMax(t.next + qMax<qint64>(t.every, t.isDown ? g.hold : g.gap), now);
    }
    for (auto it = m_multis.begin(); it != m_multis.end();) {
        Multi &m = it.value();
        if (!m.due || now < m.due) {
            ++it;
            continue;
        }
        m.due = 0;
        if (m.state == 1) {  // still down: it's a hold
            m.state = 2;
            m.active = Function::fromJson(m.f.p.value("hold").toObject());
            execFunction(m.active, it.key(), true, false);
            ++it;
        } else if (m.state == 3) {  // no second tap came
            const Function f = Function::fromJson(m.f.p.value("tap").toObject());
            const Keys::Code key = it.key();
            it = m_multis.erase(it);
            execFunction(f, key, true, false);
            execFunction(f, key, false, false);
        } else ++it;
    }
    if (m_cornerDue && now >= m_cornerDue) {
        m_cornerDue = 0;
        static const char *names[] = {"tl", "tr", "bl", "br"};
        if (m_corner >= 0) {
            const QString w = QLatin1String(names[m_corner]);
            QMetaObject::invokeMethod(this, [this, w] { m_monitors->corner(w); }, Qt::QueuedConnection);
        }
    }
}

void Engine::handle(const HookEvent &e) {
    switch (e.type) {
    case HookEvent::Capture:
        // Kept keys don't reach the hotkeys. The testers keep every key until they're stopped, and look at them as well:
        // then the emergency stop still works. Choosing one key by pressing it doesn't look, so the stop's own keys can be chosen.
        if (e.down && !e.repeat && m_watched) {
            Keys::Combo stop;
            {
                QMutexLocker l(&m_lightLock);
                stop = m_panicCombo;
            }
            if (stop.valid() && !stop.hold && stop.code == e.code && stop.mods == e.mods) {
                panic();
                return;
            }
        }
        emit captured(e.code, e.mods, e.down);
        return;
    case HookEvent::Hot:
        if (const auto snap = snapFor(e.gen); snap && snap->slowUs > 0 && !Keys::isWheel(e.code) && e.index >= 0 && e.index < snap->hots.size() && snap->hots[e.index].kind == HotRef::Macro) {
            if (e.down) {
                m_slow.append({e, e.us + snap->slowUs});
                m_buffer.clear();
                return;
            }
            bool early = false;
            for (int i = int(m_slow.size()) - 1; i >= 0; --i)
                if (m_slow[i].e.index == e.index && m_slow[i].e.gen == e.gen) {
                    m_slow.removeAt(i);
                    early = true;
                }
            if (early) return;
        }
        hot(e.index, e.down, e);
        m_buffer.clear();
        return;
    case HookEvent::Bind: {
        if (e.down && !e.repeat) {
            const auto snap = snapFor(e.gen);
            if (!snap || e.index < 0 || e.index >= snap->layers.size()) return;
            const Function f = snap->layers[e.index].value(e.code);
            m_activeBind.insert(e.code, f);
            execFunction(f, e.code, true, false);
        } else if (e.down) execFunction(m_activeBind.value(e.code), e.code, true, true);
        else execFunction(m_activeBind.take(e.code), e.code, false, false);
        return;
    }
    case HookEvent::Seen:
        emit watched(e);
        return;
    case HookEvent::From:
        emit rawEvent(e);
        emit watched(e);
        return;
    case HookEvent::Key:
        emit rawEvent(e);
        if (m_hook.resting()) return;
        if (e.down && !e.repeat) {
            for (Seq &q : m_lastSnap->seqs) {
                if (Keys::modOf(e.code)) continue;  // only whole combinations count
                if (!q.from.isEmpty() && !m_hook.fits(e.dev, q.from)) {
                    q.at = 0;  // another keyboard
                    continue;
                }
                if (q.at && e.us - q.last > q.ms * 1000ll) q.at = 0;
                auto same = [&](int k) { return q.keys[k].code == e.code && q.keys[k].mods == e.mods; };
                if (same(q.at)) ++q.at;
                else q.at = same(0) ? 1 : 0;
                q.last = e.us;
                if (q.at == q.keys.size()) {
                    q.at = 0;
                    trigger(q.macroId, q.triggerId, true, QStringLiteral("keys in a row"), q.keys.last().modCodes());
                    trigger(q.macroId, q.triggerId, false, {}, {});
                }
            }
        }
        if (e.down) typedKey(e);
        return;
    case HookEvent::Move: {
        emit rawEvent(e);
        const QRect d = Screen::desktop();
        const bool l = e.x <= d.left(), r = e.x >= d.right(), t = e.y <= d.top(), b = e.y >= d.bottom();
        const int c = t && l ? 0 : t && r ? 1 : b && l ? 2 : b && r ? 3 : -1;
        if (c != m_corner) {
            m_corner = c;
            m_cornerDue = c >= 0 ? e.us + 1 : 0;
        }
        return;
    }
    case HookEvent::Raw:
        emit rawEvent(e);
        return;
    case HookEvent::Gesture:
        gesture(e);
        return;
    case HookEvent::Flush:
        flush();
        return;
    case HookEvent::Panic:
        panic();
        return;
    default: return;
    }
}

// On the dispatcher thread: the line, and at its end the gesture it is.
void Engine::gesture(const HookEvent &e) {
    const QPoint at(e.x, e.y);
    if (e.index == 0) {
        m_gesture = {QPointF(at)};
        m_gestureShown = at;
        emit gestureDrawn(0, at, {}, {});
        return;
    }
    if (m_gesture.isEmpty()) return;
    if (e.index == 1) {
        m_gesture.append(QPointF(at));
        if ((at - m_gestureShown).manhattanLength() >= 2) {  // a mouse reports a thousand times a second; a few pixels are enough to draw
            m_gestureShown = at;
            emit gestureDrawn(1, at, {}, {});
        }
        return;
    }
    if (e.index == 3) {
        m_gesture.clear();
        emit gestureDrawn(3, at, {}, {});
        return;
    }
    m_gesture.append(QPointF(at));
    const QVector<QPointF> line = m_gesture;
    m_gesture.clear();
    if (!m_lastSnap) return;
    const double scale = qMax(1.0, double(GetDpiForSystem()) / 96);
    for (const Snapshot::Gestured &g : std::as_const(m_lastSnap->gestures)) {
        if (g.button != e.code || !::Gesture::fits(g.want, line, 24 * scale)) continue;
        const QString shape = ::Gesture::arrows(g.want);
        const auto p = m_lastSnap->programs.value(g.macroId);
        emit gestureDrawn(2, at, shape, p ? p->name : QString());
        if (m_suspended) return;
        trigger(g.macroId, g.triggerId, true, QStringLiteral("gesture %1").arg(shape), {});
        trigger(g.macroId, g.triggerId, false, {}, {});
        return;
    }
    emit gestureDrawn(2, at, ::Gesture::arrows(::Gesture::strokes(line, true, 24 * scale)), {});
}

std::shared_ptr<Engine::Snapshot> Engine::snapFor(int gen) const {
    if (m_lastSnap && m_lastSnap->gen == gen) return m_lastSnap;
    for (const auto &s : m_oldSnaps)
        if (s->gen == gen) return s;
    QMutexLocker l(&m_snapLock);
    return m_snap->gen == gen ? m_snap : nullptr;
}

bool Engine::keyDown(Keys::Code c) {
    if (Keys::kind(c) == Keys::Pad) return m_padDown.load() & padBit(c);
    if (Keys::kind(c) == Keys::Mouse && !m_hook.seesMouse()) {  // its hook is only there when a trigger needs it
        static const int vk[] = {0, VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2};
        return Keys::vk(c) < 6 && (GetAsyncKeyState(vk[Keys::vk(c)]) & 0x8000);
    }
    return m_hook.isDown(c);
}

void Engine::hot(int i, bool down, const HookEvent &e) {
    const auto snap = snapFor(e.gen);
    if (!snap || i < 0 || i >= snap->hots.size()) return;
    const HotRef &r = snap->hots[i];
    if (r.kind != HotRef::Macro) {
        if (!down) return;
        switch (r.kind) {
        case HotRef::Panic:
            panic();
            break;
        case HotRef::Fail:
            if (anythingRuns()) panic();
            break;
        case HotRef::Suspend:
            QMetaObject::invokeMethod(this, [this] {
                setSuspended(!m_suspended);
                emit showRequested({{"kind", "osd"}, {"text", m_suspended ? "Hotkeys off" : "Hotkeys on"}, {"ms", 1200}});
            }, Qt::QueuedConnection);
            break;
        case HotRef::Record: emit recordHotkey(); break;
        case HotRef::Quick: emit quickRunHotkey(); break;
        case HotRef::Scan: emit scanHotkey(); break;
        default: break;
        }
        return;
    }
    Gesture &g = m_gestures[r.triggerId];
    g.ref = r;
    const QVector<Keys::Code> mods = [&] {
        QVector<Keys::Code> v;
        for (const int vk : {VK_LCONTROL, VK_RCONTROL, VK_LSHIFT, VK_RSHIFT, VK_LMENU, VK_RMENU, VK_LWIN, VK_RWIN}) {
            const Keys::Code c = Keys::make(0, quint32(vk));
            if (e.mods & Keys::modOf(c)) v.append(c);
        }
        return v;
    }();
    const QString &k = r.gesture;
    g.isDown = down;
    if (k == QLatin1String("press") || k.isEmpty()) fire(r, down, mods);
    else if (k == QLatin1String("release")) {
        if (!down) {
            fire(r, true, mods);
            fire(r, false, {});
        }
    } else if (k == QLatin1String("tap")) {
        if (down) g.downAt = e.us;
        else if (e.us - g.downAt <= r.ms * 1000ll) {
            fire(r, true, mods);
            fire(r, false, {});
        }
    } else if (k == QLatin1String("long")) {
        if (down) {
            g.fired = false;
            g.due = e.us + r.ms * 1000ll;
        } else {
            g.due = 0;
            if (g.fired) fire(r, false, {});
        }
    } else {  // single, double, triple
        const int need = k == QLatin1String("triple") ? 3 : k == QLatin1String("double") ? 2 : 1;
        if (down) {
            ++g.count;
            if (need == 1) g.due = g.count == 1 ? e.us + r.ms * 1000ll : 0;
            else {
                g.due = e.us + r.ms * 1000ll;
                if (g.count == need) {
                    g.count = 0;
                    g.due = 0;
                    g.fired = true;
                    fire(r, true, mods);
                }
            }
            if (need == 1 && g.count > 1) g.due = e.us + r.ms * 1000ll, g.count = 2;  // until it is quiet again
        } else if (g.fired) {
            g.fired = false;
            fire(r, false, {});
        }
    }
}

void Engine::fire(const HotRef &r, bool down, const QVector<Keys::Code> &mods) {
    trigger(r.macroId, r.triggerId, down, r.combo.toString(), mods, nullptr, {}, r.combo.code);
}

void Engine::padEvent(Keys::Code c, bool down, int dev) {
    QVector<int> v;
    {
        QMutexLocker l(&m_snapLock);
        for (const int i : m_snap->pads.value(c)) {
            const QStringList &from = m_snap->hots[i].from;
            if (from.isEmpty() || m_hook.fits(dev, from)) v.append(i);
        }
    }
    if (v.isEmpty()) return;
    HookEvent e{HookEvent::Hot};
    e.code = c;
    e.down = down;
    e.us = Clock::us();
    {
        QMutexLocker l(&m_snapLock);
        e.gen = m_snap->gen;
    }
    if ((!m_suspended && !m_hook.resting()) || !down)
        for (const int i : std::as_const(v)) {
            e.index = i;
            m_hook.post(e);
        }
}

// ------------------------------------------------------------------------------------------------ bindings
void Engine::pressCombo(const Keys::Combo &c, bool down) {
    if (!c.valid()) return;
    const auto mods = c.modCodes();
    if (Keys::isWheel(c.code)) {
        if (!down) return;
        for (const Keys::Code m : mods) m_out->key(m, true);
        m_out->button(c.code, true);
        for (const Keys::Code m : mods) m_out->key(m, false);
        return;
    }
    if (down)
        for (const Keys::Code m : mods) m_out->key(m, true);
    m_out->press(c.code, down);
    if (!down)
        for (const Keys::Code m : mods) m_out->key(m, false);
}

void Engine::execFunction(const Function &f, Keys::Code key, bool down, bool repeat) {
    const QString &k = f.kind;
    if (k.isEmpty() || k == QLatin1String("disable")) return;
    auto turbo = [&](const Keys::Combo &c) {
        const double rate = f.p.value("turbo").toDouble();
        if (rate <= 0) return false;
        bool start = down;
        if (m_lastSnap && m_lastSnap->holdToggle) {  // one press starts it, the next one stops it
            if (!down || repeat) return true;
            for (const Turbo &t : std::as_const(m_turbos)) start &= t.key != key;
        }
        if (start) {
            if (repeat) return true;
            const qint64 half = qint64(500000 / qMin(rate, 1000.0));
            pressCombo(c, true);
            m_turbos.append({key, c, false, half, Clock::us() + half, true});
        } else {
            for (int i = int(m_turbos.size()) - 1; i >= 0; --i)
                if (m_turbos[i].key == key) {
                    if (m_turbos[i].isDown) pressCombo(m_turbos[i].combo, false);
                    m_turbos.removeAt(i);
                }
        }
        return true;
    };
    if (k == QLatin1String("key") || k == QLatin1String("media")) {
        const Keys::Combo c = Keys::Combo::parse(f.p[k == QLatin1String("key") ? "keys" : "key"].toString());
        if (turbo(c)) return;
        if (repeat) {  // a held key repeats, like the real one would
            if (c.valid() && Keys::kind(c.code) == Keys::Keyboard && !Keys::modOf(c.code)) m_out->key(c.code, true);
        } else pressCombo(c, down);
    } else if (k == QLatin1String("mouse")) {
        const QString b = f.p.value("button").toString();
        if (b == QLatin1String("double")) {
            if (down && !repeat)
                for (int i = 0; i < 2; ++i) {
                    m_out->button(Keys::mouse(Keys::LButton), true);
                    m_out->button(Keys::mouse(Keys::LButton), false);
                }
            return;
        }
        const Keys::Combo c = Keys::Combo::parse(b);
        if (turbo(c)) return;
        if (!repeat || Keys::isWheel(c.code)) pressCombo(c, down);
    } else if (repeat) {
        return;
    } else if (k == QLatin1String("windows")) {
        if (down) {
            const Keys::Combo c = Keys::Combo::parse(f.p.value("keys").toString());
            pressCombo(c, true);
            pressCombo(c, false);
        }
    } else if (k == QLatin1String("macro")) {
        const QString id = f.p.value("macro").toString(), mode = f.p.value("mode").toString();
        const auto p = program(id);
        if (!p) return;
        Playback pb = p->play;
        if (!mode.isEmpty()) {
            pb.mode = mode == QLatin1String("count") ? PlayMode::Count : mode == QLatin1String("hold") ? PlayMode::Hold : mode == QLatin1String("toggle") ? PlayMode::Toggle : PlayMode::Once;
            pb.count = qMax(1, f.p.value("count").toInt(2));
        }
        trigger(id, QStringLiteral("bind:") + Keys::name(key), down, Keys::name(key), {}, mode.isEmpty() ? nullptr : &pb, {}, key);
    } else if (k == QLatin1String("text")) {
        if (!down) return;
        Macro m;
        m.name = QStringLiteral("Text");
        Action a(QStringLiteral("text.type"), {{"text", f.p["text"]}, {"how", f.p.value("paste").toBool() ? "paste" : "type"}});
        m.actions = {a};
        Opts o;
        o.source = Keys::name(key);
        startProgram(std::make_shared<Program>(Program::compile(m)), o);
    } else if (k == QLatin1String("launch")) {
        if (!down) return;
        Macro m;
        m.name = QStringLiteral("Open");
        m.actions = {Action(QStringLiteral("run.open"), {{"path", f.p["path"]}, {"args", f.p["args"]}})};
        Opts o;
        o.source = Keys::name(key);
        startProgram(std::make_shared<Program>(Program::compile(m)), o);
    } else if (k == QLatin1String("layer")) {
        const int l = qMax(0, f.p.value("layer").toVariant().toInt());
        const QString how = f.p.value("how").toString();
        if (how == QLatin1String("toggle") || (how != QLatin1String("once") && m_lastSnap && m_lastSnap->holdToggle)) {
            if (down) m_hook.setLayer(m_hook.layer() == l ? 0 : l);
        } else if (how == QLatin1String("once")) {
            if (down) m_hook.setOneShot(l);
        } else if (down) {
            m_layerBefore.insert(key, m_hook.layer());
            m_hook.setLayer(l);
        } else m_hook.setLayer(m_layerBefore.take(key));
        emit stateChanged();
    } else if (k == QLatin1String("profile")) {
        if (!down) return;
        const QString how = f.p.value("how").toString(), id = f.p.value("profile").toString();
        QMetaObject::invokeMethod(this, [this, how, id] {
            if (how == QLatin1String("next")) stepProfile(1);
            else if (how == QLatin1String("prev")) stepProfile(-1);
            else forceProfile(how == QLatin1String("auto") ? QString() : id);
            emit showRequested({{"kind", "osd"}, {"text", QStringLiteral("Profile: %1").arg(profileName())}, {"ms", 1200}});
        }, Qt::QueuedConnection);
    } else if (k == QLatin1String("multi")) {
        if (down) {
            Multi &m = m_multis[key];
            m.f = f;
            runMulti(key, m, true);
        } else if (m_multis.contains(key)) runMulti(key, m_multis[key], false);
    }
}

// Tap, hold and double tap on one key.
void Engine::runMulti(Keys::Code key, Multi &m, bool down) {
    const qint64 ms = qint64(qMax(50, m.f.p.value("ms").toInt(200)) * 1000ll * (m_lastSnap ? m_lastSnap->times : 1)), now = Clock::us();
    const bool hasDouble = !m.f.p.value("double").toObject()["kind"].toString().isEmpty();
    const bool hasHold = !m.f.p.value("hold").toObject()["kind"].toString().isEmpty();
    if (down) {
        if (m.state == 3) {
            m.state = 4;
            m.due = 0;
            m.active = Function::fromJson(m.f.p.value("double").toObject());
            execFunction(m.active, key, true, false);
            return;
        }
        m.state = 1;
        m.due = hasHold ? now + ms : 0;
        return;
    }
    const int was = m.state;
    if (was == 2 || was == 4) {
        const Function f = m.active;
        m_multis.remove(key);
        execFunction(f, key, false, false);
    } else if (was == 1) {
        if (hasDouble) {
            m.state = 3;
            m.due = now + ms;
        } else {
            const Function f = Function::fromJson(m.f.p.value("tap").toObject());
            m_multis.remove(key);
            execFunction(f, key, true, false);
            execFunction(f, key, false, false);
        }
    }
}

// ------------------------------------------------------------------------------------------- text expansion
QString Engine::charOf(const HookEvent &e) {
    BYTE st[256] = {};
    if (e.mods & Keys::Shift) st[VK_SHIFT] = 0x80;
    if (e.mods & Keys::Ctrl) st[VK_CONTROL] = 0x80;
    if (e.mods & Keys::Alt) st[VK_MENU] = 0x80;
    if ((e.mods & Keys::Alt) && (GetAsyncKeyState(VK_RMENU) & 0x8000)) st[VK_CONTROL] = 0x80;  // AltGr
    if (e.caps) st[VK_CAPITAL] = 1;
    const HKL hkl = GetKeyboardLayout(GetWindowThreadProcessId(GetForegroundWindow(), nullptr));
    wchar_t buf[8];
    // 4: don't touch the keyboard's state, so that dead keys keep working
    const int n = ToUnicodeEx(Keys::vk(e.code), e.scan & 0xff, st, buf, 8, 4, hkl);
    return n > 0 ? QString::fromWCharArray(buf, n) : QString();
}

void Engine::typedKey(const HookEvent &e) {
    if (m_lastSnap->typed.isEmpty() || Keys::modOf(e.code) || m_suspended) return;
    if (Keys::kind(e.code) != Keys::Keyboard) {  // a click: the cursor may be elsewhere now
        if (!Keys::isWheel(e.code)) m_buffer.clear();
        return;
    }
    m_bufferDev = m_buffer.isEmpty() || m_bufferDev == e.dev ? e.dev : -2;
    switch (Keys::vk(e.code)) {
    case VK_BACK: m_buffer.chop(1); return;
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT: case VK_DELETE: case VK_ESCAPE:
        m_buffer.clear();
        return;
    default: break;
    }
    const bool altgr = (e.mods & Keys::Alt) && (GetAsyncKeyState(VK_RMENU) & 0x8000);
    if ((e.mods & (Keys::Ctrl | Keys::Alt | Keys::Win)) && !altgr) {
        m_buffer.clear();
        return;
    }
    const QString ch = charOf(e);
    if (ch.isEmpty()) return;
    const QString before = m_buffer;
    m_buffer += ch == QLatin1String("\r") ? QStringLiteral("\n") : ch;
    if (m_buffer.size() > 128) m_buffer.remove(0, m_buffer.size() - 128);
    auto wordEnd = [](QChar c) { return !c.isLetterOrNumber() && c != QLatin1Char('_'); };
    const QChar last = m_buffer.back();

    for (const Typed &t : m_lastSnap->typed) {
        if (!t.from.isEmpty() && (m_bufferDev < 0 || !m_hook.fits(m_bufferDev, t.from))) continue;
        const Snippet *sn = t.snippet >= 0 ? &m_lastSnap->snippets[t.snippet] : nullptr;
        if (sn && !sn->apps.isEmpty()) {
            const QString exe = Win::exeOf(Win::active());
            bool ok = false;
            for (const QString &a : sn->apps.split(QLatin1Char(','))) ok |= exe.compare(a.trimmed(), Qt::CaseInsensitive) == 0;
            if (!ok) continue;
        }
        if (sn && sn->regex) {
            QRegularExpression re(QStringLiteral("(?:%1)$").arg(t.text), sn->matchCase ? QRegularExpression::NoPatternOption : QRegularExpression::CaseInsensitiveOption);
            const auto m = re.match(m_buffer);
            if (!m.hasMatch() || m.capturedLength() == 0) continue;
            expand(t, int(m.capturedLength()) - int(ch.size()), m.capturedTexts(), {});
            m_buffer.clear();
            return;
        }
        // immediate: fires with its last letter. Otherwise the key after it has to end the word.
        QString body = m_buffer, ending;
        if (!t.immediate) {
            if (!wordEnd(last)) continue;
            ending = QString(last);
            body = before;
        }
        const Qt::CaseSensitivity cs = sn && sn->matchCase ? Qt::CaseSensitive : Qt::CaseInsensitive;
        if (!body.endsWith(t.text, sn ? cs : Qt::CaseSensitive)) continue;
        const int at = int(body.size() - t.text.size());
        if (!t.inside && at > 0 && !wordEnd(body[at - 1]) && !wordEnd(t.text[0])) continue;
        expand(t, t.immediate ? int(t.text.size()) - int(ch.size()) : int(t.text.size()), {body.mid(at)}, ending);
        m_buffer.clear();
        return;
    }
}

// Replaces what was typed. erase: how many characters are in the program already, not counting the last key.
void Engine::expand(const Typed &t, int erase, const QStringList &groups, const QString &ending) {
    const int typedLen = erase + 1;  // the last key arrives in the program before anything sent from here
    if (t.snippet < 0) {
        if (t.erase) Sleep(10);
        if (t.erase)
            for (int i = 0; i < typedLen; ++i) {
                m_out->key(Keys::make(0, VK_BACK), true);
                m_out->key(Keys::make(0, VK_BACK), false);
            }
        trigger(t.macroId, t.triggerId, true, QStringLiteral("typed text"), {});
        trigger(t.macroId, t.triggerId, false, {}, {});
        return;
    }
    const Snippet sn = m_lastSnap->snippets[t.snippet];
    QString text = sn.text;
    if (!sn.regex && !sn.matchCase && !groups.isEmpty() && !text.contains(QLatin1Char('{'))) {  // BTW → BY THE WAY, Btw → By the way
        const QString &g = groups[0];
        const bool letters = std::any_of(g.begin(), g.end(), [](QChar c) { return c.isLetter(); });
        if (letters && g.size() > 1 && g == g.toUpper() && g != g.toLower()) text = text.toUpper();
        else if (letters && g[0].isUpper() && !text.isEmpty()) text[0] = text[0].toUpper();
    }
    Macro m;
    m.name = QStringLiteral("Snippet %1").arg(sn.abbr);
    Action a(QStringLiteral("eg.snippet"), {{"text", text}, {"erase", typedLen}, {"ending", ending}, {"paste", sn.paste}, {"groups", QJsonArray::fromStringList(groups)}});
    m.actions = {a};
    Opts o;
    o.source = QStringLiteral("typed “%1”").arg(sn.abbr);
    startProgram(std::make_shared<Program>(Program::compile(m)), o);
}
