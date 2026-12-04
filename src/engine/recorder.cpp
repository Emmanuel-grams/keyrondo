#include "engine/recorder.h"

#include <QCoreApplication>
#include <cmath>

#include "core/schema.h"
#include "engine/engine.h"
#include "engine/winutil.h"
#include "auto/uia.h"

QJsonObject RecordOptions::toJson() const {
    return {{"delays", int(delays)}, {"fixedMs", fixedMs}, {"moves", int(moves)}, {"window", window}, {"simplify", simplify},
            {"text", text}, {"names", names}, {"frames", frames}, {"keyboard", keyboard}, {"mouse", mouse}, {"countdown", countdown}, {"devices", QJsonArray::fromStringList(devices)}};
}

RecordOptions RecordOptions::fromJson(const QJsonObject &o) {
    RecordOptions r;
    if (o.isEmpty()) return r;
    r.delays = Delays(qBound(0, o.value("delays").toInt(), 2));
    r.fixedMs = qBound(0, o.value("fixedMs").toInt(50), 600000);
    r.moves = Moves(qBound(0, o.value("moves").toInt(1), 3));
    r.window = o.value("window").toBool();
    r.simplify = o.value("simplify").toBool(true);
    r.text = o.value("text").toBool();
    r.names = o.value("names").toBool();
    r.frames = o.value("frames").toBool();
    r.keyboard = o.value("keyboard").toBool(true);
    r.mouse = o.value("mouse").toBool(true);
    r.countdown = qBound(0, o.value("countdown").toInt(3), 60);
    for (const auto &x : o.value("devices").toArray()) r.devices << x.toString();
    return r;
}

Recorder::Recorder(Engine *e) : QObject(e), m_e(e) {
    m_names.setMaxThreadCount(1);
    m_names.setExpiryTimeout(5000);
}

// What a click lands on, if it's something with a name that can be found again; else nothing.
static QJsonObject clicked(QPoint p) {
    Uia::Info i;
    quintptr w = 0;
    if (!Uia::at(p, &i, &w) || !w || !i.enabled || (!i.rect.isEmpty() && !i.rect.contains(p))) return {};
    if (Win::info(Win::Hwnd(w)).pid == quint32(QCoreApplication::applicationPid())) return {};
    // where in it doesn't matter: a document, a picture or a pane is clicked by position
    static const QStringList kinds = {QStringLiteral("Button"), QStringLiteral("SplitButton"), QStringLiteral("Link"), QStringLiteral("CheckBox"), QStringLiteral("RadioButton"), QStringLiteral("MenuItem"),
                                      QStringLiteral("ListItem"), QStringLiteral("Tab"), QStringLiteral("TreeItem"), QStringLiteral("ComboBox"), QStringLiteral("Edit"), QStringLiteral("DataItem"), QStringLiteral("HeaderItem"), QStringLiteral("Text")};
    if (!kinds.contains(i.type)) return {};
    const Uia::Named n = Uia::nameFor(i, w);
    if (!n.ok() || n.win.isEmpty()) return {};
    return {{"win", n.win}, {"name", n.name}, {"type", n.type}, {"id", n.id}};
}

void Recorder::start(const RecordOptions &o) {
    if (m_active) return;
    m_o = o;
    m_events.clear();
    m_ignored.clear();
    m_active = true;
    m_started = Clock::us();
    m_conn = connect(m_e, &Engine::rawEvent, this, &Recorder::take, Qt::DirectConnection);
    m_mouse = -1;
    m_e->hook().setRecording(true, o.mouse && o.moves == RecordOptions::Path, o.mouse && o.moves == RecordOptions::RawMoves, !o.devices.isEmpty());
    emit changed();
}

// On the dispatcher's thread.
void Recorder::take(const HookEvent &e) {
    if (e.type == HookEvent::From) {
        if (!e.code) m_mouse = e.dev;
        return;
    }
    if (!m_o.devices.isEmpty()) {
        const int dev = e.type == HookEvent::Move ? m_mouse : e.dev;
        if (!m_e->hook().fits(dev, m_o.devices)) return;
    }
    const bool mouse = e.type == HookEvent::Move || e.type == HookEvent::Raw || Keys::kind(e.code) == Keys::Mouse;
    if (mouse ? !m_o.mouse : !m_o.keyboard) return;
    if (e.repeat || e.us < m_started) return;
    if (e.type == HookEvent::Key && mouse) {
        // clicks on Keyrondo itself (the Stop button) aren't part of the macro
        if (e.down && Win::info(Win::at(QPoint(e.x, e.y))).pid == quint32(QCoreApplication::applicationPid())) {
            m_ignored.insert(e.code);
            return;
        }
        if (!e.down && m_ignored.remove(e.code)) return;
    }
    Recorded r;
    r.e = e;
    if (e.type == HookEvent::Key && !mouse && e.down && m_o.text) r.text = Engine::charOf(e);
    if (mouse && m_o.window && e.type != HookEvent::Raw) r.origin = Win::info(Win::active()).rect.topLeft();
    QMutexLocker l(&m_lock);
    m_events.append(r);
    if (m_o.names && e.type == HookEvent::Key && e.down && e.code == Keys::mouse(Keys::LButton)) {
        // UI Automation asks the program, which can take a moment: not on this thread
        const int index = int(m_events.size()) - 1, gen = m_gen;
        const QPoint p(e.x, e.y);
        m_names.start([this, index, gen, p] {
            const QJsonObject el = clicked(p);
            QMutexLocker l(&m_lock);
            if (gen == m_gen && index < m_events.size()) m_events[index].el = el;
        });
    }
}

Actions Recorder::stop() {
    if (!m_active) return {};
    disconnect(m_conn);
    m_e->hook().setRecording(false, false, false);
    m_active = false;
    m_names.waitForDone(2500);  // the last clicks' names; one that takes longer stays a click by position
    QMutexLocker l(&m_lock);
    ++m_gen;
    const Actions a = build(m_events, m_o);
    m_events.clear();
    l.unlock();
    emit changed();
    return a;
}

int Recorder::count() const {
    QMutexLocker l(&m_lock);
    int n = 0;
    for (const Recorded &r : m_events) n += r.e.type == HookEvent::Key && r.e.down;
    return n;
}

qint64 Recorder::elapsedMs() const { return m_active ? (Clock::us() - m_started) / 1000 : 0; }

// Ramer-Douglas-Peucker: the fewest points that keep the path's shape.
QVector<QPointF> Recorder::simplify(const QVector<QPointF> &p, double eps, QVector<int> *kept) {
    QVector<char> keep(p.size(), 0);
    QVector<QPair<int, int>> todo;
    if (!p.isEmpty()) keep.first() = keep.last() = 1;
    if (p.size() > 2) todo.append({0, int(p.size()) - 1});
    while (!todo.isEmpty()) {
        const auto [a, b] = todo.takeLast();
        const QPointF d = p[b] - p[a];
        const double len = std::hypot(d.x(), d.y());
        int far = -1;
        double dist = eps;
        for (int i = a + 1; i < b; ++i) {
            const QPointF q = p[i] - p[a];
            const double t = len > 0 ? qBound(0.0, (q.x() * d.x() + q.y() * d.y()) / (len * len), 1.0) : 0;
            const double e = std::hypot(q.x() - t * d.x(), q.y() - t * d.y());
            if (e > dist) dist = e, far = i;
        }
        if (far < 0) continue;
        keep[far] = 1;
        todo.append({a, far});
        todo.append({far, b});
    }
    QVector<QPointF> out;
    for (int i = 0; i < p.size(); ++i)
        if (keep[i]) {
            out.append(p[i]);
            if (kept) kept->append(i);
        }
    return out;
}

namespace {
struct Step {
    qint64 t = 0, end = 0;  // microseconds
    Action a;
    Keys::Code code = 0;
    QString text;
    QPoint pos;
    quint8 mods = 0;
    QJsonObject el;  // what was clicked, by name
};
}  // namespace

static QString buttonOf(Keys::Code c) { return Keys::name(c); }

static QJsonObject pointJson(QPoint p) { return {{"x", p.x()}, {"y", p.y()}}; }

Actions Recorder::build(const QVector<Recorded> &events, const RecordOptions &o) {
    QVector<Step> steps;
    const QString rel = o.window ? QStringLiteral("window") : QStringLiteral("screen");
    QPoint last(INT_MIN, INT_MIN);
    QSet<Keys::Code> open;  // pressed within the recording
    auto add = [&](qint64 t, qint64 end, const Action &a) -> Step & {
        steps.append(Step());
        Step &s = steps.last();
        s.t = t;
        s.end = end;
        s.a = a;
        return s;
    };

    // ---- one step per event
    for (int i = 0; i < events.size(); ++i) {
        const HookEvent &e = events[i].e;
        const QPoint pos = QPoint(e.x, e.y) - events[i].origin;
        if (e.type == HookEvent::Move || e.type == HookEvent::Raw) {
            int k = i;
            QVector<QPointF> pts;
            QVector<qint64> ts;
            for (; k < events.size() && events[k].e.type == e.type && (k == i || events[k].e.us - events[k - 1].e.us < 400000); ++k) {
                const QPointF q = QPointF(events[k].e.x, events[k].e.y) - (e.type == HookEvent::Move ? QPointF(events[k].origin) : QPointF());
                if (e.type == HookEvent::Raw && !ts.isEmpty() && events[k].e.us - ts.last() < 7000) pts.last() += q;  // 144 a second is plenty
                else {
                    pts.append(q);
                    ts.append(events[k].e.us);
                }
            }
            QString path;
            qint64 prev = ts.first();
            auto point = [&](int n) {
                path += QStringLiteral("%1,%2,%3;").arg(QString::number(double(ts[n] - prev) / 1000, 'f', 1)).arg(qRound(pts[n].x())).arg(qRound(pts[n].y()));
                prev = ts[n];
            };
            if (e.type == HookEvent::Raw)
                for (int n = 0; n < pts.size(); ++n) point(n);
            else {
                QVector<int> kept;
                simplify(pts, 1.5, &kept);
                int lastKept = -1;
                for (int n = 0; n < pts.size(); ++n) {  // also one every 40 ms, so that the speed is kept as well
                    const bool want = kept.contains(n) || lastKept < 0 || ts[n] - ts[lastKept] >= 40000;
                    if (!want) continue;
                    point(n);
                    lastKept = n;
                }
                last = pts.last().toPoint();
            }
            add(ts.first(), ts.last(), Action(QStringLiteral("mouse.path"), {{"rel", e.type == HookEvent::Raw ? QStringLiteral("raw") : rel}, {"path", path}}));
            i = k - 1;
            continue;
        }
        if (e.type != HookEvent::Key) continue;
        if (Keys::kind(e.code) == Keys::Mouse) {
            if (!e.down) {
                if (Keys::isWheel(e.code) || !open.remove(e.code)) continue;
            }
            if (o.moves == RecordOptions::Clicks && pos != last) {
                add(e.us, e.us, makeAction(QStringLiteral("mouse.move"), {{"x", pos.x()}, {"y", pos.y()}, {"rel", rel}})).pos = pos;
                last = pos;
            }
            if (Keys::isWheel(e.code)) {
                const QString dir = e.code == Keys::mouse(Keys::WheelUp) ? QStringLiteral("up") : e.code == Keys::mouse(Keys::WheelDown) ? QStringLiteral("down")
                                  : e.code == Keys::mouse(Keys::WheelLeft) ? QStringLiteral("left") : QStringLiteral("right");
                if (!steps.isEmpty() && steps.last().a.type == QLatin1String("mouse.scroll") && steps.last().a.p.value("dir").toString() == dir && e.us - steps.last().end < 250000) {
                    Step &s = steps.last();
                    const int n = s.a.p.value("n").toInt() + 1;
                    s.end = e.us;
                    s.a.p["n"] = n;
                    s.a.p["gap"] = double(qRound(double(s.end - s.t) / 1000 / (n - 1)));
                } else add(e.us, e.us, Action(QStringLiteral("mouse.scroll"), {{"dir", dir}, {"n", 1}, {"gap", 15}}));
                continue;
            }
            if (e.down) open.insert(e.code);
            Step &s = add(e.us, e.us, Action(e.down ? QStringLiteral("mouse.down") : QStringLiteral("mouse.up"), {{"button", buttonOf(e.code)}}));
            s.code = e.code;
            s.pos = pos;
            if (e.down) s.el = events[i].el;
            continue;
        }
        if (!e.down && !open.remove(e.code)) continue;  // it was already down when recording began
        if (e.down) open.insert(e.code);
        Step &s = add(e.us, e.us, Action(e.down ? QStringLiteral("key.down") : QStringLiteral("key.up"), {{"key", Keys::name(e.code)}}));
        s.code = e.code;
        s.text = events[i].text;
        s.mods = e.mods;
    }
    // ---- keys still held at the end belong to the hotkey that stopped the recording
    for (int i = int(steps.size()) - 1; i >= 0; --i)
        if (steps[i].a.type.endsWith(QLatin1String(".down")) && open.contains(steps[i].code)) {
            bool later = false;
            for (int k = i + 1; k < steps.size(); ++k) later |= steps[k].code == steps[i].code;
            if (!later) steps.removeAt(i);
        }

    // ---- press + release → one action
    if (o.simplify) {
        for (int i = 0; i < steps.size(); ++i) {
            if (steps[i].a.type == QLatin1String("key.down")) {
                // modifiers, one key, and everything let go again: "Ctrl+Shift+S"
                int k = i;
                quint8 mods = 0;
                QSet<Keys::Code> held;
                while (k < steps.size() && steps[k].a.type == QLatin1String("key.down") && Keys::modOf(steps[k].code) && !held.contains(steps[k].code)) {
                    mods |= Keys::modOf(steps[k].code);
                    held.insert(steps[k].code);
                    ++k;
                }
                if (k + 1 < steps.size() && steps[k].a.type == QLatin1String("key.down") && steps[k + 1].a.type == QLatin1String("key.up") && steps[k + 1].code == steps[k].code) {
                    int z = k + 2;
                    QSet<Keys::Code> left = held;
                    while (z < steps.size() && !left.isEmpty() && steps[z].a.type == QLatin1String("key.up") && left.remove(steps[z].code)) ++z;
                    if (left.isEmpty()) {
                        Keys::Combo c;
                        c.mods = mods;
                        c.code = steps[k].code;
                        Step s = steps[k];
                        s.end = steps[k + 1].t;
                        s.a = makeAction(QStringLiteral("key.tap"), {{"keys", c.toString()}, {"hold", double(qRound(double(steps[k + 1].t - steps[k].t) / 1000))}});
                        if (mods) s.t = steps[k].t;
                        steps.remove(i, z - i);
                        steps.insert(i, s);
                        continue;
                    }
                }
                if (held.size() == 1 && i + 1 < steps.size() && steps[i + 1].a.type == QLatin1String("key.up") && steps[i + 1].code == steps[i].code) {  // a modifier on its own
                    Step &s = steps[i];
                    s.end = steps[i + 1].t;
                    s.a = makeAction(QStringLiteral("key.tap"), {{"keys", Keys::name(s.code)}, {"hold", double(qRound(double(s.end - s.t) / 1000))}});
                    steps.removeAt(i + 1);
                }
            } else if (steps[i].a.type == QLatin1String("mouse.down") && i + 1 < steps.size() && steps[i + 1].a.type == QLatin1String("mouse.up") && steps[i + 1].code == steps[i].code) {
                Step &s = steps[i];
                s.end = steps[i + 1].t;
                QJsonObject p{{"button", buttonOf(s.code)}, {"hold", double(qRound(double(s.end - s.t) / 1000))}};
                if (i > 0 && steps[i - 1].a.type == QLatin1String("mouse.move") && o.moves == RecordOptions::Clicks) {
                    p["at"] = QStringLiteral("point");
                    p["rel"] = rel;
                    const QJsonObject q = pointJson(steps[i - 1].pos);
                    p["x"] = q["x"];
                    p["y"] = q["y"];
                }
                s.a = makeAction(QStringLiteral("mouse.click"), p);
                steps.removeAt(i + 1);
                if (p.contains(QStringLiteral("at"))) {
                    steps.removeAt(i - 1);
                    --i;
                }
                // a second click in the same place soon after: a double click
                if (i > 0 && steps[i - 1].a.type == QLatin1String("mouse.click") && steps[i - 1].code == steps[i].code && !steps[i].a.p.value("at").toString().startsWith(QLatin1String("point")) &&
                    steps[i].t - steps[i - 1].t < 500000 && (steps[i].pos - steps[i - 1].pos).manhattanLength() < 6) {
                    Step &f = steps[i - 1];
                    f.a.p["times"] = f.a.p.value("times").toInt(1) + 1;
                    f.a.p["gap"] = double(qRound(double(steps[i].t - f.end) / 1000));
                    f.end = steps[i].end;
                    steps.removeAt(i);
                    --i;
                }
            }
        }
    }
    // ---- a click on a button or link: by its name, so that it's found wherever it is then
    if (o.names)
        for (Step &s : steps) {
            if (s.a.type != QLatin1String("mouse.click") || s.el.isEmpty() || s.a.p.value("button").toString() != buttonOf(Keys::mouse(Keys::LButton)) || s.a.p.value("times").toInt(1) > 1) continue;
            s.a = makeAction(QStringLiteral("ui.click"), {{"win", s.el.value("win")}, {"name", s.el.value("name")}, {"type", s.el.value("type")}, {"id", s.el.value("id")}, {"how", QStringLiteral("click")}, {"timeout", 5}});
        }
    // ---- typing → text
    if (o.text) {
        QVector<Step> out;
        for (int i = 0; i < steps.size(); ++i) {
            const Step &s = steps[i];
            const bool typed = s.a.type == QLatin1String("key.tap") && !s.text.isEmpty() && s.text[0].isPrint() && !(s.mods & ~Keys::Shift);
            if (typed && !out.isEmpty() && out.last().a.type == QLatin1String("text.type") && s.t - out.last().end < 2000000) {
                out.last().a.p["text"] = out.last().a.p.value("text").toString() + (s.text == QLatin1String("{") ? QStringLiteral("{{") : s.text == QLatin1String("}") ? QStringLiteral("}}") : s.text);
                out.last().end = s.end;
            } else if (typed) {
                Step x = s;
                x.a = makeAction(QStringLiteral("text.type"), {{"text", s.text == QLatin1String("{") ? QStringLiteral("{{") : s.text == QLatin1String("}") ? QStringLiteral("}}") : s.text}});
                out.append(x);
            } else out.append(s);
        }
        steps = out;
    }

    // ---- with the time between them
    Actions out;
    qint64 clock = steps.isEmpty() ? 0 : steps.first().t;
    for (const Step &s : std::as_const(steps)) {
        const int ms = qRound(double(s.t - clock) / 1000);
        if (!out.isEmpty()) {
            if (o.delays == RecordOptions::Exact && ms > 0) out.append(makeAction(QStringLiteral("delay"), {{"ms", ms}}));
            else if (o.delays == RecordOptions::Fixed && o.fixedMs > 0 && s.a.type != QLatin1String("mouse.move")) out.append(makeAction(QStringLiteral("delay"), {{"ms", o.fixedMs}}));
        }
        Action a = s.a;
        if (o.delays == RecordOptions::None || o.delays == RecordOptions::Fixed) {
            if (a.p.contains(QStringLiteral("hold"))) a.p["hold"] = o.delays == RecordOptions::None ? 0 : o.fixedMs;
        }
        out.append(a);
        clock = qMax(s.end, s.t);
    }
    return out;
}
