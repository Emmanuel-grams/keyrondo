// Mouse gestures: a line drawn with a button held, as a few directions ("← ↓ →"), and what was asked for in a trigger.
#pragma once
#include <QPointF>
#include <QStringList>
#include <QVector>

namespace Gesture {
// The directions of a drawn line: "U", "D", "L", "R", and with `eight` also "UL", "UR", "DL", "DR".
// Pieces shorter than `minPiece` pixels, or than a fifth of the longest, are wobbles. Empty: too short to be a gesture.
QStringList strokes(const QVector<QPointF> &points, bool eight, double minPiece = 24);
// What someone wrote: "L D R", "←↓→", "left down right", "LDR", "UL DR". Empty: nothing that's a direction.
QStringList parse(const QString &text);
QString arrows(const QStringList &s);              // "← ↓ →"
bool diagonal(const QStringList &s);               // some of it goes slanting: the line is read in eight directions
bool fits(const QStringList &want, const QVector<QPointF> &points, double minPiece = 24);
inline constexpr int Slop = 12;                     // pixels a button may move and still be a click
inline constexpr int HoldMs = 600;                  // held still this long first: a drag, not a gesture
}  // namespace Gesture
