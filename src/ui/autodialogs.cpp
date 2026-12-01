#include "ui/autodialogs.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateEdit>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScreen>
#include <QScrollArea>
#include <QShortcut>
#include <QVBoxLayout>

#include "engine/winutil.h"
#include "ui/theme.h"

// ---------------------------------------------------------------------------------------------- TableView
namespace {
class Cell : public QTableWidgetItem {  // numbers sort as numbers
public:
    explicit Cell(const QVariant &v) : QTableWidgetItem(Expr::toStr(v)), m_v(v) {
        if (v.typeId() == QMetaType::Double) setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }
    bool operator<(const QTableWidgetItem &o) const override { return Tables::compare(m_v, static_cast<const Cell &>(o).m_v) < 0; }

private:
    QVariant m_v;
};
}  // namespace

TableView::TableView(QWidget *parent) : QWidget(parent) {
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(6);
    auto *h = new QHBoxLayout;
    m_find = new QLineEdit;
    m_find->setPlaceholderText(QStringLiteral("Search"));
    m_find->setClearButtonEnabled(true);
    m_count = Theme::dim({});
    auto *cp = Theme::iconButton(QStringLiteral("copy"), QStringLiteral("Copy what's chosen, or all (Ctrl+C)"), 14);
    auto *ex = Theme::iconButton(QStringLiteral("export"), QStringLiteral("Save as CSV…"), 14);
    h->addWidget(m_find, 1);
    h->addWidget(m_count);
    h->addWidget(cp);
    h->addWidget(ex);
    l->addLayout(h);
    m_w = new QTableWidget;
    m_w->setAccessibleName(QStringLiteral("Table"));
    m_w->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_w->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_w->setAlternatingRowColors(true);
    m_w->verticalHeader()->setDefaultSectionSize(26);
    m_w->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_w->horizontalHeader()->setMaximumSectionSize(420);
    m_w->setSortingEnabled(true);
    m_w->setWordWrap(false);
    l->addWidget(m_w, 1);
    connect(m_find, &QLineEdit::textChanged, this, &TableView::filter);
    connect(cp, &QToolButton::clicked, this, &TableView::copy);
    connect(ex, &QToolButton::clicked, this, [this] {
        const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Save"), QStringLiteral("table.csv"), QStringLiteral("CSV (*.csv)"));
        QSaveFile x(f);
        if (!f.isEmpty() && x.open(QIODevice::WriteOnly)) x.write("\xEF\xBB\xBF" + m_t.toCsv().toUtf8()), x.commit();
    });
    auto *sc = new QShortcut(QKeySequence::Copy, m_w);
    sc->setContext(Qt::WidgetShortcut);
    connect(sc, &QShortcut::activated, this, &TableView::copy);
    connect(m_w, &QTableWidget::cellDoubleClicked, this, &TableView::picked);
    setMany(true);
}

void TableView::setMany(bool on) { m_w->setSelectionMode(on ? QAbstractItemView::ExtendedSelection : QAbstractItemView::SingleSelection); }

void TableView::set(const Table &t) {
    m_t = t;
    m_w->setSortingEnabled(false);
    m_w->clear();
    const int n = qMin(int(t.rows.size()), 20000);
    m_w->setColumnCount(int(t.cols.size()));
    m_w->setRowCount(n);
    m_w->setHorizontalHeaderLabels(t.cols);
    for (int r = 0; r < n; ++r)
        for (int c = 0; c < t.cols.size(); ++c) {
            auto *i = new Cell(t.at(r, c));
            if (!c) i->setData(Qt::UserRole, r);
            m_w->setItem(r, c, i);
        }
    m_w->resizeColumnsToContents();
    m_w->horizontalHeader()->setStretchLastSection(true);
    m_w->setSortingEnabled(true);
    m_w->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
    filter();
}

void TableView::filter() {
    const QStringList words = m_find->text().toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    int seen = 0;
    for (int r = 0; r < m_w->rowCount(); ++r) {
        QString hay;
        for (int c = 0; c < m_w->columnCount(); ++c)
            if (const auto *i = m_w->item(r, c)) hay += i->text().toLower() + QLatin1Char(' ');
        bool ok = true;
        for (const QString &w : words) ok &= hay.contains(w);
        m_w->setRowHidden(r, !ok);
        seen += ok;
    }
    m_count->setText(seen == m_t.rows.size() ? QStringLiteral("%1 rows").arg(seen) : QStringLiteral("%1 of %2 rows").arg(seen).arg(m_t.rows.size()));
}

QList<int> TableView::chosen() const {
    QList<int> l;
    for (const QModelIndex &i : m_w->selectionModel()->selectedRows())
        if (const auto *x = m_w->item(i.row(), 0)) l << x->data(Qt::UserRole).toInt();
    std::sort(l.begin(), l.end());
    return l;
}

void TableView::copy() {
    QList<int> l = chosen();
    Table t;
    t.cols = m_t.cols;
    if (l.isEmpty())
        for (int i = 0; i < m_t.rows.size(); ++i) l << i;
    for (const int i : l)
        if (i < m_t.rows.size()) t.rows.append(m_t.rows[i]);
    QApplication::clipboard()->setText(t.toCsv(QStringLiteral("\t")));
}

TableDialog::TableDialog(const QString &title, const Table &t, QWidget *parent) : QDialog(parent) {
    setWindowTitle(title);
    resize(820, 520);
    auto *l = new QVBoxLayout(this);
    auto *v = new TableView;
    v->set(t);
    l->addWidget(v);
}

// ------------------------------------------------------------------------------------------------ AskForm
AskForm::AskForm(const QString &fields, QWidget *parent) : QWidget(parent) {
    auto *f = new QFormLayout(this);
    f->setContentsMargins(0, 0, 0, 0);
    f->setSpacing(10);
    f->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    for (const QString &line : fields.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        static const QRegularExpression re(QStringLiteral("^\\s*(.+?)\\s*(?::\\s*(text|long|number|date|choice|check|file|folder|password)\\b\\s*([^=]*?))?\\s*(?:=\\s*(.*))?$"), QRegularExpression::CaseInsensitiveOption);
        const auto m = re.match(line);
        if (!m.hasMatch()) continue;
        QString name = m.captured(1).trimmed();
        if (name.endsWith(QLatin1Char(':'))) name.chop(1);
        const bool must = name.endsWith(QLatin1Char('*'));
        if (must) name = name.chopped(1).trimmed();
        const QString kind = m.captured(2).toLower(), more = m.captured(3).trimmed(), def = m.captured(4).trimmed();
        QWidget *w = nullptr;
        std::function<QVariant()> get;
        if (kind == QLatin1String("long")) {
            auto *e = new QPlainTextEdit(def);
            e->setTabChangesFocus(true);
            e->setFixedHeight(90);
            w = e;
            get = [e] { return QVariant(e->toPlainText()); };
        } else if (kind == QLatin1String("check")) {
            auto *e = new QCheckBox;
            e->setChecked(def == QLatin1String("yes") || def == QLatin1String("true") || def == QLatin1String("1"));
            w = e;
            get = [e] { return QVariant(e->isChecked()); };
        } else if (kind == QLatin1String("choice")) {
            auto *e = new QComboBox;
            for (const QString &o : more.split(QLatin1Char('|'), Qt::SkipEmptyParts)) e->addItem(o.trimmed());
            if (!def.isEmpty()) e->setCurrentText(def);
            w = e;
            get = [e] { return QVariant(e->currentText()); };
        } else if (kind == QLatin1String("date")) {
            auto *e = new QDateEdit;
            e->setCalendarPopup(true);
            bool ok = false;
            const QDateTime d = Dates::parse(def, &ok);
            e->setDate(ok ? d.date() : QDate::currentDate());
            w = e;
            get = [e] { return QVariant(e->date().toString(Qt::ISODate)); };
        } else if (kind == QLatin1String("file") || kind == QLatin1String("folder")) {
            auto *box = new QWidget;
            auto *h = new QHBoxLayout(box);
            h->setContentsMargins(0, 0, 0, 0);
            auto *e = new QLineEdit(def);
            auto *b = Theme::iconButton(QStringLiteral("folder"), QStringLiteral("Browse…"), 14);
            h->addWidget(e, 1);
            h->addWidget(b);
            const bool dir = kind == QLatin1String("folder");
            QObject::connect(b, &QToolButton::clicked, box, [box, e, dir] {
                const QString p = dir ? QFileDialog::getExistingDirectory(box, QStringLiteral("Choose a folder"), e->text()) : QFileDialog::getOpenFileName(box, QStringLiteral("Choose a file"), e->text());
                if (!p.isEmpty()) e->setText(QDir::toNativeSeparators(p));
            });
            w = box;
            get = [e] { return QVariant(e->text().trimmed()); };
        } else {
            auto *e = new QLineEdit(def);
            if (kind == QLatin1String("password")) e->setEchoMode(QLineEdit::Password);
            w = e;
            const bool num = kind == QLatin1String("number");
            get = [e, num]() -> QVariant {
                if (!num) return e->text();
                bool ok = false;
                const double d = QLocale().toDouble(e->text(), &ok);
                return ok ? QVariant(d) : QVariant(e->text().toDouble());
            };
        }
        w->setAccessibleName(name);
        f->addRow(name + (must ? QStringLiteral(" *") : QString()), w);
        m_get.append({name, must, get});
    }
}

QVariantMap AskForm::values() const {
    QVariantMap m;
    for (const One &o : m_get) m.insert(o.name, o.get());
    return m;
}

QString AskForm::missing() const {
    for (const One &o : m_get)
        if (o.must && Expr::toStr(o.get()).trimmed().isEmpty()) return o.name;
    return {};
}

bool answerMore(const std::shared_ptr<AskRequest> &r, QWidget *parent) {
    const QJsonObject &w = r->what;
    const QString kind = w.value("kind").toString(), title = w.value("title").toString();
    if (kind != QLatin1String("form") && kind != QLatin1String("table") && kind != QLatin1String("file")) return false;
    const auto reply = [r](const QVariant &v) {
        r->reply = v;
        r->done.set();
    };
    if (kind == QLatin1String("file")) {
        const QString what = w.value("what").toString(), filter = w.value("filter").toString();
        auto *d = new QFileDialog(parent, title);
        d->setAttribute(Qt::WA_DeleteOnClose);
        d->setWindowFlag(Qt::WindowStaysOnTopHint);
        if (what == QLatin1String("folder")) {
            d->setFileMode(QFileDialog::Directory);
            d->setOption(QFileDialog::ShowDirsOnly);
        } else {
            d->setAcceptMode(what == QLatin1String("save") ? QFileDialog::AcceptSave : QFileDialog::AcceptOpen);
            d->setFileMode(what == QLatin1String("save") ? QFileDialog::AnyFile : what == QLatin1String("many") ? QFileDialog::ExistingFiles : QFileDialog::ExistingFile);
            if (!filter.trimmed().isEmpty()) d->setNameFilter(filter);
        }
        QObject::connect(d, &QFileDialog::filesSelected, d, [reply, what](const QStringList &l) {
            if (what == QLatin1String("many")) {
                QVariantList v;
                for (const QString &s : l) v << QDir::toNativeSeparators(s);
                reply(v);
            } else reply(l.isEmpty() ? QVariant() : QVariant(QDir::toNativeSeparators(l.first())));
        });
        QObject::connect(d, &QDialog::rejected, d, [reply] { reply({}); });
        QObject::connect(d, &QObject::destroyed, [r] { r->done.set(); });
        auto *poll = new QTimer(d);
        QObject::connect(poll, &QTimer::timeout, d, [r, d] {
            if (r->cancelled) d->close();
        });
        poll->start(200);
        d->show();
        Win::activate(Win::Hwnd(d->winId()));
        return true;
    }
    auto *d = new QDialog(parent, Qt::Dialog | Qt::WindowStaysOnTopHint);
    d->setAttribute(Qt::WA_DeleteOnClose);
    auto *l = new QVBoxLayout(d);
    l->setSpacing(12);
    auto *buttons = new QDialogButtonBox;
    if (kind == QLatin1String("form")) {
        d->setWindowTitle(w.value("macro").toString().isEmpty() ? QStringLiteral("Keyrondo") : w.value("macro").toString());
        auto *t = new QLabel(title);
        t->setWordWrap(true);
        t->setStyleSheet(QStringLiteral("font-size: 15px; font-weight: 600;"));
        l->addWidget(t);
        auto *f = new AskForm(w.value("fields").toString());
        if (f->fields() > 10) {
            auto *s = new QScrollArea;
            s->setWidgetResizable(true);
            s->setWidget(f);
            s->setMinimumHeight(420);
            l->addWidget(s, 1);
        } else l->addWidget(f);
        auto *bad = new QLabel;
        bad->setProperty("error", true);
        bad->hide();
        l->addWidget(bad);
        d->setMinimumWidth(460);
        auto *ok = buttons->addButton(QStringLiteral("OK"), QDialogButtonBox::AcceptRole);
        buttons->addButton(QStringLiteral("Cancel"), QDialogButtonBox::RejectRole);
        ok->setDefault(true);
        QObject::connect(buttons, &QDialogButtonBox::accepted, d, [reply, f, bad, d] {
            if (const QString m = f->missing(); !m.isEmpty()) {
                bad->setText(QStringLiteral("“%1” is needed").arg(m));
                bad->show();
                return;
            }
            reply(f->values());
            d->close();
        });
    } else {
        d->setWindowTitle(title);
        d->resize(820, 520);
        const Table t = Table::fromCsv(w.value("csv").toString(), QStringLiteral(","), true);
        auto *v = new TableView;
        v->set(t);
        l->addWidget(v, 1);
        if (w.value("choose").toBool()) {
            const bool many = w.value("many").toBool();
            v->setMany(many);
            auto *ok = buttons->addButton(QStringLiteral("OK"), QDialogButtonBox::AcceptRole);
            buttons->addButton(QStringLiteral("Cancel"), QDialogButtonBox::RejectRole);
            ok->setDefault(true);
            const auto done = [reply, v, d] {
                QVariantList x;
                for (const int i : v->chosen()) x << i;
                if (x.isEmpty()) return;
                reply(x);
                d->close();
            };
            QObject::connect(buttons, &QDialogButtonBox::accepted, d, done);
            if (!many) QObject::connect(v, &TableView::picked, d, done);
        } else {
            buttons->addButton(QStringLiteral("Close"), QDialogButtonBox::AcceptRole)->setDefault(true);
            QObject::connect(buttons, &QDialogButtonBox::accepted, d, [reply, d] {
                reply(true);
                d->close();
            });
        }
    }
    QObject::connect(buttons, &QDialogButtonBox::rejected, d, &QDialog::reject);
    QObject::connect(d, &QDialog::rejected, d, [r] { r->done.set(); });
    l->addWidget(buttons);
    auto *poll = new QTimer(d);  // the flow was stopped meanwhile
    QObject::connect(poll, &QTimer::timeout, d, [r, d] {
        if (r->cancelled) d->close();
    });
    poll->start(200);
    QObject::connect(d, &QObject::destroyed, [r] { r->done.set(); });
    d->show();
    d->raise();
    Win::activate(Win::Hwnd(d->winId()));
    return true;
}

// --------------------------------------------------------------------------------------------- ProgressBox
ProgressBox::ProgressBox(Engine *e) : FloatFrame(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus), m_e(e) {
    setObjectName(QStringLiteral("hud"));
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(16, 12, 16, 14);
    l->setSpacing(6);
    auto *h = new QHBoxLayout;
    m_title = new QLabel;
    m_title->setStyleSheet(QStringLiteral("font-weight: 600;"));
    auto *stop = Theme::iconButton(QStringLiteral("stop"), QStringLiteral("Stop the flow"), 13);
    h->addWidget(m_title, 1);
    h->addWidget(stop);
    l->addLayout(h);
    m_text = Theme::dim({});
    l->addWidget(m_text);
    m_bar = new QProgressBar;
    m_bar->setTextVisible(false);
    m_bar->setFixedHeight(8);
    l->addWidget(m_bar);
    setFixedWidth(340);
    connect(stop, &QToolButton::clicked, this, [this] { m_e->stopRun(m_run); });
    m_timer.setInterval(250);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        if (m_e->run(m_run)) return;
        m_timer.stop();
        hide();
    });
}

void ProgressBox::say(const QJsonObject &r) {
    const quint64 run = quint64(r.value("run").toDouble());
    const double of = r.value("of").toDouble();
    const auto x = m_e->run(run);
    if (!x || of <= 0) {
        if (run == m_run) hide();
        return;
    }
    m_run = run;
    m_title->setText(x->prog ? x->prog->name : QString());
    m_text->setText(r.value("text").toString() + QStringLiteral("   %1 / %2").arg(r.value("done").toDouble()).arg(of));
    m_bar->setRange(0, 1000);
    m_bar->setValue(int(qBound(0.0, r.value("done").toDouble() / of, 1.0) * 1000));
    if (!isVisible()) {
        adjustSize();
        const QRect s = QGuiApplication::primaryScreen()->availableGeometry();
        move(s.right() - width() - 16, s.bottom() - height() - 16);
        show();
    }
    m_timer.start();
}
