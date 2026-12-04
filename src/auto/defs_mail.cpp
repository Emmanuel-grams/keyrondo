// Mail: Outlook (the one that's installed, with its own accounts), and any mail server.
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

#include "auto/autodefs.h"
#include "auto/com.h"
#include "auto/exprlib.h"
#include "auto/imap.h"
#include "auto/smtp.h"
#include "auto/store.h"

using namespace P;

namespace {
Exec guarded(const std::function<void(Run &, const Action &)> &f) {
    return [f](Run &run, const Action &a) {
        Com::guard([&] {
            Com::ensure(run);
            f(run, a);
        });
    };
}

struct Outlook : Resource {
    Com::Obj app;
};

Com::Obj outlook(Run &run) {
    if (auto o = run.resource<Outlook>(QStringLiteral("outlook"))) return o->app;
    auto o = std::make_shared<Outlook>();
    // there is only ever one Outlook; it stays as it was
    o->app = Com::Obj::running("Outlook.Application");
    if (!o->app) o->app = Com::Obj::create("Outlook.Application");
    run.keep(QStringLiteral("outlook"), o);
    return o->app;
}

// "Inbox", "Inbox/Invoices", "name@company.com/Archive"
Com::Obj folder(const Com::Obj &app, const QString &path, int standard = 6) {
    const Com::Obj ns = app.obj("GetNamespace", {"MAPI"});
    QStringList parts = QString(path).replace(QLatin1Char('\\'), QLatin1Char('/')).split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (parts.isEmpty()) return ns.obj("GetDefaultFolder", {standard});
    static const QHash<QString, int> known = {{"inbox", 6}, {"sent", 5}, {"sent items", 5}, {"drafts", 16}, {"deleted", 3}, {"deleted items", 3}, {"outbox", 4}, {"junk", 23}, {"calendar", 9}, {"tasks", 13}, {"contacts", 10}};
    Com::Obj f;
    QString first = parts[0].trimmed().toLower();
    if (known.contains(first)) {
        f = ns.obj("GetDefaultFolder", {known.value(first)});
        parts.removeFirst();
    } else {
        for (const Com::Obj &s : ns.obj("Folders").all())
            if (s.str("Name").compare(parts[0].trimmed(), Qt::CaseInsensitive) == 0) {
                f = s;
                parts.removeFirst();
                break;
            }
        if (!f) f = ns.obj("GetDefaultFolder", {standard});  // below the inbox, or beside it
    }
    const auto child = [](const Com::Obj &of, const QString &name) {
        for (const Com::Obj &s : of.obj("Folders").all())
            if (s.str("Name").compare(name, Qt::CaseInsensitive) == 0) return s;
        return Com::Obj();
    };
    for (int i = 0; i < parts.size(); ++i) {
        Com::Obj c = child(f, parts[i].trimmed());
        if (!c && i == 0) c = child(f.obj("Parent"), parts[i].trimmed());
        if (!c) throw RunError{QStringLiteral("Outlook has no folder “%1”").arg(path)};
        f = c;
    }
    return f;
}

Com::Obj item(Run &run, J p) {
    const QVariant v = A::value(run, p, "mail");
    QString id = v.typeId() == QMetaType::QVariantMap ? QString() : Expr::toStr(v);
    const QVariantMap row = v.toMap();
    for (auto i = row.begin(); i != row.end(); ++i)
        if (i.key().compare(QLatin1String("id"), Qt::CaseInsensitive) == 0) id = Expr::toStr(i.value());
    if (id.trimmed().isEmpty()) throw RunError{QStringLiteral("which mail? It takes a row of “Read mails”, or its Id")};
    return outlook(run).obj("GetNamespace", {"MAPI"}).obj("GetItemFromID", {id.trimmed()});
}

QString sender(const Com::Obj &m) {
    // inside a company the address is a path of the directory: the real one is asked for
    try {
        if (m.str("SenderEmailType") == QLatin1String("EX")) {
            const Com::Obj u = m.obj("Sender").obj("GetExchangeUser");
            if (u) return u.str("PrimarySmtpAddress");
        }
        return m.str("SenderEmailAddress");
    } catch (const Com::Error &) {
        return {};
    }
}

QVariantMap mailRow(const Com::Obj &m, bool body) {
    QStringList files;
    const Com::Obj at = m.obj("Attachments");
    for (const Com::Obj &x : at.all())
        try {
            if (x.num("Type") != 6) files << x.str("FileName");
        } catch (const Com::Error &) {
        }
    return {{QStringLiteral("Id"), m.str("EntryID")}, {QStringLiteral("From"), m.str("SenderName")}, {QStringLiteral("Address"), sender(m)}, {QStringLiteral("To"), m.str("To")}, {QStringLiteral("Subject"), m.str("Subject")}, {QStringLiteral("Received"), m.get("ReceivedTime")}, {QStringLiteral("Unread"), m.get("UnRead")}, {QStringLiteral("Files"), files.join(QStringLiteral("; "))}, {QStringLiteral("Categories"), m.str("Categories")}, {QStringLiteral("Body"), body ? m.str("Body").replace(QLatin1String("\r\n"), QLatin1String("\n")) : QString()}};
}

const QStringList MAIL{QStringLiteral("Id"), QStringLiteral("From"), QStringLiteral("Address"), QStringLiteral("To"), QStringLiteral("Subject"), QStringLiteral("Received"), QStringLiteral("Unread"), QStringLiteral("Files"), QStringLiteral("Categories"), QStringLiteral("Body")};

QStringList files(Run &run, J p, const char *k = "files") {
    QStringList l;
    const QString raw = run.raw(p, k).trimmed();
    if (raw.isEmpty()) return l;
    // one per line, or a list by its name
    QVariant v;
    static const QRegularExpression name(QStringLiteral("^[\\p{L}_][\\w.\\[\\]'\"]*$"));
    if (name.match(raw).hasMatch() && !raw.contains(QLatin1String(".."))) {
        try {
            v = Expr::eval(raw, run);
        } catch (const Expr::Error &) {
        }
    }
    if (v.typeId() == QMetaType::QVariantList)
        for (const QVariant &x : v.toList()) l << Expr::toStr(x);
    else l = (v.isValid() ? Expr::toStr(v) : run.text(p, k)).split(QRegularExpression(QStringLiteral("[\\n;]+")), Qt::SkipEmptyParts);
    for (QString &f : l) {
        f = QDir::toNativeSeparators(f.trimmed().remove(QLatin1Char('"')));
        if (!QFileInfo::exists(f)) throw RunError{QStringLiteral("the attachment %1 isn't there").arg(f)};
    }
    return l;
}

void write(Run &run, J p, const Com::Obj &m, bool reply) {
    const QString body = run.text(p, "body");
    const bool html = run.flag(p, "html") || body.contains(QRegularExpression(QStringLiteral("<(table|p|br|div|b|html|h\\d)[ >/]"), QRegularExpression::CaseInsensitiveOption));
    if (html) m.put("HTMLBody", reply ? body + m.str("HTMLBody") : body);
    else if (reply) m.put("Body", body + QStringLiteral("\r\n\r\n") + m.str("Body"));
    else m.put("Body", body);
    for (const QString &f : files(run, p)) m.obj("Attachments").call("Add", {f});
}

// Shown, so that a person sends it; kept as a draft; or sent.
void deliver(Run &run, J p, const Com::Obj &m) {
    const QString how = run.raw(p, "how");
    if (how == QLatin1String("send")) {
        if (!m.obj("Recipients").call("ResolveAll").toBool()) {
            m.call("Save");
            throw RunError{QStringLiteral("Outlook doesn't know one of the addresses. The mail is in Drafts")};
        }
        m.call("Send");
    } else if (how == QLatin1String("draft")) m.call("Save");
    else m.call("Display", {false});
}

// Outlook's way of writing a date in a filter
QString when(const QDateTime &d) { return QLocale().toString(d.date(), QLocale::ShortFormat) + QLatin1Char(' ') + d.toString(QStringLiteral("hh:mm")); }

// ---- any mail server (IMAP)
void login(Imap::Server *s) {
    if (s->entry.trimmed().isEmpty()) throw RunError{QStringLiteral("choose the password for %1 (Data page, Passwords)").arg(s->host)};
    Vault::Entry x;
    if (!Vault::get(s->entry, &x)) throw RunError{QStringLiteral("there's no password “%1” (Data page, Passwords)").arg(s->entry)};
    if (x.user.trimmed().isEmpty()) throw RunError{QStringLiteral("the password “%1” has no user name: the mail server needs that too, mostly the mail address").arg(s->entry)};
    s->user = x.user.trimmed();
    s->secret = x.secret;
}

Imap::Server serverOf(Run &run, J p) {
    Imap::Server s;
    s.host = run.text(p, "host").trimmed();
    s.port = qBound(1, run.integer(p, "port", 993), 65535);
    s.security = run.raw(p, "security").isEmpty() ? QStringLiteral("tls") : run.raw(p, "security");
    s.entry = run.raw(p, "entry");
    login(&s);
    return s;
}

// one login a run, for each server and user
struct ImapLink : Resource {
    std::unique_ptr<Imap::Session> s;
};
Imap::Session &session(Run &run, const Imap::Server &sv) {
    const QString key = QStringLiteral("imap:%1:%2:%3").arg(sv.host.toLower()).arg(sv.port).arg(sv.user.toLower());
    if (auto r = run.resource<ImapLink>(key)) return *r->s;
    auto r = std::make_shared<ImapLink>();
    r->s = std::make_unique<Imap::Session>([&run] { return !run.stopped(); });
    const QString e = r->s->open(sv);
    run.check();
    if (!e.isEmpty()) throw RunError{e};
    run.keep(key, r);
    return *r->s;
}

// a row of "Read mails from a mail server", or its Id: where the mail is
Imap::Where whereOf(Run &run, J p) {
    const QVariant v = A::value(run, p, "mail");
    QString id = v.typeId() == QMetaType::QVariantMap ? QString() : Expr::toStr(v);
    const QVariantMap row = v.toMap();
    for (auto i = row.begin(); i != row.end(); ++i)
        if (i.key().compare(QLatin1String("id"), Qt::CaseInsensitive) == 0) id = Expr::toStr(i.value());
    Imap::Where w;
    if (!Imap::parseId(id, &w)) throw RunError{QStringLiteral("which mail? It takes a row of “Read mails from a mail server”, or its Id")};
    login(&w.server);
    return w;
}

// the mail itself, in its folder, as it is now
Imap::Mail opened(Run &run, Imap::Session &s, const Imap::Where &w, bool write) {
    if (const QString e = s.select(w.folder, write); !e.isEmpty()) throw RunError{e};
    if (w.validity && s.validity() && w.validity != s.validity()) throw RunError{QStringLiteral("the folder “%1” was made anew on the server: read the mails again").arg(w.folder)};
    QVector<Imap::Mail> ms;
    if (const QString e = s.fetch({w.uid}, false, &ms); !e.isEmpty()) throw RunError{e};
    run.check();
    if (ms.isEmpty()) throw RunError{QStringLiteral("the mail isn't in “%1” any more").arg(w.folder)};
    return ms.first();
}
}  // namespace

Params A::imapServer() {
    return {text("host", "Server", "imap.example.com").hint("imap.gmail.com, imap.mail.yahoo.com, imap.gmx.net…"), num("port", "Port", 993).range(1, 65535),
            choice("security", "Encryption", {{"tls", "TLS (993)"}, {"starttls", "STARTTLS (143)"}, {"none", "None (only on this PC)"}}), of(PT::VaultRef, "entry", "Password").hint("The user name (mostly the mail address) and password, from the vault")};
}

void D::mailActions(Registry &r) {
    Adder add(r, "Outlook", "mail");
    const Param mail = of(PT::Expr, "mail", "Mail", QStringLiteral("mail")).hint("A row of “Read mails”, such as mail in a loop, or its Id"), attach = lines("files", "Attachments").hint("One file per line, or the name of a list");
    const Param how = choice("how", "Then", {{"show", "Show it, to be sent by hand"}, {"draft", "Keep it in Drafts"}, {"send", "Send it"}});
    const Param body = lines("body", "Text", "Hello {name},\n\n"), html = check("html", "The text is HTML").hint("{htmltable(data)} puts a table in");

    add("ol.send", "Write a mail", {text("to", "To"), text("cc", "Cc"), text("bcc", "Bcc"), text("subject", "Subject"), body, html, attach, text("account", "From the account").hint("Empty: the standard one"), how}, [](J p, LibP) { return QStringLiteral("Mail to %1: %2").arg(D::str(p, "to"), D::txt(p, "subject")); },
        guarded([](Run &run, const Action &a) {
            const Com::Obj app = outlook(run), m = app.obj("CreateItem", {0});
            m.put("To", run.text(a.p, "to"));
            m.put("CC", run.text(a.p, "cc"));
            m.put("BCC", run.text(a.p, "bcc"));
            m.put("Subject", run.text(a.p, "subject"));
            if (const QString acc = run.text(a.p, "account").trimmed(); !acc.isEmpty()) {
                bool found = false;
                for (const Com::Obj &x : app.obj("Session").obj("Accounts").all())
                    if (x.str("SmtpAddress").compare(acc, Qt::CaseInsensitive) == 0 || x.str("DisplayName").compare(acc, Qt::CaseInsensitive) == 0) {
                        m.put("SendUsingAccount", Com::Val(x));
                        found = true;
                        break;
                    }
                if (!found) throw RunError{QStringLiteral("Outlook has no account “%1”").arg(acc)};
            }
            write(run, a.p, m, false);
            deliver(run, a.p, m);
        }),
        "With Outlook's own accounts. Nothing is sent by itself unless you choose so");
    add("ol.read", "Read mails", {text("folder", "Folder", "Inbox").hint("Inbox/Invoices, or account/folder"), check("unread", "Only unread ones", true), text("from", "From contains"), text("subject", "Subject contains"), text("text", "Text contains"), check("attach", "Only with attachments"), num("days", "Of the last", 7).sfx("days").hint("0: all"), num("max", "At most", 50).range(1, 10000), check("body", "With their text", true), check("mark", "Mark them as read"), A::var("Store them in", "mails")}, [](J p, LibP) { return QStringLiteral("%1 = mails in %2").arg(D::str(p, "var"), D::str(p, "folder")); },
        guarded([](Run &run, const Action &a) {
            const Com::Obj f = folder(outlook(run), run.text(a.p, "folder"));
            Com::Obj items = f.obj("Items");
            QStringList cond;
            if (run.flag(a.p, "unread")) cond << QStringLiteral("[Unread] = True");
            if (const double d = run.num(a.p, "days"); d > 0) cond << QStringLiteral("[ReceivedTime] >= '%1'").arg(when(QDateTime::currentDateTime().addSecs(-qint64(d * 86400))));
            if (!cond.isEmpty()) items = items.obj("Restrict", {cond.join(QStringLiteral(" And "))});
            items.call("Sort", {"[ReceivedTime]", true});
            const QString from = run.text(a.p, "from").trimmed(), sub = run.text(a.p, "subject").trimmed(), txt = run.text(a.p, "text").trimmed();
            const int most = qBound(1, run.integer(a.p, "max", 50), 10000), n = int(items.num("Count"));
            Table t;
            t.cols = MAIL;
            QVector<Com::Obj> marked;
            for (int i = 1; i <= n && t.rows.size() < most; ++i) {
                run.check();
                const Com::Obj m = items.obj("Item", {i});
                try {
                    if (m.num("Class") != 43) continue;  // invitations, reports
                    if (!sub.isEmpty() && !m.str("Subject").contains(sub, Qt::CaseInsensitive)) continue;
                    if (!from.isEmpty() && !m.str("SenderName").contains(from, Qt::CaseInsensitive) && !sender(m).contains(from, Qt::CaseInsensitive)) continue;
                    if (!txt.isEmpty() && !m.str("Body").contains(txt, Qt::CaseInsensitive)) continue;
                    const QVariantMap row = mailRow(m, run.flag(a.p, "body"));
                    if (run.flag(a.p, "attach") && row.value(QStringLiteral("Files")).toString().isEmpty()) continue;
                    QVariantList x;
                    for (const QString &c : MAIL) x << row.value(c);
                    t.rows.append(x);
                    if (run.flag(a.p, "mark")) marked.append(m);
                } catch (const Com::Error &) {
                }
            }
            for (const Com::Obj &m : marked) {
                m.put("UnRead", false);
                m.call("Save");
            }
            A::store(run, a.p, "var", t.toVariant());
        }),
        "As a table: Id, From, Address, To, Subject, Received, Unread, Files, Categories, Body");
    add("ol.files", "Save attachments", {mail, of(PT::Folder, "folder", "Into"), text("filter", "Only", "*.pdf;*.xlsx").hint("Empty: all. Pictures in a signature are left out"), text("name", "Named", "{name}").hint("{name}: as it's called. {date}, {from}"), choice("if", "If there is one already", {{"number", "Add a number"}, {"skip", "Leave it"}, {"over", "Replace it"}}), A::var("Store the files in", "files")}, [](J p, LibP) { return QStringLiteral("%1 = attachments → %2").arg(D::str(p, "var"), D::file(p, "folder")); },
        guarded([](Run &run, const Action &a) {
            const Com::Obj m = item(run, a.p);
            const QString dir = A::path(run, a.p, "folder");
            QDir().mkpath(dir);
            const QStringList pats = run.text(a.p, "filter").split(QRegularExpression(QStringLiteral("[;,\\s]+")), Qt::SkipEmptyParts);
            QVariantList saved;
            for (const Com::Obj &x : m.obj("Attachments").all()) {
                if (x.num("Type") == 6) continue;
                const QString name = x.str("FileName");
                bool ok = pats.isEmpty();
                for (const QString &pt : pats) ok |= QRegularExpression(QRegularExpression::wildcardToRegularExpression(pt), QRegularExpression::CaseInsensitiveOption).match(name).hasMatch();
                // what a text shows in itself isn't a document
                if (pats.isEmpty() && name.contains(QRegularExpression(QStringLiteral("^image\\d{3}\\.(png|jpg|gif)$"), QRegularExpression::CaseInsensitiveOption))) continue;
                if (!ok) continue;
                QString pat = run.raw(a.p, "name");
                if (pat.trimmed().isEmpty()) pat = QStringLiteral("{name}");
                run.setVar(QStringLiteral("name"), QFileInfo(name).completeBaseName());
                run.setVar(QStringLiteral("date"), m.get("ReceivedTime").toDateTime().toString(QStringLiteral("yyyy-MM-dd")));
                run.setVar(QStringLiteral("from"), m.str("SenderName"));
                const QString base = ExprLib::safeName(Expr::interpolate(pat, run)), ext = QFileInfo(name).suffix();
                const auto full = [&](const QString &b) { return QDir::toNativeSeparators(dir + QLatin1Char('/') + b + (ext.isEmpty() ? QString() : QLatin1Char('.') + ext)); };
                QString f = full(base);
                const QString how2 = run.raw(a.p, "if");
                if (QFileInfo::exists(f) && how2 == QLatin1String("skip")) {
                    saved << f;
                    continue;
                }
                for (int k = 2; QFileInfo::exists(f) && how2 != QLatin1String("over"); ++k) f = full(QStringLiteral("%1 (%2)").arg(base).arg(k));
                x.call("SaveAsFile", {f});
                saved << f;
            }
            A::store(run, a.p, "var", saved);
        }));
    add("ol.reply", "Answer or forward a mail", {mail, choice("do", "Do", {{"reply", "Answer"}, {"all", "Answer everyone"}, {"forward", "Forward"}}), text("to", "To").when("do=forward"), body, html, attach, how}, [](J p, LibP) { return QStringLiteral("%1 %2").arg(D::pick(actionDefs(), "ol.reply", p, "do"), D::str(p, "mail")); },
        guarded([](Run &run, const Action &a) {
            const Com::Obj m = item(run, a.p), x = m.obj(A::lit(a.p, "do", "forward") ? "Forward" : A::lit(a.p, "do", "all") ? "ReplyAll" : "Reply");
            if (A::lit(a.p, "do", "forward")) x.put("To", run.text(a.p, "to"));
            write(run, a.p, x, true);
            deliver(run, a.p, x);
        }));
    add("ol.change", "Move or mark a mail", {mail, choice("do", "Do", {{"read", "Mark as read"}, {"unread", "Mark as unread"}, {"move", "Move it"}, {"copy", "Copy it"}, {"flag", "Flag it"}, {"category", "Give it a category"}, {"delete", "Delete it (Deleted Items)"}}), text("folder", "Folder", "Inbox/Done").when("do=move|copy"), text("category", "Category").when("do=category")}, [](J p, LibP) { return QStringLiteral("%1: %2").arg(D::str(p, "mail"), D::pick(actionDefs(), "ol.change", p, "do").toLower()); },
        guarded([](Run &run, const Action &a) {
            const Com::Obj m = item(run, a.p);
            const QString k = run.raw(a.p, "do");
            if (k == QLatin1String("read") || k == QLatin1String("unread")) m.put("UnRead", k == QLatin1String("unread"));
            else if (k == QLatin1String("move")) return void(m.obj("Move", {Com::Val(folder(outlook(run), run.text(a.p, "folder")))}));
            else if (k == QLatin1String("copy")) return void(m.obj("Copy").obj("Move", {Com::Val(folder(outlook(run), run.text(a.p, "folder")))}));
            else if (k == QLatin1String("delete")) return void(m.call("Delete"));
            else if (k == QLatin1String("flag")) m.call("MarkAsTask", {0});
            else {
                const QString c = m.str("Categories"), n = run.text(a.p, "category").trimmed();
                m.put("Categories", c.isEmpty() ? n : c + QStringLiteral(", ") + n);
            }
            m.call("Save");
        }));
    add("ol.save", "Save a mail as a file", {mail, of(PT::SaveFile, "file", "File", QStringLiteral("mail.msg")).hint(".msg, .txt, .html")}, [](J p, LibP) { return QStringLiteral("%1 → %2").arg(D::str(p, "mail"), D::file(p, "file")); },
        guarded([](Run &run, const Action &a) {
            const Com::Obj m = item(run, a.p);
            const QString f = A::path(run, a.p, "file"), e = QFileInfo(f).suffix().toLower();
            A::makeFolderFor(f);
            m.call("SaveAs", {f, e == QLatin1String("txt") ? 0 : e == QLatin1String("html") || e == QLatin1String("htm") ? 5 : 3});
        }));
    add("ol.event", "Put into the calendar", {text("subject", "What"), text("start", "Begins", "{now('yyyy-MM-dd HH:mm')}").hint("2026-05-03 14:00"), num("mins", "Takes", 60).sfx("min"), check("all", "All day"), text("place", "Where"), lines("body", "Text"), num("remind", "Remind", 15).sfx("min before").hint("-1: not"), text("invite", "Invite").hint("Addresses. Then it is shown, to be sent by hand, unless you choose to send it"), how}, [](J p, LibP) { return QStringLiteral("Calendar: %1 at %2").arg(D::txt(p, "subject"), D::str(p, "start")); },
        guarded([](Run &run, const Action &a) {
            bool ok = false;
            const QString s = run.text(a.p, "start");
            const QDateTime at = Dates::parse(s, &ok);
            if (!ok) throw RunError{QStringLiteral("“%1” isn't a date").arg(s)};
            const Com::Obj m = outlook(run).obj("CreateItem", {1});
            m.put("Subject", run.text(a.p, "subject"));
            m.put("Start", QVariant(at));
            if (run.flag(a.p, "all")) m.put("AllDayEvent", true);
            else m.put("Duration", int(run.num(a.p, "mins", 60)));
            m.put("Location", run.text(a.p, "place"));
            m.put("Body", run.text(a.p, "body"));
            const int rem = run.integer(a.p, "remind", 15);
            m.put("ReminderSet", rem >= 0);
            if (rem >= 0) m.put("ReminderMinutesBeforeStart", rem);
            const QStringList inv = Smtp::addresses(run.text(a.p, "invite"));
            if (!inv.isEmpty()) {
                m.put("MeetingStatus", 1);
                for (const QString &x : inv) m.obj("Recipients").obj("Add", {x});
                deliver(run, a.p, m);
            } else if (A::lit(a.p, "how", "show")) m.call("Display", {false});
            else m.call("Save");
        }));
    add("ol.calendar", "Read the calendar", {text("from", "From", "{now('yyyy-MM-dd')}"), num("days", "Days", 7).range(1, 400), text("text", "Contains"), A::var("Store it in", "events")}, [](J p, LibP) { return QStringLiteral("%1 = calendar from %2").arg(D::str(p, "var"), D::str(p, "from")); },
        guarded([](Run &run, const Action &a) {
            bool ok = false;
            QDateTime d = Dates::parse(run.text(a.p, "from"), &ok);
            if (!ok) d = QDate::currentDate().startOfDay();
            const Com::Obj items = folder(outlook(run), {}, 9).obj("Items");
            items.call("Sort", {"[Start]"});
            items.put("IncludeRecurrences", true);
            const Com::Obj some = items.obj("Restrict", {QStringLiteral("[End] > '%1' And [Start] < '%2'").arg(when(d), when(d.addDays(qMax(1, run.integer(a.p, "days", 7)))))});
            Table t;
            t.cols = {QStringLiteral("Subject"), QStringLiteral("Start"), QStringLiteral("End"), QStringLiteral("Where"), QStringLiteral("AllDay"), QStringLiteral("Organizer"), QStringLiteral("Body"), QStringLiteral("Id")};
            const QString txt = run.text(a.p, "text").trimmed();
            // with repeats there's no count: one after the other
            Com::Obj e = some.obj("GetFirst");
            while (e && t.rows.size() < 2000) {
                run.check();
                if (txt.isEmpty() || e.str("Subject").contains(txt, Qt::CaseInsensitive)) t.rows.append({e.str("Subject"), e.get("Start"), e.get("End"), e.str("Location"), e.get("AllDayEvent"), e.str("Organizer"), e.str("Body"), e.str("EntryID")});
                e = some.obj("GetNext");
            }
            A::store(run, a.p, "var", t.toVariant());
        }));
    add("ol.task", "Add a task", {text("subject", "What"), text("due", "Due"), lines("body", "Text"), choice("prio", "Importance", {{"1", "Normal"}, {"2", "High"}, {"0", "Low"}})}, [](J p, LibP) { return QStringLiteral("Task: %1").arg(D::txt(p, "subject")); },
        guarded([](Run &run, const Action &a) {
            const Com::Obj m = outlook(run).obj("CreateItem", {3});
            m.put("Subject", run.text(a.p, "subject"));
            if (const QString s = run.text(a.p, "due").trimmed(); !s.isEmpty()) {
                bool ok = false;
                const QDateTime d = Dates::parse(s, &ok);
                if (!ok) throw RunError{QStringLiteral("“%1” isn't a date").arg(s)};
                m.put("DueDate", QVariant(d));
            }
            m.put("Body", run.text(a.p, "body"));
            m.put("Importance", run.raw(a.p, "prio").toInt());
            m.call("Save");
        }));
    add("ol.contacts", "Read the contacts", {text("text", "Contains"), A::var("Store them in", "contacts")}, [](J p, LibP) { return QStringLiteral("%1 = contacts").arg(D::str(p, "var")); },
        guarded([](Run &run, const Action &a) {
            Table t;
            t.cols = {QStringLiteral("Name"), QStringLiteral("Email"), QStringLiteral("Company"), QStringLiteral("Phone"), QStringLiteral("Mobile"), QStringLiteral("City")};
            const QString txt = run.text(a.p, "text").trimmed();
            for (const Com::Obj &c : folder(outlook(run), {}, 10).obj("Items").all()) {
                run.check();
                if (c.num("Class") != 40) continue;
                const QVariantList x{c.str("FullName"), c.str("Email1Address"), c.str("CompanyName"), c.str("BusinessTelephoneNumber"), c.str("MobileTelephoneNumber"), c.str("BusinessAddressCity")};
                bool ok = txt.isEmpty();
                for (const QVariant &v : x) ok |= v.toString().contains(txt, Qt::CaseInsensitive);
                if (ok) t.rows.append(x);
            }
            A::store(run, a.p, "var", t.toVariant());
        }));

    Adder any(r, "Mail server", "mail");
    any("sm.send", "Send a mail without Outlook", {text("host", "Server", "smtp.example.com"), num("port", "Port", 587).range(1, 65535), choice("security", "Encryption", {{"starttls", "STARTTLS (587)"}, {"tls", "TLS (465)"}, {"none", "None (only inside a network)"}}), of(PT::VaultRef, "entry", "Password").hint("Empty: without one"), text("from", "From"), text("to", "To"), text("cc", "Cc"), text("bcc", "Bcc"), text("subject", "Subject"), body, html, attach}, [](J p, LibP) { return QStringLiteral("Mail to %1: %2").arg(D::str(p, "to"), D::txt(p, "subject")); },
        [](Run &run, const Action &a) {
            Smtp::Server s;
            s.host = run.text(a.p, "host").trimmed();
            s.port = qBound(1, run.integer(a.p, "port", 587), 65535);
            s.security = run.raw(a.p, "security");
            if (const QString e = run.raw(a.p, "entry"); !e.isEmpty()) {
                Vault::Entry x;
                if (!Vault::get(e, &x)) throw RunError{QStringLiteral("there's no password “%1” (Data page, Passwords)").arg(e)};
                s.user = x.user;
                s.secret = x.secret;
            }
            Smtp::Mail m;
            m.from = run.text(a.p, "from").trimmed();
            if (m.from.isEmpty()) m.from = s.user;
            m.to = Smtp::addresses(run.text(a.p, "to"));
            m.cc = Smtp::addresses(run.text(a.p, "cc"));
            m.bcc = Smtp::addresses(run.text(a.p, "bcc"));
            m.subject = run.text(a.p, "subject");
            m.text = run.text(a.p, "body");
            if (run.flag(a.p, "html")) {
                m.html = m.text;
                m.text = m.text.replace(QRegularExpression(QStringLiteral("<(br|/p|/tr|/div)[^>]*>"), QRegularExpression::CaseInsensitiveOption), QStringLiteral("\n")).remove(QRegularExpression(QStringLiteral("<[^>]*>")));
            }
            m.files = files(run, a.p);
            const QString err = Smtp::send(s, m, [&] { return !run.stopped(); });
            run.check();
            if (!err.isEmpty()) throw RunError{err};
        },
        "Straight to a mail server, with a password from the vault");

    any("im.read", "Read mails from a mail server",
        A::imapServer() + Params{text("folder", "Folder", "Inbox").hint("Inbox, Sent, Archive/2026…"), check("unread", "Only unread ones", true), text("from", "From contains"), text("subject", "Subject contains"), text("text", "Text contains"), check("attach", "Only with attachments"),
                                 num("days", "Of the last", 7).sfx("days").hint("0: all"), num("max", "At most", 50).range(1, 10000), check("body", "With their text", true), check("mark", "Mark them as read"), A::var("Store them in", "mails")},
        [](J p, LibP) { return QStringLiteral("%1 = mails in %2 on %3").arg(D::str(p, "var"), D::str(p, "folder"), D::str(p, "host")); },
        [](Run &run, const Action &a) {
            const Imap::Server sv = serverOf(run, a.p);
            Imap::Session &s = session(run, sv);
            const QString f = s.folder(run.text(a.p, "folder"));
            const bool mark = run.flag(a.p, "mark"), unread = run.flag(a.p, "unread");
            if (const QString e = s.select(f, mark); !e.isEmpty()) throw RunError{e};
            const QString from = run.text(a.p, "from").trimmed(), sub = run.text(a.p, "subject").trimmed(), txt = run.text(a.p, "text").trimmed();
            const double days = run.num(a.p, "days");
            const QDateTime after = days > 0 ? QDateTime::currentDateTime().addSecs(-qint64(days * 86400)) : QDateTime();
            Imap::Session::Search q;
            q.unread = unread;
            if (after.isValid()) q.since = after.date();
            q.from = from;
            q.subject = sub;
            q.text = txt;
            QString err;
            QVector<quint32> uids = s.search(q, &err);
            if (!err.isEmpty()) throw RunError{err};
            std::reverse(uids.begin(), uids.end());  // the newest first
            const int most = qBound(1, run.integer(a.p, "max", 50), 10000);
            const bool body = run.flag(a.p, "body");
            Table t;
            t.cols = MAIL;
            QVector<quint32> marked;
            for (int i = 0; i < uids.size() && t.rows.size() < most; i += 50) {
                run.check();
                QVector<Imap::Mail> ms;
                if (const QString e = s.fetch(uids.mid(i, 50), body || !txt.isEmpty(), &ms); !e.isEmpty()) throw RunError{e};
                std::sort(ms.begin(), ms.end(), [](const Imap::Mail &x, const Imap::Mail &y) { return x.uid > y.uid; });
                for (const Imap::Mail &m : std::as_const(ms)) {
                    if (t.rows.size() >= most) break;
                    // the server looked already; this also covers letters it can't look for
                    if (unread && !m.unread) continue;
                    if (after.isValid() && m.received.isValid() && m.received < after) continue;
                    if (!from.isEmpty() && !m.from.contains(from, Qt::CaseInsensitive) && !m.address.contains(from, Qt::CaseInsensitive)) continue;
                    if (!sub.isEmpty() && !m.subject.contains(sub, Qt::CaseInsensitive)) continue;
                    if (!txt.isEmpty() && !m.text.contains(txt, Qt::CaseInsensitive) && !m.subject.contains(txt, Qt::CaseInsensitive)) continue;
                    const QStringList fs = m.files();
                    if (run.flag(a.p, "attach") && fs.isEmpty()) continue;
                    t.rows.append({m.id(sv), m.from, m.address, m.to, m.subject, m.received, m.unread, fs.join(QStringLiteral("; ")), m.keywords, body ? m.text : QString()});
                    if (mark && m.unread) marked << m.uid;
                }
            }
            for (const quint32 u : std::as_const(marked))
                if (const QString e = s.flag(u, QStringLiteral("\\Seen"), true); !e.isEmpty()) throw RunError{e};
            A::store(run, a.p, "var", t.toVariant());
        },
        "Without Outlook, from any mail server (IMAP). As a table, like Outlook's: Id, From, Address, To, Subject, Received, Unread, Files, Categories, Body. Gmail, Yahoo and iCloud take an app password; Outlook.com doesn't let programs in this way");
    any("im.files", "Save attachments of a mail on a mail server",
        {of(PT::Expr, "mail", "Mail", QStringLiteral("mail")).hint("A row of “Read mails from a mail server”, such as mail in a loop, or its Id"), of(PT::Folder, "folder", "Into"),
         text("filter", "Only", "*.pdf;*.xlsx").hint("Empty: all. Pictures in a signature are left out"), text("name", "Named", "{name}").hint("{name}: as it's called. {date}, {from}"),
         choice("if", "If there is one already", {{"number", "Add a number"}, {"skip", "Leave it"}, {"over", "Replace it"}}), A::var("Store the files in", "files")},
        [](J p, LibP) { return QStringLiteral("%1 = attachments → %2").arg(D::str(p, "var"), D::file(p, "folder")); },
        [](Run &run, const Action &a) {
            const Imap::Where w = whereOf(run, a.p);
            Imap::Session &s = session(run, w.server);
            const Imap::Mail m = opened(run, s, w, false);
            const QString dir = A::path(run, a.p, "folder");
            QDir().mkpath(dir);
            const QStringList pats = run.text(a.p, "filter").split(QRegularExpression(QStringLiteral("[;,\\s]+")), Qt::SkipEmptyParts);
            QVariantList saved;
            for (const Imap::Part &pt : m.parts) {
                if (!pt.attachment()) continue;
                bool ok = pats.isEmpty();
                for (const QString &x : pats) ok |= QRegularExpression(QRegularExpression::wildcardToRegularExpression(x), QRegularExpression::CaseInsensitiveOption).match(pt.name).hasMatch();
                if (!ok) continue;
                QString pat = run.raw(a.p, "name");
                if (pat.trimmed().isEmpty()) pat = QStringLiteral("{name}");
                run.setVar(QStringLiteral("name"), QFileInfo(pt.name).completeBaseName());
                run.setVar(QStringLiteral("date"), m.received.toString(QStringLiteral("yyyy-MM-dd")));
                run.setVar(QStringLiteral("from"), m.from);
                const QString base = ExprLib::safeName(Expr::interpolate(pat, run)), ext = QFileInfo(pt.name).suffix();
                const auto full = [&](const QString &b) { return QDir::toNativeSeparators(dir + QLatin1Char('/') + b + (ext.isEmpty() ? QString() : QLatin1Char('.') + ext)); };
                QString f = full(base);
                const QString how2 = run.raw(a.p, "if");
                if (QFileInfo::exists(f) && how2 == QLatin1String("skip")) {
                    saved << f;
                    continue;
                }
                for (int k = 2; QFileInfo::exists(f) && how2 != QLatin1String("over"); ++k) f = full(QStringLiteral("%1 (%2)").arg(base).arg(k));
                QByteArray data;
                if (const QString e = s.part(m.uid, pt, &data); !e.isEmpty()) throw RunError{e};
                QFile out(f);
                if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size()) throw RunError{QStringLiteral("%1 can't be written").arg(f)};
                saved << f;
            }
            A::store(run, a.p, "var", saved);
        });
    any("im.change", "Move or mark a mail on a mail server",
        {of(PT::Expr, "mail", "Mail", QStringLiteral("mail")).hint("A row of “Read mails from a mail server”, such as mail in a loop, or its Id"),
         choice("do", "Do", {{"read", "Mark as read"}, {"unread", "Mark as unread"}, {"flag", "Flag it"}, {"unflag", "Take the flag away"}, {"move", "Move it"}, {"copy", "Copy it"}, {"category", "Give it a keyword"}, {"delete", "Delete it (to the trash)"}}),
         text("folder", "Folder", "Archive").when("do=move|copy"), text("category", "Keyword").when("do=category")},
        [](J p, LibP) { return QStringLiteral("%1: %2").arg(D::str(p, "mail"), D::pick(actionDefs(), "im.change", p, "do").toLower()); },
        [](Run &run, const Action &a) {
            const Imap::Where w = whereOf(run, a.p);
            Imap::Session &s = session(run, w.server);
            const Imap::Mail m = opened(run, s, w, true);
            const QString k = run.raw(a.p, "do");
            QString e;
            if (k == QLatin1String("read") || k == QLatin1String("unread")) e = s.flag(m.uid, QStringLiteral("\\Seen"), k == QLatin1String("read"));
            else if (k == QLatin1String("flag") || k == QLatin1String("unflag")) e = s.flag(m.uid, QStringLiteral("\\Flagged"), k == QLatin1String("flag"));
            else if (k == QLatin1String("category")) e = s.flag(m.uid, run.text(a.p, "category"), true);
            else if (k == QLatin1String("move") || k == QLatin1String("copy")) {
                const QString to = s.folder(run.text(a.p, "folder"));
                if (!s.folders().contains(to)) throw RunError{QStringLiteral("%1 has no folder “%2”").arg(w.server.host, run.text(a.p, "folder"))};
                e = s.copy(m.uid, to, k == QLatin1String("move"));
            } else if (k == QLatin1String("delete")) e = s.remove(m.uid);
            if (!e.isEmpty()) throw RunError{e};
        });
}
