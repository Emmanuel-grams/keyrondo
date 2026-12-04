// The Automation side with real programs: Excel, Word, PowerPoint, a hidden browser, scripts, a window of its own.
// Everything happens in a scratch folder, with instances of its own. Outlook isn't touched.
// Run it on a desktop of its own, so that nothing shows up: python hidden.py 600 out build/egauto.exe
#include <QDir>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <atomic>
#include <thread>

#include "auto/cdp.h"
#include "auto/check.h"
#include "auto/com.h"
#include "auto/exprlib.h"
#include "auto/imap.h"
#include "auto/pdf.h"
#include "auto/recipes.h"
#include "auto/samples.h"
#include "auto/script.h"
#include "auto/smtp.h"
#include "auto/store.h"
#include "auto/table.h"
#include "auto/uia.h"
#include "auto/webhook.h"
#include "engine/recorder.h"
#include "core/defs.h"
#include "engine/engine.h"
#include "engine/monitors.h"
#include "engine/winutil.h"

static Action Act(const char *t, const QJsonObject &p = {}) { return makeAction(QString::fromLatin1(t), p); }
static Action setv(const char *n, const QString &e) { return Act("var.set", {{"var", n}, {"value", e}}); }

// Answers questions as a person would.
class Desk : public QObject {
public:
    QHash<QString, QVariant> say;
    QVector<QJsonObject> asked;
    explicit Desk(Engine *e) {
        connect(e, &Engine::asked, this, [this](const std::shared_ptr<AskRequest> &r) {
            asked.append(r->what);
            r->reply = say.value(r->what.value("kind").toString());
            r->done.set();
        }, Qt::QueuedConnection);
    }
};

// A mail server (IMAP) that keeps a few mails in memory, on this PC only.
class FakeImap : public QObject {
public:
    struct M {
        quint32 uid = 0;
        QByteArray box = "INBOX";
        QByteArrayList flags;
        QByteArray envelope, structure;
        QHash<QByteArray, QByteArray> sections;
    };
    QTcpServer sv;
    QVector<M> mails;
    QByteArrayList said;
    QByteArray user = "ann@x.org", pass = "pässword 9";
    quint32 nextUid = 104;
    struct State {
        QByteArray in, cmd, box;
        qint64 lit = -1;
    };
    FakeImap() {
        sv.listen(QHostAddress::LocalHost);
        connect(&sv, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *s = sv.nextPendingConnection();
            auto st = std::make_shared<State>();
            s->write("* OK [CAPABILITY IMAP4rev1 AUTH=PLAIN SASL-IR UIDPLUS MOVE] fake ready\r\n");
            connect(s, &QTcpSocket::readyRead, s, [this, s, st] {
                st->in += s->readAll();
                serve(s, *st);
            });
            connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        });
        M a;
        a.uid = 101;
        a.envelope = R"(("Thu, 03 Dec 2026 09:15:00 +0100" "=?UTF-8?B?w5xiZXIgdW5z?=" (("Ann Example" NIL "ann" "x.org")) (("Ann Example" NIL "ann" "x.org")) NIL (("Me" NIL "me" "here.org")) NIL NIL NIL "<1@x.org>"))";
        a.structure = R"((("TEXT" "PLAIN" ("CHARSET" "UTF-8") NIL NIL "QUOTED-PRINTABLE" 20 2 NIL NIL NIL NIL)("IMAGE" "PNG" ("NAME" "logo.png") "<logo@x>" NIL "BASE64" 8 NIL ("INLINE" ("FILENAME" "logo.png")) NIL NIL)("APPLICATION" "PDF" ("NAME" "invoice.pdf") NIL NIL "BASE64" 12 NIL ("ATTACHMENT" ("FILENAME" "invoice.pdf")) NIL NIL) "MIXED" ("BOUNDARY" "b1") NIL NIL NIL))";
        a.sections = {{"1", "Gr=C3=BC=C3=9Fe\r\nAnn"}, {"3", QByteArray("%PDF-fake").toBase64()}};
        M b;
        b.uid = 102;
        b.flags = {"\\Seen"};
        b.envelope = R"(("Thu, 03 Dec 2026 10:00:00 +0100" "Lunch" ((NIL NIL "bob" "y.org")) NIL NIL ((NIL NIL "me" "here.org")) NIL NIL NIL "<2@y.org>"))";
        b.structure = R"(("TEXT" "HTML" ("CHARSET" "ISO-8859-1") NIL NIL "8BIT" 30 1 NIL NIL NIL NIL))";
        b.sections = {{"1", "<style>p{color:red}</style><p>Caf\xe9 at <b>12</b><br>ok</p>"}};
        M c;
        c.uid = 103;
        c.envelope = R"(("Thu, 03 Dec 2026 11:00:00 +0100" "Order 5" (("=?ISO-8859-1?Q?C=E9?=" NIL "c" "z.org")) NIL NIL ((NIL NIL "me" "here.org")) NIL NIL NIL "<3@z.org>"))";
        c.structure = R"(("TEXT" "PLAIN" ("CHARSET" "us-ascii") NIL NIL "BASE64" 20 1 NIL NIL NIL NIL))";
        c.sections = {{"1", QByteArray("Order number 5").toBase64()}};
        mails = {a, b, c};
    }
    M *find(quint32 uid) {
        for (M &m : mails)
            if (m.uid == uid) return &m;
        return nullptr;
    }
    static QByteArray quoted(const QByteArray &cmd, qsizetype from) {  // "x" after `from`, or the rest
        const qsizetype a = cmd.indexOf('"', from), b = a < 0 ? -1 : cmd.indexOf('"', a + 1);
        return a < 0 ? cmd.mid(from).trimmed() : cmd.mid(a + 1, b - a - 1);
    }
    void serve(QTcpSocket *s, State &st) {
        for (;;) {
            if (st.lit >= 0) {
                if (st.in.size() < st.lit) return;
                st.cmd += st.in.left(st.lit);
                st.in.remove(0, st.lit);
                st.lit = -1;
                continue;
            }
            const qsizetype n = st.in.indexOf("\r\n");
            if (n < 0) return;
            const QByteArray line = st.in.left(n);
            st.in.remove(0, n + 2);
            st.cmd += line;
            if (line.endsWith('}')) {
                const qsizetype o = line.lastIndexOf('{');
                st.lit = line.mid(o + 1, line.size() - o - 2).toLongLong();
                s->write("+ go on\r\n");
                continue;
            }
            const QByteArray cmd = st.cmd;
            st.cmd.clear();
            handle(s, st, cmd);
        }
    }
    void handle(QTcpSocket *s, State &st, const QByteArray &cmd) {
        const QByteArray tag = cmd.left(cmd.indexOf(' ')), rest = cmd.mid(tag.size() + 1), up = rest.toUpper();
        said << rest;
        const auto ok = [&](const QByteArray &x = "done") { s->write(tag + " OK " + x + "\r\n"); };
        if (up.startsWith("CAPABILITY")) {
            s->write("* CAPABILITY IMAP4rev1 AUTH=PLAIN SASL-IR UIDPLUS MOVE\r\n");
            ok();
        } else if (up.startsWith("AUTHENTICATE PLAIN ")) {
            if (QByteArray::fromBase64(rest.mid(19)) == '\0' + user + '\0' + pass) ok();
            else s->write(tag + " NO [AUTHENTICATIONFAILED] Invalid credentials\r\n");
        } else if (up.startsWith("LIST")) {
            s->write("* LIST (\\HasNoChildren) \"/\" \"INBOX\"\r\n* LIST (\\HasNoChildren) \"/\" \"Archive\"\r\n* LIST (\\HasNoChildren \\Trash) \"/\" \"Gel&APY-scht\"\r\n* LIST (\\HasNoChildren \\Sent) \"/\" \"Sent\"\r\n");
            ok();
        } else if (up.startsWith("SELECT ") || up.startsWith("EXAMINE ")) {
            st.box = quoted(rest, 6);
            int n = 0;
            for (const M &m : std::as_const(mails)) n += m.box == st.box;
            s->write("* " + QByteArray::number(n) + " EXISTS\r\n* OK [UIDVALIDITY 7] ok\r\n* OK [UIDNEXT " + QByteArray::number(nextUid) + "] ok\r\n");
            ok(up.startsWith("SELECT") ? "[READ-WRITE] done" : "[READ-ONLY] done");
        } else if (up.startsWith("UID SEARCH")) {
            quint32 from = 0;
            const qsizetype u = up.indexOf(" UID ");
            if (u >= 0) from = up.mid(u + 5).split(':').first().toUInt();
            QByteArray out = "* SEARCH";
            quint32 last = 0;
            bool any = false;
            for (const M &m : std::as_const(mails)) {
                if (m.box != st.box) continue;
                last = qMax(last, m.uid);
                if (up.contains(" UNSEEN") && m.flags.contains("\\Seen")) continue;
                if (m.uid < from) continue;
                out += ' ' + QByteArray::number(m.uid);
                any = true;
            }
            if (u >= 0 && !any && last) out += ' ' + QByteArray::number(last);  // n:* always has the last one
            s->write(out + "\r\n");
            ok();
        } else if (up.startsWith("UID FETCH ")) {
            const QByteArrayList parts = rest.mid(10).split(' ');
            QSet<quint32> set;
            for (const QByteArray &x : parts.first().split(',')) set.insert(x.toUInt());
            const QByteArray items = rest.mid(10 + parts.first().size() + 1);
            int seq = 0;
            for (const M &m : std::as_const(mails)) {
                if (m.box != st.box) continue;
                ++seq;
                if (!set.contains(m.uid)) continue;
                QByteArray r = "* " + QByteArray::number(seq) + " FETCH (UID " + QByteArray::number(m.uid);
                if (items.contains("BODYSTRUCTURE"))
                    r += " FLAGS (" + m.flags.join(' ') + ") INTERNALDATE \" 3-Dec-2026 09:15:00 +0100\" RFC822.SIZE 1000 ENVELOPE " + m.envelope + " BODYSTRUCTURE " + m.structure;
                const qsizetype b = items.indexOf("BODY.PEEK[");
                if (b >= 0) {
                    const QByteArray sec = items.mid(b + 10, items.indexOf(']', b) - b - 10), data = m.sections.value(sec);
                    r += " BODY[" + sec + "]" + (items.contains("]<") ? "<0>" : "") + " {" + QByteArray::number(data.size()) + "}\r\n" + data;
                }
                s->write(r + ")\r\n");
            }
            ok();
        } else if (up.startsWith("UID STORE ")) {
            const QByteArrayList w = rest.split(' ');
            if (M *m = find(w.value(2).toUInt())) {
                const QByteArray f = rest.mid(rest.indexOf('(') + 1).chopped(1);
                if (w.value(3).startsWith('+')) {
                    if (!m->flags.contains(f)) m->flags << f;
                } else m->flags.removeAll(f);
            }
            ok();
        } else if (up.startsWith("UID MOVE ")) {
            if (M *m = find(rest.split(' ').value(2).toUInt())) m->box = quoted(rest, 9);
            ok();
        } else if (up.startsWith("LOGOUT")) {
            s->write("* BYE see you\r\n");
            ok();
            s->disconnectFromHost();
        } else s->write(tag + " BAD what?\r\n");
    }
};

class AutoTests : public QObject {
    Q_OBJECT
    QTemporaryDir dir;
    Library *lib = nullptr;
    Engine *eng = nullptr;

    QString at(const char *name) const { return QDir::toNativeSeparators(dir.filePath(QString::fromUtf8(name))); }
    Macro &add(const Actions &a, const char *name = "Flow") {
        Macro m;
        m.id = newId();
        m.name = lib->uniqueName(QString::fromUtf8(name));
        m.side = QStringLiteral("auto");
        m.actions = a;
        lib->macros.append(m);
        eng->rebuild();
        return lib->macros.last();
    }
    // runs it; what `result` is in the end
    QVariant flow(Actions a, const char *result = "", QString *error = nullptr, int timeout = 60000) {
        if (*result) a.append(Act("flow.return", {{"value", result}}));
        const QString id = add(a).id;
        QSignalSpy spy(eng, &Engine::runEnded);
        const quint64 run = eng->startMacro(id, {});
        for (int i = 0; i < timeout / 10 && spy.isEmpty(); ++i) QTest::qWait(10);
        if (spy.isEmpty()) {
            eng->stopAll();
            QTest::qWait(300);
            if (error) *error = QStringLiteral("TIMEOUT");
            else qWarning("TIMEOUT");
            return {};
        }
        const QString err = spy[0][2].toString();
        if (error) *error = err;
        else if (!err.isEmpty()) qWarning("flow failed: %s", qPrintable(err));
        return eng->resultOf(run);
    }
    void write(const char *name, const QByteArray &b) {
        QFile f(at(name));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(b);
    }
    QByteArray read(const QString &f) {
        QFile x(f);
        return x.open(QIODevice::ReadOnly) ? x.readAll() : QByteArray();
    }
    static QString csv(const QVariant &v) { return Table::from(v).toCsv().replace(QLatin1String("\r\n"), QLatin1String("\n")).trimmed(); }
    static void drawn(const QString &file) {
        QImage i(300, 120, QImage::Format_RGB32);
        i.fill(Qt::darkCyan);
        i.save(file);
    }

private slots:
    void init() {
        lib = new Library(dir.filePath(QStringLiteral("data-") + newId()));
        lib->load();
        eng = new Engine(lib);
        eng->start(false);
    }
    void cleanup() {
        delete eng;
        delete lib;
    }

    // ============================================================================================= data
    void tables() {
        const Action make = Act("tb.make", {{"cols", "Name, Region, Amount"}, {"rows", "Ann, North, 120\nBen, South, 80\nCat, North, 300\nDan, South, 40"}});
        QCOMPARE(csv(flow({make, Act("tb.filter", {{"where", "Amount > 100"}})}, "data")), QStringLiteral("Name,Region,Amount\nAnn,North,120\nCat,North,300"));
        QCOMPARE(csv(flow({make, Act("tb.sort", {{"by", "Amount"}, {"down", true}})}, "data")), QStringLiteral("Name,Region,Amount\nCat,North,300\nAnn,North,120\nBen,South,80\nDan,South,40"));
        QCOMPARE(csv(flow({make, Act("tb.group", {{"by", "Region"}, {"how", "sum"}, {"what", "Amount"}})}, "data")), QStringLiteral("Region,Amount\nNorth,420\nSouth,120"));
        QCOMPARE(csv(flow({make, Act("tb.compute", {{"name", "Tax"}, {"value", "Amount * 0.2"}}), Act("tb.columns", {{"cols", "Name, Tax as VAT"}})}, "data")), QStringLiteral("Name,VAT\nAnn,24\nBen,16\nCat,60\nDan,8"));
        QCOMPARE(csv(flow({make, Act("tb.make", {{"cols", "Name, Mail"}, {"rows", "Ann, ann@x.org\nCat, cat@x.org"}, {"var", "other"}}), Act("tb.join", {{"on", "Name"}, {"how", "inner"}})}, "data")), QStringLiteral("Name,Region,Amount,Mail\nAnn,North,120,ann@x.org\nCat,North,300,cat@x.org"));
        QCOMPARE(flow({make}, "data[1].Name + ' ' + data.rows").toString(), QStringLiteral("Ben 4"));
        QCOMPARE(flow({make}, "sum(data, 'Amount')").toDouble(), 540.0);
        // row by row
        QCOMPARE(flow({make, setv("s", "''"), Act("flow.foreach", {{"var", "row"}, {"list", "data"}, {"count", "i"}}), setv("s", "s + i + row.Name"), Act("flow.end")}, "s").toString(), QStringLiteral("1Ann2Ben3Cat4Dan"));
        // what was changed between two of them
        const QString d = csv(flow({Act("tb.make", {{"cols", "Id, V"}, {"rows", "1, a\n2, b\n3, c"}, {"var", "before"}}), Act("tb.make", {{"cols", "Id, V"}, {"rows", "1, a\n2, x\n4, d"}, {"var", "after"}}), Act("tb.compare", {})}, "changes"));
        QVERIFY2(d.contains(QLatin1String("2")) && d.contains(QLatin1String("4")) && d.contains(QLatin1String("3")) && !d.contains(QLatin1String("\n1")), qPrintable(d));
        QVERIFY(flow({make, Act("tb.text", {{"as", "html"}})}, "text").toString().contains(QLatin1String("<td")));
    }
    void dataFiles() {
        write("in.csv", "Name;Sum\r\n\"Müller; Anna\";1.234,50\r\nBob;7\r\n");
        QCOMPARE(csv(flow({Act("csv.read", {{"file", at("in.csv")}}), setv("v", "money(data[0].Sum) + 1"), Act("tb.set", {{"row", "2"}, {"col", "Name"}, {"value", "'Rob'"}})}, "data")), QStringLiteral("Name,Sum\nMüller; Anna,\"1.234,50\"\nRob,7"));
        QCOMPARE(flow({Act("csv.read", {{"file", at("in.csv")}})}, "money(data[0].Sum) + 1").toDouble(), 1235.5);
        flow({Act("tb.make", {{"cols", "A, B"}, {"rows", "1, x"}}), Act("csv.write", {{"file", at("out.csv")}, {"bom", false}}), Act("csv.write", {{"file", at("out.csv")}, {"how", "append"}})});
        QCOMPARE(read(at("out.csv")).replace("\r\n", "\n").trimmed(), QByteArray("A,B\n1,x\n1,x"));
        write("in.json", R"({"order": {"id": 7, "items": [{"n": "Pen", "q": 2}, {"n": "Ink", "q": 1}]}})");
        QCOMPARE(flow({Act("json.read", {{"file", at("in.json")}})}, "json.order.items[0].n + json.order.id").toString(), QStringLiteral("Pen7"));
        QCOMPARE(csv(flow({Act("json.read", {{"file", at("in.json")}}), Act("tb.filter", {{"table", "json.order.items"}, {"where", "q > 1"}})}, "data")), QStringLiteral("n,q\nPen,2"));
        write("in.xml", "<o id='5'><item><n>Pen</n></item><item><n>Ink</n></item></o>");
        const QVariant x = flow({Act("xml.read", {{"file", at("in.xml")}})}, "tojson(xml)");
        QVERIFY2(x.toString().contains(QLatin1String("Pen")) && x.toString().contains(QLatin1String("Ink")), qPrintable(x.toString()));
        flow({Act("ini.write", {{"file", at("a.ini")}, {"section", "S"}, {"key", "K"}, {"value", "v1"}})});
        QCOMPARE(flow({Act("ini.read", {{"file", at("a.ini")}, {"section", "S"}, {"key", "K"}})}, "value").toString(), QStringLiteral("v1"));
    }
    void texts() {
        const auto ex = [&](const char *t, const char *what, const QJsonObject &more = {}) {
            QJsonObject o{{"text", t}, {"what", what}};
            for (auto i = more.begin(); i != more.end(); ++i) o[i.key()] = i.value();
            return flow({Act("tx.extract", o)}, "text").toString();
        };
        QCOMPARE(ex("Invoice INV-2041, total: 1,250.00 EUR, mail to a.b@c.org", "email"), QStringLiteral("a.b@c.org"));
        QCOMPARE(ex("Invoice INV-2041", "regex", {{"pattern", "INV-(\\d+)"}}), QStringLiteral("2041"));
        QCOMPARE(ex("Total: 99 EUR\nEnd", "after", {{"mark", "Total:"}}), QStringLiteral("99 EUR"));
        QCOMPARE(flow({Act("tx.lines", {{"text", "b\na\nb\n"}, {"how", "unique"}})}, "text").toString().trimmed(), QStringLiteral("b\na"));
        // a column for SQL
        QCOMPARE(flow({Act("tx.lines", {{"text", "17\n18\n19"}, {"how", "join"}, {"mark", ","}})}, "text").toString(), QStringLiteral("17,18,19"));
        QCOMPARE(flow({Act("rec.make", {{"parts", "Name: Ann\nOrder: 17"}, {"var", "row"}}), Act("tx.fill", {{"text", "Dear {{Name}}: {{Order}}"}})}, "text").toString(), QStringLiteral("Dear Ann: 17"));
        QCOMPARE(flow({Act("dt.add", {{"date", "2026-12-24"}, {"n", 1}, {"unit", "workdays"}})}, "date").toString(), QStringLiteral("2026-12-25"));
        QCOMPARE(flow({Act("dt.diff", {{"from", "2026-01-01"}, {"to", "2026-12-31"}})}, "days").toDouble(), 364.0);
        QCOMPARE(flow({}, "dateformat('3 May 2026', 'dd.MM.yyyy')").toString(), QStringLiteral("03.05.2026"));
    }
    void files() {
        QDir(dir.path()).mkpath(QStringLiteral("f/sub"));
        write("f/a.txt", "one");
        write("f/b.txt", "one");
        write("f/c.log", "three");
        write("f/sub/d.txt", "four");
        QCOMPARE(flow({Act("fs.find", {{"folder", at("f")}, {"pattern", "*.txt"}, {"as", "list"}})}, "count(files)").toDouble(), 2.0);
        QCOMPARE(flow({Act("fs.find", {{"folder", at("f")}, {"pattern", "*.txt"}, {"sub", true}, {"as", "list"}})}, "count(files)").toDouble(), 3.0);
        QCOMPARE(flow({Act("fs.doubles", {{"folder", at("f")}})}, "duplicates.rows").toDouble() >= 1, true);
        flow({Act("fs.rename", {{"folder", at("f")}, {"pattern", "*.txt"}, {"to", "note-{n}.{ext}"}})});
        QVERIFY(QFile::exists(at("f/note-1.txt")) && QFile::exists(at("f/note-2.txt")) && !QFile::exists(at("f/a.txt")));
        flow({Act("zip.make", {{"from", at("f")}, {"to", at("f.zip")}}), Act("zip.open", {{"from", at("f.zip")}, {"to", at("unzipped")}})});
        QVERIFY(QFile::exists(at("f.zip")));
        QVERIFY(flow({Act("fs.find", {{"folder", at("unzipped")}, {"sub", true}, {"as", "list"}})}, "count(files)").toDouble() == 4);
        flow({Act("fs.many", {{"do", "copy"}, {"folder", at("f")}, {"pattern", "*.log"}, {"to", at("f2")}})});
        QCOMPARE(read(at("f2/c.log")), QByteArray("three"));
        QCOMPARE(flow({Act("fs.info", {{"path", at("f2/c.log")}, {"what", "size"}})}, "info").toDouble(), 5.0);
        QTimer::singleShot(400, this, [this] { write("late.txt", "x"); });
        QCOMPARE(flow({Act("fs.wait", {{"path", at("late.txt")}, {"timeout", 5}})}, "file").toString(), at("late.txt"));
    }
    void pdfs() {
        QFile f1(at("one.pdf")), f2(at("two.pdf"));
        QVERIFY(f1.open(QIODevice::WriteOnly) && f2.open(QIODevice::WriteOnly));
        f1.write(Pdf::simple({QStringLiteral("Invoice INV-77\nTotal: 120.50 EUR"), QStringLiteral("Second page")}));
        f2.write(Pdf::simple({QStringLiteral("Another")}));
        f1.close();
        f2.close();
        const QString t = flow({Act("pdf.text", {{"file", at("one.pdf")}})}, "text").toString();
        QVERIFY2(t.contains(QLatin1String("INV-77")) && t.contains(QLatin1String("120.50")) && t.contains(QLatin1String("Second page")), qPrintable(t));
        QCOMPARE(flow({Act("pdf.info", {{"file", at("one.pdf")}})}, "pages").toDouble(), 2.0);
        flow({Act("pdf.join", {{"files", at("one.pdf") + QLatin1Char('\n') + at("two.pdf")}, {"to", at("all.pdf")}})});
        QCOMPARE(flow({Act("pdf.info", {{"file", at("all.pdf")}})}, "pages").toDouble(), 3.0);
        QVERIFY(flow({Act("pdf.text", {{"file", at("all.pdf")}, {"pages", "3"}})}, "text").toString().contains(QLatin1String("Another")));
        flow({Act("pdf.pages", {{"file", at("all.pdf")}, {"how", "one"}, {"pages", "2-3"}, {"to", at("some.pdf")}})});
        QCOMPARE(flow({Act("pdf.info", {{"file", at("some.pdf")}})}, "pages").toDouble(), 2.0);
    }

    // ============================================================================================= flows
    void errors() {
        // tried again, then given up
        QString err;
        QCOMPARE(flow({setv("n", "0"), Act("flow.retry", {{"n", 3}, {"wait", 0}}), setv("n", "n + 1"), Act("flow.if", {{"cond", QJsonObject{{"kind", "expr"}, {"p", QJsonObject{{"e", "n < 3"}}}}}}), Act("file.read", {{"path", at("nothing.txt")}, {"var", "x"}}), Act("flow.end"), Act("flow.end")}, "n").toDouble(), 3.0);
        // items that fail don't end a loop
        QCOMPARE(flow({setv("ok", "0"), Act("flow.foreach", {{"var", "x"}, {"list", "[1, 0, 2]"}, {"fail", "skip"}, {"failed", "bad"}}), setv("y", "10 % x"), setv("ok", "ok + 1"), Act("flow.end")}, "ok + ' ' + count(bad)").toString(), QStringLiteral("2 1"));
        // too long
        Macro &m = add({Act("delay", {{"ms", 60000}})}, "Long");
        m.limit = 1;
        const QString id = m.id;
        eng->rebuild();
        QSignalSpy spy(eng, &Engine::runEnded);
        eng->startMacro(id, {});
        QTRY_VERIFY_WITH_TIMEOUT(!spy.isEmpty(), 6000);
        QVERIFY(spy[0][2].toString().contains(QLatin1String("longer than")));
        QCOMPARE(eng->history().list().first().result, QStringLiteral("failed"));
        Q_UNUSED(err)
    }
    void chains() {
        const QString fix = add({Act("var.text", {{"var", "told"}, {"value", "{flow}: {error}"}, {"scope", "global"}})}, "Tell").id;
        Macro &m = add({Act("flow.step", {{"name", "First"}}), Act("file.read", {{"path", at("no.txt")}, {"var", "x"}})}, "Breaks");
        m.onFail = fix;
        m.picture = true;
        const QString id = m.id;
        Macro &a = add({Act("var.text", {{"var", "after"}, {"value", "{result}"}, {"scope", "global"}})}, "Next");
        const QString ok = add({Act("flow.return", {{"value", "6 * 7"}})}, "Works").id;
        a.triggers = {Trigger{newId(), QStringLiteral("after"), {{"macro", ok}, {"how", "done"}}, true}};
        lib->macro(id)->onFail = fix;
        for (Macro &x : lib->macros)
            if (x.name == QLatin1String("Next")) x.triggers = {Trigger{newId(), QStringLiteral("after"), {{"macro", ok}, {"how", "done"}}, true}};
        eng->rebuild();
        eng->startMacro(id, {});
        eng->startMacro(ok, {});
        QTRY_VERIFY_WITH_TIMEOUT(eng->globals().contains(QStringLiteral("told")) && eng->globals().contains(QStringLiteral("after")), 4000);
        QVERIFY(eng->globals()[QStringLiteral("told")].toString().startsWith(QLatin1String("Breaks: ")));
        QCOMPARE(eng->globals()[QStringLiteral("after")].toString(), QStringLiteral("42"));
        QTRY_COMPARE(eng->runs().size(), 0);
        Past bad;
        for (const Past &p : eng->history().list())
            if (p.name == QLatin1String("Breaks")) bad = p;
        QCOMPARE(bad.result, QStringLiteral("failed"));
        QCOMPARE(bad.steps.size(), 1);
        QVERIFY(QFile::exists(bad.picture));
        // and it's still there after a restart
        QCOMPARE(History(lib->dir()).list().size(), eng->history().list().size());
    }
    void endless() {  // two that start each other
        const QString a = add({Act("delay", {{"ms", 1}})}, "A").id, b = add({Act("delay", {{"ms", 1}})}, "B").id;
        lib->macro(a)->triggers = {Trigger{newId(), QStringLiteral("after"), {{"macro", b}, {"how", "any"}}, true}};
        lib->macro(b)->triggers = {Trigger{newId(), QStringLiteral("after"), {{"macro", a}, {"how", "any"}}, true}};
        eng->rebuild();
        eng->startMacro(a, {});
        QTest::qWait(1500);
        QCOMPARE(eng->runs().size(), 0);
        QVERIFY(eng->history().list().size() <= 22);
    }
    void workLists() {
        const Action make = Act("tb.make", {{"cols", "Id, Name"}, {"rows", "1, Ann\n2, Ben\n3, Cat"}});
        QCOMPARE(flow({make, Act("wq.add", {{"list", "jobs"}, {"key", "Id"}, {"var", "n"}})}, "n").toDouble(), 3.0);
        QCOMPARE(flow({make, Act("wq.add", {{"list", "jobs"}, {"key", "Id"}, {"var", "n"}})}, "n").toDouble(), 0.0);  // they're on it already
        QString err;
        const QVariant v = flow({setv("s", "''"), Act("flow.repeat", {{"mode", "forever"}}), Act("wq.next", {{"list", "jobs"}, {"empty", "break"}}),
                                 Act("flow.if", {{"cond", QJsonObject{{"kind", "expr"}, {"p", QJsonObject{{"e", "item.Name == 'Ben'"}}}}}}), Act("wq.mark", {{"list", "jobs"}, {"to", "failed"}, {"tries", 2}, {"note", "no"}}), Act("flow.else"), Act("wq.mark", {{"list", "jobs"}}), setv("s", "s + item.Name"), Act("flow.end"), Act("flow.end")}, "s", &err);
        QCOMPARE(err, QString());
        QCOMPARE(v.toString(), QStringLiteral("AnnCat"));
        QCOMPARE(flow({Act("wq.info", {{"list", "jobs"}, {"what", "failed"}})}, "left").toDouble(), 1.0);
        QCOMPARE(flow({Act("wq.clear", {{"list", "jobs"}, {"what", "retry"}}), Act("wq.info", {{"list", "jobs"}})}, "left").toDouble(), 1.0);
    }
    void secrets() {
        const QString name = QStringLiteral("keyrondo-test-") + newId();
        QVERIFY(Vault::set({name, QStringLiteral("me"), QStringLiteral("s3cret!word")}));
        Vault::Entry e;
        QVERIFY(Vault::get(name, &e));
        QCOMPARE(e.secret, QStringLiteral("s3cret!word"));
        QString err;
        QCOMPARE(flow({Act("va.get", {{"entry", name}}), Act("eg.log", {{"text", "it is {password}"}})}, "len(password)", &err).toDouble(), 11.0);
        bool told = false;
        for (const LogLine &l : eng->logLines()) {
            QVERIFY(!l.text.contains(QLatin1String("s3cret")));
            told |= l.text.contains(QStringLiteral("••••"));
        }
        QVERIFY(told);
        flow({Act("va.get", {{"entry", name}}), Act("var.set", {{"var", "g"}, {"value", "'x' + password"}, {"scope", "global"}})}, "", &err);
        QVERIFY(err.contains(QLatin1String("password")));
        QVERIFY(!eng->globals().contains(QStringLiteral("g")));
        QVERIFY(Vault::remove(name));
        QVERIFY(!Vault::get(name, &e));
    }
    void versions() {
        Versions v(dir.filePath(QStringLiteral("ver")));
        v.keep(QStringLiteral("a"), {{"name", "one"}, {"actions", QJsonArray()}});
        v.keep(QStringLiteral("a"), {{"name", "one"}, {"actions", QJsonArray()}, {"runs", 5}});
        QCOMPARE(v.list(QStringLiteral("a")).size(), 1);
        QTest::qWait(5);
        v.keep(QStringLiteral("a"), {{"name", "two"}, {"actions", QJsonArray()}});
        QCOMPARE(v.list(QStringLiteral("a")).size(), 2);
        QCOMPARE(v.load(v.list(QStringLiteral("a")).first())["name"].toString(), QStringLiteral("two"));
        QTest::qWait(5);
        v.keep(QStringLiteral("a"), {{"name", "three"}, {"actions", QJsonArray()}});  // the same sitting
        QCOMPARE(v.list(QStringLiteral("a")).size(), 2);
        QCOMPARE(v.load(v.list(QStringLiteral("a")).last())["name"].toString(), QStringLiteral("one"));
    }
    void schedules() {
        const auto next = [](const QJsonObject &p, const char *after) { return Monitors::nextSchedule(p, QDateTime::fromString(QString::fromLatin1(after), Qt::ISODate)).toString(QStringLiteral("yyyy-MM-dd HH:mm")); };
        QCOMPARE(next({{"when", "workdays"}, {"at", "09:00"}}, "2026-05-01T10:00:00"), QStringLiteral("2026-05-04 09:00"));  // a Friday
        QCOMPARE(next({{"when", "workdays"}, {"at", "17:00, 8:30"}}, "2026-05-01T08:29:00"), QStringLiteral("2026-05-01 08:30"));
        QCOMPARE(next({{"when", "week"}, {"day", "3"}, {"n", 1}, {"at", "12:00"}}, "2026-05-01T10:00:00"), QStringLiteral("2026-05-06 12:00"));
        QCOMPARE(next({{"when", "month"}, {"dom", 31}, {"at", "06:00"}}, "2026-02-10T10:00:00"), QStringLiteral("2026-02-28 06:00"));
        QCOMPARE(next({{"when", "lastwork"}, {"at", "16:00"}}, "2026-05-01T10:00:00"), QStringLiteral("2026-05-29 16:00"));
        QCOMPARE(next({{"when", "firstwork"}, {"at", "08:00"}}, "2026-05-01T10:00:00"), QStringLiteral("2026-06-01 08:00"));
        QCOMPARE(next({{"when", "quarter"}, {"at", "00:00"}}, "2026-05-01T10:00:00"), QStringLiteral("2026-07-01 00:00"));
        QCOMPARE(next({{"when", "workdays"}, {"at", "nonsense"}}, "2026-05-01T10:00:00"), QString());
        // every other week
        const QString a = next({{"when", "week"}, {"day", "1"}, {"n", 2}, {"at", "09:00"}}, "2026-05-01T10:00:00");
        QCOMPARE(next({{"when", "week"}, {"day", "1"}, {"n", 2}, {"at", "09:00"}}, qPrintable(QString(a).replace(QLatin1Char(' '), QLatin1Char('T')) + QStringLiteral(":00"))), QDateTime::fromString(a, QStringLiteral("yyyy-MM-dd HH:mm")).addDays(14).toString(QStringLiteral("yyyy-MM-dd HH:mm")));
    }
    void hooks() {
        Macro &m = add({Act("flow.return", {{"value", "query.who + body.n"}})}, "Hook");
        m.triggers = {Trigger{newId(), QStringLiteral("hook"), {{"name", "greet"}}, true}};
        // the engine was started without triggers: they're started by hand here
        auto *mon = eng->findChild<Monitors *>();
        QVERIFY(mon);
        Monitors own(eng);
        own.start();
        own.rebuild();
        const QString url = own.hookAddress(QStringLiteral("greet"));
        QVERIFY2(url.startsWith(QLatin1String("http://127.0.0.1:")), qPrintable(url));
        QNetworkAccessManager net;
        const auto call = [&](const QString &u, const QByteArray &body, QByteArray *answer, const QByteArray &host = {}) {
            QNetworkRequest rq{QUrl(u)};
            rq.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
            if (!host.isEmpty()) rq.setRawHeader("Host", host);
            QNetworkReply *r = net.post(rq, body);
            QSignalSpy s(r, &QNetworkReply::finished);
            s.wait(8000);
            *answer = r->readAll();
            const int code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            r->deleteLater();
            return code;
        };
        QByteArray a;
        QCOMPARE(call(url + QStringLiteral("&who=Ann&wait=1"), "{\"n\": 5}", &a), 200);
        QCOMPARE(QJsonDocument::fromJson(a).object()["result"].toString(), QStringLiteral("Ann5"));
        QCOMPARE(call(url + QStringLiteral("&who=Ann"), "{\"n\": 5}", &a), 202);
        QCOMPARE(call(QString(url).section(QLatin1Char('?'), 0, 0) + QStringLiteral("?key=wrong"), "{}", &a), 403);
        QCOMPARE(call(url, "{}", &a, "evil.example"), 403);
        QCOMPARE(call(QString(url).replace(QLatin1String("greet"), QLatin1String("other")), "{}", &a), 404);
        QTRY_COMPARE(eng->runs().size(), 0);
    }
    void dialogs() {
        Desk d(eng);
        d.say[QStringLiteral("form")] = QVariantMap{{"Name", "Ann"}, {"Paid", true}};
        d.say[QStringLiteral("table")] = QVariantList{1};
        d.say[QStringLiteral("file")] = QStringLiteral("C:\\x.txt");
        QCOMPARE(flow({Act("dl.form")}, "form.Name + form.Paid").toString(), QStringLiteral("Anntrue"));
        QCOMPARE(flow({Act("tb.make", {{"cols", "A"}, {"rows", "x\ny"}}), Act("dl.pick", {{"many", false}})}, "chosen.A").toString(), QStringLiteral("y"));
        QCOMPARE(flow({Act("dl.file")}, "file").toString(), QStringLiteral("C:\\x.txt"));
    }

    // =========================================================================================== scripts
    void scripts_data() {
        QTest::addColumn<QString>("lang");
        QTest::addColumn<QString>("code");
        const auto row = [](const char *l, const char *c) { QTest::newRow(l) << QString::fromLatin1(l) << QString::fromUtf8(c); };
        row("powershell", "Out(\"hi $who\")\nGive \"n\" ($num * 2)\nGive \"first\" $list[0]");
        row("python", "Out('hi ' + who)\nGive('n', num * 2)\nGive('first', list[0])");
        row("ahk2", "Out(\"hi \" who)\nGive(\"n\", num * 2)\nGive(\"first\", list[1])");
        row("js", "Out('hi ' + who);\nGive('n', num * 2);\nGive('first', list[0]);");
        row("batch", "echo hi %who%\r\nset /a r=%num%*2\r\necho KEYRONDO:n=%r%\r\necho KEYRONDO:first=a");
        row("vbs", "Out \"hi \" & who\r\nGive \"n\", num * 2\r\nGive \"first\", \"a\"");
        row("node", "Out('hi ' + who);\nGive('n', num * 2);\nGive('first', list[0]);");
    }
    void scripts() {
        QFETCH(QString, lang);
        QFETCH(QString, code);
        if (Scripts::lang(lang).program.isEmpty()) QSKIP("not installed");
        QString err;
        const QVariant v = flow({Act("var.text", {{"var", "who"}, {"value", "Änn \"x\""}}), setv("num", "21"), setv("list", "['a', 'b']"), Act("sc.run", {{"lang", lang}, {"src", code}, {"give", "who, num, list"}, {"timeout", 60}})}, "trim(output) + '|' + n + '|' + first", &err);
        QCOMPARE(err, QString());
        QCOMPARE(v.toString(), QStringLiteral("hi Änn \"x\"|42|a"));
    }
    void scriptErrors() {
        QString err;
        flow({Act("sc.run", {{"lang", "powershell"}, {"src", "Write-Error 'oh no'; exit 3"}})}, "", &err);
        QVERIFY2(err.contains(QLatin1String("3")), qPrintable(err));
        QElapsedTimer t;
        t.start();
        flow({Act("sc.run", {{"lang", "powershell"}, {"src", "Start-Sleep 60"}, {"timeout", 2}})}, "", &err);
        QVERIFY2(!err.isEmpty() && t.elapsed() < 15000, qPrintable(err));
    }
    void background() {
        if (Scripts::lang(QStringLiteral("ahk2")).program.isEmpty()) QSKIP("AutoHotkey isn't installed");
        Script s;
        s.id = newId();
        s.name = QStringLiteral("Stays on");
        s.lang = QStringLiteral("ahk2");
        s.code = QStringLiteral("#Persistent_ := 1\nPersistent\nSetTimer(() => FileAppend(\"x\", \"%1\"), 100)\n").arg(at("beat.txt")).remove(QStringLiteral("#Persistent_ := 1\n"));
        s.background = true;
        lib->scripts.append(s);
        eng->rebuild();
        QCOMPARE(eng->startScript(s.id), QString());
        QVERIFY(eng->scriptRunning(s.id));
        QTRY_VERIFY_WITH_TIMEOUT(!read(at("beat.txt")).isEmpty(), 8000);
        eng->stopAll();
        QTRY_VERIFY_WITH_TIMEOUT(!eng->scriptRunning(s.id), 5000);
        const qsizetype n = read(at("beat.txt")).size();
        QTest::qWait(600);
        QCOMPARE(read(at("beat.txt")).size(), n);
        // it doesn't outlive Keyrondo
        QCOMPARE(eng->startScript(s.id), QString());
        QTRY_VERIFY_WITH_TIMEOUT(read(at("beat.txt")).size() > n, 8000);
        delete eng;
        eng = nullptr;
        const qsizetype m = read(at("beat.txt")).size();
        QTest::qWait(600);
        QCOMPARE(read(at("beat.txt")).size(), m);
        // exported with the flow that uses it, under a new name on the inside
        s.atStart = true;
        Macro f;
        f.id = newId();
        f.side = QStringLiteral("auto");
        f.actions = {Act("sc.saved", {{"script", s.id}})};
        QVector<Script> got;
        const auto back = Library::importMacros(Library::exportMacros({f}, {s, Script{}}), nullptr, &got);
        QCOMPARE(got.size(), 1);
        QVERIFY(got[0].id != s.id && !got[0].atStart && got[0].code == s.code);
        QCOMPARE(back.first().actions[0].p["script"].toString(), got[0].id);
        QCOMPARE(back.first().side, QStringLiteral("auto"));
    }

    // ============================================================================================= Excel
    void excel() {
        if (!Com::installed("Excel.Application")) QSKIP("Excel isn't installed");
        QString err;
        const QVariant v = flow({Act("xl.open", {{"how", "new"}}),
                                 Act("tb.make", {{"cols", "Region, Who, Amount"}, {"rows", "North, Ann, 120\nSouth, Ben, 80\nNorth, Cat, 300\nSouth, Dan, 40"}}),
                                 Act("xl.write", {{"range", "A1"}, {"what", "table"}}),
                                 Act("xl.write", {{"range", "D1"}, {"text", "Tax"}}),
                                 Act("xl.write", {{"range", "D2:D5"}, {"what", "formula"}, {"formula", "=C2*0.2"}}),
                                 Act("xl.format", {{"range", "A1:D1"}, {"bold", "on"}, {"fill", "#DDEEFF"}}),
                                 Act("xl.format", {{"range", "D2:D5"}, {"number", "0.00"}}),
                                 Act("xl.sort", {{"range", "A1:D5"}, {"by", "C"}, {"down", true}}),
                                 Act("xl.fit"),
                                 Act("xl.size", {{"what", "row"}, {"var", "last"}}),
                                 Act("xl.read", {{"range", "A1:D5"}, {"var", "back"}}),
                                 Act("xl.read", {{"range", "D2"}, {"as", "value"}, {"var", "one"}}),
                                 Act("xl.find", {{"text", "Ann"}, {"var", "cell"}}),
                                 Act("xl.chart", {{"range", "B1:C5"}, {"title", "Sales"}, {"file", at("chart.png")}}),
                                 Act("xl.pivot", {{"range", "A1:D5"}}),
                                 Act("xl.sheets"),
                                 Act("xl.sheet", {{"do", "add"}, {"name", "Notes"}}),
                                 Act("xl.write", {{"sheet", "Notes"}, {"range", "A1"}, {"text", "007"}, {"astext", true}}),
                                 Act("xl.save", {{"file", at("book.xlsx")}}),
                                 Act("xl.pdf", {{"sheet", "Sheet1"}, {"file", at("book.pdf")}}),
                                 Act("xl.close")},
                                "tojson(back) + '|' + last + '|' + one + '|' + cell + '|' + count(sheets)", &err, 120000);
        QCOMPARE(err, QString());
        const QStringList p = v.toString().split(QLatin1Char('|'));
        QCOMPARE(p.value(1), QStringLiteral("5"));
        QCOMPARE(p.value(2), QStringLiteral("60"));
        QVERIFY2(p.value(3).contains(QLatin1String("B3")) || p.value(3).contains(QLatin1String("$B$3")), qPrintable(p.value(3)));
        QVERIFY(p.value(0).contains(QLatin1String("Cat")) && p.value(0).indexOf(QLatin1String("Cat")) < p.value(0).indexOf(QLatin1String("Ann")));
        QVERIFY(p.value(4).toInt() >= 2);
        QVERIFY(QFile::exists(at("book.xlsx")) && QFile::exists(at("book.pdf")));
        QVERIFY(QImage(at("chart.png")).width() > 100);
        QVERIFY(flow({Act("pdf.text", {{"file", at("book.pdf")}})}, "text").toString().contains(QLatin1String("North")));
        // add rows to what's there, and read it once more
        const QVariant v2 = flow({Act("xl.open", {{"file", at("book.xlsx")}, {"end", "save"}}), Act("tb.make", {{"cols", "Amount, Region, Who"}, {"rows", "7, East, Eve"}}), Act("xl.append", {{"sheet", "Sheet1"}}), Act("xl.read", {{"sheet", "Sheet1"}, {"range", ""}})}, "data.rows + data[4].Who + data[4].Amount", &err, 60000);
        QCOMPARE(err, QString());
        QCOMPARE(v2.toString(), QStringLiteral("5Eve7"));
        QCOMPARE(flow({Act("xl.open", {{"file", at("book.xlsx")}, {"readonly", true}}), Act("xl.read", {{"sheet", "Notes"}, {"range", "A1"}, {"as", "value"}})}, "data", &err).toString(), QStringLiteral("007"));
        // an error says what's wrong, and leaves no Excel behind
        flow({Act("xl.open", {{"file", at("book.xlsx")}}), Act("xl.read", {{"sheet", "Nowhere"}})}, "", &err);
        QVERIFY2(err.contains(QLatin1String("Nowhere")), qPrintable(err));
        // many workbooks
        QDir(dir.path()).mkpath(QStringLiteral("books"));
        for (int i = 1; i < 4; ++i) flow({Act("xl.open", {{"how", "new"}}), Act("tb.make", {{"cols", "Day, Sum"}, {"rows", QStringLiteral("%1, %2").arg(i).arg(i * 10)}}), Act("xl.write", {{"what", "table"}}), Act("xl.save", {{"file", at("books/b") + QString::number(i) + QStringLiteral(".xlsx")}})});
        QCOMPARE(flow({Act("xl.merge", {{"folder", at("books")}})}, "data.rows + ' ' + sum(data, 'Sum')", &err, 60000).toString(), QStringLiteral("3 60"));
    }
    void word() {
        if (!Com::installed("Word.Application")) QSKIP("Word isn't installed");
        QString err;
        drawn(at("logo.png"));
        flow({Act("wd.open", {{"how", "new"}}), Act("wd.write", {{"text", "Invoice {{{{Number}}}}"}, {"style", "-2"}}), Act("wd.write", {{"text", "Dear {{{{Name}}}},\nplease pay {{{{Sum}}}}."}}), Act("wd.write", {{"text", "{{{{Table}}}}"}}), Act("wd.write", {{"text", "{{{{Picture}}}}"}}), Act("wd.save", {{"file", at("template.docx")}})}, "", &err, 90000);
        QCOMPARE(err, QString());
        const QVariant v = flow({Act("wd.open", {{"how", "template"}, {"file", at("template.docx")}}), Act("rec.make", {{"parts", "Number: 77\nName: Ann\nSum: 120 EUR"}, {"var", "row"}}), Act("wd.fill"), Act("tb.make", {{"cols", "Item, Price"}, {"rows", "Pen, 20\nInk, 100"}}), Act("wd.table", {{"where", "mark"}}), Act("wd.image", {{"where", "mark"}, {"file", at("logo.png")}, {"w", 4}}), Act("wd.text"), Act("wd.readtable", {{"var", "tab"}}), Act("wd.save", {{"file", at("invoice.docx")}}), Act("wd.save", {{"file", at("invoice.pdf")}}), Act("wd.info", {{"what", "2"}})}, "text + '|' + tab[1].Price + '|' + count", &err, 90000);
        QCOMPARE(err, QString());
        QVERIFY2(v.toString().contains(QLatin1String("Invoice 77")) && v.toString().contains(QLatin1String("please pay 120 EUR")) && !v.toString().contains(QLatin1String("{{")), qPrintable(v.toString()));
        QCOMPARE(v.toString().section(QLatin1Char('|'), -2, -2), QStringLiteral("100"));
        QVERIFY(v.toString().section(QLatin1Char('|'), -1).toInt() == 1);
        const QString pdf = flow({Act("pdf.text", {{"file", at("invoice.pdf")}})}, "text").toString();
        QVERIFY2(pdf.contains(QLatin1String("120 EUR")) && pdf.contains(QLatin1String("Ink")), qPrintable(pdf));
        const QVariant t = flow({Act("pdf.table", {{"file", at("invoice.pdf")}, {"from", "Item"}})}, "tojson(data)", &err);
        QVERIFY2(t.toString().contains(QLatin1String("\"Item\":\"Ink\"")), qPrintable(t.toString() + err));
        flow({Act("wd.open", {{"file", at("invoice.docx")}, {"end", "save"}}), Act("wd.replace", {{"find", "Ann"}, {"with", "Beth"}, {"var", "n"}})}, "n", &err);
        QCOMPARE(err, QString());
        flow({Act("wd.convert", {{"folder", dir.path()}, {"pattern", "invoice.docx"}, {"to", at("pdfs")}})}, "", &err);
        QCOMPARE(err, QString());
        QVERIFY(flow({Act("pdf.text", {{"file", at("pdfs/invoice.pdf")}})}, "text").toString().contains(QLatin1String("Beth")));
    }
    void powerpoint() {
        if (!Com::installed("PowerPoint.Application")) QSKIP("PowerPoint isn't installed");
        QString err;
        drawn(at("pic.png"));
        const QVariant v = flow({Act("pp.open", {{"how", "new"}}), Act("pp.slide", {{"title", "Results for {{{{Month}}}}"}, {"text", "One\nTwo"}}), Act("rec.make", {{"parts", "Month: May"}, {"var", "row"}}), Act("pp.fill"), Act("pp.slide", {{"layout", "11"}, {"title", "Table"}}), Act("tb.make", {{"cols", "A, B"}, {"rows", "1, 2"}}), Act("pp.table"), Act("pp.image", {{"file", at("pic.png")}, {"w", 200}}), Act("pp.text"), Act("pp.save", {{"file", at("show.pptx")}}), Act("pp.save", {{"file", at("show.pdf")}})}, "tojson(slides)", &err, 120000);
        QCOMPARE(err, QString());
        QVERIFY2(v.toString().contains(QLatin1String("Results for May")), qPrintable(v.toString()));
        QVERIFY(QFile::exists(at("show.pptx")) && QFile::exists(at("show.pdf")));
        QCOMPARE(flow({Act("pdf.info", {{"file", at("show.pdf")}})}, "pages").toDouble(), 2.0);
    }
    void database() {
        QString err;
        bool made = false;
        {
            CoThing co;
            try {
                Com::Obj cat = Com::Obj::create("ADOX.Catalog");
                cat.call("Create", {QStringLiteral("Provider=Microsoft.ACE.OLEDB.12.0;Data Source=") + at("test.accdb")});
                cat.obj("ActiveConnection").call("Close");
                made = true;
            } catch (const Com::Error &e) {
                qInfo("%s", qPrintable(e.text));
            }
        }
        if (!made) QSKIP("the Access driver isn't there");
        const QVariant v = flow({Act("db.open", {{"file", at("test.accdb")}}), Act("db.run", {{"sql", "CREATE TABLE P (Id INT, Name TEXT(50), Price DOUBLE)"}}), Act("flow.foreach", {{"var", "r"}, {"list", "[[1, \"Pen\", 2.5], [2, \"O'Ink\", 9]]"}}), Act("db.run", {{"sql", "INSERT INTO P VALUES (?, ?, ?)"}, {"args", "r"}}), Act("flow.end"), Act("db.query", {{"sql", "SELECT Name, Price FROM P WHERE Price > ?"}, {"args", "[5]"}})}, "data.rows + data[0].Name", &err);
        QCOMPARE(err, QString());
        QCOMPARE(v.toString(), QStringLiteral("1O'Ink"));
    }

    // ============================================================================================ browser
    void browser() {
        if (Cdp::Browser::find({}).isEmpty()) QSKIP("no browser");
        write("page.html", R"HTML(<!doctype html><meta charset=utf-8><title>Shop</title><body>
<h1>Orders</h1><form id=f onsubmit="event.preventDefault();document.getElementById('out').textContent='Sent '+document.querySelector('[name=who]').value+' '+document.querySelector('#kind').value+' '+document.querySelector('#paid').checked">
<label>Name <input name=who></label><label>Kind <select id=kind><option value=a>First</option><option value=b>Second</option></select></label>
<label><input type=checkbox id=paid> Paid</label><input type=file id=up><button>Send it</button></form><p id=out></p>
<table><tr><th>Item</th><th>Price</th></tr><tr><td>Pen</td><td>2</td></tr><tr><td>Ink</td><td>9</td></tr></table>
<div class=p><h2>One</h2><span class=price>10</span><a href="x1.html">more</a></div><div class=p><h2>Two</h2><span class=price>20</span><a href="x2.html">more</a></div>
<a id=dl href="file.txt" download>Get the file</a><button id=later onclick="setTimeout(()=>{const d=document.createElement('div');d.id='late';d.textContent='Here now';document.body.append(d)},700)">Later</button></body>)HTML");
        write("file.txt", "downloaded");
        // over http: a page from a file may not give its downloads away
        QTcpServer web;
        web.listen(QHostAddress::LocalHost);
        connect(&web, &QTcpServer::newConnection, this, [&] {
            while (QTcpSocket *s = web.nextPendingConnection()) connect(s, &QTcpSocket::readyRead, s, [this, s] {
                const QByteArray name = s->readAll().split(' ').value(1).mid(1);
                const QByteArray b = read(at(name.constData()));
                s->write("HTTP/1.1 200 OK\r\nContent-Type: " + QByteArray(name.endsWith(".html") ? "text/html" : "application/octet-stream") + "\r\nContent-Length: " + QByteArray::number(b.size()) + "\r\nConnection: close\r\n\r\n" + b);
                s->disconnectFromHost();
            });
        });
        QString err;
        const Action open = Act("br.open", {{"url", QStringLiteral("http://127.0.0.1:%1/page.html").arg(web.serverPort())}, {"hidden", true}, {"profile", "test"}});
        QVariant v = flow({open, Act("br.fill", {{"el", "label=Name"}, {"text", "Ann & Bo"}}), Act("br.choose", {{"el", "#kind"}, {"text", "Second"}}), Act("br.choose", {{"el", "label=Paid"}, {"what", "on"}}), Act("br.upload", {{"file", at("file.txt")}}), Act("br.click", {{"el", "text=Send it"}}), Act("br.read", {{"el", "#out"}})}, "text", &err, 60000);
        QCOMPARE(err, QString());
        QCOMPARE(v.toString(), QStringLiteral("Sent Ann & Bo b true"));
        v = flow({open, Act("br.table"), Act("br.list", {{"el", ".p"}, {"cols", "Title: h2\nPrice: .price\nLink: a@href"}, {"var", "l"}}), Act("br.click", {{"el", "#later"}}), Act("br.wait", {{"for", "text"}, {"text", "Here now"}}), Act("br.read", {{"what", "title"}, {"var", "t"}}), Act("br.js", {{"code", "return document.querySelectorAll('tr').length;"}}), Act("br.download", {{"el", "#dl"}, {"dir", at("down")}}), Act("br.shot", {{"file", at("page.png")}}), Act("br.shot", {{"file", at("page.pdf")}})}, "data[1].Price + '|' + l[1].Title + l[0].Price + '|' + t + '|' + result + '|' + file", &err, 60000);
        QCOMPARE(err, QString());
        const QStringList p = v.toString().split(QLatin1Char('|'));
        QCOMPARE(p.value(0), QStringLiteral("9"));
        QCOMPARE(p.value(1), QStringLiteral("Two10"));
        QCOMPARE(p.value(2), QStringLiteral("Shop"));
        QCOMPARE(p.value(3), QStringLiteral("3"));
        QCOMPARE(read(p.value(4)), QByteArray("downloaded"));
        QVERIFY(QImage(at("page.png")).width() > 200);
        QVERIFY(flow({Act("pdf.text", {{"file", at("page.pdf")}})}, "text").toString().contains(QLatin1String("Orders")));
        // a form by its labels
        v = flow({open, Act("rec.make", {{"parts", "Name: Cy\nKind: Second\nPaid: yes"}, {"var", "row"}}), Act("br.form", {{"in", "#f"}, {"send", "text=Send it"}}), Act("br.read", {{"el", "#out"}})}, "text", &err, 60000);
        QCOMPARE(err, QString());
        QCOMPARE(v.toString(), QStringLiteral("Sent Cy b true"));
        // picking: the page is clicked by itself
        write("pick.html", "<!doctype html><title>P</title><body><div class=box><button id=go>Go on</button><a href='#'>Read more</a></div><script>setTimeout(()=>document.querySelector('a').dispatchEvent(new MouseEvent('click',{bubbles:true,composed:true,cancelable:true})),1500)</script>");
        v = flow({Act("br.open", {{"url", QStringLiteral("http://127.0.0.1:%1/pick.html").arg(web.serverPort())}, {"hidden", true}, {"profile", "test"}}), Act("br.pick"), Act("br.read", {{"el", "{found}"}})}, "found + '|' + text", &err, 30000);
        QCOMPARE(err, QString());
        qInfo("picked: %s", qPrintable(v.toString()));
        QCOMPARE(v.toString().section(QLatin1Char('|'), -1), QStringLiteral("Read more"));
        // what isn't there
        flow({open, Act("br.click", {{"el", "text=Nothing like it"}, {"timeout", 1}})}, "", &err, 60000);
        QVERIFY2(err.contains(QLatin1String("Nothing like it")), qPrintable(err));
    }

    // ==================================================================================== window elements
    void elements() {
        write("form.ps1", R"(
Add-Type -AssemblyName System.Windows.Forms
$f = New-Object Windows.Forms.Form; $f.Text = 'Keyrondo test form'; $f.Width = 600; $f.Height = 520
$m = New-Object Windows.Forms.MenuStrip; $file = $m.Items.Add('Data'); $sub = $file.DropDownItems.Add('Load all'); $sub.add_Click({ $f.Controls['state'].Text = 'loaded' }); $f.Controls.Add($m)
$t = New-Object Windows.Forms.TextBox; $t.Name = 'who'; $t.AccessibleName = 'Customer'; $t.Top = 40; $f.Controls.Add($t)
$c = New-Object Windows.Forms.CheckBox; $c.Name = 'paid'; $c.Text = 'Paid'; $c.Top = 70; $f.Controls.Add($c)
$b = New-Object Windows.Forms.ComboBox; $b.Name = 'kind'; $b.AccessibleName = 'Kind'; $b.DropDownStyle = 'DropDownList'; [void]$b.Items.AddRange(@('Invoice','Offer','Reminder')); $b.Top = 100; $f.Controls.Add($b)
$s = New-Object Windows.Forms.Label; $s.Name = 'state'; $s.Text = 'idle'; $s.Top = 130; $f.Controls.Add($s)
$k = New-Object Windows.Forms.Button; $k.Name = 'go'; $k.Text = 'Go on'; $k.Top = 160; $k.add_Click({ $s.Text = $t.Text + '/' + $c.Checked + '/' + $b.Text }); $f.Controls.Add($k)
$l = New-Object Windows.Forms.ListView; $l.Name = 'rows'; $l.AccessibleName = 'Orders'; $l.View = 'Details'; $l.Top = 200; $l.Width = 500; $l.Height = 120
[void]$l.Columns.Add('Id', 80); [void]$l.Columns.Add('Name', 150)
foreach ($r in @(@('1','Ann'),@('2','Ben'))) { $i = New-Object Windows.Forms.ListViewItem($r[0]); [void]$i.SubItems.Add($r[1]); [void]$l.Items.Add($i) }
$f.Controls.Add($l)
[void]$f.ShowDialog()
)");
        QProcess ps;
        ps.start(QStringLiteral("powershell.exe"), {QStringLiteral("-NoProfile"), QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"), QStringLiteral("-File"), at("form.ps1")});
        struct End {
            QProcess &p;
            ~End() {
                p.kill();
                p.waitForFinished(3000);
            }
        } end{ps};
        QTRY_VERIFY_WITH_TIMEOUT(Win::find(QStringLiteral("Keyrondo test form")) != 0, 20000);
        const QString w = QStringLiteral("Keyrondo test form");
        QString err;
        QVariant v = flow({Act("el.set", {{"win", w}, {"name", "Customer"}, {"text", "Änn"}}), Act("el.check", {{"win", w}, {"name", "Paid"}}), Act("el.choose", {{"win", w}, {"name", "Kind"}, {"item", "Offer"}}), Act("ui.click", {{"win", w}, {"name", "Go on"}}), Act("el.wait", {{"win", w}, {"id", "state"}, {"for", "text"}, {"text", "Offer"}, {"timeout", 5}}), Act("el.read", {{"win", w}, {"id", "state"}}), Act("el.read", {{"win", w}, {"id", "paid"}, {"what", "checked"}, {"var", "c"}}), Act("el.read", {{"win", w}, {"name", "Kind"}, {"what", "items"}, {"var", "l"}})}, "text + '|' + c + '|' + join(l, ',')", &err);
        QCOMPARE(err, QString());
        QCOMPARE(v.toString(), QStringLiteral("Änn/True/Offer|true|Invoice,Offer,Reminder"));
        v = flow({Act("el.table", {{"win", w}, {"name", "Orders"}})}, "tojson(data)", &err);
        QCOMPARE(err, QString());
        QVERIFY2(v.toString().contains(QLatin1String("\"Name\":\"Ben\"")) || v.toString().contains(QLatin1String("\"Name\": \"Ben\"")), qPrintable(v.toString()));
        flow({Act("el.menu", {{"win", w}, {"path", "Data > Load all"}}), Act("el.wait", {{"win", w}, {"id", "state"}, {"for", "text"}, {"text", "loaded"}, {"timeout", 5}})}, "", &err);
        QCOMPARE(err, QString());
        flow({Act("el.set", {{"win", w}, {"name", "Nobody"}, {"text", "x"}, {"timeout", 0.5}})}, "", &err);
        QVERIFY2(err.contains(QLatin1String("Nobody")), qPrintable(err));
        QVERIFY(Uia::tree(Win::find(w)).size() > 8);
        Uia::Info under;
        quintptr where = 0;
        const QPoint mid = Uia::info({quintptr(Win::find(w)), QStringLiteral("Go on"), {}, {}, {}, 1}).rect.center();
        if (Uia::at(mid, &under, &where)) {
            QCOMPARE(under.name, QStringLiteral("Go on"));
            const Uia::Named n = Uia::nameFor(under, where);
            QCOMPARE(n.name, QStringLiteral("Go on"));
            QCOMPARE(n.type, QStringLiteral("Button"));
            QVERIFY2(Win::matches(Win::info(Win::find(w)), n.win), qPrintable(n.win));
            // a recorded click on it is a click on "Go on", wherever it is then
            RecordOptions o;
            o.names = true;
            o.delays = RecordOptions::None;
            Recorder rec(eng);
            rec.start(o);
            HookEvent e;
            e.type = HookEvent::Key;
            e.code = Keys::mouse(Keys::LButton);
            e.x = mid.x(), e.y = mid.y();
            e.down = true;
            e.us = Clock::us();
            emit eng->rawEvent(e);
            e.down = false;
            e.us += 50000;
            emit eng->rawEvent(e);
            const Actions a = rec.stop();
            QCOMPARE(a.size(), 1);
            QCOMPARE(a[0].type, QStringLiteral("ui.click"));
            QCOMPARE(a[0].p["name"].toString(), QStringLiteral("Go on"));
        } else qInfo("nothing can be pointed at on this desktop");
    }

    // ============================================================================================ system
    void system() {
        QString err;
        QVERIFY(flow({Act("sy.list", {{"what", "process"}})}, "list.rows", &err).toDouble() > 10);
        QVERIFY(flow({Act("sy.list", {{"what", "drive"}})}, "list[0].Drive", &err).toString().contains(QLatin1Char(':')));
        QCOMPARE(flow({Act("sy.service", {{"name", "Winmgmt"}, {"do", "state"}})}, "state", &err).toString(), QStringLiteral("running"));
        const QString key = QStringLiteral("HKEY_CURRENT_USER\\Software\\KeyrondoTest-") + newId();
        QCOMPARE(flow({Act("sy.reg", {{"do", "write"}, {"key", key}, {"name", "A"}, {"value", "x1"}}), Act("sy.reg", {{"key", key}, {"name", "A"}})}, "value", &err).toString(), QStringLiteral("x1"));
        QSettings(QStringLiteral("HKEY_CURRENT_USER\\Software"), QSettings::NativeFormat).remove(key.section(QLatin1Char('\\'), -1));
        QVERIFY(!flow({Act("sy.env", {{"name", "SystemRoot"}})}, "value", &err).toString().isEmpty());
        QVERIFY(flow({Act("sy.list", {{"what", "printer"}})}, "list.rows", &err).toDouble() >= 0);
        QCOMPARE(err, QString());
        const auto cond = [](const char *kind, const QJsonObject &p) { return QJsonObject{{"kind", kind}, {"p", p}}; };
        QCOMPARE(flow({setv("r", "0"), Act("flow.if", {{"cond", cond("space", {{"drive", "C:\\"}, {"op", ">"}, {"gb", 0.001}})}}), setv("r", "1"), Act("flow.end")}, "r", &err).toDouble(), 1.0);
        QCOMPARE(flow({setv("r", "0"), Act("flow.if", {{"cond", cond("matches", {{"text", "INV-5"}, {"pattern", "^INV-\\d+$"}})}}), setv("r", "1"), Act("flow.end")}, "r", &err).toDouble(), 1.0);
        QCOMPARE(err, QString());
    }
    void mail() {
        // a mail server that only writes down
        QTcpServer sv;
        QVERIFY(sv.listen(QHostAddress::LocalHost));
        QByteArray got;
        QStringList said;
        connect(&sv, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *s = sv.nextPendingConnection();
            s->write("220 test\r\n");
            auto data = std::make_shared<bool>(false);
            auto in = std::make_shared<QByteArray>();
            connect(s, &QTcpSocket::readyRead, s, [&, s, data, in] {
                *in += s->readAll();
                for (;;) {
                    if (*data) {
                        const qsizetype e = in->indexOf("\r\n.\r\n");
                        if (e < 0) return;
                        got = in->left(e);
                        in->remove(0, e + 5);
                        *data = false;
                        s->write("250 ok\r\n");
                        continue;
                    }
                    const qsizetype n = in->indexOf("\r\n");
                    if (n < 0) return;
                    const QByteArray l = in->left(n);
                    in->remove(0, n + 2);
                    said << QString::fromUtf8(l);
                    if (l.startsWith("EHLO")) s->write("250-test\r\n250-AUTH PLAIN LOGIN\r\n250 8BITMIME\r\n");
                    else if (l.startsWith("AUTH")) s->write("235 ok\r\n");
                    else if (l == "DATA") {
                        *data = true;
                        s->write("354 go\r\n");
                    } else if (l == "QUIT") s->write("221 bye\r\n");
                    else s->write("250 ok\r\n");
                }
            });
        });
        const QString name = QStringLiteral("keyrondo-test-") + newId();
        QVERIFY(Vault::set({name, QStringLiteral("user"), QStringLiteral("pass99word")}));
        write("att.txt", "attached");
        QString err;
        flow({Act("sm.send", {{"host", "127.0.0.1"}, {"port", sv.serverPort()}, {"security", "none"}, {"entry", name}, {"from", "Ann <ann@x.org>"}, {"to", "bob@y.org; \"Cé\" <c@z.org>"}, {"bcc", "secret@q.org"}, {"subject", "Über uns"}, {"body", "<b>Hello</b><br>you"}, {"html", true}, {"files", at("att.txt")}})}, "", &err);
        Vault::remove(name);
        QCOMPARE(err, QString());
        QVERIFY(said.contains(QStringLiteral("MAIL FROM:<ann@x.org>")) && said.contains(QStringLiteral("RCPT TO:<c@z.org>")) && said.contains(QStringLiteral("RCPT TO:<secret@q.org>")));
        QVERIFY(got.contains("Subject: =?UTF-8?B?") && !got.contains("secret@q.org") && got.contains("multipart/mixed") && got.contains(QByteArray("attached").toBase64()));
        QVERIFY(!got.contains("pass99word"));
    }

    void imap() {
        FakeImap fake;
        const QString name = QStringLiteral("keyrondo-test-") + newId();
        QVERIFY(Vault::set({name, QString::fromUtf8(fake.user), QString::fromUtf8(fake.pass)}));
        struct Forget {
            QString n;
            ~Forget() { Vault::remove(n); }
        } forget{name};
        const QJsonObject server{{"host", "127.0.0.1"}, {"port", fake.sv.serverPort()}, {"security", "none"}, {"entry", name}};
        const auto with = [&](QJsonObject p) {
            for (auto i = server.begin(); i != server.end(); ++i) p[i.key()] = i.value();
            return p;
        };
        QString err;
        // the unread ones, newest first, with their text; a logo in the text isn't an attachment
        QVariant v = flow({Act("im.read", with({{"folder", "Inbox"}, {"unread", true}, {"days", 0}, {"body", true}, {"var", "mails"}}))}, "tojson(mails)", &err);
        QCOMPARE(err, QString());
        const QVariantList rows = QJsonDocument::fromJson(v.toString().toUtf8()).array().toVariantList();
        QCOMPARE(rows.size(), 2);
        const QVariantMap first = rows[0].toMap(), second = rows[1].toMap();
        QCOMPARE(first.value("Subject").toString(), QStringLiteral("Order 5"));
        QCOMPARE(first.value("From").toString(), QStringLiteral("Cé"));
        QCOMPARE(first.value("Address").toString(), QStringLiteral("c@z.org"));
        QCOMPARE(first.value("Body").toString(), QStringLiteral("Order number 5"));
        QCOMPARE(second.value("Subject").toString(), QStringLiteral("Über uns"));
        QCOMPARE(second.value("From").toString(), QStringLiteral("Ann Example"));
        QCOMPARE(second.value("Body").toString(), QStringLiteral("Grüße\nAnn"));
        QCOMPARE(second.value("Files").toString(), QStringLiteral("invoice.pdf"));
        QVERIFY(second.value("Id").toString().startsWith(QLatin1String("imap://")));
        QVERIFY(!second.value("Id").toString().contains(QString::fromUtf8(fake.pass)));
        // all of them; HTML becomes text, in its own letters
        v = flow({Act("im.read", with({{"unread", false}, {"days", 0}, {"subject", "Lunch"}, {"var", "mails"}}))}, "mails[0].Body", &err);
        QCOMPARE(err, QString());
        QCOMPARE(v.toString(), QStringLiteral("Café at 12\nok"));
        // letters other than ASCII are looked for too
        v = flow({Act("im.read", with({{"unread", false}, {"days", 0}, {"subject", "über"}, {"var", "mails"}}))}, "len(mails)", &err);
        QCOMPARE(err, QString());
        QCOMPARE(v.toInt(), 1);
        bool utf = false;
        for (const QByteArray &x : std::as_const(fake.said)) utf |= x.contains("CHARSET UTF-8");
        QVERIFY(utf);
        // its attachments; marked as read; moved; deleted to the trash
        v = flow({Act("im.read", with({{"unread", true}, {"days", 0}, {"attach", true}, {"var", "mails"}})), Act("im.files", {{"mail", "mails[0]"}, {"folder", dir.path()}, {"filter", ""}, {"var", "files"}}),
                  Act("im.change", {{"mail", "mails[0]"}, {"do", "read"}}), Act("im.change", {{"mail", "mails[0]"}, {"do", "move"}, {"folder", "archive"}})},
                 "join(files, '|')", &err);
        QCOMPARE(err, QString());
        QCOMPARE(QDir::fromNativeSeparators(v.toString()), dir.path() + QStringLiteral("/invoice.pdf"));
        QCOMPARE(read(dir.filePath(QStringLiteral("invoice.pdf"))), QByteArray("%PDF-fake"));
        QVERIFY(fake.find(101)->flags.contains("\\Seen"));
        QCOMPARE(fake.find(101)->box, QByteArray("Archive"));
        flow({Act("im.read", with({{"subject", "Order"}, {"days", 0}, {"var", "mails"}})), Act("im.change", {{"mail", "mails[0]"}, {"do", "delete"}})}, "", &err);
        QCOMPARE(err, QString());
        QCOMPARE(fake.find(103)->box, QByteArray("Gel&APY-scht"));
        // a wrong password: said, and never shown
        QVERIFY(Vault::set({name, QString::fromUtf8(fake.user), QStringLiteral("wrong-one")}));
        flow({Act("im.read", with({{"var", "mails"}}))}, "", &err);
        QVERIFY2(err.contains(QLatin1String("doesn't let you in")) && err.contains(QLatin1String("Invalid credentials")) && !err.contains(QLatin1String("wrong-one")), qPrintable(err));
        // new mail: the first look takes note of what's there; the next one finds what came since
        Imap::Server sv;
        sv.host = QStringLiteral("127.0.0.1");
        sv.port = fake.sv.serverPort();
        sv.security = QStringLiteral("none");
        sv.user = QString::fromUtf8(fake.user);
        sv.secret = QString::fromUtf8(fake.pass);
        Imap::Watch w;
        QVector<Imap::Mail> fresh;
        const auto aside = [](const std::function<void()> &f) {
            std::atomic<bool> done{false};
            std::thread t([&] {
                f();
                done = true;
            });
            while (!done) QTest::qWait(5);
            t.join();
        };
        aside([&] {
            Imap::Session s;
            err = s.open(sv);
            if (err.isEmpty()) err = w.look(s, QStringLiteral("Inbox"), &fresh);
        });
        QCOMPARE(err, QString());
        QVERIFY(fresh.isEmpty());
        QCOMPARE(w.next, 104u);
        aside([&] {
            Imap::Session s;
            err = s.open(sv);
            if (err.isEmpty()) err = w.look(s, QStringLiteral("Inbox"), &fresh);
        });
        QVERIFY(fresh.isEmpty());  // nothing new
        FakeImap::M d;
        d.uid = 104;
        d.envelope = R"(("Thu, 03 Dec 2026 12:00:00 +0100" "New one" ((NIL NIL "dan" "q.org")) NIL NIL NIL NIL NIL NIL "<4@q.org>"))";
        d.structure = R"(("TEXT" "PLAIN" ("CHARSET" "UTF-8") NIL NIL "7BIT" 5 1 NIL NIL NIL NIL))";
        d.sections = {{"1", "Hello"}};
        fake.mails.append(d);
        fake.nextUid = 105;
        aside([&] {
            Imap::Session s;
            err = s.open(sv);
            if (err.isEmpty()) err = w.look(s, QStringLiteral("Inbox"), &fresh);
        });
        QCOMPARE(err, QString());
        QCOMPARE(fresh.size(), 1);
        QCOMPARE(fresh[0].subject, QStringLiteral("New one"));
        QCOMPARE(fresh[0].text, QStringLiteral("Hello"));
        QCOMPARE(w.next, 105u);
        // the ways mail is written
        QCOMPARE(Imap::decodeFolder(Imap::encodeFolder(QStringLiteral("Entwürfe & Notizen"))), QStringLiteral("Entwürfe & Notizen"));
        QCOMPARE(Imap::encodeFolder(QStringLiteral("Gelöscht")), QByteArray("Gel&APY-scht"));
        QCOMPARE(Imap::decodeHeader("=?utf-8?q?caf=C3=A9?= =?utf-8?b?IGF0?= noon"), QStringLiteral("café at noon"));
        QCOMPARE(Imap::htmlText(QStringLiteral("<table><tr><td>a</td><td>b</td></tr></table>&amp;&#8364;")), QStringLiteral("a\tb\n&€"));
    }

    void checks() {
        const auto found = [&](const Actions &a, const char *text) {
            Macro m;
            m.id = newId();
            m.side = QStringLiteral("auto");
            m.actions = a;
            for (const Finding &f : FlowCheck::check(m, lib))
                if (f.text.contains(QString::fromUtf8(text))) return true;
            return false;
        };
        QVERIFY(found({Act("var.set", {{"var", "x"}, {"value", "y + 1"}})}, "“y” hasn't been set"));
        QVERIFY(!found({Act("var.set", {{"var", "y"}, {"value", "1"}}), Act("var.set", {{"var", "x"}, {"value", "y + len('zz') + documents()"}})}, "hasn't been set"));
        QVERIFY(!found({Act("tb.make"), Act("tb.filter", {{"where", "Amount > 3"}})}, "hasn't been set"));
        QVERIFY(found({Act("var.set", {{"var", "x"}, {"value", "1 +"}})}, "Value"));
        QVERIFY(found({Act("var.text", {{"var", "password"}, {"value", "hunter2"}})}, "A password stands in the flow"));
        QVERIFY(found({Act("db.open", {{"kind", "other"}, {"conn", "Server=x;Pwd=secret"}})}, "A password stands in the flow"));
        QVERIFY(!found({Act("db.open", {{"kind", "other"}, {"conn", "Server=x;Pwd={password}"}})}, "A password stands in the flow"));
        QVERIFY(found({Act("xl.open", {{"how", "new"}}), Act("xl.write")}, "isn't saved"));
        QVERIFY(!found({Act("xl.open", {{"how", "new"}}), Act("xl.write"), Act("xl.save", {{"file", "C:\\x.xlsx"}})}, "isn't saved"));
        QVERIFY(found({Act("flow.repeat", {{"mode", "forever"}}), Act("delay"), Act("flow.end")}, "Nothing ends this loop"));
        QVERIFY(!found({Act("flow.repeat", {{"mode", "forever"}}), Act("wq.next", {{"empty", "break"}}), Act("flow.end")}, "Nothing ends this loop"));
        QVERIFY(found({Act("va.type")}, "No password is chosen"));
        QVERIFY(found({Act("sc.saved")}, "No script is chosen"));
        QVERIFY(found({Act("flow.if", {{"cond", QJsonObject{{"kind", "expr"}, {"p", QJsonObject{{"e", "1"}}}}}})}, "no End"));
        QVERIFY(found({Act("flow.foreach", {{"list", "[1]"}}), Act("ol.send", {{"how", "send"}}), Act("flow.end")}, "Sends a mail for every round"));
        QVERIFY(!found({Act("sc.run", {{"lang", "powershell"}, {"src", "Give \"total\" 5"}}), Act("eg.log", {{"text", "{total}"}})}, "hasn't been set"));
        // the page about it names no password
        Macro m;
        m.name = QStringLiteral("Doc <1>");
        m.actions = {Act("flow.step", {{"name", "Read"}}), Act("csv.read", {{"file", "C:\\in.csv"}})};
        const QString d = FlowCheck::document(m, lib);
        QVERIFY(d.contains(QLatin1String("Doc &lt;1&gt;")) && d.contains(QLatin1String("C:\\in.csv")));
    }

    // the recipes, on their sample files
    void samples() {
        const QString d = dir.filePath(QStringLiteral("smp"));
        QVERIFY(Samples::make(d) >= 18);
        QCOMPARE(Samples::make(d), 0);  // what's there stays
        if (!Com::installed("Excel.Application")) QSKIP("Excel isn't installed");
        QString err;
        const QVariant v = flow({Act("xl.open", {{"file", QDir::toNativeSeparators(d + QStringLiteral("/invoices.xlsx"))}, {"readonly", true}}), Act("xl.read")}, "data.rows + ' ' + data[0].Company + ' ' + data[1].Sum + ' ' + isdate(data[0].Due)", &err);
        QCOMPARE(err, QString());
        QCOMPARE(v.toString(), QStringLiteral("4 Harbour Books 546 true"));
        QVERIFY(flow({Act("wd.open", {{"file", QDir::toNativeSeparators(d + QStringLiteral("/invoice.docx"))}, {"readonly", true}}), Act("wd.text")}, "text", &err).toString().contains(QLatin1String("Invoice {{Number}}")));
    }
    void recipes_data() {
        QTest::addColumn<int>("n");
        for (int i = 0; i < ::recipes().size(); ++i) QTest::newRow(qPrintable(::recipes()[i].id)) << i;
    }
    void recipes() {
        QFETCH(int, n);
        const Recipe &r = ::recipes()[n];
        Macro m = r.make();
        QCOMPARE(m.side, QStringLiteral("auto"));
        QVERIFY(!r.text.isEmpty() && !r.name.isEmpty());
        int at = -1;
        QVERIFY2(structureError(m.actions, &at).isEmpty(), qPrintable(structureError(m.actions)));
        for (const Action &a : std::as_const(m.actions)) {
            const Def *d = actionDefs().find(a.type);
            QVERIFY2(d, qPrintable(a.type));
            for (auto i = a.p.begin(); i != a.p.end(); ++i) {
                const Param *p = nullptr;
                for (const Param &q : d->params)
                    if (q.id == i.key() || (q.type == PT::Point && i.key().startsWith(q.id))) p = &q;
                QVERIFY2(p, qPrintable(a.type + QLatin1Char('.') + i.key()));
                if (p->type == PT::Expr && !i.value().toString().trimmed().isEmpty()) QVERIFY2(Expr::check(i.value().toString()).isEmpty(), qPrintable(a.type + QStringLiteral(": ") + i.value().toString() + QStringLiteral(": ") + Expr::check(i.value().toString())));
                if (p->type == PT::Choice) {
                    bool ok = false;
                    for (const auto &o : p->options) ok |= o.first == i.value().toString();
                    QVERIFY2(ok, qPrintable(a.type + QLatin1Char('.') + i.key() + QLatin1Char('=') + i.value().toString()));
                }
                if ((p->type == PT::Text || p->type == PT::Lines || p->type == PT::File || p->type == PT::Folder || p->type == PT::SaveFile) && i.value().toString().contains(QLatin1Char('{')) && i.key() != QLatin1String("pattern") && i.key() != QLatin1String("find")) {
                    // what's in braces has to be an expression, or it stays as it is
                    static const QRegularExpression re(QStringLiteral("(?<!\\{)\\{([^{}]+)\\}(?!\\})"));
                    auto it = re.globalMatch(i.value().toString());
                    while (it.hasNext()) {
                        const QString e = it.next().captured(1);
                        if (a.type != QLatin1String("fs.rename")) QVERIFY2(Expr::check(e).isEmpty(), qPrintable(a.type + QStringLiteral(" {") + e + QStringLiteral("}: ") + Expr::check(e)));
                    }
                }
            }
        }
        for (const Trigger &t : std::as_const(m.triggers)) QVERIFY(triggerDefs().find(t.kind) && !t.on);
        // those that need nothing but the sample files are run
        if (!r.samples || r.needs.contains(QStringLiteral("Outlook")) || !missing(r).isEmpty() || r.id == QLatin1String("typein") || r.id == QLatin1String("lookup") || r.id == QLatin1String("ahkoffice")) return;
        const QString d = QDir::toNativeSeparators(dir.filePath(QStringLiteral("smp-") + r.id));
        QVERIFY(Samples::make(d) > 0);
        Desk desk(eng);
        desk.say[QStringLiteral("form")] = QVariantMap{{"Partner", "Kite & Co"}, {"City", "Leeds"}, {"Subject", "Printing"}, {"Begins", "2026-06-01"}, {"Months", 12}, {"Fee", 250}};
        desk.say[QStringLiteral("message")] = QStringLiteral("yes");
        desk.say[QStringLiteral("table")] = true;
        for (Action &a : m.actions) {
            if (a.type == QLatin1String("run.open")) a.on = false;  // nothing opens on this desktop
            if (a.type == QLatin1String("br.open")) a.p["hidden"] = true;
            if (a.type == QLatin1String("var.text") && a.p["var"].toString() == QLatin1String("folder")) a.p["value"] = d;
        }
        m.id = newId();
        m.name = r.name;
        lib->macros.append(m);
        eng->rebuild();
        QSignalSpy spy(eng, &Engine::runEnded);
        eng->startMacro(m.id, {});
        QTRY_VERIFY_WITH_TIMEOUT(!spy.isEmpty(), 120000);
        QString all;
        for (const LogLine &l : eng->logLines()) all += l.level + QStringLiteral(": ") + l.text + QLatin1Char('\n');
        QVERIFY2(spy[0][2].toString().isEmpty(), qPrintable(spy[0][2].toString() + QLatin1Char('\n') + all));
        QVERIFY2(!all.contains(QLatin1String("error: ")), qPrintable(all));
        QStringList made;
        for (const char *f : {"Invoices/INV-3002.pdf", "Invoices/All invoices.pdf", "Monthly report/chart.png", "Slides/Sales.pptx", "Changes.xlsx", "Reconciliation.xlsx", "Invoice check.xlsx", "All documents.pdf", "Contracts/Contract Kite & Co.pdf", "Clean list.xlsx", "Prices.csv", "Web table.xlsx", "Form.png", "All pages.pdf", "From the web.xlsx", "Filed/Invoices/scan-02.pdf", "Filed/Contracts/scan-01.pdf", "Backups", "Statistics.xlsx", "Services.csv"})
            if (QFile::exists(d + QLatin1Char('/') + QLatin1String(f))) made << QLatin1String(f);
        qInfo("%s: %s", qPrintable(r.id), qPrintable(made.join(QStringLiteral(", "))));
        const QString keep = qEnvironmentVariable("EG_KEEP");  // a folder for what came out, to be looked at
        if (keep.isEmpty()) return;
        QDir().mkpath(keep);
        for (const QFileInfo &f : QDir(d).entryInfoList({QStringLiteral("*.xlsx"), QStringLiteral("*.csv"), QStringLiteral("*.png")}, QDir::Files)) QFile::copy(f.absoluteFilePath(), keep + QLatin1Char('/') + r.id + QLatin1Char('-') + f.fileName());
    }

    // ==================================================================================== the library of flows
    // What runs on the sample files is run, and what changes a text is given one. Nothing is opened or typed.
    void library_data() {
        QTest::addColumn<QString>("id");
        for (const Recipe &r : ::library()) {
            if (r.side != QLatin1String("auto")) continue;
            static const QStringList no{QStringLiteral("CSV becomes a"), QStringLiteral("A mail to each")};
            bool skip = false;
            for (const QString &n : no) skip |= r.name.startsWith(n) && r.needs.contains(QStringLiteral("Outlook"));
            static const QSet<QString> look{"How full are the drives?", "How long is the PC on?", "What uses the most memory", "What uses the processor", "What starts with Windows", "Installed programs", "About this PC", "My addresses on the network", "What happened lately?", "Services that should run and don't", "Printers and what waits",
                                            "Who uses this port?", "Open ports", "Wireless: how strong?", "Tasks Windows runs by itself", "Devices with problems", "Time in other cities", "Lines of code", "TODOs in the code", "Is the internet there?", "Report of this PC into a file"};
            if (!skip && (r.samples || r.cat == QLatin1String("Text") || look.contains(r.name))) QTest::newRow(qPrintable(r.id)) << r.id;
        }
    }
    void library() {
        QFETCH(QString, id);
        const Recipe &r = *readyById(id);
        if (!missing(r).isEmpty()) QSKIP(qPrintable(missing(r).join(QStringLiteral(", "))));
        const QString d = QDir::toNativeSeparators(dir.filePath(QStringLiteral("lib-") + r.id));
        QVERIFY(Samples::make(d) > 0);
        const QString folder = QStringLiteral("{documents()}\\Keyrondo samples");
        QJsonObject with = readyDefaults(r);
        for (auto i = with.begin(); i != with.end(); ++i) {
            QString v = i.value().toString();
            if (!i.value().isString()) continue;
            v.replace(folder, d);
            v.replace(QStringLiteral("file:///{replace(documents(), '\\', '/')}/Keyrondo samples"), QStringLiteral("file:///") + QDir::fromNativeSeparators(d));
            if (v.startsWith(QLatin1String("{documents()}"))) v = d + v.mid(13);
            i.value() = v;
        }
        QString sample = QString::fromUtf8("Crème brûlée & co: 12,5 + 3 items.\nSecond line; mail iris@example.com or https://example.com/a?b=1\n\nSecond line");
        if (r.name.startsWith(QLatin1String("JSON"))) sample = QStringLiteral("{\"a\":[1,2],\"b\":\"x\"}");
        if (r.name.startsWith(QLatin1String("A table as")) || r.name.contains(QLatin1String("table out of"))) sample = QStringLiteral("A\tB\n1\t2\n3\t4");
        if (r.name == QLatin1String("Back from Base64")) sample = QStringLiteral("aGVsbG8=");
        if (r.name.startsWith(QLatin1String("Work it out")) || r.name.contains(QLatin1String("the result behind"))) sample = QStringLiteral("12*3+4");
        if (r.name == QLatin1String("Back from an address")) sample = QStringLiteral("a%20b%26c");
        if (r.name == QLatin1String("Only the text of HTML")) sample = QStringLiteral("<p>a <b>b</b></p>");
        if (r.name.endsWith(QLatin1String("Case")) || r.name.contains(QLatin1String("_")) || r.name.startsWith(QLatin1String("kebab"))) sample = QStringLiteral("my new Name");
        if (r.name == QLatin1String("Numbers added up")) sample = QStringLiteral("3 apples, 4.5 pears, -1");
        if (r.name == QLatin1String("Lines without numbers")) sample = QStringLiteral("1. a\n2) b\n3 c");
        if (r.name == QLatin1String("Morse code")) sample = QStringLiteral("sos a");
        if (r.name == QLatin1String("sWAP cASE")) sample = QStringLiteral("hELLO");
        if (r.name == QLatin1String("Sentence case")) sample = QStringLiteral("HELLO YOU. NEW ONE");
        const QString typed = d + QStringLiteral("\\typed.txt");
        Macro m = readyMacro(r, with);
        for (Action &a : m.actions) {
            if (a.type == QLatin1String("run.open") || a.type == QLatin1String("sys.speak") || a.type == QLatin1String("sys.volume") || a.type == QLatin1String("sys.power") || a.type == QLatin1String("sys.media") || a.type.startsWith(QLatin1String("key.")) || a.type.startsWith(QLatin1String("win."))) a.on = false;
            if (a.type == QLatin1String("clip.copy")) a = Act("var.set", {{"var", a.p.value("var")}, {"value", QStringLiteral("read('%1')").arg(d + QStringLiteral("\\selection.txt"))}});
            else if (a.type == QLatin1String("clip.set") || a.type == QLatin1String("text.type")) a = Act("file.write", {{"path", typed}, {"text", a.p.value("text")}, {"how", "replace"}});
            else if (a.type == QLatin1String("br.open")) a.p["hidden"] = true;
        }
        QFile sel(d + QStringLiteral("\\selection.txt"));
        QVERIFY(sel.open(QIODevice::WriteOnly));
        sel.write(sample.toUtf8());
        sel.close();
        Desk desk(eng);
        desk.say[QStringLiteral("message")] = QStringLiteral("yes");
        desk.say[QStringLiteral("table")] = true;
        for (const char *k : {"text", "input", "ask"}) desk.say[QLatin1String(k)] = QStringLiteral("Iris");
        desk.say[QStringLiteral("form")] = QVariantMap{{"Customer", "Harbour Books"}, {"Item", "Shelf"}, {"Amount", 4}, {"Price", 89}, {"Subject", "Weekly meeting"}, {"Present", "Dana, Ravi"}, {"Points", "Last time\nBudget"}};
        m.id = newId();
        m.name = r.name;
        lib->macros.append(m);
        eng->rebuild();
        QSignalSpy spy(eng, &Engine::runEnded);
        QStringList shown;
        connect(eng, &Engine::showRequested, this, [&](const QJsonObject &o) { shown << o.value("text").toString(); }, Qt::QueuedConnection);
        eng->startMacro(m.id, {});
        for (int i = 0; i < 12000 && spy.isEmpty(); ++i) QTest::qWait(10);
        if (spy.isEmpty()) {
            eng->stopAll();
            QTest::qWait(500);
            QFAIL("TIMEOUT");
        }
        QString all;
        for (const LogLine &l : eng->logLines()) all += l.level + QStringLiteral(": ") + l.text + QLatin1Char('\n');
        QVERIFY2(spy[0][2].toString().isEmpty(), qPrintable(spy[0][2].toString() + QLatin1Char('\n') + all));
        QVERIFY2(!all.contains(QLatin1String("error: ")), qPrintable(all));
        for (const Action &a : std::as_const(m.actions))  // a loop that skips what fails hides it
            if (a.type == QLatin1String("flow.foreach") && a.p.value("fail").toString() == QLatin1String("skip") && all.contains(QLatin1String("warning: "))) QWARN(qPrintable(all));
        const QString got = QString::fromUtf8(read(typed));
        if (r.cat == QLatin1String("Text") && QFile::exists(typed)) {
            static const QHash<QString, QString> want{
                {"snake_case", "my_new_name"}, {"kebab-case", "my-new-name"}, {"CONSTANT_CASE", "MY_NEW_NAME"}, {"camelCase", "myNewName"}, {"PascalCase", "MyNewName"}, {"Back from Base64", "hello"}, {"Back from an address", "a b&c"}, {"Work it out", "40"}, {"… and the result behind it", "12*3+4 = 40"},
                {"Only the text of HTML", "a b"}, {"Numbers added up", "6.5"}, {"Morse code", "... --- ... / .-"}, {"sWAP cASE", "Hello"}, {"JSON in one line", "{\"a\":[1,2],\"b\":\"x\"}"}, {"Lines without numbers", "a\nb\nc"}, {"Sentence case", "Hello you. New one"}};
            if (want.contains(r.name)) QCOMPARE(QString(got).replace(QLatin1String("\r\n"), QLatin1String("\n")), want.value(r.name));
            QVERIFY2(!got.trimmed().isEmpty(), "nothing came out");
        }
        if (qEnvironmentVariableIsSet("EG_TELL")) {
            QTest::qWait(20);
            QStringList asked;
            for (const QJsonObject &o : std::as_const(desk.asked)) asked << o.value("title").toString() + QLatin1Char(' ') + o.value("text").toString().left(200);
            qInfo("%s: [%s] shown [%s] asked [%s] log [%s]", qPrintable(r.name), qPrintable(got.left(120).simplified()), qPrintable(shown.join(QLatin1Char('|')).simplified()), qPrintable(asked.join(QLatin1Char('|')).simplified()), qPrintable(all.simplified()));
        }
    }
    // Those that work on what's open, with an Excel, Word and PowerPoint of our own, on a desktop nobody sees.
    void office_data() {
        QTest::addColumn<QString>("id");
        for (const Recipe &r : ::library())
            if (r.games.contains(QStringLiteral("open workbook")) || r.games.contains(QStringLiteral("open document")) || r.games.contains(QStringLiteral("open presentation"))) QTest::newRow(qPrintable(r.id)) << r.id;
    }
    void office() {
        if (!qEnvironmentVariableIsSet("EG_OFFICE")) QSKIP("EG_OFFICE isn't set");
        QFETCH(QString, id);
        const Recipe &r = *readyById(id);
        if (!missing(r).isEmpty()) QSKIP(qPrintable(missing(r).join(QStringLiteral(", "))));
        const int kind = r.games.contains(QStringLiteral("open workbook")) ? 0 : r.games.contains(QStringLiteral("open document")) ? 1 : 2;
        const QString d = QDir::toNativeSeparators(dir.filePath(QStringLiteral("off-") + r.id));
        QVERIFY(Samples::make(d) > 0);
        write("words.csv", "From,To\r\nthe,THE\r\n");
        // an instance of our own, with something in it; never one that's there already
        static const char *progs[] = {"Excel.Application", "Word.Application", "PowerPoint.Application"};
        static const char *exes[] = {"EXCEL", "WINWORD", "POWERPNT"};
        const QString begin = kind == 0 ? QStringLiteral(
R"(if (Get-Process EXCEL -ErrorAction SilentlyContinue) { Write-Output 'BUSY'; exit 0 }
$x = New-Object -ComObject Excel.Application; $mine = (Get-Process EXCEL | Select-Object -First 1).Id; $x.Visible = $true; $x.IgnoreRemoteRequests = $true; $x.DisplayAlerts = $false
$b = $x.Workbooks.Add(); $s = $b.Worksheets.Item(1); $s.Name = 'Data'
$rows = @(@('Name','City','Amount','Text'), @('Iris Cole','Bristol',120.5,' a  b@x.org '), @('Tom Vega','York',-30,'12'), @('Tom Vega','York',-30,'12'), @('Aya Sato','Leeds',0,'Crème (old)'), @('','',$null,$null), @('Ben Osei','Bath',310,'one;two;three'), @('Nora Lind','York',77.25,'2026-03-01'))
for ($i = 0; $i -lt $rows.Count; $i++) { for ($k = 0; $k -lt 4; $k++) { if ($rows[$i][$k] -ne $null) { $s.Cells.Item($i + 1, $k + 1).Value2 = $rows[$i][$k] } } }
$s.Range('E1').Value2 = 'Twice'; foreach ($i in 2..8) { $s.Range("E$i").Formula = "=C$i*2" }; $s.Range('F2').Formula = '=1/0'; [void]$s.Range('A2').AddComment('note'); [void]$s.Hyperlinks.Add($s.Range('D4'), 'https://example.com/')
$t = $b.Worksheets.Add([Type]::Missing, $s); $t.Name = 'Second'; $t.Range('A1').Value2 = 'Title'; $t.Range('A2').Value2 = 5; $t.Range('C1:D1').Merge(); $u = $b.Worksheets.Add([Type]::Missing, $t); $u.Name = 'Empty'
$c = $s.ChartObjects().Add(300, 10, 200, 150); $c.Chart.SetSourceData($s.Range('A1:C4'))
[void]$s.Activate(); $b.SaveAs('%1\Book.xlsx', 51); [void]$s.Range('A1:E8').Select()
while (-not (Test-Path '%1\stop')) { Start-Sleep -Milliseconds 200 }
try { foreach ($w in @($x.Workbooks)) { $w.Close($false) } } catch {}; $x.Quit()
Start-Sleep 2; Stop-Process -Id $mine -Force -ErrorAction SilentlyContinue)") : kind == 1 ? QStringLiteral(
R"(if (Get-Process WINWORD -ErrorAction SilentlyContinue) { Write-Output 'BUSY'; exit 0 }
$x = New-Object -ComObject Word.Application; $mine = (Get-Process WINWORD | Select-Object -First 1).Id; $x.Visible = $true; $x.DisplayAlerts = 0
$b = $x.Documents.Add(); $b.Content.Text = "Heading one`rThe  first text is about the weather and goes on and on and on until nobody knows any more what the sentence was about in the first place, or why.`r`r5 km and 3 kg.`rHeading two`rAnother text with a link.`r"
$b.Paragraphs.Item(1).Style = -2; $b.Paragraphs.Item(5).Style = -2
[void]$b.Tables.Add($b.Range($b.Content.End - 1), 2, 2); [void]$b.Comments.Add($b.Paragraphs.Item(2).Range, 'why?'); [void]$b.Hyperlinks.Add($b.Paragraphs.Item(6).Range, 'https://example.com/')
$b.TrackRevisions = $true; $b.Paragraphs.Item(4).Range.InsertAfter('More.'); $b.TrackRevisions = $false
$b.SaveAs([ref]'%1\Doc.docx', [ref]16)
while (-not (Test-Path '%1\stop')) { Start-Sleep -Milliseconds 200 }
try { foreach ($w in @($x.Documents)) { if ($w.Path -like '%1*' -or -not $w.Path) { $w.Close([ref]0) } } } catch {}
if ($x.Documents.Count -eq 0) { $x.Quit([ref]0); Start-Sleep 2; Stop-Process -Id $mine -Force -ErrorAction SilentlyContinue })") : QStringLiteral(
R"(if (Get-Process POWERPNT -ErrorAction SilentlyContinue) { Write-Output 'BUSY'; exit 0 }
$x = New-Object -ComObject PowerPoint.Application; $mine = (Get-Process POWERPNT | Select-Object -First 1).Id; $x.Visible = -1
$b = $x.Presentations.Add(); foreach ($i in 1..3) { $s = $b.Slides.Add($i, 2); $s.Shapes.Title.TextFrame.TextRange.Text = "Slide $i"; $s.Shapes.Item(2).TextFrame.TextRange.Text = 'some small text'; $s.Shapes.Item(2).TextFrame.TextRange.Font.Size = 9; $s.NotesPage.Shapes.Placeholders.Item(2).TextFrame.TextRange.Text = "note $i"; [void]$s.TimeLine.MainSequence.AddEffect($s.Shapes.Item(2), 10) }
$b.Slides.Item(2).SlideShowTransition.Hidden = -1
$b.SaveAs('%1\Show.pptx')
while (-not (Test-Path '%1\stop')) { Start-Sleep -Milliseconds 200 }
try { $b.Saved = -1; $b.Close() } catch {}; if ($x.Presentations.Count -eq 0) { $x.Quit(); Start-Sleep 2; Stop-Process -Id $mine -Force -ErrorAction SilentlyContinue })");
        QFile ps(d + QStringLiteral("\\begin.ps1"));
        QVERIFY(ps.open(QIODevice::WriteOnly));
        ps.write("\xEF\xBB\xBF" + begin.arg(d).toUtf8());
        ps.close();
        QProcess host;
        host.start(QStringLiteral("powershell.exe"), {QStringLiteral("-NoProfile"), QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"), QStringLiteral("-File"), ps.fileName()});
        const QString made = d + QString::fromLatin1(kind == 0 ? "\\Book.xlsx" : kind == 1 ? "\\Doc.docx" : "\\Show.pptx");
        QByteArray said;
        for (int i = 0; i < 900 && !QFile::exists(made) && host.state() != QProcess::NotRunning; ++i) QTest::qWait(50);
        said += host.readAll();
        if (said.contains("BUSY")) QSKIP(exes[kind]);
        QVERIFY2(QFile::exists(made), said + host.readAllStandardError());
        QTest::qWait(400);
        Q_UNUSED(progs)
        QJsonObject with;
        for (const Param &p : r.params)
            if (p.type == PT::File) with[p.id] = at("words.csv");
        Macro m = readyMacro(r, with);
        m.id = newId();
        m.name = r.name;
        for (Action &a : m.actions)
            if (a.type == QLatin1String("sc.run")) a.p["src"] = a.p["src"].toString().replace(QLatin1String("(Get-Clipboard -Raw)"), QLatin1String("\"Title`nPoint one`nPoint two\""));
        lib->macros.append(m);
        eng->rebuild();
        QSignalSpy spy(eng, &Engine::runEnded);
        QString shown;
        connect(eng, &Engine::showRequested, this, [&](const QJsonObject &o) {
            if (o.value("kind").toString() == QLatin1String("osd")) shown = o.value("text").toString();
        }, Qt::QueuedConnection);
        eng->startMacro(m.id, {});
        for (int i = 0; i < 4000 && spy.isEmpty(); ++i) QTest::qWait(10);
        const bool timeout = spy.isEmpty();
        if (timeout) {
            eng->stopAll();
            QTest::qWait(500);
        }
        QString all;
        for (const LogLine &l : eng->logLines()) all += l.level + QStringLiteral(": ") + l.text + QLatin1Char('\n');
        QFile stop(d + QStringLiteral("\\stop"));
        QVERIFY(stop.open(QIODevice::WriteOnly));
        stop.close();
        host.waitForFinished(30000);
        for (int i = 0; i < 100; ++i) {  // until it's really gone
            QProcess t;
            t.start(QStringLiteral("tasklist"), {QStringLiteral("/FI"), QStringLiteral("IMAGENAME eq %1.EXE").arg(QLatin1String(exes[kind])), QStringLiteral("/NH")});
            t.waitForFinished();
            if (!t.readAll().contains(exes[kind])) break;
            QTest::qWait(100);
        }
        QVERIFY2(!timeout, qPrintable(all));
        QVERIFY2(spy[0][2].toString().isEmpty(), qPrintable(spy[0][2].toString() + QLatin1Char('\n') + all));
        QVERIFY2(!all.contains(QLatin1String("error: ")), qPrintable(all));
        QTest::qWait(30);
        qInfo("%s: %s", qPrintable(r.name), qPrintable(shown));
    }

    // what every action needs: a name, a category, a summary, and that it can be set up and written down
    void everyDef() {
        QSet<QString> ids;
        for (const Registry *r : {&actionDefs(), &conditionDefs(), &triggerDefs()}) {
            ids.clear();
            for (const Def &d : r->all()) {
                QVERIFY2(!ids.contains(d.id), qPrintable(d.id));
                ids.insert(d.id);
                QVERIFY2(!d.name.isEmpty() && d.summary, qPrintable(d.id));
                QVERIFY2(!r->summary(d.id, r->defaults(d.id), lib).isEmpty() || d.block != Block::None, qPrintable(d.id));
                for (const Param &p : d.params)
                    for (const QString &c : p.showIf.split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
                        const QString id = c.section(QLatin1Char('='), 0, 0).remove(QLatin1Char('!'));
                        bool ok = false;
                        for (const Param &q : d.params) ok |= q.id == id;
                        QVERIFY2(ok, qPrintable(d.id + QLatin1Char(' ') + p.id));
                    }
            }
        }
    }

private:
    struct CoThing {
        CoThing() { CoInitializeEx(nullptr, 2); }
        ~CoThing() { CoUninitialize(); }
        static long __stdcall CoInitializeEx(void *, unsigned long);
        static void __stdcall CoUninitialize();
    };
};

#include <qt_windows.h>
#include <objbase.h>
long __stdcall AutoTests::CoThing::CoInitializeEx(void *, unsigned long) { return ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); }
void __stdcall AutoTests::CoThing::CoUninitialize() { ::CoUninitialize(); }

int main(int argc, char **argv) {
    qputenv("EG_SILENT", "1");  // nothing is said aloud, the loudness stays
    QGuiApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    AutoTests t;
    return QTest::qExec(&t, argc, argv);
}
#include "auto.moc"
