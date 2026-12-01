// Looking at the screen: pixels, colours, images and text. Coordinates are physical pixels of the whole desktop.
#pragma once
#include <QColor>
#include <QImage>
#include <QPoint>
#include <QRect>
#include <QString>
#include <QVector>
#include <atomic>

namespace Screen {
QRect desktop();
QImage grab(const QRect &r);                 // RGB32; an empty rect is the whole desktop
QColor pixel(QPoint p);
bool closeTo(QRgb a, QRgb b, int tol);       // each channel within tol

// The first pixel of this colour, from the top left. (-1,-1)… relative to the image: null point when absent.
bool findColor(const QImage &hay, QRgb c, int tol, QPoint *at);

struct Match {
    QRect rect;
    double score = 0;  // 0…1
    bool found() const { return !rect.isEmpty(); }
};
// Best place where the needle matches at least this well. Transparent needle pixels match anything.
// tol: how far each channel of a pixel may be off. Scales also tries sizes from 75 % to 150 %.
Match findImage(const QImage &hay, const QImage &needle, double minScore, int tol, bool scales, const std::atomic<bool> *stop = nullptr);

// Text
struct Word {
    QString text;
    QRect rect;
};
struct Ocr {
    QString text, error;
    QVector<Word> words;
};
Ocr ocr(const QImage &img);                  // Windows' own text recognition

QByteArray toDib(const QImage &img);         // for the clipboard
}  // namespace Screen
