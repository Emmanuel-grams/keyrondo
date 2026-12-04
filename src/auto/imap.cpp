#include "auto/imap.h"

#include <QElapsedTimer>
#include <QHash>
#include <QSet>
#include <QLocale>
#include <QRegularExpression>
#include <QSslSocket>
#include <QStringDecoder>
#include <QTimeZone>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <array>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace Imap {
namespace {
// ------------------------------------------------------------------------------------------- what's said, taken apart
struct Node {
    enum Kind { Nil, Atom, Str, List } k = Nil;
    QByteArray s;
    QVector<Node> l;
    bool isList() const { return k == List; }
    QByteArray up() const { return s.toUpper(); }
    const Node &at(int i) const {
        static const Node none;
        return k == List && i >= 0 && i < l.size() ? l[i] : none;
    }
    qint64 num() const { return s.toLongLong(); }
};

// A response, with each literal ("{12}" and its bytes) read apart beforehand and taken in order.
struct Parser {
    const QByteArray &t;
    const QVector<QByteArray> &lits;
    int pos = 0, li = 0;
    void space() {
        while (pos < t.size() && t[pos] == ' ') ++pos;
    }
    Node node() {
        space();
        Node n;
        if (pos >= t.size()) return n;
        const char c = t[pos];
        if (c == '(') {
            ++pos;
            n.k = Node::List;
            for (;;) {
                space();
                if (pos >= t.size()) break;
                if (t[pos] == ')') {
                    ++pos;
                    break;
                }
                n.l.append(node());
            }
            return n;
        }
        if (c == '"') {
            ++pos;
            n.k = Node::Str;
            while (pos < t.size() && t[pos] != '"') {
                if (t[pos] == '\\' && pos + 1 < t.size()) ++pos;
                n.s += t[pos++];
            }
            ++pos;
            return n;
        }
        if (c == '{') {
            const int e = int(t.indexOf('}', pos));
            if (e > pos) {
                pos = e + 1;
                n.k = Node::Str;
                if (li < lits.size()) n.s = lits[li++];
                return n;
            }
        }
        // an atom, up to a space or a bracket; what's in [ ] belongs to it, spaces too: BODY[HEADER.FIELDS (FROM)]
        const int start = pos;
        while (pos < t.size()) {
            const char x = t[pos];
            if (x == '[') {
                const int e = int(t.indexOf(']', pos));
                pos = e < 0 ? int(t.size()) : e + 1;
                continue;
            }
            if (x == ' ' || x == '(' || x == ')') break;
            ++pos;
        }
        if (pos == start) {  // a bracket too many
            ++pos;
            return n;
        }
        n.s = t.mid(start, pos - start);
        n.k = n.s.compare("NIL", Qt::CaseInsensitive) == 0 ? Node::Nil : Node::Atom;
        return n;
    }
};

// A command: text, and strings that have to go as literals (letters other than ASCII), each when the server is ready.
struct Cmd {
    QVector<QByteArray> text{QByteArray()};
    QVector<QByteArray> lits;
    Cmd &operator<<(const QByteArray &b) {
        text.last() += b;
        return *this;
    }
    Cmd &operator<<(const char *b) {
        text.last() += b;
        return *this;
    }
    Cmd &str(const QString &s) {
        const QByteArray u = s.toUtf8();
        bool plain = true;
        for (const char c : u) plain &= uchar(c) >= 0x20 && uchar(c) <= 0x7e;
        if (plain) {
            QByteArray q = u;
            q.replace('\\', "\\\\").replace('"', "\\\"");
            text.last() += '"' + q + '"';
        } else {
            text.last() += '{' + QByteArray::number(u.size()) + '}';
            lits << u;
            text << QByteArray();
        }
        return *this;
    }
};

bool ascii(const QString &s) {
    for (const QChar c : s)
        if (c.unicode() > 0x7e) return false;
    return true;
}

QByteArray qp(const QByteArray &d) {
    QByteArray o;
    o.reserve(d.size());
    for (qsizetype i = 0; i < d.size(); ++i) {
        const char c = d[i];
        if (c == '=' && i + 1 < d.size()) {
            if (d[i + 1] == '\r' || d[i + 1] == '\n') {  // a line that goes on
                i += d[i + 1] == '\r' && i + 2 < d.size() && d[i + 2] == '\n' ? 2 : 1;
                continue;
            }
            if (i + 2 < d.size() && isxdigit(uchar(d[i + 1])) && isxdigit(uchar(d[i + 2]))) {
                o += char(QByteArray::fromHex(d.mid(i + 1, 2)).at(0));
                i += 2;
                continue;
            }
        }
        o += c;
    }
    return o;
}

// bytes that aren't encoded: UTF-8, or else as Windows has it in Western Europe
QString plain(const QByteArray &b) {
    QStringDecoder u(QStringDecoder::Utf8);
    const QString s = u(b);
    return u.hasError() ? toText(b, QStringLiteral("windows-1252")) : s;
}

QDateTime internalDate(const QByteArray &s) {
    static const QRegularExpression re(QStringLiteral("(\\d{1,2})-(\\w{3})-(\\d{4}) (\\d\\d):(\\d\\d):(\\d\\d) ([+-])(\\d\\d)(\\d\\d)"));
    const auto m = re.match(QString::fromLatin1(s).trimmed());
    if (!m.hasMatch()) return {};
    static const QString months = QStringLiteral("janfebmaraprmayjunjulaugsepoctnovdec");
    const int month = int(months.indexOf(m.captured(2).toLower())) / 3 + 1;
    const int off = (m.captured(8).toInt() * 3600 + m.captured(9).toInt() * 60) * (m.captured(7) == QLatin1String("-") ? -1 : 1);
    const QDateTime d(QDate(m.captured(3).toInt(), month, m.captured(1).toInt()), QTime(m.captured(4).toInt(), m.captured(5).toInt(), m.captured(6).toInt()), QTimeZone::fromSecondsAheadOfUtc(off));
    return d.toLocalTime();
}

QString addresses(const Node &n, QString *firstName, QString *firstAddress) {
    QStringList out;
    for (const Node &a : n.l) {
        if (a.at(3).k == Node::Nil) continue;  // the start or end of a group
        const QString name = decodeHeader(a.at(0).s).trimmed(), addr = QString::fromUtf8(a.at(2).s) + QLatin1Char('@') + QString::fromUtf8(a.at(3).s);
        if (firstAddress && firstAddress->isEmpty()) {
            *firstAddress = addr;
            *firstName = name.isEmpty() ? addr : name;
        }
        out << (name.isEmpty() ? addr : QStringLiteral("%1 <%2>").arg(name, addr));
    }
    return out.join(QStringLiteral("; "));
}

void envelope(const Node &e, Mail *m) {
    m->subject = decodeHeader(e.at(1).s).trimmed();
    addresses(e.at(2), &m->from, &m->address);
    m->to = addresses(e.at(5), nullptr, nullptr);
    m->cc = addresses(e.at(6), nullptr, nullptr);
    m->messageId = QString::fromUtf8(e.at(9).s).trimmed();
}

// A parameter list: ("CHARSET" "UTF-8" "NAME" "x.pdf"); RFC 2231 names (FILENAME*=utf-8''%C3%A4.pdf) too.
QString param(const Node &list, const char *key) {
    for (int i = 0; i + 1 < list.l.size(); i += 2) {
        const QByteArray k = list.l[i].up();
        if (k == key) return decodeHeader(list.l[i + 1].s);
        if (k == QByteArray(key) + '*') {
            const QByteArray v = list.l[i + 1].s;
            const qsizetype a = v.indexOf('\''), b = a < 0 ? -1 : v.indexOf('\'', a + 1);
            if (b < 0) return QString::fromUtf8(QByteArray::fromPercentEncoding(v));
            return toText(QByteArray::fromPercentEncoding(v.mid(b + 1)), QString::fromLatin1(v.left(a)));
        }
    }
    return {};
}

void walk(const Node &n, const QString &sec, QVector<Part> *out) {
    if (!n.isList() || n.l.isEmpty()) return;
    if (n.l[0].isList()) {  // several parts
        for (int i = 0; i < n.l.size() && n.l[i].isList(); ++i) walk(n.l[i], sec.isEmpty() ? QString::number(i + 1) : sec + QLatin1Char('.') + QString::number(i + 1), out);
        return;
    }
    Part p;
    p.section = sec.isEmpty() ? QStringLiteral("1") : sec;
    p.type = QString::fromLatin1(n.at(0).s + '/' + n.at(1).s).toLower();
    p.charset = param(n.at(2), "CHARSET");
    p.name = param(n.at(2), "NAME");
    p.contentId = QString::fromUtf8(n.at(3).s);
    p.encoding = QString::fromLatin1(n.at(5).s).toLower();
    p.size = n.at(6).num();
    const int ext = p.type.startsWith(QLatin1String("text/")) ? 8 : p.type == QLatin1String("message/rfc822") ? 10 : 7;
    const Node &disp = n.at(ext + 1);
    if (disp.isList()) {
        p.disposition = QString::fromLatin1(disp.at(0).s).toLower();
        const QString f = param(disp.at(1), "FILENAME");
        if (!f.isEmpty()) p.name = f;
    }
    if (p.name.isEmpty() && p.type == QLatin1String("message/rfc822")) p.name = QStringLiteral("Mail %1.eml").arg(p.section);
    if (p.name.isEmpty() && p.disposition == QLatin1String("attachment")) p.name = QStringLiteral("Attachment %1").arg(p.section);
    out->append(p);
}

UINT codePage(const QString &cs) {
    static const QHash<QString, UINT> known = {{"iso-8859-1", 1252}, {"latin1", 1252}, {"us-ascii", 20127}, {"koi8-r", 20866}, {"koi8-u", 21866}, {"shift_jis", 932}, {"sjis", 932}, {"x-sjis", 932},
                                               {"euc-jp", 20932}, {"iso-2022-jp", 50220}, {"gb2312", 936}, {"gbk", 936}, {"gb18030", 54936}, {"big5", 950}, {"euc-kr", 949}, {"ks_c_5601-1987", 949},
                                               {"utf-7", 65000}, {"tis-620", 874}, {"windows-874", 874}, {"iso-8859-15", 28605}, {"iso-8859-8-i", 28598}};
    if (known.contains(cs)) return known.value(cs);
    static const QRegularExpression win(QStringLiteral("^(?:windows|cp|x-cp)-?(125\\d)$")), iso(QStringLiteral("^iso[-_]?8859-(\\d{1,2})$"));
    if (const auto m = win.match(cs); m.hasMatch()) return m.captured(1).toUInt();
    if (const auto m = iso.match(cs); m.hasMatch() && m.captured(1).toInt() >= 2 && m.captured(1).toInt() <= 15) return 28590 + m.captured(1).toUInt();
    return 0;
}
}  // namespace

// ----------------------------------------------------------------------------------------------------------- MIME
QString toText(const QByteArray &data, const QString &charset) {
    const QString cs = charset.trimmed().toLower().remove(QLatin1Char('"'));
    if (cs.isEmpty() || cs == QLatin1String("utf-8") || cs == QLatin1String("utf8")) {
        QStringDecoder u(QStringDecoder::Utf8);
        const QString s = u(data);
        return u.hasError() && !cs.isEmpty() ? s : u.hasError() ? toText(data, QStringLiteral("windows-1252")) : s;
    }
    if (const UINT cp = codePage(cs)) {
        const int n = MultiByteToWideChar(cp, 0, data.constData(), int(data.size()), nullptr, 0);
        if (n > 0 || data.isEmpty()) {
            QString s(n, Qt::Uninitialized);
            MultiByteToWideChar(cp, 0, data.constData(), int(data.size()), reinterpret_cast<wchar_t *>(s.data()), n);
            return s;
        }
    }
    QStringDecoder d(cs.toLatin1().constData());
    if (d.isValid()) return d(data);
    return QString::fromLatin1(data);
}

QString decodeHeader(const QByteArray &raw) {
    QByteArray h = raw;
    h.replace("\r\n", "").replace('\n', "");  // one header over several lines
    static const QRegularExpression word(QStringLiteral("=\\?([^?\\s]+)\\?([bBqQ])\\?([^?\\s]*)\\?="));
    const QString lat = QString::fromLatin1(h);
    QString out;
    qsizetype at = 0;
    bool lastWord = false;
    auto it = word.globalMatch(lat);
    while (it.hasNext()) {
        const auto m = it.next();
        const QByteArray between = h.mid(at, m.capturedStart() - at);
        if (!(lastWord && between.trimmed().isEmpty())) out += plain(between);  // between two encoded words, spaces don't count
        QByteArray data = m.captured(3).toLatin1();
        if (m.captured(2).compare(QLatin1String("B"), Qt::CaseInsensitive) == 0) data = QByteArray::fromBase64(data);
        else data = qp(data.replace('_', ' '));
        out += toText(data, m.captured(1).section(QLatin1Char('*'), 0, 0));
        at = m.capturedEnd();
        lastWord = true;
    }
    out += plain(h.mid(at));
    return out;
}

QByteArray decodeBody(const QByteArray &data, const QString &encoding) {
    const QString e = encoding.toLower();
    if (e == QLatin1String("base64")) return QByteArray::fromBase64(data);
    if (e == QLatin1String("quoted-printable")) return qp(data);
    return data;
}

QString htmlText(const QString &html) {
    using RE = QRegularExpression;
    QString s = html;
    s.remove(RE(QStringLiteral("<(style|script|head)\\b[^>]*>.*?</\\1\\s*>"), RE::CaseInsensitiveOption | RE::DotMatchesEverythingOption));
    s.remove(RE(QStringLiteral("<!--.*?-->"), RE::DotMatchesEverythingOption));
    s.replace(RE(QStringLiteral("\\s+")), QStringLiteral(" "));
    s.replace(RE(QStringLiteral("<br\\s*/?>"), RE::CaseInsensitiveOption), QStringLiteral("\n"));
    s.replace(RE(QStringLiteral("(</(p|div|tr|li|h\\d|table|blockquote|ul|ol)\\s*>\\s*)+"), RE::CaseInsensitiveOption), QStringLiteral("\n"));  // block ends in a row: one line
    s.replace(RE(QStringLiteral("</t[dh]\\s*>"), RE::CaseInsensitiveOption), QStringLiteral("\t"));
    s.remove(RE(QStringLiteral("<[^>]*>")));
    static const QHash<QString, QString> named = {{"nbsp", " "}, {"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""}, {"apos", "'"}, {"euro", "€"}, {"copy", "©"}, {"reg", "®"}, {"hellip", "…"}, {"ndash", "–"}, {"mdash", "—"}, {"laquo", "«"}, {"raquo", "»"}, {"auml", "ä"}, {"ouml", "ö"}, {"uuml", "ü"}, {"Auml", "Ä"}, {"Ouml", "Ö"}, {"Uuml", "Ü"}, {"szlig", "ß"}, {"eacute", "é"}, {"egrave", "è"}};
    static const RE entity(QStringLiteral("&(#x[0-9a-fA-F]+|#\\d+|[a-zA-Z]+);"));
    QString out;
    qsizetype at = 0;
    auto it = entity.globalMatch(s);
    while (it.hasNext()) {
        const auto m = it.next();
        out += s.mid(at, m.capturedStart() - at);
        const QString e = m.captured(1);
        if (e.startsWith(QLatin1String("#x"))) out += QString::fromUcs4(std::array<char32_t, 1>{char32_t(e.mid(2).toUInt(nullptr, 16))}.data(), 1);
        else if (e.startsWith(QLatin1Char('#'))) out += QString::fromUcs4(std::array<char32_t, 1>{char32_t(e.mid(1).toUInt())}.data(), 1);
        else out += named.value(e, m.captured(0));
        at = m.capturedEnd();
    }
    out += s.mid(at);
    QStringList lines = out.split(QLatin1Char('\n'));
    for (QString &l : lines) l = l.trimmed();
    out = lines.join(QLatin1Char('\n'));
    out.replace(RE(QStringLiteral("\n{3,}")), QStringLiteral("\n\n"));
    return out.trimmed();
}

QByteArray encodeFolder(const QString &name) {
    QByteArray out;
    QString run;
    const auto flush = [&] {
        if (run.isEmpty()) return;
        QByteArray u;
        for (const QChar c : std::as_const(run)) {
            u += char(c.unicode() >> 8);
            u += char(c.unicode() & 0xff);
        }
        out += '&' + u.toBase64(QByteArray::OmitTrailingEquals).replace('/', ',') + '-';
        run.clear();
    };
    for (const QChar c : name) {
        const ushort u = c.unicode();
        if (u >= 0x20 && u <= 0x7e) {
            flush();
            out += u == '&' ? QByteArray("&-") : QByteArray(1, char(u));
        } else run += c;
    }
    flush();
    return out;
}

QString decodeFolder(const QByteArray &n) {
    for (const char c : n)
        if (uchar(c) >= 0x80) return QString::fromUtf8(n);  // a server that speaks UTF-8
    QString out;
    for (qsizetype i = 0; i < n.size(); ++i) {
        if (n[i] != '&') {
            out += QLatin1Char(n[i]);
            continue;
        }
        const qsizetype e = n.indexOf('-', i);
        if (e < 0) {
            out += QString::fromLatin1(n.mid(i));
            break;
        }
        if (e == i + 1) out += QLatin1Char('&');
        else {
            const QByteArray u = QByteArray::fromBase64(n.mid(i + 1, e - i - 1).replace(',', '/'));
            for (qsizetype k = 0; k + 1 < u.size(); k += 2) out += QChar(ushort((uchar(u[k]) << 8) | uchar(u[k + 1])));
        }
        i = e;
    }
    return out;
}

// ------------------------------------------------------------------------------------------------------------ mails
bool Part::attachment() const {
    if (name.isEmpty()) return false;
    // a picture shown inside the text (a logo in a signature) isn't something sent along
    return !(disposition != QLatin1String("attachment") && !contentId.isEmpty() && type.startsWith(QLatin1String("image/")));
}

QStringList Mail::files() const {
    QStringList l;
    for (const Part &p : parts)
        if (p.attachment()) l << p.name;
    return l;
}

const Part *Mail::textPart() const {
    for (const char *t : {"text/plain", "text/html"})
        for (const Part &p : parts)
            if (p.type == QLatin1String(t) && !p.attachment()) return &p;
    return nullptr;
}

QString Mail::id(const Server &s) const {
    QUrl u;
    u.setScheme(QStringLiteral("imap"));
    u.setUserName(s.entry);
    u.setHost(s.host);
    u.setPort(s.port);
    u.setPath(QLatin1Char('/') + folder);
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("security"), s.security);
    q.addQueryItem(QStringLiteral("validity"), QString::number(validity));
    q.addQueryItem(QStringLiteral("uid"), QString::number(uid));
    u.setQuery(q);
    return u.toString(QUrl::FullyEncoded);
}

bool parseId(const QString &id, Where *out) {
    const QUrl u(id.trimmed(), QUrl::TolerantMode);
    if (u.scheme() != QLatin1String("imap") || u.host().isEmpty()) return false;
    const QUrlQuery q(u);
    out->server = Server();
    out->server.host = u.host();
    out->server.port = u.port(993);
    out->server.entry = u.userName(QUrl::FullyDecoded);
    out->server.security = q.hasQueryItem(QStringLiteral("security")) ? q.queryItemValue(QStringLiteral("security")) : QStringLiteral("tls");
    out->folder = u.path(QUrl::FullyDecoded).mid(1);
    out->validity = q.queryItemValue(QStringLiteral("validity")).toUInt();
    out->uid = q.queryItemValue(QStringLiteral("uid")).toUInt();
    return out->uid > 0;
}

// --------------------------------------------------------------------------------------------------------- session
struct Session::Impl {
    Go go;
    QSslSocket k;
    QByteArray in;
    int tag = 0;
    Server server;
    QSet<QByteArray> caps;
    QByteArray delim = "/";
    struct Box {
        QString name;
        QStringList flags;
    };
    QVector<Box> boxes;
    bool listed = false;
    QString selected;
    bool writable = false;
    quint32 validity = 0, next = 0;
    QString said;  // the server's last words

    using Got = std::function<void(const QByteArray &, const QVector<QByteArray> &)>;
    bool alive() const { return !go || go(); }
    bool fill(int ms) {
        if (k.bytesAvailable()) {
            in += k.readAll();
            return true;
        }
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms) {
            if (!alive()) return false;
            if (k.state() != QAbstractSocket::ConnectedState && !k.bytesAvailable()) return false;
            k.waitForReadyRead(100);
            if (k.bytesAvailable()) {
                in += k.readAll();
                return true;
            }
        }
        return false;
    }
    bool line(QByteArray *out) {
        for (;;) {
            const qsizetype n = in.indexOf("\r\n");
            if (n >= 0) {
                *out = in.left(n);
                in.remove(0, n + 2);
                return true;
            }
            if (!fill(60000)) return false;
        }
    }
    bool bytes(qint64 n, QByteArray *out) {
        while (in.size() < n)
            if (!fill(120000)) return false;
        *out = in.left(n);
        in.remove(0, n);
        return true;
    }
    bool response(QByteArray *text, QVector<QByteArray> *lits) {
        text->clear();
        lits->clear();
        for (;;) {
            QByteArray l;
            if (!line(&l)) return false;
            *text += l;
            if (l.endsWith('}')) {
                const qsizetype o = l.lastIndexOf('{');
                bool ok = false;
                const qint64 n = o < 0 ? -1 : l.mid(o + 1, l.size() - o - 2).replace("+", "").toLongLong(&ok);
                if (ok && n >= 0) {
                    QByteArray lit;
                    if (!bytes(n, &lit)) return false;
                    lits->append(lit);
                    continue;
                }
            }
            return true;
        }
    }
    void send(const QByteArray &b) {
        k.write(b);
        k.flush();
        QElapsedTimer t;
        t.start();
        while (k.bytesToWrite() > 0 && t.elapsed() < 120000 && alive() && k.state() == QAbstractSocket::ConnectedState) k.waitForBytesWritten(100);
    }
    QString lost() const {
        if (!alive()) return QStringLiteral("stopped");
        return QStringLiteral("%1 doesn't answer").arg(server.host) + (k.error() != QAbstractSocket::UnknownSocketError ? QStringLiteral(": ") + k.errorString() : QString());
    }
    // what a server says in brackets, in any line: its abilities, and about the open folder
    void codes(const QByteArray &x) {
        const qsizetype c = x.indexOf("[CAPABILITY ");
        if (x.startsWith("* CAPABILITY ") || c >= 0) {
            QByteArray list = c >= 0 ? x.mid(c + 12, x.indexOf(']', c) - c - 12) : x.mid(13);
            caps.clear();
            for (const QByteArray &w : list.split(' '))
                if (!w.isEmpty()) caps.insert(w.toUpper());
        }
        const auto number = [&](const char *code, quint32 *to) {
            const qsizetype i = x.indexOf(code);
            if (i >= 0) *to = x.mid(i + qstrlen(code)).split(']').first().trimmed().toUInt();
        };
        number("[UIDVALIDITY ", &validity);
        number("[UIDNEXT ", &next);
        if (x.contains("[READ-WRITE]")) writable = true;
        if (x.contains("[READ-ONLY]")) writable = false;
    }
    QString refused(const QByteArray &rest) {  // "NO [AUTHENTICATIONFAILED] Invalid credentials"
        QByteArray w = rest.mid(rest.indexOf(' ') + 1);
        if (w.startsWith('[')) w = w.mid(w.indexOf(']') + 1);
        said = QString::fromUtf8(w).trimmed();
        if (said.isEmpty()) said = QString::fromUtf8(rest).trimmed();
        return QStringLiteral("%1 says: %2").arg(server.host, said);
    }
    QString run(const Cmd &c, const Got &got = {}) {
        if (k.state() != QAbstractSocket::ConnectedState) return QStringLiteral("the connection to %1 is gone").arg(server.host);
        const QByteArray t = 'k' + QByteArray::number(++tag);
        QByteArray x;
        QVector<QByteArray> ls;
        send(t + ' ' + c.text[0]);
        for (int i = 0; i < c.lits.size(); ++i) {
            send("\r\n");
            for (;;) {  // the server says when it's ready for it
                if (!response(&x, &ls)) return lost();
                if (x.startsWith('+')) break;
                if (x.startsWith(t + ' ')) return refused(x.mid(t.size() + 1));
                codes(x);
                if (got && x.startsWith("* ")) got(x, ls);
            }
            send(c.lits[i]);
            send(c.text[i + 1]);
        }
        send("\r\n");
        for (;;) {
            if (!response(&x, &ls)) return lost();
            if (x.startsWith(t + ' ')) {
                codes(x);
                const QByteArray rest = x.mid(t.size() + 1);
                return rest.startsWith("OK") ? QString() : refused(rest);
            }
            if (x.startsWith("* ")) {
                codes(x);
                if (got) got(x, ls);
            }
        }
    }
    // PLAIN without the answer in the command itself: the server asks first
    QString authenticate(const QByteArray &b64) {
        const QByteArray t = 'k' + QByteArray::number(++tag);
        send(t + " AUTHENTICATE PLAIN\r\n");
        QByteArray x;
        QVector<QByteArray> ls;
        for (;;) {
            if (!response(&x, &ls)) return lost();
            if (x.startsWith('+')) break;
            if (x.startsWith(t + ' ')) return refused(x.mid(t.size() + 1));
        }
        send(b64 + "\r\n");
        for (;;) {
            if (!response(&x, &ls)) return lost();
            if (x.startsWith('+')) {  // something it doesn't like: called off
                send("*\r\n");
                continue;
            }
            if (x.startsWith(t + ' ')) {
                codes(x);
                const QByteArray rest = x.mid(t.size() + 1);
                return rest.startsWith("OK") ? QString() : refused(rest);
            }
            codes(x);
        }
    }
    void list() {
        if (listed) return;
        listed = true;
        run(Cmd() << "LIST \"\" \"*\"", [this](const QByteArray &x, const QVector<QByteArray> &ls) {
            if (!x.startsWith("* LIST ")) return;
            Parser p{x, ls};
            p.pos = 7;
            const Node flags = p.node(), sep = p.node(), name = p.node();
            Box b;
            b.name = decodeFolder(name.s);
            for (const Node &f : flags.l) b.flags << QString::fromLatin1(f.s).toLower();
            if (sep.k != Node::Nil && !sep.s.isEmpty()) delim = sep.s;
            boxes << b;
        });
    }
    QString expunge(quint32 uid) {
        const QByteArray n = QByteArray::number(uid);
        if (QString e = run(Cmd() << "UID STORE " << n << " +FLAGS.SILENT (\\Deleted)"); !e.isEmpty()) return e;
        return run(Cmd() << (caps.contains("UIDPLUS") ? "UID EXPUNGE " + n : QByteArray("EXPUNGE")));
    }
};

Session::Session(Go go) : d(new Impl) { d->go = std::move(go); }
Session::~Session() { close(); }
QString Session::host() const { return d->server.host; }
quint32 Session::validity() const { return d->validity; }
quint32 Session::next() const { return d->next; }

QString Session::open(const Server &s) {
    d->server = s;
    if (s.host.trimmed().isEmpty()) return QStringLiteral("which mail server? Its name, such as imap.gmail.com");
    const quint16 port = quint16(qBound(1, s.port, 65535));
    if (s.security == QLatin1String("tls")) {
        d->k.connectToHostEncrypted(s.host.trimmed(), port);
        if (!d->k.waitForEncrypted(20000)) return QStringLiteral("%1 doesn't answer: %2").arg(s.host, d->k.errorString());
    } else {
        d->k.connectToHost(s.host.trimmed(), port);
        if (!d->k.waitForConnected(20000)) return QStringLiteral("%1 doesn't answer: %2").arg(s.host, d->k.errorString());
    }
    QByteArray hello;
    QVector<QByteArray> ls;
    if (!d->response(&hello, &ls)) return d->lost();
    if (hello.startsWith("* BYE")) return QStringLiteral("%1 doesn't want to: %2").arg(s.host, QString::fromUtf8(hello.mid(6)));
    d->codes(hello);
    const bool already = hello.startsWith("* PREAUTH");
    if (d->caps.isEmpty()) d->run(Cmd() << "CAPABILITY");
    if (s.security == QLatin1String("starttls")) {
        if (!d->caps.contains("STARTTLS")) return QStringLiteral("%1 has no encryption (STARTTLS): choose TLS, port 993").arg(s.host);
        if (const QString e = d->run(Cmd() << "STARTTLS"); !e.isEmpty()) return e;
        d->in.clear();
        d->k.startClientEncryption();
        if (!d->k.waitForEncrypted(20000)) return QStringLiteral("%1: %2").arg(s.host, d->k.errorString());
        d->caps.clear();
        d->run(Cmd() << "CAPABILITY");
    }
    if (already) return {};
    if (s.user.isEmpty()) return QStringLiteral("%1 wants a user name and password: choose one from the vault").arg(s.host);
    // never in the open, unless it's this PC
    if (!d->k.isEncrypted() && !d->k.peerAddress().isLoopback()) return QStringLiteral("a password isn't sent without encryption");
    QString e;
    if (d->caps.contains("AUTH=PLAIN") || d->caps.contains("LOGINDISABLED")) {
        const QByteArray b64 = (QByteArray(1, '\0') + s.user.toUtf8() + QByteArray(1, '\0') + s.secret.toUtf8()).toBase64();
        e = d->caps.contains("SASL-IR") ? d->run(Cmd() << "AUTHENTICATE PLAIN " << b64) : d->authenticate(b64);
    } else {
        Cmd c;
        c << "LOGIN ";
        c.str(s.user);
        c << " ";
        c.str(s.secret);
        e = d->run(c);
    }
    if (!e.isEmpty()) {
        const QString h = s.host.toLower();
        QString why = QStringLiteral("%1 doesn't let you in: %2").arg(s.host, d->said.isEmpty() ? e : d->said);
        if (h.contains(QLatin1String("gmail")) || h.contains(QLatin1String("google"))) why += QStringLiteral(". Gmail takes an app password (Google account › Security › App passwords)");
        else if (h.contains(QLatin1String("outlook")) || h.contains(QLatin1String("office365")) || h.contains(QLatin1String("hotmail")) || h.contains(QLatin1String("live.com")))
            why += QStringLiteral(". Outlook.com and Microsoft 365 only let programs in with a Microsoft sign-in, which Keyrondo doesn't do: use the Outlook actions with Outlook installed");
        else if (h.contains(QLatin1String("yahoo")) || h.contains(QLatin1String("icloud")) || h.contains(QLatin1String("me.com"))) why += QStringLiteral(". It takes an app password, made in the account's security settings");
        return why;
    }
    d->run(Cmd() << "CAPABILITY");  // some say more once someone is in
    return {};
}

QStringList Session::folders() {
    d->list();
    QStringList l;
    for (const auto &b : std::as_const(d->boxes)) l << b.name;
    return l;
}

QString Session::folder(const QString &path) {
    d->list();
    QString p = path.trimmed();
    p.replace(QLatin1Char('\\'), QLatin1Char('/'));
    QStringList parts = p.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (parts.isEmpty()) return QStringLiteral("INBOX");
    const QString first = parts[0].trimmed().toLower();
    static const QHash<QString, QString> use = {{"sent", "\\sent"}, {"sent items", "\\sent"}, {"sent mail", "\\sent"}, {"sent messages", "\\sent"}, {"trash", "\\trash"}, {"deleted", "\\trash"},
                                                {"deleted items", "\\trash"}, {"deleted messages", "\\trash"}, {"bin", "\\trash"}, {"junk", "\\junk"}, {"spam", "\\junk"}, {"junk e-mail", "\\junk"},
                                                {"junk email", "\\junk"}, {"drafts", "\\drafts"}, {"archive", "\\archive"}, {"all", "\\all"}, {"all mail", "\\all"}};
    if (first == QLatin1String("inbox")) parts[0] = QStringLiteral("INBOX");
    else if (use.contains(first))
        for (const auto &b : std::as_const(d->boxes))
            if (b.flags.contains(use.value(first))) {
                parts[0] = b.name;
                break;
            }
    const QString sep = QString::fromUtf8(d->delim);
    for (QString &x : parts) x = x.trimmed();
    const QString want = parts.join(sep);
    for (const auto &b : std::as_const(d->boxes))
        if (b.name.compare(want, Qt::CaseInsensitive) == 0) return b.name;
    // "[Gmail]/Spam" and such: one of that name, wherever it is
    if (parts.size() == 1)
        for (const auto &b : std::as_const(d->boxes))
            if (b.name.section(sep, -1).compare(want, Qt::CaseInsensitive) == 0) return b.name;
    return want;
}

QString Session::select(const QString &f, bool write) {
    if (d->selected == f && (d->writable || !write)) return {};
    d->validity = d->next = 0;
    d->writable = false;
    const QString e = d->run((Cmd() << (write ? "SELECT " : "EXAMINE ")).str(QString::fromLatin1(encodeFolder(f))));
    if (!e.isEmpty()) {
        d->selected.clear();
        return QStringLiteral("%1 has no folder “%2” (%3)").arg(d->server.host, f, d->said);
    }
    d->selected = f;
    if (write) d->writable = true;
    return {};
}

QVector<quint32> Session::search(const Search &q, QString *err) {
    const auto make = [&](bool all) {
        Cmd c;
        c << "UID SEARCH";
        const bool utf = all && !(ascii(q.from) && ascii(q.subject) && ascii(q.text));
        if (utf) c << " CHARSET UTF-8";
        int n = 0;
        if (q.fromUid) c << " UID " << QByteArray::number(q.fromUid) << ":*", ++n;
        if (q.unread) c << " UNSEEN", ++n;
        if (q.since.isValid()) c << " SINCE " << QLocale::c().toString(q.since, QStringLiteral("d-MMM-yyyy")).toLatin1(), ++n;
        const auto text = [&](const char *key, const QString &v) {
            if (v.trimmed().isEmpty() || (!all && !ascii(v))) return;
            c << " " << key << " ";
            c.str(v.trimmed());
            ++n;
        };
        text("FROM", q.from);
        text("SUBJECT", q.subject);
        text("TEXT", q.text);
        if (!n) c << " ALL";
        return c;
    };
    QVector<quint32> out;
    const auto got = [&](const QByteArray &x, const QVector<QByteArray> &) {
        if (!x.startsWith("* SEARCH")) return;
        for (const QByteArray &w : x.mid(8).split(' ')) {
            const quint32 u = w.trimmed().toUInt();
            if (u && u >= q.fromUid) out << u;
        }
    };
    QString e = d->run(make(true), got);
    // a server that can't look for letters other than ASCII: without those, they're looked for here
    if (!e.isEmpty() && !(ascii(q.from) && ascii(q.subject) && ascii(q.text))) {
        out.clear();
        e = d->run(make(false), got);
    }
    if (err) *err = e;
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

QString Session::fetch(const QVector<quint32> &uids, bool text, QVector<Mail> *out) {
    for (int i = 0; i < uids.size(); i += 100) {
        QByteArray set;
        for (int j = i; j < qMin(int(uids.size()), i + 100); ++j) set += (set.isEmpty() ? "" : ",") + QByteArray::number(uids[j]);
        QHash<quint32, int> at;
        const QString e = d->run(Cmd() << "UID FETCH " << set << " (UID FLAGS INTERNALDATE RFC822.SIZE ENVELOPE BODYSTRUCTURE)", [&](const QByteArray &x, const QVector<QByteArray> &ls) {
            Parser p{x, ls};
            p.pos = 2;
            p.node();
            if (p.node().up() != "FETCH") return;
            const Node items = p.node();
            Mail m;
            m.folder = d->selected;
            m.validity = d->validity;
            m.unread = true;
            QStringList words;
            for (int k = 0; k + 1 < items.l.size(); k += 2) {
                const QByteArray key = items.l[k].up();
                const Node &v = items.l[k + 1];
                if (key == "UID") m.uid = quint32(v.num());
                else if (key == "FLAGS") {
                    for (const Node &f : v.l) {
                        const QByteArray u = f.up();
                        if (u == "\\SEEN") m.unread = false;
                        else if (u == "\\FLAGGED") m.flagged = true;
                        else if (!f.s.startsWith('\\') && !f.s.startsWith('$')) words << QString::fromUtf8(f.s);
                    }
                } else if (key == "INTERNALDATE") m.received = internalDate(v.s);
                else if (key == "RFC822.SIZE") m.size = v.num();
                else if (key == "ENVELOPE") envelope(v, &m);
                else if (key == "BODYSTRUCTURE") walk(v, {}, &m.parts);
            }
            m.keywords = words.join(QStringLiteral(", "));
            if (!m.uid || at.contains(m.uid)) return;
            at.insert(m.uid, int(out->size()));
            out->append(m);
        });
        if (!e.isEmpty()) return e;
        if (!text) continue;
        // the text of each, by its part; at most 2 MB of it
        QHash<QString, QVector<quint32>> bySection;
        for (auto it = at.constBegin(); it != at.constEnd(); ++it)
            if (const Part *pt = (*out)[it.value()].textPart()) bySection[pt->section] << it.key();
        for (auto it = bySection.constBegin(); it != bySection.constEnd(); ++it) {
            QByteArray some;
            for (const quint32 u : it.value()) some += (some.isEmpty() ? "" : ",") + QByteArray::number(u);
            const QString e2 = d->run(Cmd() << "UID FETCH " << some << " (UID BODY.PEEK[" << it.key().toLatin1() << "]<0.2000000>)", [&](const QByteArray &x, const QVector<QByteArray> &ls) {
                Parser p{x, ls};
                p.pos = 2;
                p.node();
                if (p.node().up() != "FETCH") return;
                const Node items = p.node();
                quint32 uid = 0;
                QByteArray data;
                for (int k = 0; k + 1 < items.l.size(); k += 2) {
                    const QByteArray key = items.l[k].up();
                    if (key == "UID") uid = quint32(items.l[k + 1].num());
                    else if (key.startsWith("BODY[")) data = items.l[k + 1].s;
                }
                if (!at.contains(uid)) return;
                Mail &m = (*out)[at.value(uid)];
                const Part *pt = m.textPart();
                if (!pt) return;
                QString s = toText(decodeBody(data, pt->encoding), pt->charset);
                if (pt->type == QLatin1String("text/html")) s = htmlText(s);
                m.text = s.replace(QLatin1String("\r\n"), QLatin1String("\n"));
            });
            if (!e2.isEmpty()) return e2;
        }
    }
    return {};
}

QString Session::part(quint32 uid, const Part &pt, QByteArray *data) {
    QByteArray got;
    bool found = false;
    const QString e = d->run(Cmd() << "UID FETCH " << QByteArray::number(uid) << " (UID BODY.PEEK[" << pt.section.toLatin1() << "])", [&](const QByteArray &x, const QVector<QByteArray> &ls) {
        Parser p{x, ls};
        p.pos = 2;
        p.node();
        if (p.node().up() != "FETCH") return;
        const Node items = p.node();
        for (int k = 0; k + 1 < items.l.size(); k += 2)
            if (items.l[k].up().startsWith("BODY[")) {
                got = items.l[k + 1].s;
                found = true;
            }
    });
    if (!e.isEmpty()) return e;
    if (!found) return QStringLiteral("the mail isn't there any more");
    *data = decodeBody(got, pt.encoding);
    return {};
}

QString Session::flag(quint32 uid, const QString &flag, bool on) {
    QByteArray f = flag.trimmed().toUtf8();
    if (!f.startsWith('\\')) {  // a word of one's own: what IMAP allows in one
        QByteArray w;
        for (const char c : std::as_const(f)) w += (uchar(c) <= 0x20 || uchar(c) >= 0x7f || QByteArray("(){%*\"\\]").contains(c)) ? '_' : c;
        f = w;
    }
    if (f.isEmpty()) return QStringLiteral("which mark?");
    return d->run(Cmd() << "UID STORE " << QByteArray::number(uid) << (on ? " +FLAGS.SILENT (" : " -FLAGS.SILENT (") << f << ")");
}

QString Session::copy(quint32 uid, const QString &to, bool move) {
    const QString f = QString::fromLatin1(encodeFolder(to));
    const QByteArray n = QByteArray::number(uid);
    if (move && d->caps.contains("MOVE")) return d->run((Cmd() << "UID MOVE " << n << " ").str(f));
    if (const QString e = d->run((Cmd() << "UID COPY " << n << " ").str(f)); !e.isEmpty() || !move) return e;
    return d->expunge(uid);
}

QString Session::remove(quint32 uid) {
    d->list();
    QString trash;
    for (const auto &b : std::as_const(d->boxes))
        if (b.flags.contains(QLatin1String("\\trash"))) trash = b.name;
    if (trash.isEmpty()) {
        const QString t = folder(QStringLiteral("Trash"));
        for (const auto &b : std::as_const(d->boxes))
            if (b.name == t) trash = t;
    }
    if (!trash.isEmpty() && trash != d->selected) return copy(uid, trash, true);
    return d->expunge(uid);
}

QString Watch::look(Session &s, const QString &folder, QVector<Mail> *fresh) {
    if (const QString e = s.select(s.folder(folder), false); !e.isEmpty()) return e;
    QString e;
    quint32 n = s.next();
    if (!n) {  // a server that doesn't say: after the last one
        const QVector<quint32> all = s.search({}, &e);
        if (!e.isEmpty()) return e;
        n = all.isEmpty() ? 1 : all.last() + 1;
    }
    if (!next || validity != s.validity()) {
        validity = s.validity();
        next = n;
        return {};
    }
    if (n <= next) return {};
    Session::Search q;
    q.fromUid = next;
    const QVector<quint32> uids = s.search(q, &e);
    if (!e.isEmpty()) return e;
    QVector<Mail> ms;
    if (!uids.isEmpty() && !(e = s.fetch(uids, true, &ms)).isEmpty()) return e;
    std::sort(ms.begin(), ms.end(), [](const Mail &a, const Mail &b) { return a.uid < b.uid; });
    next = n;
    for (const Mail &m : std::as_const(ms)) next = qMax(next, m.uid + 1);
    *fresh += ms;
    return {};
}

void Session::close() {
    if (d->k.state() == QAbstractSocket::ConnectedState) {
        const Go keep = d->go;
        d->go = {};  // a goodbye even when stopped; a short one
        QElapsedTimer t;
        t.start();
        d->send("z LOGOUT\r\n");
        while (t.elapsed() < 2000 && d->fill(500))
            if (d->in.contains("z OK") || d->in.contains("z BAD") || d->in.contains("z NO")) break;
        d->go = keep;
        d->k.disconnectFromHost();
        if (d->k.state() != QAbstractSocket::UnconnectedState) d->k.waitForDisconnected(1000);
    }
    d->selected.clear();
}
}  // namespace Imap
