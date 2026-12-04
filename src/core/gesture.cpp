#include "core/gesture.h"

#include <QHash>
#include <cmath>

namespace Gesture {
namespace {
const char *const EIGHT[] = {"R", "UR", "U", "UL", "L", "DL", "D", "DR"};
const char *const FOUR[] = {"R", "U", "L", "D"};

struct Piece {
    QString dir;
    double len;
};

void merge(QVector<Piece> &v) {
    QVector<Piece> out;
    for (const Piece &p : std::as_const(v)) {
        if (!out.isEmpty() && out.last().dir == p.dir) out.last().len += p.len;
        else out.append(p);
    }
    v = out;
}
}  // namespace

QStringList strokes(const QVector<QPointF> &points, bool eight, double minPiece) {
    if (points.size() < 2) return {};
    // the direction of each step of at least a few pixels; a mouse reports single pixels, which say little about where it goes
    QVector<Piece> pieces;
    QPointF anchor = points.first();
    const double step = qMax(4.0, minPiece / 4);
    for (int i = 1; i < points.size(); ++i) {
        const QPointF d = points[i] - anchor;
        const double len = std::hypot(d.x(), d.y());
        if (len < step && i + 1 < points.size()) continue;
        if (len < 1) continue;
        const double angle = std::atan2(-d.y(), d.x()) * 180 / M_PI;  // up is up
        QString dir;
        if (eight) dir = QLatin1String(EIGHT[(int(std::lround(angle / 45)) % 8 + 8) % 8]);
        else dir = QLatin1String(FOUR[(int(std::lround(angle / 90)) % 4 + 4) % 4]);
        pieces.append({dir, len});
        anchor = points[i];
    }
    merge(pieces);
    double longest = 0;
    for (const Piece &p : std::as_const(pieces)) longest = qMax(longest, p.len);
    if (longest < minPiece) return {};
    // wobbles go, and what's on both sides of one becomes one again; the shortest first
    const double least = qMax(minPiece, longest / 5);
    for (;;) {
        int shortest = -1;
        for (int i = 0; i < pieces.size(); ++i)
            if (pieces[i].len < least && (shortest < 0 || pieces[i].len < pieces[shortest].len)) shortest = i;
        if (shortest < 0) break;
        pieces.removeAt(shortest);
        merge(pieces);
    }
    QStringList out;
    for (const Piece &p : std::as_const(pieces)) out << p.dir;
    return out;
}

QStringList parse(const QString &text) {
    static const QHash<QString, QString> words = {
        {"up", "U"}, {"down", "D"}, {"left", "L"}, {"right", "R"}, {"u", "U"}, {"d", "D"}, {"l", "L"}, {"r", "R"},
        {"ul", "UL"}, {"ur", "UR"}, {"dl", "DL"}, {"dr", "DR"}, {"lu", "UL"}, {"ru", "UR"}, {"ld", "DL"}, {"rd", "DR"},
        {"upleft", "UL"}, {"upright", "UR"}, {"downleft", "DL"}, {"downright", "DR"},
        {"↑", "U"}, {"↓", "D"}, {"←", "L"}, {"→", "R"}, {"↖", "UL"}, {"↗", "UR"}, {"↙", "DL"}, {"↘", "DR"}};
    QStringList out;
    QString t = text.toLower();
    t.replace(QLatin1Char('-'), QLatin1Char(' ')).replace(QLatin1Char(','), QLatin1Char(' ')).replace(QLatin1Char(';'), QLatin1Char(' '));
    // arrows may stand together: "←↓→"
    QString spaced;
    for (const QChar c : t) {
        if (QStringLiteral("↑↓←→↖↗↙↘").contains(c)) spaced += QLatin1Char(' ') + QString(c) + QLatin1Char(' ');
        else spaced += c;
    }
    for (const QString &w : spaced.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        if (words.contains(w)) {
            out << words.value(w);
            continue;
        }
        // "ldr": one letter each
        bool letters = true;
        for (const QChar c : w) letters &= QStringLiteral("udlr").contains(c);
        if (!letters) return {};
        for (const QChar c : w) out << QString(c.toUpper());
    }
    return out;
}

QString arrows(const QStringList &s) {
    static const QHash<QString, QString> a = {{"U", "↑"}, {"D", "↓"}, {"L", "←"}, {"R", "→"}, {"UL", "↖"}, {"UR", "↗"}, {"DL", "↙"}, {"DR", "↘"}};
    QStringList out;
    for (const QString &x : s) out << a.value(x, x);
    return out.join(QLatin1Char(' '));
}

bool diagonal(const QStringList &s) {
    for (const QString &x : s)
        if (x.size() == 2) return true;
    return false;
}

bool fits(const QStringList &want, const QVector<QPointF> &points, double minPiece) {
    return !want.isEmpty() && strokes(points, diagonal(want), minPiece) == want;
}
}  // namespace Gesture
