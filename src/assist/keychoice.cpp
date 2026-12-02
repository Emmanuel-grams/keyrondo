#include "assist/keychoice.h"

#include <QRegularExpression>

#include "core/pad.h"

namespace Assist::Choice {
namespace {
QStringList words(const QString &s) { return s.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts); }

// The order the mapping's buttons are written in: faces, shoulders, the cross, the rest.
const QVector<int> &padOrder() {
    using namespace Pads;
    static const QVector<int> o = {A, B, X, Y, LB, RB, LT, RT, Start, Back, Up, Right, Down, Left, LS, RS, Guide, Share, Touch, Mute, P1, P2, P3, P4};
    return o;
}

void dropEmpty(State &s) {
    for (int i = int(s.g.size()) - 1; i >= 0; --i)
        if (s.g[i].isEmpty()) {
            s.g.remove(i);
            if (s.cur > i) --s.cur;
            else if (s.cur == i) s.cur = -1;
        }
}
}  // namespace

Mode modeOf(const QString &pick) {
    static const QHash<QString, Mode> m = {{"keys", Mode::Keys},   {"pairs", Mode::Pairs},     {"groups", Mode::Groups},     {"combos", Mode::Combos},
                                           {"key", Mode::Key},     {"padkeys", Mode::PadKeys}, {"padpairs", Mode::PadPairs}, {"padkey", Mode::PadKey}};
    return m.value(pick, Mode::Keys);
}

bool forPad(Mode m) { return m == Mode::PadKeys || m == Mode::PadPairs || m == Mode::PadKey; }
bool grouped(Mode m) { return m == Mode::Pairs || m == Mode::Groups || m == Mode::PadPairs; }
bool takes(Mode m, Keys::Code c) { return c && (Keys::kind(c) == Keys::Pad) == forPad(m); }

QVector<QStringList> parse(Mode m, const QString &text) {
    QVector<QStringList> g;
    if (grouped(m)) {
        for (const QString &part : text.split(QLatin1Char(';')))
            if (const QStringList w = words(part); !w.isEmpty()) g.append(w);
        return g;
    }
    QStringList w = words(text);
    if ((m == Mode::Key || m == Mode::PadKey) && w.size() > 1) w = w.mid(0, 1);
    if (!w.isEmpty()) g.append(w);
    return g;
}

QString format(Mode m, const QVector<QStringList> &groups) {
    QStringList out;
    for (const QStringList &x : groups)
        if (!x.isEmpty()) out << x.join(QLatin1Char(' '));
    if (m == Mode::Key || m == Mode::PadKey) return out.isEmpty() ? QString() : out.first().section(QLatin1Char(' '), 0, 0);
    return out.join(grouped(m) ? QStringLiteral("; ") : QStringLiteral(" "));
}

State start(Mode m, const QString &text) {
    State s;
    s.g = parse(m, text);
    // a pair that's still one short gets the next click
    if ((m == Mode::Pairs || m == Mode::PadPairs) && !s.g.isEmpty() && s.g.last().size() < 2) s.cur = int(s.g.size()) - 1;
    return s;
}

int groupOf(const State &s, const QString &name) {
    for (int i = 0; i < s.g.size(); ++i)
        for (const QString &x : s.g[i])
            if (x.compare(name, Qt::CaseInsensitive) == 0) return i;
    return -1;
}

void click(Mode m, State &s, Keys::Code c) {
    if (!takes(m, c)) return;
    const QString name = Keys::name(c);
    switch (m) {
    case Mode::Key:
    case Mode::PadKey:
        s.g = (!s.g.isEmpty() && s.g.first().value(0).compare(name, Qt::CaseInsensitive) == 0) ? QVector<QStringList>{} : QVector<QStringList>{{name}};
        return;
    case Mode::Keys:
    case Mode::PadKeys: {
        if (s.g.isEmpty()) s.g.append(QStringList());
        QStringList &l = s.g.first();
        if (groupOf(s, name) == 0) l.removeIf([&](const QString &x) { return x.compare(name, Qt::CaseInsensitive) == 0; });
        else l << name;
        dropEmpty(s);
        return;
    }
    case Mode::Combos: {
        if (const quint8 mod = Keys::modOf(c)) {   // held down, or let go, until another key comes
            s.mods ^= mod;
            s.lastMod = (s.mods & mod) ? c : 0;
            return;
        }
        Keys::Combo k;
        k.code = c;
        k.mods = s.mods;
        const QString t = k.toString();
        if (s.g.isEmpty()) s.g.append(QStringList());
        QStringList &l = s.g.first();
        const int at = int(l.indexOf(t));
        if (at >= 0) l.removeAt(at);
        else l << t;
        dropEmpty(s);
        return;   // the modifiers stay down, for the next combination
    }
    case Mode::Pairs:
    case Mode::PadPairs:
    case Mode::Groups: {
        const int in = groupOf(s, name);
        const int most = m == Mode::Groups ? 1 << 20 : 2;
        if (in >= 0) {   // there already: taken away, and that group gets the next click
            s.g[in].removeIf([&](const QString &x) { return x.compare(name, Qt::CaseInsensitive) == 0; });
            s.cur = in;
            dropEmpty(s);
            return;
        }
        if (s.cur < 0 || s.cur >= s.g.size() || s.g[s.cur].size() >= most) {
            s.g.append(QStringList());
            s.cur = int(s.g.size()) - 1;
        }
        s.g[s.cur] << name;
        if (s.g[s.cur].size() >= most) s.cur = -1;
        return;
    }
    }
}

void alone(State &s) {
    if (!s.lastMod) return;
    const QString n = Keys::name(s.lastMod);
    if (s.g.isEmpty()) s.g.append(QStringList());
    if (!s.g.first().contains(n)) s.g.first() << n;
    s.mods = 0;
    s.lastMod = 0;
}

void newGroup(State &s) { s.cur = -1; }

QString heldText(const State &s) { return s.mods ? Keys::modsText(s.mods) + QStringLiteral("…") : QString(); }

QString padName(int bit) {
    using namespace Pads;
    static const QHash<int, QString> n = {{A, "A"},         {B, "B"},         {X, "X"},       {Y, "Y"},        {LB, "LB"},       {RB, "RB"},
                                          {LT, "LT"},       {RT, "RT"},       {Start, "Start"}, {Back, "Back"}, {LS, "LS"},       {RS, "RS"},
                                          {Up, "Up"},       {Down, "Down"},   {Left, "Left"}, {Right, "Right"}, {Guide, "Guide"}, {Share, "Share"},
                                          {Touch, "Touch"}, {Mute, "Mute"},   {P1, "P1"},     {P2, "P2"},      {P3, "P3"},       {P4, "P4"}};
    return n.value(bit);
}

int padBit(const QString &name) {
    QString n = name.trimmed();
    if (n.startsWith(QLatin1String("Pad"))) n = n.mid(3);
    for (int b : padOrder())
        if (padName(b).compare(n, Qt::CaseInsensitive) == 0) return b;
    return -1;
}

QMap<int, QString> padButtons(const QString &text, QStringList *bad) {
    QMap<int, QString> m;
    for (const QString &t : words(text)) {
        const int eq = int(t.indexOf(QLatin1Char('=')));
        const int b = eq > 0 ? padBit(t.left(eq)) : -1;
        const QString key = eq > 0 ? t.mid(eq + 1) : QString();
        const Keys::Code c = Keys::fromName(key);
        if (b < 0 || !c || Keys::kind(c) == Keys::Pad) {
            if (bad) *bad << t;
            continue;
        }
        m.insert(b, Keys::name(c));
    }
    return m;
}

QString padButtonsText(const QMap<int, QString> &m) {
    QStringList out;
    for (int b : padOrder())
        if (m.contains(b) && !m.value(b).isEmpty()) out << padName(b) + QLatin1Char('=') + m.value(b);
    return out.join(QLatin1Char(' '));
}
}  // namespace Assist::Choice
