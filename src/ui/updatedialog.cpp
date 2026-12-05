#include "ui/updatedialog.h"

#include <QCheckBox>
#include <QCloseEvent>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QProcess>
#include <QPointer>
#include <QThreadPool>
#include <QVBoxLayout>

#include "ui/theme.h"
#include "version.h"

QString defaultUpdateSource() {
    QString v;
    return Updater::classify(QStringLiteral(EG_UPDATE_SOURCE), &v) == Updater::Folder ? QDir::toNativeSeparators(v) : v;
}

QString updateSource(const Library *lib) {
    const QString s = lib->setting(QStringLiteral("updateSource")).toString().trimmed();
    return s.isEmpty() ? defaultUpdateSource() : s;
}

UpdateDialog::UpdateDialog(Library *lib, const Hooks &h, QWidget *parent) : QDialog(parent), m_lib(lib), m_h(h) {
    setWindowTitle(QStringLiteral("Keyrondo updates"));
    setMinimumWidth(580);
    auto *l = new QVBoxLayout(this);
    l->setSpacing(10);
    auto *head = new QLabel(Theme::rich(QStringLiteral("<span style='font-size:15px; font-weight:600'>Keyrondo %1</span>&nbsp;&nbsp;<span style='color:DIM'>%2</span>").arg(Updater::current(), Updater::installedDir().isEmpty() ? QStringLiteral("portable copy") : QStringLiteral("installed"))));
    l->addWidget(head);
    m_status = new QLabel;
    m_status->setWordWrap(true);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    l->addWidget(m_status);
    m_notes = new QPlainTextEdit;
    m_notes->setReadOnly(true);
    m_notes->setMaximumHeight(160);
    m_notes->hide();
    l->addWidget(m_notes);
    m_bar = new QProgressBar;
    m_bar->setRange(0, 1000);
    m_bar->hide();
    l->addWidget(m_bar);

    auto *g = new QGroupBox(QStringLiteral("Where updates come from"));
    auto *gl = new QVBoxLayout(g);
    auto *r = new QHBoxLayout;
    m_src = new QLineEdit(updateSource(lib));
    m_src->setPlaceholderText(QStringLiteral("owner/repo on GitHub, https://…/latest.json, or a folder"));
    auto *browse = new QPushButton(QStringLiteral("Folder…"));
    auto *standard = new QPushButton(QStringLiteral("Standard"));
    browse->setAutoDefault(false);
    standard->setAutoDefault(false);
    r->addWidget(m_src, 1);
    r->addWidget(browse);
    r->addWidget(standard);
    gl->addLayout(r);
    gl->addWidget(Theme::dim(QStringLiteral("owner/repo on GitHub, the address of a latest.json, or a folder with installers.\nAn installer from the internet has to match its SHA-256, or it isn't started.")));
    auto *autoCheck = new QCheckBox(QStringLiteral("Look for updates by itself, at the start and once a day"));
    autoCheck->setChecked(lib->setting(QStringLiteral("updateAuto"), true).toBool());
    gl->addWidget(autoCheck);
    l->addWidget(g);

    auto *b = new QHBoxLayout;
    m_check = new QPushButton(QStringLiteral("Check now"));
    m_show = new QPushButton(QStringLiteral("Show installer"));
    m_show->hide();
    m_close = new QPushButton(QStringLiteral("Close"));
    m_install = new QPushButton(QStringLiteral("Download and install"));
    m_install->setProperty("accent", true);
    m_install->setEnabled(false);
    for (auto *x : {m_check, m_show, m_close, m_install}) x->setAutoDefault(false);
    b->addWidget(m_check);
    b->addWidget(m_show);
    b->addStretch(1);
    b->addWidget(m_close);
    b->addWidget(m_install);
    l->addLayout(b);

    connect(browse, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, QStringLiteral("Folder with Keyrondo installers"), m_src->text());
        if (d.isEmpty()) return;
        m_src->setText(QDir::toNativeSeparators(d));
        check();
    });
    connect(standard, &QPushButton::clicked, this, [this] {
        m_src->setText(defaultUpdateSource());
        check();
    });
    connect(m_src, &QLineEdit::editingFinished, this, &UpdateDialog::saveSource);
    connect(m_src, &QLineEdit::returnPressed, this, &UpdateDialog::check);
    connect(m_src, &QLineEdit::textEdited, this, [this] {  // what was found came from somewhere else
        if (!m_working) m_install->setEnabled(false);
    });
    connect(autoCheck, &QCheckBox::toggled, this, [this](bool on) { m_lib->setSetting(QStringLiteral("updateAuto"), on); });
    connect(m_check, &QPushButton::clicked, this, &UpdateDialog::check);
    connect(m_install, &QPushButton::clicked, this, &UpdateDialog::install);
    connect(m_close, &QPushButton::clicked, this, &UpdateDialog::reject);
    connect(m_show, &QPushButton::clicked, this, [this] { QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,") + QDir::toNativeSeparators(m_installer)}); });
    connect(&m_up, &Updater::checked, this, &UpdateDialog::onChecked);
    connect(&m_up, &Updater::progress, this, [this](qint64 d, qint64 t) {
        if (t > 0) m_bar->setValue(int(d * 1000 / t));
        m_bar->setFormat(t > 0 ? QStringLiteral("%1 of %2 MB").arg(double(d) / 1048576, 0, 'f', 1).arg(double(t) / 1048576, 0, 'f', 1) : QStringLiteral("%1 MB").arg(double(d) / 1048576, 0, 'f', 1));
    });
    connect(&m_up, &Updater::downloaded, this, &UpdateDialog::onDownloaded);
    m_poll.setInterval(500);
    connect(&m_poll, &QTimer::timeout, this, &UpdateDialog::poll);
    QTimer::singleShot(0, this, &UpdateDialog::check);
}

UpdateDialog::~UpdateDialog() { Updater::closeProcess(m_proc); }

// Only a source that isn't the standard one is kept, so that a later version's standard source still applies.
void UpdateDialog::saveSource() {
    const QString t = m_src->text().trimmed();
    m_lib->setSetting(QStringLiteral("updateSource"), t == defaultUpdateSource() ? QString() : t);
}

void UpdateDialog::status(const QString &t, const QString &color) {
    m_status->setStyleSheet(color.isEmpty() ? QString() : QStringLiteral("color: %1;").arg(color));
    m_status->setText(Theme::rich(t));
    fit();
}

// A label that wraps doesn't make its window higher by itself.
void UpdateDialog::fit() {
    QTimer::singleShot(0, this, [this] {
        layout()->activate();
        resize(width(), qMax(minimumSizeHint().height(), layout()->hasHeightForWidth() ? layout()->totalHeightForWidth(width()) : sizeHint().height()));
    });
}

void UpdateDialog::check() {
    if (m_working || m_checking || m_up.busy()) return;  // a folder is looked through on another thread: not busy()
    m_checking = true;
    saveSource();
    m_install->setEnabled(false);
    m_check->setEnabled(false);
    m_notes->hide();
    status(QStringLiteral("Looking for updates…"));
    m_up.check(m_src->text().trimmed().isEmpty() ? defaultUpdateSource() : m_src->text());
}

void UpdateDialog::installNow() {
    if (m_working) return;
    if (m_info.newer() && m_install->isEnabled()) return install();
    m_auto = true;
    check();  // nothing more while a check is under way: that one installs
}

void UpdateDialog::onChecked(const UpdateInfo &i, const QString &err) {
    m_checking = false;
    m_check->setEnabled(true);
    const bool go = m_auto;  // only for this check: a later one is asked for by hand
    m_auto = false;
    if (!err.isEmpty()) return status(err, Theme::ERROR_.name());
    m_lib->setSetting(QStringLiteral("updateLast"), double(QDateTime::currentSecsSinceEpoch()));
    m_info = i;
    if (!i.newer()) {
        status(QStringLiteral("You're up to date: %1 is the newest version (%2 has %3).").arg(Updater::current(), i.source, i.version), Theme::GOOD.name());
        emit found({});
        return;
    }
    status(QStringLiteral("<b>Version %1 is available</b>%2. You have %3.<br><span style='color:DIM'>From %4 · %5</span>")
               .arg(i.version.toHtmlEscaped(), i.date.isEmpty() ? QString() : QStringLiteral(", released ") + i.date.toHtmlEscaped(), Updater::current(), i.source.toHtmlEscaped(),
                    i.signedBy.isEmpty() ? QStringLiteral("not signed: a source you chose yourself") : QStringLiteral("signed with Keyrondo's release key")));
    if (!i.notes.trimmed().isEmpty()) {
        m_notes->setPlainText(i.notes.trimmed());
        m_notes->show();
        fit();
    }
    if (Updater::installedDir().isEmpty()) m_status->setText(m_status->text() + Theme::rich(QStringLiteral("<br><span style='color:DIM'>This is a portable copy: the installer puts Keyrondo in its usual place, and that one starts then.</span>")));
    m_install->setEnabled(true);
    emit found(i);
    if (go) install();
}

void UpdateDialog::install() {
    if (m_info.version.isEmpty() || m_working || !m_h.prepare()) return;
    m_working = true;
    m_install->setEnabled(false);
    m_check->setEnabled(false);
    m_show->hide();
    m_close->setText(QStringLiteral("Cancel"));
    m_bar->setRange(0, 1000);
    m_bar->setValue(0);
    m_bar->show();
    status(QStringLiteral("Downloading Keyrondo %1…").arg(m_info.version));
    m_up.download(m_info, QDir::tempPath() + QStringLiteral("/Keyrondo/updates"));
}

void UpdateDialog::failed(const QString &err, bool showInstaller) {
    m_working = m_installing = false;
    m_h.updating(false);
    m_close->setText(QStringLiteral("Close"));
    m_close->setEnabled(true);
    m_check->setEnabled(true);
    m_install->setEnabled(true);
    m_bar->hide();
    m_show->setVisible(showInstaller);
    status(err, Theme::ERROR_.name());
}

void UpdateDialog::onDownloaded(const QString &path, const QString &err) {
    if (!err.isEmpty()) return failed(err, false);
    m_installer = path;
    m_installing = true;
    m_close->setText(QStringLiteral("Close"));
    m_close->setEnabled(false);
    m_bar->setRange(0, 0);  // Windows looks through a new program before it may start
    status(QStringLiteral("Starting the installer… Windows may take a few seconds to check it."));
    // not on this thread: an antivirus can hold the start up for a long time
    QPointer<UpdateDialog> self(this);
    const QStringList extra = m_h.restart();
    QThreadPool::globalInstance()->start([self, path, extra] {
        QString e;
        void *p = Updater::launch(path, extra, &e);
        QMetaObject::invokeMethod(qApp, [self, p, e] {
            if (!self) return Updater::closeProcess(p);
            if (!p) return self->failed(e, true);
            self->m_proc = p;
            self->m_h.updating(true);
            self->status(QStringLiteral("Installing Keyrondo %1… It closes and starts again by itself.").arg(self->m_info.version));
            self->m_poll.start();
        }, Qt::QueuedConnection);
    });
}

void UpdateDialog::poll() {
    int code = 0;
    if (!Updater::exitCode(m_proc, &code)) return;  // the installer closes this program before it copies anything
    m_poll.stop();
    Updater::closeProcess(m_proc);
    m_proc = nullptr;
    if (code == 0) {
        m_installing = m_working = false;
        const auto finish = m_h.finish;
        accept();
        return finish();
    }
    failed(QStringLiteral("The installer stopped (exit code %1) and nothing was changed. If your antivirus reported it, allow it there and try again, or click Show installer and run it yourself.").arg(code), true);
}

// Esc does nothing while the installer runs, but the installer itself asks every window to close.
void UpdateDialog::closeEvent(QCloseEvent *e) {
    if (!m_proc) return QDialog::closeEvent(e);
    m_poll.stop();
    e->accept();
}

void UpdateDialog::reject() {
    if (m_installing) return;
    if (m_working) return m_up.cancel();
    saveSource();
    QDialog::reject();
}
