// The parts of other programs' windows: buttons, boxes, lists, tables. Through Windows' UI Automation, as screen readers do it.
#pragma once
#include <QPoint>
#include <QRect>
#include <QString>
#include <QVector>

#include "auto/table.h"

namespace Uia {
struct Error {
    QString text;
};
// Which element: all that's given has to fit. name: exactly, else in part.
struct Find {
    quintptr window = 0;
    QString name, type, id, in;   // in: inside an element of this name
    int n = 1;                    // which, when several fit
    QString text() const;
};
struct Info {
    QString name, type, id, cls, value;
    bool enabled = true, off = false, checked = false, selected = false;
    QRect rect;
};

bool exists(const Find &f, Info *out = nullptr);
Info info(const Find &f);
QString press(const Find &f, QPoint *at);             // "": done; "mouse": it has to be clicked, there
void setText(const Find &f, const QString &text);
void check(const Find &f, bool on);
void choose(const Find &f, const QString &item);      // in a list, a drop-down list, tabs, a tree
void expand(const Find &f, bool open);
void focus(const Find &f);
void scrollTo(const Find &f);
void menu(quintptr window, const QStringList &path);
Table table(const Find &f, bool header);
QStringList items(const Find &f);

struct Node {
    Info info;
    int depth = 0;
};
QVector<Node> tree(quintptr window, int most = 1500);
bool at(QPoint p, Info *out, quintptr *window);       // what's there, for picking
const QStringList &types();
}  // namespace Uia
