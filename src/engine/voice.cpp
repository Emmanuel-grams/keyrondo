#include "engine/voice.h"

#include <QThread>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <sapi.h>

namespace {
// the format of a WAV file, as SAPI names it (sapi.h declares it; MinGW's sapi library doesn't hold it)
const GUID WaveFormatEx = {0xc31adbae, 0x527f, 0x4ff5, {0xa2, 0x30, 0xf6, 0x2b, 0xb6, 0x1f, 0xf7, 0x0c}};

template <class T>
struct Ptr {
    T *p = nullptr;
    ~Ptr() {
        if (p) p->Release();
    }
    T *operator->() const { return p; }
    T **operator&() { return &p; }
    explicit operator bool() const { return p; }
};

const wchar_t *W(const QString &s) { return reinterpret_cast<const wchar_t *>(s.utf16()); }

// the default token of a category, such as the microphone or the recogniser
bool defaultToken(const wchar_t *category, ISpObjectToken **out) {
    Ptr<ISpObjectTokenCategory> cat;
    if (FAILED(CoCreateInstance(CLSID_SpObjectTokenCategory, nullptr, CLSCTX_ALL, IID_ISpObjectTokenCategory, reinterpret_cast<void **>(&cat)))) return false;
    if (FAILED(cat->SetId(category, FALSE))) return false;
    wchar_t *id = nullptr;
    if (FAILED(cat->GetDefaultTokenId(&id)) || !id) return false;
    Ptr<ISpObjectToken> t;
    HRESULT hr = CoCreateInstance(CLSID_SpObjectToken, nullptr, CLSCTX_ALL, IID_ISpObjectToken, reinterpret_cast<void **>(&t));
    if (SUCCEEDED(hr)) hr = t->SetId(nullptr, id, FALSE);
    CoTaskMemFree(id);
    if (FAILED(hr)) return false;
    *out = t.p;
    t.p = nullptr;
    return true;
}

void clear(SPEVENT &e) {
    if (e.elParamType == SPET_LPARAM_IS_OBJECT || e.elParamType == SPET_LPARAM_IS_TOKEN) {
        if (e.lParam) reinterpret_cast<IUnknown *>(e.lParam)->Release();
    } else if ((e.elParamType == SPET_LPARAM_IS_POINTER || e.elParamType == SPET_LPARAM_IS_STRING) && e.lParam)
        CoTaskMemFree(reinterpret_cast<void *>(e.lParam));
    e.lParam = 0;
}
}  // namespace

QString VoiceListener::recogniser() {
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    QString out;
    {
        Ptr<ISpObjectToken> t;
        if (defaultToken(SPCAT_RECOGNIZERS, &t)) {
            wchar_t *name = nullptr;
            if (SUCCEEDED(t->GetStringValue(nullptr, &name)) && name) {
                out = QString::fromWCharArray(name);
                CoTaskMemFree(name);
            }
            if (out.isEmpty()) out = QStringLiteral("Windows' speech recognition");
        }
    }
    if (com) CoUninitialize();
    return out;
}

QString VoiceListener::start(const QStringList &phrases, const Heard &heard, int holdVk, const QString &wavFile) {
    stop();
    m_phrases.clear();
    for (const QString &p : phrases)
        if (!p.simplified().isEmpty()) m_phrases << p.simplified();
    if (m_phrases.isEmpty()) return QStringLiteral("nothing to listen for");
    m_heard = heard;
    m_quit = m_failed = m_ready = false;
    m_error.clear();
    m_thread = std::thread([this, wavFile, holdVk] { run(wavFile, holdVk); });
    while (!m_ready && !m_failed) QThread::msleep(5);   // a few ms: the grammar is made before anything is heard
    if (m_failed) {
        m_thread.join();
        return m_error;
    }
    return {};
}

void VoiceListener::stop() {
    m_quit = true;
    if (m_thread.joinable()) m_thread.join();
    m_listening = false;
}

void VoiceListener::run(const QString &wav, int holdVk) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const auto fail = [this](const QString &why) {
        m_error = why;
        m_failed = true;
    };
    {
        Ptr<ISpRecognizer> rec;
        Ptr<ISpObjectToken> engine, mic;
        Ptr<ISpStream> file;
        Ptr<ISpRecoContext> ctx;
        Ptr<ISpRecoGrammar> grammar;
        if (FAILED(CoCreateInstance(CLSID_SpInprocRecognizer, nullptr, CLSCTX_ALL, IID_ISpRecognizer, reinterpret_cast<void **>(&rec)))) {
            fail(QStringLiteral("Windows' speech recognition can't be started"));
            goto done;
        }
        if (!defaultToken(SPCAT_RECOGNIZERS, &engine) || FAILED(rec->SetRecognizer(engine.p))) {
            fail(QStringLiteral("Windows has no speech recognition for spoken commands (Settings › Time & language › Speech)"));
            goto done;
        }
        if (!wav.isEmpty()) {
            if (FAILED(CoCreateInstance(CLSID_SpStream, nullptr, CLSCTX_ALL, IID_ISpStream, reinterpret_cast<void **>(&file))) ||
                FAILED(file->BindToFile(W(wav), SPFM_OPEN_READONLY, nullptr, nullptr, 0)) || FAILED(rec->SetInput(file.p, TRUE))) {
                fail(QStringLiteral("“%1” can't be read").arg(wav));
                goto done;
            }
        } else if (!defaultToken(SPCAT_AUDIOIN, &mic) || FAILED(rec->SetInput(mic.p, TRUE))) {
            fail(QStringLiteral("there's no microphone, or Windows doesn't let desktop programs use it (Settings › Privacy › Microphone)"));
            goto done;
        }
        if (FAILED(rec->CreateRecoContext(&ctx)) || FAILED(ctx->SetNotifyWin32Event()) ||
            FAILED(ctx->SetInterest(SPFEI(SPEI_RECOGNITION) | SPFEI(SPEI_END_SR_STREAM), SPFEI(SPEI_RECOGNITION) | SPFEI(SPEI_END_SR_STREAM))) ||
            FAILED(ctx->CreateGrammar(1, &grammar))) {
            fail(QStringLiteral("the speech recognition doesn't start"));
            goto done;
        }
        {
            // one rule: any of the phrases, each a row of words
            SPSTATEHANDLE top = nullptr;
            if (FAILED(grammar->GetRule(L"command", 0, SRATopLevel | SRADynamic | SRADefaultToActive, TRUE, &top))) {
                fail(QStringLiteral("the phrases can't be listened for"));
                goto done;
            }
            for (int i = 0; i < m_phrases.size(); ++i) {
                SPPROPERTYINFO prop{};
                prop.pszName = L"n";
                prop.vValue.vt = VT_I4;
                prop.vValue.lVal = i;
                prop.ulId = 1;
                if (FAILED(grammar->AddWordTransition(top, nullptr, W(m_phrases[i]), L" ", SPWT_LEXICAL, 1.0f, &prop))) {
                    fail(QStringLiteral("“%1” can't be listened for").arg(m_phrases[i]));
                    goto done;
                }
            }
            if (FAILED(grammar->Commit(0)) || FAILED(grammar->SetRuleState(nullptr, nullptr, SPRS_ACTIVE))) {
                fail(QStringLiteral("the phrases can't be listened for"));
                goto done;
            }
        }
        rec->SetRecoState(holdVk && wav.isEmpty() ? SPRST_INACTIVE : SPRST_ACTIVE);
        m_listening = !holdVk || !wav.isEmpty();
        m_ready = true;
        const HANDLE ev = ctx->GetNotifyEventHandle();
        bool on = m_listening;
        while (!m_quit) {
            // with a key to hold, it's looked at often; otherwise this thread sleeps until something is heard
            WaitForSingleObject(ev, holdVk && wav.isEmpty() ? 30 : 250);
            if (holdVk && wav.isEmpty()) {
                const bool held = GetAsyncKeyState(holdVk) & 0x8000;
                if (held != on) {
                    on = held;
                    rec->SetRecoState(on ? SPRST_ACTIVE : SPRST_INACTIVE);
                    m_listening = on;
                }
            }
            SPEVENT e{};
            ULONG got = 0;
            while (SUCCEEDED(ctx->GetEvents(1, &e, &got)) && got == 1) {
                if (e.eEventId == SPEI_RECOGNITION && e.elParamType == SPET_LPARAM_IS_OBJECT) {
                    auto *r = reinterpret_cast<ISpRecoResult *>(e.lParam);
                    SPPHRASE *ph = nullptr;
                    if (SUCCEEDED(r->GetPhrase(&ph)) && ph) {
                        int index = -1;
                        if (ph->pProperties && ph->pProperties->vValue.vt == VT_I4) index = ph->pProperties->vValue.lVal;
                        wchar_t *text = nullptr;
                        QString words;
                        if (SUCCEEDED(r->GetText(SP_GETWHOLEPHRASE, SP_GETWHOLEPHRASE, TRUE, &text, nullptr)) && text) {
                            words = QString::fromWCharArray(text);
                            CoTaskMemFree(text);
                        }
                        // the engine's own measure where it gives one; else what it says in three steps
                        double sure = ph->Rule.SREngineConfidence;
                        if (sure <= 0 || sure > 1) sure = ph->Rule.Confidence == SP_HIGH_CONFIDENCE ? 0.9 : ph->Rule.Confidence == SP_NORMAL_CONFIDENCE ? 0.6 : 0.2;
                        const bool low = ph->Rule.Confidence == SP_LOW_CONFIDENCE;
                        CoTaskMemFree(ph);
                        if (index < 0) index = int(m_phrases.indexOf(words));
                        if (index >= 0 && index < m_phrases.size() && !low && m_heard) m_heard(index, sure, words);
                    }
                } else if (e.eEventId == SPEI_END_SR_STREAM && !wav.isEmpty()) {
                    m_listening = false;  // the file is over
                }
                clear(e);
            }
        }
        rec->SetRecoState(SPRST_INACTIVE_WITH_PURGE);
        m_listening = false;
    }
done:
    CoUninitialize();
}
