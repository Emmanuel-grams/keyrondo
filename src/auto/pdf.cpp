#include "auto/pdf.h"

#include <QFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace Pdf {
static const Obj NONE;

const Obj &Obj::operator[](const char *key) const {
    const auto i = d.constFind(QByteArray::fromRawData(key, qsizetype(std::strlen(key))));
    return i == d.constEnd() ? NONE : *i;
}

// ------------------------------------------------------------------------------------------------- reading
namespace {
bool space(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == 0; }
bool delim(char c) { return std::strchr("()<>[]{}/%", c) && c; }

struct Lexer {
    const QByteArray &b;
    qsizetype i = 0;
    int depth = 0;
    bool end() const { return i >= b.size(); }
    char c(qsizetype k = 0) const { return i + k < b.size() ? b[i + k] : char(0); }
    void ws() {
        while (i < b.size()) {
            if (space(b[i])) ++i;
            else if (b[i] == '%') while (i < b.size() && b[i] != '\n' && b[i] != '\r') ++i;
            else break;
        }
    }
    bool word(const char *w) {
        ws();
        const qsizetype n = qsizetype(std::strlen(w));
        if (i + n > b.size() || std::memcmp(b.constData() + i, w, size_t(n)) != 0) return false;
        if (i + n < b.size() && !space(b[i + n]) && !delim(b[i + n])) return false;
        i += n;
        return true;
    }
    QByteArray token() {
        ws();
        const qsizetype a = i;
        while (i < b.size() && !space(b[i]) && !delim(b[i])) ++i;
        if (i == a && i < b.size()) ++i;
        return b.mid(a, i - a);
    }
    QByteArray literal() {
        QByteArray o;
        int open = 1;
        for (++i; i < b.size(); ++i) {
            const char x = b[i];
            if (x == '\\') {
                const char e = c(1);
                ++i;
                if (e >= '0' && e <= '7') {
                    int v = 0, k = 0;
                    while (k < 3 && i < b.size() && b[i] >= '0' && b[i] <= '7') v = v * 8 + b[i++] - '0', ++k;
                    --i;
                    o += char(v);
                } else if (e == 'n') o += '\n';
                else if (e == 'r') o += '\r';
                else if (e == 't') o += '\t';
                else if (e == 'b') o += '\b';
                else if (e == 'f') o += '\f';
                else if (e == '\r') {
                    if (c(1) == '\n') ++i;
                } else if (e != '\n') o += e;
            } else if (x == '(') ++open, o += x;
            else if (x == ')') {
                if (!--open) {
                    ++i;
                    break;
                }
                o += x;
            } else o += x;
        }
        return o;
    }
    QByteArray hex() {
        QByteArray h;
        for (++i; i < b.size() && b[i] != '>'; ++i)
            if (std::isxdigit(uchar(b[i]))) h += b[i];
        ++i;
        if (h.size() % 2) h += '0';
        return QByteArray::fromHex(h);
    }
    QByteArray name() {
        QByteArray o;
        for (++i; i < b.size() && !space(b[i]) && !delim(b[i]); ++i) {
            if (b[i] == '#' && std::isxdigit(uchar(c(1))) && std::isxdigit(uchar(c(2)))) {
                o += QByteArray::fromHex(b.mid(i + 1, 2));
                i += 2;
            } else o += b[i];
        }
        return o;
    }
    Obj value() {
        Obj o;
        if (++depth > 200) throw Error{QStringLiteral("nested too deeply")};
        struct Up {
            int &d;
            ~Up() { --d; }
        } up{depth};
        ws();
        if (end()) return o;
        const char x = c();
        if (x == '/') {
            o.t = Obj::Name;
            o.s = name();
        } else if (x == '(') {
            o.t = Obj::Str;
            o.s = literal();
        } else if (x == '<' && c(1) == '<') {
            o.t = Obj::Dict;
            i += 2;
            for (ws(); !end() && !(c() == '>' && c(1) == '>'); ws()) {
                if (c() != '/') {  // damaged: go on at the next name
                    ++i;
                    continue;
                }
                const QByteArray k = name();
                o.d.insert(k, value());
            }
            i += 2;
        } else if (x == '<') {
            o.t = Obj::Str;
            o.s = hex();
        } else if (x == '[') {
            o.t = Obj::Arr;
            ++i;
            for (ws(); !end() && c() != ']'; ws()) {
                const qsizetype was = i;
                o.a.append(value());
                if (i == was) ++i;
            }
            ++i;
        } else if (std::isdigit(uchar(x)) || x == '-' || x == '+' || x == '.') {
            const qsizetype a = i;
            QByteArray t = token();
            o.t = Obj::Num;
            o.n = t.toDouble();
            if (x != '-' && x != '+' && !t.contains('.')) {  // "12 0 R"
                const qsizetype back = i;
                ws();
                if (std::isdigit(uchar(c()))) {
                    token();
                    ws();
                    if (c() == 'R' && (space(c(1)) || delim(c(1)) || i + 1 >= b.size())) {
                        ++i;
                        o.t = Obj::Ref;
                        return o;
                    }
                }
                i = back;
            }
            Q_UNUSED(a)
        } else {
            const QByteArray t = token();
            if (t == "true" || t == "false") {
                o.t = Obj::Bool;
                o.n = t == "true";
            }
        }
        return o;
    }
};

QByteArray inflate(const QByteArray &in) {
    QByteArray b(4, 0);
    const quint32 guess = quint32(qMin<qsizetype>(in.size() * 8, 1 << 28));
    b[0] = char(guess >> 24), b[1] = char(guess >> 16), b[2] = char(guess >> 8), b[3] = char(guess);
    return qUncompress(b + in);
}

QByteArray ascii85(const QByteArray &in) {
    QByteArray o;
    quint32 v = 0;
    int n = 0;
    for (const char c : in) {
        if (c == '~') break;
        if (c == 'z' && !n) {
            o.append(4, 0);
            continue;
        }
        if (c < '!' || c > 'u') continue;
        v = v * 85 + quint32(c - '!');
        if (++n == 5) {
            for (int k = 3; k >= 0; --k) o += char(v >> (8 * k));
            v = 0;
            n = 0;
        }
    }
    if (n > 1) {
        for (int k = n; k < 5; ++k) v = v * 85 + 84;
        for (int k = 3; k > 4 - n; --k) o += char(v >> (8 * k));
    }
    return o;
}

QByteArray lzw(const QByteArray &in, bool early) {
    QByteArray out;
    QVector<QByteArray> t;
    const auto reset = [&] {
        t.clear();
        for (int i = 0; i < 256; ++i) t.append(QByteArray(1, char(i)));
        t.append(QByteArray());
        t.append(QByteArray());
    };
    reset();
    int bits = 9, have = 0;
    quint32 acc = 0;
    QByteArray prev;
    for (const char ch : in) {
        acc = acc << 8 | uchar(ch);
        have += 8;
        if (have < bits) continue;
        const int code = int(acc >> (have - bits) & ((1u << bits) - 1));
        have -= bits;
        if (code == 256) {
            reset();
            bits = 9;
            prev.clear();
            continue;
        }
        if (code == 257) break;
        QByteArray cur;
        if (code < t.size()) cur = t[code];
        else if (!prev.isEmpty()) cur = prev + prev[0];
        else break;
        out += cur;
        if (out.size() > 256 << 20) break;
        if (!prev.isEmpty() && t.size() < 4096) t.append(prev + cur[0]);
        prev = cur;
        const int n = int(t.size()) + (early ? 1 : 0);
        bits = n >= 2048 ? 12 : n >= 1024 ? 11 : n >= 512 ? 10 : 9;
    }
    return out;
}

QByteArray predict(const QByteArray &in, const Obj &p) {
    const int pred = p["Predictor"].is(Obj::Num) ? p["Predictor"].integer() : 1;
    if (pred < 2) return in;
    const int colors = qBound(1, p["Colors"].is(Obj::Num) ? p["Colors"].integer() : 1, 32), bpc = qBound(1, p["BitsPerComponent"].is(Obj::Num) ? p["BitsPerComponent"].integer() : 8, 16), cols = qBound(1, p["Columns"].is(Obj::Num) ? p["Columns"].integer() : 1, 1 << 20);
    const int bpp = qMax(1, colors * bpc / 8), row = (colors * bpc * cols + 7) / 8;
    QByteArray out;
    if (pred == 2) {
        out = in;
        if (bpc == 8)
            for (qsizetype r = 0; r + row <= out.size(); r += row)
                for (int i = bpp; i < row; ++i) out[r + i] = char(uchar(out[r + i]) + uchar(out[r + i - bpp]));
        return out;
    }
    QByteArray prev(row, 0);
    for (qsizetype i = 0; i < in.size(); i += row + 1) {
        const int f = uchar(in[i]);
        QByteArray cur = in.mid(i + 1, row);
        cur.append(row - cur.size(), 0);
        for (int k = 0; k < row; ++k) {
            const int a = k >= bpp ? uchar(cur[k - bpp]) : 0, b = uchar(prev[k]), c = k >= bpp ? uchar(prev[k - bpp]) : 0;
            int add = 0;
            if (f == 1) add = a;
            else if (f == 2) add = b;
            else if (f == 3) add = (a + b) / 2;
            else if (f == 4) {
                const int q = a + b - c, pa = std::abs(q - a), pb = std::abs(q - b), pc = std::abs(q - c);
                add = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
            }
            cur[k] = char(uchar(cur[k]) + add);
        }
        out += cur;
        prev = cur;
    }
    return out;
}
}  // namespace

QByteArray File::data(const Obj &st) const {
    QByteArray b = st.s;
    const Obj &f = get(st["Filter"]), &p = get(st["DecodeParms"]);
    QVector<Obj> fs = f.is(Obj::Arr) ? f.a : f.is(Obj::Name) ? QVector<Obj>{f} : QVector<Obj>();
    for (int k = 0; k < fs.size(); ++k) {
        const QByteArray n = get(fs[k]).s;
        const Obj &pk = p.is(Obj::Arr) ? get(p.a.value(k)) : p;
        if (n == "FlateDecode" || n == "Fl") b = predict(inflate(b), pk);
        else if (n == "LZWDecode" || n == "LZW") b = predict(lzw(b, !pk["EarlyChange"].is(Obj::Num) || pk["EarlyChange"].integer() != 0), pk);
        else if (n == "ASCIIHexDecode" || n == "AHx") b = QByteArray::fromHex(b.left(b.indexOf('>') < 0 ? b.size() : b.indexOf('>')));
        else if (n == "ASCII85Decode" || n == "A85") b = ascii85(b);
        else return {};  // a picture
    }
    return b;
}

const Obj &File::object(int num) const {
    const auto c = m_cache.constFind(num);
    if (c != m_cache.constEnd()) return **c;
    const auto kept = std::make_shared<Obj>();
    m_cache.insert(num, kept);  // not round and round
    Obj o;
    if (const auto at = m_at.constFind(num); at != m_at.constEnd()) {
        Lexer l{m_b, *at};
        l.token();
        l.token();
        if (l.word("obj")) {
            o = l.value();
            l.ws();
            if (o.is(Obj::Dict) && l.word("stream")) {
                if (l.c() == '\r') ++l.i;
                if (l.c() == '\n') ++l.i;
                qsizetype len = -1;
                const Obj &ln = get(o["Length"]);
                if (ln.is(Obj::Num)) len = qsizetype(ln.n);
                const auto ends = [&](qsizetype n) {
                    if (n < 0 || l.i + n > m_b.size()) return false;
                    const QByteArray rest = m_b.mid(l.i + n, 20);
                    return rest.trimmed().startsWith("endstream");
                };
                if (!ends(len)) {
                    len = m_b.indexOf("endstream", l.i) - l.i;
                    if (len < 0) len = m_b.size() - l.i;
                    while (len > 0 && (m_b[l.i + len - 1] == '\n' || m_b[l.i + len - 1] == '\r')) --len;
                }
                o.t = Obj::Stream;
                o.s = m_b.mid(l.i, len);
            }
        }
    } else if (const auto in = m_in.constFind(num); in != m_in.constEnd() && in->first != num) {
        const Obj st = object(in->first);
        const QByteArray b = data(st);
        const int n = get(st["N"]).integer(), first = get(st["First"]).integer();
        Lexer head{b};
        for (int k = 0; k < n && !head.end(); ++k) {
            const int id = head.token().toInt(), off = head.token().toInt();
            if (id != num) continue;
            Lexer l{b, qMax(0, first + off)};
            o = l.value();
            break;
        }
    }
    *kept = std::move(o);
    return *kept;
}

const Obj &File::get(const Obj &o) const {
    const Obj *p = &o;
    for (int k = 0; p->is(Obj::Ref) && k < 32; ++k) p = &object(int(p->n));
    return p->is(Obj::Ref) ? NONE : *p;
}

bool File::xref(qsizetype at, int depth) {
    if (depth > 200 || at < 0 || at >= m_b.size()) return false;
    Lexer l{m_b, at};
    Obj tr;
    if (l.word("xref")) {
        for (;;) {
            l.ws();
            if (!std::isdigit(uchar(l.c()))) break;
            const int first = l.token().toInt(), n = l.token().toInt();
            if (n < 0 || n > 10000000) return false;
            for (int k = 0; k < n && !l.end(); ++k) {
                const qint64 off = l.token().toLongLong();
                l.token();
                const QByteArray kind = l.token();
                if (kind == "n" && off > 0 && !m_at.contains(first + k) && !m_in.contains(first + k)) m_at.insert(first + k, qsizetype(off));
            }
        }
        if (!l.word("trailer")) return false;
        tr = l.value();
        if (const Obj &x = tr["XRefStm"]; x.is(Obj::Num)) xref(qsizetype(x.n), depth + 1);
    } else {
        l.i = at;
        l.token();
        l.token();
        if (!l.word("obj")) return false;
        Obj o = l.value();
        if (!o.is(Obj::Dict) || !l.word("stream")) return false;
        if (l.c() == '\r') ++l.i;
        if (l.c() == '\n') ++l.i;
        qsizetype len = o["Length"].is(Obj::Num) ? qsizetype(o["Length"].n) : m_b.indexOf("endstream", l.i) - l.i;
        if (len < 0 || l.i + len > m_b.size()) return false;
        o.t = Obj::Stream;
        o.s = m_b.mid(l.i, len);
        const QByteArray b = data(o);
        int w[3] = {0, 0, 0};
        for (int k = 0; k < 3; ++k) w[k] = k < o["W"].a.size() ? qBound(0, o["W"].a[k].integer(), 8) : 0;
        QVector<int> index;
        if (o["Index"].is(Obj::Arr))
            for (const Obj &x : o["Index"].a) index << x.integer();
        else index = {0, o["Size"].integer()};
        const int row = w[0] + w[1] + w[2];
        if (row <= 0) return false;
        qsizetype p = 0;
        for (int s = 0; s + 1 < index.size(); s += 2)
            for (int k = 0; k < index[s + 1] && p + row <= b.size(); ++k, p += row) {
                qint64 f[3] = {1, 0, 0};
                qsizetype q = p;
                for (int c = 0; c < 3; ++c) {
                    if (w[c]) f[c] = 0;
                    for (int x = 0; x < w[c]; ++x) f[c] = f[c] << 8 | uchar(b[q++]);
                }
                const int id = index[s] + k;
                if (m_at.contains(id) || m_in.contains(id)) continue;
                if (f[0] == 1) m_at.insert(id, qsizetype(f[1]));
                else if (f[0] == 2) m_in.insert(id, {int(f[1]), int(f[2])});
            }
        tr = o;
        tr.t = Obj::Dict;
        tr.s.clear();
    }
    for (auto i = tr.d.cbegin(); i != tr.d.cend(); ++i)
        if (!m_trailer.d.contains(i.key())) m_trailer.d.insert(i.key(), i.value());
    m_trailer.t = Obj::Dict;
    if (const Obj &prev = tr["Prev"]; prev.is(Obj::Num)) xref(qsizetype(prev.n), depth + 1);
    return true;
}

// The table of contents is damaged: every object is looked for.
void File::scan() {
    m_at.clear();
    m_in.clear();
    m_cache.clear();
    m_trailer = Obj();
    m_trailer.t = Obj::Dict;
    static const QRegularExpression re(QStringLiteral("(?:^|[\\r\\n\\s])(\\d{1,9})\\s+(\\d{1,5})\\s+obj\\b"));
    const QString s = QString::fromLatin1(m_b);
    auto it = re.globalMatch(s);
    while (it.hasNext()) {
        const auto m = it.next();
        m_at.insert(m.captured(1).toInt(), m.capturedStart(1));
    }
    const auto ids = m_at.keys();
    for (const int id : ids) {
        const Obj &o = object(id);
        if (o.is(Obj::Stream) && o["Type"].s == "ObjStm") {
            const QByteArray b = data(o);
            Lexer l{b};
            for (int k = 0; k < get(o["N"]).integer() && !l.end(); ++k) {
                const int n = l.token().toInt();
                l.token();
                if (!m_at.contains(n)) m_in.insert(n, {id, k});
            }
        }
    }
    m_cache.clear();
    for (qsizetype p = m_b.indexOf("trailer"); p >= 0; p = m_b.indexOf("trailer", p + 7)) {
        Lexer l{m_b, p + 7};
        const Obj t = l.value();
        for (auto i = t.d.cbegin(); i != t.d.cend(); ++i) m_trailer.d.insert(i.key(), i.value());
    }
    if (!get(m_trailer["Root"]).is(Obj::Dict))
        for (const int id : m_at.keys() + m_in.keys())
            if (object(id)["Type"].s == "Catalog") {
                Obj ref;
                ref.t = Obj::Ref;
                ref.n = id;
                m_trailer.d.insert("Root", ref);
            }
}

void File::addPages(const Obj &node, QMap<QByteArray, Obj> inherited, int depth) {
    if (depth > 60 || m_pages.size() > 200000) return;
    const Obj &o = get(node);
    if (!o.is(Obj::Dict)) return;
    for (const char *k : {"Resources", "MediaBox", "CropBox", "Rotate"})
        if (o.d.contains(k)) inherited.insert(k, o[k]);
    const Obj &kids = get(o["Kids"]);
    if (kids.is(Obj::Arr) && o["Type"].s != "Page") {
        for (const Obj &k : kids.a) addPages(k, inherited, depth + 1);
        return;
    }
    Obj p = o;
    for (auto i = inherited.cbegin(); i != inherited.cend(); ++i)
        if (!p.d.contains(i.key())) p.d.insert(i.key(), i.value());
    m_pages.append(p);
}

void File::load() {
    if (!m_b.left(1024).contains("%PDF-")) throw Error{QStringLiteral("it isn't a PDF file")};
    const qsizetype sx = m_b.lastIndexOf("startxref");
    bool ok = false;
    if (sx >= 0) {
        Lexer l{m_b, sx + 9};
        ok = xref(qsizetype(l.token().toLongLong()), 0);
    }
    const auto tree = [&] {
        m_pages.clear();
        addPages(get(get(m_trailer["Root"])["Pages"]), {}, 0);
    };
    if (ok) tree();
    if (!ok || m_pages.isEmpty()) {
        scan();
        tree();
    }
    if (m_trailer.d.contains("Encrypt")) throw Error{QStringLiteral("the PDF is protected")};
    if (m_pages.isEmpty()) throw Error{QStringLiteral("the PDF has no pages, or is damaged")};
}

File::File(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) throw Error{QStringLiteral("%1 can't be read: %2").arg(path, f.errorString())};
    if (f.size() > 1ll << 30) throw Error{QStringLiteral("%1 is too big").arg(path)};
    m_b = f.readAll();
    load();
}

File File::fromData(const QByteArray &b) {
    File f;
    f.m_b = b;
    f.load();
    return f;
}

Obj File::page(int i) const { return m_pages.value(i); }

static QString textString(const QByteArray &s) {
    if (s.startsWith("\xFE\xFF")) {
        QString o;
        for (qsizetype i = 2; i + 1 < s.size(); i += 2) o += QChar(uchar(s[i]) << 8 | uchar(s[i + 1]));
        return o;
    }
    if (s.startsWith("\xEF\xBB\xBF")) return QString::fromUtf8(s.mid(3));
    return QString::fromLatin1(s);
}

QHash<QString, QString> File::info() const {
    QHash<QString, QString> h;
    const Obj &o = get(m_trailer["Info"]);
    for (auto i = o.d.cbegin(); i != o.d.cend(); ++i)
        if (get(i.value()).is(Obj::Str)) h.insert(QString::fromLatin1(i.key()), textString(get(i.value()).s));
    return h;
}

// ------------------------------------------------------------------------------------------------- text
namespace {
struct Font {
    bool wide = false;                 // two bytes for a character
    QHash<int, QString> uni;           // ToUnicode
    QString enc[256];
    QHash<int, double> width;
    double missing = 0.5;
    double space = 0.25;
};

// Windows' Latin letters, where they aren't Latin-1's
QChar winAnsi(int c) {
    static const ushort hi[32] = {0x20AC, 0x2022, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x2022, 0x017D, 0x2022,
                                  0x2022, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x2022, 0x017E, 0x0178};
    return c >= 0x80 && c < 0xA0 ? QChar(hi[c - 0x80]) : QChar(c);
}

QString glyphName(const QByteArray &n) {
    static const QHash<QByteArray, ushort> g{{"space", 0x20}, {"exclam", '!'}, {"quotedbl", '"'}, {"numbersign", '#'}, {"dollar", '$'}, {"percent", '%'}, {"ampersand", '&'}, {"quotesingle", '\''}, {"parenleft", '('}, {"parenright", ')'}, {"asterisk", '*'}, {"plus", '+'}, {"comma", ','}, {"hyphen", '-'}, {"period", '.'}, {"slash", '/'},
                                              {"zero", '0'}, {"one", '1'}, {"two", '2'}, {"three", '3'}, {"four", '4'}, {"five", '5'}, {"six", '6'}, {"seven", '7'}, {"eight", '8'}, {"nine", '9'}, {"colon", ':'}, {"semicolon", ';'}, {"less", '<'}, {"equal", '='}, {"greater", '>'}, {"question", '?'}, {"at", '@'}, {"bracketleft", '['}, {"backslash", '\\'}, {"bracketright", ']'},
                                              {"asciicircum", '^'}, {"underscore", '_'}, {"grave", '`'}, {"braceleft", '{'}, {"bar", '|'}, {"braceright", '}'}, {"asciitilde", '~'}, {"Euro", 0x20AC}, {"sterling", 0xA3}, {"yen", 0xA5}, {"cent", 0xA2}, {"section", 0xA7}, {"degree", 0xB0}, {"bullet", 0x2022}, {"endash", 0x2013}, {"emdash", 0x2014}, {"quoteleft", 0x2018}, {"quoteright", 0x2019},
                                              {"quotedblleft", 0x201C}, {"quotedblright", 0x201D}, {"quotedblbase", 0x201E}, {"ellipsis", 0x2026}, {"germandbls", 0xDF}, {"adieresis", 0xE4}, {"odieresis", 0xF6}, {"udieresis", 0xFC}, {"Adieresis", 0xC4}, {"Odieresis", 0xD6}, {"Udieresis", 0xDC}, {"eacute", 0xE9}, {"egrave", 0xE8}, {"ecircumflex", 0xEA}, {"edieresis", 0xEB}, {"aacute", 0xE1}, {"agrave", 0xE0}, {"acircumflex", 0xE2},
                                              {"atilde", 0xE3}, {"aring", 0xE5}, {"ae", 0xE6}, {"ccedilla", 0xE7}, {"iacute", 0xED}, {"igrave", 0xEC}, {"icircumflex", 0xEE}, {"ntilde", 0xF1}, {"oacute", 0xF3}, {"ograve", 0xF2}, {"ocircumflex", 0xF4}, {"otilde", 0xF5}, {"oslash", 0xF8}, {"uacute", 0xFA}, {"ugrave", 0xF9}, {"ucircumflex", 0xFB}, {"Eacute", 0xC9}, {"Egrave", 0xC8}, {"Aacute", 0xC1}, {"Agrave", 0xC0}, {"Ccedilla", 0xC7}, {"Ntilde", 0xD1},
                                              {"Oacute", 0xD3}, {"Uacute", 0xDA}, {"registered", 0xAE}, {"copyright", 0xA9}, {"trademark", 0x2122}, {"nbspace", 0xA0}, {"minus", 0x2212}, {"multiply", 0xD7}, {"plusminus", 0xB1}, {"onehalf", 0xBD}, {"mu", 0xB5}, {"guillemotleft", 0xAB}, {"guillemotright", 0xBB}};
    if (n == "fi") return QStringLiteral("fi");
    if (n == "fl") return QStringLiteral("fl");
    if (n == "ff") return QStringLiteral("ff");
    if (n == "ffi") return QStringLiteral("ffi");
    if (n.size() == 1) return QString(QLatin1Char(n[0]));
    if (const auto i = g.constFind(n); i != g.constEnd()) return QString(QChar(*i));
    if (n.startsWith("uni") && n.size() >= 7) {
        bool ok;
        const int v = n.mid(3, 4).toInt(&ok, 16);
        if (ok) return QString(QChar(v));
    }
    if (n.startsWith('u') && n.size() >= 5) {
        bool ok;
        const char32_t v = char32_t(n.mid(1).toUInt(&ok, 16));
        if (ok && v < 0x110000) return QString::fromUcs4(&v, 1);
    }
    return {};
}

QString utf16(const QByteArray &b) {
    QString o;
    for (qsizetype i = 0; i + 1 < b.size(); i += 2) o += QChar(uchar(b[i]) << 8 | uchar(b[i + 1]));
    return o;
}
int code(const QByteArray &b) {
    int v = 0;
    for (const char c : b.left(4)) v = v << 8 | uchar(c);
    return v;
}

void cmap(const QByteArray &b, QHash<int, QString> *out) {
    Lexer l{b};
    QVector<Obj> st;
    while (!l.end()) {
        l.ws();
        if (l.end()) break;
        const char c = l.c();
        if (c == '<' || c == '[' || c == '/' || c == '(' || std::isdigit(uchar(c))) {
            const qsizetype was = l.i;
            st.append(l.value());
            if (l.i == was) ++l.i;
            continue;
        }
        const QByteArray t = l.token();
        if (t == "endbfchar")
            for (int i = 0; i + 1 < st.size(); i += 2) out->insert(code(st[i].s), utf16(st[i + 1].s));
        else if (t == "endbfrange")
            for (int i = 0; i + 2 < st.size(); i += 3) {
                const int a = code(st[i].s), e = qMin(code(st[i + 1].s), a + 70000);
                if (st[i + 2].is(Obj::Arr))
                    for (int k = a; k <= e && k - a < st[i + 2].a.size(); ++k) out->insert(k, utf16(st[i + 2].a[k - a].s));
                else {
                    QString u = utf16(st[i + 2].s);
                    for (int k = a; k <= e; ++k) {
                        out->insert(k, u);
                        if (!u.isEmpty()) u[u.size() - 1] = QChar(u.back().unicode() + 1);
                    }
                }
            }
        if (t.startsWith("begin") || t.startsWith("end")) st.clear();
    }
}

Font fontOf(const File &f, const Obj &o) {
    Font x;
    for (int i = 0; i < 256; ++i) x.enc[i] = QString(winAnsi(i));
    const Obj &enc = f.get(o["Encoding"]);
    if (f.get(o["Subtype"]).s == "Type0") {
        x.wide = true;
        const Obj &desc = f.get(f.get(o["DescendantFonts"]).a.value(0));
        x.missing = desc["DW"].is(Obj::Num) ? desc["DW"].n / 1000 : 1;
        const Obj &w = f.get(desc["W"]);
        for (int i = 0; i + 1 < w.a.size();) {
            const int a = f.get(w.a[i]).integer();
            const Obj &second = f.get(w.a[i + 1]);
            if (second.is(Obj::Arr)) {
                for (int k = 0; k < second.a.size(); ++k) x.width.insert(a + k, f.get(second.a[k]).n / 1000);
                i += 2;
            } else {
                if (i + 2 >= w.a.size()) break;
                for (int k = a; k <= second.integer() && k - a < 70000; ++k) x.width.insert(k, f.get(w.a[i + 2]).n / 1000);
                i += 3;
            }
        }
    } else {
        const int first = f.get(o["FirstChar"]).integer();
        const Obj &w = f.get(o["Widths"]);
        for (int k = 0; k < w.a.size(); ++k) x.width.insert(first + k, f.get(w.a[k]).n / 1000);
        const Obj &diff = f.get(enc["Differences"]);
        int at = 0;
        for (const Obj &d : diff.a) {
            const Obj &v = f.get(d);
            if (v.is(Obj::Num)) at = v.integer();
            else if (v.is(Obj::Name)) {
                if (at >= 0 && at < 256) {
                    const QString g = glyphName(v.s);
                    if (!g.isEmpty()) x.enc[at] = g;
                }
                ++at;
            }
        }
        if (x.width.contains(32)) x.space = x.width[32];
    }
    const Obj &tu = f.get(o["ToUnicode"]);
    if (tu.is(Obj::Stream)) cmap(f.data(tu), &x.uni);
    return x;
}

struct M {
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    M operator*(const M &o) const { return {a * o.a + b * o.c, a * o.b + b * o.d, c * o.a + d * o.c, c * o.b + d * o.d, e * o.a + f * o.c + o.e, e * o.b + f * o.d + o.f}; }
};

struct Piece {
    double x, y, w, size;
    QString s;
};

struct Reader {
    const File &f;
    QVector<Piece> out;
    QHash<QByteArray, std::shared_ptr<Font>> fonts;
    int total = 0;

    void content(const QByteArray &b, const Obj &res, M ctm, int depth) {
        if (depth > 12 || out.size() > 500000) return;
        Lexer l{b};
        QVector<Obj> st;
        QVector<QPair<M, int>> saved;
        M tm, lm;
        double tc = 0, tw = 0, th = 1, tl = 0, ts = 0, rise = 0;
        const Font *font = nullptr;
        static const Font plain = [] {
            Font x;
            for (int i = 0; i < 256; ++i) x.enc[i] = QString(winAnsi(i));
            return x;
        }();
        const auto num = [&](int k) { return k >= 0 && k < st.size() ? st[k].n : 0.0; };
        const auto show = [&](const QByteArray &s) {
            const Font &x = font ? *font : plain;
            QString t;
            double w = 0;
            const M at = tm * ctm;
            const int step = x.wide ? 2 : 1;
            for (qsizetype i = 0; i + step <= s.size(); i += step) {
                const int c = x.wide ? uchar(s[i]) << 8 | uchar(s[i + 1]) : uchar(s[i]);
                QString u = x.uni.value(c);
                if (u.isEmpty() && !x.wide) u = x.enc[c];
                t += u;
                w += (x.width.value(c, x.missing) * ts + tc + (c == 32 && !x.wide ? tw : 0)) * th;
            }
            const double scale = std::hypot(at.a, at.b);
            const double size = ts * std::hypot(at.c, at.d);
            if (!t.isEmpty()) out.append({at.e + rise * at.c, at.f + rise * at.d, w * scale, size > 0 ? size : 1, t});
            tm = M{1, 0, 0, 1, w, 0} * tm;
        };
        const auto next = [&](double tx, double ty) {
            lm = M{1, 0, 0, 1, tx, ty} * lm;
            tm = lm;
        };
        while (!l.end()) {
            l.ws();
            if (l.end()) break;
            const char c = l.c();
            if (c == '<' || c == '[' || c == '/' || c == '(' || std::isdigit(uchar(c)) || c == '-' || c == '+' || c == '.') {
                const qsizetype was = l.i;
                st.append(l.value());
                if (l.i == was) ++l.i;
                if (st.size() > 4000) st.clear();
                continue;
            }
            const QByteArray op = l.token();
            const int n = int(st.size());
            if (++total > 5000000) return;
            if (op == "BT") tm = lm = M();
            else if (op == "Tf" && n >= 2) {
                ts = num(n - 1);
                const QByteArray k = st[n - 2].s;
                const Obj &fo = f.get(f.get(res["Font"])[k.constData()]);
                const QByteArray key = k + '|' + QByteArray::number(quintptr(&res), 16) + '|' + QByteArray::number(depth);
                if (!fonts.contains(key)) fonts.insert(key, std::make_shared<Font>(fontOf(f, fo)));
                font = fonts[key].get();
            } else if (op == "Td" && n >= 2) next(num(n - 2), num(n - 1));
            else if (op == "TD" && n >= 2) tl = -num(n - 1), next(num(n - 2), num(n - 1));
            else if (op == "Tm" && n >= 6) tm = lm = {num(n - 6), num(n - 5), num(n - 4), num(n - 3), num(n - 2), num(n - 1)};
            else if (op == "T*") next(0, -tl);
            else if (op == "TL" && n) tl = num(n - 1);
            else if (op == "Tc" && n) tc = num(n - 1);
            else if (op == "Tw" && n) tw = num(n - 1);
            else if (op == "Tz" && n) th = num(n - 1) / 100;
            else if (op == "Ts" && n) rise = num(n - 1);
            else if (op == "Tj" && n) show(st[n - 1].s);
            else if (op == "'" && n) next(0, -tl), show(st[n - 1].s);
            else if (op == "\"" && n >= 3) {
                tw = num(n - 3), tc = num(n - 2);
                next(0, -tl);
                show(st[n - 1].s);
            } else if (op == "TJ" && n) {
                for (const Obj &x : st[n - 1].a) {
                    if (x.is(Obj::Str)) show(x.s);
                    else if (x.is(Obj::Num)) tm = M{1, 0, 0, 1, -x.n / 1000 * ts * th, 0} * tm;
                }
            } else if (op == "q") saved.append({ctm, 0});
            else if (op == "Q") {
                if (!saved.isEmpty()) ctm = saved.takeLast().first;
            } else if (op == "cm" && n >= 6) ctm = M{num(n - 6), num(n - 5), num(n - 4), num(n - 3), num(n - 2), num(n - 1)} * ctm;
            else if (op == "Do" && n) {
                const Obj &x = f.get(f.get(res["XObject"])[st[n - 1].s.constData()]);
                if (x.is(Obj::Stream) && f.get(x["Subtype"]).s == "Form") {
                    M m;
                    const Obj &mx = f.get(x["Matrix"]);
                    if (mx.a.size() == 6) m = {f.get(mx.a[0]).n, f.get(mx.a[1]).n, f.get(mx.a[2]).n, f.get(mx.a[3]).n, f.get(mx.a[4]).n, f.get(mx.a[5]).n};
                    const Obj &own = f.get(x["Resources"]);
                    content(f.data(x), own.is(Obj::Dict) ? own : res, m * ctm, depth + 1);
                }
            } else if (op == "BI") {  // a picture in between
                const qsizetype e = b.indexOf("EI", l.i);
                l.i = e < 0 ? b.size() : e + 2;
            }
            st.clear();
        }
    }
};
}  // namespace

QVector<File::Word> File::words(int i) const {
    if (i < 0 || i >= m_pages.size()) return {};
    const Obj &p = m_pages[i];
    QByteArray b;
    const Obj &c = get(p["Contents"]);
    if (c.is(Obj::Arr))
        for (const Obj &x : c.a) b += data(get(x)) + '\n';
    else b = data(c);
    Reader r{*this, {}, {}, 0};
    r.content(b, get(p["Resources"]), M(), 0);
    double top = 842;
    const Obj &box = get(p["MediaBox"]);
    if (box.a.size() == 4) top = qMax(get(box.a[1]).n, get(box.a[3]).n);
    QVector<Word> w;
    for (const Piece &x : std::as_const(r.out)) w.append({x.x, top - x.y, x.w, x.size, x.s});
    return w;
}

QString File::text(int i) const {
    QVector<Word> w = words(i);
    std::stable_sort(w.begin(), w.end(), [](const Word &a, const Word &b) { return a.y < b.y; });
    // what stands on one height is a line
    QString out;
    double lastY = 0;
    for (int k = 0; k < w.size();) {
        int e = k + 1;
        const double tol = qMax(1.5, w[k].size * 0.4);
        while (e < w.size() && w[e].y - w[k].y < tol) ++e;
        std::stable_sort(w.begin() + k, w.begin() + e, [](const Word &a, const Word &b) { return a.x < b.x; });
        QString line;
        double end = 0, size = 10;
        for (int j = k; j < e; ++j) {
            const Word &x = w[j];
            size = qMax(1.0, x.size);
            const double gap = x.x - end;
            if (j > k && gap > size * 1.6) line += QLatin1Char('\t');  // a column further on
            else if (j > k && gap > size * 0.14 && !line.endsWith(QLatin1Char(' ')) && !x.s.startsWith(QLatin1Char(' '))) line += QLatin1Char(' ');
            line += x.s;
            end = qMax(end, x.x + x.w);
        }
        while (line.endsWith(QLatin1Char(' '))) line.chop(1);
        if (!out.isEmpty()) out += w[k].y - lastY > size * 2.2 ? QStringLiteral("\n\n") : QStringLiteral("\n");
        out += line.trimmed();
        lastY = w[k].y;
        k = e;
    }
    return out;
}

// ------------------------------------------------------------------------------------------------- writing
QVector<int> range(const QString &pages, int count) {
    QVector<int> v;
    const QString s = pages.trimmed();
    if (s.isEmpty()) {
        for (int i = 0; i < count; ++i) v << i;
        return v;
    }
    for (const QString &part : s.split(QRegularExpression(QStringLiteral("[,;]")), Qt::SkipEmptyParts)) {
        const QString t = part.trimmed();
        const bool span = t.contains(QLatin1Char('-'));
        bool oa = true, ob = true;
        const QString l = t.section(QLatin1Char('-'), 0, 0).trimmed(), r = t.section(QLatin1Char('-'), 1).trimmed();
        int a = l.isEmpty() ? 1 : l.toInt(&oa), b = !span ? a : r.isEmpty() ? count : r.toInt(&ob);
        if (!oa || !ob) throw Error{QStringLiteral("“%1” isn't a page or a range of pages").arg(t)};
        if (a < 1 || b > count || a > b) throw Error{QStringLiteral("there are no pages %1: the file has %2").arg(t).arg(count)};
        for (int i = a; i <= b; ++i) v << i - 1;
    }
    return v;
}

namespace {
QByteArray number(double n) {
    if (n == std::floor(n) && std::fabs(n) < 1e15) return QByteArray::number(qint64(n));
    QByteArray b = QByteArray::number(n, 'f', 6);
    while (b.endsWith('0')) b.chop(1);
    if (b.endsWith('.')) b.chop(1);
    return b;
}
QByteArray escaped(const QByteArray &s) {
    QByteArray o;
    for (const char c : s) {
        if (c > 32 && c < 127 && !delim(c) && c != '#') o += c;
        else o += '#' + QByteArray(1, c).toHex();
    }
    return o;
}

struct Writer {
    QByteArray out = QByteArray("%PDF-1.7\n%\xE2\xE3\xCF\xD3\n");
    QVector<qsizetype> at{0};
    int reserve() {
        at.append(0);
        return int(at.size()) - 1;
    }
    void put(int id, const QByteArray &body) {
        at[id] = out.size();
        out += QByteArray::number(id) + " 0 obj\n" + body + "\nendobj\n";
    }
    QByteArray finish(int root) {
        const qsizetype x = out.size();
        out += "xref\n0 " + QByteArray::number(at.size()) + "\n0000000000 65535 f \n";
        for (int i = 1; i < at.size(); ++i) out += QByteArray::number(at[i]).rightJustified(10, '0') + " 00000 n \n";
        out += "trailer\n<< /Size " + QByteArray::number(at.size()) + " /Root " + QByteArray::number(root) + " 0 R >>\nstartxref\n" + QByteArray::number(x) + "\n%%EOF\n";
        return out;
    }
};

struct Copier {
    const File &f;
    Writer &w;
    QHash<int, int> ids;
    QVector<int> todo;
    QByteArray text(const Obj &o, int depth = 0) {
        if (depth > 100) return "null";
        switch (o.t) {
        case Obj::Bool: return o.n ? "true" : "false";
        case Obj::Num: return number(o.n);
        case Obj::Str: return '<' + o.s.toHex() + '>';
        case Obj::Name: return '/' + escaped(o.s);
        case Obj::Arr: {
            QByteArray b = "[";
            for (const Obj &x : o.a) b += text(x, depth + 1) + ' ';
            return b + ']';
        }
        case Obj::Dict: return dict(o, depth);
        case Obj::Ref: {
            const int n = int(o.n);
            auto i = ids.constFind(n);
            if (i == ids.constEnd()) {
                i = ids.insert(n, w.reserve());
                todo.append(n);
            }
            return QByteArray::number(*i) + " 0 R";
        }
        default: return "null";
        }
    }
    QByteArray dict(const Obj &o, int depth, const QSet<QByteArray> &skip = {}) {
        QByteArray b = "<<";
        for (auto i = o.d.cbegin(); i != o.d.cend(); ++i)
            if (!skip.contains(i.key())) b += '/' + escaped(i.key()) + ' ' + text(i.value(), depth + 1) + ' ';
        return b + ">>";
    }
    void run() {
        while (!todo.isEmpty()) {
            const int n = todo.takeLast();
            const Obj o = f.object(n);
            if (o.is(Obj::Stream)) {
                QByteArray b = dict(o, 0, {"Length"});
                b.chop(2);
                b += "/Length " + QByteArray::number(o.s.size()) + " >>\nstream\n" + o.s + "\nendstream";
                w.put(ids[n], b);
            } else w.put(ids[n], text(o));
        }
    }
};
}  // namespace

int join(const QVector<Part> &parts, const QString &out) {
    Writer w;
    const int root = w.reserve(), pages = w.reserve();
    QByteArray kids;
    int n = 0;
    for (const Part &p : parts) {
        const File f(p.file);
        Copier c{f, w, {}, {}};
        for (const int i : range(p.pages, f.pages())) {
            const int id = w.reserve();
            Obj pg = f.page(i);
            QByteArray b = c.dict(pg, 0, {"Parent", "StructParents", "B", "Annots"});  // links to pages that may not be there are left out
            b.chop(2);
            w.put(id, b + "/Parent " + QByteArray::number(pages) + " 0 R >>");
            kids += QByteArray::number(id) + " 0 R ";
            ++n;
        }
        c.run();
    }
    if (!n) throw Error{QStringLiteral("there are no pages")};
    w.put(pages, "<</Type /Pages /Count " + QByteArray::number(n) + " /Kids [" + kids + "]>>");
    w.put(root, "<</Type /Catalog /Pages " + QByteArray::number(pages) + " 0 R>>");
    QSaveFile o(out);
    if (!o.open(QIODevice::WriteOnly) || o.write(w.finish(root)) < 0 || !o.commit()) throw Error{QStringLiteral("%1 can't be written: %2").arg(out, o.errorString())};
    return n;
}

QByteArray simple(const QStringList &texts) {
    Writer w;
    const int root = w.reserve(), pages = w.reserve(), font = w.reserve();
    w.put(font, "<</Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding>>");
    QByteArray kids;
    for (const QString &t : texts) {
        QByteArray c = "BT /F1 11 Tf 14 TL 60 780 Td\n";
        for (const QString &l : t.split(QLatin1Char('\n'))) {
            QByteArray s;
            for (const QChar q : l) {
                char ch = '?';
                for (int k = 32; k < 256; ++k)
                    if (winAnsi(k) == q) ch = char(k);
                if (ch == '(' || ch == ')' || ch == '\\') s += '\\';
                s += ch;
            }
            c += '(' + s + ") Tj T*\n";
        }
        c += "ET";
        const int content = w.reserve(), page = w.reserve();
        const QByteArray z = qCompress(c, 9).mid(4);
        w.put(content, "<</Filter /FlateDecode /Length " + QByteArray::number(z.size()) + ">>\nstream\n" + z + "\nendstream");
        w.put(page, "<</Type /Page /Parent " + QByteArray::number(pages) + " 0 R /MediaBox [0 0 595 842] /Contents " + QByteArray::number(content) + " 0 R /Resources <</Font <</F1 " + QByteArray::number(font) + " 0 R>>>>>>");
        kids += QByteArray::number(page) + " 0 R ";
    }
    w.put(pages, "<</Type /Pages /Count " + QByteArray::number(texts.size()) + " /Kids [" + kids + "]>>");
    w.put(root, "<</Type /Catalog /Pages " + QByteArray::number(pages) + " 0 R>>");
    return w.finish(root);
}
}  // namespace Pdf
