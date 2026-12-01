#include "engine/screen.h"

#include <QMutex>
#include <algorithm>
#include <cmath>
#include <thread>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace Screen {

QRect desktop() {
    return {GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), GetSystemMetrics(SM_CXVIRTUALSCREEN),
            GetSystemMetrics(SM_CYVIRTUALSCREEN)};
}

QImage grab(const QRect &r0) {
    const QRect r = r0.isEmpty() ? desktop() : r0;
    QImage img(r.size(), QImage::Format_RGB32);
    if (img.isNull()) return img;
    const HDC screen = GetDC(nullptr), mem = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = r.width();
    bi.bmiHeader.biHeight = -r.height();
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void *bits = nullptr;
    const HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp && bits) {
        const HGDIOBJ old = SelectObject(mem, bmp);
        BitBlt(mem, 0, 0, r.width(), r.height(), screen, r.x(), r.y(), SRCCOPY);
        GdiFlush();
        for (int y = 0; y < r.height(); ++y) {
            const auto *src = static_cast<const QRgb *>(bits) + qsizetype(y) * r.width();
            auto *dst = reinterpret_cast<QRgb *>(img.scanLine(y));
            for (int x = 0; x < r.width(); ++x) dst[x] = src[x] | 0xff000000u;
        }
        SelectObject(mem, old);
    } else img.fill(Qt::black);
    if (bmp) DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return img;
}

QColor pixel(QPoint p) { return grab(QRect(p, QSize(1, 1))).pixelColor(0, 0); }

bool closeTo(QRgb a, QRgb b, int t) {
    return std::abs(qRed(a) - qRed(b)) <= t && std::abs(qGreen(a) - qGreen(b)) <= t && std::abs(qBlue(a) - qBlue(b)) <= t;
}

bool findColor(const QImage &hay, QRgb c, int tol, QPoint *at) {
    for (int y = 0; y < hay.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(hay.constScanLine(y));
        for (int x = 0; x < hay.width(); ++x)
            if (closeTo(row[x], c, tol)) {
                if (at) *at = QPoint(x, y);
                return true;
            }
    }
    return false;
}

namespace {
struct Px {
    int x, y;
    QRgb c;
};

// The needle's opaque pixels, the ones most unlike their surroundings first: a wrong place is ruled out quickly.
QVector<Px> orderedPixels(const QImage &n) {
    QVector<QPair<int, Px>> v;
    v.reserve(n.width() * n.height());
    for (int y = 0; y < n.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(n.constScanLine(y));
        for (int x = 0; x < n.width(); ++x) {
            if (qAlpha(row[x]) < 128) continue;
            int d = 0;
            auto diff = [&](int ox, int oy) {
                if (ox < 0 || oy < 0 || ox >= n.width() || oy >= n.height()) return;
                const QRgb o = reinterpret_cast<const QRgb *>(n.constScanLine(oy))[ox];
                d += std::abs(qRed(o) - qRed(row[x])) + std::abs(qGreen(o) - qGreen(row[x])) + std::abs(qBlue(o) - qBlue(row[x]));
            };
            diff(x - 1, y), diff(x + 1, y), diff(x, y - 1), diff(x, y + 1);
            v.append({d, Px{x, y, row[x]}});
        }
    }
    // spread the first checks over the whole image instead of one busy corner
    std::stable_sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    QVector<Px> out;
    out.reserve(v.size());
    const int lead = int(qMin<qsizetype>(v.size(), 64)), span = int(qMax<qsizetype>(lead, v.size() / 4));
    QVector<char> used(v.size(), 0);
    for (int i = 0; i < lead; ++i) {
        const int k = int(qint64(i) * 7919 % span);
        if (!used[k]) {
            used[k] = 1;
            out.append(v[k].second);
        }
    }
    for (int i = 0; i < v.size(); ++i)
        if (!used[i]) out.append(v[i].second);
    return out;
}

Match findOne(const QImage &hay, const QImage &needle, double minScore, int tol, const std::atomic<bool> *stop) {
    Match best;
    const int w = needle.width(), h = needle.height();
    if (w < 1 || h < 1 || w > hay.width() || h > hay.height()) return best;
    const QVector<Px> px = orderedPixels(needle);
    if (px.isEmpty()) return best;
    const int total = int(px.size()), rows = hay.height() - h + 1, cols = hay.width() - w + 1;
    const int n = int(qBound(1u, std::thread::hardware_concurrency(), 8u));
    std::atomic<int> nextRow{0};
    std::atomic<int> bestMiss{int(std::floor(total * (1 - minScore) + 1e-9))};  // at most this many pixels may differ
    QMutex lock;
    auto work = [&] {
        const qsizetype stride = hay.bytesPerLine() / 4;
        const auto *base = reinterpret_cast<const QRgb *>(hay.constBits());
        for (int y; (y = nextRow++) < rows;) {
            if (stop && *stop) return;
            for (int x = 0; x < cols; ++x) {
                const QRgb *org = base + qsizetype(y) * stride + x;
                int limit = bestMiss.load(std::memory_order_relaxed), miss = 0;
                for (const Px &p : px)
                    if (!closeTo(org[qsizetype(p.y) * stride + p.x], p.c, tol) && ++miss > limit) break;
                if (miss > limit) continue;
                QMutexLocker l(&lock);
                const int cur = bestMiss.load();
                const bool earlier = !best.found() || y < best.rect.y() || (y == best.rect.y() && x < best.rect.x());
                if (miss < cur || (miss <= cur && earlier)) {
                    best.rect = QRect(x, y, w, h);
                    best.score = 1.0 - double(miss) / total;
                    bestMiss = miss;
                }
            }
        }
    };
    if (n == 1 || rows < 32) work();
    else {
        std::vector<std::thread> ts;
        for (int i = 0; i < n; ++i) ts.emplace_back(work);
        for (auto &t : ts) t.join();
    }
    return best;
}
}  // namespace

Match findImage(const QImage &hay0, const QImage &needle0, double minScore, int tol, bool scales, const std::atomic<bool> *stop) {
    const QImage hay = hay0.convertToFormat(QImage::Format_RGB32);
    const QImage needle = needle0.convertToFormat(QImage::Format_ARGB32);
    Match best = findOne(hay, needle, minScore, tol, stop);
    if (!scales || best.score > 0.98) return best;
    for (const double s : {0.75, 0.8, 0.9, 1.1, 1.25, 1.5}) {
        if (stop && *stop) break;
        const QImage n = needle.scaled(qMax(1, qRound(needle.width() * s)), qMax(1, qRound(needle.height() * s)), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        const Match m = findOne(hay, n.convertToFormat(QImage::Format_ARGB32), qMax(minScore, best.score), tol, stop);
        if (m.found() && m.score > best.score) best = m;
    }
    return best;
}

QByteArray toDib(const QImage &img0) {
    const QImage img = img0.convertToFormat(QImage::Format_RGB32);
    BITMAPINFOHEADER h{};
    h.biSize = sizeof h;
    h.biWidth = img.width();
    h.biHeight = img.height();
    h.biPlanes = 1;
    h.biBitCount = 32;
    h.biSizeImage = DWORD(img.width() * img.height() * 4);
    QByteArray b(reinterpret_cast<const char *>(&h), sizeof h);
    for (int y = img.height() - 1; y >= 0; --y) b.append(reinterpret_cast<const char *>(img.constScanLine(y)), img.width() * 4);
    return b;
}
}  // namespace Screen
