#include "engine/presenttrace.h"

#include <QHash>
#include <atomic>
#include <thread>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <evntcons.h>
#include <evntrace.h>

#ifndef EVENT_TRACE_USE_MS_FLUSH_TIMER
#define EVENT_TRACE_USE_MS_FLUSH_TIMER 0x00000010
#endif
#ifndef EVENT_FILTER_TYPE_EVENT_ID
#define EVENT_FILTER_TYPE_EVENT_ID 0x80000200
#endif

namespace {
// (not in MinGW's headers)
struct FilterEventId {
    BOOLEAN filterIn;
    UCHAR reserved;
    USHORT count;
    USHORT events[1];
};
const wchar_t *NAME = L"KeyrondoFrames";
// who reports, and which of its events is a program handing over a picture
struct Provider {
    GUID id;
    USHORT event;
    ULONGLONG keyword;
};
const Provider PROVIDERS[] = {
    {{0xCA11C036, 0x0102, 0x4A2D, {0xA6, 0xAD, 0xF0, 0x3C, 0xFE, 0xD5, 0xD3, 0xC9}}, 42, 0},   // Microsoft-Windows-DXGI: Present_Start
    {{0x783ACA0A, 0x790E, 0x4D7F, {0x84, 0x51, 0xAA, 0x85, 0x05, 0x11, 0xC6, 0xB9}}, 1, 0},    // Microsoft-Windows-D3D9: Present_Start
    {{0x802EC45A, 0x1E99, 0x4B83, {0x99, 0x20, 0x87, 0xC9, 0x82, 0x77, 0xBA, 0x9D}}, 184, 0},  // Microsoft-Windows-DxgKrnl: Present (Vulkan, OpenGL)
};
struct Properties {
    EVENT_TRACE_PROPERTIES p;
    wchar_t name[64];
};
Properties properties() {
    Properties x;
    memset(&x, 0, sizeof x);
    x.p.Wnode.BufferSize = sizeof x;
    x.p.Wnode.Flags = WNODE_FLAG_TRACED_GUID;
    x.p.Wnode.ClientContext = 1;  // QueryPerformanceCounter
    x.p.LogFileMode = EVENT_TRACE_REAL_TIME_MODE | EVENT_TRACE_USE_MS_FLUSH_TIMER;
    x.p.FlushTimer = 2;           // ms; a second otherwise
    x.p.BufferSize = 16;
    x.p.MinimumBuffers = 16;
    x.p.MaximumBuffers = 64;
    x.p.LoggerNameOffset = offsetof(Properties, name);
    return x;
}
}  // namespace

struct PresentTrace::State {
    Seen fn;
    TRACEHANDLE session = 0, trace = INVALID_PROCESSTRACE_HANDLE;
    std::thread thread;
    QHash<quint32, Choice> kinds;
    LARGE_INTEGER freq;
    static void WINAPI event(EVENT_RECORD *e) {
        auto *s = static_cast<State *>(e->UserContext);
        for (int i = 0; i < int(std::size(PROVIDERS)); ++i) {
            if (e->EventHeader.EventDescriptor.Id != PROVIDERS[i].event || !IsEqualGUID(e->EventHeader.ProviderId, PROVIDERS[i].id)) continue;
            const quint32 pid = e->EventHeader.ProcessId;
            if (!s->kinds[pid].take(i)) return;
            const qint64 t = e->EventHeader.TimeStamp.QuadPart;
            s->fn(pid, t / s->freq.QuadPart * 1000000 + t % s->freq.QuadPart * 1000000 / s->freq.QuadPart);
            return;
        }
    }
};

bool PresentTrace::start(const Seen &fn, QString *why) {
    stop();
    auto *s = new State;
    s->fn = fn;
    QueryPerformanceFrequency(&s->freq);
    const auto fail = [&](const QString &text) {
        if (s->session) {
            Properties x = properties();
            ControlTraceW(s->session, nullptr, &x.p, EVENT_TRACE_CONTROL_STOP);
        }
        delete s;
        if (why) *why = text;
        return false;
    };
    Properties x = properties();
    ULONG r = StartTraceW(&s->session, NAME, &x.p);
    if (r == ERROR_ALREADY_EXISTS) {  // left behind by a copy that crashed
        Properties y = properties();
        ControlTraceW(0, NAME, &y.p, EVENT_TRACE_CONTROL_STOP);
        x = properties();
        r = StartTraceW(&s->session, NAME, &x.p);
    }
    if (r != ERROR_SUCCESS) {
        s->session = 0;
        return fail(r == ERROR_ACCESS_DENIED ? QStringLiteral("Windows only reports pictures to administrators.") : QStringLiteral("Windows doesn't report pictures: %1").arg(qt_error_string(int(r))));
    }
    bool any = false;
    for (const Provider &p : PROVIDERS) {
        // only that one event: the kernel's provider has thousands a second
        FilterEventId f{TRUE, 0, 1, {p.event}};
        EVENT_FILTER_DESCRIPTOR d{};
        d.Ptr = ULONGLONG(reinterpret_cast<quintptr>(&f));
        d.Size = sizeof f;
        d.Type = EVENT_FILTER_TYPE_EVENT_ID;
        ENABLE_TRACE_PARAMETERS par{};
        par.Version = ENABLE_TRACE_PARAMETERS_VERSION_2;
        par.EnableFilterDesc = &d;
        par.FilterDescCount = 1;
        any |= EnableTraceEx2(s->session, &p.id, EVENT_CONTROL_CODE_ENABLE_PROVIDER, TRACE_LEVEL_INFORMATION, p.keyword, 0, 0, &par) == ERROR_SUCCESS;
    }
    if (!any) return fail(QStringLiteral("Windows doesn't report pictures on this PC."));
    EVENT_TRACE_LOGFILEW l{};
    l.LoggerName = const_cast<wchar_t *>(NAME);
    l.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD | PROCESS_TRACE_MODE_RAW_TIMESTAMP;
    l.EventRecordCallback = State::event;
    l.Context = s;
    s->trace = OpenTraceW(&l);
    if (s->trace == INVALID_PROCESSTRACE_HANDLE) return fail(QStringLiteral("Windows' report of pictures can't be opened."));
    s->thread = std::thread([s] { ProcessTrace(&s->trace, 1, nullptr, nullptr); });
    m_s = s;
    return true;
}

void PresentTrace::stop() {
    if (!m_s) return;
    State *s = m_s;
    m_s = nullptr;
    Properties x = properties();
    ControlTraceW(s->session, nullptr, &x.p, EVENT_TRACE_CONTROL_STOP);
    CloseTrace(s->trace);
    if (s->thread.joinable()) s->thread.join();
    delete s;
}
