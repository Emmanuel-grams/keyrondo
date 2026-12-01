// Shared by the definition files: writing summaries, reading parameters.
#pragma once
#include <QImage>
#include <QRect>

#include "core/schema.h"

class Run;
QImage imageParam(const QJsonObject &p, const char *key);
QRect regionParam(Run &r, const QJsonObject &p, const char *key);
QRgb colorParam(Run &r, const QJsonObject &p, const char *key);

namespace D {
void flow(Registry &r);
void input(Registry &r);
void desktop(Registry &r);

bool isNum(const QJsonObject &p, const char *k);
QString n(const QJsonObject &p, const char *k);                          // a number, or the expression
QString str(const QJsonObject &p, const char *k, const char *empty = "…");
QString txt(const QJsonObject &p, const char *k);                        // “quoted”
QString code(const QJsonObject &p, const char *k);
QString pt(const QJsonObject &p, const char *k);                         // x, y
QString win(const QJsonObject &p, const char *k = "win");
QString file(const QJsonObject &p, const char *k);
QString macro(const QJsonObject &p, const Library *l, const char *k = "macro");
QString profile(const QJsonObject &p, const Library *l);
QString pick(const Registry &r, const char *def, const QJsonObject &p, const char *k);  // the label of a choice
QString ms(double v);                                                    // 50 ms, 1.2 s, 2 min
}  // namespace D
