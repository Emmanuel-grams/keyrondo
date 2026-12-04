// Accessibility: how Keyrondo looks and speaks, what screen readers are told, and its settings.
#pragma once
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFontComboBox>
#include <QLabel>
#include <QPushButton>

#include "ui/forms.h"

class QApplication;

namespace Access {
// How it looks on this PC (window.ini); read when Keyrondo starts.
struct Look {
    int scale = 100;                                   // percent
    QString contrast = QStringLiteral("windows");      // windows, normal, high
    QString colors = QStringLiteral("normal");         // normal, easy: without red against green
    QString font;                                      // empty: EG Tessel
    bool ring = false;                                 // a thick frame around what has the focus
    QString motion = QStringLiteral("windows");        // windows, normal, less
    bool operator==(const Look &) const = default;
};
Look load(const QString &dataDir);
void save(const QString &dataDir, const Look &l);

// Before there's a QApplication: everything bigger.
void scale(const Look &l);
bool high(const Look &l);
bool lessMotion();             // as it was set at the start
// Colours and font; names for screen readers, the frame around the focus.
void install(QApplication &app, const Look &l);
// Has a screen reader say something.
void announce(QWidget *w, const QString &text);
// Gives what's in a row its label as a name.
void name(QWidget *field, const QString &label);
}  // namespace Access

class QTabWidget;

class AccessDialog : public QDialog {
    Q_OBJECT
public:
    AccessDialog(FormContext *c, QWidget *parent);

protected:
    void showEvent(QShowEvent *e) override;

private:
    void store();
    FormContext *m_c;
    QTabWidget *m_tabs;
    Access::Look m_was, m_now;
    QLabel *m_note;
    QPushButton *m_again;
};
