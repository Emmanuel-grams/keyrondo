// Spoken commands, with Windows' own speech recognition on this PC (SAPI): only the phrases of the triggers are
// listened for, as a list, so nothing else that's said is turned into text. Nothing goes to the internet.
#pragma once
#include <QString>
#include <QStringList>
#include <atomic>
#include <functional>
#include <memory>
#include <thread>

class VoiceListener {
public:
    // what was heard: which phrase, how sure the recogniser is (0 to 1), the words
    using Heard = std::function<void(int index, double sure, const QString &words)>;
    VoiceListener() = default;
    ~VoiceListener() { stop(); }
    VoiceListener(const VoiceListener &) = delete;
    VoiceListener &operator=(const VoiceListener &) = delete;

    // Listens on its own thread from the microphone, or from a WAV file (tests), until stop(). holdVk: only while that key
    // is held (0: always). "": listening; else why not.
    QString start(const QStringList &phrases, const Heard &heard, int holdVk = 0, const QString &wavFile = {});
    void stop();
    bool running() const { return m_thread.joinable() && !m_failed; }
    bool listening() const { return m_listening; }   // the microphone is in use now
    QStringList phrases() const { return m_phrases; }
    // Whether Windows has a recogniser for spoken commands, and its language ("English (United States)"); "" if none.
    static QString recogniser();

private:
    void run(const QString &wav, int holdVk);
    std::thread m_thread;
    std::atomic<bool> m_quit{false}, m_failed{false}, m_listening{false}, m_ready{false};
    QStringList m_phrases;
    Heard m_heard;
    QString m_error;
};
