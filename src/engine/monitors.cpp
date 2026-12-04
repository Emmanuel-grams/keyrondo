#include "engine/monitors.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QScreen>

#include "auto/com.h"
#include "auto/imap.h"
#include "auto/store.h"
#include "auto/table.h"
#include "auto/webhook.h"
#include "engine/engine.h"
#include "engine/midi.h"
#include "engine/screen.h"
#include "engine/voice.h"
#include "engine/winutil.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dbt.h>
#include <objbase.h>
#include <psapi.h>
#include <wtsapi32.h>

static Monitors *g_monitors = nullptr;

Monitors::Monitors(Engine *e) : QObject(e), m_e(e), m_screenLock(new QMutex) {
    m_tick.setInterval(500);
    connect(&m_tick, &QTimer::timeout, this, &Monitors::tick);
    m_scan.setInterval(700);
    connect(&m_scan, &QTimer::timeout, this, &Monitors::scan);
    m_fgTimer.setSingleShot(true);
    m_fgTimer.setInterval(15);
    connect(&m_fgTimer, &QTimer::timeout, this, [this] {
        checkGames();
        m_e->onForeground();
    });
    m_gameTimer.setInterval(1000);
    connect(&m_gameTimer, &QTimer::timeout, this, &Monitors::checkGames);
    // Windows silently drops a hook that was too slow once; a fresh one every minute makes up for it
    m_hookCheck.setInterval(60000);
    connect(&m_hookCheck, &QTimer::timeout, this, [this] {
        if (!m_e->blocked()) m_e->hook().reinstall();
    });
    m_midiRefresh.setSingleShot(true);
    m_midiRefresh.setInterval(600);  // one device sends several messages
    connect(&m_midiRefresh, &QTimer::timeout, this, &Monitors::midiDevicesChanged);
}

Monitors::~Monitors() {
    if (m_midiId) Midi::Hub::get().stop(m_midiId);  // after it, nothing more comes from the controllers
    m_voice.reset();
    m_quit = true;
    if (m_screen.joinable()) m_screen.join();
    if (m_mail.joinable()) m_mail.join();
    if (m_winEvent) UnhookWinEvent(static_cast<HWINEVENTHOOK>(m_winEvent));
    if (m_titleEvent) UnhookWinEvent(static_cast<HWINEVENTHOOK>(m_titleEvent));
    if (g_monitors == this) g_monitors = nullptr;
    if (qApp) qApp->removeNativeEventFilter(this);
    delete m_screenLock;
}

// Only the list of process names is read; no process is opened.
void Monitors::checkGames() {
    const Library *lib = m_e->library();
    if (!m_started || !lib->blockGames()) {
        m_pids.clear();
        m_e->setBlockedBy({});
        return;
    }
    DWORD pids[4096], n = 0;
    if (!K32EnumProcesses(pids, sizeof pids, &n)) return;
    const QByteArray now(reinterpret_cast<const char *>(pids), qsizetype(n));
    if (now == m_pids) return;  // nothing has started or ended
    m_pids = now;
    QSet<QString> running;
    for (const QString &p : Win::processes()) running.insert(p.toLower());
    m_e->setBlockedBy(Engine::blockingGame(lib->games(), running));
}

void Monitors::start() {
    m_devices = m_e->devices().list();
    if (m_started) return;
    m_started = true;
    checkGames();
    g_monitors = this;
    qApp->installNativeEventFilter(this);
    const auto cb = [](HWINEVENTHOOK, DWORD ev, HWND h, LONG obj, LONG child, DWORD, DWORD) -> void {
        if (!g_monitors || obj != OBJID_WINDOW || child != CHILDID_SELF) return;
        if (ev == EVENT_OBJECT_NAMECHANGE && h != GetForegroundWindow()) return;
        if (!g_monitors->m_fgTimer.isActive()) g_monitors->m_fgTimer.start();
    };
    m_winEvent = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, cb, 0, 0, WINEVENT_OUTOFCONTEXT);
    m_titleEvent = SetWinEventHook(EVENT_OBJECT_NAMECHANGE, EVENT_OBJECT_NAMECHANGE, nullptr, cb, 0, 0, WINEVENT_OUTOFCONTEXT);
    m_hookCheck.start();
    m_plugged = Win::pluggedIn();
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, [this] {
        const quint32 n = Win::clipSerial();
        if (n == m_clip) return;
        m_clip = n;
        for (const Item &i : std::as_const(m_items)) {
            if (i.t.kind != QLatin1String("clip")) continue;
            const QString want = i.t.p.value("match").toString(), text = Win::clipText();
            bool ok = want.isEmpty();
            if (!ok && want.startsWith(QLatin1String("re:"))) ok = QRegularExpression(want.mid(3), QRegularExpression::CaseInsensitiveOption).match(text).hasMatch();
            else if (!ok) ok = text.contains(want, Qt::CaseInsensitive);
            if (ok) fire(i, {{QStringLiteral("text"), text}});
        }
    });
    auto display = [this] {
        for (const Item &i : std::as_const(m_items))
            if (i.t.kind == QLatin1String("display")) fire(i);
    };
    connect(qGuiApp, &QGuiApplication::screenAdded, this, display);
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, display);
    connect(qGuiApp, &QGuiApplication::primaryScreenChanged, this, display);
    for (const Item &i : std::as_const(m_items))
        if (i.t.kind == QLatin1String("start")) QTimer::singleShot(int(qMax(0.0, i.t.p.value("s").toDouble()) * 1000) + 500, this, [this, i] { fire(i); });
    rebuild();
}

QDateTime Monitors::nextTime(const QJsonObject &p, const QDateTime &after) {
    const QTime t = QTime::fromString(p.value("at").toString().trimmed(), QStringLiteral("H:mm"));
    if (!t.isValid()) return {};
    static const char *names[] = {"mon", "tue", "wed", "thu", "fri", "sat", "sun"};
    const QString days = p.value("days").toString().toLower();
    for (int d = 0; d < 8; ++d) {
        const QDateTime c(after.date().addDays(d), t);
        if (c > after && (days.trimmed().isEmpty() || days.contains(QLatin1String(names[c.date().dayOfWeek() - 1])))) return c;
    }
    return {};
}

QDateTime Monitors::nextSchedule(const QJsonObject &p, const QDateTime &after) {
    QVector<QTime> times;
    for (const QString &s : p.value("at").toString().split(QRegularExpression(QStringLiteral("[,;]")), Qt::SkipEmptyParts))
        if (const QTime t = QTime::fromString(s.trimmed(), QStringLiteral("H:mm")); t.isValid()) times.append(t);
    std::sort(times.begin(), times.end());
    if (times.isEmpty()) return {};
    const QString w = p.value("when").toString();
    const auto is = [&](const QDate &d) {
        const int last = d.daysInMonth();
        if (w == QLatin1String("workdays")) return Dates::workday(d);
        if (w == QLatin1String("week")) {
            const int n = qBound(1, p.value("n").toVariant().toInt(), 52);
            return d.dayOfWeek() == p.value("day").toString().toInt() && (QDate(2024, 1, 1).daysTo(d) / 7) % n == 0;
        }
        if (w == QLatin1String("month")) return d.day() == qMin(last, qBound(1, p.value("dom").toVariant().toInt(), 31));
        if (w == QLatin1String("last")) return d.day() == last;
        if (w == QLatin1String("quarter")) return d.day() == 1 && d.month() % 3 == 1;
        if (w == QLatin1String("firstwork")) {
            QDate x(d.year(), d.month(), 1);
            while (!Dates::workday(x)) x = x.addDays(1);
            return d == x;
        }
        if (w == QLatin1String("lastwork")) {
            QDate x(d.year(), d.month(), last);
            while (!Dates::workday(x)) x = x.addDays(-1);
            return d == x;
        }
        return false;
    };
    for (int k = 0; k < 800; ++k) {
        const QDate d = after.date().addDays(k);
        if (!is(d)) continue;
        for (const QTime &t : std::as_const(times))
            if (const QDateTime c(d, t); c > after) return c;
    }
    return {};
}

// When a schedule was last looked after: what came due while the PC was off is made up for.
void Monitors::remember(const Item &i, const QDateTime &at) {
    QJsonObject all = m_e->library()->settings.value(QStringLiteral("schedules")).toObject();
    all[i.t.id] = QJsonObject{{"at", at.toString(Qt::ISODate)}, {"p", i.t.p}};
    if (all.size() > 500) all = {};
    m_e->library()->settings[QStringLiteral("schedules")] = all;
    QMetaObject::invokeMethod(m_e->library(), [lib = m_e->library()] { lib->save(); }, Qt::QueuedConnection);
}

static qint64 everyMs(const QJsonObject &p) {
    const double n = p.value("n").toVariant().toDouble();
    const QString u = p.value("unit").toString();
    return qMax<qint64>(100, qint64(n * (u == QLatin1String("h") ? 3600000 : u == QLatin1String("m") ? 60000 : 1000)));
}

void Monitors::rebuild() {
    QHash<QString, Item> old;
    for (const Item &i : std::as_const(m_items)) old.insert(i.t.id, i);
    m_items.clear();
    QVector<Item> screen, mails, voices;
    bool time = false, scanIt = false, hooks = false, midis = false;
    QStringList watch;
    const QDateTime now = QDateTime::currentDateTime();
    const QString active = m_e->profileId();
    for (const Macro &m : std::as_const(m_e->library()->macros)) {
        if (!m.on || (!m.profiles.isEmpty() && !m.profiles.contains(active))) continue;
        for (const Trigger &t : m.triggers) {
            if (!t.on) continue;
            Item i;
            i.macroId = m.id;
            i.t = t;
            const Item o = old.value(t.id);
            const bool same = o.t.id == t.id && o.t.kind == t.kind && o.t.p == t.p;
            const QString &k = t.kind;
            if (same) i = o, i.macroId = m.id;
            if (k == QLatin1String("pad") || k == QLatin1String("hotkey") || k == QLatin1String("sequence") || k == QLatin1String("typed")) continue;
            else if (k == QLatin1String("time")) {
                time = true;
                if (!same) i.due = nextTime(t.p, now);
            } else if (k == QLatin1String("schedule")) {
                time = true;
                if (!same) {
                    const QJsonObject o2 = m_e->library()->settings.value(QStringLiteral("schedules")).toObject().value(t.id).toObject();
                    const QDateTime last = QDateTime::fromString(o2["at"].toString(), Qt::ISODate);
                    const bool known = last.isValid() && last <= now && o2["p"].toObject() == t.p;
                    i.due = nextSchedule(t.p, known && t.p.value("late").toBool(true) ? last : now);
                    if (!known && m_started) remember(i, now);
                }
            } else if (k == QLatin1String("hook")) hooks = true;
            else if (k == QLatin1String("mail") || k == QLatin1String("imap")) mails.append(i);
            else if (k == QLatin1String("after")) continue;  // the engine does that
            else if (k == QLatin1String("every")) {
                time = true;
                if (!same) i.due = now.addMSecs(everyMs(t.p));
            } else if (k == QLatin1String("date")) {
                time = true;
                if (!same) {
                    i.due = QDateTime::fromString(t.p.value("at").toString().trimmed(), QStringLiteral("yyyy-MM-dd H:mm"));
                    if (i.due <= now) i.due = {};
                }
            } else if (k == QLatin1String("idle") || k == QLatin1String("power")) time = true;
            else if (k == QLatin1String("app") || k == QLatin1String("window")) scanIt = true;
            else if (k == QLatin1String("file")) {
                watch << t.p.value("path").toString();
                if (!same) i.files = listing(i);
            } else if (k == QLatin1String("pixel") || k == QLatin1String("image")) screen.append(i);
            else if (k == QLatin1String("voice")) voices.append(i);
            else if (k == QLatin1String("midi")) midis = true;
            m_items.append(i);
        }
    }
    m_phrases.clear();  // what can be heard, also before anything listens (tests)
    for (const Item &i : std::as_const(voices))
        for (const QString &l : i.t.p.value("say").toString().split(QLatin1Char('\n'), Qt::SkipEmptyParts))
            if (!l.simplified().isEmpty()) m_phrases.append({l.simplified(), i});
    if (!m_started) return;
    m_pids.clear();  // the list of games may be another one now
    checkGames();
    if (m_e->library()->blockGames() != m_gameTimer.isActive()) m_e->library()->blockGames() ? m_gameTimer.start() : m_gameTimer.stop();
    if (m_e->blocked()) {
        m_tick.stop();
        m_scan.stop();
        m_wantScreen = false;
        m_wantMail = false;
        startVoice({});
        startMidi(false);
        return;
    }
    startVoice(voices);
    startMidi(midis);
    bool fast = false;
    for (const Item &i : std::as_const(m_items))
        if (i.t.kind == QLatin1String("every") && everyMs(i.t.p) < 2000) fast = true;
    m_tick.setInterval(fast ? 50 : 500);
    if (time != m_tick.isActive()) time ? m_tick.start() : m_tick.stop();
    if (scanIt && !m_scan.isActive()) {
        m_processes.clear();
        m_windows.clear();
        scan();  // what's there now isn't news
        m_scan.start();
    } else if (!scanIt) m_scan.stop();
    delete m_files;
    m_files = nullptr;
    watch.removeAll(QString());
    if (!watch.isEmpty()) {
        m_files = new QFileSystemWatcher(this);
        m_files->addPaths(watch);
        connect(m_files, &QFileSystemWatcher::directoryChanged, this, &Monitors::filesChanged);
        connect(m_files, &QFileSystemWatcher::fileChanged, this, &Monitors::filesChanged);
    }
    {
        QMutexLocker l(m_screenLock);
        m_screenItems = screen;
        ++m_screenGen;
        m_mailItems = mails;
        ++m_mailGen;
    }
    m_wantMail = !mails.isEmpty();
    if (m_wantMail && !m_mail.joinable()) m_mail = std::thread([this] { mailWorker(); });
    if (hooks && !m_hook) m_hook = new WebHook(m_e, this);
    else if (!hooks && m_hook) {
        delete m_hook;
        m_hook = nullptr;
    }
    m_wantScreen = !screen.isEmpty();
    if (m_wantScreen && !m_screen.joinable()) m_screen = std::thread([this] { screenWorker(); });
}

// Spoken commands: the microphone is only listened to while some trigger wants it.
void Monitors::startVoice(const QVector<Item> &items) {
    QStringList words;
    if (!items.isEmpty() && m_e->library()->setting(QStringLiteral("voiceOn"), true).toBool())
        for (const auto &p : std::as_const(m_phrases)) words << p.first;
    const QString key = m_e->library()->setting(QStringLiteral("voiceKey")).toString();
    if (m_voice && m_voice->running() && m_voice->phrases() == words && key == m_voiceKey) return;
    m_voiceKey = key;
    if (m_voice) m_voice->stop();
    if (words.isEmpty()) {
        m_voice.reset();
        m_voiceState.clear();
        return;
    }
    if (!m_voice) m_voice = std::make_unique<VoiceListener>();
    int vk = 0;
    if (const Keys::Code c = Keys::fromName(key)) {
        static const int mouseVk[] = {0, VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2};
        vk = Keys::kind(c) == Keys::Mouse ? (Keys::vk(c) < 6 ? mouseVk[Keys::vk(c)] : 0) : int(Keys::vk(c));
    }
    const QString err = m_voice->start(words, [this](int index, double sure, const QString &) {
        QMetaObject::invokeMethod(this, [this, index, sure] {
            if (index < m_phrases.size()) heard(m_phrases[index].first, sure);
        }, Qt::QueuedConnection);
    }, vk);
    m_voiceState = err.isEmpty() ? QStringLiteral("Listening for %1 %2%3").arg(words.size()).arg(words.size() == 1 ? QStringLiteral("phrase") : QStringLiteral("phrases"), vk ? QStringLiteral(" while %1 is held").arg(key) : QString())
                                 : QStringLiteral("Spoken commands don't work: ") + err;
    if (!err.isEmpty()) m_e->log(QStringLiteral("error"), m_voiceState, nullptr);
}

// MIDI controllers: their inputs are held open only while some trigger wants them (no other program can have them then).
void Monitors::startMidi(bool want) {
    Midi::Hub &h = Midi::Hub::get();
    if (want && !m_midiId) {
        m_midiId = h.listen([this](const Midi::Msg &m) { QMetaObject::invokeMethod(this, [this, m] { midi(m); }, Qt::QueuedConnection); });
        m_midiDevices = h.devices();
        const QStringList failed = h.failed();
        if (!failed.isEmpty())
            m_e->log(QStringLiteral("error"), QStringLiteral("“%1” is in use by another program: its MIDI triggers work once that program lets go of it").arg(failed.join(QStringLiteral("”, “"))), nullptr);
    } else if (!want && m_midiId) {
        h.stop(m_midiId);
        m_midiId = 0;
        m_ccLast.clear();
        for (Item &i : m_items)  // what's held is let go
            if (i.t.kind == QLatin1String("midi") && i.state) {
                i.state = false;
                m_e->trigger(i.macroId, i.t.id, false, {}, {});
            }
    }
}

void Monitors::midiDevicesChanged() {
    if (!m_midiId) return;
    const QStringList now = Midi::Hub::get().devices();
    if (now == m_midiDevices) return;
    m_midiDevices = now;
    Midi::Hub::get().refresh();
}

static int intOf(const QJsonObject &p, const char *key, int def) {
    const QJsonValue v = p.value(QLatin1String(key));
    if (v.isUndefined() || v.isNull()) return def;
    bool ok = false;
    const int n = qRound(v.toVariant().toDouble(&ok));
    return ok ? n : def;
}

void Monitors::midi(const Midi::Msg &m) {
    if (Midi::Hub::get().learning()) return;  // a control is being chosen
    int before = -1;
    if (m.kind == 0xB0) {
        const QString key = QStringLiteral("%1|%2|%3").arg(m.device).arg(m.channel).arg(m.number);
        before = m_ccLast.value(key, -1);
        m_ccLast.insert(key, m.value);
    }
    QVector<Item> downs, ups, both;
    for (Item &i : m_items) {
        if (i.t.kind != QLatin1String("midi")) continue;
        const QJsonObject &p = i.t.p;
        const QString k = p.value("kind").toString(QStringLiteral("note")), dev = p.value("device").toString().trimmed();
        const int ch = intOf(p, "channel", 0);
        if (intOf(p, "number", 36) != m.number || (ch > 0 && ch != m.channel) || (!dev.isEmpty() && !m.device.contains(dev, Qt::CaseInsensitive))) continue;
        if (k == QLatin1String("program")) {
            if (m.kind == 0xC0) both << i;
        } else if (k == QLatin1String("cc")) {
            if (m.kind != 0xB0) continue;
            const int v = intOf(p, "value", 64);
            const QString c = p.value("cc").toString(QStringLiteral("up"));
            if (c == QLatin1String("any")) {
                if (m.value != before) both << i;
            } else if (c == QLatin1String("down")) {
                if (m.value < v && (before < 0 || before >= v)) both << i;
            } else if (m.value >= v && !i.state) {  // up: held while it stays up there
                i.state = true;
                downs << i;
            } else if (m.value < v && i.state) {
                i.state = false;
                ups << i;
            }
        } else if (m.kind == 0x90 || m.kind == 0x80) {
            const bool onRelease = p.value("event").toString() == QLatin1String("release");
            if (m.press() && !onRelease && !i.state) {  // held while the key is
                i.state = true;
                downs << i;
            } else if (m.release() && onRelease) both << i;
            else if (m.release() && i.state) {
                i.state = false;
                ups << i;
            }
        }
    }
    const QVariantMap vars{{QStringLiteral("value"), m.value}, {QStringLiteral("number"), m.number}, {QStringLiteral("channel"), m.channel}, {QStringLiteral("device"), m.device}};
    for (const Item &i : std::as_const(ups)) m_e->trigger(i.macroId, i.t.id, false, {}, {});
    for (const Item &i : std::as_const(downs)) {
        if (m_e->suspended() || m_e->blocked()) continue;
        m_e->trigger(i.macroId, i.t.id, true, triggerDefs().summary(i.t.kind, i.t.p, m_e->library()), {}, nullptr, vars);
    }
    for (const Item &i : std::as_const(both)) fire(i, vars);
}

void Monitors::heard(const QString &phrase, double sure) {
    for (const auto &p : std::as_const(m_phrases))
        if (p.first.compare(phrase, Qt::CaseInsensitive) == 0) {
            fire(p.second, {{QStringLiteral("heard"), p.first}, {QStringLiteral("sure"), qRound(sure * 100)}});
            return;
        }
}

void Monitors::fire(const Item &i, const QVariantMap &vars) {
    if (m_e->suspended() || m_e->blocked()) return;
    const QString src = triggerDefs().summary(i.t.kind, i.t.p, m_e->library());
    m_e->trigger(i.macroId, i.t.id, true, src, {}, nullptr, vars);
    m_e->trigger(i.macroId, i.t.id, false, {}, {});
}

QString Monitors::hookAddress(const QString &name) const { return m_hook ? m_hook->address(name) : QString(); }

quint64 Monitors::called(const QString &name, const QVariantMap &vars, QString *err) {
    for (const Item &i : std::as_const(m_items)) {
        if (i.t.kind != QLatin1String("hook") || i.t.p.value("name").toString().trimmed().compare(name, Qt::CaseInsensitive) != 0) continue;
        if (m_e->suspended() || m_e->blocked()) {
            *err = QStringLiteral("triggers are off");
            return 0;
        }
        auto id = std::make_shared<std::atomic<quint64>>(0);
        const auto c = connect(m_e, &Engine::runStarted, this, [id, want = i.macroId](quint64 r, const QString &m) {
            if (m == want) *id = r;
        }, Qt::DirectConnection);
        const Item copy = i;
        fire(copy, vars);
        disconnect(c);
        if (!*id) *err = QStringLiteral("it wasn't started: it may run already");
        return *id;
    }
    *err = QStringLiteral("no flow has that name");
    return 0;
}

void Monitors::tick() {
    const QDateTime now = QDateTime::currentDateTime();
    const qint64 idle = Win::idleMs();
    const bool plugged = Win::pluggedIn();
    const int bat = Win::battery();
    QVector<Item> hits;
    for (Item &i : m_items) {
        const QString &k = i.t.kind;
        if (k == QLatin1String("schedule")) {
            if (!i.due.isValid() || now < i.due) continue;
            if (i.due.secsTo(now) <= 90 || i.t.p.value("late").toBool(true)) hits.append(i);
            i.due = nextSchedule(i.t.p, now);
            remember(i, now);
            continue;
        }
        if (k == QLatin1String("time") || k == QLatin1String("every") || k == QLatin1String("date")) {
            if (!i.due.isValid() || now < i.due) continue;
            const bool late = i.due.secsTo(now) > 90;  // the PC was asleep: a time of day has passed
            if (!late || k == QLatin1String("every")) hits.append(i);
            if (k == QLatin1String("time")) i.due = nextTime(i.t.p, now);
            else if (k == QLatin1String("every")) {
                const qint64 step = everyMs(i.t.p);
                i.due = i.due.addMSecs(step);
                if (i.due <= now) i.due = now.addMSecs(step);
            } else i.due = {};
        } else if (k == QLatin1String("idle")) {
            const bool is = idle >= i.t.p.value("min").toVariant().toDouble() * 60000;
            const bool back = i.t.p.value("event").toString() == QLatin1String("back");
            if (is && !i.state && !back) hits.append(i);
            if (!is && i.state && back) hits.append(i);
            i.state = is;
        } else if (k == QLatin1String("power")) {
            const QString e = i.t.p.value("event").toString();
            if (e == QLatin1String("low")) {
                const bool low = bat >= 0 && bat < i.t.p.value("pct").toVariant().toInt() && !plugged;
                if (low && !i.state) hits.append(i);
                i.state = low;
            } else if (plugged != m_plugged && plugged == (e == QLatin1String("plug"))) hits.append(i);
        }
    }
    m_plugged = plugged;
    for (const Item &i : std::as_const(hits)) fire(i);
}

void Monitors::scan() {
    const bool first = m_processes.isEmpty() && m_windows.isEmpty();
    QSet<QString> procs;
    for (const QString &p : Win::processes()) procs.insert(p.toLower());
    QHash<quintptr, QString> wins;
    QHash<quintptr, Win::Info> infos;
    for (const auto &w : Win::list()) {
        wins.insert(w.hwnd, w.title);
        infos.insert(w.hwnd, w);
    }
    const auto front = Win::info(Win::active());
    const QString frontExe = front.exe.toLower();
    QVector<QPair<Item, QVariantMap>> hits;
    if (!first) {
        for (const Item &i : std::as_const(m_items)) {
            const QString ev = i.t.p.value("event").toString();
            if (i.t.kind == QLatin1String("app")) {
                QString exe = i.t.p.value("exe").toString().toLower().trimmed();
                if (exe.isEmpty()) continue;
                if (!exe.endsWith(QLatin1String(".exe"))) exe += QLatin1String(".exe");
                const bool was = m_processes.contains(exe), is = procs.contains(exe);
                if ((ev == QLatin1String("start") && is && !was) || (ev == QLatin1String("exit") && was && !is) ||
                    (ev == QLatin1String("front") && frontExe == exe && m_frontExe != exe) || (ev == QLatin1String("leave") && frontExe != exe && m_frontExe == exe))
                    hits.append({i, {}});
            } else if (i.t.kind == QLatin1String("window")) {
                const QString spec = i.t.p.value("win").toString();
                if (ev == QLatin1String("open")) {
                    for (auto it = infos.begin(); it != infos.end(); ++it)
                        if (m_windows.value(it.key()) != it->title && Win::matches(*it, spec)) {
                            Win::Info before = *it;
                            before.title = m_windows.value(it.key());
                            if (m_windows.contains(it.key()) && Win::matches(before, spec)) continue;  // only its title changed
                            hits.append({i, {{QStringLiteral("win_title"), it->title}}});
                            break;
                        }
                } else if (ev == QLatin1String("front")) {
                    if (front.hwnd != m_frontWin && Win::matches(front, spec)) hits.append({i, {{QStringLiteral("win_title"), front.title}}});
                } else if (ev == QLatin1String("close")) {
                    const bool is = std::any_of(infos.begin(), infos.end(), [&](const Win::Info &w) { return Win::matches(w, spec); });
                    if (i.state && !is) hits.append({i, {}});
                }
            }
        }
    }
    for (Item &i : m_items)
        if (i.t.kind == QLatin1String("window") && i.t.p.value("event").toString() == QLatin1String("close"))
            i.state = std::any_of(infos.begin(), infos.end(), [&](const Win::Info &w) { return Win::matches(w, i.t.p.value("win").toString()); });
    m_processes = procs;
    m_windows = wins;
    m_frontExe = frontExe;
    m_frontWin = front.hwnd;
    for (const auto &h : std::as_const(hits)) fire(h.first, h.second);
}

QSet<QString> Monitors::listing(const Item &i) {
    const QString path = i.t.p.value("path").toString();
    QSet<QString> s;
    if (!QFileInfo(path).isDir()) return s;
    const QStringList f = i.t.p.value("filter").toString().split(QLatin1Char(';'), Qt::SkipEmptyParts);
    for (const QFileInfo &x : QDir(path).entryInfoList(f.isEmpty() ? QStringList{QStringLiteral("*")} : f, QDir::Files)) s.insert(x.absoluteFilePath());
    return s;
}

void Monitors::filesChanged(const QString &path) {
    QVector<QPair<Item, QString>> hits;
    for (Item &i : m_items) {
        if (i.t.kind != QLatin1String("file") || QDir::cleanPath(i.t.p.value("path").toString()).compare(QDir::cleanPath(path), Qt::CaseInsensitive) != 0) continue;
        const QString ev = i.t.p.value("event").toString();
        const QSet<QString> now = listing(i);
        const QSet<QString> added = now - i.files, gone = i.files - now;
        const bool dir = QFileInfo(path).isDir();
        i.files = now;
        if (ev == QLatin1String("new")) for (const QString &f : added) hits.append({i, f});
        else if (ev == QLatin1String("gone")) for (const QString &f : gone) hits.append({i, f});
        else hits.append({i, !added.isEmpty() ? *added.begin() : !gone.isEmpty() ? *gone.begin() : dir ? QString() : path});
    }
    if (m_files && QFileInfo::exists(path)) m_files->addPath(path);  // programs that save by replacing the file
    for (const auto &h : std::as_const(hits)) fire(h.first, {{QStringLiteral("file"), QDir::toNativeSeparators(h.second)}});
}

void Monitors::session(const QString &event) {
    for (const Item &i : std::as_const(m_items))
        if (i.t.kind == QLatin1String("session") && i.t.p.value("event").toString() == event) fire(i);
}

void Monitors::corner(const QString &where) {
    for (const Item &i : std::as_const(m_items)) {
        if (i.t.kind != QLatin1String("corner") || i.t.p.value("where").toString() != where) continue;
        QTimer::singleShot(qMax(0, i.t.p.value("ms").toVariant().toInt()), this, [this, i, where] {
            const QPoint p = m_e->out().cursor();
            const QRect d = Screen::desktop();
            const bool ok = (where.endsWith(QLatin1Char('l')) ? p.x() <= d.left() + 1 : p.x() >= d.right() - 1) && (where.startsWith(QLatin1Char('t')) ? p.y() <= d.top() + 1 : p.y() >= d.bottom() - 1);
            if (ok) fire(i);
        });
    }
}

bool Monitors::nativeEventFilter(const QByteArray &, void *message, qintptr *) {
    const auto *m = static_cast<MSG *>(message);
    if (m->message == WM_WTSSESSION_CHANGE) {
        if (m->wParam == WTS_SESSION_UNLOCK) {
            m_e->hook().forgetKeys();
            session(QStringLiteral("unlock"));
        } else if (m->wParam == WTS_SESSION_LOCK) {
            m_e->hook().forgetKeys();
            session(QStringLiteral("lock"));
        }
    } else if (m->message == WM_POWERBROADCAST) {
        if (m->wParam == PBT_APMRESUMEAUTOMATIC) {
            m_e->hook().forgetKeys();
            session(QStringLiteral("wake"));
        } else if (m->wParam == PBT_APMSUSPEND) session(QStringLiteral("sleep"));
    } else if (m->message == WM_DEVICECHANGE && m->wParam == DBT_DEVNODES_CHANGED) {
        if (m_midiId) m_midiRefresh.start();
        for (Item &i : m_items)
            if (i.t.kind == QLatin1String("device") && i.t.p.value("device").toString().isEmpty()) {
                const qint64 now = QDateTime::currentMSecsSinceEpoch();
                if (now < i.nextMs) continue;  // one device sends several of these
                i.nextMs = now + 1500;
                fire(i);
            }
    }
    return false;
}

// Looks at the screen for triggers that wait for a colour or a picture.
void Monitors::screenWorker() {
    QVector<Item> items;
    int gen = -1;
    while (!m_quit) {
        Sleep(50);
        if (!m_wantScreen) continue;
        {
            QMutexLocker l(m_screenLock);
            if (gen != m_screenGen) {
                gen = m_screenGen;
                items = m_screenItems;
            }
        }
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        for (Item &i : items) {
            if (now < i.nextMs || m_quit) continue;
            i.nextMs = now + qMax(50, i.t.p.value("every").toVariant().toInt());
            bool is = false;
            QVariantMap vars;
            if (i.t.kind == QLatin1String("pixel")) {
                const QColor c(i.t.p.value("color").toString());
                is = c.isValid() && Screen::closeTo(Screen::pixel(QPoint(i.t.p.value("x").toVariant().toInt(), i.t.p.value("y").toVariant().toInt())).rgb(), c.rgb(), i.t.p.value("tol").toVariant().toInt());
            } else {
                const QString v = i.t.p.value("img").toString();
                QImage img;
                if (v.startsWith(QLatin1String("png:"))) img.loadFromData(QByteArray::fromBase64(v.mid(4).toLatin1()), "PNG");
                else if (!v.isEmpty()) img.load(v);
                if (img.isNull()) continue;
                QRect reg = Screen::desktop();
                const QStringList s = i.t.p.value("area").toString().split(QLatin1Char(','));
                if (s.size() == 4) reg = QRect(s[0].toInt(), s[1].toInt(), s[2].toInt(), s[3].toInt()).intersected(reg);
                if (reg.isEmpty()) continue;
                const auto m = Screen::findImage(Screen::grab(reg), img, qBound(0.1, i.t.p.value("score").toVariant().toDouble() / 100, 1.0), i.t.p.value("tol").toVariant().toInt(), false, &m_quit);
                is = m.found();
                const QPoint c = m.rect.center() + reg.topLeft();
                vars = {{QStringLiteral("found_x"), double(c.x())}, {QStringLiteral("found_y"), double(c.y())}};
            }
            if (is && !i.state) QMetaObject::invokeMethod(this, [this, i, vars] { fire(i, vars); }, Qt::QueuedConnection);
            i.state = is;
        }
    }
}

// New mails in Outlook, as long as it's open. It is never opened for that.
void Monitors::mailWorker() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    QVector<Item> items, servers;
    int gen = -1;
    QDateTime since = QDateTime::currentDateTime();
    qint64 next = 0;
    QSet<QString> told;
    QHash<QString, MailBox> boxes;
    while (!m_quit) {
        Sleep(250);
        if (!m_wantMail) {
            since = QDateTime::currentDateTime();
            boxes.clear();
            continue;
        }
        {
            QMutexLocker l(m_screenLock);
            if (gen != m_mailGen) {
                gen = m_mailGen;
                items.clear();
                servers.clear();
                for (const Item &i : std::as_const(m_mailItems)) (i.t.kind == QLatin1String("imap") ? servers : items).append(i);
                next = 0;
                for (MailBox &b : boxes) b.due = 0;
            }
        }
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (!servers.isEmpty()) mailServers(servers, &boxes, now);
        if (now < next || items.isEmpty()) continue;
        int every = 86400;
        for (const Item &i : std::as_const(items)) every = qMin(every, qBound(15, i.t.p.value("every").toVariant().toInt(), 86400));
        next = now + every * 1000;
        try {
            const Com::Obj app = Com::Obj::running("Outlook.Application");
            if (!app) continue;
            const Com::Obj box = app.obj("GetNamespace", {"MAPI"}).obj("GetDefaultFolder", {6}).obj("Items");
            const QDateTime look = QDateTime::currentDateTime();
            const QDateTime from = since.addSecs(-60);  // Outlook's filter only knows minutes
            const Com::Obj fresh = box.obj("Restrict", {QStringLiteral("[ReceivedTime] >= '%1'").arg(QLocale().toString(from.date(), QLocale::ShortFormat) + QLatin1Char(' ') + from.toString(QStringLiteral("hh:mm")))});
            for (const Com::Obj &m : fresh.all()) {
                if (m.num("Class") != 43) continue;
                const QString id = m.str("EntryID");
                if (told.contains(id) || m.get("ReceivedTime").toDateTime() < since) continue;
                told.insert(id);
                const QString who = m.str("SenderName"), address = m.str("SenderEmailAddress"), subject = m.str("Subject");
                const int files = int(m.obj("Attachments").num("Count"));
                for (const Item &i : std::as_const(items)) {
                    const QString f = i.t.p.value("from").toString().trimmed(), s = i.t.p.value("subject").toString().trimmed();
                    if (!f.isEmpty() && !who.contains(f, Qt::CaseInsensitive) && !address.contains(f, Qt::CaseInsensitive)) continue;
                    if (!s.isEmpty() && !subject.contains(s, Qt::CaseInsensitive)) continue;
                    if (i.t.p.value("attach").toBool() && !files) continue;
                    const QVariantMap mail{{QStringLiteral("Id"), id}, {QStringLiteral("From"), who}, {QStringLiteral("Address"), address}, {QStringLiteral("Subject"), subject}, {QStringLiteral("Received"), m.get("ReceivedTime")}, {QStringLiteral("Body"), m.str("Body")}, {QStringLiteral("Attachments"), double(files)}};
                    QMetaObject::invokeMethod(this, [this, i, mail] { fire(i, {{QStringLiteral("mail"), mail}}); }, Qt::QueuedConnection);
                }
            }
            since = look;
            if (told.size() > 5000) told.clear();
        } catch (const Com::Error &) {  // busy, or just closing
        }
    }
    CoUninitialize();
}

// New mail on mail servers (IMAP): each folder looked at on its own time; one login a look.
void Monitors::mailServers(const QVector<Item> &items, QHash<QString, MailBox> *boxes, qint64 now) {
    QVector<QPair<QString, QVector<QJsonObject>>> groups;
    QVector<QVector<Item>> whose;
    for (const Item &i : items) {
        const QJsonObject &p = i.t.p;
        const QString key = QStringLiteral("%1|%2|%3|%4|%5").arg(p.value("host").toString().trimmed().toLower(), p.value("port").toVariant().toString(), p.value("security").toString(), p.value("entry").toString(), p.value("folder").toString().trimmed().toLower());
        int g = 0;
        while (g < groups.size() && groups[g].first != key) ++g;
        if (g == groups.size()) {
            groups.append({key, {}});
            whose.append(QVector<Item>());
        }
        groups[g].second.append(p);
        whose[g].append(i);
    }
    const std::atomic<bool> &quit = m_quit;
    for (int g = 0; g < groups.size() && !quit; ++g) {
        MailBox &b = (*boxes)[groups[g].first];
        if (now < b.due) continue;
        int every = 86400;
        for (const QJsonObject &p : groups[g].second) every = qMin(every, qBound(30, p.value("every").toVariant().toInt(), 86400));
        b.due = now + qint64(every) * 1000;
        const QJsonObject &p = groups[g].second.first();
        Imap::Server sv;
        sv.host = p.value("host").toString().trimmed();
        sv.port = qBound(1, p.value("port").toVariant().toInt(), 65535);
        sv.security = p.value("security").toString(QStringLiteral("tls"));
        sv.entry = p.value("entry").toString();
        QString err;
        Vault::Entry x;
        if (sv.entry.isEmpty() || !Vault::get(sv.entry, &x)) err = QStringLiteral("choose a password from the vault");
        sv.user = x.user.trimmed();
        sv.secret = x.secret;
        if (err.isEmpty()) {
            Imap::Session s([&quit] { return !quit; });
            err = s.open(sv);
            QVector<Imap::Mail> ms;
            if (err.isEmpty()) err = b.watch.look(s, p.value("folder").toString(), &ms);
            for (const Imap::Mail &m : std::as_const(ms)) {
                const QStringList files = m.files();
                for (int i = 0; i < groups[g].second.size(); ++i) {
                    const QJsonObject &ip = groups[g].second[i];
                    const QString f = ip.value("from").toString().trimmed(), sub = ip.value("subject").toString().trimmed();
                    if (!f.isEmpty() && !m.from.contains(f, Qt::CaseInsensitive) && !m.address.contains(f, Qt::CaseInsensitive)) continue;
                    if (!sub.isEmpty() && !m.subject.contains(sub, Qt::CaseInsensitive)) continue;
                    if (ip.value("attach").toBool() && files.isEmpty()) continue;
                    const Item it = whose[g][i];
                    const QVariantMap mail{{QStringLiteral("Id"), m.id(sv)}, {QStringLiteral("From"), m.from}, {QStringLiteral("Address"), m.address}, {QStringLiteral("To"), m.to}, {QStringLiteral("Subject"), m.subject},
                                           {QStringLiteral("Received"), m.received}, {QStringLiteral("Body"), m.text}, {QStringLiteral("Files"), files.join(QStringLiteral("; "))}, {QStringLiteral("Attachments"), double(files.size())}};
                    QMetaObject::invokeMethod(this, [this, it, mail] { fire(it, {{QStringLiteral("mail"), mail}}); }, Qt::QueuedConnection);
                }
            }
        }
        if (err != b.error && !quit) {  // said once, not at every look
            b.error = err;
            if (!err.isEmpty()) {
                const QString what = QStringLiteral("Mail on %1: %2").arg(sv.host, err);
                QMetaObject::invokeMethod(this, [this, what] { m_e->log(QStringLiteral("error"), what, nullptr); }, Qt::QueuedConnection);
            }
        }
    }
}

// Triggers for one keyboard, mouse or controller.
void Monitors::devicesNow() {
    const QVector<Device> was = m_devices;
    m_devices = m_e->devices().list();
    if (!m_started) return;
    if (m_midiId) m_midiRefresh.start();
    const auto there = [](const QVector<Device> &v, const QString &id) {
        for (const Device &d : v)
            if (d.is(id)) return true;
        return false;
    };
    const auto items = m_items;
    for (const Item &i : items) {
        const QString id = i.t.p.value("device").toString(), when = i.t.p.value("when").toString();
        if (i.t.kind != QLatin1String("device") || id.isEmpty()) continue;
        const bool before = there(was, id), now = there(m_devices, id);
        if (before != now && (when == QLatin1String("any") || (when == QLatin1String("off")) == before)) fire(i);
    }
}
