#include "auto/smtp.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHostInfo>
#include <QLocale>
#include <QMimeDatabase>
#include <QRegularExpression>
#include <QSslSocket>
#include <QUuid>

namespace Smtp {
QStringList addresses(const QString &list) {
    QStringList l;
    static const QRegularExpression sep(QStringLiteral("[;,\\n]+"));
    for (const QString &s : list.split(sep, Qt::SkipEmptyParts))
        if (!s.trimmed().isEmpty()) l << s.trimmed();
    return l;
}

QString address(const QString &one) {
    static const QRegularExpression re(QStringLiteral("<([^<>]+)>"));
    const auto m = re.match(one);
    return (m.hasMatch() ? m.captured(1) : one).trimmed();
}

// Letters other than ASCII, in a header.
static QByteArray word(const QString &s) {
    QString x = s;
    x.remove(QLatin1Char('\r')).replace(QLatin1Char('\n'), QLatin1Char(' '));
    for (const QChar c : x)
        if (c.unicode() > 126 || c.unicode() < 32) {
            QByteArray out;
            // at most 75 characters a word: in pieces that don't cut a character
            QString part;
            const auto flush = [&] {
                if (part.isEmpty()) return;
                if (!out.isEmpty()) out += "\r\n ";
                out += "=?UTF-8?B?" + part.toUtf8().toBase64() + "?=";
                part.clear();
            };
            for (int i = 0; i < x.size(); ++i) {
                part += x[i];
                if (x[i].isHighSurrogate() && i + 1 < x.size()) part += x[++i];
                if (part.toUtf8().size() >= 40) flush();
            }
            flush();
            return out;
        }
    return x.toLatin1();
}

static QByteArray person(const QString &s) {
    const QString a = address(s);
    const qsizetype lt = s.indexOf(QLatin1Char('<'));
    QString name = lt > 0 ? s.left(lt).trimmed() : QString();
    if (name.startsWith(QLatin1Char('"')) && name.endsWith(QLatin1Char('"')) && name.size() > 1) name = name.mid(1, name.size() - 2);
    if (name.isEmpty()) return a.toUtf8();
    QByteArray w = word(name);
    return (w.startsWith("=?") ? w : '"' + w.replace('"', "'") + '"') + " <" + a.toUtf8() + '>';
}

static QByteArray people(const QStringList &l) {
    QByteArray out;
    for (const QString &s : l) out += (out.isEmpty() ? "" : ",\r\n ") + person(s);
    return out;
}

static QByteArray wrapped(const QByteArray &b) {
    const QByteArray x = b.toBase64();
    QByteArray out;
    for (int i = 0; i < x.size(); i += 76) out += x.mid(i, 76) + "\r\n";
    return out;
}

QByteArray mime(const Mail &m, QString *err) {
    const auto edge = [] { return "=_kr_" + QUuid::createUuid().toByteArray(QUuid::Id128); };
    QByteArray h;
    h += "Date: " + QLocale::c().toString(QDateTime::currentDateTime(), QStringLiteral("ddd, dd MMM yyyy HH:mm:ss ")).toLatin1();
    const int off = QDateTime::currentDateTime().offsetFromUtc() / 60;
    h += (off < 0 ? "-" : "+") + QByteArray::number(qAbs(off) / 60).rightJustified(2, '0') + QByteArray::number(qAbs(off) % 60).rightJustified(2, '0') + "\r\n";
    h += "From: " + person(m.fromName.isEmpty() ? m.from : QStringLiteral("%1 <%2>").arg(m.fromName, address(m.from))) + "\r\n";
    if (!m.to.isEmpty()) h += "To: " + people(m.to) + "\r\n";
    if (!m.cc.isEmpty()) h += "Cc: " + people(m.cc) + "\r\n";
    h += "Subject: " + word(m.subject) + "\r\n";
    h += "Message-ID: <" + QUuid::createUuid().toByteArray(QUuid::WithoutBraces) + "@" + address(m.from).section(QLatin1Char('@'), 1).toUtf8() + ">\r\n";
    h += "MIME-Version: 1.0\r\n";
    QByteArray body;
    const QByteArray plain = "Content-Type: text/plain; charset=utf-8\r\nContent-Transfer-Encoding: base64\r\n\r\n" + wrapped(m.text.toUtf8());
    if (m.html.isEmpty()) body = plain;
    else {
        const QByteArray e = edge();
        body = "Content-Type: multipart/alternative; boundary=\"" + e + "\"\r\n\r\n--" + e + "\r\n" + plain + "\r\n--" + e + "\r\nContent-Type: text/html; charset=utf-8\r\nContent-Transfer-Encoding: base64\r\n\r\n" + wrapped(m.html.toUtf8()) + "\r\n--" + e + "--\r\n";
    }
    if (m.files.isEmpty()) return h + body;
    const QByteArray e = edge();
    QByteArray out = h + "Content-Type: multipart/mixed; boundary=\"" + e + "\"\r\n\r\n--" + e + "\r\n" + body;
    for (const QString &f : m.files) {
        QFile x(f);
        if (!x.open(QIODevice::ReadOnly)) {
            if (err) *err = QStringLiteral("%1 can't be read").arg(f);
            return {};
        }
        const QString name = QFileInfo(f).fileName();
        out += "\r\n--" + e + "\r\nContent-Type: " + QMimeDatabase().mimeTypeForFile(f).name().toLatin1() + "; name=\"" + word(name) + "\"\r\nContent-Transfer-Encoding: base64\r\nContent-Disposition: attachment; filename*=UTF-8''" + name.toUtf8().toPercentEncoding() + "\r\n\r\n" + wrapped(x.readAll());
    }
    return out + "\r\n--" + e + "--\r\n";
}

QString send(const Server &s, const Mail &m, const std::function<bool()> &go) {
    QString err;
    const QByteArray data = mime(m, &err);
    if (!err.isEmpty()) return err;
    QStringList all = m.to + m.cc + m.bcc;
    if (all.isEmpty()) return QStringLiteral("the mail has no address to go to");
    for (QString &a : all) {
        a = address(a);
        if (a.contains(QRegularExpression(QStringLiteral("[\\s<>]"))) || !a.contains(QLatin1Char('@'))) return QStringLiteral("“%1” isn't an address").arg(a);
    }
    QSslSocket k;
    const auto waitFor = [&](const std::function<bool()> &done, int ms) {
        QElapsedTimer t;
        t.start();
        while (!done()) {
            if (t.elapsed() > ms || !go()) return false;
            if (k.state() == QAbstractSocket::UnconnectedState && !k.bytesAvailable()) return done();
            k.waitForReadyRead(100);
        }
        return true;
    };
    if (s.security == QLatin1String("tls")) {
        k.connectToHostEncrypted(s.host, quint16(s.port));
        if (!k.waitForEncrypted(20000)) return QStringLiteral("%1 doesn't answer: %2").arg(s.host, k.errorString());
    } else {
        k.connectToHost(s.host, quint16(s.port));
        if (!k.waitForConnected(20000)) return QStringLiteral("%1 doesn't answer: %2").arg(s.host, k.errorString());
    }
    QByteArray in;
    QString last;
    const auto answer = [&]() -> int {  // the code; 0: none
        last.clear();
        for (;;) {
            if (!waitFor([&] {
                    in += k.readAll();
                    return in.contains('\n');
                }, 30000))
                return 0;
            const qsizetype n = in.indexOf('\n');
            const QByteArray line = in.left(n).trimmed();
            in.remove(0, n + 1);
            last += QString::fromUtf8(line) + QLatin1Char('\n');
            if (line.size() < 4 || line[3] != '-') return line.left(3).toInt();
        }
    };
    const auto say = [&](const QByteArray &line) {
        k.write(line + "\r\n");
        k.flush();
        return answer();
    };
    const auto bad = [&](const char *what) { return QStringLiteral("%1 %2: %3").arg(s.host, QString::fromUtf8(what), last.isEmpty() ? QStringLiteral("no answer") : last.simplified()); };
    if (answer() != 220) return bad("doesn't want to");
    const QByteArray me = "EHLO [127.0.0.1]";
    if (say(me) != 250) return bad("doesn't want to");
    if (s.security == QLatin1String("starttls")) {
        if (say("STARTTLS") != 220) return bad("has no encryption (STARTTLS)");
        k.startClientEncryption();
        if (!k.waitForEncrypted(20000)) return QStringLiteral("%1: %2").arg(s.host, k.errorString());
        in.clear();
        if (say(me) != 250) return bad("doesn't want to");
    }
    if (!s.user.isEmpty()) {
        // never in the open, unless it's this PC
        if (!k.isEncrypted() && !k.peerAddress().isLoopback()) return QStringLiteral("a password isn't sent without encryption");
        const QString can = last.toUpper();
        if (can.contains(QLatin1String("PLAIN")) || !can.contains(QLatin1String("LOGIN"))) {
            if (say("AUTH PLAIN " + (QByteArray(1, '\0') + s.user.toUtf8() + QByteArray(1, '\0') + s.secret.toUtf8()).toBase64()) != 235) return bad("doesn't accept the password");
        } else {
            if (say("AUTH LOGIN") != 334 || say(s.user.toUtf8().toBase64()) != 334 || say(s.secret.toUtf8().toBase64()) != 235) return bad("doesn't accept the password");
        }
    }
    if (say("MAIL FROM:<" + address(m.from).toUtf8() + '>') != 250) return bad("doesn't take mail from that address");
    for (const QString &a : std::as_const(all)) {
        const int c = say("RCPT TO:<" + a.toUtf8() + '>');
        if (c != 250 && c != 251) return bad("doesn't take mail for that address");
    }
    if (say("DATA") != 354) return bad("doesn't take the mail");
    QByteArray body = data;
    if (body.startsWith('.')) body.prepend('.');
    body.replace("\r\n.", "\r\n..");
    k.write(body);
    if (!body.endsWith("\r\n")) k.write("\r\n");
    k.write(".\r\n");
    QElapsedTimer t;
    t.start();
    while (k.bytesToWrite() > 0 && t.elapsed() < 600000) {
        if (!go()) return QStringLiteral("stopped");
        k.waitForBytesWritten(200);
        if (k.state() != QAbstractSocket::ConnectedState) return bad("hung up");
    }
    if (answer() != 250) return bad("doesn't take the mail");
    say("QUIT");
    return {};
}
}  // namespace Smtp
