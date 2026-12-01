// Picking something on the screen: a point, a colour, an area, a picture or a window.
#pragma once
#include <QColor>
#include <QImage>
#include <QPoint>
#include <QRect>
#include <QString>

class QWidget;

namespace Overlay {
enum Kind { Point, Color, Region, Picture, Window };
struct Result {
    bool ok = false;
    QPoint point;      // physical pixels
    QPoint inWindow;   // the same, from the corner of the window there
    QColor color;
    QRect region;
    QImage image;
    QString window;    // a spec
};
// Hides the app's windows while picking.
Result pick(Kind k, QWidget *parent);
}  // namespace Overlay
