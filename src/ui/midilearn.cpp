#include "ui/midilearn.h"

#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>

#include "ui/theme.h"

MidiLearn::MidiLearn(QWidget *parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("Press it on the controller"));
    Theme::darkTitleBar(this);
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(20, 18, 20, 18);
    v->setSpacing(10);
    auto *icon = new QLabel;
    icon->setPixmap(Theme::icon(QStringLiteral("music"), 32, Theme::ACCENT).pixmap(32, 32));
    icon->setAlignment(Qt::AlignCenter);
    v->addWidget(icon);
    auto *say = Theme::label(QStringLiteral("Press a key or pad, or turn a knob or fader"), Theme::Type::Subtitle);
    say->setAlignment(Qt::AlignCenter);
    v->addWidget(say);
    m_state = Theme::dim({}, true);
    m_state->setAlignment(Qt::AlignCenter);
    m_state->setAccessibleName(QStringLiteral("Controllers"));
    v->addWidget(m_state);
    v->addStretch();
    auto *b = new QDialogButtonBox(QDialogButtonBox::Cancel);
    b->button(QDialogButtonBox::Cancel)->setAutoDefault(false);  // not a primary button: this waits for the controller
    v->addWidget(b);
    connect(b, &QDialogButtonBox::rejected, this, &QDialog::reject);

    Midi::Hub &h = Midi::Hub::get();
    h.learning(true);
    QPointer<MidiLearn> self(this);
    m_id = h.listen([self](const Midi::Msg &m) {
        // a key that's let go, or the rest of a knob's turn, isn't news
        if (m.kind == 0x80 || (m.kind == 0x90 && m.value == 0)) return;
        QMetaObject::invokeMethod(qApp, [self, m] {
            if (self) self->take(m);
        }, Qt::QueuedConnection);
    });
    const QStringList all = h.devices(), failed = h.failed();
    QStringList ok;
    for (const QString &d : all)
        if (!failed.contains(d)) ok << d;
    QString s;
    if (all.isEmpty()) s = QStringLiteral("Windows doesn't see a MIDI controller. Connect one, then try again.");
    else if (ok.isEmpty()) s = QStringLiteral("“%1” is in use by another program. Close that program, then try again.").arg(failed.first());
    else {
        s = ok.size() == 1 ? QStringLiteral("Listening to %1").arg(ok.first()) : QStringLiteral("Listening to %1 and %2 more").arg(ok.first()).arg(ok.size() - 1);
        if (!failed.isEmpty()) s += QStringLiteral(". “%1” is in use by another program").arg(failed.first());
    }
    m_state->setText(s);
    resize(440, 220);
}

MidiLearn::~MidiLearn() {
    Midi::Hub &h = Midi::Hub::get();
    h.stop(m_id);
    h.learning(false);
}

void MidiLearn::take(const Midi::Msg &m) {
    if (result() == Accepted) return;
    m_got = m;
    accept();
}
