// Sample files for the recipes, so that every one of them can be tried out right away. Made without Office.
#pragma once
#include <QByteArray>
#include <QPair>
#include <QString>
#include <QVector>

#include "auto/table.h"

namespace Samples {
// A zip archive that only stores: what Office files are made of.
QByteArray zip(const QVector<QPair<QString, QByteArray>> &files);
QByteArray xlsx(const QVector<QPair<QString, Table>> &sheets);       // the first row is bold
QByteArray docx(const QStringList &paragraphs);                       // "# " at the start: a heading
QString folder();                                                     // Documents\Keyrondo samples
// What isn't there yet. How many files were made; -1: the folder can't be written to.
int make(const QString &dir);
}  // namespace Samples
