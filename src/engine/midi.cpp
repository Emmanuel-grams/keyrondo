#include "engine/midi.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>

namespace Midi {
bool parse(quint32 packed, const QString &device, Msg *out) {
    const int status = int(packed & 0xFF), a = int((packed >> 8) & 0x7F), b = int((packed >> 16) & 0x7F);
    const int kind = status & 0xF0;
    if (status < 0x80 || status >= 0xF0) return false;
    if (kind != 0x80 && kind != 0x90 && kind != 0xB0 && kind != 0xC0) return false;
    out->device = device;
    out->kind = kind;
    out->channel = (status & 0x0F) + 1;
    out->number = a;
    out->value = kind == 0xC0 ? 0 : b;
    return true;
}

QString describe(const Msg &m) {
    const QString what = m.kind == 0xB0 ? QStringLiteral("Control %1 at %2").arg(m.number).arg(m.value) : m.kind == 0xC0 ? QStringLiteral("Program %1").arg(m.number) : QStringLiteral("Note %1").arg(m.number);
    return QStringLiteral("%1, channel %2%3").arg(what).arg(m.channel).arg(m.device.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(m.device));
}

static void CALLBACK incoming(HMIDIIN, UINT msg, DWORD_PTR user, DWORD_PTR p1, DWORD_PTR) {
    if (msg != MIM_DATA) return;
    const auto *n = reinterpret_cast<const QString *>(user);  // its name, given when it was opened
    Msg m;
    if (parse(quint32(p1), n ? *n : QString(), &m)) Hub::get().deliver(m);
}

Hub &Hub::get() {
    static Hub h;
    return h;
}

QStringList Hub::devices() const {
    QStringList l;
    const UINT n = midiInGetNumDevs();
    for (UINT i = 0; i < n; ++i) {
        MIDIINCAPSW c{};
        if (midiInGetDevCapsW(i, &c, sizeof c) == MMSYSERR_NOERROR) l << QString::fromWCharArray(c.szPname);
    }
    return l;
}

QStringList Hub::failed() const {
    std::lock_guard<std::mutex> g(m_devLock);
    return m_failed;
}

// Two locks: closing an input waits for its callbacks, which only take the listeners' lock.
int Hub::listen(const Listener &l) {
    int id;
    bool first;
    {
        std::lock_guard<std::mutex> g(m_lock);
        id = m_next++;
        m_listeners.emplace_back(id, l);
        first = m_listeners.size() == 1;
    }
    std::lock_guard<std::mutex> d(m_devLock);
    if (first && m_open.empty()) openAll();
    return id;
}

void Hub::stop(int id) {
    bool none;
    {
        std::lock_guard<std::mutex> g(m_lock);
        for (auto it = m_listeners.begin(); it != m_listeners.end(); ++it)
            if (it->first == id) {
                m_listeners.erase(it);
                break;
            }
        none = m_listeners.empty();
    }
    std::lock_guard<std::mutex> d(m_devLock);
    if (none) closeAll();
}

void Hub::refresh() {
    {
        std::lock_guard<std::mutex> g(m_lock);
        if (m_listeners.empty()) return;
    }
    std::lock_guard<std::mutex> d(m_devLock);
    closeAll();
    openAll();
}

// under m_devLock
void Hub::openAll() {
    m_failed.clear();
    if (m_closed) return;
    static std::vector<QString> names;   // the callback's user data points here; kept until the next opening
    const UINT n = midiInGetNumDevs();
    names.assign(n, QString());
    m_names.clear();
    for (UINT i = 0; i < n; ++i) {
        MIDIINCAPSW c{};
        if (midiInGetDevCapsW(i, &c, sizeof c) != MMSYSERR_NOERROR) continue;
        names[i] = QString::fromWCharArray(c.szPname);
        HMIDIIN h = nullptr;
        if (midiInOpen(&h, i, reinterpret_cast<DWORD_PTR>(&incoming), reinterpret_cast<DWORD_PTR>(&names[i]), CALLBACK_FUNCTION) != MMSYSERR_NOERROR) {
            m_failed << names[i];
            continue;
        }
        midiInStart(h);
        m_open.push_back(h);
        m_names.push_back(names[i]);
    }
}

void Hub::closeAll() {
    for (void *h : m_open) {
        midiInStop(static_cast<HMIDIIN>(h));
        midiInReset(static_cast<HMIDIIN>(h));
        midiInClose(static_cast<HMIDIIN>(h));
    }
    m_open.clear();
    m_names.clear();
}

// Under the lock, so that once stop() is back, its listener (and whatever it points to) is never called.
void Hub::deliver(const Msg &m) {
    std::lock_guard<std::mutex> g(m_lock);
    for (const auto &l : m_listeners) l.second(m);
}

void Hub::inject(const Msg &m) { deliver(m); }
}  // namespace Midi
