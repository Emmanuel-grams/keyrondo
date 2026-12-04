// MIDI controllers (keyboards, pads, knobs and faders) as triggers: through Windows' own MIDI (winmm), without a driver.
// A MIDI input can be open in one place only, so one hub opens them while someone listens, and closes them after.
#pragma once
#include <QString>
#include <QStringList>
#include <atomic>
#include <functional>
#include <mutex>
#include <vector>

namespace Midi {
struct Msg {
    QString device;          // its name, as Windows has it
    int kind = 0;            // 0x90 note on, 0x80 note off, 0xB0 control, 0xC0 program change; others aren't passed on
    int channel = 1;         // 1 to 16
    int number = 0;          // the note, the control or the program
    int value = 0;           // how hard (a note), how far (a control)
    bool press() const { return kind == 0x90 && value > 0; }
    bool release() const { return kind == 0x80 || (kind == 0x90 && value == 0); }
};
// What three bytes of MIDI say; false: nothing a trigger can use (clock, sensing, pitch bend…).
bool parse(quint32 packed, const QString &device, Msg *out);
QString describe(const Msg &m);                // "Note 36, channel 10 (LPD8)"

class Hub {
public:
    // Called on Windows' MIDI thread, under the hub's lock: hand it on quickly, and call nothing of the hub's.
    using Listener = std::function<void(const Msg &)>;
    static Hub &get();
    int listen(const Listener &l);             // opens the inputs with the first one
    void stop(int id);                         // closes them with the last one; after it, that listener isn't called again
    void refresh();                            // something was plugged in or taken out
    QStringList devices() const;               // the inputs Windows knows
    QStringList failed() const;                // those that couldn't be opened (another program has them)
    void inject(const Msg &m);                 // as if it came from a controller (tests)
    void deliver(const Msg &m);
    // While a control is being learnt, the controller doesn't start macros.
    void learning(bool on) { m_learning += on ? 1 : -1; }
    bool learning() const { return m_learning > 0; }
    void keepClosed(bool on) { m_closed = on; }  // tests: inputs aren't opened, another program may use them

private:
    Hub() = default;
    void openAll();
    void closeAll();
    mutable std::mutex m_lock, m_devLock;    // the listeners; the inputs
    std::vector<std::pair<int, Listener>> m_listeners;
    std::vector<void *> m_open;
    std::vector<QString> m_names;              // of m_open, by index
    QStringList m_failed;
    int m_next = 1;
    std::atomic<int> m_learning{0};
    std::atomic<bool> m_closed{false};
};
}  // namespace Midi
