// "Press it on the controller": the first key, pad, knob or fader that's used on a MIDI controller is the one.
#pragma once
#include <QDialog>

#include "engine/midi.h"

class QLabel;

class MidiLearn : public QDialog {
public:
    explicit MidiLearn(QWidget *parent = nullptr);
    ~MidiLearn() override;
    Midi::Msg got() const { return m_got; }

private:
    void take(const Midi::Msg &m);
    int m_id = 0;
    Midi::Msg m_got;
    QLabel *m_state;
};
