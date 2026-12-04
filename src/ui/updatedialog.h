// "Check for updates": what's new, download, install.
#pragma once
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QTimer>

#include "core/model.h"
#include "core/updater.h"

QString updateSource(const Library *lib);
QString defaultUpdateSource();

class UpdateDialog : public QDialog {
    Q_OBJECT
public:
    // prepare: asked before anything is installed (macros that run…). updating: the app may be closed by the installer
    // now. finish: the new version has been started, this one can go.
    struct Hooks {
        std::function<bool()> prepare;
        std::function<void(bool)> updating;
        std::function<void()> finish;
        std::function<QStringList()> restart;  // the installer's parameters for how the new version starts
    };
    UpdateDialog(Library *lib, const Hooks &h, QWidget *parent);
    ~UpdateDialog() override;
    void check();
    void installWhenFound() { m_auto = true; }
    // One click on "Update to …": downloads and installs what was found, or what the check under way finds.
    void installNow();

signals:
    void found(const UpdateInfo &info);  // no version: up to date

public slots:
    void reject() override;

protected:
    void closeEvent(QCloseEvent *e) override;

private:
    void saveSource();
    void status(const QString &text, const QString &color = {});
    void fit();
    void onChecked(const UpdateInfo &i, const QString &err);
    void install();
    void onDownloaded(const QString &path, const QString &err);
    void failed(const QString &err, bool showInstaller);
    void poll();

    Library *m_lib;
    Hooks m_h;
    Updater m_up;
    UpdateInfo m_info;
    QLabel *m_status;
    QPlainTextEdit *m_notes;
    QProgressBar *m_bar;
    QLineEdit *m_src;
    QPushButton *m_check, *m_show, *m_close, *m_install;
    QString m_installer;
    void *m_proc = nullptr;
    QTimer m_poll;
    bool m_working = false, m_installing = false, m_auto = false, m_checking = false;
};
