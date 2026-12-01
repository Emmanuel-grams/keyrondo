#include "auto/recipes.h"

#include "auto/cdp.h"
#include "auto/com.h"
#include "auto/script.h"
#include "core/schema.h"

namespace {
using L = Actions;

Action a(const char *type, const QJsonObject &p = {}) { return makeAction(QString::fromLatin1(type), p); }
Action step(const char *name) { return a("flow.step", {{"name", QString::fromUtf8(name)}}); }
Action set(const char *var, const char *value) { return a("var.set", {{"var", var}, {"value", QString::fromUtf8(value)}}); }
Action text(const char *var, const char *value) { return a("var.text", {{"var", var}, {"value", QString::fromUtf8(value)}}); }
Action end() { return a("flow.end"); }
Action orElse() { return a("flow.else"); }
QJsonObject cond(const char *kind, const QJsonObject &p, bool neg = false) { return Condition{QString::fromLatin1(kind), p, neg}.toJson(); }
Action when(const char *expr) { return a("flow.if", {{"cond", cond("expr", {{"e", QString::fromUtf8(expr)}})}}); }
Action when(const QJsonObject &c) { return a("flow.if", {{"cond", c}}); }
Action each(const char *var, const char *list, bool skip = false) { return a("flow.foreach", {{"var", var}, {"list", QString::fromUtf8(list)}, {"fail", skip ? "skip" : "error"}, {"failed", skip ? "failed" : ""}}); }
Action note(const char *t) { return a("flow.comment", {{"text", QString::fromUtf8(t)}}); }
Action told(const char *t) { return a("sys.notify", {{"title", "{macro}"}, {"text", QString::fromUtf8(t)}}); }
Action off(Action x) {
    x.on = false;
    return x;
}
Action open(const char *f) { return a("run.open", {{"path", QString::fromUtf8(f)}}); }

// What someone changes first, in one place at the top.
L settings(const L &in) {
    L l{a("flow.group", {{"name", "Settings: change these first"}})};
    l += in;
    l += end();
    return l;
}
Action samples() { return text("folder", "{documents()}\\Keyrondo samples"); }

Macro flow(const char *note, const L &actions, const QVector<Trigger> &triggers = {}) {
    Macro m;
    m.side = QStringLiteral("auto");
    m.note = QString::fromUtf8(note);
    m.actions = actions;
    m.triggers = triggers;
    return m;
}
Trigger trigger(const char *kind, const QJsonObject &p, bool on = false) { return {newId(), QString::fromLatin1(kind), [&] {
    QJsonObject o = triggerDefs().defaults(QString::fromLatin1(kind));
    for (auto i = p.begin(); i != p.end(); ++i) o[i.key()] = i.value();
    return o;
}(), on}; }

QVector<Recipe> build() {
    QVector<Recipe> r;
    const auto add = [&](const char *id, const char *cat, const char *icon, const char *name, const char *text, const QStringList &needs, bool sample, const std::function<Macro()> &make) {
        r.append({QString::fromLatin1(id), QString::fromUtf8(name), QString::fromLatin1(cat), QString::fromLatin1(icon), QString::fromUtf8(text), needs, sample, make});
    };
    const QString Excel = QStringLiteral("Excel"), Word = QStringLiteral("Word"), Outlook = QStringLiteral("Outlook"), PowerPoint = QStringLiteral("PowerPoint"), Browser = QStringLiteral("Browser"), Ahk = QStringLiteral("AutoHotkey"), Python = QStringLiteral("Python"), Password = QStringLiteral("Password");

    // ===================================================================================== Office documents
    add("invoices", "Office", "file", "Invoices from a list", "Reads an Excel list, fills in a Word template for every row and saves each invoice as a document and as a PDF. A row that fails doesn't stop the others.", {Excel, Word}, true, [] {
        return flow("Every {{Name}} in the template is filled in from the column of that name.",
                    settings({samples(), text("list", "{folder}\\invoices.xlsx"), text("template", "{folder}\\invoice.docx"), text("out", "{folder}\\Invoices")}) +
                        L{step("Read the list"), a("xl.open", {{"file", "{list}"}, {"readonly", true}, {"name", "list"}}), a("xl.read", {{"doc", "list"}, {"var", "rows"}}), a("xl.close", {{"doc", "list"}}), step("Write the invoices"), a("fs.folder", {{"do", "make"}, {"path", "{out}"}}), each("inv", "rows", true),
                          a("wd.open", {{"how", "template"}, {"file", "{template}"}, {"name", "invoice"}}), a("wd.fill", {{"doc", "invoice"}, {"data", "inv"}}), a("wd.save", {{"doc", "invoice"}, {"file", "{out}\\{inv.Number}.docx"}}), a("wd.save", {{"doc", "invoice"}, {"file", "{out}\\{inv.Number}.pdf"}}), a("wd.close", {{"doc", "invoice"}}), a("dl.progress", {{"text", "Invoice {inv.Number}"}, {"done", "indexof(column(rows, 'Number'), inv.Number) + 1"}, {"of", "rows(rows)"}}), end(),
                          step("All in one PDF"), a("pdf.join", {{"files", "{out}\\INV-*.pdf"}, {"to", "{out}\\All invoices.pdf"}}), told("{rows(rows) - len(failed)} invoices written, {len(failed)} failed"), open("{out}")});
    });
    add("monthly", "Office", "grid", "One report from many workbooks", "Takes the sales sheets of every branch, adds them up, and makes a workbook with totals, a pivot table and a chart, and a PDF of it.", {Excel}, true, [] {
        return flow("Put this month's workbooks into the folder and run it. Give it a trigger to do it on the last working day of the month.",
                    settings({samples(), text("from", "{folder}\\branches"), text("out", "{folder}\\Monthly report")}) +
                        L{step("Collect"), a("fs.folder", {{"do", "make"}, {"path", "{out}"}}), a("xl.merge", {{"folder", "{from}"}, {"pattern", "*.xlsx"}, {"var", "data"}}), when(cond("rows", {{"table", "data"}, {"op", "="}, {"n", 0}})), a("eg.fail", {{"text", "There are no workbooks in {from}"}}), end(), step("Add up"), a("tb.group", {{"by", "Product"}, {"how", "sum"}, {"what", "Amount"}, {"var", "totals"}}), a("tb.sort", {{"table", "totals"}, {"by", "Amount"}, {"down", true}, {"var", "totals"}}), a("tb.group", {{"by", "File"}, {"how", "sum"}, {"what", "Amount"}, {"var", "branches"}}),
                          step("Write the workbook"), a("xl.open", {{"how", "new"}, {"name", "report"}}), a("xl.sheet", {{"do", "rename"}, {"name", "Data"}}), a("xl.write", {{"sheet", "Data"}, {"what", "table"}}), a("xl.format", {{"sheet", "Data"}, {"range", "A1:D1"}, {"bold", "on"}, {"fill", "#F4B183"}}), a("xl.fit", {{"sheet", "Data"}}), a("xl.sheet", {{"do", "add"}, {"name", "Totals"}}), a("xl.write", {{"sheet", "Totals"}, {"range", "A3"}, {"what", "table"}, {"table", "totals"}}), a("xl.write", {{"sheet", "Totals"}, {"range", "A{len(totals) + 6}"}, {"what", "table"}, {"table", "branches"}}), a("xl.format", {{"sheet", "Totals"}, {"range", "B4:B40"}, {"number", "#,##0"}}), a("xl.format", {{"sheet", "Totals"}, {"range", "A3:B3"}, {"bold", "on"}, {"fill", "#F4B183"}}), a("xl.format", {{"sheet", "Totals"}, {"range", "A{len(totals) + 6}:B{len(totals) + 6}"}, {"bold", "on"}, {"fill", "#F4B183"}}), a("xl.fit", {{"sheet", "Totals"}}), a("xl.write", {{"sheet", "Totals"}, {"range", "A1"}, {"text", "Sales per product, {now('MMMM yyyy')}"}}), a("xl.format", {{"sheet", "Totals"}, {"range", "A1"}, {"bold", "on"}, {"size", 16}}), a("xl.chart", {{"sheet", "Totals"}, {"range", "A3:B{len(totals) + 3}"}, {"title", "Sales per product"}, {"at", "D3"}, {"file", "{out}\\chart.png"}}), a("xl.pivot", {{"sheet", "Data"}, {"rows", "Product"}, {"cols", "File"}, {"values", "Amount"}, {"to", "Pivot"}}),
                          step("Save"), a("xl.save", {{"doc", "report"}, {"file", "{out}\\Report {now('yyyy-MM')}.xlsx"}}), a("xl.pdf", {{"sheet", "Totals"}, {"file", "{out}\\Report {now('yyyy-MM')}.pdf"}, {"turn", "2"}, {"fit", true}}), a("xl.close", {{"doc", "report"}}), told("The report is ready: {format(sum(data, 'Amount'), 0)} in all"), open("{out}")},
                    {trigger("schedule", {{"when", "lastwork"}, {"at", "16:00"}})});
    });
    add("deck", "Office", "image", "Slides from workbooks", "Adds up several workbooks and turns the result into a presentation: a title, a table and a chart, saved as PowerPoint and PDF.", {Excel, PowerPoint}, true, [] {
        return flow("", settings({samples(), text("from", "{folder}\\branches"), text("out", "{folder}\\Slides")}) +
                            L{step("Numbers"), a("fs.folder", {{"do", "make"}, {"path", "{out}"}}), a("xl.merge", {{"folder", "{from}"}, {"var", "data"}}), a("tb.group", {{"by", "Product"}, {"how", "sum"}, {"what", "Amount"}, {"var", "totals"}}), a("tb.sort", {{"table", "totals"}, {"by", "Amount"}, {"down", true}, {"var", "totals"}}), step("Chart"), a("xl.open", {{"how", "new"}, {"name", "numbers"}}), a("xl.write", {{"what", "table"}, {"table", "totals"}}), a("xl.chart", {{"range", "A1:B{len(totals) + 1}"}, {"title", "Sales"}, {"w", 720}, {"h", 400}, {"file", "{out}\\chart.png"}}), a("xl.close", {{"doc", "numbers"}}),
                              step("Slides"), a("pp.open", {{"how", "new"}, {"name", "deck"}}), a("pp.slide", {{"layout", "1"}, {"title", "Sales in {now('MMMM yyyy')}"}, {"text", "{format(sum(totals, 'Amount'), 0)} in all"}}), a("pp.slide", {{"layout", "11"}, {"title", "By product"}}), a("pp.table", {{"table", "totals"}, {"size", 18}}), a("pp.slide", {{"layout", "11"}, {"title", "At a glance"}}), a("pp.image", {{"file", "{out}\\chart.png"}, {"x", 80}, {"y", 120}, {"w", 760}}), a("pp.save", {{"file", "{out}\\Sales.pptx"}}), a("pp.save", {{"file", "{out}\\Sales.pdf"}}), a("pp.close"), told("The slides are in {out}"), open("{out}\\Sales.pdf")});
    });
    add("compare", "Office", "copy", "What changed between two lists", "Compares an old list with a new one and writes down what was added, removed and changed, coloured.", {Excel}, true, [] {
        return flow("", settings({samples(), text("before_file", "{folder}\\list-old.csv"), text("after_file", "{folder}\\list-new.csv"), text("key", "Id"), text("out", "{folder}\\Changes.xlsx")}) +
                            L{a("csv.read", {{"file", "{before_file}"}, {"var", "before"}}), a("csv.read", {{"file", "{after_file}"}, {"var", "after"}}), a("tb.compare", {{"table", "before"}, {"other", "after"}, {"key", "{key}"}}), when(cond("rows", {{"table", "changes"}, {"op", "="}, {"n", 0}})), told("Nothing has changed"), a("flow.stop"), end(), a("xl.open", {{"how", "new"}, {"name", "changes"}}), a("xl.write", {{"what", "table"}, {"table", "changes"}}), a("xl.format", {{"range", "A1:H1"}, {"bold", "on"}}), a("xl.colour", {{"range", "A2:A{len(changes) + 1}"}, {"how", "text"}, {"value", "added"}, {"color", "#C6E0B4"}}), a("xl.colour", {{"range", "A2:A{len(changes) + 1}"}, {"how", "text"}, {"value", "removed"}, {"color", "#F8CBAD"}}), a("xl.colour", {{"range", "A2:A{len(changes) + 1}"}, {"how", "text"}, {"value", "changed"}, {"color", "#FFE699"}}), a("xl.fit"), a("xl.save", {{"file", "{out}"}}), a("xl.close"), told("{len(changes)} changes"), open("{out}")});
    });
    add("bank", "Office", "check", "Match the bank with the books", "Finds the reference in every line of a bank statement, matches it with the ledger and lists what is open, what doesn't add up and what nobody knows.", {Excel}, true, [] {
        return flow("", settings({samples(), text("bank_file", "{folder}\\bank.csv"), text("ledger_file", "{folder}\\ledger.csv"), text("out", "{folder}\\Reconciliation.xlsx")}) +
                            L{step("Read"), a("csv.read", {{"file", "{bank_file}"}, {"var", "bank"}}), a("csv.read", {{"file", "{ledger_file}"}, {"var", "ledger"}}), a("tb.compute", {{"table", "bank"}, {"name", "Reference"}, {"value", "first(matches(Text, 'R-[0-9]+') + list(''))"}, {"var", "bank"}}), a("tb.columns", {{"table", "bank"}, {"cols", "Date as Paid on, Reference, Amount as Paid, Text"}, {"var", "bank"}}), step("Match"), a("tb.join", {{"table", "ledger"}, {"other", "bank"}, {"on", "Reference"}, {"how", "inner"}, {"var", "matched"}}), a("tb.compute", {{"table", "matched"}, {"name", "Difference"}, {"value", "round(money(Paid) - money(Amount), 2)"}, {"var", "matched"}}), a("tb.filter", {{"table", "matched"}, {"where", "Difference != 0"}, {"var", "wrong"}}), a("tb.join", {{"table", "ledger"}, {"other", "bank"}, {"on", "Reference"}, {"how", "missing"}, {"var", "open"}}), a("tb.filter", {{"table", "bank"}, {"where", "Reference == ''"}, {"var", "unknown"}}),
                              step("Write"), a("xl.open", {{"how", "new"}, {"name", "result"}}), a("xl.sheet", {{"do", "rename"}, {"name", "Matched"}}), a("xl.write", {{"sheet", "Matched"}, {"what", "table"}, {"table", "matched"}}), a("xl.fit", {{"sheet", "Matched"}}), a("xl.sheet", {{"do", "add"}, {"name", "Wrong amount"}}), a("xl.write", {{"sheet", "Wrong amount"}, {"what", "table"}, {"table", "wrong"}}), a("xl.fit", {{"sheet", "Wrong amount"}}), a("xl.sheet", {{"do", "add"}, {"name", "Not paid"}}), a("xl.write", {{"sheet", "Not paid"}, {"what", "table"}, {"table", "open"}}), a("xl.fit", {{"sheet", "Not paid"}}), a("xl.sheet", {{"do", "add"}, {"name", "Unknown"}}), a("xl.write", {{"sheet", "Unknown"}, {"what", "table"}, {"table", "unknown"}}), a("xl.fit", {{"sheet", "Unknown"}}), a("xl.save", {{"file", "{out}"}}), a("xl.close"), told("{len(matched)} matched, {len(wrong)} with a wrong amount, {len(open)} not paid, {len(unknown)} unknown"), open("{out}")});
    });
    add("supplier", "Office", "file", "Check supplier invoices against orders", "Reads the number, order and total out of every PDF, looks the order up, and says which invoices are right, which are too high and which have no order.", {Excel}, true, [] {
        return flow("", settings({samples(), text("pdfs", "{folder}\\supplier"), text("orders_file", "{folder}\\purchase-orders.csv"), text("out", "{folder}\\Invoice check.xlsx")}) +
                            L{a("csv.read", {{"file", "{orders_file}"}, {"var", "orders"}}), a("tb.make", {{"cols", "File, Invoice, Order, Total, Ordered, Result"}, {"rows", ""}, {"var", "result"}}), a("fs.find", {{"folder", "{pdfs}"}, {"pattern", "*.pdf"}, {"as", "list"}}), step("Read the PDFs"), each("pdf", "files", true), a("pdf.text", {{"file", "{pdf}"}}), a("tx.extract", {{"text", "{text}"}, {"what", "regex"}, {"pattern", "Invoice:\\s*(\\S+)"}, {"var", "invoice"}}), a("tx.extract", {{"text", "{text}"}, {"what", "regex"}, {"pattern", "Order:\\s*(\\S+)"}, {"var", "order"}}), a("tx.extract", {{"text", "{text}"}, {"what", "regex"}, {"pattern", "Total:\\s*([\\d.,]+)"}, {"var", "total"}}), set("ordered", "lookup(orders, 'Order', order, 'Amount', '')"), set("verdict", "if(ordered == '', 'no such order', if(money(total) > money(ordered), 'too high', if(money(total) < money(ordered), 'too low', 'right')))"), a("tb.addrow", {{"table", "result"}, {"row", "File: {basename(pdf)}\nInvoice: {invoice}\nOrder: {order}\nTotal: {money(total)}\nOrdered: {ordered}\nResult: {verdict}"}}), end(),
                              step("Write"), a("xl.open", {{"how", "new"}, {"name", "check"}}), a("xl.write", {{"what", "table"}, {"table", "result"}}), a("xl.format", {{"range", "A1:F1"}, {"bold", "on"}}), a("xl.colour", {{"range", "F2:F{len(result) + 1}"}, {"how", "equal"}, {"value", "right"}, {"color", "#C6E0B4"}}), a("xl.colour", {{"range", "F2:F{len(result) + 1}"}, {"how", "text"}, {"value", "too"}, {"color", "#F8CBAD"}}), a("xl.colour", {{"range", "F2:F{len(result) + 1}"}, {"how", "text"}, {"value", "no such"}, {"color", "#FFE699"}}), a("xl.fit"), a("xl.save", {{"file", "{out}"}}), a("xl.close"), told("{len(result)} invoices checked"), open("{out}")});
    });
    add("topdf", "Office", "file", "A folder of Word files into PDFs", "Every document in a folder as a PDF, and all of them together in one.", {Word}, true, [] {
        return flow("", settings({samples(), text("from", "{folder}"), text("out", "{folder}\\PDFs")}) + L{a("wd.convert", {{"folder", "{from}"}, {"pattern", "*.docx"}, {"to", "{out}"}, {"var", "made"}}), a("pdf.join", {{"files", "{out}\\*.pdf"}, {"to", "{folder}\\All documents.pdf"}}), told("{len(made)} documents turned into PDFs"), open("{folder}\\All documents.pdf")});
    });
    add("contract", "Office", "edit", "A contract from a form", "Asks for what's needed in one window, fills in a Word template and opens the PDF.", {Word}, true, [] {
        return flow("", settings({samples(), text("template", "{folder}\\contract.docx"), text("out", "{folder}\\Contracts")}) +
                            L{a("dl.form", {{"title", "New contract"}, {"fields", "Partner: text\nCity: text\nSubject: choice Cleaning|Hosting|Printing|Other\nBegins: date\nMonths: number = 12\nFee: number = 250"}, {"var", "form"}}), a("wd.open", {{"how", "template"}, {"file", "{template}"}, {"name", "contract"}}), a("wd.fill", {{"doc", "contract"}, {"data", "form"}}), set("file", "out + '\\\\Contract ' + safename(form.Partner)"), a("wd.save", {{"doc", "contract"}, {"file", "{file}.docx"}}), a("wd.save", {{"doc", "contract"}, {"file", "{file}.pdf"}}), a("wd.close", {{"doc", "contract"}}), open("{file}.pdf")});
    });
    add("clean", "Office", "check", "Tidy up a list", "Spaces, capitals, doubles and rows without a proper mail address: cleaned, and what was left out is listed.", {Excel}, true, [] {
        return flow("", settings({samples(), text("in", "{folder}\\messy.csv"), text("out", "{folder}\\Clean list.xlsx")}) +
                            L{a("csv.read", {{"file", "{in}"}}), a("tb.clean", {{"trim", true}, {"empty", true}}), a("tb.compute", {{"name", "Name"}, {"value", "title(simplify(Name))"}}), a("tb.compute", {{"name", "City"}, {"value", "title(simplify(City))"}}), a("tb.compute", {{"name", "Email"}, {"value", "lower(trim(Email))"}}), a("tb.sort", {{"by", "-Phone"}}), a("tb.unique", {{"by", "Email"}}), a("tb.filter", {{"where", "len(matches(Email, '^[^@ ]+@[^@ ]+[.][a-z]+$')) == 0"}, {"var", "bad"}}), a("tb.filter", {{"where", "len(matches(Email, '^[^@ ]+@[^@ ]+[.][a-z]+$')) > 0"}, {"var", "good"}}), a("tb.sort", {{"table", "good"}, {"by", "Name"}, {"var", "good"}}), a("xl.open", {{"how", "new"}, {"name", "clean"}}), a("xl.write", {{"what", "table"}, {"table", "good"}}), a("xl.table", {{"range", ""}, {"name", "People"}}), a("xl.fit"), a("xl.sheet", {{"do", "add"}, {"name", "Left out"}}), a("xl.write", {{"sheet", "Left out"}, {"what", "table"}, {"table", "bad"}}), a("xl.save", {{"file", "{out}"}}), a("xl.close"), told("{len(good)} are fine, {len(bad)} were left out"), open("{out}")});
    });
    add("newcolleague", "Office", "profile", "A new colleague", "A form asks once. Then: folders, a welcome letter as a PDF, a calendar entry and a mail, ready to be looked over and sent.", {Word, Outlook}, true, [] {
        return flow("The mail and the calendar entry are only shown: nothing is sent by itself.",
                    settings({samples(), text("template", "{folder}\\letter.docx"), text("out", "{folder}\\People")}) +
                        L{a("dl.form", {{"title", "A new colleague"}, {"fields", "Name\nJob\nEmail\nStart: date\nContact"}, {"var", "form"}}), set("home", "out + '\\' + safename(form.Name)"), step("Folders"), each("part", "['Contract', 'Letters', 'Notes']"), a("fs.folder", {{"do", "make"}, {"path", "{home}\\{part}"}}), end(), step("Letter"), a("wd.open", {{"how", "template"}, {"file", "{template}"}, {"name", "letter"}}), a("wd.fill", {{"doc", "letter"}, {"data", "form"}}), a("wd.save", {{"doc", "letter"}, {"file", "{home}\\Letters\\Welcome.pdf"}}), a("wd.close", {{"doc", "letter"}}), step("Calendar and mail"), a("ol.event", {{"subject", "{form.Name} starts ({form.Job})"}, {"start", "{form.Start} 09:00"}, {"mins", 60}, {"how", "show"}}), a("ol.send", {{"to", "{form.Email}"}, {"subject", "Welcome, {form.Name}!"}, {"body", "Hello {form.Name},\n\nwe look forward to {form.Start}. You'll find the details in the letter.\n\nKind regards"}, {"files", "{home}\\Letters\\Welcome.pdf"}, {"how", "show"}})});
    });

    // ================================================================================================= mail
    add("managers", "Mail", "text", "A report for every manager", "Splits a list, makes a workbook for each person and writes a mail with it. The mails are shown first.", {Excel, Outlook}, true, [] {
        return flow("Change “Then” in “Write a mail” to send them, once you've seen that they are right.",
                    settings({samples(), text("list", "{folder}\\orders.csv"), text("out", "{folder}\\Reports")}) +
                        L{a("csv.read", {{"file", "{list}"}}), a("fs.folder", {{"do", "make"}, {"path", "{out}"}}), each("person", "unique(column(data, 'Manager'))", true), a("tb.filter", {{"where", "Manager == person"}, {"var", "mine"}}), a("tb.compute", {{"table", "mine"}, {"name", "Sum"}, {"value", "Qty * Price"}, {"var", "mine"}}), set("file", "out + '\\' + safename(person) + '.xlsx'"), a("xl.open", {{"how", "new"}, {"name", "report"}}), a("xl.write", {{"doc", "report"}, {"what", "table"}, {"table", "mine"}}), a("xl.table", {{"doc", "report"}, {"range", ""}, {"name", "Orders"}}), a("xl.fit", {{"doc", "report"}}), a("xl.save", {{"doc", "report"}, {"file", "{file}"}}), a("xl.close", {{"doc", "report"}}), a("ol.send", {{"to", "{cell(mine, 1, 'Email')}"}, {"subject", "Your orders, {now('d MMMM yyyy')}"}, {"body", "<p>Hello {before(person, ' ')},</p><p>here are your {len(mine)} orders, {format(sum(mine, 'Sum'), 2)} EUR in all.</p>{htmltable(mine)}"}, {"html", true}, {"files", "{file}"}, {"how", "show"}}), end(), told("{len(failed)} failed")},
                    {trigger("schedule", {{"when", "week"}, {"day", "1"}, {"at", "08:00"}})});
    });
    add("attachments", "Mail", "folder", "File attachments by sender", "Saves the documents of unread mails into a folder for each sender, notes them in a list and marks the mails as read.", {Outlook}, false, [] {
        return flow("", settings({text("out", "{documents()}\\Attachments")}) + L{a("ol.read", {{"unread", true}, {"attach", true}, {"days", 14}, {"body", false}}), each("mail", "mails", true), a("ol.files", {{"mail", "mail"}, {"folder", "{out}\\{safename(mail.From)}"}, {"filter", "*.pdf;*.xlsx;*.docx;*.csv"}, {"name", "{date} {name}"}}), when("len(files) > 0"), each("f", "files"), a("file.write", {{"path", "{out}\\list.csv"}, {"text", "{now('yyyy-MM-dd HH:mm')};{mail.From};{mail.Subject};{f}\n"}, {"how", "append"}}), end(), a("ol.change", {{"mail", "mail"}, {"do", "read"}}), end(), end(), told("{len(mails)} mails looked through")}, {trigger("mail", {{"attach", true}})});
    });
    add("reminders", "Mail", "clock", "Payment reminders", "Finds what is overdue and writes a friendly, a firm or a last reminder, depending on how long. As drafts, to be looked over.", {Outlook}, true, [] {
        return flow("", settings({samples(), text("list", "{folder}\\orders.csv")}) +
                            L{a("csv.read", {{"file", "{list}"}}), a("tb.filter", {{"where", "Paid != 'yes' and datediff(Due, now('yyyy-MM-dd'), 'days') > 0"}, {"var", "late"}}), a("tb.compute", {{"table", "late"}, {"name", "Days"}, {"value", "datediff(Due, now('yyyy-MM-dd'), 'days')"}, {"var", "late"}}), a("tb.sort", {{"table", "late"}, {"by", "-Days"}, {"var", "late"}}), each("o", "late", true), set("sum", "o.Qty * o.Price"), when("o.Days > 28"), text("tone", "This is our last reminder before we pass the matter on."), a("flow.elseif", {{"cond", cond("expr", {{"e", "o.Days > 14"}})}}), text("tone", "Please pay within the next five days."), orElse(), text("tone", "Perhaps it was overlooked: could you have a look?"), end(), a("ol.send", {{"to", "{o.Email}"}, {"subject", "Order {o.Id}: {o.Days} days overdue"}, {"body", "Hello,\n\nthe payment of {format(sum, 2)} EUR for order {o.Id} ({o.Customer}, {o.Qty} × {o.Item}) was due on {o.Due}.\n{tone}\n\nKind regards"}, {"how", "draft"}}), end(), told("{len(late)} reminders are in Drafts")},
                    {trigger("schedule", {{"when", "workdays"}, {"at", "09:00"}})});
    });
    add("triage", "Mail", "branch", "Sort support mails", "Reads unread mails, decides by their words what they are about, gives them a category, moves them and counts them in a list.", {Outlook}, false, [] {
        return flow("Change the words to what your customers write.",
                    settings({text("log", "{documents()}\\Support log.csv")}) + L{a("ol.read", {{"unread", true}, {"days", 3}}), each("mail", "mails", true), set("what", "lower(mail.Subject + ' ' + mail.Body)"), when("contains(what, 'refund') or contains(what, 'money back')"), text("kind", "Refund"), a("flow.elseif", {{"cond", cond("expr", {{"e", "contains(what, 'password') or contains(what, 'log in') or contains(what, 'sign in')"}})}}), text("kind", "Account"), a("flow.elseif", {{"cond", cond("expr", {{"e", "contains(what, 'broken') or contains(what, 'error') or contains(what, 'does not work')"}})}}), text("kind", "Problem"), orElse(), text("kind", "Question"), end(), a("ol.change", {{"mail", "mail"}, {"do", "category"}, {"category", "{kind}"}}), when("kind == 'Problem'"), a("ol.change", {{"mail", "mail"}, {"do", "flag"}}), end(), a("file.write", {{"path", "{log}"}, {"text", "{now('yyyy-MM-dd HH:mm')};{kind};{mail.Address};{replace(mail.Subject, ';', ',')}\n"}, {"how", "append"}}), end()},
                    {trigger("every", {{"n", 10}, {"unit", "m"}})});
    });
    add("briefing", "Mail", "star", "Morning briefing", "Today's calendar, the unread mails and free space on your drives on one page, opened in the browser.", {Outlook}, false, [] {
        return flow("", L{a("ol.calendar", {{"days", 1}}), a("tb.columns", {{"table", "events"}, {"cols", "Start, Subject, Where"}, {"var", "events"}}), a("ol.read", {{"unread", true}, {"days", 2}, {"max", 20}, {"body", false}}), a("tb.columns", {{"table", "mails"}, {"cols", "From, Subject, Received"}, {"var", "mails"}}), a("sy.list", {{"what", "drive"}, {"var", "drives"}}), a("file.write", {{"path", "{tempfolder()}\\briefing.html"}, {"how", "replace"}, {"text", "<meta charset=utf-8><style>body{{font:16px Segoe UI;max-width:900px;margin:40px auto}}</style><h1>{now('dddd, d MMMM')}</h1><h2>Today</h2>{htmltable(events)}<h2>Unread</h2>{htmltable(mails)}<h2>Drives</h2>{htmltable(drives)}"}}), open("{tempfolder()}\\briefing.html")}, {trigger("session", {{"event", "unlock"}})});
    });
    add("mailorders", "Mail", "grid", "Orders from mails into Excel", "Finds order number, amount and address in mails with “Order” in the subject and adds a row to a workbook.", {Excel, Outlook}, false, [] {
        return flow("", settings({text("book", "{documents()}\\Orders from mails.xlsx")}) + L{a("ol.read", {{"unread", true}, {"subject", "Order"}, {"days", 14}}), when(cond("rows", {{"table", "mails"}, {"op", "="}, {"n", 0}})), a("flow.stop"), end(), a("tb.make", {{"cols", "Received, From, Order, Amount, Mail"}, {"rows", ""}, {"var", "found"}}), each("mail", "mails", true), a("tx.extract", {{"text", "{mail.Subject} {mail.Body}"}, {"what", "regex"}, {"pattern", "(?:order|no\\.?|#)\\s*:?\\s*([A-Z]*-?\\d{3,})"}, {"var", "order"}}), a("tx.extract", {{"text", "{mail.Body}"}, {"what", "amount"}, {"var", "amount"}}), a("tb.addrow", {{"table", "found"}, {"row", "Received: {mail.Received}\nFrom: {mail.From}\nOrder: {order}\nAmount: {amount}\nMail: {mail.Address}"}}), end(), a("xl.open", {{"file", "{book}"}, {"create", true}, {"end", "save"}, {"name", "orders"}}), a("xl.append", {{"table", "found"}}), a("xl.fit"), a("xl.save", {{"file", "{book}"}}), each("mail", "mails"), a("ol.change", {{"mail", "mail"}, {"do", "read"}}), end(), told("{len(found)} orders added")}, {trigger("mail", {{"subject", "Order"}})});
    });
    add("contractdates", "Mail", "clock", "Remind of contracts that end", "Looks through a list of contracts and puts a reminder into the calendar, and a notification, for those that end within 60 days.", {Outlook}, true, [] {
        return flow("", settings({samples(), text("list", "{folder}\\contracts.csv"), set("days", "60")}) + L{a("csv.read", {{"file", "{list}"}}), a("tb.compute", {{"name", "Left"}, {"value", "datediff(now('yyyy-MM-dd'), Ends, 'days')"}}), a("tb.filter", {{"where", "Left >= 0 and Left <= days"}, {"var", "soon"}}), each("c", "soon"), a("wq.add", {{"list", "contract reminders"}, {"table", "table(list(c))"}, {"key", "Contract"}, {"var", "new"}}), when("new > 0"), a("ol.event", {{"subject", "{c.Contract} {c.Partner} ends on {c.Ends}"}, {"start", "{now('yyyy-MM-dd')} 16:00"}, {"mins", 15}, {"body", "Owner: {c.Owner}"}, {"how", "draft"}}), end(), end(), told("{len(soon)} contracts end within {days} days")}, {trigger("schedule", {{"when", "firstwork"}, {"at", "09:00"}})});
    });

    // ================================================================================================== web
    add("price", "Web", "activity", "Watch prices", "Reads the prices of a page, keeps them in a list with the date and tells you when one has gone down.", {Browser}, true, [] {
        return flow("The sample page is on your PC. Put your own address and what its prices look like into the settings.",
                    settings({samples(), text("url", "file:///{replace(folder, '\\', '/')}/shop.html"), text("each_item", ".p"), text("log", "{folder}\\Prices.csv")}) +
                        L{step("Read the page"), a("br.open", {{"url", "{url}"}, {"hidden", true}}), a("br.list", {{"el", "{each_item}"}, {"cols", "Name: .name\nPrice: .price"}, {"var", "prices"}}), a("br.close"), step("Compare with last time"), each("p", "prices"), set("was", "''"), when(cond("file", {{"path", "{log}"}})), a("csv.read", {{"file", "{log}"}, {"var", "log_rows"}}), a("tb.filter", {{"table", "log_rows"}, {"where", "Name == p.Name"}, {"var", "mine"}}), when("len(mine) > 0"), set("was", "last(column(mine, 'Price'))"), end(), end(), when("was != '' and money(p.Price) < money(was)"), told("{p.Name}: {p.Price} instead of {was}"), end(), end(), step("Write it down"), a("tb.compute", {{"table", "prices"}, {"name", "Date"}, {"value", "now('yyyy-MM-dd HH:mm')"}, {"var", "prices"}}), a("csv.write", {{"table", "prices"}, {"file", "{log}"}, {"how", "append"}})},
                    {trigger("schedule", {{"when", "workdays"}, {"at", "08:00, 13:00, 18:00"}})});
    });
    add("webtable", "Web", "grid", "A table from a page into Excel", "Reads a table from a web page, also over several pages, and makes a proper Excel table of it.", {Browser, Excel}, true, [] {
        return flow("", settings({samples(), text("url", "file:///{replace(folder, '\\', '/')}/shop.html"), text("table_is", "#prices"), text("out", "{folder}\\Web table.xlsx")}) + L{a("br.open", {{"url", "{url}"}, {"hidden", true}}), a("br.table", {{"el", "{table_is}"}}), a("br.close"), a("tb.clean", {{"numbers", true}}), a("xl.open", {{"how", "new"}, {"name", "web"}}), a("xl.write", {{"what", "table"}}), a("xl.table", {{"range", ""}, {"name", "Web"}}), a("xl.fit"), a("xl.save", {{"file", "{out}"}}), a("xl.close"), told("{len(data)} rows"), open("{out}")});
    });
    add("webform", "Web", "edit", "Fill in a web form for every row", "Puts a list on a work list, then fills in the form for each row: tried again when it fails, and the next run goes on where this one ended.", {Browser}, true, [] {
        return flow("The sample form is on your PC.",
                    settings({samples(), text("url", "file:///{replace(folder, '\\', '/')}/form.html"), text("list", "{folder}\\people.csv")}) +
                        L{a("csv.read", {{"file", "{list}"}}), a("wq.add", {{"list", "web form"}, {"table", "data"}, {"key", "Email"}, {"var", "new"}}), a("br.open", {{"url", "{url}"}, {"end", "close"}}), a("flow.repeat", {{"mode", "forever"}}), a("wq.next", {{"list", "web form"}, {"var", "row"}, {"empty", "break"}}), a("flow.try"), a("flow.retry", {{"n", 3}, {"wait", 2}}), a("br.form", {{"data", "row"}, {"in", "#f"}, {"send", "text=Save"}}), a("br.wait", {{"for", "text"}, {"text", "Saved: {row.Name}"}, {"timeout", 5}}), end(), a("wq.mark", {{"list", "web form"}, {"to", "done"}}), a("flow.catch"), a("wq.mark", {{"list", "web form"}, {"to", "failed"}, {"note", "{error}"}, {"tries", 2}}), end(), end(), a("br.shot", {{"file", "{folder}\\Form.png"}}), a("wq.info", {{"list", "web form"}, {"what", "failed"}, {"var", "bad"}}), told("{new} new, {bad} failed")});
    });
    add("portal", "Web", "lock", "Sign in and download a report", "Opens a page, signs in with a password from Windows' own vault, clicks to the report and saves it with the date in its name.", {Browser, Password}, false, [] {
        return flow("First put the password into Data › Passwords, and choose it in the third action. Pick the elements of your own page.",
                    settings({text("url", "https://example.com/login"), text("out", "{documents()}\\Reports")}) + L{a("br.open", {{"url", "{url}"}, {"profile", "portal"}}), a("flow.retry", {{"n", 2}, {"wait", 3}}), a("va.web", {{"entry", ""}, {"user", "input[type=email]"}, {"pass", "input[type=password]"}, {"send", "text=Sign in"}}), a("br.wait", {{"for", "gone"}, {"el", "input[type=password]"}, {"timeout", 20}}), end(), a("br.click", {{"el", "text=Reports"}, {"load", true}}), a("br.download", {{"el", "text=Download"}, {"dir", "{out}"}}), a("file.move", {{"from", "{file}"}, {"to", "{out}\\{now('yyyy-MM-dd')} {basename(file)}.{ext(file)}"}, {"over", true}}), told("The report is in {out}")}, {trigger("schedule", {{"when", "firstwork"}, {"at", "07:30"}})});
    });
    add("up", "Web", "globe", "Watch my websites", "Looks every five minutes whether your pages answer, and how fast. Tells you when one doesn't, and once when it's back.", {}, false, [] {
        return flow("", settings({text("sites", "https://example.com\nhttps://example.org"), text("log", "{documents()}\\Websites.csv")}) + L{each("site", "split(sites, '\n')"), a("flow.try"), a("flow.retry", {{"n", 2}, {"wait", 3}}), a("web.request", {{"url", "{site}"}, {"timeout", 15}, {"var", "answer"}}), end(), text("state", "up"), a("flow.catch"), text("state", "down"), end(), set("key", "'site_' + hash(site, 'md5')"), a("ini.read", {{"file", "{tempfolder()}\\keyrondo-sites.ini"}, {"section", "state"}, {"key", "{key}"}, {"def", "up"}, {"var", "was"}}), when("was != state"), told("{site} is {state}"), a("file.write", {{"path", "{log}"}, {"text", "{now('yyyy-MM-dd HH:mm')};{site};{state}\n"}, {"how", "append"}}), end(), a("ini.write", {{"file", "{tempfolder()}\\keyrondo-sites.ini"}, {"section", "state"}, {"key", "{key}"}, {"value", "{state}"}}), end()}, {trigger("every", {{"n", 5}, {"unit", "m"}})});
    });
    add("pages", "Web", "file", "Web pages into PDFs", "Saves a list of pages as PDFs, named after their titles, and joins them.", {Browser}, true, [] {
        return flow("", settings({samples(), text("list", "file:///{replace(folder, '\\', '/')}/shop.html\nfile:///{replace(folder, '\\', '/')}/form.html"), text("out", "{folder}\\Pages")}) + L{a("br.open", {{"url", "about:blank"}, {"hidden", true}}), each("url", "split(list, '\n')", true), a("br.go", {{"url", "{url}"}}), a("br.read", {{"what", "title"}, {"var", "title"}}), a("br.shot", {{"file", "{out}\\{safename(title)}.pdf"}}), end(), a("br.close"), a("pdf.join", {{"files", "{out}\\*.pdf"}, {"to", "{folder}\\All pages.pdf"}}), open("{folder}\\All pages.pdf")});
    });
    add("api", "Web", "download", "Data from a web service into Excel", "Asks a web service for JSON, takes the list out of it and adds it to a workbook.", {Excel}, true, [] {
        return flow("It works on a sample answer at first.",
                    settings({samples(), text("out", "{folder}\\From the web.xlsx")}) + L{off(a("web.request", {{"url", "https://example.com/items.json"}, {"var", "answer"}})), note("Turn the request on, and the sample below off"), text("answer", "{{\"items\": [{{\"name\": \"Chair\", \"price\": 45.5}}, {{\"name\": \"Desk\", \"price\": 310}}]}}"), a("json.read", {{"from", "text"}, {"text", "{answer}"}}), set("data", "table(json.items)"), a("xl.open", {{"how", "new"}, {"name", "api"}}), a("xl.write", {{"what", "table"}}), a("xl.fit"), a("xl.save", {{"file", "{out}"}}), a("xl.close"), told("{len(data)} rows"), open("{out}")});
    });

    // ================================================================================================ files
    add("downloads", "Files", "folder", "Tidy the Downloads folder", "Moves what's older than a week into folders by kind and month. Nothing is deleted.", {}, false, [] {
        return flow("", settings({text("from", "{downloads()}"), text("to", "{downloads()}\\Sorted"), set("days", "7")}) + L{a("fs.find", {{"folder", "{from}"}, {"older", "{days}"}, {"as", "list"}}), each("f", "files", true), set("x", "lower(ext(f))"), set("kind", "if(contains('|jpg|png|gif|jpeg|webp|', '|' + x + '|'), 'Pictures', if(contains('|pdf|docx|doc|txt|xlsx|pptx|csv|', '|' + x + '|'), 'Documents', if(contains('|zip|rar|7z|', '|' + x + '|'), 'Archives', if(contains('|exe|msi|', '|' + x + '|'), 'Programs', if(contains('|mp4|mp3|wav|mkv|mov|', '|' + x + '|'), 'Media', 'Other')))))"), set("dir", "to + '\\' + kind + '\\' + dateformat(filedate(f), 'yyyy-MM')"), a("fs.folder", {{"do", "make"}, {"path", "{dir}"}}), a("file.move", {{"from", "{f}"}, {"to", "{dir}\\{basename(f)}.{ext(f)}"}}), end(), told("{len(files)} files sorted")}, {trigger("schedule", {{"when", "week"}, {"day", "5"}, {"at", "17:00"}})});
    });
    add("filing", "Files", "search", "File documents by what's in them", "Reads every PDF in a folder and moves it to where it belongs: invoices, contracts, payslips, the rest.", {}, true, [] {
        return flow("Change the words and folders to yours.", settings({samples(), text("from", "{folder}\\inbox"), text("to", "{folder}\\Filed")}) + L{a("fs.find", {{"folder", "{from}"}, {"pattern", "*.pdf"}, {"as", "list"}}), each("f", "files", true), a("pdf.text", {{"file", "{f}"}}), set("t", "lower(text)"), when("contains(t, 'invoice') or contains(t, 'amount due')"), text("kind", "Invoices"), a("flow.elseif", {{"cond", cond("expr", {{"e", "contains(t, 'contract') or contains(t, 'agreement')"}})}}), text("kind", "Contracts"), a("flow.elseif", {{"cond", cond("expr", {{"e", "contains(t, 'payslip')"}})}}), text("kind", "Payroll"), orElse(), text("kind", "Other"), end(), a("fs.folder", {{"do", "make"}, {"path", "{to}\\{kind}"}}), a("file.move", {{"from", "{f}"}, {"to", "{to}\\{kind}\\{basename(f)}.pdf"}, {"over", true}}), a("file.write", {{"path", "{to}\\list.csv"}, {"text", "{now('yyyy-MM-dd HH:mm')};{basename(f)};{kind}\n"}, {"how", "append"}}), end(), told("{len(files)} documents filed")}, {trigger("file", {{"event", "new"}, {"filter", "*.pdf"}})});
    });
    add("zipbackup", "Files", "save", "Back up a folder, keep the last ten", "Packs a folder into an archive with the date in its name and removes the oldest ones.", {}, true, [] {
        return flow("", settings({samples(), text("from", "{folder}\\branches"), text("to", "{folder}\\Backups"), set("keep", "10")}) + L{a("fs.folder", {{"do", "make"}, {"path", "{to}"}}), a("zip.make", {{"from", "{from}"}, {"to", "{to}\\{basename(from)} {now('yyyy-MM-dd HH-mm')}.zip"}}), a("fs.find", {{"folder", "{to}"}, {"pattern", "*.zip"}, {"sort", "new"}, {"as", "list"}}), when("len(files) > keep"), each("f", "slice(files, keep, 1000)"), a("file.delete", {{"path", "{f}"}}), end(), end(), told("The backup is done")}, {trigger("schedule", {{"when", "workdays"}, {"at", "18:00"}})});
    });
    add("doubles", "Files", "copy", "A list of duplicate files", "Finds files with the same content in a folder and all below it. Only lists them: what goes is your decision.", {}, true, [] {
        return flow("", settings({samples()}) + L{a("fs.doubles", {{"folder", "{folder}"}}), when("len(duplicates) == 0"), told("There are no duplicates"), orElse(), a("tb.show", {{"table", "duplicates"}, {"title", "Duplicates"}}), end()});
    });
    add("convert", "Files", "refresh", "Turn what arrives into PDF", "Watches a folder: a Word document that lands there becomes a PDF, and the document goes into “Done”.", {Word}, true, [] {
        return flow("Turn its trigger on to watch the folder. Run by hand, it takes what is there.", settings({samples(), text("in", "{folder}\\To PDF")}) + L{a("fs.folder", {{"do", "make"}, {"path", "{in}\\Done"}}), a("fs.find", {{"folder", "{in}"}, {"pattern", "*.docx"}, {"as", "list"}}), each("f", "files", true), a("fs.wait", {{"path", "{f}"}, {"for", "exists"}, {"timeout", 10}}), a("wd.open", {{"file", "{f}"}, {"readonly", true}, {"name", "doc"}}), a("wd.save", {{"doc", "doc"}, {"file", "{in}\\{basename(f)}.pdf"}}), a("wd.close", {{"doc", "doc"}}), a("file.move", {{"from", "{f}"}, {"to", "{in}\\Done\\{basename(f)}.docx"}, {"over", true}}), end()}, {trigger("file", {{"event", "new"}, {"filter", "*.docx"}})});
    });
    add("rename", "Files", "edit", "Rename with date and number", "Shows first what the new names would be, asks, and only then renames.", {}, true, [] {
        return flow("", settings({samples(), text("in", "{folder}\\inbox")}) + L{a("fs.rename", {{"folder", "{in}"}, {"pattern", "*.pdf"}, {"to", "{date} scan {n}.{ext}"}, {"test", true}, {"var", "plan"}}), a("tb.show", {{"table", "plan"}, {"title", "These would be renamed"}}), a("sys.message", {{"title", "Rename"}, {"text", "Rename {len(plan)} files?"}, {"buttons", "yesno"}, {"var", "yes"}}), when("yes == 'yes'"), a("fs.rename", {{"folder", "{in}"}, {"pattern", "*.pdf"}, {"to", "{date} scan {n}.{ext}"}}), end()});
    });

    // =================================================================================================== PC
    add("health", "This PC", "activity", "Report on this PC", "Drives, programs, network and services on one page, as HTML and as a PDF.", {Browser}, false, [] {
        return flow("", settings({text("out", "{documents()}\\PC report")}) + L{a("sy.list", {{"what", "drive"}, {"var", "drives"}}), a("sy.list", {{"what", "net"}, {"var", "net"}}), a("sc.run", {{"lang", "powershell"}, {"src", "Get-Process | Sort-Object WorkingSet64 -Descending | Select-Object -First 12 Name, @{n='MB';e={[math]::Round($_.WorkingSet64/1MB)}} | ConvertTo-Json | Out-Host\n$os = Get-CimInstance Win32_OperatingSystem\nGive \"windows\" $os.Caption\nGive \"booted\" $os.LastBootUpTime.ToString('yyyy-MM-dd HH:mm')"}, {"var", "json_text"}}), set("top", "table(fromjson(json_text))"), a("file.write", {{"path", "{out}\\report.html"}, {"how", "replace"}, {"text", "<meta charset=utf-8><style>body{{font:15px Segoe UI;max-width:860px;margin:40px auto}}table{{border-collapse:collapse}}td,th{{padding:5px 14px;border-bottom:1px solid #ccc;text-align:left}}</style><h1>{env('COMPUTERNAME')}</h1><p>{windows}, started {booted}</p><h2>Drives</h2>{htmltable(drives)}<h2>Network</h2>{htmltable(net)}<h2>Biggest programs</h2>{htmltable(top)}"}}), a("br.open", {{"url", "file:///{replace(out, '\\', '/')}/report.html"}, {"hidden", true}}), a("br.shot", {{"file", "{out}\\report.pdf"}}), a("br.close"), open("{out}\\report.pdf")}, {trigger("schedule", {{"when", "week"}, {"day", "1"}, {"at", "08:30"}})});
    });
    add("workspace", "This PC", "grid", "Start my workspace", "Opens the programs you work with and puts every window where it belongs.", {}, false, [] {
        return flow("One line for each window: which one, where, and what to start when it isn't open.", L{a("win.arrange", {{"list", "exe:notepad.exe = topright | notepad.exe\nexe:explorer.exe class:CabinetWClass = bottomright | explorer.exe\nexe:msedge.exe = left | msedge.exe"}}), told("Ready")}, {trigger("hotkey", {{"keys", "Ctrl+Alt+W"}})});
    });
    add("service", "This PC", "gears", "Keep a service running", "Looks every few minutes whether a Windows service runs, starts it again and tells you.", {}, false, [] {
        return flow("Starting services needs Keyrondo as administrator.", settings({text("name", "Spooler")}) + L{when(cond("service", {{"name", "{name}"}}, true)), a("flow.retry", {{"n", 3}, {"wait", 5}}), a("sy.service", {{"name", "{name}"}, {"do", "start"}}), end(), told("{name} had stopped and was started again"), end()}, {trigger("every", {{"n", 5}, {"unit", "m"}})});
    });
    add("space", "This PC", "warning", "Warn when a drive is full", "Says so when less than 15 % of a drive is free, and what the biggest files in Downloads are.", {}, false, [] {
        return flow("", settings({set("limit", "15")}) + L{a("sy.list", {{"what", "drive"}, {"var", "drives"}}), each("d", "drives"), when("d['Free percent'] < limit"), a("fs.find", {{"folder", "{downloads()}"}, {"sub", true}, {"sort", "big"}, {"as", "list"}}), told("{d.Drive} has only {d['Free GB']} GB left. The biggest in Downloads: {join(slice(files, 0, 3), ', ')}"), end(), end()}, {trigger("schedule", {{"when", "workdays"}, {"at", "10:00"}})});
    });

    // ============================================================================================ clipboard
    add("sqlin", "Clipboard", "list", "A column into an SQL list", "Copy a column, press the key, paste ('a', 'b', 'c').", {}, false, [] {
        return flow("", L{set("items", "unique(split(trim(replace(clipboard, '\r', '')), '\n'))"), a("clip.set", {{"text", "('{join(items, \"', '\")}')"}}), a("sys.osd", {{"text", "{len(items)} values, ready to paste"}, {"ms", 1500}})}, {trigger("hotkey", {{"keys", "Ctrl+Alt+Q"}})});
    });
    add("pypath", "Clipboard", "terminal", "A path for code", "Turns a copied Windows path into a string for Python or JavaScript.", {}, false, [] {
        return flow("", L{set("p", "replace(replace(trim(clipboard), '\"', ''), '\\', '/')"), a("clip.set", {{"text", "\"{p}\""}}), a("sys.osd", {{"text", "\"{p}\""}, {"ms", 1500}})}, {trigger("hotkey", {{"keys", "Ctrl+Alt+P"}})});
    });
    add("mdtable", "Clipboard", "grid", "Cells into Markdown or HTML", "Copy cells in Excel, choose how you want them, paste anywhere.", {}, false, [] {
        return flow("", L{a("tb.parse", {{"text", "{clipboard()}"}}), a("ask.choice", {{"title", "As what?"}, {"items", "Markdown\nHTML\nCSV\nJSON\nText in columns"}, {"var", "kind"}}), set("as", "get(map('Markdown', 'md', 'HTML', 'html', 'CSV', 'csv', 'JSON', 'json'), kind, 'text')"), when("as == 'md'"), a("tb.text", {{"as", "md"}}), a("flow.elseif", {{"cond", cond("expr", {{"e", "as == 'html'"}})}}), a("tb.text", {{"as", "html"}}), a("flow.elseif", {{"cond", cond("expr", {{"e", "as == 'csv'"}})}}), a("tb.text", {{"as", "csv"}}), a("flow.elseif", {{"cond", cond("expr", {{"e", "as == 'json'"}})}}), a("tb.text", {{"as", "json"}}), orElse(), a("tb.text", {{"as", "text"}}), end(), a("clip.set", {{"text", "{text}"}}), a("sys.osd", {{"text", "{len(data)} rows as {kind}"}, {"ms", 1500}})}, {trigger("hotkey", {{"keys", "Ctrl+Alt+M"}})});
    });
    add("tidytext", "Clipboard", "text", "Tidy the selected text", "Takes double spaces, broken lines and odd quotes out of the selection and pastes it back.", {}, false, [] {
        return flow("", L{a("clip.copy", {{"var", "t"}}), set("t", "replace(replace(replace(t, '“', '\"'), '”', '\"'), '’', \"'\")"), set("t", "replace(t, '\r', '')"), a("tx.replace", {{"text", "{t}"}, {"find", "(?<!\\n)\\n(?!\\n)"}, {"with", " "}, {"how", "regex"}, {"var", "t"}}), a("tx.replace", {{"text", "{t}"}, {"find", "[ \\t]{2,}"}, {"with", " "}, {"how", "regex"}, {"var", "t"}}), a("text.type", {{"text", "{trim(t)}"}, {"how", "paste"}})}, {trigger("hotkey", {{"keys", "Ctrl+Alt+T"}})});
    });
    add("clipxl", "Clipboard", "grid", "The clipboard into a workbook", "Whatever table was copied, from a page, a mail or a program, becomes an Excel table with today's date.", {Excel}, false, [] {
        return flow("", settings({text("out", "{documents()}\\Clipboard {now('yyyy-MM-dd HH-mm')}.xlsx")}) + L{a("tb.parse", {{"text", "{clipboard()}"}}), a("tb.clean", {{"numbers", true}}), a("xl.open", {{"how", "new"}, {"name", "clip"}}), a("xl.write", {{"what", "table"}}), a("xl.table", {{"range", ""}, {"name", "Clipboard"}}), a("xl.fit"), a("xl.save", {{"file", "{out}"}}), a("xl.close"), open("{out}")}, {trigger("hotkey", {{"keys", "Ctrl+Alt+X"}})});
    });

    // ============================================================================================= programs
    add("typein", "Programs", "keyboard", "Type a list into another program", "Fills in the boxes of a program that knows no import, one row after the other, with a work list that remembers what is done.", {}, true, [] {
        return flow("Pick the boxes and the button of your own program. Nothing is typed blindly: it waits until every box is there.", settings({samples(), text("list", "{folder}\\people.csv"), text("program", "My program")}) + L{a("csv.read", {{"file", "{list}"}}), a("wq.add", {{"list", "typing in"}, {"table", "data"}, {"key", "Email"}}), a("win.wait", {{"win", "{program}"}, {"focus", true}}), a("flow.repeat", {{"mode", "forever"}}), a("wq.next", {{"list", "typing in"}, {"var", "row"}, {"empty", "break"}}), a("flow.try"), a("el.set", {{"win", "{program}"}, {"name", "Name"}, {"text", "{row.Name}"}}), a("el.set", {{"win", "{program}"}, {"name", "Company"}, {"text", "{row.Company}"}}), a("el.set", {{"win", "{program}"}, {"name", "Email"}, {"text", "{row.Email}"}}), a("ui.click", {{"win", "{program}"}, {"name", "Save"}}), a("wq.mark", {{"list", "typing in"}}), a("flow.catch"), a("wq.mark", {{"list", "typing in"}, {"to", "failed"}, {"note", "{error}"}}), end(), end(), a("wq.info", {{"list", "typing in"}, {"what", "table"}, {"var", "result"}}), a("tb.show", {{"table", "result"}, {"title", "How it went"}})});
    });
    add("grid", "Programs", "grid", "A list out of a program into Excel", "Reads the list in a window, such as Explorer's, as a table and saves it.", {Excel}, false, [] {
        return flow("", settings({text("program", "exe:explorer.exe class:CabinetWClass"), text("out", "{documents()}\\List.xlsx")}) + L{a("el.table", {{"win", "{program}"}, {"type", "List"}}), a("xl.open", {{"how", "new"}, {"name", "list"}}), a("xl.write", {{"what", "table"}}), a("xl.fit"), a("xl.save", {{"file", "{out}"}}), a("xl.close"), open("{out}")});
    });
    add("lookup", "Programs", "search", "Look up what's selected", "Select an order number anywhere and press the key: the row from your workbook or list appears on the screen.", {}, true, [] {
        return flow("", settings({samples(), text("list", "{folder}\\orders.csv"), text("key", "Id")}) + L{a("clip.copy", {{"var", "what"}}), a("csv.read", {{"file", "{list}"}}), a("tb.filter", {{"where", "row[key] == trim(what)"}, {"var", "found"}}), when("len(found) == 0"), a("sys.osd", {{"text", "“{trim(what)}” isn't in the list"}, {"ms", 2000}}), orElse(), set("r", "first(found)"), a("sys.osd", {{"text", "{r.Customer}\n{r.Qty} × {r.Item}, due {r.Due}, paid: {r.Paid}"}, {"ms", 5000}}), end()}, {trigger("hotkey", {{"keys", "Ctrl+Alt+L"}})});
    });

    // ============================================================================================== scripts
    add("pyexcel", "Scripts", "terminal", "Python in the middle of a flow", "Reads a list, lets Python work out statistics, and writes the result into a workbook.", {Excel, Python}, true, [] {
        return flow("The script gets the table as a list of records and gives its result back as JSON.", settings({samples(), text("list", "{folder}\\orders.csv"), text("out", "{folder}\\Statistics.xlsx")}) + L{a("csv.read", {{"file", "{list}"}}), a("sc.run", {{"lang", "python"}, {"give", "data"}, {"src", "import json, statistics\ngroups = {}\nfor r in data:\n    groups.setdefault(r['Region'], []).append(float(r['Qty']) * float(r['Price']))\nout = [{'Region': k, 'Orders': len(v), 'Average': round(statistics.mean(v), 2), 'Median': round(statistics.median(v), 2), 'Biggest': max(v)} for k, v in sorted(groups.items())]\nGive('result', json.dumps(out))\nOut(len(out), 'regions')"}}), set("stats", "table(fromjson(result))"), a("xl.open", {{"how", "new"}, {"name", "stats"}}), a("xl.write", {{"what", "table"}, {"table", "stats"}}), a("xl.fit"), a("xl.save", {{"file", "{out}"}}), a("xl.close"), told("{output}"), open("{out}")});
    });
    add("psreport", "Scripts", "terminal", "PowerShell results as a table", "Runs PowerShell, turns what it finds into a table and saves it as CSV.", {}, true, [] {
        return flow("", settings({samples(), text("out", "{folder}\\Services.csv")}) + L{a("sc.run", {{"lang", "powershell"}, {"src", "Get-Service | Where-Object Status -eq 'Running' | Select-Object Name, DisplayName, @{n='Start';e={$_.StartType.ToString()}} | ConvertTo-Json"}}), set("data", "table(fromjson(output))"), a("tb.sort", {{"by", "Name"}}), a("csv.write", {{"file", "{out}"}}), a("tb.show", {{"title", "Running services"}})});
    });
    add("ahkoffice", "Scripts", "bolt", "AutoHotkey works, Keyrondo sums up", "AutoHotkey asks for a few numbers in its own window and hands them to the flow, which writes them into Excel.", {Excel, Ahk}, true, [] {
        return flow("", settings({samples(), text("out", "{folder}\\Numbers.xlsx")}) + L{a("sc.run", {{"lang", "ahk2"}, {"timeout", 600}, {"src", "sum := 0\nnumbers := \"\"\nLoop 3 {\n    box := InputBox(\"Number \" A_Index \" of 3\", \"Numbers\")\n    if (box.Result != \"OK\")\n        ExitApp(1)\n    numbers .= (numbers = \"\" ? \"\" : \",\") box.Value\n    sum += IsNumber(box.Value) ? box.Value : 0\n}\nGive(\"numbers\", numbers)\nGive(\"total\", sum)"}}), set("rows", "split(numbers, ',')"), a("tb.make", {{"cols", "Number"}, {"rows", "{join(rows, '\n')}"}}), a("xl.open", {{"how", "new"}, {"name", "numbers"}}), a("xl.write", {{"what", "table"}}), a("xl.write", {{"range", "A{len(rows) + 2}"}, {"text", "{total}"}}), a("xl.format", {{"range", "A{len(rows) + 2}"}, {"bold", "on"}}), a("xl.save", {{"file", "{out}"}}), a("xl.close"), open("{out}")});
    });
    add("callme", "Scripts", "globe", "Let other programs start a flow", "Gives a flow a web address on this PC. A script, a shortcut or another program calls it, sends data and gets the result.", {}, false, [] {
        return flow("Turn the trigger on: its address is shown below it. Add &wait=1 to get the result.", L{set("name", "default(get(query, 'name', ''), 'stranger')"), a("eg.log", {{"text", "Called by {name}"}}), a("flow.return", {{"value", "map('hello', name, 'time', now('HH:mm'))"}})}, {trigger("hook", {{"name", "hello"}})});
    });
    return r;
}
}  // namespace

const QVector<Recipe> &recipes() {
    static const QVector<Recipe> r = build();
    return r;
}

QStringList recipeCategories() {
    QStringList l;
    for (const Recipe &r : recipes())
        if (!l.contains(r.cat)) l << r.cat;
    return l;
}

QStringList missing(const Recipe &r) {
    static QHash<QString, bool> there;
    QStringList l;
    for (const QString &n : r.needs) {
        if (!there.contains(n)) {
            bool ok = true;
            if (n == QLatin1String("Excel") || n == QLatin1String("Word") || n == QLatin1String("PowerPoint") || n == QLatin1String("Outlook")) ok = Com::installed((n + QStringLiteral(".Application")).toLatin1().constData());
            else if (n == QLatin1String("Browser")) ok = !Cdp::Browser::find({}).isEmpty();
            else if (n == QLatin1String("AutoHotkey")) ok = !Scripts::lang(QStringLiteral("ahk2")).program.isEmpty();
            else if (n == QLatin1String("Python")) ok = !Scripts::lang(QStringLiteral("python")).program.isEmpty();
            there.insert(n, ok);
        }
        if (!there.value(n)) l << n;
    }
    return l;
}
