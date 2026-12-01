#include <QVarLengthArray>
#include <algorithm>
#include <cmath>

#include "engine/gametest.h"

// What the picture may be off by and still count as the same, and from when on a cell moves on its own.
static constexpr int Margin = 9, Quiet = 26;
static constexpr int SlowHold = 90000;
static constexpr int MostSteps = 12;

static const int steps[] = {400, 700, 1000, 1400, 2000, 2600, 3400, 4200, 5000, 6000, 7000, 8000, 9000, 10500, 12000, 13500, 15000, 17000, 18500, 21000, 24000,
                            27000, 30000, 33500, 36000, 40000, 46000, 55000, 66000, 80000, 100000, 130000, 170000, 220000, 300000};

// ------------------------------------------------------------------------------------------------ look
static int at(const QVector<int> &sorted, double part) { return sorted.isEmpty() ? 0 : sorted[qBound(0, int(std::ceil(sorted.size() * part)) - 1, int(sorted.size()) - 1)]; }

GameLook GameLook::from(QVector<int> frames, QVector<int> pumps) {
    GameLook l;
    if (frames.size() >= 8) {
        std::sort(frames.begin(), frames.end());
        l.frameMed = at(frames, 0.5);
        l.frame95 = at(frames, 0.95);
    }
    // while the game still takes messages it answers at once; what counts is how long the waits in between are
    pumps.removeIf([](int us) { return us < 1500; });
    if (pumps.size() >= 8) {
        std::sort(pumps.begin(), pumps.end());
        l.pumpMed = at(pumps, 0.5);
        l.pump95 = at(pumps, 0.95);
    }
    return l;
}

int GameLook::estimate() const { return slow() > 0 ? GameProbe::safe(slow()) : 0; }

// ------------------------------------------------------------------------------------------------ small things
int GameProbe::rnd(int n) {
    m_seed ^= m_seed << 13;
    m_seed ^= m_seed >> 17;
    m_seed ^= m_seed << 5;
    return n > 0 ? int(m_seed % quint32(n)) : 0;
}

void GameProbe::step(int percent, const QString &what) {
    if (m_progress) m_progress(percent, what);
}

void GameProbe::wait(qint64 us) {
    if (!m_p.waitUntil(m_p.now() + us)) throw Halt{QStringLiteral("stopped")};
}

void GameProbe::press(bool back, qint64 hold) {
    m_p.key(back, true);
    try {
        wait(hold);
    } catch (...) {
        m_p.key(back, false);
        throw;
    }
    m_p.key(back, false);
}

GameProbe::State GameProbe::collect(int shots, qint64 every) {
    State s;
    for (int i = 0; i < shots; ++i) {
        const Shot &x = m_p.shot();
        if (!i) s.lo = s.hi = x.px;
        else {
            if (x.px.size() != s.lo.size()) throw Halt{QStringLiteral("The game's window changed its size.")};
            for (int k = 0; k < x.px.size(); ++k) {
                s.lo[k] = qMin(s.lo[k], x.px[k]);
                s.hi[k] = qMax(s.hi[k], x.px[k]);
            }
        }
        wait(every);
    }
    return s;
}

int GameProbe::changed(const Shot &a, const Shot &b) const {
    if (a.px.size() != b.px.size()) throw Halt{QStringLiteral("The game's window changed its size.")};
    int n = 0;
    for (int k = 0; k + 2 < a.px.size(); k += 3)
        if (std::abs(a.px[k] - b.px[k]) > 2 * Margin || std::abs(a.px[k + 1] - b.px[k + 1]) > 2 * Margin || std::abs(a.px[k + 2] - b.px[k + 2]) > 2 * Margin) ++n;
    return n;
}

// Until the picture is as calm as it was at first: whatever the key does has an animation more often than not.
void GameProbe::settle() {
    wait(150000);
    const qint64 end = m_p.now() + 1500000;
    Shot a = m_p.shot();
    int calm = 0;
    while (m_p.now() < end) {
        wait(70000);
        const Shot &b = m_p.shot();
        calm = changed(a, b) <= m_noise ? calm + 1 : 0;
        if (calm >= 2) return;
        a = b;
    }
}

// ------------------------------------------------------------------------------------------------ learning
// Presses the key slowly and remembers what every step looks like.
void GameProbe::learn() {
    step(6, QStringLiteral("Learning what the key does"));
    {
        Shot a = m_p.shot();
        for (int i = 0; i < 6; ++i) {
            wait(70000);
            const Shot &b = m_p.shot();
            m_noise = qMax(m_noise, changed(a, b));
            a = b;
        }
        m_noise = m_noise * 13 / 10 + 3;
    }
    QVector<State> st{collect(8, 110000)};
    const int cells = int(st[0].lo.size() / 3);
    QVector<char> quiet(cells, 1);
    const auto look = [&](const State &s) {
        for (int c = 0; c < cells; ++c)
            for (int k = 3 * c; k < 3 * c + 3; ++k)
                if (s.hi[k] - s.lo[k] > Quiet) quiet[c] = 0;
    };
    const auto apart = [&](const State &a, const State &b, int c) {
        for (int k = 3 * c; k < 3 * c + 3; ++k)
            if (int(a.lo[k]) > int(b.hi[k]) + 2 * Margin || int(b.lo[k]) > int(a.hi[k]) + 2 * Margin) return true;
        return false;
    };
    look(st[0]);
    QVector<QVector<int>> d;
    int period = 0, last = 0;
    for (int k = 1; k <= MostSteps; ++k) {
        press(false, SlowHold);
        settle();
        st.append(collect(6, 95000));
        look(st.last());
        step(6 + 2 * k, QStringLiteral("Learning what the key does"));
        d = QVector<QVector<int>>(k + 1, QVector<int>(k + 1, 0));
        for (int a = 0; a <= k; ++a)
            for (int b = 0; b < a; ++b) {
                int n = 0;
                for (int c = 0; c < cells; ++c) n += quiet[c] && apart(st[a], st[b], c);
                d[a][b] = d[b][a] = n;
            }
        QVector<int> one;  // how much a single press changes
        for (int a = 1; a <= k; ++a) one.append(d[a][a - 1]);
        std::sort(one.begin(), one.end());
        const int usual = one[one.size() / 2], most = one.last();
        if (k == 3 && most < 4) throw Halt{QStringLiteral("The key changes nothing on the screen. Go to where it does something you can see, and try again.")};
        if (usual < 4) continue;
        const auto same = [&](int a, int b) { return d[a][b] * 10 < usual * 3; };
        for (int p = 2; p < k && !period; ++p) {
            if (k < (p == 2 ? 4 : p + 1)) break;
            bool ok = true;
            for (int j = p; j <= k && ok; ++j) ok = same(j, j - p);
            for (int j = 1; j < p && ok; ++j) ok = !same(0, j);
            if (ok) period = p;
        }
        if (period) break;
        if (k >= 2 && same(k, k - 1)) {  // the end of a menu
            last = k - 1;
            st.removeLast();
            break;
        }
        last = k;
    }
    if (period) {
        m_round = true;
        m_n = period;
        m_cur = int(st.size() - 1) % period;
        for (int i = int(st.size()) - 1; i >= period; --i) {
            State &s = st[i % period];
            for (int k = 0; k < s.lo.size(); ++k) {
                s.lo[k] = qMin(s.lo[k], st[i].lo[k]);
                s.hi[k] = qMax(s.hi[k], st[i].hi[k]);
            }
        }
        st.resize(period);
    } else {
        if (!m_back) throw Halt{QStringLiteral("What the key does doesn't come back after %1 presses. Choose a key that goes round, or one together with a key that undoes it.").arg(st.size() - 1)};
        if (last < 3) throw Halt{QStringLiteral("The key only does something %1 times. The test needs at least three steps, for example letters in a chat box or entries of a menu.").arg(last)};
        m_n = int(st.size());
        m_cur = m_n - 1;
    }
    m_states = st;
    QRect box;
    for (int c = 0; c < cells; ++c) {
        if (!quiet[c]) continue;
        bool tells = false;
        for (int a = 0; a < m_n && !tells; ++a)
            for (int b = 0; b < a && !tells; ++b) tells = apart(st[a], st[b], c);
        if (tells) m_cells.append(c);
    }
    if (m_cells.size() > 24000) {  // the whole screen: a part of it will do
        QVector<int> some;
        const int every = int(m_cells.size() / 24000) + 1;
        for (int i = 0; i < m_cells.size(); i += every) some.append(m_cells[i]);
        m_cells = some;
    }
    m_sep = QVector<QVector<int>>(m_n, QVector<int>(m_n, 0));
    int least = 1 << 30;
    for (int a = 0; a < m_n; ++a)
        for (int b = 0; b < a; ++b) {
            int n = 0;
            for (const int c : std::as_const(m_cells)) n += apart(st[a], st[b], c);
            m_sep[a][b] = m_sep[b][a] = n;
            least = qMin(least, n);
        }
    if (least < 4) throw Halt{QStringLiteral("What the key changes is too small, or the picture moves too much to tell. Try a place that is calmer.")};
    const Shot &s = m_p.shot();
    for (const int c : std::as_const(m_cells)) box |= QRect(c % s.w, c / s.w, 1, 1);
    m_p.region(box);
    log += QStringLiteral("%1 %2, %3 cells, at least %4 apart, noise %5\n").arg(m_round ? QStringLiteral("round") : QStringLiteral("steps")).arg(m_n).arg(m_cells.size()).arg(least).arg(m_noise);
    int wrong = 0;
    for (int i = 0; i < 8; ++i) {
        wrong += classify(m_p.shot()) != m_cur;
        wait(140000);
    }
    if (wrong > 2) throw Halt{QStringLiteral("The picture changes too much by itself. Try a place that is calmer, for example a menu.")};
}

// Which step the picture shows; -1: none of them.
int GameProbe::classify(const Shot &s) const {
    QVarLengthArray<int, 16> miss(m_n);
    std::fill(miss.begin(), miss.end(), 0);
    for (const int c : m_cells)
        for (int i = 0; i < m_n; ++i) {
            const State &x = m_states[i];
            for (int k = 3 * c; k < 3 * c + 3; ++k)
                if (int(s.px[k]) < int(x.lo[k]) - Margin || int(s.px[k]) > int(x.hi[k]) + Margin) {
                    ++miss[i];
                    break;
                }
        }
    int best = 0, second = -1;
    for (int i = 1; i < m_n; ++i)
        if (miss[i] < miss[best]) best = i;
    for (int i = 0; i < m_n; ++i)
        if (i != best && (second < 0 || miss[i] < miss[second])) second = i;
    return miss[best] * 10 <= 3 * m_sep[best][second] && miss[best] * 2 < miss[second] ? best : -1;
}

// Until nothing changes any more.
GameProbe::Seen GameProbe::watch(qint64 quiet, qint64 most) {
    const qint64 from = m_p.now();
    Seen s{classify(m_p.shot()), from};
    for (;;) {
        wait(8000);
        const int c = classify(m_p.shot());
        const qint64 t = m_p.now();
        if (c != s.state) s = {c, t};
        if (t - s.changed >= quiet || t - from > most) return s;
    }
}

void GameProbe::toStart() {
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (m_cur == 0) return;
        for (int i = 0; i < m_cur; ++i) {
            press(true, 60000);
            wait(85000);
        }
        const Seen s = watch(qMax<qint64>(250000, m_lag * 3 / 2), 2500000);
        m_cur = s.state < 0 ? 1 : s.state;
    }
    throw Halt{QStringLiteral("The second key doesn't undo what the first one does.")};
}

// ------------------------------------------------------------------------------------------------ measuring
GameProbe::Verdict GameProbe::burst(int n, int hold, int gap, int jitterHold, int jitterGap) {
    if (!m_round) {
        toStart();
        n = qMin(n, m_n - 1);
    }
    for (int i = 0; i < n; ++i) {
        press(false, hold + rnd(jitterHold));
        wait(gap + rnd(jitterGap));
    }
    const qint64 end = m_p.now();
    Seen s = watch(qMax<qint64>(220000, m_lag * 8 / 5 + 80000), 2500000);
    for (int i = 0; s.state < 0 && i < 4; ++i) {  // something was in the way
        wait(350000);
        s = watch(250000, 1200000);
    }
    if (s.state < 0) {
        if (++m_unclear > 3) throw Halt{QStringLiteral("The picture changed in a way that has nothing to do with the key. Try a place that is calmer.")};
        if (!m_round) {
            m_cur = 1;
            return Unclear;
        }
        throw Halt{QStringLiteral("The picture changed in a way that has nothing to do with the key. Try a place that is calmer.")};
    }
    const int expected = m_round ? (m_cur + n) % m_n : m_cur + n;
    const bool late = s.changed - end > m_lag + qMax(150000, 3 * m_look.usual());  // it's still working through them
    m_cur = s.state;
    return s.state == expected && !late ? Right : Wrong;
}

bool GameProbe::good(int hold, int gap, int bursts, int jitterHold, int jitterGap, int atLeastUs) {
    bool ok = true;
    int sent = 0;
    for (int b = 0; b < bursts && ok; ++b) {
        int n = qBound(7, atLeastUs / qMax(1, hold + gap), 160);
        if (m_round) {
            n += rnd(m_n);
            if (n % m_n == 0) ++n;  // when none arrives, that has to show
        }
        const Verdict v = burst(n, hold, gap, jitterHold, jitterGap);
        if (v == Unclear) {
            --b;
            continue;
        }
        sent += n;
        ok = v == Right;
    }
    log += QStringLiteral("down %1 ms, up %2 ms, %3 presses: %4\n").arg(hold / 1000.0).arg(gap / 1000.0).arg(sent).arg(ok ? QStringLiteral("all arrived") : QStringLiteral("not all"));
    return ok;
}

QString GameProbe::run(GameFound *f) {
    try {
        learn();
        f->steps = m_n;
        f->round = m_round;
        f->limit = floorUs();

        // how long it takes until a press shows
        step(30, QStringLiteral("Measuring how quickly it reacts"));
        QVector<qint64> lags;
        for (int i = 0; i < 3; ++i) {
            if (!m_round) toStart();
            const qint64 t = m_p.now();
            press(false, 60000);
            const Seen s = watch(600000, 2500000);
            if (s.state >= 0 && s.state != m_cur) lags.append(s.changed - t);
            if (s.state >= 0) m_cur = s.state;
        }
        if (lags.isEmpty()) throw Halt{QStringLiteral("Single presses don't show reliably. Try a place that is calmer, or another key.")};
        std::sort(lags.begin(), lags.end());
        m_lag = lags[lags.size() / 2];
        f->lag = int(m_lag / 1000);

        // a speed at which everything arrives
        int base = 0;
        for (const int us : {60000, 100000, 170000, 300000}) {
            step(36, QStringLiteral("Looking for a speed that surely works"));
            if (good(us, us, 2, 0, 0, 0)) {
                base = us;
                break;
            }
        }
        if (!base) throw Halt{QStringLiteral("Even slow presses don't all arrive: the game plays an animation in between. Choose a key that acts at once, for example a letter in the chat box.")};

        const auto smallest = [&](const std::function<bool(int)> &ok, int from, int to, const QString &what) {
            int bad = -1, best = int(std::size(steps)) - 1;
            while (best > 0 && steps[best] > base) --best;
            int hi = best;
            for (int round = 0; hi - bad > 1; ++round) {
                step(from + qMin(round, 5) * (to - from) / 6, what);
                const int mid = (hi + bad) / 2;
                if (ok(steps[mid])) hi = mid;
                else bad = mid;
            }
            while (hi < best && !ok(steps[hi])) ++hi;  // once more: with a key that goes round, losses can cancel each other out
            return steps[hi];
        };
        int hold = smallest([&](int us) { return good(us, base, bursts(), 0, 17000, 0); }, 42, 64, QStringLiteral("Finding the shortest press"));
        int held = safe(hold), gap = base;
        for (int round = 0; round < 4; ++round) {
            gap = smallest([&](int us) { return good(held, qMax(us, floorUs() - held), bursts(), 3000, 0, 150000); }, 64, 84, QStringLiteral("Finding the shortest pause"));
            // no pause is long enough: then the presses were too short after all
            if (gap < base || hold >= base) break;
            int more = hold;
            for (const int us : steps)
                if (us > hold && us <= base) {
                    more = us;
                    if (good(safe(us), base, bursts(), 0, 17000, 0) && good(safe(us), base, bursts(), 0, 17000, 0)) break;
                }
            if (more == hold) break;
            hold = more;
            held = safe(hold);
        }
        int h = held, g = qMax(safe(gap), floorUs() - held);
        const int frame = m_look.usual();
        if (frame > 2000) {  // once per picture: then it's the slow pictures that count
            const bool ph = hold * 2 > frame && hold < 3 * frame, pg = gap * 2 > frame && gap < 3 * frame;
            f->perFrame = ph || pg;
            if (ph) h = qMax(h, m_look.slow() + 500);
            if (pg) g = qMax(g, m_look.slow() + 500);
        }
        bool sure = false;
        for (int i = 0; i < 14 && !sure; ++i) {
            step(84 + i, QStringLiteral("Making sure"));
            sure = good(h, g, m_round && m_n == 2 ? 10 : m_round ? 7 : 8, 0, 0, qMax(1000000, 14 * (h + g)));
            if (sure) break;
            const auto more = [&](int us) {
                if (frame > 2000 && us < frame) return m_look.slow() + 500;  // a lucky find: it's once per picture, most likely
                return i < 4 ? qMax(us * 6 / 5, us + 700) : us * 3 / 2;
            };
            if (!good(h, qMax(g, base), bursts(), 0, 17000, 0)) h = more(h);
            else g = more(g);
        }
        if (!sure) throw Halt{QStringLiteral("No steady speed was found. Close programs that are busy, or try another key.")};
        f->hold = h;
        f->gap = g;
        if (!m_round) toStart();
        else if (m_cur != 0) {  // leave it as it was
            for (int i = m_cur; i < m_n; ++i) {
                press(false, qMax(SlowHold, h));
                wait(qMax(120000, g));
            }
        }
        step(100, {});
        return {};
    } catch (const Halt &x) {
        log += x.why + QLatin1Char('\n');
        return x.why;
    }
}
