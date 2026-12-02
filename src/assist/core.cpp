#include "assist/core.h"

#include <QRegularExpression>
#include <cmath>

#include "assist/defs.h"

namespace Assist {

QString whyName(Why w) {
    static const char *n[] = {"SOCD", "One at a time", "Short overlap cut", "Pressed together", "Longer tap", "Held through a gap", "Double press",
                              "Brush", "Overlap", "Hold becomes toggle", "Toggle becomes hold", "Next key only", "Capitals for one word", "Tap or hold",
                              "One-handed", "Repeat", "Same place", "Key off", "Keyboard locked", "Stuck key", "Second button", "Click while moving fast",
                              "Steadiness", "Angle snapping", "Wobble", "Slower while held", "Soft landing", "Jump", "Doubled movement", "Bump",
                              "Still while typing", "Still while clicking", "Wheel", "Monitor edge", "Slowdown over a target", "Dwell click", "Controller"};
    static_assert(sizeof n / sizeof *n == int(Why::Count));
    return QString::fromLatin1(n[int(w)]);
}

QString noteText(const Note &n) {
    const QString a = n.a ? Keys::name(n.a) : QString(), b = n.b ? Keys::name(n.b) : QString();
    switch (n.why) {
    case Why::Socd: return b.isEmpty() ? QStringLiteral("%1 held back").arg(a) : QStringLiteral("%1 held back: %2 has the say").arg(a, b);
    case Why::Group: return QStringLiteral("%1 held back: %2 is the one of its group").arg(a, b);
    case Why::Cut: return n.n ? QStringLiteral("%1 back after %2 ms: it was held").arg(a).arg(n.n) : QStringLiteral("%1 let go for %2").arg(a, b);
    case Why::Together: return QStringLiteral("%1 and %2 together (%3 ms apart)").arg(a, b).arg(n.n);
    case Why::Longer: return QStringLiteral("%1 held %2 ms longer").arg(a).arg(n.n);
    case Why::Through: return QStringLiteral("%1 held through a gap of %2 ms").arg(a).arg(n.n);
    case Why::Bounce: return QStringLiteral("%1 pressed again after %2 ms: left out").arg(a).arg(n.n);
    case Why::Slow: return QStringLiteral("%1 only brushed (%2 ms): left out").arg(a).arg(n.n);
    case Why::Overlap: return QStringLiteral("%1 hit together with %2: left out").arg(a, b);
    case Why::Toggle: return QStringLiteral("%1 stays down until the next press").arg(a);
    case Why::Hold: return QStringLiteral("%1 pressed for the game's toggle").arg(a);
    case Why::OneShot: return QStringLiteral("%1 for the next key").arg(a);
    case Why::Caps: return QStringLiteral("capitals for one word");
    case Why::TapHold: return n.n ? QStringLiteral("%1 held: %2").arg(a, b) : QStringLiteral("%1 tapped").arg(a);
    case Why::OneHand: return QStringLiteral("%1 mirrored to %2").arg(a, b);
    case Why::Repeat: return QStringLiteral("repeat of %1").arg(a);
    case Why::Place: return QStringLiteral("%1 sent as %2").arg(a, b);
    case Why::Blocked: return QStringLiteral("%1 is off here").arg(a);
    case Why::Locked: return QStringLiteral("keyboard and mouse locked");
    case Why::Stuck: return QStringLiteral("%1 was stuck: let go").arg(a);
    case Why::SecondButton: return QStringLiteral("%1 while %2 was down: left out").arg(a, b);
    case Why::FastClick: return QStringLiteral("%1 while moving fast: left out").arg(a);
    case Why::Steady: return QStringLiteral("pointer steadied");
    case Why::Snap: return QStringLiteral("snapped to %1°").arg(n.n);
    case Why::Wobble: return QStringLiteral("slower: the path wobbled (%1 %)").arg(n.n);
    case Why::Precision: return QStringLiteral("slower while %1 is held (%2 %)").arg(a).arg(n.n);
    case Why::Landing: return QStringLiteral("soft landing (%1 %)").arg(n.n);
    case Why::Jump: return QStringLiteral("a jump of %1 px left out").arg(n.n);
    case Why::Doubled: return QStringLiteral("doubled movement left out");
    case Why::Bump: return QStringLiteral("a bump of %1 px left out").arg(n.n);
    case Why::Typing: return QStringLiteral("pointer still while typing");
    case Why::Freeze: return QStringLiteral("pointer still while clicking");
    case Why::Wheel: return QStringLiteral("wheel: %1").arg(n.n == 1 ? QStringLiteral("wrong direction left out") : n.n == 2 ? QStringLiteral("doubled notch left out") : QStringLiteral("changed"));
    case Why::Edge: return QStringLiteral("held at a monitor's edge");
    case Why::Target: return QStringLiteral("slower over a target (%1 %)").arg(n.n);
    case Why::Dwell: return QStringLiteral("dwell click");
    case Why::Pad: return QStringLiteral("controller: %1").arg(a);
    case Why::Count: break;
    }
    return {};
}

void Notes::put(const Note &n) {
    QMutexLocker l(&m_lock);
    if (m_new.size() < 400) m_new.append(n);
    ++m_counts[int(n.why)];
}

QVector<Note> Notes::take() {
    QMutexLocker l(&m_lock);
    return std::exchange(m_new, {});
}

QVector<int> Notes::counts() const {
    QMutexLocker l(&m_lock);
    return m_counts;
}

void Notes::clear() {
    QMutexLocker l(&m_lock);
    m_new.clear();
    m_counts.fill(0);
}

QVector<QVector<Code>> keyGroups(const QString &s, QStringList *bad) {
    QVector<QVector<Code>> out;
    for (const QString &g : s.split(QRegularExpression(QStringLiteral("[;\\n]")), Qt::SkipEmptyParts)) {
        QVector<Code> v = keyList(g, bad);
        if (!v.isEmpty()) out.append(v);
    }
    return out;
}

QVector<Code> keyList(const QString &s, QStringList *bad) {
    QVector<Code> v;
    for (const QString &t : s.split(QRegularExpression(QStringLiteral("[\\s,]+")), Qt::SkipEmptyParts)) {
        const Code c = Keys::fromName(t);
        if (c && !v.contains(c)) v.append(c);
        else if (!c && bad) *bad << t;
    }
    return v;
}

QVector<Keys::Combo> comboList(const QString &s, QStringList *bad) {
    QVector<Keys::Combo> v;
    for (const QString &t : s.split(QRegularExpression(QStringLiteral("[\\s,;]+")), Qt::SkipEmptyParts)) {
        const Keys::Combo c = Keys::Combo::parse(t);
        if (c.valid()) v.append(c);
        else if (bad) *bad << t;
    }
    return v;
}

namespace {
struct Place {
    quint32 scan;
    quint32 vk;
    double row, col;
};
// a US keyboard; columns are the middle of each key, in key widths
const Place places[] = {
    {0x29, 0xC0, 0, 0}, {0x02, '1', 0, 1}, {0x03, '2', 0, 2}, {0x04, '3', 0, 3}, {0x05, '4', 0, 4}, {0x06, '5', 0, 5}, {0x07, '6', 0, 6},
    {0x08, '7', 0, 7}, {0x09, '8', 0, 8}, {0x0A, '9', 0, 9}, {0x0B, '0', 0, 10}, {0x0C, 0xBD, 0, 11}, {0x0D, 0xBB, 0, 12}, {0x0E, 0x08, 0, 13.5},
    {0x0F, 0x09, 1, 0.25}, {0x10, 'Q', 1, 1.5}, {0x11, 'W', 1, 2.5}, {0x12, 'E', 1, 3.5}, {0x13, 'R', 1, 4.5}, {0x14, 'T', 1, 5.5},
    {0x15, 'Y', 1, 6.5}, {0x16, 'U', 1, 7.5}, {0x17, 'I', 1, 8.5}, {0x18, 'O', 1, 9.5}, {0x19, 'P', 1, 10.5}, {0x1A, 0xDB, 1, 11.5},
    {0x1B, 0xDD, 1, 12.5}, {0x2B, 0xDC, 1, 13.75},
    {0x3A, 0x14, 2, 0.4}, {0x1E, 'A', 2, 1.75}, {0x1F, 'S', 2, 2.75}, {0x20, 'D', 2, 3.75}, {0x21, 'F', 2, 4.75}, {0x22, 'G', 2, 5.75},
    {0x23, 'H', 2, 6.75}, {0x24, 'J', 2, 7.75}, {0x25, 'K', 2, 8.75}, {0x26, 'L', 2, 9.75}, {0x27, 0xBA, 2, 10.75}, {0x28, 0xDE, 2, 11.75},
    {0x1C, 0x0D, 2, 13.4},
    {0x56, 0xE2, 3, 1.25}, {0x2C, 'Z', 3, 2.25}, {0x2D, 'X', 3, 3.25}, {0x2E, 'C', 3, 4.25}, {0x2F, 'V', 3, 5.25}, {0x30, 'B', 3, 6.25},
    {0x31, 'N', 3, 7.25}, {0x32, 'M', 3, 8.25}, {0x33, 0xBC, 3, 9.25}, {0x34, 0xBE, 3, 10.25}, {0x35, 0xBF, 3, 11.25},
    {0x39, 0x20, 4, 6.5},
};
const Place *at(quint32 scan) {
    for (const Place &p : places)
        if (p.scan == scan) return &p;
    return nullptr;
}
}  // namespace

Code usAt(quint32 scan) {
    const Place *p = at(scan);
    return p ? Keys::make(Keys::Keyboard, p->vk) : 0;
}

quint32 usScan(Code c) {
    if (Keys::kind(c) != Keys::Keyboard || Keys::variant(c)) return 0;
    for (const Place &p : places)
        if (p.vk == Keys::vk(c)) return p.scan;
    return 0;
}

bool place(quint32 scan, double *row, double *col) {
    const Place *p = at(scan);
    if (!p) return false;
    *row = p->row, *col = p->col;
    return true;
}

bool neighbours(quint32 a, quint32 b) {
    double ra, ca, rb, cb;
    if (a == b || !place(a, &ra, &ca) || !place(b, &rb, &cb) || ra > 3 || rb > 3) return false;
    if (ra == rb) return std::abs(ca - cb) <= 1.01;
    return std::abs(ra - rb) == 1 && std::abs(ca - cb) <= 0.8;
}

quint32 mirrored(quint32 s) {
    static const quint32 pairs[][2] = {{0x02, 0x0B}, {0x03, 0x0A}, {0x04, 0x09}, {0x05, 0x08}, {0x06, 0x07}, {0x10, 0x19}, {0x11, 0x18}, {0x12, 0x17},
                                       {0x13, 0x16}, {0x14, 0x15}, {0x1E, 0x27}, {0x1F, 0x26}, {0x20, 0x25}, {0x21, 0x24}, {0x22, 0x23}, {0x2C, 0x35},
                                       {0x2D, 0x34}, {0x2E, 0x33}, {0x2F, 0x32}, {0x30, 0x31}, {0x0F, 0x0E}, {0x3A, 0x1C}};
    for (const auto &p : pairs) {
        if (p[0] == s) return p[1];
        if (p[1] == s) return p[0];
    }
    return 0;
}

bool leftHalf(quint32 s) {
    double r, c;
    return place(s, &r, &c) && r < 4 && c < 6.1;
}

bool isLetter(Code c) { return Keys::kind(c) == Keys::Keyboard && Keys::vk(c) >= 'A' && Keys::vk(c) <= 'Z' && !Keys::variant(c); }
bool isModifier(Code c) { return Keys::modOf(c) != 0; }

Feature feature(const Features &f, const char *id) {
    Feature x{defaults(QLatin1String(id))};
    const QJsonObject own = f.value(QLatin1String(id)).toObject();
    for (auto it = own.constBegin(); it != own.constEnd(); ++it) x.p[it.key()] = it.value();
    return x;
}
}  // namespace Assist
