#include "engine/keystats.h"

#include <algorithm>

void KeyStats::clear() { *this = KeyStats(); }

const KeyPress *KeyStats::find(int id) const {
    const auto it = std::lower_bound(m_p.begin(), m_p.end(), id, [](const KeyPress &p, int i) { return p.id < i; });
    return it != m_p.end() && it->id == id ? &*it : nullptr;
}

QVector<int> KeyStats::takeDirty() { return std::exchange(m_dirty, {}); }

bool KeyStats::put(const HookEvent &e) {
    if (e.type == HookEvent::From) {  // which device the last one came from
        if (!e.code || !e.down) return false;
        for (int i = int(m_p.size()) - 1; i >= qMax<qsizetype>(0, m_p.size() - 24); --i) {
            KeyPress &p = m_p[i];
            const bool same = p.code == e.code || (e.scan && (p.scan & 0x7f) == (e.scan & 0x7f) && Keys::kind(p.code) == Keys::Keyboard);
            if (!same || p.dev != -1 || p.how == 2) continue;
            if (p.repeats > 0 || e.us - p.down > 250000) return false;  // one of its repeats
            p.dev = e.dev;
            m_dirty.append(p.id);
            return true;
        }
        return false;
    }
    if (e.type != HookEvent::Seen || !e.code) return false;
    if (!e.down) {
        for (int i = int(m_p.size()) - 1; i >= 0; --i) {
            KeyPress &p = m_p[i];
            if (p.code != e.code || p.up) continue;
            p.up = e.us;
            m_up[e.code] = e.us;
            m_dirty.append(p.id);
            return true;
        }
        return false;
    }
    if (e.repeat) {
        for (int i = int(m_p.size()) - 1; i >= 0; --i) {
            KeyPress &p = m_p[i];
            if (p.code != e.code || p.up) continue;
            if (!p.repeats++) p.firstRepeat = e.us;
            p.lastRepeat = e.us;
            m_dirty.append(p.id);
            return true;
        }
        return false;
    }
    KeyPress p;
    p.id = m_next++;
    p.code = e.code;
    p.scan = e.scan;
    p.how = e.index;
    p.dev = e.index == 2 ? -3 : -1;
    p.down = e.us;
    if (Keys::isWheel(e.code)) p.up = e.us;
    p.gap = m_last ? e.us - m_last : -1;
    m_last = e.us;
    const auto up = m_up.constFind(e.code);
    if (up != m_up.constEnd()) p.rest = e.us - *up;
    p.bounce = p.rest >= 0 && p.rest < Bounce && !Keys::isWheel(e.code) && e.index != 2;
    if (m_p.size() >= Keep) m_p.remove(0, Keep / 4);
    m_p.append(p);
    m_dirty.append(p.id);
    return true;
}

KeyStats::Summary KeyStats::summary(qint64 now, int dev) const {
    Summary s;
    double sum = 0, gaps = 0;
    int ended = 0, gapN = 0;
    qint64 before = 0;
    QVector<QPair<qint64, int>> edges;
    QVector<qint64> starts;
    for (const KeyPress &p : m_p) {
        if (dev != -2 && p.dev != dev) continue;
        if (Keys::isWheel(p.code)) {
            ++s.wheel;
            continue;
        }
        ++s.presses;
        starts.append(p.down);
        if (before) {
            const double g = double(p.down - before) / 1000;
            if (g < 1500) {  // not a pause
                gaps += g;
                s.gapShortest = gapN++ ? qMin(s.gapShortest, g) : g;
            }
        }
        before = p.down;
        edges.append({p.down, 1});
        if (p.up) {
            edges.append({p.up, -1});
            const double h = double(p.up - p.down) / 1000;
            s.shortest = ended ? qMin(s.shortest, h) : h;
            s.longest = qMax(s.longest, h);
            sum += h;
            ++ended;
        } else ++s.held;
        if (p.bounce) {
            ++s.bounces;
            if (++s.bounced[p.code] > s.bounced.value(s.worst)) s.worst = p.code;
            if (!s.worst) s.worst = p.code;
        }
        if (p.repeats > 2) {
            s.repeatDelay = double(p.firstRepeat - p.down) / 1000;
            s.repeatRate = (p.repeats - 1) * 1e6 / double(qMax<qint64>(1, p.lastRepeat - p.firstRepeat));
        }
    }
    Q_UNUSED(now)
    if (ended) s.average = sum / ended;
    if (gapN) s.gapAverage = gaps / gapN;
    std::sort(edges.begin(), edges.end(), [](const auto &a, const auto &b) { return a.first != b.first ? a.first < b.first : a.second < b.second; });
    int at = 0;
    for (const auto &x : std::as_const(edges)) s.most = qMax(s.most, at += x.second);
    for (int i = 0, k = 0; i < starts.size(); ++i) {
        while (starts[i] - starts[k] >= 1000000) ++k;
        s.bestSecond = qMax(s.bestSecond, i - k + 1);
    }
    return s;
}

KeyStats::OfKey KeyStats::ofKey(Keys::Code c) const {
    OfKey o;
    double sum = 0;
    int n = 0;
    for (const KeyPress &p : m_p) {
        if (p.code != c) continue;
        ++o.presses;
        o.bounces += p.bounce;
        if (!p.up || Keys::isWheel(c)) continue;
        const double h = double(p.up - p.down) / 1000;
        o.shortest = n ? qMin(o.shortest, h) : h;
        sum += h;
        ++n;
    }
    if (n) o.average = sum / n;
    return o;
}
