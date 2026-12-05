#include "engine/run.h"

#include "auto/table.h"

#include <QRandomGenerator>
#include <QStringList>
#include <cmath>

#include "engine/screen.h"
#include "engine/winutil.h"

static std::atomic<quint64> nextRunId{1};

Run::Run(Host &h, std::shared_ptr<const Program> p) : host(h), prog(std::move(p)), id(nextRunId++), m_batch(h.out()) {
    if (!prog) return;
    speed = prog->play.speed;
    m_unit = &prog->play;
    m_frames = prog->play.frames;
    if (prog->play.game) m_batch.setPace(&m_pace);
    m_max = prog->play.max;
    if (m_max && prog->play.cap == Cap::Auto) fast_ = h.speedProfile();
    m_rate = prog->play.cap == Cap::Own ? prog->play.rate : prog->play.cap == Cap::Auto ? fast_.rate : 0;
    // only where nothing depends on the moment a key is let go
    m_wantLight = m_max && prog->play.light && (prog->play.mode == PlayMode::Once || prog->play.mode == PlayMode::Count || prog->play.mode == PlayMode::Toggle);
    // with a limit, in portions of 5 ms
    m_batch.setOn(m_max, m_rate > 0 ? qBound(1, m_rate / 200, fast_.batch) : fast_.batch);
}

// --------------------------------------------------------------------------------------------- from outside
void Run::setPaused(bool on) {
    m_stepping = false;
    if (on) {
        m_resume.reset();
        m_paused = true;
    } else {
        m_paused = false;
        m_resume.set();
    }
}

void Run::step() {
    m_stepping = true;
    m_paused = false;
    m_resume.set();
}

QVariantMap Run::variables() const {
    QVariantMap m;
    {
        QMutexLocker l(&m_lock);
        m = m_scopes.last().vars;
        if (m_secrets.isEmpty()) return m;
        for (const QString &s : m_secret)
            if (m.contains(s)) m[s] = QStringLiteral("••••••");
    }
    for (auto i = m.begin(); i != m.end(); ++i)
        if (i.value().typeId() == QMetaType::QString) *i = mask(i.value().toString());
    return m;
}

void Run::setSecret(const QString &name, const QString &v) {
    setVar(name, v);
    QMutexLocker l(&m_lock);
    m_secret.insert(name.trimmed().toLower());
    if (v.size() > 2 && !m_secrets.contains(v)) m_secrets.append(v);
}

QString Run::mask(QString s) const {
    QMutexLocker l(&m_lock);
    for (const QString &x : m_secrets) s.replace(x, QStringLiteral("••••••"));
    return s;
}

// ------------------------------------------------------------------------------------------------- the run
QVector<Run::Stage> Run::stages() const {
    QMutexLocker l(&m_lock);
    return m_stages;
}

void Run::stage(const QString &name) {
    {
        QMutexLocker l(&m_lock);
        if (m_stages.size() < 2000) m_stages.append({name, elapsedUs()});
    }
    host.log(QStringLiteral("step"), name, this);
}

void Run::keep(const QString &name, std::shared_ptr<Resource> r) { m_res.append({name, std::move(r)}); }

void Run::drop(const std::shared_ptr<Resource> &r) {
    for (int i = int(m_res.size()) - 1; i >= 0; --i)
        if (m_res[i].second == r) m_res.remove(i);
}

void Run::dropAll() {
    while (!m_res.isEmpty()) m_res.removeLast();  // the last one first: what it stands on is still there
}

void Run::execute() {
    struct Close {
        Run &r;
        ~Close() { r.dropAll(); }
    } close{*this};
    started = Clock::us();
    m_due = started;
    for (auto i = start.cbegin(); i != start.cend(); ++i) m_scopes.last().vars.insert(i.key().toLower(), i.value());
    try {
        if (!prog) throw RunError{QStringLiteral("The macro doesn't exist")};
        if (!prog->error.isEmpty()) {
            if (prog->errorAt >= 0) m_uid = prog->a[prog->errorAt].uid;
            throw RunError{prog->error};
        }
        if (!testAll(prog->constraints)) {
            host.log(QStringLiteral("info"), QStringLiteral("Not run: its conditions aren't met"), this);
            finished = true;
            return;
        }
        aim();
        for (const Keys::Code c : releaseFirst)
            if (!m_target && host.keyDown(c)) {
                if (Keys::modOf(c) & (Keys::Win | Keys::Alt)) WinOutput::maskModifier();
                m_batch.key(c, false);
            }
        const int end = to < 0 ? int(prog->a.size()) : to;
        const Playback &pb = prog->play;
        if (single || from > 0 || to >= 0) {
            pass(from, end);
        } else switch (pb.mode) {
        case PlayMode::Once: pass(0, end); break;
        case PlayMode::Count:
            for (int i = 0; i < pb.count; ++i) {
                if (i) gap();
                pass(0, end);
            }
            break;
        case PlayMode::Hold:
            do {
                pass(0, end);
                if (released.isSet()) break;
                gap();
            } while (!released.isSet());
            break;
        case PlayMode::Toggle:
            while (!released.isSet()) {  // "released" is also how a toggle is asked to finish its pass
                pass(0, end);
                gap();
            }
            break;
        case PlayMode::Sequence: {
            const auto *press = prog->section(QStringLiteral("press"));
            if (!press) press = prog->section(QString());
            if (press && press->role != QLatin1String("hold")) pass(press->from, press->to);
            if (const auto *hold = prog->section(QStringLiteral("hold")))
                while (!released.isSet()) {
                    pass(hold->from, hold->to);
                    if (!released.isSet()) gap();
                }
            else
                while (!released.isSet()) {
                    check();
                    Clock::waitFor(released, &stopSig, 100);
                }
            m_due = Clock::us();
            if (const auto *rel = prog->section(QStringLiteral("release"))) pass(rel->from, rel->to);
            break;
        }
        case PlayMode::Cycle: {
            const int n = int(prog->sections.size());
            const auto &s = prog->sections[n ? qMax(0, sectionIndex) % n : 0];
            pass(s.from, s.to);
            break;
        }
        }
    } catch (const StopRun &) {
        if (timedOut) error = QStringLiteral("stopped, because it took longer than %1 s").arg(prog->limit);
    } catch (const Return &) {
    } catch (const RunError &e) {
        error = e.text;
    } catch (const Expr::Error &e) {
        error = e.text;
    }
    if (!error.isEmpty()) {
        error = mask(error);
        errorUid = m_uid;
        if (prog)
            for (const Action &a : prog->a)
                if (a.uid == errorUid) failedAt = actionDefs().summary(a.type, a.p, nullptr);
        host.log(QStringLiteral("error"), error, this);
        if (prog && prog->picture) picture = host.command(QStringLiteral("picture"), {}, this).toString();
    }
    if (stopSig.isSet()) m_batch.drop();  // stopped: what's still waiting isn't sent any more
    else m_batch.flush();
    releaseAll();
    if (m_light) host.light(false);
    finished = true;
}

// A macro that plays into a window in the background: everything goes there from now on, and nothing as real input.
void Run::aim() {
    const QString spec = prog->play.into;
    if (spec.isEmpty()) return;
    const Win::Hwnd h = Win::find(spec);
    if (!h) throw RunError{QStringLiteral("there's no window “%1” to send to").arg(spec)};
    m_target = h;
    m_into = std::make_unique<PostOutput>(h, &stopSig);
    m_batch.setReal(*m_into);
    m_batch.setPace(nullptr);  // a game's limit is of the game in front
    m_wantLight = false;       // nothing goes past the keyboard hook anyway
}

quintptr Run::front() const { return m_target ? m_target : Win::active(); }

// Between two repeats.
void Run::gap() {
    const Playback &pb = prog->play;
    double ms = pb.gapMin;
    if (pb.gapMax > pb.gapMin) ms += QRandomGenerator::global()->generateDouble() * (pb.gapMax - pb.gapMin);
    if (ms > 0) sleep(ms);
    else check();
}

void Run::pass(int f, int t) {
    const qint64 t0 = Clock::us(), sent = m_batch.total();
    ++m_count;
    m_passAt = qMax(m_due, m_count > 1 ? m_due : started);
    if (m_frames) {
        if (LiveFrames *l = live()) {
            if (m_liveAt < 0) {  // begins with a fresh picture
                joinLive(l);
                waitLive(l, l->count() + 1);
            } else if (m_offBeat) m_liveAt = qMax(m_liveAt, l->count());
            m_livePass = m_liveAt;
            m_offBeat = false;
        } else {
            if (m_liveAt >= 0) {
                ++unread;
                leaveLive();
            }
            period();
            m_passFrame = m_at = nextBeat();
        }
        m_frame = 1;
    }
    try {
        interpret(*prog, f, t);
    } catch (const Return &) {
    }
    if (m_max && m_batch.total() != sent) return;
    // repeating something that takes no time must not keep a whole processor core busy
    if (Clock::us() - t0 < 1000 && prog->play.mode != PlayMode::Once) sleep(1, false);
}

void Run::flush() {
    const int n = m_batch.flush();
    if (n <= 0) return;
    if (m_wantLight) lighten();
    const int rest = m_light ? fast_.lightBreather : fast_.breather;
    if (m_max && rest > 0 && Clock::waitUntil(Clock::us() + rest, &stopSig)) check();
    if (m_rate <= 0) return;
    const qint64 now = Clock::us();
    if (m_rateDue < now - 20000) m_rateDue = now;
    m_rateDue += qint64(n) * 1000000 / m_rate;
    if (Clock::waitUntil(m_rateDue, &stopSig)) check();
}

// ------------------------------------------------------------------------------------------- a game's limit
// When which key went down and up, for all macros together: two of them may press the same key.
static std::atomic<qint64> g_down[1024], g_up[1024];
static int keySlot(const OutEv &e) {
    if (e.type == OutEv::Wheel) return 1020;
    if (e.type == OutEv::Text) return 1021;
    if (e.type != OutEv::Key && e.type != OutEv::Button) return -1;
    return Keys::kind(e.code) == Keys::Keyboard ? int(e.code & 0x1ff) : 512 + int(Keys::vk(e.code));
}

bool Run::GamePace::on() {
    g = r.host.gameLimit();
    return g.on();
}

bool Run::GamePace::wait(const OutEv &e) {
    if (r.stopSig.isSet()) return false;
    const int s = keySlot(e);
    if (s < 0) return true;
    qint64 due;
    if (e.type == OutEv::Text) due = g_down[s] + g.hold + g.gap;  // every letter is the same key to a game
    else if (e.type == OutEv::Wheel || Keys::isWheel(e.code)) due = g_down[s] + qMax(g.hold, g.gap);
    else due = e.down ? g_up[s] + g.gap : g_down[s] + g.hold;
    if (due <= Clock::us()) return true;
    r.slowed = true;
    const bool stopped = Clock::waitUntil(due, &r.stopSig);
    // the delays after it are as long as they're meant to be
    r.m_paced += qMax<qint64>(0, Clock::us() - qMax(r.m_due, r.m_pacedFrom));
    r.m_pacedFrom = Clock::us();
    if (!r.m_frames) r.m_due = qMax(r.m_due, Clock::us());
    return !stopped;
}

void Run::GamePace::sent(const OutEv &e) {
    const int s = keySlot(e);
    if (s >= 0) (e.down ? g_down : g_up)[s] = Clock::us();
}

// Takes the hook out once it's clear that this is a long one, and watches the trigger's key instead of it.
void Run::lighten() {
    if (!m_light) {
        if (m_batch.total() < 1000 || (key && host.keyDown(key))) return;
        if (key && (Keys::kind(key) != Keys::Keyboard || prog->sends(key))) {  // can't be told from what the macro sends
            m_wantLight = false;
            return;
        }
        m_light = host.light(true);
        if (!m_light) m_wantLight = false;
        else {
            if (prog->play.cap == Cap::Auto) m_rate = fast_.lightRate;
            m_rateDue = 0;
            m_batch.setOn(true, m_rate > 0 ? qBound(1, m_rate / 200, fast_.lightBatch) : fast_.lightBatch);
        }
        return;
    }
    if (!key || prog->play.mode != PlayMode::Toggle) return;
    const bool down = Win::physicallyDown(Keys::vk(key));
    if (down && !m_keyWas) stop();
    m_keyWas = down;
}

// Adds what was worked out beforehand. False: the action has to run the ordinary way.
bool Run::fast(const Program::Fast &f) {
    if (!f.ok) return false;
    if (f.holds) {
        for (const OutEv &e : f.ev) {
            if (e.down) m_held.insert(e.code, 1);
            else m_held.remove(e.code);
        }
    } else if (!m_held.isEmpty()) {
        for (const OutEv &e : f.ev)  // pressing a key that the macro holds already
            if ((e.type == OutEv::Key || e.type == OutEv::Button) && m_held.contains(e.code)) return false;
    }
    m_batch.add(f.ev);
    if (m_batch.full()) flush();
    return true;
}

void Run::check() {
    if (stopSig.isSet()) {
        m_stopFlag = true;
        throw StopRun{};
    }
    if (m_into && m_into->gone()) throw RunError{QStringLiteral("the window “%1” was closed").arg(prog->play.into)};
    if (m_paused) flush();
    while (m_paused) {
        Clock::waitFor(m_resume, &stopSig, 200);
        if (stopSig.isSet()) {
            m_stopFlag = true;
            throw StopRun{};
        }
        if (!m_paused) m_due = Clock::us();
    }
}

void Run::before(const Action &a) {
    m_uid.store(a.uid, std::memory_order_relaxed);
    if (a.bp && debug && !m_stepping) {
        host.log(QStringLiteral("info"), QStringLiteral("Stopped at a breakpoint"), this);
        setPaused(true);
    } else if (m_stepping.exchange(false)) {
        // step(): the action before this one has run, so wait here. The very first step lands on action one.
        if (m_count > 0) setPaused(true);
    }
    check();
}

namespace {
struct Frame {
    enum Kind { If, Repeat, While, Each, Try, Catch, Random, Group, Retry } kind;
    int open, end;
    qint64 i = 0, n = 0;
    QVariantList list;
    QString var;
    int stopAt = -1;
    bool skip = false;       // Each: an item that fails doesn't end it
    QString count, failed;   // Each: variables for where it is, and for what failed
    QVariantList bad;
    double wait = 0;         // Retry: seconds
    bool longer = false;
};
}  // namespace

void Run::interpret(const Program &pr, int from, int to) {
    QVector<Frame> st;
    int ip = from;
    quint32 loops = 0;
    qint64 sentAt = m_batch.total();
    const bool isFast = m_max && pr.fast.size() == pr.a.size();
    auto again = [&] {  // an endless loop without any delay still lets go of the processor now and then
        check();
        if ((++loops & 0x3ff) == 0 && (!m_max || m_batch.total() == sentAt)) sleep(1, false);
        sentAt = m_batch.total();
    };
    const auto endEach = [&](const Frame &f) {
        if (!f.failed.isEmpty()) setVar(f.failed, f.bad);
        if (!f.bad.isEmpty()) {
            failedRows += int(f.bad.size());
            host.log(QStringLiteral("info"), QStringLiteral("%1 of %2 items failed").arg(f.bad.size()).arg(f.list.size()), this);
        }
    };
    // Something went wrong: whoever deals with it does. False: nobody does.
    const auto failed = [&](const QString &text) {
        while (!st.isEmpty()) {
            Frame &f = st.last();
            if (f.kind == Frame::Try) {
                setVar(QStringLiteral("error"), text);
                const int open = f.open, c = pr.next[open];
                if (pr.a[c].type == QLatin1String("flow.catch") && pr.a[c].on) {
                    f.kind = Frame::Catch;
                    ip = c + 1;
                } else {
                    ip = f.end + 1;
                    st.removeLast();
                }
                return true;
            }
            if (f.kind == Frame::Retry && f.i < f.n) {
                setVar(QStringLiteral("error"), text);
                host.log(QStringLiteral("info"), QStringLiteral("Try %1 of %2 failed: %3").arg(f.i).arg(f.n).arg(text), this);
                const double s = f.wait * (f.longer ? std::pow(2, double(f.i - 1)) : 1);
                ++f.i;
                setVar(f.var, double(f.i));
                ip = f.open + 1;
                if (s > 0) sleep(s * 1000, false);
                return true;
            }
            if (f.kind == Frame::Each && f.skip) {
                setVar(QStringLiteral("error"), text);
                host.log(QStringLiteral("error"), QStringLiteral("Item %1 of %2: %3 (going on with the next)").arg(f.i + 1).arg(f.list.size()).arg(text), this);
                f.bad.append(QVariantMap{{QStringLiteral("item"), f.list[f.i]}, {QStringLiteral("number"), double(f.i + 1)}, {QStringLiteral("error"), text}});
                if (++f.i < f.list.size()) {
                    setVar(f.var, f.list[f.i]);
                    setVar(f.count, double(f.i + 1));
                    ip = f.open + 1;
                } else {
                    ip = f.end + 1;
                    const Frame done = f;
                    st.removeLast();
                    endEach(done);
                }
                return true;
            }
            st.removeLast();
        }
        return false;
    };
    while (ip < to || (!st.isEmpty() && ip <= st.last().end && ip < pr.a.size())) {
        while (!st.isEmpty() && st.last().kind == Frame::Random && ip >= st.last().stopAt) {
            ip = st.last().end + 1;
            st.removeLast();
        }
        if (ip >= to && st.isEmpty()) break;
        if (ip >= pr.a.size()) break;
        const Action &a = pr.a[ip];
        const Def *d = pr.def[ip];
        if (!d) throw RunError{QStringLiteral("“%1” is an unknown action").arg(a.type)};
        const QString &t = a.type;

        if (!a.on) {
            if (d->block == Block::Open) ip = pr.end[ip] + 1;       // the whole block is off
            else if (d->block == Block::Mid) ip = pr.end[ip];       // end of the branch before it
            else if (d->block != Block::Close) ++ip;
            if (d->block != Block::Close) continue;
        }
        if (d->block != Block::Close) before(a);

        try {
            if (d->block == Block::None) {
                if (t == QLatin1String("flow.break") || t == QLatin1String("flow.continue")) {
                    if (a.p.value("cond").isObject() && !a.p.value("cond").toObject().isEmpty() && !test(Condition::fromJson(a.p.value("cond").toObject()))) {
                        ++ip;
                        continue;
                    }
                    while (!st.isEmpty() && st.last().kind != Frame::Repeat && st.last().kind != Frame::While && st.last().kind != Frame::Each) st.removeLast();
                    if (st.isEmpty()) throw StopRun{};  // outside a loop it ends the macro
                    if (t == QLatin1String("flow.break")) {
                        ip = st.last().end + 1;
                        const Frame done = st.last();
                        st.removeLast();
                        if (done.kind == Frame::Each) endEach(done);
                    } else ip = st.last().end;
                    continue;
                }
                if (t == QLatin1String("flow.goto")) {
                    const QString name = text(a.p, "name").trimmed().toLower();
                    const int target = pr.labels.value(name, -1);
                    if (target < 0) throw RunError{QStringLiteral("there's no label “%1”").arg(name)};
                    while (!st.isEmpty() && !(target > st.last().open && target < st.last().end)) st.removeLast();
                    if (pr.depth[target] != (st.isEmpty() ? 0 : pr.depth[st.last().open] + 1)) throw RunError{QStringLiteral("can't jump into the middle of a block")};
                    ip = target;
                    sleep(0);
                    continue;
                }
                if (t == QLatin1String("flow.return")) {
                    m_result = a.p.value("value").toString().trimmed().isEmpty() ? QVariant() : Expr::eval(a.p.value("value").toString(), *this);
                    throw Return{};
                }
                if (isFast && fast(pr.fast[ip])) {
                    ++ip;
                    continue;
                }
                // only input may be collected; anything else has to find what was sent before it already done
                const bool input = d->cat == QLatin1String("Keyboard") || d->cat == QLatin1String("Mouse");
                if (m_max && !input) flush();
                d->run(*this, a);
                if (m_max && m_batch.full()) flush();
                ++ip;
                continue;
            }
            if (d->block == Block::Open) {
                Frame f;
                f.kind = Frame::Group;
                f.open = ip;
                f.end = pr.end[ip];
                if (t == QLatin1String("flow.if")) {
                    f.kind = Frame::If;
                    int at = ip;
                    bool go = test(Condition::fromJson(a.p.value("cond").toObject()));
                    while (!go) {
                        at = pr.next[at];
                        const Action &m = pr.a[at];
                        if (m.type == QLatin1String("flow.end")) break;
                        if (!m.on) continue;
                        m_uid = m.uid;
                        go = m.type == QLatin1String("flow.else") || test(Condition::fromJson(m.p.value("cond").toObject()));
                    }
                    if (go) {
                        st.append(f);
                        ip = at + 1;
                    } else ip = f.end + 1;
                    continue;
                }
                if (t == QLatin1String("flow.repeat")) {
                    f.kind = Frame::Repeat;
                    f.var = raw(a.p, "var");
                    f.n = raw(a.p, "mode") == QLatin1String("forever") ? -1 : qint64(num(a.p, "n", 1));
                    if (f.n == 0) {
                        ip = f.end + 1;
                        continue;
                    }
                    f.i = 1;
                    if (!f.var.isEmpty()) setVar(f.var, double(f.i));
                } else if (t == QLatin1String("flow.while")) {
                    f.kind = Frame::While;
                    if (!test(Condition::fromJson(a.p.value("cond").toObject()))) {
                        ip = f.end + 1;
                        continue;
                    }
                } else if (t == QLatin1String("flow.foreach")) {
                    f.kind = Frame::Each;
                    f.var = raw(a.p, "var");
                    const QVariant l = Expr::eval(raw(a.p, "list"), *this);
                    f.list = l.typeId() == QMetaType::QVariantList ? l.toList() : QVariantList();
                    if (l.typeId() == qMetaTypeId<Table>()) {  // row by row
                        const Table tb = l.value<Table>();
                        for (int r = 0; r < tb.rows.size(); ++r) f.list.append(tb.row(r));
                    } else if (l.typeId() == QMetaType::QVariantMap) {
                        const QVariantMap m = l.toMap();
                        for (auto i = m.begin(); i != m.end(); ++i) f.list.append(QVariantMap{{QStringLiteral("key"), i.key()}, {QStringLiteral("value"), i.value()}});
                    } else if (f.list.isEmpty() && l.typeId() == QMetaType::QString && !l.toString().isEmpty())
                        for (const QString &s : l.toString().split(QLatin1Char('\n'))) f.list << s;
                    f.skip = raw(a.p, "fail") == QLatin1String("skip");
                    f.count = raw(a.p, "count");
                    f.failed = raw(a.p, "failed");
                    if (f.list.isEmpty()) {
                        endEach(f);
                        ip = f.end + 1;
                        continue;
                    }
                    setVar(f.var, f.list[0]);
                    setVar(f.count, 1.0);
                } else if (t == QLatin1String("flow.try")) f.kind = Frame::Try;
                else if (t == QLatin1String("flow.retry")) {
                    f.kind = Frame::Retry;
                    f.n = qMax<qint64>(1, qint64(num(a.p, "n", 3)));
                    f.i = 1;
                    f.wait = num(a.p, "wait", 2);
                    f.longer = flag(a.p, "longer");
                    f.var = QStringLiteral("attempt");
                    setVar(f.var, 1.0);
                }
                else if (t == QLatin1String("flow.random")) {
                    QVector<QPair<int, int>> options;  // each direct child is one
                    for (int k = ip + 1; k < f.end;) {
                        const int e = pr.end[k] > k ? pr.end[k] + 1 : k + 1;
                        if (pr.a[k].on) options.append({k, e});
                        k = e;
                    }
                    if (options.isEmpty()) {
                        ip = f.end + 1;
                        continue;
                    }
                    const auto o = options[QRandomGenerator::global()->bounded(int(options.size()))];
                    f.kind = Frame::Random;
                    f.stopAt = o.second;
                    st.append(f);
                    ip = o.first;
                    continue;
                }
                st.append(f);
                ++ip;
                continue;
            }
            if (d->block == Block::Mid) {  // reached from above: that branch is done
                ip = pr.end[ip];
                continue;
            }
            // Block::Close
            if (st.isEmpty() || st.last().end != ip) {
                ++ip;
                continue;
            }
            Frame &f = st.last();
            switch (f.kind) {
            case Frame::Repeat:
                again();
                if (f.n < 0 || f.i < f.n) {
                    ++f.i;
                    if (!f.var.isEmpty()) setVar(f.var, double(f.i));
                    ip = f.open + 1;
                    continue;
                }
                break;
            case Frame::While:
                again();
                m_uid = pr.a[f.open].uid;
                if (test(Condition::fromJson(pr.a[f.open].p.value("cond").toObject()))) {
                    ip = f.open + 1;
                    continue;
                }
                break;
            case Frame::Each:
                again();
                if (++f.i < f.list.size()) {
                    setVar(f.var, f.list[f.i]);
                    setVar(f.count, double(f.i + 1));
                    ip = f.open + 1;
                    continue;
                }
                endEach(f);
                break;
            default: break;
            }
            st.removeLast();
            ++ip;
        } catch (const LeaveLoop &) {
            while (!st.isEmpty() && st.last().kind != Frame::Repeat && st.last().kind != Frame::While && st.last().kind != Frame::Each) st.removeLast();
            if (st.isEmpty()) throw StopRun{};
            ip = st.last().end + 1;
            const Frame done = st.last();
            st.removeLast();
            if (done.kind == Frame::Each) endEach(done);
        } catch (const RunError &e) {
            if (!failed(e.text)) throw;
        } catch (const Expr::Error &e) {
            if (!failed(e.text)) throw;
        }
    }
}

void Run::runProgram(const std::shared_ptr<const Program> &p, int f, int t, const QVariantList &args, QVariant *result) {
    if (!p) throw RunError{QStringLiteral("that macro doesn't exist")};
    if (!p->error.isEmpty()) throw RunError{QStringLiteral("%1: %2").arg(p->name, p->error)};
    if (m_depth >= 40) throw RunError{QStringLiteral("macros call each other without end")};
    ++m_depth;
    {
        QMutexLocker l(&m_lock);
        Scope s;
        s.vars.insert(QStringLiteral("args"), args);
        m_scopes.append(s);
    }
    const QVariant outer = m_result;
    m_result = QVariant();
    // it has its own unit of time, and counts its frames from its own start
    const Playback *unit = m_unit;
    const bool inFrames = m_frames, wasLive = m_liveAt >= 0;
    const qint64 livePass = m_livePass;
    const qint64 dueWas = m_due, passAt = m_passAt, sinceStart = inFrames ? m_at - m_passFrame : 0;
    m_unit = &p->play;
    m_frames = p->play.frames;
    m_passAt = m_due;
    if (m_frames) {
        if (!inFrames) {
            m_per = 0;
            m_at = 0;
        }
        if (LiveFrames *l = live()) {
            if (m_liveAt < 0) joinLive(l);
            m_livePass = m_liveAt;
        } else if (m_liveAt >= 0) {
        ++unread;
        leaveLive();
    }
        period();
        m_passFrame = m_at = nextBeat();
        m_frame = 1;
    }
    auto done = [&] {
        m_unit = unit;
        m_frames = inFrames;
        m_passAt = passAt;
        LiveFrames *l = inFrames && wasLive ? live() : nullptr;
        if (l) {  // the pictures of the one that called it have gone on
            m_liveAt = qMax(m_liveAt, l->count());
            m_livePass = livePass;
            m_onLive = true;
            m_frame = int(m_liveAt - m_livePass) + 1;
        } else if (inFrames) {
            m_liveAt = -1;
            m_onLive = false;
            if (!p->play.frames) m_offBeat = true;
            const double per = period();
            m_at = nextBeat();
            m_passFrame = m_at - sinceStart - qRound64(double(m_due - dueWas) / per);
            m_frame = int(m_at - m_passFrame) + 1;
        }
        {
            QMutexLocker l(&m_lock);
            m_scopes.removeLast();
        }
        --m_depth;
        if (result) *result = m_result;
        m_result = outer;
    };
    try {
        interpret(*p, f, t < 0 ? int(p->a.size()) : t);
    } catch (const Return &) {
    } catch (...) {
        done();
        throw;
    }
    done();
}

// ------------------------------------------------------------------------------------------------- helpers
double Run::num(const QJsonObject &p, const char *key, double def) {
    const QJsonValue v = p.value(QLatin1String(key));
    if (v.isDouble()) return v.toDouble();
    if (v.isBool()) return v.toBool();
    const QString s = v.toString().trimmed();
    if (s.isEmpty()) return def;
    bool ok;
    const double d = s.toDouble(&ok);
    if (ok) return d;
    const QVariant r = Expr::eval(s.startsWith(QLatin1Char('{')) && s.endsWith(QLatin1Char('}')) ? s.mid(1, s.size() - 2) : s, *this);
    const double n = Expr::toNum(r, &ok);
    if (!ok) throw RunError{QStringLiteral("“%1” isn't a number").arg(Expr::toStr(r))};
    return n;
}

QString Run::text(const QJsonObject &p, const char *key) {
    const QJsonValue v = p.value(QLatin1String(key));
    if (v.isDouble()) return Expr::toStr(v.toDouble());
    return Expr::interpolate(v.toString(), *this);
}

bool Run::test(const Condition &c) {
    if (c.kind.isEmpty()) return true;
    flush();
    const Def *d = conditionDefs().find(c.kind);
    if (!d || !d->test) throw RunError{QStringLiteral("“%1” is an unknown condition").arg(c.kind)};
    return d->test(*this, c.p) != c.negate;
}

bool Run::testAll(const QVector<Condition> &cs) {
    for (const Condition &c : cs)
        if (!test(c)) return false;
    return true;
}

QVariant Run::var(const QString &name) {
    const QString n = name.toLower();
    {
        QMutexLocker l(&m_lock);
        const auto it = m_scopes.last().vars.constFind(n);
        if (it != m_scopes.last().vars.constEnd()) return *it;
    }
    QVariant v;
    if (host.global(n, &v)) return v;
    if (n == QLatin1String("clipboard")) return Win::clipText();
    if (n == QLatin1String("mousex")) return double(m_batch.cursor().x());
    if (n == QLatin1String("mousey")) return double(m_batch.cursor().y());
    if (n == QLatin1String("window")) return Win::title(Win::active());
    if (n == QLatin1String("app")) return Win::exeOf(Win::active());
    if (n == QLatin1String("pass")) return double(m_count);
    if (n == QLatin1String("frame")) return double(m_frames ? frame() : 1 + std::floor(double(qMax<qint64>(0, Clock::us() - m_passAt)) * fps() / 1e6));
    if (n == QLatin1String("fps")) return fps();
    if (n == QLatin1String("macro")) return prog ? prog->name : QString();
    throw Expr::Error{QStringLiteral("there's no variable “%1”").arg(name)};
}

void Run::setVar(const QString &name, const QVariant &v, bool global) {
    const QString n = name.trimmed().toLower();
    if (n.isEmpty()) return;
    for (int i = 0; i < n.size(); ++i)
        if (!(n[i].isLetter() || n[i] == QLatin1Char('_') || (i && n[i].isDigit()))) throw RunError{QStringLiteral("“%1” can't be a variable name").arg(name)};
    if (global) {
        if (!m_secrets.isEmpty()) {
            const QString s = Expr::toStr(v);
            if (mask(s) != s) throw RunError{QStringLiteral("a password isn't kept in a global variable")};
        }
        host.setGlobal(n, v);
        return;
    }
    QMutexLocker l(&m_lock);
    m_scopes.last().vars.insert(n, v);
}

bool Run::call(const QString &f, const QVariantList &a, QVariant &out, QString &err) {
    auto s = [&](int i) { return i < a.size() ? Expr::toStr(a[i]) : QString(); };
    auto n = [&](int i, double d = 0) { return i < a.size() ? Expr::toNum(a[i]) : d; };
    if (f == QLatin1String("pixel")) out = Screen::pixel(QPoint(int(n(0)), int(n(1)))).name().toUpper();
    else if (f == QLatin1String("keydown")) {
        const Keys::Code c = Keys::fromName(s(0));
        if (!c) err = QStringLiteral("“%1” isn't a key").arg(s(0));
        else out = host.keyDown(c);
    } else if (f == QLatin1String("clipboard")) out = Win::clipText();
    else if (f == QLatin1String("winactive")) out = Win::matches(Win::info(Win::active()), s(0));
    else if (f == QLatin1String("winexists")) out = Win::find(s(0)) != 0;
    else if (f == QLatin1String("wintitle")) out = Win::title(Win::find(s(0)));
    else if (f == QLatin1String("winx") || f == QLatin1String("winy") || f == QLatin1String("winw") || f == QLatin1String("winh")) {
        const QRect r = Win::info(Win::find(s(0))).rect;
        out = double(f.endsWith(QLatin1Char('x')) ? r.x() : f.endsWith(QLatin1Char('y')) ? r.y() : f.endsWith(QLatin1Char('w')) ? r.width() : r.height());
    } else if (f == QLatin1String("running")) out = Win::running(s(0));
    else if (f == QLatin1String("screenw")) out = double(Screen::desktop().width());
    else if (f == QLatin1String("screenh")) out = double(Screen::desktop().height());
    else if (f == QLatin1String("frames")) out = n(0) * 1000 / fps();
    else if (f == QLatin1String("idle")) out = double(Win::idleMs()) / 1000;
    else if (f == QLatin1String("battery")) out = double(Win::battery());
    else if (f == QLatin1String("volume")) out = Win::volume();
    else if (f == QLatin1String("mousex")) out = double(m_batch.cursor().x());
    else if (f == QLatin1String("mousey")) out = double(m_batch.cursor().y());
    else if (f == QLatin1String("profile")) out = host.command(QStringLiteral("profileName"), {}, this);
    else if (f == QLatin1String("layer")) out = host.command(QStringLiteral("layerName"), {}, this);
    else if (f == QLatin1String("isrunning")) {
        const auto p = host.program(s(0));
        out = p && host.isMacroRunning(p->macroId);
    } else if (f == QLatin1String("defined")) {
        QVariant v;
        QMutexLocker l(&m_lock);
        const bool local = m_scopes.last().vars.contains(s(0).toLower());
        l.unlock();
        out = local || host.global(s(0).toLower(), &v);
    } else return false;
    return true;
}

// ------------------------------------------------------------------------------------------------ time
double Run::fps() const {
    if (m_onLive && m_livePer > 0) return 1e6 / m_livePer;
    const double game = m_unit && !m_unit->fpsOwn ? host.gameFps() : 0;
    return game > 0 ? game : m_unit ? m_unit->fps : 60;
}

double Run::real(double t) const {
    if (m_frames) t = t * 1000 / fps();
    return t * 100 / qMax(0.01, speed.load());
}

double Run::period() {
    const double per = 1e6 / qBound(1.0, fps(), 2000.0);
    if (std::abs(per - m_per) > 0.01) {
        m_passFrame -= m_at;  // the frames of this pass go on counting
        m_at = 0;
        m_anchor = m_per > 0 ? qMax(m_due, Clock::us() - 1500) : m_due;
        m_per = per;
        m_offBeat = false;
    }
    return m_per;
}

qint64 Run::nextBeat() {
    const double per = m_per, now = double(Clock::us() - m_anchor), here = double(m_at) * per;
    qint64 at = m_at;
    if (m_offBeat) at = qMax(at, qint64(std::ceil(double(m_due - m_anchor) / per - 0.05)));
    // after an action that took its time too: what is held for two frames is held for two. Not when it was a game's
    // limit that made it wait; the frames after it stay what they are
    const double late = now - here - double(m_paced);
    if (late > qBound(1500.0, per / 2, 20000.0)) at = qMax(at, qint64(std::ceil(now / per - 0.05)));
    m_offBeat = false;
    m_paced = 0;
    return at;
}

// ------------------------------------------------------------------------------------------------ real pictures
LiveFrames *Run::live() const {
    if (!m_frames || m_max || !m_unit->fpsLive) return nullptr;
    LiveFrames *l = host.liveFrames();
    return l && l->live() ? l : nullptr;
}

void Run::joinLive(LiveFrames *l) {
    m_liveAt = l->count();
    m_livePass = m_liveAt - (m_frame - 1);
    m_livePer = l->period();
    m_onLive = true;
    m_offBeat = false;
    m_paced = 0;
}

// On with the beat of its own, from here.
void Run::leaveLive() {
    m_liveAt = -1;
    m_onLive = false;
    m_per = 0;
    m_at = 0;
    m_due = Clock::us();
    m_offBeat = false;
    m_paced = 0;
    period();
    m_passFrame = 1 - m_frame;
}

// Until a picture is there, and then a bit: the game takes its messages and looks at the keys when a picture begins, so what
// comes a third of it later is what it finds at the next one, every time.
bool Run::waitLive(LiveFrames *l, qint64 picture) {
    qint64 from = Clock::us();
    while (l->count() < picture) {
        const qint64 c = l->count();
        const qint64 stall = qMax(qint64(host.liveStallMs()) * 1000, qint64(6 * l->period()));
        const qint64 until = qMax(l->at(c), from) + stall;
        if (l->wait(c + 1, &stopSig, qMin(until, Clock::us() + 50000))) continue;
        check();
        if (m_paused) {
            check();
            from = Clock::us();
        }
        if (Clock::us() >= until) {
            ++frozen;
            return false;
        }
    }
    m_livePer = l->period();
    const qint64 due = l->at(picture) + qBound(qint64(600), qint64(l->period() * 0.3), qint64(6000));
    if (Clock::waitUntil(due, &stopSig)) check();
    const qint64 c = l->count();
    if (c > picture) {  // it came too late for that one
        missed += int(c - picture);
        picture = c;
    }
    m_liveAt = picture;
    m_due = Clock::us();
    m_frame = int(m_liveAt - m_livePass) + 1;
    return true;
}

void Run::sleepFrames(double n) {
    check();
    if (m_max) return;
    flush();
    const double scaled = n * 100 / qMax(0.01, speed.load());
    qint64 k = n > 0 ? qMax<qint64>(1, qRound64(scaled)) : 0;
    if (LiveFrames *l = live()) {
        if (m_liveAt < 0) joinLive(l);
        // an action that took its time: from the picture that is there now. Not when a game's limit made it wait
        else if (m_offBeat || m_paced <= 0) m_liveAt = qMax(m_liveAt, l->count());
        m_offBeat = false;
        m_paced = 0;
        if (k <= 0) return;
        const qint64 was = m_liveAt;
        if (waitLive(l, m_liveAt + k)) return;
        k = qMax<qint64>(1, k - qMax<qint64>(0, l->count() - was));  // what is left, without the game
        m_frame = int(qMax(was, l->count()) - m_livePass) + 1;
        leaveLive();
    } else if (m_liveAt >= 0) {
        ++unread;
        leaveLive();
    }
    const double per = period();
    m_at = nextBeat() + k;
    m_due = m_anchor + qRound64(double(m_at) * per);
    waitDue();
    m_frame = int(m_at - m_passFrame) + 1;
}

void Run::untilFrame(double n) {
    check();
    if (m_max) return;
    flush();
    if (!m_frames) {  // timed in ms: from when this pass began
        const qint64 due = m_passAt + qRound64((n - 1) * 1e6 / fps() * 100 / qMax(0.01, speed.load()));
        if (due > m_due) m_due = due;
        return waitDue();
    }
    const qint64 wanted = qRound64((qMax(1.0, n) - 1) * 100 / qMax(0.01, speed.load()));
    if (LiveFrames *l = live()) {
        if (m_liveAt < 0) joinLive(l);
        else if (m_offBeat || m_paced <= 0) m_liveAt = qMax(m_liveAt, l->count());
        m_offBeat = false;
        m_paced = 0;
        if (m_livePass + wanted <= m_liveAt) return;
        if (waitLive(l, m_livePass + wanted)) return;
        m_frame = int(qMax(m_liveAt, l->count()) - m_livePass) + 1;
        leaveLive();
    } else if (m_liveAt >= 0) {
        ++unread;
        leaveLive();
    }
    const double per = period();
    m_at = qMax(nextBeat(), m_passFrame + qRound64((qMax(1.0, n) - 1) * 100 / qMax(0.01, speed.load())));
    m_due = m_anchor + qRound64(double(m_at) * per);
    waitDue();
    m_frame = int(m_at - m_passFrame) + 1;
}

void Run::sleepMs(double ms) {
    if (m_max) return check();
    sleep(ms * 100 / qMax(0.01, speed.load()), false);
}

void Run::sleep(double ms, bool scaled) {
    if (scaled && m_frames) return sleepFrames(ms);
    check();
    if (m_max && scaled) return;
    flush();
    const qint64 now = Clock::us();
    // delays add up on their own clock, so the time the actions themselves take doesn't make the macro drift.
    // After a long action (waiting for a window, say) the clock starts again from now.
    if (now - m_due > 20000 || m_due - now > 1000) m_due = now;
    m_due += qint64(ms * 1000 * (scaled ? 100.0 / qMax(0.01, speed.load()) : 1));
    m_offBeat = true;
    waitDue();
}

void Run::waitDue() {
    // in slices, so that pausing works in the middle of a long wait
    while (Clock::us() < m_due) {
        const qint64 slice = qMin(m_due, Clock::us() + 100000);
        if (Clock::waitUntil(slice, &stopSig, slice == m_due)) check();
        if (m_paused) {
            const qint64 left = m_due - Clock::us();
            check();
            m_due = Clock::us() + qMax<qint64>(0, left);
        }
    }
    check();
}

bool Run::waitUntil(double timeoutMs, int everyMs, const std::function<bool()> &fn) {
    flush();
    const qint64 due = timeoutMs < 0 ? -1 : Clock::us() + qint64(timeoutMs * 1000);
    for (;;) {
        check();
        if (fn()) return true;
        const qint64 now = Clock::us();
        if (due >= 0 && now >= due) return false;
        qint64 next = now + qMax(1, everyMs) * 1000ll;
        if (due >= 0) next = qMin(next, due);
        Clock::waitUntil(next, &stopSig, false);
    }
}

void Run::press(Keys::Code c, bool down) {
    if (!c) return;
    if (Keys::isWheel(c)) {
        if (down) m_batch.button(c, true);
        return;
    }
    if (down) m_held.insert(c, 1);
    else m_held.remove(c);
    m_batch.press(c, down);
}

void Run::releaseAll() {
    for (auto it = m_held.constBegin(); it != m_held.constEnd(); ++it) m_batch.press(it.key(), false);
    m_held.clear();
    m_batch.flush();
}

void Run::tap(const Keys::Combo &c, double holdMs) {
    if (!c.valid()) throw RunError{QStringLiteral("no key was chosen")};
    const auto mods = c.modCodes();
    QVector<Keys::Code> mine;  // leave alone what the macro already holds
    for (const Keys::Code m : mods)
        if (!m_held.contains(m)) {
            press(m, true);
            mine.prepend(m);
        }
    const bool held = m_held.contains(c.code);
    press(c.code, true);
    if (holdMs > 0) sleep(holdMs);
    press(c.code, false);
    if (held) press(c.code, true);
    for (const Keys::Code m : mine) press(m, false);
}

void Run::type(const QString &s, double perCharMs) {
    if (perCharMs <= 0) {
        for (int i = 0; i < s.size(); i += 200) {
            check();
            m_batch.text(s.mid(i, 200));
        }
        return;
    }
    for (int i = 0; i < s.size(); ++i) {
        const int n = s[i].isHighSurrogate() && i + 1 < s.size() ? 2 : 1;
        m_batch.text(s.mid(i, n));
        i += n - 1;
        sleep(perCharMs);
    }
}

void Run::paste(const QString &s) {
    if (m_target) return type(s, 0);  // Ctrl+V would need the real Ctrl key held: the text itself, and the clipboard stays as it is
    const Win::ClipData old = Win::saveClip();
    if (!Win::setClipText(s)) throw RunError{QStringLiteral("the clipboard is busy")};
    tap(Keys::Combo::parse(QStringLiteral("Ctrl+V")), 0);
    const quint32 mine = Win::clipSerial();
    // the app reads the clipboard a moment later
    try {
        sleep(150, false);
    } catch (...) {
        if (Win::clipSerial() == mine) Win::restoreClip(old);
        throw;
    }
    if (Win::clipSerial() == mine) Win::restoreClip(old);
}

QPoint Run::where(const QJsonObject &p, const char *key, const char *relKey) {
    const QByteArray x = QByteArray(key) + 'x', y = QByteArray(key) + 'y';
    const QPoint pt(integer(p, x.constData()), integer(p, y.constData()));
    const QString rel = raw(p, relKey);
    if (rel == QLatin1String("window")) return pt + Win::info(front()).rect.topLeft();
    if (rel == QLatin1String("cursor")) return pt + m_batch.cursor();
    return pt;
}

void Run::moveTo(QPoint target, double ms, const QString &style) {
    if (m_max) ms = 0;
    const QPoint from = ms > 0 ? m_batch.cursor() : target;
    if (ms <= 0 || from == target) {
        m_batch.moveTo(target.x(), target.y());
        return;
    }
    const double dx = target.x() - from.x(), dy = target.y() - from.y(), dist = std::hypot(dx, dy);
    auto *rg = QRandomGenerator::global();
    // "curve": an arc to one side, the way a hand moves
    const double bend = style == QLatin1String("curve") ? dist * (rg->generateDouble() * 0.3 - 0.15) : 0;
    const double nx = dist > 0 ? -dy / dist : 0, ny = dist > 0 ? dx / dist : 0;
    const double total = real(ms);
    const int steps = qBound(1, int(total / 8), 4000);  // 125 a second
    for (int i = 1; i <= steps; ++i) {
        const double t = double(i) / steps;
        const double e = style == QLatin1String("linear") ? t : t * t * (3 - 2 * t);
        const double b = std::sin(t * M_PI) * bend;
        m_batch.moveTo(qRound(from.x() + dx * e + nx * b), qRound(from.y() + dy * e + ny * b));
        sleep(total / steps, false);
    }
    m_batch.moveTo(target.x(), target.y());
}
