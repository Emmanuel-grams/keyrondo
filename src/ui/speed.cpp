#include "ui/speed.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QLocale>
#include <QTimer>
#include <QVBoxLayout>

#include "engine/engine.h"
#include "ui/theme.h"

static QString number(int n) { return QLocale(QLocale::English).toString(n); }

QString capText(const Library *lib, bool light) {
    const SpeedProfile p = lib->speed();
    if (!lib->autoCap()) return QStringLiteral("automatic cap is off");
    if (!p.valid()) return QStringLiteral("not measured yet");
    if (p.machine != SpeedProfile::thisMachine()) return QStringLiteral("measured on another PC");
    return QStringLiteral("%1 inputs/s on this PC").arg(number(light ? p.lightRate : p.rate));
}

SpeedDialog::SpeedDialog(FormContext *c, bool startNow, QWidget *parent) : QDialog(parent), m_c(c), m_test(c->engine), m_byItself(startNow) {
    setWindowTitle(QStringLiteral("Speed of this PC"));
    setMinimumWidth(540);
    auto *l = new QVBoxLayout(this);
    l->setSpacing(10);
    m_auto = new QCheckBox(QStringLiteral("Find the fastest speed cap for this PC by itself, and use it"));
    QFont f = m_auto->font();
    f.setPointSizeF(f.pointSizeF() + 1);
    f.setBold(true);
    m_auto->setFont(f);
    m_auto->setChecked(c->lib->autoCap());
    l->addWidget(m_auto);
    l->addWidget(Theme::dim(QStringLiteral("For macros that play as fast as Windows allows and whose limit is “Automatic”. Keyrondo measures it the first time you use that, and again on another PC, after a new processor or a new Windows. Off: such macros play with the standard values and without a cap, and nothing is measured by itself."), true));
    m_result = new QLabel;
    m_result->setTextFormat(Qt::RichText);
    m_result->setWordWrap(true);
    auto *fr = new QFrame;
    fr->setProperty("panel", true);
    auto *fl = new QVBoxLayout(fr);
    fl->setContentsMargins(14, 10, 14, 10);
    fl->addWidget(m_result);
    l->addWidget(fr);
    m_bar = new QProgressBar;
    m_bar->setRange(0, 100);
    m_bar->hide();
    l->addWidget(m_bar);
    m_state = new QLabel;
    m_state->setWordWrap(true);
    m_state->hide();
    l->addWidget(m_state);
    l->addWidget(Theme::dim(QStringLiteral("Measuring takes 10 to 30 seconds, best when the PC has nothing else to do. A small window comes to the front and gets a key that means nothing, faster and faster, until something is lost or late; the cap is a little below that. Other programs can be slower than that window: give a macro its own limit for those."), true));
    auto *b = new QHBoxLayout;
    m_go = new QPushButton(QStringLiteral("Measure now"));
    m_go->setProperty("accent", true);
    m_forget = new QPushButton(QStringLiteral("Forget it"));
    m_close = new QPushButton(QStringLiteral("Close"));
    for (auto *x : {m_go, m_forget, m_close}) x->setAutoDefault(false);
    b->addWidget(m_go);
    b->addWidget(m_forget);
    b->addStretch(1);
    b->addWidget(m_close);
    l->addLayout(b);
    connect(m_auto, &QCheckBox::toggled, this, [this](bool on) {
        m_c->lib->setSetting(QStringLiteral("autoCap"), on);
        refresh();
    });
    connect(m_go, &QPushButton::clicked, this, &SpeedDialog::measure);
    connect(m_forget, &QPushButton::clicked, this, [this] {
        m_c->lib->setSpeed({});
        refresh();
    });
    connect(m_close, &QPushButton::clicked, this, &SpeedDialog::reject);
    connect(&m_test, &SpeedTest::progress, this, [this](int p) { m_bar->setValue(p); });
    connect(&m_test, &SpeedTest::finished, this, [this](const SpeedProfile &p, const QString &err) {
        m_bar->hide();
        m_go->setEnabled(true);
        m_forget->setEnabled(true);
        m_state->setStyleSheet(QStringLiteral("color: %1;").arg(err.isEmpty() ? Theme::GOOD.name() : Theme::ERROR_.name()));
        m_state->setText(err.isEmpty() ? QStringLiteral("Done.") : err);
        m_state->show();
        if (err.isEmpty()) m_c->lib->setSpeed(p);
        refresh();
        if (!m_byItself || !err.isEmpty()) activateWindow();
        if (m_byItself && err.isEmpty()) QTimer::singleShot(1500, this, &QDialog::accept);
    });
    refresh();
    if (startNow) QTimer::singleShot(250, this, &SpeedDialog::measure);
}

void SpeedDialog::refresh() {
    const SpeedProfile p = m_c->lib->speed();
    if (!p.valid()) m_result->setText(QStringLiteral("This PC hasn't been measured yet."));
    else
        m_result->setText(Theme::rich(QStringLiteral("<table cellspacing='4'><tr><td>As fast as Windows allows&nbsp;&nbsp;</td><td><b>%1 inputs/s</b>&nbsp;&nbsp;</td><td style='color:DIM'>%2 at a time, every %3 ms</td></tr>"
                                         "<tr><td>Even faster</td><td><b>%4 inputs/s</b></td><td style='color:DIM'>%5 at a time, every %6 ms</td></tr></table>"
                                         "<span style='color:DIM'>Measured on %7%8. A press and its release are two inputs.</span>")
                              .arg(number(p.rate)).arg(p.batch).arg(double(p.breather) / 1000, 0, 'g', 3).arg(number(p.lightRate)).arg(p.lightBatch).arg(double(p.lightBreather) / 1000, 0, 'g', 3)
                              .arg(QDateTime::fromSecsSinceEpoch(p.when).toString(QStringLiteral("d MMMM yyyy, HH:mm")), p.machine == SpeedProfile::thisMachine() ? QString() : QStringLiteral(", on another PC: it isn't used here"))));
    m_forget->setVisible(p.valid());
    m_go->setText(p.valid() ? QStringLiteral("Measure again") : QStringLiteral("Measure now"));
}

void SpeedDialog::measure() {
    if (m_test.running()) return;
    m_state->hide();
    m_go->setEnabled(false);
    m_forget->setEnabled(false);
    m_bar->setValue(0);
    m_bar->show();
    m_test.start();
}

void SpeedDialog::reject() {
    if (m_test.running()) return m_test.cancel();
    QDialog::reject();
}
