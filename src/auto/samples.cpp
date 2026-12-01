#include "auto/samples.h"

#include <QDate>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QtEndian>

#include "auto/pdf.h"

namespace Samples {
static quint32 crc32(const QByteArray &b) {
    static const QVector<quint32> t = [] {
        QVector<quint32> x(256);
        for (quint32 i = 0; i < 256; ++i) {
            quint32 c = i;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            x[i] = c;
        }
        return x;
    }();
    quint32 c = 0xFFFFFFFFu;
    for (const char ch : b) c = t[(c ^ quint8(ch)) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

QByteArray zip(const QVector<QPair<QString, QByteArray>> &files) {
    QByteArray out, dir;
    const auto u16 = [](QByteArray &b, quint16 v) { b.append(char(v & 0xFF)).append(char(v >> 8)); };
    const auto u32 = [&](QByteArray &b, quint32 v) { u16(b, quint16(v & 0xFFFF)), u16(b, quint16(v >> 16)); };
    for (const auto &f : files) {
        const QByteArray name = f.first.toUtf8();
        const quint32 at = quint32(out.size()), crc = crc32(f.second), n = quint32(f.second.size());
        const auto common = [&](QByteArray &b) {
            u16(b, 20), u16(b, 0x0800), u16(b, 0), u16(b, 0), u16(b, 0x5821);  // stored; 1 January 2024
            u32(b, crc), u32(b, n), u32(b, n), u16(b, quint16(name.size())), u16(b, 0);
        };
        u32(out, 0x04034b50);
        common(out);
        out += name + f.second;
        u32(dir, 0x02014b50);
        u16(dir, 20);
        common(dir);
        u16(dir, 0), u16(dir, 0), u16(dir, 0), u32(dir, 0), u32(dir, at);
        dir += name;
    }
    const quint32 at = quint32(out.size());
    out += dir;
    u32(out, 0x06054b50);
    u16(out, 0), u16(out, 0), u16(out, quint16(files.size())), u16(out, quint16(files.size())), u32(out, quint32(dir.size())), u32(out, at), u16(out, 0);
    return out;
}

static QString esc(const QString &s) { return s.toHtmlEscaped(); }

QByteArray xlsx(const QVector<QPair<QString, Table>> &sheets) {
    const QString head = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n");
    QVector<QPair<QString, QByteArray>> files;
    QString types = head + QStringLiteral("<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\"><Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/><Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/><Override PartName=\"/xl/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml\"/>");
    QString book = head + QStringLiteral("<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><sheets>");
    QString rels = head + QStringLiteral("<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">");
    for (int i = 0; i < sheets.size(); ++i) {
        const Table &t = sheets[i].second;
        types += QStringLiteral("<Override PartName=\"/xl/worksheets/sheet%1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>").arg(i + 1);
        book += QStringLiteral("<sheet name=\"%1\" sheetId=\"%2\" r:id=\"rId%2\"/>").arg(esc(sheets[i].first)).arg(i + 1);
        rels += QStringLiteral("<Relationship Id=\"rId%1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet%1.xml\"/>").arg(i + 1);
        QString s = head + QStringLiteral("<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><cols><col min=\"1\" max=\"%1\" width=\"18\" customWidth=\"1\"/></cols><sheetData>").arg(qMax(1, int(t.cols.size())));
        const auto cell = [](const QVariant &v, int style) -> QString {
            if (v.typeId() == QMetaType::QDate) return QStringLiteral("<c s=\"2\"><v>%1</v></c>").arg(QDate(1899, 12, 30).daysTo(v.toDate()));
            if (v.typeId() == QMetaType::Double || v.typeId() == QMetaType::Int) return QStringLiteral("<c s=\"%1\"><v>%2</v></c>").arg(style).arg(v.toDouble(), 0, 'g', 15);
            return QStringLiteral("<c s=\"%1\" t=\"inlineStr\"><is><t xml:space=\"preserve\">%2</t></is></c>").arg(style).arg(esc(v.toString()));
        };
        s += QStringLiteral("<row>");
        for (const QString &c : t.cols) s += cell(c, 1);
        s += QStringLiteral("</row>");
        for (const auto &r : t.rows) {
            s += QStringLiteral("<row>");
            for (const QVariant &v : r) s += cell(v, 0);
            s += QStringLiteral("</row>");
        }
        s += QStringLiteral("</sheetData></worksheet>");
        files.append({QStringLiteral("xl/worksheets/sheet%1.xml").arg(i + 1), s.toUtf8()});
    }
    rels += QStringLiteral("<Relationship Id=\"rId%1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/></Relationships>").arg(sheets.size() + 1);
    const QString styles = head + QStringLiteral("<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><fonts count=\"2\"><font><sz val=\"11\"/><name val=\"Calibri\"/></font><font><b/><sz val=\"11\"/><name val=\"Calibri\"/></font></fonts><fills count=\"2\"><fill><patternFill patternType=\"none\"/></fill><fill><patternFill patternType=\"gray125\"/></fill></fills><borders count=\"1\"><border/></borders><cellStyleXfs count=\"1\"><xf/></cellStyleXfs><cellXfs count=\"3\"><xf xfId=\"0\"/><xf xfId=\"0\" fontId=\"1\" applyFont=\"1\"/><xf xfId=\"0\" numFmtId=\"14\" applyNumberFormat=\"1\"/></cellXfs></styleSheet>");
    files.prepend({QStringLiteral("xl/styles.xml"), styles.toUtf8()});
    files.prepend({QStringLiteral("xl/_rels/workbook.xml.rels"), rels.toUtf8()});
    files.prepend({QStringLiteral("xl/workbook.xml"), (book + QStringLiteral("</sheets></workbook>")).toUtf8()});
    files.prepend({QStringLiteral("_rels/.rels"), (head + QStringLiteral("<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/></Relationships>")).toUtf8()});
    files.prepend({QStringLiteral("[Content_Types].xml"), (types + QStringLiteral("</Types>")).toUtf8()});
    return zip(files);
}

QByteArray docx(const QStringList &paragraphs) {
    const QString head = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n");
    QString d = head + QStringLiteral("<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:body>");
    for (const QString &p : paragraphs) {
        const bool h = p.startsWith(QLatin1String("# "));
        d += QStringLiteral("<w:p>%1<w:r>%2<w:t xml:space=\"preserve\">%3</w:t></w:r></w:p>").arg(h ? QStringLiteral("<w:pPr><w:spacing w:after=\"240\"/></w:pPr>") : QString(), h ? QStringLiteral("<w:rPr><w:b/><w:color w:val=\"C2541F\"/><w:sz w:val=\"40\"/></w:rPr>") : QStringLiteral("<w:rPr><w:sz w:val=\"22\"/></w:rPr>"), esc(h ? p.mid(2) : p));
    }
    d += QStringLiteral("<w:sectPr><w:pgSz w:w=\"11906\" w:h=\"16838\"/><w:pgMar w:top=\"1400\" w:right=\"1400\" w:bottom=\"1400\" w:left=\"1400\" w:header=\"700\" w:footer=\"700\" w:gutter=\"0\"/></w:sectPr></w:body></w:document>");
    return zip({{QStringLiteral("[Content_Types].xml"), (head + QStringLiteral("<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\"><Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/><Override PartName=\"/word/document.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/></Types>")).toUtf8()},
                {QStringLiteral("_rels/.rels"), (head + QStringLiteral("<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/></Relationships>")).toUtf8()},
                {QStringLiteral("word/document.xml"), d.toUtf8()}});
}

QString folder() { return QDir::toNativeSeparators(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QStringLiteral("/Keyrondo samples")); }

int make(const QString &dir) {
    if (!QDir().mkpath(dir)) return -1;
    int made = 0;
    bool bad = false;
    const auto put = [&](const char *name, const QByteArray &b) {
        const QString f = dir + QLatin1Char('/') + QString::fromUtf8(name);
        if (QFileInfo::exists(f)) return;
        QDir().mkpath(QFileInfo(f).absolutePath());
        QSaveFile x(f);
        if (x.open(QIODevice::WriteOnly) && x.write(b) == b.size() && x.commit()) ++made;
        else bad = true;
    };
    const auto table = [](const char *cols, const QVector<QVariantList> &rows) {
        Table t;
        for (const QString &c : QString::fromUtf8(cols).split(QLatin1Char(','))) t.cols << c.trimmed();
        t.rows = rows;
        return t;
    };
    const QDate today = QDate::currentDate();
    const auto day = [&](int d) { return today.addDays(d); };
    const auto iso = [&](int d) { return today.addDays(d).toString(Qt::ISODate); };
    const auto csv = [](const Table &t) { return QByteArray("\xEF\xBB\xBF") + t.toCsv().toUtf8(); };

    put("orders.csv", csv(table("Id,Date,Customer,Region,Manager,Email,Item,Qty,Price,Due,Paid",
                                {{1001, iso(-62), "Harbour Books", "North", "Dana Frost", "dana.frost@example.com", "Shelf", 4, 89.0, iso(-32), "no"}, {1002, iso(-60), "Blue Door Café", "South", "Ravi Menon", "ravi.menon@example.com", "Chair", 12, 45.5, iso(-30), "yes"},
                                 {1003, iso(-51), "Kite & Co", "North", "Dana Frost", "dana.frost@example.com", "Desk", 2, 310.0, iso(-21), "no"}, {1004, iso(-44), "Linden School", "West", "Mia Torres", "mia.torres@example.com", "Chair", 30, 42.0, iso(-14), "yes"},
                                 {1005, iso(-40), "Old Mill Hotel", "South", "Ravi Menon", "ravi.menon@example.com", "Lamp", 18, 24.9, iso(-10), "no"}, {1006, iso(-33), "Harbour Books", "North", "Dana Frost", "dana.frost@example.com", "Lamp", 6, 24.9, iso(-3), "no"},
                                 {1007, iso(-28), "Nordlicht Studio", "West", "Mia Torres", "mia.torres@example.com", "Desk", 5, 298.0, iso(2), "no"}, {1008, iso(-21), "Kite & Co", "North", "Dana Frost", "dana.frost@example.com", "Shelf", 3, 89.0, iso(9), "yes"},
                                 {1009, iso(-14), "Blue Door Café", "South", "Ravi Menon", "ravi.menon@example.com", "Table", 4, 199.0, iso(16), "no"}, {1010, iso(-9), "Linden School", "West", "Mia Torres", "mia.torres@example.com", "Shelf", 10, 84.0, iso(21), "no"},
                                 {1011, iso(-6), "Old Mill Hotel", "South", "Ravi Menon", "ravi.menon@example.com", "Chair", 24, 43.5, iso(24), "no"}, {1012, iso(-2), "Nordlicht Studio", "West", "Mia Torres", "mia.torres@example.com", "Lamp", 9, 23.9, iso(28), "no"}})));
    put("invoices.xlsx", xlsx({{QStringLiteral("Invoices"), table("Number,Name,Company,Street,City,Item,Qty,Price,Sum,Due,Email",
                                                                   {{"INV-3001", "Iris Cole", "Harbour Books", "4 Quay Street", "Bristol", "Shelf", 4, 89.0, 356.0, day(30), "iris.cole@example.com"}, {"INV-3002", "Tom Vega", "Blue Door Café", "19 Mill Lane", "York", "Chair", 12, 45.5, 546.0, day(30), "tom.vega@example.com"},
                                                                    {"INV-3003", "Aya Sato", "Kite & Co", "7 Hill Road", "Leeds", "Desk", 2, 310.0, 620.0, day(14), "aya.sato@example.com"}, {"INV-3004", "Ben Osei", "Old Mill Hotel", "1 Bridge Walk", "Bath", "Lamp", 18, 24.9, 448.2, day(14), "ben.osei@example.com"}})}}));
    put("invoice.docx", docx({QStringLiteral("# Invoice {{Number}}"), QStringLiteral("{{Company}}"), QStringLiteral("{{Name}}"), QStringLiteral("{{Street}}, {{City}}"), QString(), QStringLiteral("Dear {{Name}},"), QStringLiteral("thank you for your order. We charge for {{Qty}} × {{Item}} at {{Price}} each:"), QString(), QStringLiteral("Total: {{Sum}} EUR"), QStringLiteral("Please pay by {{Due}}."), QString(), QStringLiteral("Kind regards"), QStringLiteral("Your company")}));
    put("letter.docx", docx({QStringLiteral("# Welcome, {{Name}}!"), QStringLiteral("We are glad that you start with us as {{Job}} on {{Start}}."), QStringLiteral("On your first day, ask for {{Contact}} at the front desk. Your account will be {{Email}}."), QString(), QStringLiteral("See you soon!")}));
    put("contract.docx", docx({QStringLiteral("# Agreement"), QStringLiteral("between Your company and {{Partner}}, {{City}}."), QStringLiteral("Subject: {{Subject}}. It begins on {{Begins}} and runs for {{Months}} months."), QStringLiteral("The monthly fee is {{Fee}} EUR."), QString(), QStringLiteral("____________________          ____________________"), QStringLiteral("Your company                         {{Partner}}")}));
    const auto branch = [&](const char *f, double k) {
        QVector<QVariantList> r;
        static const char *items[] = {"Chair", "Desk", "Lamp", "Shelf", "Table"};
        for (int i = 0; i < 10; ++i) r.append({day(-30 + i * 3), QString::fromLatin1(items[(i * 2) % 5]), qRound((180 + (i * 37) % 160) * k)});
        put(f, xlsx({{QStringLiteral("Sales"), table("Day,Product,Amount", r)}}));
    };
    branch("branches/north.xlsx", 1.0);
    branch("branches/south.xlsx", 0.8);
    branch("branches/west.xlsx", 1.3);
    put("bank.csv", csv(table("Date,Text,Amount", {{iso(-12), "Transfer R-501 Harbour Books", 356.0}, {iso(-11), "Payment R-502 Blue Door", 546.0}, {iso(-9), "R-504 Old Mill Hotel", 448.2}, {iso(-8), "Card fee", -12.5}, {iso(-5), "R-505 Nordlicht Studio", 1490.0}, {iso(-3), "Transfer R-507 Linden School", 840.0}})));
    put("ledger.csv", csv(table("Date,Reference,Customer,Amount", {{iso(-14), "R-501", "Harbour Books", 356.0}, {iso(-14), "R-502", "Blue Door Café", 546.0}, {iso(-13), "R-503", "Kite & Co", 620.0}, {iso(-13), "R-504", "Old Mill Hotel", 448.2}, {iso(-9), "R-505", "Nordlicht Studio", 1500.0}, {iso(-4), "R-507", "Linden School", 840.0}})));
    put("list-old.csv", csv(table("Id,Name,Email,City", {{1, "Iris Cole", "iris.cole@example.com", "Bristol"}, {2, "Tom Vega", "tom.vega@example.com", "York"}, {3, "Aya Sato", "aya.sato@example.com", "Leeds"}, {4, "Ben Osei", "ben.osei@example.com", "Bath"}})));
    put("list-new.csv", csv(table("Id,Name,Email,City", {{1, "Iris Cole", "iris.cole@example.com", "Bristol"}, {2, "Tom Vega", "t.vega@example.com", "York"}, {4, "Ben Osei", "ben.osei@example.com", "London"}, {5, "Nora Lind", "nora.lind@example.com", "Hull"}})));
    put("messy.csv", csv(table("Name,Email,City,Phone", {{" iris  cole ", "Iris.Cole@Example.com", "bristol", "0117 496 0001"}, {"Tom Vega", "tom.vega@example.com ", "York", ""}, {"TOM VEGA", "tom.vega@example.com", "york", "01904 960002"}, {"Aya Sato", "aya.sato(at)example.com", "Leeds", "0113 496 0003"}, {"", "", "", ""}, {"ben osei", "ben.osei@example.com", " Bath", "01225 960004"}})));
    put("people.csv", csv(table("Name,Company,Email,Phone", {{"Iris Cole", "Harbour Books", "iris.cole@example.com", "0117 496 0001"}, {"Tom Vega", "Blue Door Café", "tom.vega@example.com", "01904 960002"}, {"Aya Sato", "Kite & Co", "aya.sato@example.com", "0113 496 0003"}})));
    put("contracts.csv", csv(table("Contract,Partner,Ends,Owner,Email", {{"C-11", "Copy Service", iso(25), "Dana Frost", "dana.frost@example.com"}, {"C-12", "Cleaning", iso(54), "Ravi Menon", "ravi.menon@example.com"}, {"C-13", "Phone", iso(200), "Mia Torres", "mia.torres@example.com"}, {"C-14", "Hosting", iso(-6), "Mia Torres", "mia.torres@example.com"}})));
    const auto pdf = [&](const char *f, const QString &t) { put(f, Pdf::simple({t})); };
    pdf("supplier/INV-2041.pdf", QStringLiteral("Nordwind Ltd\n\nInvoice: INV-2041\nOrder: PO-118\nDate: %1\n\n10 desks\n\nTotal: 2,980.00 EUR").arg(iso(-15)));
    pdf("supplier/INV-2042.pdf", QStringLiteral("Lamps & More\n\nInvoice: INV-2042\nOrder: PO-119\nDate: %1\n\n40 lamps\n\nTotal: 780.00 EUR").arg(iso(-12)));
    pdf("supplier/INV-2043.pdf", QStringLiteral("Nordwind Ltd\n\nInvoice: INV-2043\nOrder: PO-125\nDate: %1\n\n6 shelves\n\nTotal: 410.00 EUR").arg(iso(-7)));
    put("purchase-orders.csv", csv(table("Order,Supplier,Amount", {{"PO-118", "Nordwind Ltd", 2980.0}, {"PO-119", "Lamps & More", 720.0}, {"PO-120", "Paper House", 96.0}})));
    pdf("inbox/scan-01.pdf", QStringLiteral("Rental agreement\nThis contract is made between …"));
    pdf("inbox/scan-02.pdf", QStringLiteral("Invoice 88-17\nAmount due: 120.00 EUR"));
    pdf("inbox/scan-03.pdf", QStringLiteral("Payslip for May\nEmployee: Iris Cole"));
    pdf("inbox/scan-04.pdf", QStringLiteral("Minutes of the meeting\nPresent: Dana, Ravi, Mia"));
    put("shop.html", QByteArrayLiteral("<!doctype html><meta charset=\"utf-8\"><title>Sample shop</title><style>body{font:16px Segoe UI,sans-serif;max-width:760px;margin:40px auto}table{border-collapse:collapse;width:100%}td,th{padding:8px 12px;border-bottom:1px solid #ddd;text-align:left}.p{display:flex;gap:20px;padding:8px 0}</style><h1>Sample shop</h1><table id=\"prices\"><tr><th>Item</th><th>Price</th><th>In stock</th></tr><tr><td>Chair</td><td>45.50</td><td>12</td></tr><tr><td>Desk</td><td>310.00</td><td>3</td></tr><tr><td>Lamp</td><td>24.90</td><td>40</td></tr><tr><td>Shelf</td><td>89.00</td><td>0</td></tr></table><h2>Offers</h2><div class=\"p\"><b class=\"name\">Lamp, set of 4</b><span class=\"price\">92.00</span></div><div class=\"p\"><b class=\"name\">Desk and chair</b><span class=\"price\">339.00</span></div>"));
    put("form.html", QByteArrayLiteral("<!doctype html><meta charset=\"utf-8\"><title>Sample form</title><style>body{font:16px Segoe UI,sans-serif;max-width:520px;margin:40px auto}label{display:block;margin:12px 0 4px}input{width:100%;padding:8px;box-sizing:border-box}button{margin-top:18px;padding:10px 26px}li{padding:4px 0}</style><h1>New customer</h1><form id=\"f\"><label for=\"n\">Name</label><input id=\"n\" name=\"name\" required><label for=\"c\">Company</label><input id=\"c\" name=\"company\"><label for=\"e\">Email</label><input id=\"e\" name=\"email\" type=\"email\" required><label for=\"p\">Phone</label><input id=\"p\" name=\"phone\"><button>Save</button></form><p id=\"said\"></p><ul id=\"all\"></ul><script>document.getElementById('f').addEventListener('submit',e=>{e.preventDefault();const v=[...new FormData(e.target).values()];const li=document.createElement('li');li.textContent=v.join(' · ');document.getElementById('all').append(li);document.getElementById('said').textContent='Saved: '+v[0];e.target.reset()})</script>"));
    return bad && !made ? -1 : made;
}
}  // namespace Samples
