// Reads PDF files (their pages and text) and puts pages together into new ones. Protected files are refused.
#pragma once
#include <QByteArray>
#include <QHash>
#include <QImage>
#include <QMap>
#include <QString>
#include <QVector>
#include <memory>

namespace Pdf {
struct Error {
    QString text;
};

struct Obj {
    enum Type { Null, Bool, Num, Str, Name, Arr, Dict, Stream, Ref } t = Null;
    double n = 0;                    // Bool, Num; Ref: the number
    QByteArray s;                    // Str, Name; Stream: what's in it, as it's stored
    QVector<Obj> a;
    QMap<QByteArray, Obj> d;         // Dict, Stream
    bool is(Type x) const { return t == x; }
    const Obj &operator[](const char *key) const;
    int integer() const { return t == Num ? int(n) : 0; }
};

class File {
public:
    explicit File(const QString &path);          // throws Error
    static File fromData(const QByteArray &b);
    int pages() const { return int(m_pages.size()); }
    QString text(int page) const;                // from 0; lines as they're seen
    struct Word {                                // where it is, in points from the top left
        double x = 0, y = 0, w = 0, size = 0;
        QString s;
    };
    QVector<Word> words(int page) const;
    QHash<QString, QString> info() const;        // Title, Author…

    const Obj &get(const Obj &o) const;          // what a reference means
    Obj page(int i) const;                       // with what it inherits
    QByteArray data(const Obj &stream) const;    // unpacked
    const Obj &object(int number) const;

private:
    File() = default;
    void load();
    bool xref(qsizetype at, int depth);
    void scan();
    void addPages(const Obj &node, QMap<QByteArray, Obj> inherited, int depth);
    QByteArray m_b;
    QHash<int, qsizetype> m_at;                  // where objects are
    QHash<int, QPair<int, int>> m_in;            // or in which object stream, and the how manieth
    mutable QHash<int, std::shared_ptr<Obj>> m_cache;  // they stay where they are
    Obj m_trailer;
    QVector<Obj> m_pages;
};

struct Part {
    QString file;
    QString pages;   // "1-3, 7, 10-"; empty: all
};
// A new file made of pages of others. How many it has.
int join(const QVector<Part> &parts, const QString &out);
QVector<int> range(const QString &pages, int count);   // "2-4, 8": 1, 2, 3, 7

// Test files and reports: a page of plain text.
QByteArray simple(const QStringList &pages);
}  // namespace Pdf
