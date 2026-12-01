// The speed of this PC: measure it, and use it as the cap for macros at maximum speed.
#pragma once
#include <QCheckBox>
#include <QDialog>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>

#include "engine/speedtest.h"
#include "ui/forms.h"

// "about 8700 inputs/s", or what's missing.
QString capText(const Library *lib, bool light);

class SpeedDialog : public QDialog {
    Q_OBJECT
public:
    SpeedDialog(FormContext *c, bool startNow, QWidget *parent);

public slots:
    void reject() override;

private:
    void refresh();
    void measure();
    FormContext *m_c;
    SpeedTest m_test;
    bool m_byItself;
    QCheckBox *m_auto;
    QLabel *m_result, *m_state;
    QProgressBar *m_bar;
    QPushButton *m_go, *m_forget, *m_close;
};
