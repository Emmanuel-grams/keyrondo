// The file a ready-made model of a controller is kept in: what moves and how, and its triangles, packed.
#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <vector>

#include "ui/pad3d.h"

namespace P3 {
struct PackedPart {
    QJsonObject about;       // kind, bit, at, travel, axis, colour, gloss, shine, glow, grid, labels
    std::vector<Vertex> v;   // around `at`
    std::vector<quint32> i;
};
struct Packed {
    QJsonObject about;       // title, author, url, licence, size, rest, middle
    std::vector<PackedPart> parts;
};
QByteArray pack(const Packed &p);
bool unpack(const QByteArray &file, Packed *p, QString *error);
}  // namespace P3
