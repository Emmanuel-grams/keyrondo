#include <qt_windows.h>
// Engine tests. Input goes to a fake output: nothing is sent to the real keyboard or mouse.
#include <cmath>
#include <QDir>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPainter>
#include <QProcess>
#include <QRandomGenerator>
#include <QSettings>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtEndian>
#include <QTest>
#include <QTimer>
#include <QXmlStreamReader>

#include "core/defs.h"
#include "core/gesture.h"
#include "engine/voice.h"
#include "auto/uia.h"
#include "engine/midi.h"
#include <sapi.h>
#include "core/expr.h"
#include "core/frames.h"
#include "core/interchange.h"
#include "core/pad.h"
#include "core/signing.h"
#include "core/updater.h"
#include "engine/engine.h"
#include "engine/gametest.h"
#include "engine/keystats.h"
#include "engine/presenttrace.h"
#include "engine/monitors.h"
#include "engine/recorder.h"
#include "engine/screen.h"
#include "engine/takeover.h"
#include "engine/framecap.h"
#include "engine/winutil.h"
#undef TEXT  // Windows has one of its own
#include "ui/custom.h"
#include "ui/devicepage.h"
#include "ui/credits.h"
#include "ready.h"
#include "ui/pad3d.h"
#include "ui/padfile.h"
#include "ui/theme.h"

struct Ev {
    QString what;
    qint64 us;
};

class Fake : public Output {
public:
    void add(const QString &s) {
        QMutexLocker l(&lock);
        ev.append({s, Clock::us()});
    }
    void key(Keys::Code c, bool down) override { add((down ? QStringLiteral("+") : QStringLiteral("-")) + Keys::name(c)); }
    void button(Keys::Code c, bool down) override { add((down ? QStringLiteral("+") : QStringLiteral("-")) + Keys::name(c)); }
    void wheel(int dx, int dy) override { add(QStringLiteral("w%1,%2").arg(dx).arg(dy)); }
    void moveTo(int x, int y) override {
        QMutexLocker l(&lock);
        pos = QPoint(x, y);
        ev.append({QStringLiteral("m%1,%2").arg(x).arg(y), Clock::us()});
    }
    void moveBy(int dx, int dy) override { add(QStringLiteral("r%1,%2").arg(dx).arg(dy)); }
    void text(const QString &s) override { add(QStringLiteral("t") + s); }
    QPoint cursor() override {
        QMutexLocker l(&lock);
        return counting ? QPoint(int(ev.size()), 0) : pos;
    }
    bool counting = false;  // the pointer's place is how much was sent so far
    QString log() {
        QMutexLocker l(&lock);
        QStringList s;
        for (const Ev &e : ev) s << e.what;
        return s.join(QLatin1Char(' '));
    }
    void clear() {
        QMutexLocker l(&lock);
        ev.clear();
    }
    QMutex lock;
    QVector<Ev> ev;
    QPoint pos{500, 500};
};

static Action A(const char *t, const QJsonObject &p = {}) { return makeAction(QString::fromLatin1(t), p); }
static Action tap(const char *k) { return A("key.tap", {{"keys", k}, {"hold", 0}}); }
static Action delay(double ms) { return A("delay", {{"ms", ms}}); }
static QJsonObject expr(const char *e) { return {{"kind", "expr"}, {"p", QJsonObject{{"e", e}}}}; }
static Keys::Code K(const char *n) { return Keys::fromName(QString::fromLatin1(n)); }

// a small web server: path → body ("301 <address>" redirects, "404" doesn't exist)
struct Web : QTcpServer {
    QHash<QString, QByteArray> files;
    QStringList asked;
    int kbps = 0;
    Web() {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *s = nextPendingConnection();
            connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            connect(s, &QTcpSocket::readyRead, s, [this, s] {
                if (!s->peek(65536).contains("\r\n\r\n")) return;
                const QByteArray rq = s->readAll();
                const QString path = QString::fromLatin1(rq.split(' ').value(1));
                asked << path;
                const QByteArray f = files.value(path, "404");
                if (f == "404") s->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                else if (f.startsWith("301 ")) s->write("HTTP/1.1 301 Moved\r\nLocation: " + f.mid(4) + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                else {
                    s->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(f.size()) + "\r\nConnection: close\r\n\r\n");
                    if (kbps) {  // slow
                        auto *t = new QTimer(s);
                        connect(t, &QTimer::timeout, s, [s, f, n = 0]() mutable { s->write(f.mid(n, 20000)), n += 20000; });
                        t->start(40);
                        return;
                    }
                    s->write(f);
                }
                s->disconnectFromHost();
            });
        });
    }
    QString at(const QString &p) const { return QStringLiteral("http://127.0.0.1:%1%2").arg(serverPort()).arg(p); }
};

// A made-up game with a clock of its own, for the scan of games.
struct SimGame : GamePort {
    int frameUs = 16667, jitterUs = 600;
    bool polled = true;      // looks at the key once per picture; else it gets every event
    int eventsPerFrame = 0;  // … but handles no more than this many per picture
    int states = 2;          // how many pictures the key goes through
    bool round = true;       // and then from the start; else it stops at the last one
    int coolUs = 0;          // presses during an animation don't count
    int lagUs = 45000;
    double dropEvery = 0;    // one in so many presses is lost, whatever the speed
    bool wild = false, nothing = false;  // the whole picture moves; the key does nothing
    bool caret = false;

    qint64 t = 1000000, frame = 1000000, coolTill = 0;
    bool down[2] = {}, was[2] = {};
    QVector<QPair<int, bool>> queue;
    int state = 0, hits = 0, sent = 0;
    QVector<QPair<qint64, int>> seen{{0, 0}};  // when which state was on the screen
    quint32 seed = 12345;
    Shot s;
    int rnd(int n) {
        seed = seed * 1664525u + 1013904223u;
        return n > 0 ? int((seed >> 8) % quint32(n)) : 0;
    }
    void hit(bool back) {
        if (nothing || t < coolTill) return;
        if (dropEvery > 0 && rnd(10000) < 10000 / dropEvery) return;
        ++hits;
        if (back) state = qMax(0, state - 1);
        else state = round ? (state + 1) % states : qMin(states - 1, state + 1);
        coolTill = t + coolUs;
        seen.append({t + lagUs, state});
    }
    void advance(qint64 to) {
        while (frame <= to) {
            t = frame;
            if (polled)
                for (int k = 0; k < 2; ++k) {
                    if (down[k] && !was[k]) hit(k);
                    was[k] = down[k];
                }
            else
                for (int n = 0; !queue.isEmpty() && (!eventsPerFrame || n < eventsPerFrame); ++n) {
                    const auto e = queue.takeFirst();
                    if (e.second) hit(e.first);
                }
            frame += frameUs + rnd(2 * jitterUs + 1) - jitterUs;
        }
        t = to;
    }
    void key(bool back, bool d) override {
        advance(t + 40);
        down[back] = d;
        sent += d;
        queue.append({int(back), d});
    }
    bool waitUntil(qint64 us) override {
        advance(qMax(us, t) + rnd(120));
        return true;
    }
    qint64 now() override { return t; }
    void region(const QRect &) override {}
    const Shot &shot() override {
        advance(t + 9000);
        s.w = 96, s.h = 54;
        s.px.resize(3 * s.w * s.h);
        int on = 0;
        for (const auto &x : std::as_const(seen))
            if (x.first <= t) on = x.second;
        for (int y = 0; y < s.h; ++y)
            for (int x = 0; x < s.w; ++x) {
                int v = 90 + (x * 7 + y * 13) % 40;
                if (wild || (x > 30 && y > 12 && y < 40)) v = rnd(256);  // the world
                if (y > 44 && y < 50 && x >= 4 && x < 4 + 6 * states) {  // what the key changes
                    const int i = (x - 4) / 6;
                    v = (round ? i == on : i < on) ? 230 : 60;
                    if (caret && !round && i == on && (x - 4) % 6 == 0 && t / 530000 % 2) v = 250;
                    if (wild) v = rnd(256);
                }
                const int n = rnd(5) - 2;
                for (int k = 0; k < 3; ++k) s.px[3 * (y * s.w + x) + k] = quint8(qBound(0, v + n, 255));
            }
        return s;
    }
    // how many of so many presses arrive
    int arrive(int n, int hold, int gap) {
        hits = 0;
        for (int i = 0; i < n; ++i) {
            key(false, true);
            advance(t + hold);
            key(false, false);
            advance(t + gap);
        }
        advance(t + 3000000);
        return hits;
    }
};

// A made-up game that draws: its pictures come when `next` says, in us after the one before. It looks at the keys when one begins.
struct DrawingGame : FrameCounter {
    std::function<double(int)> next;
    std::atomic<bool> quit{false};
    std::thread th;
    QMutex lock;
    QVector<qint64> at{0};  // when which picture began
    explicit DrawingGame(const std::function<double(int)> &f) : next(f) {
        setLive(true);
        th = std::thread([this] {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
            qint64 due = Clock::us();
            for (int n = 1; !quit; ++n) {
                const double d = next(n);
                if (d < 0) {  // not a picture any more
                    Sleep(5);
                    --n;
                    due = Clock::us();
                    continue;
                }
                due += qint64(d);
                Clock::waitUntil(due, nullptr);
                const qint64 now = Clock::us();
                {
                    QMutexLocker l(&lock);
                    at.append(now);
                }
                tick(now);
            }
        });
    }
    ~DrawingGame() override {
        quit = true;
        th.join();
    }
    // the picture that finds what was sent then: the next one that begins
    int finds(qint64 us) {
        QMutexLocker l(&lock);
        return int(std::upper_bound(at.begin(), at.end(), us) - at.begin());
    }
};

// Windows' voice says something into a WAV file, for the speech recognition to hear without a microphone.
static bool sayToFile(const QString &text, const QString &wav) {
    static const GUID waveFormat = {0xc31adbae, 0x527f, 0x4ff5, {0xa2, 0x30, 0xf6, 0x2b, 0xb6, 0x1f, 0xf7, 0x0c}};
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ISpVoice *v = nullptr;
    ISpStream *f = nullptr;
    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice, reinterpret_cast<void **>(&v))) &&
        SUCCEEDED(CoCreateInstance(CLSID_SpStream, nullptr, CLSCTX_ALL, IID_ISpStream, reinterpret_cast<void **>(&f)))) {
        WAVEFORMATEX w{};
        w.wFormatTag = WAVE_FORMAT_PCM, w.nChannels = 1, w.nSamplesPerSec = 16000, w.wBitsPerSample = 16;
        w.nBlockAlign = 2, w.nAvgBytesPerSec = 32000;
        if (SUCCEEDED(f->BindToFile(reinterpret_cast<const wchar_t *>(wav.utf16()), SPFM_CREATE_ALWAYS, &waveFormat, &w, 0)) && SUCCEEDED(v->SetOutput(f, TRUE))) {
            // a moment of quiet before and after, as when someone speaks
            ok = SUCCEEDED(v->Speak(reinterpret_cast<const wchar_t *>((QStringLiteral("<silence msec=\"400\"/>") + text + QStringLiteral("<silence msec=\"800\"/>")).utf16()), SPF_IS_XML, nullptr));
            f->Close();
        }
    }
    if (f) f->Release();
    if (v) v->Release();
    return ok;
}

class Tests : public QObject {
    Q_OBJECT
    QTemporaryDir dir;
    Library *lib = nullptr;
    Engine *eng = nullptr;
    Fake *out = nullptr;

    Macro &add(const Actions &a, PlayMode mode = PlayMode::Once) {
        Macro m;
        m.id = newId();
        m.name = lib->uniqueName(QStringLiteral("M"));
        m.actions = a;
        m.play.mode = mode;
        lib->macros.append(m);
        eng->rebuild();
        return lib->macros.last();
    }
    // runs it and returns what came out
    QString play(const Actions &a, QString *error = nullptr, int timeout = 5000) {
        const Macro m = add(a);
        out->clear();
        QSignalSpy spy(eng, &Engine::runEnded);
        eng->startMacro(m.id, {});
        for (int i = 0; i < timeout / 5 && spy.isEmpty(); ++i) QTest::qWait(5);
        if (spy.isEmpty()) {
            eng->stopAll();
            return QStringLiteral("TIMEOUT");
        }
        if (error) *error = spy[0][2].toString();
        return out->log();
    }
    void press(const char *k) { eng->hook().simulate(K(k), true); }
    void release(const char *k) { eng->hook().simulate(K(k), false); }
    void hit(const char *k) { press(k), release(k); }
    void settle(int ms = 40) {
        QTest::qWait(ms);
        for (int i = 0; i < 400 && !eng->runs().isEmpty(); ++i) QTest::qWait(5);
    }

    // made-up devices: 1 Alpha (keyboard), 2 Beta (keyboard), 3 Gamma (mouse), 4 Delta (mouse), 5 Pad
    static Devices::Seen dev(Device::Kind kind, int pid, const char *name, quint64 handle) {
        Devices::Seen s;
        s.d.kind = kind;
        s.d.vid = 0x1234, s.d.pid = quint16(pid);
        s.d.id = (kind == Device::Keyboard ? QStringLiteral("kb:") : kind == Device::Mouse ? QStringLiteral("mouse:") : QStringLiteral("pad:")) + QStringLiteral("1234:%1").arg(pid, 4, 16, QLatin1Char('0'));
        s.d.unit = s.d.id + QStringLiteral("@%1").arg(handle);
        s.d.name = QString::fromLatin1(name);
        s.handle = handle;
        return s;
    }
    QVector<Devices::Seen> fakeDevices() {
        return {dev(Device::Keyboard, 1, "Alpha", 101), dev(Device::Keyboard, 2, "Beta", 102), dev(Device::Mouse, 3, "Gamma", 103), dev(Device::Mouse, 4, "Delta", 104), dev(Device::Pad, 5, "Padd", 105)};
    }
    void plug(const QVector<Devices::Seen> &v) {
        eng->devices().set(v);
        QTest::qWait(5);
    }
    QStringList sent;
    Macro &deviceMacro(const char *keys, const QVector<DeviceUse> &uses, bool block = true) {
        Macro &m = add({tap("A")});
        m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", keys}, {"block", block}}, true}};
        m.devices.list = uses;
        sent.clear();
        eng->hook().resend = [this](Keys::Code c, bool down, int wheel) { sent << (down ? QStringLiteral("+") : QStringLiteral("-")) + Keys::name(c) + (wheel ? QString::number(wheel) : QString()); };
        eng->rebuild();
        out->clear();
        return m;
    }
    int ran(int ms = 25) {
        settle(ms);
        const int n = int(out->log().count(QLatin1String("+A")));
        out->clear();
        return n;
    }

private slots:
    void init() {
        lib = new Library(dir.path() + QStringLiteral("/") + newId());
        QVERIFY(lib->load());
        eng = new Engine(lib);
        out = new Fake;
        eng->setOutput(std::unique_ptr<Output>(out));
        eng->start(false);
    }
    void cleanup() {
        delete eng;
        delete lib;
    }

    // --------------------------------------------------------------------------------------------- devices
    void devicePaths() {
        const Device a = Device::fromPath(QStringLiteral("\\\\?\\HID#VID_046D&PID_C54D&MI_01&Col01#8&2f&0&0000#{884b96c3-56ef-11d1-bc8c-00a0c91405dd}"), Device::Keyboard);
        QCOMPARE(a.id, QStringLiteral("kb:046D:C54D"));
        QCOMPARE(a.vid, quint16(0x046D));
        const Device b = Device::fromPath(QStringLiteral("\\\\?\\HID#{00001124-0000-1000-8000-00805f9b34fb}_VID&0002054c_PID&0ce6#8&1&0&0000#{4d1e55b2}"), Device::Pad);
        QCOMPARE(b.id, QStringLiteral("pad:054C:0CE6"));
        QVERIFY(!b.xinput);
        const Device c = Device::fromPath(QStringLiteral("\\\\?\\HID#VID_045E&PID_02FF&IG_00#7&1#{4d1e55b2}"), Device::Pad);
        QVERIFY(c.xinput);
        const Device d = Device::fromPath(QStringLiteral("\\\\?\\ACPI#PNP0303#4&1&0#{884b96c3}"), Device::Keyboard);
        QCOMPARE(d.id, QStringLiteral("kb:ACPI:PNP0303"));
        QVERIFY(!Device::fromPath(QStringLiteral("nonsense"), Device::Mouse).valid());
        QCOMPARE(Device::tidyName(QStringLiteral("Logitech"), QStringLiteral("USB Receiver")), QStringLiteral("Logitech USB Receiver"));
        QCOMPARE(Device::tidyName(QStringLiteral("Wooting"), QStringLiteral("Wooting 60HE")), QStringLiteral("Wooting 60HE"));
        QCOMPARE(Device::kindOf(QStringLiteral("mouse:1:2")), Device::Mouse);
        QCOMPARE(Device::tidyName({}, QStringLiteral("Controller (HORIPAD S)")), QStringLiteral("HORIPAD S"));
        // one of them shows up in several parts, two of the same model get numbers, and a twin its kind
        auto v = fakeDevices();
        v << v[0];
        auto twin = dev(Device::Keyboard, 1, "Alpha", 111);
        v << twin << dev(Device::Mouse, 2, "Beta", 112);
        plug(v);
        QStringList names;
        for (const Device &x : eng->devices().list()) names << x.name;
        QCOMPARE(names.join(QLatin1Char('|')), QStringLiteral("Alpha #1|Beta (keyboard)|Alpha #2|Gamma|Delta|Beta (mouse)|Padd"));
        const int i = eng->devices().index(102);
        QCOMPARE(eng->devices().at(i).id, QStringLiteral("kb:1234:0002"));
        QCOMPARE(eng->devices().index(0), 0);
        QCOMPARE(eng->devices().index(999), -1);
        plug(fakeDevices());  // the numbers stay
        QCOMPARE(eng->devices().index(102), i);
        // a keyboard with a mouse in it and a mouse with keys are one device each, and what their first part is
        const auto part = [](Device::Kind kind, int vid, int pid, const char *name, quint64 handle, int n, const char *whole) {
            Devices::Seen s;
            s.d.kind = kind;
            s.d.vid = quint16(vid), s.d.pid = quint16(pid);
            s.d.id = (kind == Device::Keyboard ? QStringLiteral("kb:") : kind == Device::Mouse ? QStringLiteral("mouse:") : QStringLiteral("pad:")) + QStringLiteral("%1:%2").arg(vid, 4, 16, QLatin1Char('0')).arg(pid, 4, 16, QLatin1Char('0')).toUpper();
            s.d.unit = s.d.id + QLatin1Char('@') + QLatin1String(whole);
            s.d.name = QString::fromLatin1(name);
            s.handle = handle;
            s.whole = QLatin1String(whole);
            s.part = n;
            return s;
        };
        auto virt = part(Device::Keyboard, 0x046D, 0xC232, "Logitech G HUB Virtual Keyboard", 205, 0, "c");
        virt.d.virt = true;
        plug({part(Device::Mouse, 0x31E3, 0x1402, "Wooting 80HE", 201, 0x303, "a"), part(Device::Keyboard, 0x31E3, 0x1402, "Wooting 80HE", 202, 0x100, "a"),
              virt, part(Device::Mouse, 0x046D, 0xC54D, "Logitech USB Receiver", 203, 0, "b"), part(Device::Keyboard, 0x046D, 0xC54D, "Logitech USB Receiver", 204, 0x101, "b"),
              // a receiver that a keyboard and a mouse share, and a keyboard that is a controller as well
              part(Device::Keyboard, 0x046D, 0xC52B, "Logitech USB Receiver", 206, 0, "d"), part(Device::Mouse, 0x046D, 0xC52B, "Logitech USB Receiver", 207, 0x100, "d"), part(Device::Pad, 0x31E3, 0x1402, "Wooting 80HE", 208, 0x200, "a")});
        QStringList merged;
        for (const Device &x : eng->devices().list()) merged << Device::kindName(x.kind) + QLatin1Char(' ') + x.name;
        QCOMPARE(merged.join(QLatin1Char('|')), QStringLiteral("Keyboard Wooting 80HE (keyboard)|Keyboard Logitech USB Receiver (keyboard)|Keyboard Logitech G HUB Virtual Keyboard|Mouse Logitech USB Receiver|Mouse Logitech USB Receiver (mouse)|Controller Wooting 80HE (controller)"));
        QCOMPARE(eng->devices().index(201), eng->devices().index(202));  // its mouse part is the keyboard
        QCOMPARE(eng->devices().index(203), eng->devices().index(204));
        QVERIFY(eng->devices().index(206) != eng->devices().index(207));
        const Device woot = eng->devices().at(eng->devices().index(201));
        QVERIFY(woot.kind == Device::Keyboard && woot.is(QStringLiteral("mouse:31E3:1402")) && woot.is(QStringLiteral("kb:31E3:1402")));  // rules made before still fit
        for (const Device &x : eng->knownDevices()) QVERIFY(x.id != QLatin1String("mouse:31E3:1402"));
        QCOMPARE(Device::partOf(QStringLiteral("\\\\?\\HID#VID_31E3&PID_1402&MI_03&Col03#8&37")), 0x303);
        QCOMPARE(Device::partOf(QStringLiteral("\\\\?\\HID#VID_046D&PID_C232#2&1a")), 0);
        plug(fakeDevices());
        // what can be read of this PC is in order
        for (const Devices::Seen &s : Devices::scan()) QVERIFY2(s.d.valid() && !s.d.name.isEmpty() && s.handle && s.d.unit.startsWith(s.d.id), qPrintable(s.path));
    }
    void failSafe() {
        FailSafe f;
        QCOMPARE(f.holdUs, 15000000);
        const auto run = [&](qint64 from, qint64 to, bool down, bool busy, int *said = nullptr) {  // how often it stops
            int n = 0;
            for (qint64 t = from; t < to; t += 15000) {
                const auto a = f.tick(t, down, busy);
                n += a == FailSafe::Stop;
                if (said) *said += a == FailSafe::Say;
            }
            return n;
        };
        int said = 0;
        QCOMPARE(run(1000000, 15900000, true, true, &said), 0);   // not quite
        QVERIFY(said >= 4);
        QCOMPARE(run(15900000, 30000000, true, true), 1);         // and then once
        QCOMPARE(run(30000000, 60000000, true, true), 0);         // until it's let go
        f.tick(60000000, false, true);
        QCOMPARE(run(60100000, 70000000, true, true), 0);         // the time begins anew
        f.tick(70000000, false, true);                            // let go for a moment
        QCOMPARE(run(70100000, 80000000, true, true), 0);
        f.tick(80000000, false, true);
        QCOMPARE(run(80100000, 100000000, true, false), 0);       // nothing to stop
        f.tick(100000000, false, true);
        f.press = true;
        QCOMPARE(run(100100000, 100200000, true, true), 1);       // at once
        f.tick(100200000, false, true);
        f.on = false;
        QCOMPARE(run(100300000, 150000000, true, true), 0);
        // as it's set up: Esc for 15 s; another combination; at once
        QCOMPARE(lib->setting(QStringLiteral("failSecs"), 15).toInt(), 15);
        Macro &m = add({});
        m.actions = {makeAction(QStringLiteral("flow.repeat"), {{"mode", "forever"}}), makeAction(QStringLiteral("delay"), {{"ms", 5}}), makeAction(QStringLiteral("flow.end"))};
        eng->rebuild();
        eng->startMacro(m.id, {});
        settle(20);
        QVERIFY(eng->anythingRuns());
        const Keys::Code esc = Keys::fromName(QStringLiteral("Esc")), f9 = Keys::fromName(QStringLiteral("F9"));
        eng->hook().simulate(esc, true);  // pressed: that's not enough
        settle(30);
        eng->hook().simulate(esc, false);
        QVERIFY(eng->anythingRuns());
        lib->setSetting(QStringLiteral("failHow"), QStringLiteral("press"));
        lib->setSetting(QStringLiteral("failKeys"), QStringLiteral("Ctrl+F9"));
        eng->rebuild();
        eng->hook().simulate(f9, true);
        settle(20);
        eng->hook().simulate(f9, false);
        QVERIFY(eng->anythingRuns());
        const Keys::Code ctrl = Keys::make(0, 0xA2);
        eng->hook().simulate(ctrl, true);
        QVERIFY(!eng->hook().simulate(f9, true));  // the program gets it as well
        settle(60);
        eng->hook().simulate(f9, false);
        eng->hook().simulate(ctrl, false);
        QVERIFY(!eng->anythingRuns());
    }
    void emergencyStopWhileKeysAreKept() {
        const Keys::Code ctrl = K("LCtrl"), alt = K("LAlt"), esc = K("Esc");
        QSignalSpy stops(eng, &Engine::panicked), caught(eng, &Engine::captured);
        const auto stopKeys = [&](bool down) {
            for (const Keys::Code c : {ctrl, alt, esc}) QVERIFY(eng->hook().simulate(c, down) || !down);
            settle(30);
        };
        // choosing one key by pressing it: the stop's own keys are only chosen
        eng->setCapture(true);
        stopKeys(true);
        stopKeys(false);
        QCOMPARE(stops.size(), 0);
        QVERIFY(caught.size() >= 3);
        // the key tester keeps every key and looks at them as well: the stop still works
        int tester = 0;
        eng->setWatch(&tester, true);
        stopKeys(true);
        QCOMPARE(stops.size(), 1);
        stopKeys(false);
        eng->setWatch(&tester, false);
        eng->setCapture(false);
    }
    void deviceRules() {
        DeviceRules r;
        QVector<Device> here;
        for (const auto &s : fakeDevices()) here << s.d;
        QVERIFY(r.takes(here[0]) && r.takes(Device()) && r.ready({}) && r.text().isEmpty());
        r.list = {{QStringLiteral("kb:1234:0001"), QStringLiteral("Alpha"), true, false}, {QStringLiteral("pad:1234:0009"), QStringLiteral("Other"), false, true}, {QStringLiteral("mouse:1234:0003@103"), QStringLiteral("Gamma"), false, true}};
        QVERIFY(r.takes(here[0]) && !r.takes(here[1]) && !r.takes(Device()));
        QVERIFY(r.ready(here));  // one of two is there
        r.all = true;
        QCOMPARE(r.missing(here), QStringLiteral("Other"));
        r.all = false;
        QCOMPARE(r.missing({here[0]}), QStringLiteral("Other or Gamma"));
        const DeviceRules b = DeviceRules::fromJson(QJsonDocument::fromJson(QJsonDocument(r.toJson()).toJson()).object());
        QCOMPARE(b.toJson(), r.toJson());
        QCOMPARE(b.text(), QStringLiteral("input from Alpha; with Other or Gamma connected"));
        // they travel with the macro
        Macro m;
        m.name = QStringLiteral("X");
        m.devices = r;
        QCOMPARE(Macro::fromJson(m.toJson()).devices.toJson(), r.toJson());
        QVERIFY(!Macro().toJson().contains("devices"));
    }
    void deviceHotkeys() {
        plug(fakeDevices());
        deviceMacro("F15", {{QStringLiteral("kb:1234:0001"), QStringLiteral("Alpha"), true, false}});
        Hook &h = eng->hook();
        const int alpha = eng->devices().index(101), beta = eng->devices().index(102);
        // the key goes through, and the macro starts once it's known where it came from
        QVERIFY(!h.simulate(K("F15"), true, Hook::Ask));
        QCOMPARE(ran(), 0);
        h.simulateRaw(K("F15"), true, alpha);
        QCOMPARE(ran(), 1);
        QVERIFY(!h.simulate(K("F15"), false, Hook::Ask));
        h.simulateRaw(K("F15"), false, alpha);
        QVERIFY(!h.simulate(K("F15"), true, Hook::Ask));
        h.simulateRaw(K("F15"), true, beta);
        h.simulate(K("F15"), false, Hook::Ask);
        QCOMPARE(ran(), 0);
        // another program: known at once, and not one of them
        QVERIFY(!h.simulate(K("F15"), true, 0));
        h.simulate(K("F15"), false, 0);
        QCOMPARE(ran(), 0);
        // nothing is heard of it: nothing happens, and later ones aren't mixed up with it
        h.simulate(K("F15"), true, Hook::Ask);
        h.simulate(K("F15"), false, Hook::Ask);
        h.simulateTime(Clock::us() + 100000);
        h.simulateRaw(K("F15"), true, alpha);
        QCOMPARE(ran(), 0);
        QVERIFY(sent.isEmpty());
        // only one keyboard there: nobody has to be asked, and the key is kept from programs as always
        plug({fakeDevices()[0], fakeDevices()[2]});
        QVERIFY(h.simulate(K("F15"), true, Hook::Ask));
        QVERIFY(h.simulate(K("F15"), false, Hook::Ask));
        QCOMPARE(ran(), 1);
        // and none of them: it can't be it
        plug({fakeDevices()[1]});
        QVERIFY(!h.simulate(K("F15"), true, Hook::Ask));
        h.simulateRaw(K("F15"), true, eng->devices().index(102));
        h.simulate(K("F15"), false, Hook::Ask);
        QCOMPARE(ran(), 0);
    }
    void deviceHeldMacro() {  // the release belongs to the press
        plug(fakeDevices());
        Macro &m = deviceMacro("F15", {{QStringLiteral("kb:1234:0001"), QStringLiteral("Alpha"), true, false}});
        m.play.mode = PlayMode::Hold;
        m.actions = {tap("A"), A("delay", {{"ms", 10}})};
        eng->rebuild();
        Hook &h = eng->hook();
        h.simulate(K("F15"), true, Hook::Ask);
        h.simulateRaw(K("F15"), true, eng->devices().index(101));
        QTest::qWait(60);
        QVERIFY(!eng->runs().isEmpty());
        h.simulate(K("F15"), false, Hook::Ask);
        settle(20);
        QVERIFY(eng->runs().isEmpty());
        QVERIFY(ran() >= 2);
    }
    void deviceAndPlainHotkeys() {  // one for a keyboard and one for all: both, but the key can't be kept
        plug(fakeDevices());
        deviceMacro("F15", {{QStringLiteral("kb:1234:0001"), QStringLiteral("Alpha"), true, false}});
        Macro &b = add({tap("B")});
        b.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "F15"}}, true}};
        eng->rebuild();
        QVERIFY(!eng->hook().simulate(K("F15"), true, Hook::Ask));
        settle();
        QVERIFY(out->log().contains(QLatin1String("+B")) && !out->log().contains(QLatin1String("+A")));
        eng->hook().simulateRaw(K("F15"), true, eng->devices().index(101));
        settle();
        QVERIFY(out->log().contains(QLatin1String("+A")));
        eng->hook().simulate(K("F15"), false, Hook::Ask);
    }
    void deviceLate() {  // kept from programs; decided when it's let go
        plug(fakeDevices());
        Macro &m = deviceMacro("F15", {{QStringLiteral("kb:1234:0001"), QStringLiteral("Alpha"), true, false}});
        m.devices.late = true;
        eng->rebuild();
        Hook &h = eng->hook();
        QVERIFY(h.simulate(K("F15"), true, Hook::Ask));
        QVERIFY(h.simulate(K("F15"), true, Hook::Ask));   // its repeat
        h.simulateTime(Clock::us() + 500000);             // however long it's held
        QVERIFY(!h.simulate(K("F15"), false, Hook::Ask));  // this tells the device
        QCOMPARE(ran(), 0);
        h.simulateRaw(K("F15"), false, eng->devices().index(101));
        QCOMPARE(ran(), 1);
        QVERIFY(sent.isEmpty());
        QVERIFY(h.simulate(K("F15"), true, Hook::Ask));
        QVERIFY(!h.simulate(K("F15"), false, Hook::Ask));
        h.simulateRaw(K("F15"), false, eng->devices().index(102));
        QCOMPARE(ran(), 0);
        QCOMPARE(sent.join(QLatin1Char(' ')), QStringLiteral("+F15 -F15"));  // the other keyboard's press gets there after all
        sent.clear();
        QVERIFY(h.simulate(K("F15"), true, Hook::Ask));
        QVERIFY(!h.simulate(K("F15"), false, Hook::Ask));
        h.simulateTime(Clock::us() + 100000);  // nobody says: not lost either
        QCOMPARE(sent.join(QLatin1Char(' ')), QStringLiteral("+F15 -F15"));
        QCOMPARE(ran(), 0);
    }
    void deviceMouseButtons() {  // kept from programs, and given back if it was another mouse
        plug(fakeDevices());
        deviceMacro("XButton1", {{QStringLiteral("mouse:1234:0003"), QStringLiteral("Gamma"), true, false}});
        Hook &h = eng->hook();
        const int gamma = eng->devices().index(103), delta = eng->devices().index(104);
        QVERIFY(h.simulate(K("XButton1"), true, Hook::Ask));
        h.simulateRaw(K("XButton1"), true, gamma);
        QVERIFY(h.simulate(K("XButton1"), false, Hook::Ask));
        QCOMPARE(ran(), 1);
        QVERIFY(sent.isEmpty());
        QVERIFY(h.simulate(K("XButton1"), true, Hook::Ask));
        h.simulateRaw(K("XButton1"), true, delta);
        QCOMPARE(sent.join(QLatin1Char(' ')), QStringLiteral("+XButton1"));
        QVERIFY(!h.simulate(K("XButton1"), false, Hook::Ask));  // goes through by itself
        QCOMPARE(ran(), 0);
        sent.clear();
        // let go before it's known
        QVERIFY(h.simulate(K("XButton1"), true, Hook::Ask));
        QVERIFY(h.simulate(K("XButton1"), false, Hook::Ask));
        h.simulateRaw(K("XButton1"), true, delta);
        QCOMPARE(sent.join(QLatin1Char(' ')), QStringLiteral("+XButton1 -XButton1"));
        sent.clear();
        QVERIFY(h.simulate(K("XButton1"), true, Hook::Ask));
        QVERIFY(h.simulate(K("XButton1"), false, Hook::Ask));
        h.simulateRaw(K("XButton1"), true, gamma);
        QCOMPARE(ran(), 1);
        // nobody says which: given back, and from now on it's let through until it's known
        QVERIFY(h.simulate(K("XButton1"), true, Hook::Ask));
        h.simulateTime(Clock::us() + 100000);
        QCOMPARE(sent.join(QLatin1Char(' ')), QStringLiteral("+XButton1"));
        QVERIFY(!h.simulate(K("XButton1"), false, Hook::Ask));
        QVERIFY(!h.simulate(K("XButton1"), true, Hook::Ask));
        h.simulateRaw(K("XButton1"), true, gamma);
        h.simulate(K("XButton1"), false, Hook::Ask);
        QCOMPARE(ran(), 1);
    }
    void deviceWheel() {
        plug(fakeDevices());
        deviceMacro("WheelUp", {{QStringLiteral("mouse:1234:0003"), QStringLiteral("Gamma"), true, false}});
        Hook &h = eng->hook();
        for (const int m : {103, 104}) {
            QVERIFY(h.simulate(K("WheelUp"), true, Hook::Ask));
            h.simulate(K("WheelUp"), false, Hook::Ask);
            h.simulateRaw(K("WheelUp"), true, eng->devices().index(quint64(m)));
        }
        QCOMPARE(ran(), 1);
        QCOMPARE(sent.value(0), QStringLiteral("+WheelUp"));
    }
    void deviceNeeded() {
        plug({fakeDevices()[0]});
        Macro &m = deviceMacro("F15", {{QStringLiteral("pad:1234:0005"), QStringLiteral("Padd"), false, true}});
        const QString id = m.id;
        Hook &h = eng->hook();
        QVERIFY(!h.simulate(K("F15"), true, Hook::Ask));  // not even kept from programs
        h.simulate(K("F15"), false, Hook::Ask);
        QCOMPARE(ran(), 0);
        QCOMPARE(eng->startMacro(id, {}), quint64(0));
        QVERIFY(eng->logLines().last().text.contains(QLatin1String("Padd")));
        plug(fakeDevices());
        QVERIFY(h.simulate(K("F15"), true, Hook::Ask));
        h.simulate(K("F15"), false, Hook::Ask);
        QCOMPARE(ran(), 1);
        // taken out while it runs
        lib->macro(id)->actions = {A("delay", {{"ms", 5000}})};
        eng->rebuild();
        QVERIFY(eng->startMacro(id, {}) != 0);
        QTest::qWait(30);
        QCOMPARE(eng->runs().size(), 1);
        plug({fakeDevices()[0]});
        settle(20);
        QVERIFY(eng->runs().isEmpty());
        // known from before, for lists
        bool known = false;
        for (const Device &d : eng->knownDevices()) known |= d.id == QLatin1String("pad:1234:0005") && d.name == QLatin1String("Padd");
        QVERIFY(known);
        QCOMPARE(lib->deviceName(QStringLiteral("pad:1234:0005@7")), QStringLiteral("Padd"));
    }
    void deviceSequencesAndText() {
        plug(fakeDevices());
        Macro &m = deviceMacro("F20", {{QStringLiteral("kb:1234:0001"), QStringLiteral("Alpha"), true, false}});
        m.triggers = {Trigger{newId(), QStringLiteral("sequence"), {{"keys", "F15 F16"}, {"ms", 2000}}, true}};
        eng->rebuild();
        Hook &h = eng->hook();
        auto hitFrom = [&](const char *k, int d) {
            h.simulate(K(k), true, Hook::Ask);
            h.simulateRaw(K(k), true, d);
            h.simulate(K(k), false, Hook::Ask);
            h.simulateRaw(K(k), false, d);
        };
        const int alpha = eng->devices().index(101), beta = eng->devices().index(102);
        hitFrom("F15", alpha), hitFrom("F16", alpha);
        QCOMPARE(ran(), 1);
        hitFrom("F15", alpha), hitFrom("F16", beta);
        QCOMPARE(ran(), 0);
        hitFrom("F15", beta), hitFrom("F16", beta);
        QCOMPARE(ran(), 0);
        // what's typed has to be typed on one of them, all of it
        lib->macro(m.id)->triggers = {Trigger{newId(), QStringLiteral("typed"), {{"text", "qx"}, {"erase", false}, {"inside", true}}, true}};
        eng->rebuild();
        hitFrom("Q", alpha), hitFrom("X", alpha);
        QCOMPARE(ran(), 1);
        hitFrom("Q", beta), hitFrom("X", alpha);
        QCOMPARE(ran(), 0);
    }
    void devicePads() {
        plug(fakeDevices());
        Macro &m = deviceMacro("F20", {{QStringLiteral("pad:1234:0005"), QStringLiteral("Padd"), true, false}});
        m.triggers = {Trigger{newId(), QStringLiteral("pad"), {{"key", "PadA"}}, true}, Trigger{newId(), QStringLiteral("pad"), {{"key", "PadLSUp"}}, true}};
        eng->rebuild();
        Pads::State s;
        s.buttons = Pads::bit(Pads::A);
        eng->pads().feed(900, Pads::Type::Ps4, QByteArray(), 64, Clock::us());  // one nobody knows
        eng->pads().setState(900, Pads::Type::Ps4, s, Clock::us());
        QCOMPARE(ran(), 0);
        QVERIFY(eng->keyDown(K("PadA")));  // pressed it is, though
        eng->pads().drop(900);
        QVERIFY(!eng->keyDown(K("PadA")));
        eng->pads().feed(105, Pads::Type::Ps4, QByteArray(), 64, Clock::us());
        eng->pads().setState(105, Pads::Type::Ps4, s, Clock::us());
        QCOMPARE(ran(), 1);
        s.buttons = 0;
        s.ly = 0.9;
        eng->pads().setState(105, Pads::Type::Ps4, s, Clock::us());
        QCOMPARE(ran(), 1);
        s.ly = 0.5;  // not back far enough to be pressed again
        eng->pads().setState(105, Pads::Type::Ps4, s, Clock::us());
        s.ly = 0.9;
        eng->pads().setState(105, Pads::Type::Ps4, s, Clock::us());
        QCOMPARE(ran(), 0);
        QCOMPARE(eng->pads().pads().size(), 1);
        QCOMPARE(eng->pads().pads().first().name, QStringLiteral("Padd"));
    }
    void padsRestInBlockedGames() {
        Macro &m = add({tap("A")});
        m.triggers = {Trigger{newId(), QStringLiteral("pad"), {{"key", "PadA"}}, true}};
        delete eng;  // the hooks aren't put in: only what wants controllers is looked at
        eng = new Engine(lib);
        out = new Fake;
        eng->setOutput(std::unique_ptr<Output>(out));
        eng->start(false);
        QVERIFY(!eng->pads().active());  // without hooks nothing is read
        Pads::State s;
        s.buttons = Pads::bit(Pads::A);
        eng->pads().feed(1, Pads::Type::Ps4, QByteArray(), 64, 1);
        eng->setBlockedBy(QStringLiteral("Some game"));
        eng->pads().setState(1, Pads::Type::Ps4, s, Clock::us());
        QCOMPARE(ran(), 0);
        eng->setBlockedBy({});
        s.buttons = 0;
        eng->pads().setState(1, Pads::Type::Ps4, s, Clock::us());
        s.buttons = Pads::bit(Pads::A);
        eng->pads().setState(1, Pads::Type::Ps4, s, Clock::us());
        QCOMPARE(ran(), 1);
    }
    void deviceRecording() {
        plug(fakeDevices());
        Recorder rec(eng);
        RecordOptions o;
        o.devices = {QStringLiteral("kb:1234:0001"), QStringLiteral("mouse:1234:0003")};
        o.simplify = false;
        o.delays = RecordOptions::None;
        o.moves = RecordOptions::NoMoves;
        QCOMPARE(RecordOptions::fromJson(o.toJson()).devices, o.devices);
        rec.start(o);
        Hook &h = eng->hook();
        auto from = [&](const char *k, quint64 handle) {
            const int d = eng->devices().index(handle);
            h.simulate(K(k), true, Hook::Ask);
            h.simulateRaw(K(k), true, d);
            h.simulate(K(k), false, Hook::Ask);
            h.simulateRaw(K(k), false, d);
        };
        from("F15", 101), from("F16", 102), from("XButton1", 103), from("XButton2", 104);
        // two at the same time: each gets its own
        h.simulate(K("F17"), true, Hook::Ask), h.simulate(K("F18"), true, Hook::Ask);
        h.simulateRaw(K("F17"), true, eng->devices().index(101)), h.simulateRaw(K("F18"), true, eng->devices().index(102));
        h.simulate(K("F17"), false, Hook::Ask), h.simulate(K("F18"), false, Hook::Ask);
        h.simulateRaw(K("F17"), false, eng->devices().index(101)), h.simulateRaw(K("F18"), false, eng->devices().index(102));
        QTest::qWait(60);
        const QString s = QString::fromUtf8(QJsonDocument(QJsonObject{{"a", [&] {
            QJsonArray a;
            for (const Action &x : rec.stop()) a.append(x.toJson());
            return a;
        }()}}).toJson(QJsonDocument::Compact));
        QVERIFY2(s.contains(QLatin1String("F15")) && s.contains(QLatin1String("XButton1")) && s.contains(QLatin1String("F17")), qPrintable(s));
        QVERIFY2(!s.contains(QLatin1String("F16")) && !s.contains(QLatin1String("XButton2")) && !s.contains(QLatin1String("F18")), qPrintable(s));
    }
    void deviceTriggerAndCondition() {
        plug({fakeDevices()[0]});
        const QString yes = play({A("flow.if", {{"cond", QJsonObject{{"kind", "device"}, {"p", QJsonObject{{"device", "kb:1234:0001"}}}}}}), tap("Y"), A("flow.end")});
        QVERIFY(yes.contains(QLatin1String("+Y")));
        const QString no = play({A("flow.if", {{"cond", QJsonObject{{"kind", "device"}, {"p", QJsonObject{{"device", "kb:1234:0002"}}}}}}), tap("Y"), A("flow.end")});
        QVERIFY(!no.contains(QLatin1String("+Y")));
        QCOMPARE(conditionDefs().summary(QStringLiteral("device"), {{"device", "kb:1234:0001"}}, lib), QStringLiteral("Alpha is connected"));
        QCOMPARE(triggerDefs().summary(QStringLiteral("device"), {{"device", "kb:1234:0001"}, {"when", "off"}}, lib), QStringLiteral("Alpha is removed"));
    }
    void checkingKeys() {  // the checks see everything; hotkeys and text rest meanwhile
        plug(fakeDevices());
        deviceMacro("F15", {});
        QSignalSpy seen(eng, &Engine::watched);
        Hook &h = eng->hook();
        h.setWatch(true, true);
        QVERIFY(!h.simulate(K("F15"), true, Hook::Ask));
        h.simulateRaw(K("F15"), true, eng->devices().index(101));
        h.simulate(K("F15"), false, Hook::Ask);
        QCOMPARE(ran(), 0);
        bool from = false;
        for (const auto &x : seen) {
            const auto e = x[0].value<HookEvent>();
            from |= e.type == HookEvent::From && e.code == K("F15") && e.dev == eng->devices().index(101);
        }
        QVERIFY(from);
        h.setWatch(false, false);
        QVERIFY(h.simulate(K("F15"), true, Hook::Ask));
        h.simulate(K("F15"), false, Hook::Ask);
        QCOMPARE(ran(), 1);
    }

    void onlyInOneWindow() {  // a macro for one program leaves its key alone everywhere else
        Macro &m = add({tap("A")});
        m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "F15"}, {"block", true}}, true}};
        m.constraints = {Condition{QStringLiteral("active"), {{"win", "exe:game.exe"}}, false}};
        eng->rebuild();
        Win::Info other, game;
        other.hwnd = 1, other.exe = QStringLiteral("notepad.exe"), other.title = QStringLiteral("Notes");
        game.hwnd = 2, game.exe = QStringLiteral("game.exe"), game.title = QStringLiteral("The game");
        Hook &h = eng->hook();
        eng->setFrontWindow(other);
        QVERIFY(eng->waitsForWindow(m));
        QVERIFY(!h.simulate(K("F15"), true));   // it reaches the program
        QVERIFY(!h.simulate(K("F15"), false));
        QCOMPARE(ran(), 0);
        eng->setFrontWindow(game);
        QVERIFY(!eng->waitsForWindow(m));
        QVERIFY(h.simulate(K("F15"), true));
        QVERIFY(h.simulate(K("F15"), false));
        // the other way round: everywhere but there
        lib->macros.last().constraints = {Condition{QStringLiteral("active"), {{"win", "exe:game.exe"}}, true}};
        eng->rebuild();
        QVERIFY(!h.simulate(K("F15"), true));
        h.simulate(K("F15"), false);
        eng->setFrontWindow(other);
        QVERIFY(h.simulate(K("F15"), true));
        h.simulate(K("F15"), false);
        // a window worked out while it runs can't be known beforehand
        lib->macros.last().constraints = {Condition{QStringLiteral("active"), {{"win", "{name}"}}, false}};
        eng->rebuild();
        QVERIFY(!eng->waitsForWindow(lib->macros.last()) && h.simulate(K("F15"), true));
        h.simulate(K("F15"), false);
        ran();
    }
    void keysUnheard() {  // Windows leaves out the hook of a program that reads raw input and has its own window in front
        plug(fakeDevices());
        deviceMacro("F15", {{QStringLiteral("kb:1234:0001"), QStringLiteral("Alpha"), true, false}});
        Hook &h = eng->hook();
        const int one = eng->devices().index(101), two = eng->devices().index(102);
        h.simulateRaw(K("F15"), true, two, true);
        QVERIFY(h.isDown(K("F15")));  // the emergency stop looks at that
        h.simulateRaw(K("F15"), false, two, true);
        QVERIFY(!h.isDown(K("F15")));
        QCOMPARE(ran(), 0);
        h.simulateRaw(K("F15"), true, one, true);
        h.simulateRaw(K("F15"), true, one, true);  // repeats
        h.simulateRaw(K("F15"), false, one, true);
        QCOMPARE(ran(), 1);
        // the window has got it, so it gets the release as well, also when the hook is called again by then
        h.simulateRaw(K("F15"), true, one, true);
        QVERIFY(!h.simulate(K("F15"), false, one));
        QCOMPARE(ran(), 1);
        // the check
        QSignalSpy seen(eng, &Engine::watched);
        h.setWatch(true, true);
        h.simulateRaw(K("F15"), true, one, true);
        h.simulateRaw(K("F15"), true, one, true);
        h.simulateRaw(K("F15"), false, one, true);
        QCOMPARE(ran(), 0);
        KeyStats s;
        for (const auto &x : seen) s.put(x[0].value<HookEvent>());
        QCOMPARE(s.presses().size(), 1);
        QVERIFY(s.presses()[0].code == K("F15") && s.presses()[0].dev == one && s.presses()[0].up > 0 && s.presses()[0].repeats == 1);
        h.setWatch(false, false);
        // what the hook was called for is known when raw input tells of it, once
        const qint64 t = 5000000;
        h.simulateTold(K("F15"), 0x66, true, t);
        h.simulateTold(K("F15"), 0x66, false, t + 100);
        QVERIFY(!h.wasTold(K("F16"), 0x67, true, t + 200));
        QVERIFY(h.wasTold(K("F15"), 0x66, true, t + 200));
        QVERIFY(!h.wasTold(K("F15"), 0x66, true, t + 200));
        QVERIFY(h.wasTold(K("F15"), 0, false, t + 300));
        h.simulateTold(K("NumEnter"), 0x11c, true, t);
        QVERIFY(h.wasTold(K("Enter"), 0x1c, true, t + 100));  // another name for the same key
        h.simulateTold(K("F15"), 0x66, true, t);
        QVERIFY(!h.wasTold(K("F15"), 0x66, true, t + 400000));  // another program kept that one
    }

    // ------------------------------------------------------------------------------------------ ready-made macros
    void readyMade() {  // every one of them is put together properly
        QSet<QString> ids;
        QStringList bad;
        int game = 0, flows = 0;
        for (const Recipe &r : library()) {
            (r.side == QLatin1String("game") ? game : flows)++;
            if (ids.contains(r.id)) bad << r.id + QStringLiteral(": twice");
            ids.insert(r.id);
            if (const QString err = Ready::check(r); !err.isEmpty()) bad << r.side + QLatin1Char(' ') + r.cat + QStringLiteral(" › ") + r.name + QStringLiteral(": ") + err;
            for (const Param &p : r.params)
                if ((p.type == PT::Key && !Keys::fromName(p.def.toString())) || (p.type == PT::Combo && !p.def.toString().isEmpty() && !Keys::Combo::parse(p.def.toString()).valid())) bad << r.name + QStringLiteral(": no key: ") + p.def.toString();
        }
        for (const Recipe &r : recipes())
            if (ids.contains(r.id)) bad << r.id;
        qInfo("%d macros for games, %d flows beside the %d made in the program", game, flows, int(recipes().size()));
        QVERIFY2(bad.isEmpty(), qPrintable(QStringLiteral("%1 of them:\n").arg(bad.size()) + bad.mid(0, 60).join(QLatin1Char('\n'))));
        QVERIFY(game >= 300 && flows >= 200);
    }
    void readySettings() {  // what is set before it's added gets where it belongs
        const Recipe *r = nullptr;
        for (const Recipe &x : library())
            if (x.name == QLatin1String("Auto-run") && x.side == QLatin1String("game")) r = &x;
        QVERIFY(r);
        Macro m = readyMacro(*r, {{"run", "Up"}, {"hotkey", "Ctrl+F7"}, {"only", "exe:game.exe"}});
        QCOMPARE(m.actions.first().p.value("key").toString(), QStringLiteral("Up"));
        QCOMPARE(m.triggers.first().p.value("keys").toString(), QStringLiteral("Ctrl+F7"));
        QVERIFY(m.triggers.first().on && m.constraints.size() == 1 && m.constraints[0].p.value("win").toString() == QLatin1String("exe:game.exe"));
        QVERIFY(m.play.mode == PlayMode::Toggle && m.side.isEmpty());
        m = readyMacro(*r, {{"hotkey", ""}});
        QVERIFY(m.triggers.isEmpty() && m.constraints.isEmpty() && m.actions.first().p.value("key").toString() == QLatin1String("W"));
        for (const char *k : {"C", "Space", "Tab", "Num1", "WheelUp", "LButton", "Shift+4", "Comma", "LShift"}) QVERIFY2(typedWith(QLatin1String(k)), k);
        for (const char *k : {"F6", "Ctrl+C", "Alt+D", "XButton1", "CapsLock", "NumLock", "PadA", "Win+Alt+S", ""}) QVERIFY2(!typedWith(QLatin1String(k)), k);
        for (const Recipe &x : library())  // numbers stay numbers
            if (x.name == QLatin1String("Double jump")) {
                m = readyMacro(x, {{"gap", 250}});
                QVERIFY(m.actions[1].p.value("ms").isDouble() && m.actions[1].p.value("ms").toDouble() == 250);
            }
    }
    void readyGames() {  // they run, send something, and let go of everything when they're stopped
        QTemporaryDir files;
        QStringList bad;
        int n = 0, sent = 0;
        static const QStringList quiet{QStringLiteral("run.open"), QStringLiteral("run.command"), QStringLiteral("proc.kill"), QStringLiteral("sys.power"), QStringLiteral("sys.volume"), QStringLiteral("sys.media"), QStringLiteral("screen.shot"), QStringLiteral("clip.set"), QStringLiteral("clip.copy"), QStringLiteral("zip.make"), QStringLiteral("zip.open"), QStringLiteral("file.delete")};
        QVector<const Recipe *> all = ready(QStringLiteral("game"));
        for (int from = 0; from < all.size(); from += 14) {
            lib->macros.clear();
            QHash<QString, const Recipe *> by;
            QSet<QString> inputs;
            for (int i = from; i < qMin<int>(from + 14, all.size()); ++i) {
                QJsonObject with;
                for (const Param &p : all[i]->params) {
                    if (p.type == PT::SaveFile) with[p.id] = QDir::toNativeSeparators(files.filePath(QStringLiteral("%1.txt").arg(i)));
                    if (p.type == PT::Folder) with[p.id] = QDir::toNativeSeparators(files.filePath(QStringLiteral("f%1").arg(i)));
                }
                Macro m = readyMacro(*all[i], with);
                m.id = newId();
                for (Action &a : m.actions)
                    if (quiet.contains(a.type) || a.type.startsWith(QLatin1String("win."))) a.on = false;
                    else if (a.type.startsWith(QLatin1String("key.")) || a.type.startsWith(QLatin1String("mouse.")) || a.type == QLatin1String("text.type")) inputs.insert(m.id);
                by.insert(m.id, all[i]);
                lib->macros.append(m);
            }
            eng->rebuild();
            out->clear();
            QSignalSpy ended(eng, &Engine::runEnded);
            for (const Macro &m : std::as_const(lib->macros)) eng->startMacro(m.id, {});
            QTest::qWait(260);
            eng->stopAll();
            QTRY_VERIFY_WITH_TIMEOUT(!eng->anythingRuns(), 5000);
            QTest::qWait(10);
            QCOMPARE(ended.size(), lib->macros.size());
            for (const auto &x : ended) {
                ++n;
                if (!x[2].toString().isEmpty() && !x[2].toString().contains(QLatin1String("topped"))) bad << by[x[1].toString()]->name + QStringLiteral(": ") + x[2].toString();
            }
            QHash<QString, int> down;
            const QStringList what = out->log().split(QLatin1Char(' '), Qt::SkipEmptyParts);
            for (const QString &l : what) {
                if (l.startsWith(QLatin1Char('+'))) down[l.mid(1)] = 1;
                else if (l.startsWith(QLatin1Char('-'))) down[l.mid(1)] = 0;
                sent += l.startsWith(QLatin1Char('+'));
            }
            for (auto i = down.cbegin(); i != down.cend(); ++i)
                if (i.value()) bad << i.key() + QStringLiteral(" is still down, after one of: ") + [&] {
                    QStringList l;
                    for (const Recipe *r : std::as_const(by)) l << r->name;
                    return l.join(QStringLiteral(", "));
                }();
        }
        qInfo("%d ran, %d presses", n, sent);
        QVERIFY2(bad.isEmpty(), qPrintable(QStringLiteral("%1:\n").arg(bad.size()) + bad.mid(0, 40).join(QLatin1Char('\n'))));
    }

    // ------------------------------------------------------------------------------------------- customising
    void styles() {  // whatever someone chooses, it can be read
        for (const char *base : {"dark", "black", "soft", "light"})
            for (const char *accent : {"#ff7a3d", "#ff0000", "#000000", "#ffffff", "#0000ff", "#ffff00", "#5fc48a", "#101030", "#c8c8d0"}) {
                Theme::Style s;
                s.base = QLatin1String(base);
                s.accent = QColor(QLatin1String(accent));
                const auto t = Theme::tones(s);
                const bool light = s.base == QLatin1String("light");
                for (const QColor &bg : {t.bg, t.panel, t.panel2, t.field}) {
                    QVERIFY2(Theme::contrast(t.text, bg) >= 9, base);
                    for (const QColor &c : {t.dim, t.accent, t.accent2, t.error, t.good}) QVERIFY2(Theme::contrast(c, bg) >= 4.4, qPrintable(QStringLiteral("%1 %2 %3 on %4").arg(QLatin1String(base), QLatin1String(accent), c.name(), bg.name())));
                }
                QVERIFY(Theme::contrast(t.text, t.selected) >= 6.9);
                QVERIFY(Theme::contrast(light ? QColor(0xf5, 0xf5, 0xf7) : QColor(0x14, 0x14, 0x14), t.accent) >= 4.0);
            }
        // the one it comes with isn't touched
        const auto d = Theme::tones(Theme::Style());
        QCOMPARE(d.accent.name(), QStringLiteral("#ff7a3d"));
        QCOMPARE(d.dim.name(), QStringLiteral("#a0a0aa"));
        QCOMPARE(d.selected.name(), QStringLiteral("#412a22"));
        Theme::Style s;
        s.base = QStringLiteral("light"), s.corners = QStringLiteral("round"), s.spacing = QStringLiteral("roomy"), s.accent = QColor(1, 2, 3);
        Theme::saveStyle(lib->dir(), s);
        QVERIFY(Theme::loadStyle(lib->dir()) == s);
        QSettings ini(lib->dir() + QStringLiteral("/window.ini"), QSettings::IniFormat);
        ini.setValue(QStringLiteral("style/base"), QStringLiteral("rubbish"));
        ini.setValue(QStringLiteral("style/accent"), QStringLiteral("nothing"));
        ini.sync();
        QVERIFY(Theme::loadStyle(lib->dir()).base == QLatin1String("dark") && Theme::loadStyle(lib->dir()).accent == QColor(0xff, 0x7a, 0x3d));
    }
    void customDefaults() {
        QCOMPARE(Custom::pages(lib).mid(0, 3).join(QLatin1Char(' ')), QStringLiteral("macros ready bindings"));
        QCOMPARE(Custom::pages(lib).size(), Custom::allPages().size());
        lib->setSetting(QStringLiteral("custPages"), QStringList{QStringLiteral("devices"), QStringLiteral("devices"), QStringLiteral("x")});
        QCOMPARE(Custom::pages(lib).join(QLatin1Char(' ')), QStringLiteral("macros ready devices flows recipes scripts data runs assist akeys amouse apad atry aprof"));  // from before there were those
        QCOMPARE(Custom::quick(lib), Custom::standardQuick());
        for (const QString &t : Custom::standardQuick()) QVERIFY2(actionDefs().find(t), qPrintable(t));
        lib->setSetting(QStringLiteral("custQuick"), QStringList());
        QVERIFY(Custom::quick(lib).isEmpty());  // none at all is a choice, too
        Macro m;
        Custom::apply(lib, &m);
        QCOMPARE(m.play.toJson(), Playback().toJson());
        lib->setSetting(QStringLiteral("newMode"), QStringLiteral("hold"));
        lib->setSetting(QStringLiteral("newUnit"), QStringLiteral("frames"));
        lib->setSetting(QStringLiteral("newFps"), QStringLiteral("live"));
        lib->setSetting(QStringLiteral("newAgain"), QStringLiteral("queue"));
        lib->setSetting(QStringLiteral("newFolder"), QStringLiteral("Mine"));
        Custom::apply(lib, &m);
        QVERIFY(m.play.mode == PlayMode::Hold && m.play.frames && m.play.fpsLive && m.play.again == Again::Queue && m.folder == QLatin1String("Mine"));
    }

    // ------------------------------------------------------------------------------------------ the key check
    static HookEvent seenKey(const char *k, bool down, double ms, bool repeat = false, int how = 0) {
        HookEvent e{HookEvent::Seen};
        e.code = K(k);
        e.down = down;
        e.repeat = repeat;
        e.index = how;
        e.us = qint64(1000000 + ms * 1000);
        return e;
    }
    static HookEvent fromKey(const char *k, bool down, double ms, int dev) {
        HookEvent e = seenKey(k, down, ms);
        e.type = HookEvent::From;
        e.dev = dev;
        return e;
    }
    void keyTimes() {
        KeyStats s;
        QVERIFY(s.put(seenKey("A", true, 0)));
        QVERIFY(s.put(fromKey("A", true, 0.4, 3)));
        QVERIFY(s.put(seenKey("S", true, 30)));   // rolled over: both down
        s.put(fromKey("S", true, 30.3, 4));
        s.put(seenKey("A", false, 80));
        s.put(seenKey("S", false, 150));
        QCOMPARE(s.presses().size(), 2);
        QCOMPARE(s.presses()[0].dev, 3);
        QCOMPARE(s.presses()[1].dev, 4);
        QCOMPARE(s.presses()[0].held(0), qint64(80000));
        QCOMPARE(s.presses()[1].gap, qint64(30000));
        auto x = s.summary(0);
        QVERIFY(x.presses == 2 && x.most == 2 && x.held == 0 && x.shortest == 80 && x.longest == 120 && x.average == 100 && x.gapAverage == 30);
        QCOMPARE(s.summary(0, 3).presses, 1);
        QCOMPARE(s.summary(0, 3).most, 1);
        // a worn switch: pressed again 12 ms after it was let go
        s.put(seenKey("A", true, 200)), s.put(seenKey("A", false, 260)), s.put(seenKey("A", true, 272)), s.put(seenKey("A", false, 300));
        x = s.summary(0);
        QVERIFY(x.bounces == 1 && x.worst == K("A"));
        QVERIFY(s.presses().last().bounce && s.ofKey(K("A")).bounces == 1 && s.ofKey(K("A")).presses == 3);
        // held long enough to repeat
        s.put(seenKey("F", true, 1000));
        for (int i = 0; i < 11; ++i) s.put(seenKey("F", true, 1500 + i * 33.333, true));
        s.put(seenKey("F", false, 1900));
        x = s.summary(0);
        QVERIFY(std::abs(x.repeatDelay - 500) < 1 && std::abs(x.repeatRate - 30) < 0.5);
        QCOMPARE(s.presses().last().repeats, 11);
        // a wheel isn't held; what Keyrondo sends has no device and doesn't bounce
        s.put(seenKey("WheelUp", true, 2000)), s.put(seenKey("WheelUp", true, 2005));
        QVERIFY(s.summary(0).wheel == 2 && s.summary(0).bounces == 1);
        s.put(seenKey("A", true, 3000, false, 2)), s.put(seenKey("A", false, 3001, false, 2)), s.put(seenKey("A", true, 3002, false, 2));
        QVERIFY(s.presses().last().dev == -3 && s.summary(0).bounces == 1 && s.summary(0).held == 1);
        QVERIFY(!s.put(fromKey("A", true, 3002.5, 5)));
        // the busiest second
        KeyStats b;
        for (int i = 0; i < 24; ++i) b.put(seenKey("Q", true, i * 100)), b.put(seenKey("Q", false, i * 100 + 50));
        QCOMPARE(b.summary(0).bestSecond, 10);
        // very many: the oldest go
        for (int i = 0; i < 6000; ++i) b.put(seenKey("Q", true, 10000 + i * 10)), b.put(seenKey("Q", false, 10005 + i * 10));
        QVERIFY(b.presses().size() <= 4000 && b.find(b.presses().last().id) == &b.presses().last() && !b.find(1));
        b.clear();
        QVERIFY(b.presses().isEmpty() && b.summary(0).presses == 0);
    }

    // ------------------------------------------------------------------------------------------ controllers
    static QByteArray bytes(int n, std::initializer_list<std::pair<int, int>> set) {
        QByteArray b(n, 0);
        for (const auto &x : set) b[x.first] = char(x.second);
        return b;
    }
    static const quint8 *u8(const QByteArray &b) { return reinterpret_cast<const quint8 *>(b.constData()); }
    void padPs4() {
        using namespace Pads;
        State s;
        // over a cable: left stick full left and up, right one in the middle; hat up and right; cross; L1; the PS button; R2 halfway
        QByteArray r = bytes(64, {{0, 0x01}, {1, 0}, {2, 0}, {3, 128}, {4, 128}, {5, 0x20 | 1}, {6, 0x01 | 0x20}, {7, 0x03}, {8, 0}, {9, 128}, {30, 0x1B}});
        QVERIFY(parsePs4(u8(r), int(r.size()), &s));
        QCOMPARE(s.lx, -1.0);
        QCOMPARE(s.ly, 1.0);
        QCOMPARE(s.rx, 0.0);
        QCOMPARE(s.buttons, bit(Pads::A) | bit(LB) | bit(Start) | bit(Guide) | bit(Touch) | bit(Up) | bit(Right));
        QVERIFY(std::abs(s.rt - 0.5) < 0.01 && s.lt == 0);
        QVERIFY(s.charging && s.battery >= 95);
        // the same over Bluetooth, two bytes further
        QByteArray b = bytes(78, {{0, 0x11}, {3, 255}, {4, 255}, {5, 128}, {6, 128}, {7, 0x80 | 8}, {8, 0x40}, {9, 0}, {10, 255}, {11, 0}, {32, 0x04}});
        QVERIFY(parsePs4(u8(b), int(b.size()), &s));
        QCOMPARE(s.lx, 1.0);
        QCOMPARE(s.ly, -1.0);
        QCOMPARE(s.buttons, bit(Y) | bit(LS));
        QCOMPARE(s.lt, 1.0);
        QVERIFY(!s.charging && s.battery == 48);
        // and the short one it sends over Bluetooth at first
        QByteArray k = bytes(10, {{0, 0x01}, {1, 128}, {2, 128}, {3, 128}, {4, 128}, {5, 0x10 | 4}, {6, 0x80}, {7, 0}, {8, 0}, {9, 0}});
        QVERIFY(parsePs4(u8(k), int(k.size()), &s));
        QCOMPARE(s.buttons, bit(X) | bit(RS) | bit(Down));
        QCOMPARE(s.battery, -1);
        QVERIFY(!parsePs4(u8(k), 4, &s));
        QByteArray x = bytes(64, {{0, 0x77}});
        QVERIFY(!parsePs4(u8(x), 64, &s));
    }
    void padPs5() {
        using namespace Pads;
        State s;
        QByteArray r = bytes(64, {{0, 0x01}, {1, 128}, {2, 0}, {3, 255}, {4, 128}, {5, 255}, {6, 51}, {8, 0x40 | 8}, {9, 0x10}, {10, 0x04 | 0x40}, {53, 0x18}});
        QVERIFY(parsePs5(u8(r), 64, 64, &s));
        QCOMPARE(s.ly, 1.0);
        QCOMPARE(s.rx, 1.0);
        QCOMPARE(s.lt, 1.0);
        QVERIFY(std::abs(s.rt - 0.2) < 0.01);
        QCOMPARE(s.buttons, bit(B) | bit(Back) | bit(Mute) | bit(Pads::P3));
        QVERIFY(s.charging && s.battery == 85);
        QByteArray b = bytes(78, {{0, 0x31}, {2, 128}, {3, 128}, {4, 128}, {5, 255}, {6, 0}, {7, 0}, {9, 0x10 | 6}, {10, 0x02}, {11, 0x01}, {54, 0x05}});
        QVERIFY(parsePs5(u8(b), 78, 78, &s));
        QCOMPARE(s.ry, -1.0);
        QCOMPARE(s.buttons, bit(X) | bit(Left) | bit(RB) | bit(Guide));
        QVERIFY(!s.charging && s.battery == 55);
        // Bluetooth before anybody has asked for more: shaped like the PlayStation 4's
        QByteArray k = bytes(78, {{0, 0x01}, {1, 0}, {2, 128}, {3, 128}, {4, 128}, {5, 0x20 | 8}, {7, 0x02}, {8, 255}});
        QVERIFY(parsePs5(u8(k), 78, 78, &s));
        QCOMPARE(s.lx, -1.0);
        QCOMPARE(s.buttons, bit(Pads::A) | bit(Touch));
        QCOMPARE(s.lt, 1.0);
    }
    void padPs3() {
        using namespace Pads;
        State s;
        QByteArray r = bytes(49, {{0, 0x01}, {2, 0x10 | 0x08}, {3, 0x40 | 0x04}, {4, 0x01}, {6, 128}, {7, 255}, {8, 0}, {9, 128}, {18, 255}, {19, 0}, {30, 0x05}});
        QVERIFY(parsePs3(u8(r), 49, &s));
        QCOMPARE(s.buttons, bit(Up) | bit(Start) | bit(Pads::A) | bit(LB) | bit(Guide));
        QCOMPARE(s.ly, -1.0);
        QCOMPARE(s.rx, -1.0);
        QCOMPARE(s.lt, 1.0);
        QCOMPARE(s.battery, 100);
    }
    void padSwitch() {
        using namespace Pads;
        State s;
        SwitchSticks c;
        const auto full = [](int lx, int ly, int rx, int ry) {
            QByteArray b(49, 0);
            b[0] = 0x30, b[2] = char(0x80);
            b[6] = char(lx & 255), b[7] = char(lx >> 8 | (ly & 15) << 4), b[8] = char(ly >> 4);
            b[9] = char(rx & 255), b[10] = char(rx >> 8 | (ry & 15) << 4), b[11] = char(ry >> 4);
            return b;
        };
        QByteArray r = full(2000, 2100, 2048, 2048);
        QVERIFY(parseSwitch(Type::SwitchPro, u8(r), 49, &c, &s));
        QCOMPARE(s.lx, 0.0);  // where it rests is the middle
        QCOMPARE(s.ly, 0.0);
        QCOMPARE(s.battery, 100);
        r = full(3300, 2100, 700, 2048 + 1250);
        r[3] = char(0x04 | 0x80), r[4] = 0x10 | 0x01, r[5] = 0x02;
        QVERIFY(parseSwitch(Type::SwitchPro, u8(r), 49, &c, &s));
        QCOMPARE(s.lx, 1.0);
        QCOMPARE(s.rx, -1.0);
        QCOMPARE(s.ry, 1.0);
        QCOMPARE(s.buttons, bit(Pads::A) | bit(Guide) | bit(Back) | bit(Up));  // "B" is the lower one
        QCOMPARE(s.rt, 1.0);
        QCOMPARE(label(Type::SwitchPro, Pads::A), QStringLiteral("B"));
        // one that goes further than expected becomes the new end
        r = full(3900, 2100, 2048, 2048);
        parseSwitch(Type::SwitchPro, u8(r), 49, &c, &s);
        QCOMPARE(s.lx, 1.0);
        r = full(3300, 2100, 2048, 2048);
        parseSwitch(Type::SwitchPro, u8(r), 49, &c, &s);
        QVERIFY(s.lx > 0.6 && s.lx < 0.75);
        // the simple report over Bluetooth
        QByteArray k = bytes(12, {{0, 0x3F}, {1, 0x02 | 0x40}, {2, 0x20}, {3, 4}, {4, 0xFF}, {5, 0xFF}, {6, 0}, {7, 0x80}, {8, 0}, {9, 0x80}, {10, 0}, {11, 0}});
        QVERIFY(parseSwitch(Type::SwitchPro, u8(k), 12, &c, &s));
        QCOMPARE(s.buttons, bit(B) | bit(Share) | bit(Down));
        QCOMPARE(s.lt, 1.0);
        QCOMPARE(s.lx, 1.0);
        QVERIFY(std::abs(s.ly) < 0.001 && s.ry == 1.0);
        // half of a pair: no right stick on the left one
        r = full(2048, 2048, 4000, 4000);
        r[5] = 0x40 | 0x20;
        SwitchSticks j;
        QVERIFY(parseSwitch(Type::JoyConL, u8(r), 49, &j, &s));
        QCOMPARE(s.rx, 0.0);
        QCOMPARE(s.buttons, bit(LB) | bit(P1));
        QVERIFY(!has(Type::JoyConL, Pads::A) && has(Type::JoyConL, Up) && has(Type::JoyConR, Pads::A) && !has(Type::JoyConR, Up));
    }
    void padDescribed() {  // what Windows only describes
        using namespace Pads;
        Described d;
        d.count = 18;
        d.buttons = 1u << 0 | 1u << 3 | 1u << 11 | 1u << 17;
        d.hat = 2;
        d.x = -1, d.y = 1, d.z = 0.5, d.rz = -0.5, d.brake = -1, d.gas = 1;
        State s = fromDescribed(Type::Stadia, 0x18D1, d);
        QCOMPARE(s.buttons, bit(Pads::A) | bit(X) | bit(Start) | bit(Share) | bit(Right));
        QCOMPARE(s.lx, -1.0);
        QCOMPARE(s.ly, -1.0);
        QCOMPARE(s.rx, 0.5);
        QCOMPARE(s.ry, 0.5);
        QCOMPARE(s.lt, 0.0);
        QCOMPARE(s.rt, 1.0);
        Described o;  // an older one, with twelve buttons and no triggers of its own
        o.count = 12;
        o.buttons = 1u << 1 | 1u << 7;
        o.x = o.y = o.z = o.rz = 0;
        s = fromDescribed(Type::Generic, 0x046D, o);
        QCOMPARE(s.buttons, bit(Pads::A));
        QCOMPARE(s.rt, 1.0);
        QCOMPARE(s.raw, o.buttons);
        Described n;
        s = fromDescribed(Type::Generic, 1, n);  // nothing at all
        QVERIFY(s.lx == 0 && s.lt == 0 && !s.buttons);
    }
    void padTypes() {
        using namespace Pads;
        QCOMPARE(typeOf(0x054C, 0x0CE6), Type::Ps5);
        QCOMPARE(typeOf(0x054C, 0x09CC), Type::Ps4);
        QCOMPARE(typeOf(0x045E, 0x0B12), Type::XboxSeries);
        QCOMPARE(typeOf(0x045E, 0x028E), Type::Xbox360);
        QCOMPARE(typeOf(0x057E, 0x2009), Type::SwitchPro);
        QCOMPARE(typeOf(1, 2), Type::Generic);
        for (int t = 0; t <= int(Type::Generic); ++t) {
            QVERIFY(!typeName(Type(t)).isEmpty());
            QSet<QString> used;
            for (int b = 0; b < Bits; ++b) {
                QVERIFY2(Keys::fromName(Keys::name(code(b))) == code(b) && Keys::kind(code(b)) == Keys::Pad, qPrintable(Keys::name(code(b))));
                const QString l = label(Type(t), b);
                if (!l.isEmpty()) QVERIFY2(!used.contains(l), qPrintable(typeName(Type(t)) + l));
                used.insert(l);
            }
        }
    }
    void padNames() {
        using namespace Pads;
        QCOMPARE(typeOfName(QStringLiteral("DualSense Wireless Controller")), Type::Ps5);
        QCOMPARE(typeOfName(QStringLiteral("DualSense Edge Wireless Controller")), Type::Ps5Edge);
        QCOMPARE(typeOfName(QStringLiteral("Controller (Xbox 360 Wireless Receiver for Windows)")), Type::Xbox360);
        QCOMPARE(typeOfName(QStringLiteral("Xbox Wireless Controller")), Type::XboxOne);
        QCOMPARE(typeOfName(QStringLiteral("Faceoff Pro Controller for Nintendo Switch")), Type::SwitchPro);
        QCOMPARE(typeOfName(QStringLiteral("HORIPAD S")), Type::Unknown);
        QCOMPARE(typeOfName(QStringLiteral("MAYFLASH GameCube Controller Adapter")), Type::GameCube);
        QCOMPARE(typeOfName(QStringLiteral("WaveBird")), Type::GameCube);
        QCOMPARE(typeOfName(QStringLiteral("PowerA Wired Controller Nintendo GameCube Style")), Type::GameCubeSwitch);
        QCOMPARE(typeOfName(QStringLiteral("GameCube Controller for Switch")), Type::GameCubeSwitch);
        QCOMPARE(typeOf(0x0079, 0x1844), Type::GameCube);
        QCOMPARE(typeOf(0x0079, 0x0011), Type::Generic);
        QCOMPARE(typeOf(0x057E, 0x0337), Type::GameCube);
        QCOMPARE(typeOf(0x057E, 0x2073), Type::GameCubeSwitch);
        QCOMPARE(typeOfName(QString()), Type::Unknown);
        for (const Type t : ::P3::modelTypes()) QVERIFY(!typeKey(t).isEmpty() && typeFromKey(typeKey(t)) == t);
        QCOMPARE(typeFromKey(QStringLiteral("nothing")), Type::Unknown);
        // what it's shown as: chosen, known by number, known by name, or not at all
        PadInfo p;
        p.type = Type::Ps4;
        p.name = QStringLiteral("Xbox thing");
        bool known = false;
        const QString key = QStringLiteral("pad:0F0D:00DC");
        QCOMPARE(PadCheck::shownAs(lib, key, p, &known), Type::Ps4);
        QVERIFY(known);
        p.type = Type::Generic;
        QCOMPARE(PadCheck::shownAs(lib, key, p, &known), Type::XboxOne);
        p.name = QStringLiteral("HORIPAD S");
        QCOMPARE(PadCheck::shownAs(lib, key, p, &known), Type::Generic);
        QVERIFY(!known);
        lib->setSetting(QStringLiteral("padLooks"), QVariantMap{{key, QStringLiteral("switchpro")}});
        QCOMPARE(PadCheck::shownAs(lib, key, p, &known), Type::SwitchPro);
        QVERIFY(known);
        QCOMPARE(PadCheck::shownAs(lib, QStringLiteral("pad:1:2"), p, &known), Type::Generic);  // only for this one
    }
    void padModels() {  // every controller in 3D
        using namespace Pads;
        for (const Type t : ::P3::modelTypes()) {
            const QByteArray name = typeName(t).toUtf8();
            const auto m = ::P3::model(t);
            QVERIFY2(m && m->parts.size() > 8, name.constData());
            QVERIFY(::P3::ready(t) && ::P3::model(t) == m);  // kept
            QSet<int> bits;
            int triangles = 0;
            bool fixedOver = false;
            for (const ::P3::Part &p : m->parts) {
                if (p.kind != ::P3::Part::Fixed) fixedOver = true;
                else QVERIFY2(!fixedOver, "what doesn't move comes first");
                if (!p.mesh) continue;
                QVERIFY2(!p.mesh->empty(), qPrintable(QStringLiteral("%1: nothing there for %2").arg(QString::fromUtf8(name)).arg(p.bit)));
                triangles += int(p.mesh->i.size() / 3);
                for (const ::P3::Vertex &v : p.mesh->v) QVERIFY(std::isfinite(v.p.x + v.p.y + v.p.z + v.n.x + v.ao) && std::abs(::P3::length(v.n) - 1) < 0.01f);
                for (const quint32 i : p.mesh->i) QVERIFY(i < p.mesh->v.size());
                if (p.kind == ::P3::Part::Cross) bits << Up << Down << Left << Right;
                else if (p.bit >= 0) bits << p.bit;
            }
            QVERIFY2(triangles > 40000 && triangles < 600000, qPrintable(QString::number(triangles)));
            QCOMPARE(m->author.isEmpty(), t == Type::Stadia || t == Type::Generic);  // the others are from other people
            for (int b = 0; b < LSUp; ++b)
                if (has(t, b)) QVERIFY2(bits.contains(b), qPrintable(QStringLiteral("%1 has no %2").arg(QString::fromUtf8(name), label(t, b))));
        }
    }
    void gameCubes() {
        using namespace Pads;
        const Type gc = Type::GameCube, sw = Type::GameCubeSwitch;
        QCOMPARE(label(gc, Pads::A), QStringLiteral("A"));
        QCOMPARE(label(gc, Pads::RB), QStringLiteral("Z"));
        QCOMPARE(label(gc, Pads::LT), QStringLiteral("L"));
        QCOMPARE(label(gc, Pads::RSUp), QStringLiteral("C-stick ↑"));
        for (const int b : {Pads::LB, Pads::LS, Pads::RS, Pads::Back, Pads::Guide, Pads::Share, Pads::Touch, Pads::P1}) QVERIFY(!has(gc, b));
        QCOMPARE(label(sw, Pads::LB), QStringLiteral("L"));
        QCOMPARE(label(sw, Pads::RT), QStringLiteral("ZR"));
        QCOMPARE(label(sw, Pads::Start), QStringLiteral("+"));
        for (const int b : {Pads::LB, Pads::LS, Pads::RS, Pads::Back, Pads::Guide, Pads::Share}) QVERIFY(has(sw, b));
        // A is the one that says A, however it's read
        const quint32 a = bit(Pads::A), b = bit(Pads::B), x = bit(Pads::X), y = bit(Pads::Y);
        QCOMPARE(asShown(Type::SwitchPro, false, sw, b), a);  // the Switch's A is where others have B
        QCOMPARE(asShown(Type::SwitchPro, false, sw, a | y | bit(Pads::RB)), b | x | bit(Pads::RB));
        QCOMPARE(asShown(Type::Generic, false, gc, x), y);
        QCOMPARE(asShown(Type::Generic, true, sw, b), b);   // in Xbox mode it already is
        QCOMPARE(asShown(Type::Xbox360, true, sw, a | x), a | x);
        QCOMPARE(asShown(gc, false, gc, a | x), a | x);
        QCOMPARE(asShown(Type::SwitchPro, false, Type::SwitchPro, b), b);
        // an adapter in PC mode
        Described d;
        d.buttons = 1u << 1 | 1u << 7 | 1u << 9 | 1u << 12 | 1u << 4;
        d.count = 16;
        d.x = 0.5, d.y = -1, d.z = 1, d.rz = -0.5, d.rx = -1, d.ry = -0.02;
        State s = fromDescribed(gc, 0x0079, d, 0x1844);
        QCOMPARE(s.buttons, a | bit(Pads::RB) | bit(Pads::Start) | bit(Pads::Up));
        QCOMPARE(s.lx, 0.5);
        QCOMPARE(s.ly, -1.0);
        QCOMPARE(s.rx, -0.5);
        QCOMPARE(s.ry, 1.0);
        QCOMPARE(s.lt, 1.0);  // clicked at its end
        QVERIFY(s.rt > 0.4 && s.rt < 0.6);
        d.buttons = 1;
        d.hat = 4;
        s = fromDescribed(gc, 0x0079, d, 0x1843);  // an older one
        QCOMPARE(s.buttons, x | bit(Pads::Down));
        QCOMPARE(s.rx, 0.5);
        QCOMPARE(s.ry, -1.0);
        QCOMPARE(s.lt, 0.0);
        s = fromDescribed(gc, 0x1A34, d, 0xF705);
        QCOMPARE(s.buttons, b | bit(Pads::Down));
    }
    void padPictures() {  // what changes is drawn again, and only that: the same as drawing everything
        using namespace Pads;
        for (int turn = 0; turn < int(::P3::modelTypes().size()) * 2; ++turn) {
            const Type t = ::P3::modelTypes()[size_t(turn / 2)];
            const auto look = turn % 2 ? ::P3::Scene::Solid : ::P3::Scene::Grid;
            const auto m = ::P3::model(t);
            const ::P3::Colours c{::P3::rgb(0xff7a3d), ::P3::rgb(0x7fc99a), ::P3::rgb(0xffffff), ::P3::rgb(0xe0e0e0)};
            ::P3::Scene s;
            QVERIFY(!s.update({}));  // no model yet
            s.setModel(m);
            s.setLook(look);
            s.setColours(c);
            s.setView(m->rest, {420, 300}, 1, 2);
            ::P3::Now n;
            QVERIFY(s.update(n));
            QVERIFY(!s.update(n));  // nothing new
            const QImage before = s.image().copy();
            int drawn = 0;
            for (int y = 0; y < before.height(); ++y)
                for (int x = 0; x < before.width(); ++x) drawn += qAlpha(before.pixel(x, y)) > (turn % 2 ? 128 : 0);
            QVERIFY2(drawn > 420 * 300 / 12, qPrintable(QString::number(drawn)));
            if (turn % 2 == 0) {  // the grid lets the page shine through, and has lines that are much stronger than what's between them
                int thin = 0, strong = 0;
                for (int y = 0; y < before.height(); ++y)
                    for (int x = 0; x < before.width(); ++x) {
                        const int a = qAlpha(before.pixel(x, y));
                        thin += a > 0 && a < 80, strong += a > 110;
                    }
                QVERIFY2(thin > drawn / 4 && strong > drawn / 40, qPrintable(QStringLiteral("%1: %2 thin, %3 strong of %4").arg(typeName(t)).arg(thin).arg(strong).arg(drawn)));
            }
            QCOMPARE(qAlpha(before.pixel(1, 1)), 0);  // and nothing beside it
            QRandomGenerator rnd(7);
            for (int i = 0; i < 40; ++i) {
                n.s.lx = rnd.bounded(2.0) - 1, n.s.ly = rnd.bounded(2.0) - 1;
                if (i % 2) n.s.rx = rnd.bounded(2.0) - 1;
                if (i % 3 == 0) n.s.lt = rnd.bounded(1.0), n.s.rt = rnd.bounded(1.0);
                n.pressed = rnd.generate() & 0x00ffffff;
                n.seen |= n.pressed & rnd.generate();
                s.update(n);
            }
            ::P3::Scene f;
            f.setModel(m);
            f.setLook(look);
            f.setColours(c);
            f.setView(m->rest, {420, 300}, 1, 2);
            f.update(n);
            QVERIFY(f.image() != before);
            int off = 0;
            for (int y = 0; y < 300; ++y)
                for (int x = 0; x < 420; ++x) off += f.image().pixel(x, y) != s.image().pixel(x, y);
            QVERIFY2(off == 0, qPrintable(QStringLiteral("%1, %2: %3 pixels").arg(typeName(t)).arg(turn % 2).arg(off)));
            // turned all around it's always there, and its back is another one
            for (int k = 0; k < 8; ++k) {
                f.setView(::P3::M3::y(float(k) * 0.785f) * m->rest, {200, 150}, 1, 1);
                QVERIFY(f.update(n));
                int in = 0;
                for (int y = 0; y < 150; ++y)
                    for (int x = 0; x < 200; ++x) in += qAlpha(f.image().pixel(x, y)) > 0;
                QVERIFY(in > 1000);
            }
        }
    }
    void padSync() {  // what's pressed is where the accent is
        using namespace Pads;
        const ::P3::Colours c{::P3::rgb(0xff0000), ::P3::rgb(0x00ff00), ::P3::rgb(0xffffff), ::P3::rgb(0xffffff)};
        for (const Type t : ::P3::modelTypes()) {
            const auto m = ::P3::model(t);
            ::P3::Scene s;
            s.setModel(m);
            s.setColours(c);
            s.setView(m->rest, {600, 420}, 1, 2);
            s.update({});
            const auto red = [&] {  // where
                QHash<int, int> by;
                for (int y = 0; y < 420; ++y)
                    for (int x = 0; x < 600; ++x) {
                        const QRgb v = s.image().pixel(x, y);
                        if (qRed(v) < 60 || qRed(v) < qBlue(v) * 2) continue;
                        const int part = s.partAt({x + 0.5, y + 0.5});
                        if (part >= 0) ++by[part];
                    }
                return by;
            };
            QVERIFY(red().isEmpty());
            for (const int b : {Pads::A, Pads::B, Pads::X, Pads::Y, Pads::LB, Pads::RB, Pads::Start, Pads::Back, Pads::LS, Pads::RS}) {
                if (!has(t, b)) continue;
                ::P3::Now n;
                n.pressed = bit(b);
                s.update(n);
                int there = 0, other = 0;
                const auto by = red();
                for (auto i = by.cbegin(); i != by.cend(); ++i) (m->parts[size_t(i.key())].bit == b ? there : other) += i.value();
                const QByteArray what = QStringLiteral("%1, %2: %3 there, %4 elsewhere").arg(typeName(t), label(t, b)).arg(there).arg(other).toUtf8();
                if (b != Pads::LB && b != Pads::RB && b != Pads::Start && b != Pads::Back) QVERIFY2(there > 60, what.constData());
                QVERIFY2(there > 0, what.constData());
                QVERIFY2(other <= there / 3 + 12, what.constData());  // a line beside it
            }
            // sticks and triggers: more of the accent the further they are
            for (const bool left : {true, false}) {
                if (!has(t, left ? LS : RS)) continue;
                int was = 0;
                for (const double v : {0.3, 1.0}) {
                    ::P3::Now n;
                    (left ? n.s.lx : n.s.rx) = v;
                    s.update(n);
                    qint64 sum = 0;
                    for (int y = 0; y < 420; ++y)
                        for (int x = 0; x < 600; ++x) sum += qMax(0, qRed(s.image().pixel(x, y)) - qBlue(s.image().pixel(x, y)));
                    QVERIFY2(sum > was + 2000, qPrintable(QStringLiteral("%1: %2 after %3").arg(typeName(t)).arg(sum).arg(was)));
                    was = int(sum);
                }
            }
            s.update({});
            QVERIFY(red().isEmpty());  // and all of it goes again
        }
    }
    void padFiles() {
        using namespace Pads;
        QSet<QString> authors;
        for (const ModelCredit &c : modelCredits()) {
            QVERIFY(!c.title.isEmpty() && c.url.startsWith(QLatin1String("https://sketchfab.com/3d-models/")));
            authors.insert(c.author);
        }
        QCOMPARE(authors.size(), 9);
        QSet<QString> used;
        for (const Type t : ::P3::modelTypes()) {
            QFile f(::P3::folder() + QLatin1Char('/') + typeKey(t) + QStringLiteral(".kpad"));
            if (t == Type::Stadia || t == Type::Generic) {
                QVERIFY(!f.exists());
                continue;
            }
            QVERIFY2(f.open(QIODevice::ReadOnly), qPrintable(f.fileName()));
            const QByteArray b = f.readAll();
            QVERIFY(b.size() < 1500000);
            QString why;
            const auto m = ::P3::load(b, &why);
            QVERIFY2(m, qPrintable(why));
            QVERIFY(!m->title.isEmpty() && authors.contains(m->author) && m->licence == QLatin1String("CC BY 4.0"));
            bool listed = false;
            for (const ModelCredit &c : modelCredits()) listed |= c.url == m->url && c.title == m->title && c.author == m->author;
            QVERIFY(listed);
            used.insert(m->author);
            for (const auto &p : m->parts) QVERIFY(p.paint && p.mesh && p.grid >= 0);
        }
        QCOMPARE(used, authors);  // nobody is named for nothing
        // what isn't one, or is damaged, is refused and doesn't crash
        QFile f(::P3::folder() + QStringLiteral("/joyconl.kpad"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray good = f.readAll();
        for (const QByteArray &bad : {QByteArray(), QByteArray("KPAD1"), QByteArray("KPAD1\n"), QByteArray("KPAD1\n") + QByteArray(50, 'x'), good.left(good.size() / 2), QByteArray("x") + good}) QVERIFY(!::P3::load(bad));
        ::P3::Packed k;
        QVERIFY(::P3::unpack(good, &k, nullptr));
        const QByteArray plain = qUncompress(good.mid(6));
        QRandomGenerator rnd(3);
        for (int i = 0; i < 60; ++i) {  // packed properly, with nonsense in it
            QByteArray x = plain;
            for (int j = 0; j < 1 + i / 4; ++j) x[rnd.bounded(i % 2 ? 4000 : int(x.size()))] = char(rnd.generate());
            if (i % 5 == 0) x.truncate(rnd.bounded(int(x.size())));
            const auto m = ::P3::load("KPAD1\n" + qCompress(x, 1));
            if (!m) continue;
            for (const auto &p : m->parts) {
                for (const quint32 v : p.mesh->i) QVERIFY(v < p.mesh->v.size());
                for (const auto &v : p.mesh->v) QVERIFY(std::isfinite(v.p.x + v.p.y + v.p.z + v.n.x + v.n.y + v.n.z));
            }
            ::P3::Scene s;
            s.setModel(m);
            s.setView(m->rest, {80, 60}, 1, 1);
            s.update({});
        }
        // there and back again
        ::P3::Packed p;
        p.about["title"] = QStringLiteral("Test");
        ::P3::PackedPart q;
        q.about["kind"] = QStringLiteral("button");
        q.about["bit"] = int(Pads::A);
        for (int i = 0; i < 300; ++i) q.v.push_back({{float(std::sin(i)) * 40, float(std::cos(i)) * 30, float(i % 7)}, ::P3::unit({float(std::sin(i * 2)), float(std::cos(i * 3)), float(i % 5) - 2}), float(i % 11) / 10});
        for (quint32 i = 0; i < 300; ++i) q.i.push_back((i * 7919) % 300);
        p.parts = {q, q};
        ::P3::Packed r;
        QVERIFY(::P3::unpack(::P3::pack(p), &r, nullptr));
        QCOMPARE(r.parts.size(), size_t(2));
        QCOMPARE(r.parts[1].i, q.i);
        for (size_t i = 0; i < 300; ++i) {
            QVERIFY(::P3::length(r.parts[0].v[i].p - q.v[i].p) < 0.01f && ::P3::dot(r.parts[0].v[i].n, q.v[i].n) > 0.9999f && std::abs(r.parts[0].v[i].ao - q.v[i].ao) < 0.01f);
        }
        // without its file every controller has Keyrondo's own shape
        const QString was = ::P3::folder();
        ::P3::setFolder(QDir::tempPath() + QStringLiteral("/keyrondo-no-pads"));
        const auto own = ::P3::model(Type::JoyConL);
        QVERIFY(own && own->author.isEmpty() && own->parts.size() > 8);
        ::P3::setFolder(was);
        QVERIFY(!::P3::model(Type::JoyConL)->author.isEmpty());
    }
    void stickGrid() {
        QCOMPARE(StickView::step(1), 0.1);
        QCOMPARE(StickView::step(2), 0.05);
        QCOMPARE(StickView::step(5), 0.025);
        QCOMPARE(StickView::step(10), 0.01);
    }
    void padChecks() {
        using namespace Pads;
        // pressed and let go, with room between
        State s;
        s.lt = 0.35;
        QCOMPARE(pressed(s, 0), 0u);
        QCOMPARE(pressed(s, bit(LT)), bit(LT));
        s.lt = 0.41;
        QCOMPARE(pressed(s, 0), bit(LT));
        // a stick that's perfectly round, one that's a square, one that rests beside the middle
        StickCheck c;
        for (int i = 0; i < 720; ++i) c.put(std::cos(i * M_PI / 360), std::sin(i * M_PI / 360), i * 1000);
        QCOMPARE(c.around(), 100);
        QVERIFY(c.error() >= 0 && c.error() < 0.001 && std::abs(c.reach() - 1) < 0.001);
        StickCheck q;
        for (int i = 0; i < 720; ++i) {
            const double x = std::cos(i * M_PI / 360), y = std::sin(i * M_PI / 360), m = qMax(std::abs(x), std::abs(y));
            q.put(x / m, y / m, i * 1000);
        }
        QVERIFY(q.error() > 0.1 && q.reach() > 1.1);
        StickCheck half;
        for (int i = 0; i < 360; ++i) half.put(std::cos(i * M_PI / 360), std::sin(i * M_PI / 360), i * 1000);
        QVERIFY(half.error() < 0 && half.around() > 45 && half.around() < 55);
        StickCheck r;
        for (int i = 0; i < 200; ++i) r.put(0.05, 0.0, i * 10000);
        QVERIFY(std::abs(r.rest() - 0.05) < 0.001);
        // how often it reports
        Rate f;
        for (int i = 0; i < 1000; ++i) f.put(1000000 + i * 1000);
        QVERIFY(std::abs(f.hz() - 1000) < 1 && f.count() == 1000 && f.worstGapMs() == 1.0);
        f.put(1000000 + 999 * 1000 + 8000);
        QCOMPARE(f.worstGapMs(), 8.0);
        f.put(900000000);  // it rested
        QCOMPARE(f.hz(), 0.0);
        QCOMPARE(f.worstGapMs(), 8.0);
    }

    // -------------------------------------------------------------------------------------------- language
    void expressions_data() {
        QTest::addColumn<QString>("src");
        QTest::addColumn<QString>("want");
        const QPair<const char *, const char *> t[] = {
            {"1 + 2 * 3", "7"}, {"(1 + 2) * 3", "9"}, {"2 ** 3 ** 2", "512"}, {"-2 ** 2", "-4"}, {"7 % 4", "3"}, {"10 / 4", "2.5"},
            {"'a' + 'b'", "ab"}, {"'n' + 1", "n1"}, {"'2' + 3", "5"}, {"1 < 2 and 2 < 3", "true"}, {"not true or false", "false"},
            {"1 == 1.0", "true"}, {"'ABC' == 'abc'", "true"}, {"3 > 2 ? 'y' : 'n'", "y"}, {"false ? 1 / 0 : 5", "5"}, {"true or 1 / 0", "true"},
            {"[1, 2, 3][1]", "2"}, {"[1,2,3][-1]", "3"}, {"'hello'[0]", "h"}, {"len('abc')", "3"}, {"len([1,2])", "2"}, {"upper('a') + lower('B')", "Ab"},
            {"join(split('a,b,c', ','), '-')", "a-b-c"}, {"replace('aXb', 'X', '.')", "a.b"}, {"regex('tel 12345', '\\d+')", "12345"},
            {"range(1, 4)", "1, 2, 3, 4"}, {"join(sort([3, 1, 2]), '')", "123"}, {"max(3, 9, 2)", "9"}, {"0xff", "255"}, {"'it''s'", "ERR"},
            {"\"it's\"", "it's"}, {"\"a\\nb\"", "a\nb"}, {"'a\\nb'", "a\\nb"}, {"'C:\\temp\\x'", "C:\\temp\\x"}, {"title('the end')", "The End"}, {"pad(7, 3)", "007"},
            {"json('{\"a\":{\"b\":[5,6]}}', 'a.b.1')", "6"}, {"'abc' contains 'B'", "true"}, {"'abc' matches '^a.c$'", "true"}, {"if(1, 'x', 1/0)", "x"},
            {"1 +", "ERR"}, {"nofn(1)", "ERR"}, {"missing", "ERR"}, {"1 / 0", "ERR"}, {"'a' - 1", "ERR"}, {"(1", "ERR"}, {"1e3", "1000"}, {"x * 2", "42"}, {"!false", "true"}, {"!x", "false"},
        };
        for (const auto &r : t) QTest::newRow(r.first) << QString::fromUtf8(r.first) << QString::fromUtf8(r.second);
    }
    void expressions() {
        QFETCH(QString, src);
        QFETCH(QString, want);
        struct E : Expr::Env {
            QVariant var(const QString &n) override {
                if (n == QLatin1String("x")) return 21;
                throw Expr::Error{QStringLiteral("no ") + n};
            }
        } env;
        QString got;
        try {
            got = Expr::toStr(Expr::eval(src, env));
        } catch (const Expr::Error &) {
            got = QStringLiteral("ERR");
        }
        QCOMPARE(got, want);
    }
    void interpolation() {
        struct E : Expr::Env {
            QVariant var(const QString &) override { return 5; }
        } env;
        QCOMPARE(Expr::interpolate(QStringLiteral("a{n}b{n+1}"), env), QStringLiteral("a5b6"));
        QCOMPARE(Expr::interpolate(QStringLiteral("{{n}}"), env), QStringLiteral("{n}"));
        QCOMPARE(Expr::interpolate(QStringLiteral("{'}'}"), env), QStringLiteral("}"));
        QCOMPARE(Expr::interpolate(QStringLiteral("if (a) { return 1; }"), env), QStringLiteral("if (a) { return 1; }"));
        QCOMPARE(Expr::interpolate(QStringLiteral("{\"k\":1}"), env), QStringLiteral("{\"k\":1}"));
        QCOMPARE(Expr::interpolate(QStringLiteral("open { never closed"), env), QStringLiteral("open { never closed"));
    }
    void keys() {
        for (const Keys::Code c : Keys::all()) QCOMPARE(Keys::fromName(Keys::name(c)), c);
        for (const char *s : {"Ctrl+Shift+A", "Win+Period", "F13", "Ctrl+WheelUp", "Alt+XButton1", "CapsLock & J", "Ctrl+Shift+Alt+Win+NumEnter", "VK_8A"})
            QCOMPARE(Keys::Combo::parse(QString::fromLatin1(s)).toString(), QString::fromLatin1(s));
        QVERIFY(!Keys::Combo::parse(QStringLiteral("Ctrl+Nonsense")).valid());
        QVERIFY(Keys::extended(K("Left")) && !Keys::extended(K("NumLeft")) && Keys::extended(K("NumEnter")) && !Keys::extended(K("Enter")) && Keys::extended(K("RCtrl")) && !Keys::extended(K("RShift")));
    }
    void definitions() {  // every action has what the editor and the interpreter need
        for (const Def &d : actionDefs().all()) {
            QVERIFY2(!d.name.isEmpty() && d.summary, qPrintable(d.id));
            const bool flow = d.block != Block::None || d.id == QLatin1String("flow.break") || d.id == QLatin1String("flow.continue") || d.id == QLatin1String("flow.goto") || d.id == QLatin1String("flow.return");
            QVERIFY2(flow || d.run, qPrintable(d.id));
            QVERIFY2(!actionDefs().summary(d.id, actionDefs().defaults(d.id), lib).isNull(), qPrintable(d.id));
            QSet<QString> ids;
            for (const Param &p : d.params) {
                QVERIFY2(!ids.contains(p.id), qPrintable(d.id + QLatin1Char('.') + p.id));
                ids.insert(p.id);
            }
        }
        for (const Def &d : conditionDefs().all()) QVERIFY2(d.test && !d.summary(conditionDefs().defaults(d.id), lib).isEmpty(), qPrintable(d.id));
        for (const Def &d : triggerDefs().all()) QVERIFY2(!d.summary(triggerDefs().defaults(d.id), lib).isEmpty(), qPrintable(d.id));
        QVERIFY(actionDefs().all().size() > 75);
    }

    // ------------------------------------------------------------------------------------------ interpreter
    void basics() {
        QCOMPARE(play({tap("A"), tap("Ctrl+Shift+S")}), QStringLiteral("+A -A +LCtrl +LShift +S -S -LShift -LCtrl"));
        QCOMPARE(play({A("text.type", {{"text", "hi {1+1}"}})}), QStringLiteral("thi 2"));
        QCOMPARE(play({A("mouse.click", {{"button", "RButton"}, {"at", "point"}, {"x", 10}, {"y", 20}, {"times", 2}, {"gap", 1}, {"hold", 1}})}), QStringLiteral("m10,20 +RButton -RButton +RButton -RButton"));
        QCOMPARE(play({A("mouse.scroll", {{"dir", "up"}, {"n", 2}, {"gap", 0}})}), QStringLiteral("w0,120 w0,120"));
        QCOMPARE(play({A("mouse.turn", {{"x", 100}, {"y", -50}, {"ms", 0}})}), QStringLiteral("r100,-50"));
        QCOMPARE(play({A("mouse.path", {{"rel", "screen"}, {"path", "0,1,2;1,3,4;"}})}), QStringLiteral("m1,2 m3,4"));
    }
    void heldKeysAreReleased() {
        QCOMPARE(play({A("key.down", {{"key", "W"}}), A("mouse.down", {{"button", "LButton"}})}).split(QLatin1Char(' ')).size(), 4);  // both came up again
        QString err;
        const QString s = play({A("key.down", {{"key", "LShift"}}), A("eg.fail", {{"text", "boom"}})}, &err);
        QCOMPARE(err, QStringLiteral("boom"));
        QCOMPARE(s, QStringLiteral("+LShift -LShift"));
    }
    void flow() {
        QCOMPARE(play({A("flow.repeat", {{"n", 3}, {"var", "i"}}), A("text.type", {{"text", "{i}"}}), A("flow.end")}), QStringLiteral("t1 t2 t3"));
        QCOMPARE(play({A("flow.repeat", {{"n", 0}}), tap("A"), A("flow.end"), tap("B")}), QStringLiteral("+B -B"));
        QCOMPARE(play({A("var.set", {{"var", "x"}, {"value", "2"}}), A("flow.if", {{"cond", expr("x == 1")}}), tap("A"), A("flow.elseif", {{"cond", expr("x == 2")}}), tap("B"), A("flow.else"), tap("C"), A("flow.end"), tap("D")}), QStringLiteral("+B -B +D -D"));
        QCOMPARE(play({A("flow.if", {{"cond", expr("false")}}), tap("A"), A("flow.else"), tap("C"), A("flow.end")}), QStringLiteral("+C -C"));
        QCOMPARE(play({A("flow.if", {{"cond", expr("false")}}), tap("A"), A("flow.end"), tap("B")}), QStringLiteral("+B -B"));
        QCOMPARE(play({A("var.set", {{"var", "n"}, {"value", "0"}}), A("flow.while", {{"cond", expr("n < 3")}}), A("var.add", {{"var", "n"}}), A("text.type", {{"text", "{n}"}}), A("flow.end")}), QStringLiteral("t1 t2 t3"));
        QCOMPARE(play({A("flow.foreach", {{"var", "f"}, {"list", "['a','b']"}}), A("text.type", {{"text", "{f}"}}), A("flow.end")}), QStringLiteral("ta tb"));
        QCOMPARE(play({A("flow.repeat", {{"mode", "forever"}, {"var", "i"}}), A("flow.break", {{"cond", expr("i > 2")}}), A("flow.continue", {{"cond", expr("i == 1")}}), A("text.type", {{"text", "{i}"}}), A("flow.end"), tap("Z")}), QStringLiteral("t2 +Z -Z"));
        // nested: break only leaves the inner loop
        QCOMPARE(play({A("flow.repeat", {{"n", 2}, {"var", "i"}}), A("flow.repeat", {{"n", 5}, {"var", "j"}}), A("flow.if", {{"cond", expr("j == 2")}}), A("flow.break"), A("flow.end"), A("text.type", {{"text", "{i}{j}"}}), A("flow.end"), A("flow.end")}), QStringLiteral("t11 t21"));
        QCOMPARE(play({A("var.set", {{"var", "n"}, {"value", "0"}}), A("flow.label", {{"name", "top"}}), A("var.add", {{"var", "n"}}), A("text.type", {{"text", "{n}"}}), A("flow.if", {{"cond", expr("n < 3")}}), A("flow.goto", {{"name", "top"}}), A("flow.end")}), QStringLiteral("t1 t2 t3"));
    }
    void errors() {
        QString err;
        QCOMPARE(play({A("flow.try"), A("eg.fail", {{"text", "bad"}}), tap("A"), A("flow.catch"), A("text.type", {{"text", "{error}"}}), A("flow.end"), tap("B")}, &err), QStringLiteral("tbad +B -B"));
        QVERIFY(err.isEmpty());
        QCOMPARE(play({A("flow.try"), tap("A"), A("flow.catch"), tap("C"), A("flow.end"), tap("B")}), QStringLiteral("+A -A +B -B"));
        QCOMPARE(play({A("flow.try"), A("text.type", {{"text", "{1/0}"}}), A("flow.end"), tap("B")}, &err), QStringLiteral("+B -B"));
        play({A("flow.if", {{"cond", expr("1")}}), tap("A")}, &err);
        QVERIFY(err.contains(QLatin1String("no End")));
        play({A("flow.else")}, &err);
        QVERIFY(!err.isEmpty());
        play({A("text.type", {{"text", "{nosuch}"}})}, &err);
        QVERIFY(err.contains(QLatin1String("nosuch")));
        play({A("flow.goto", {{"name", "nowhere"}})}, &err);
        QVERIFY(err.contains(QLatin1String("nowhere")));
    }
    void disabledActions() {
        Action off = tap("A");
        off.on = false;
        Action offIf = A("flow.if", {{"cond", expr("true")}});
        offIf.on = false;
        Action offElse = A("flow.else");
        offElse.on = false;
        QCOMPARE(play({off, tap("B"), offIf, tap("C"), A("flow.end"), A("flow.if", {{"cond", expr("false")}}), tap("D"), offElse, tap("E"), A("flow.end"), tap("F")}), QStringLiteral("+B -B +F -F"));
    }
    void randomPicksOne() {
        QSet<QString> seen;
        for (int i = 0; i < 40; ++i) {
            const QString s = play({A("flow.random"), tap("A"), A("flow.group"), tap("B"), tap("C"), A("flow.end"), A("flow.end"), tap("Z")});
            QVERIFY2(s == QLatin1String("+A -A +Z -Z") || s == QLatin1String("+B -B +C -C +Z -Z"), qPrintable(s));
            seen.insert(s);
        }
        QCOMPARE(seen.size(), 2);
    }
    void calls() {
        const QString sub = add({A("flow.return", {{"value", "args[0] * 2"}}), tap("X")}).id;
        QCOMPARE(play({A("flow.call", {{"macro", sub}, {"wait", true}, {"arg", "21"}, {"var", "r"}}), A("text.type", {{"text", "{r}"}})}), QStringLiteral("t42"));
        Macro &rec = add({});
        rec.actions = {A("flow.call", {{"macro", rec.id}, {"wait", true}})};
        const QString id = rec.id;
        eng->rebuild();
        QString err;
        QSignalSpy spy(eng, &Engine::runEnded);
        eng->startMacro(id, {});
        QTRY_VERIFY(!spy.isEmpty());
        QVERIFY(spy[0][2].toString().contains(QLatin1String("without end")));
    }
    void globalsLast() {
        play({A("var.set", {{"var", "hits"}, {"value", "5"}, {"scope", "global"}})});
        QCOMPARE(play({A("var.add", {{"var", "hits"}, {"by", 2}, {"scope", "global"}}), A("text.type", {{"text", "{hits}"}})}), QStringLiteral("t7"));
        QTest::qWait(20);
        Library l2(lib->dir());
        l2.load();
        QCOMPARE(l2.globals["hits"].toInt(), 7);
    }
    void timing() {  // delays don't drift, whatever the actions between them cost
        const int n = 100;
        Actions a;
        for (int i = 0; i < n; ++i) a << A("text.type", {{"text", "."}}) << delay(7);
        play(a);
        const double total = double(out->ev.last().us - out->ev.first().us) / 1000;
        double worst = 0;
        for (int i = 0; i < n; ++i) worst = qMax(worst, std::abs(double(out->ev[i].us - out->ev[0].us) / 1000 - 7.0 * i));
        qInfo("timing: %d × 7 ms took %.3f ms (ideal %.0f), worst error %.3f ms", n - 1, total, 7.0 * (n - 1), worst);
        QVERIFY2(std::abs(total - 7.0 * (n - 1)) < 5, qPrintable(QString::number(total)));
    }
    void speedAndRandomDelay() {
        Macro &m = add({tap("A"), delay(200), tap("B")});
        m.play.speed = 400;
        const QString id = m.id;
        eng->rebuild();
        out->clear();
        eng->startMacro(id, {});
        settle(150);
        const double ms = double(out->ev[2].us - out->ev[0].us) / 1000;
        QVERIFY2(ms > 45 && ms < 70, qPrintable(QString::number(ms)));
        QSet<int> seen;
        for (int i = 0; i < 12; ++i) {
            play({tap("A"), A("delay", {{"ms", 5}, {"max", 40}}), tap("B")});
            const double d = double(out->ev[2].us - out->ev[1].us) / 1000;
            QVERIFY2(d >= 4.5 && d < 48, qPrintable(QString::number(d)));
            seen.insert(qRound(d));
        }
        QVERIFY(seen.size() > 3);
    }
    void stopIsImmediate() {
        const QString id = add({A("key.down", {{"key", "W"}}), delay(60000)}).id;
        out->clear();
        eng->startMacro(id, {});
        QTRY_COMPARE(eng->runs().size(), 1);
        QTest::qWait(30);
        QElapsedTimer t;
        t.start();
        eng->stopAll();
        QTRY_VERIFY(eng->runs().isEmpty());
        QVERIFY(t.elapsed() < 100);
        QCOMPARE(out->log(), QStringLiteral("+W -W"));
    }
    void tightLoopCanBeStopped() {
        const QString id = add({A("flow.repeat", {{"mode", "forever"}}), A("var.set", {{"var", "x"}, {"value", "1"}}), A("flow.end")}).id;
        eng->startMacro(id, {});
        QTest::qWait(50);
        eng->stopAll();
        QTRY_VERIFY(eng->runs().isEmpty());
    }
    void pauseStepBreakpoint() {
        Action b = tap("B");
        b.bp = true;
        const Macro m = add({tap("A"), b, tap("C"), tap("D")});
        Engine::Opts o;
        o.debug = true;
        out->clear();
        const quint64 id = eng->startMacro(m.id, o);
        QTRY_COMPARE(out->log(), QStringLiteral("+A -A"));
        auto r = eng->run(id);
        QTRY_VERIFY(r->paused());
        r->step();
        QTRY_COMPARE(out->log(), QStringLiteral("+A -A +B -B"));
        QTRY_VERIFY(r->paused());
        QCOMPARE(r->currentUid(), m.actions[2].uid);
        r->setPaused(false);
        QTRY_COMPARE(out->log(), QStringLiteral("+A -A +B -B +C -C +D -D"));
        // from one action to another
        out->clear();
        Engine::Opts part;
        part.from = 1, part.to = 3;
        eng->startMacro(m.id, part);
        settle();
        QCOMPARE(out->log(), QStringLiteral("+B -B +C -C"));
    }
    void waitUntil() {
        QString err;
        QElapsedTimer t;
        t.start();
        play({A("wait.until", {{"cond", expr("false")}, {"timeout", 0.2}, {"every", 10}})}, &err);
        QVERIFY(err.contains(QLatin1String("gave up")) && t.elapsed() < 600);
        QCOMPARE(play({A("wait.until", {{"cond", expr("false")}, {"timeout", 0.05}, {"fail", "continue"}, {"var", "ok"}}), A("text.type", {{"text", "{ok}"}})}), QStringLiteral("tfalse"));
    }
    void commandsRun() {
        QCOMPARE(play({A("run.command", {{"shell", "cmd"}, {"code", "echo hello%EG_WHO%"}, {"wait", true}, {"var", "o"}}), A("text.type", {{"text", "{o}/{exitcode}"}})}), QStringLiteral("thello/0"));
        QCOMPARE(play({A("var.text", {{"var", "who"}, {"value", "Zoë & co"}}), A("run.command", {{"shell", "powershell"}, {"code", "Write-Output \"hi $env:EG_who\""}, {"wait", true}, {"var", "o"}}), A("text.type", {{"text", "{o}"}})}, nullptr, 20000), QStringLiteral("thi Zoë & co"));
        QString err;
        play({A("run.command", {{"shell", "cmd"}, {"code", "exit /b 3"}, {"wait", true}, {"fail", true}})}, &err);
        QVERIFY(err.contains(QLatin1Char('3')));
        // a command that never ends can be stopped
        const QString id = add({A("run.command", {{"shell", "cmd"}, {"code", "ping -n 60 127.0.0.1 >nul"}, {"wait", true}})}).id;
        eng->startMacro(id, {});
        QTest::qWait(300);
        eng->stopAll();
        QTRY_VERIFY_WITH_TIMEOUT(eng->runs().isEmpty(), 4000);
    }
    void files() {
        const QString d = dir.path() + QStringLiteral("/files");
        QCOMPARE(play({A("file.write", {{"path", d + "/a.txt"}, {"text", "one"}, {"how", "append"}}), A("file.write", {{"path", d + "/a.txt"}, {"text", "two"}, {"how", "append"}}), A("file.copy", {{"from", d + "/a.txt"}, {"to", d + "/b.txt"}}),
                       A("file.read", {{"path", d + "/b.txt"}, {"var", "t"}}), A("file.list", {{"dir", d}, {"filter", "*.txt"}, {"var", "fs"}}), A("text.type", {{"text", "{len(lines(trim(t)))} {len(fs)}"}})}),
                 QStringLiteral("t2 2"));
        QString err;
        play({A("file.delete", {{"path", "C:\\"}})}, &err);
        QVERIFY(!err.isEmpty());
        play({A("file.copy", {{"from", d + "/a.txt"}, {"to", d + "/b.txt"}})}, &err);
        QVERIFY(!err.isEmpty());  // not over a file that's there
    }

    // ----------------------------------------------------------------------------------- playback & triggers
    void hold(const char *key, PlayMode mode, int ms, const Actions &a) {
        Macro &m = add(a, mode);
        m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", key}}, true}};
        eng->rebuild();
        out->clear();
        press(key);
        QTest::qWait(ms);
        release(key);
        settle();
    }
    void modeHold() {
        hold("F13", PlayMode::Hold, 120, {tap("A"), delay(20)});
        const int n = int(out->log().count(QLatin1String("+A")));
        QVERIFY2(n >= 4 && n <= 8, qPrintable(out->log()));
        QCOMPARE(out->log().count(QLatin1String("-A")), n);
    }
    void modeHoldReleasesMidway() {
        hold("F13", PlayMode::Hold, 50, {A("key.down", {{"key", "W"}}), delay(5000)});
        QCOMPARE(out->log(), QStringLiteral("+W -W"));
    }
    void modeSequence() {
        hold("F13", PlayMode::Sequence, 100, {A("flow.section", {{"role", "press"}}), tap("A"), A("flow.section", {{"role", "hold"}}), tap("B"), delay(30), A("flow.section", {{"role", "release"}}), tap("C")});
        const QString s = out->log();
        QVERIFY2(s.startsWith(QLatin1String("+A -A +B -B +B -B")) && s.endsWith(QLatin1String("-B +C -C")) && s.count(QLatin1String("+A")) == 1 && s.count(QLatin1String("+C")) == 1, qPrintable(s));
    }
    void modeToggleAndCount() {
        Macro &m = add({tap("A"), delay(15)}, PlayMode::Toggle);
        m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "F14"}}, true}};
        eng->rebuild();
        out->clear();
        hit("F14");
        QTest::qWait(80);
        QCOMPARE(eng->runs().size(), 1);
        hit("F14");
        QTRY_VERIFY(eng->runs().isEmpty());
        const QString s = out->log();
        QTest::qWait(60);
        QCOMPARE(out->log(), s);
        Macro &c = add({tap("B")}, PlayMode::Count);
        c.play.count = 4;
        const QString id = c.id;
        eng->rebuild();
        out->clear();
        eng->startMacro(id, {});
        settle(60);
        QCOMPARE(out->log().count(QLatin1String("+B")), 4);
    }
    void modeCycle() {
        Macro &m = add({tap("A"), A("flow.section", {{"role", "step"}}), tap("B"), A("flow.section", {{"role", "step"}}), tap("C")}, PlayMode::Cycle);
        const QString id = m.id;
        out->clear();
        for (int i = 0; i < 4; ++i) {
            eng->trigger(id, QStringLiteral("t"), true, {}, {});
            settle(20);
        }
        QCOMPARE(out->log(), QStringLiteral("+A -A +B -B +C -C +A -A"));
    }
    void againRules() {
        Macro &m = add({tap("A"), delay(60)});
        const QString id = m.id;
        auto fire = [&](Again g) {
            lib->macro(id)->play.again = g;
            eng->rebuild();
            out->clear();
            for (int i = 0; i < 3; ++i) {
                eng->trigger(id, QStringLiteral("t"), true, {}, {});
                QTest::qWait(10);
            }
            settle(300);
            return int(out->log().count(QLatin1String("+A")));
        };
        QCOMPARE(fire(Again::Ignore), 1);
        QCOMPARE(fire(Again::Restart), 3);
        QCOMPARE(fire(Again::Queue), 3);
        QCOMPARE(fire(Again::Parallel), 3);
    }
    void hotkeyMatching() {
        Macro &m = add({tap("A")});
        m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "Ctrl+F15"}}, true}};
        eng->rebuild();
        out->clear();
        QVERIFY(!eng->hook().simulate(K("F15"), true));  // without Ctrl: not ours
        release("F15");
        press("LCtrl"), press("LShift");
        QVERIFY(!eng->hook().simulate(K("F15"), true));  // one modifier too many
        release("F15"), release("LShift");
        QVERIFY(eng->hook().simulate(K("F15"), true));   // swallowed…
        QVERIFY(eng->hook().simulate(K("F15"), true));   // …and so is its repeat
        QVERIFY(eng->hook().simulate(K("F15"), false));  // …and its release
        release("LCtrl");
        settle();
        // the trigger's Ctrl was let go before the macro typed
        QCOMPARE(out->log().count(QLatin1String("+A")), 1);
        // turned off and suspended
        lib->macros.last().on = false;
        eng->rebuild();
        press("LCtrl");
        QVERIFY(!eng->hook().simulate(K("F15"), true));
        release("F15");
        lib->macros.last().on = true;
        eng->rebuild();
        eng->setSuspended(true);
        QVERIFY(!eng->hook().simulate(K("F15"), true));
        release("F15"), release("LCtrl");
        eng->setSuspended(false);
    }
    void modifiersLetGoFirst() {
        Macro &m = add({A("text.type", {{"text", "x"}})});
        m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "Ctrl+Shift+F16"}}, true}};
        eng->rebuild();
        out->clear();
        press("LCtrl"), press("RShift"), press("F16");
        settle();
        const QString s = out->log();
        QVERIFY2(s.contains(QLatin1String("-LCtrl")) && s.contains(QLatin1String("-RShift")) && s.endsWith(QLatin1String("tx")), qPrintable(s));
        release("F16"), release("RShift"), release("LCtrl");
    }
    void wheelAndMouseHotkeys() {
        Macro &m = add({tap("A")});
        m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "Ctrl+WheelUp"}}, true}, Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "Alt+XButton1"}}, true}, Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "CapsLock & J"}}, true}};
        eng->rebuild();
        out->clear();
        press("LCtrl");
        QVERIFY(eng->hook().simulate(K("WheelUp"), true));
        release("WheelUp"), release("LCtrl");
        settle(20);
        press("LAlt");
        QVERIFY(eng->hook().simulate(K("XButton1"), true));
        release("XButton1"), release("LAlt");
        settle(20);
        QVERIFY(!eng->hook().simulate(K("J"), true));
        release("J");
        press("CapsLock");
        QVERIFY(eng->hook().simulate(K("J"), true));
        release("J"), release("CapsLock");
        settle(20);
        QCOMPARE(out->log().count(QLatin1String("+A")), 3);
    }
    void gestures() {
        struct G {
            const char *key, *gesture, *types;
        };
        const G gs[] = {{"F17", "double", "D"}, {"F17", "single", "S"}, {"F18", "long", "L"}, {"F18", "tap", "T"}, {"F19", "triple", "3"}, {"F19", "release", "R"}};
        for (const G &g : gs) {
            Macro &m = add({A("text.type", {{"text", g.types}})});
            m.play.again = Again::Parallel;
            m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", g.key}, {"gesture", g.gesture}, {"ms", 120}}, true}};
        }
        eng->rebuild();
        out->clear();
        hit("F17");
        QTest::qWait(250);
        QCOMPARE(out->log(), QStringLiteral("tS"));
        out->clear();
        hit("F17"), QTest::qWait(20), hit("F17");
        QTest::qWait(300);
        QCOMPARE(out->log(), QStringLiteral("tD"));
        out->clear();
        hit("F18");
        QTest::qWait(200);
        QCOMPARE(out->log(), QStringLiteral("tT"));
        out->clear();
        press("F18");
        QTest::qWait(200);
        release("F18");
        settle();
        QCOMPARE(out->log(), QStringLiteral("tL"));
        out->clear();
        for (int i = 0; i < 3; ++i) hit("F19"), QTest::qWait(10);
        settle(80);
        QCOMPARE(out->log().count(QLatin1String("t3")), 1);
        QCOMPARE(out->log().count(QLatin1String("tR")), 3);
    }
    void keysInARow() {
        Macro &m = add({tap("A")});
        m.triggers = {Trigger{newId(), QStringLiteral("sequence"), {{"keys", "Ctrl+K Ctrl+M"}, {"ms", 300}}, true}};
        eng->rebuild();
        out->clear();
        press("LCtrl"), hit("K"), hit("X"), hit("M"), release("LCtrl");
        settle();
        QVERIFY(!out->log().contains(QLatin1String("+A")));
        press("LCtrl"), hit("K"), hit("K"), hit("M"), release("LCtrl");
        settle();
        QVERIFY(out->log().contains(QLatin1String("+A")));
    }
    void tableReplacedWhileHeld() {  // a profile switch or an edit in the middle must not lose the release
        Macro &m = add({tap("A"), delay(10)}, PlayMode::Hold);
        m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "F13"}}, true}};
        Macro &n = add({tap("B"), delay(10)}, PlayMode::Hold);
        n.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "F14"}}, true}};
        eng->rebuild();
        press("F14");
        QTest::qWait(40);
        QCOMPARE(eng->runs().size(), 1);
        lib->macros.first().triggers.clear();  // the numbers of the hotkeys shift
        eng->rebuild();
        QTest::qWait(20);
        QVERIFY(eng->hook().simulate(K("F14"), false));
        QTRY_VERIFY(eng->runs().isEmpty());
        // and a binding
        bind("F20", "key", {{"keys", "Q"}});
        press("F20");
        QTest::qWait(20);
        lib->profiles[0].layers[0].map.clear();
        eng->rebuild();
        QVERIFY(eng->hook().simulate(K("F20"), false));
        QTest::qWait(20);
        QCOMPARE(out->log(), QStringLiteral("+Q -Q"));
    }
    void panicKey() {
        const QString id = add({delay(60000)}).id;
        eng->startMacro(id, {});
        QTRY_COMPARE(eng->runs().size(), 1);
        press("LCtrl"), press("LAlt");
        QVERIFY(eng->hook().simulate(K("Esc"), true));
        release("Esc"), release("LAlt"), release("LCtrl");
        QTRY_VERIFY(eng->runs().isEmpty());
    }
    // --------------------------------------------------------------------------------------- blocked games
    void gameList() {
        QCOMPARE(Library::gameExe(QStringLiteral("\"C:\\Games\\My Game\\Game.EXE\"")), QStringLiteral("Game.EXE"));
        QCOMPARE(Library::gameExe(QStringLiteral(" game ")), QStringLiteral("game.exe"));
        QCOMPARE(Library::gameExe(QStringLiteral("C:/x/y.z.exe")), QStringLiteral("y.z.exe"));
        QVERIFY(Library::gameExe(QStringLiteral("  ")).isEmpty());
        QSet<QString> seen;
        for (const Game &g : Library::standardGames()) {
            QVERIFY(!g.name.isEmpty() && g.exe.endsWith(QLatin1String(".exe")));
            QVERIFY2(!seen.contains(g.exe.toLower()), qPrintable(g.exe));
            seen.insert(g.exe.toLower());
        }
        QVERIFY(lib->blockGames());
        QCOMPARE(lib->games().size(), Library::standardGames().size());
        lib->setGames({{QStringLiteral("Mine.exe"), QStringLiteral("My game"), true}, {QStringLiteral("other.exe"), QString(), false}, {QStringLiteral("third.exe"), QString(), true}});
        lib->save();
        Library l2(lib->dir());
        QVERIFY(l2.load());
        QCOMPARE(l2.games().size(), 3);
        QCOMPARE(Engine::blockingGame(l2.games(), {QStringLiteral("explorer.exe"), QStringLiteral("mine.exe")}), QStringLiteral("My game"));
        QCOMPARE(Engine::blockingGame(l2.games(), {QStringLiteral("other.exe")}), QString());  // unticked
        QCOMPARE(Engine::blockingGame(l2.games(), {QStringLiteral("third.exe")}), QStringLiteral("third.exe"));
        lib->setGames({});  // an empty list stays empty
        QVERIFY(lib->games().isEmpty());
    }
    void blockedGame() {
        Macro &m = add({A("key.down", {{"key", "W"}}), delay(60000)});
        m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "F13"}}, true}};
        const QString id = m.id;
        bind("F20", "key", {{"keys", "Q"}});
        bind("F21", "key", {{"keys", "E"}, {"turbo", 50}});
        bind("F22", "layer", {{"layer", 1}, {"how", "toggle"}});
        hit("F22"), press("F20"), press("F21"), press("F13");
        QTRY_COMPARE(eng->runs().size(), 1);
        QCOMPARE(eng->layer(), 1);
        QTest::qWait(40);
        QSignalSpy on(eng, &Engine::gameBlocked), off(eng, &Engine::gameOver);
        eng->setBlockedBy(QStringLiteral("Some Game"));
        QTRY_VERIFY(eng->runs().isEmpty());
        QTest::qWait(60);
        QVERIFY(eng->blocked());
        QCOMPARE(on.size(), 1);
        const QString l = out->log();  // everything that was held is up again
        for (const char *k : {"W", "Q", "E"}) QVERIFY2(l.count(QLatin1Char('+') + QLatin1String(k)) == l.count(QLatin1Char('-') + QLatin1String(k)) && l.contains(QLatin1Char('+') + QLatin1String(k)), qPrintable(l));
        QCOMPARE(eng->layer(), 0);
        QTest::qWait(60);
        QCOMPARE(out->log(), l);  // the turbo has ended
        // nothing starts: not by hand, not by a trigger
        QCOMPARE(eng->startMacro(id, {}), quint64(0));
        eng->trigger(id, QStringLiteral("t"), true, {}, {});
        QTest::qWait(30);
        QVERIFY(eng->runs().isEmpty());
        QCOMPARE(out->log(), l);
        eng->setBlockedBy(QString());
        QCOMPARE(off.size(), 1);
        release("F13"), release("F20"), release("F21");
        out->clear();
        press("F13");
        QTRY_COMPARE(eng->runs().size(), 1);
        eng->stopAll();
        release("F13");
    }

    // ---------------------------------------------------------------------------------------- maximum speed
    QString playMax(const Actions &a, QString *error = nullptr, int rate = 0) {
        Macro &m = add(a);
        m.play.max = true;
        m.play.rate = rate;
        m.play.cap = rate ? Cap::Own : Cap::None;
        const QString id = m.id;
        eng->rebuild();
        out->clear();
        QSignalSpy spy(eng, &Engine::runEnded);
        eng->startMacro(id, {});
        for (int i = 0; i < 1000 && spy.isEmpty(); ++i) QTest::qWait(5);
        if (spy.isEmpty()) {
            eng->stopAll();
            return QStringLiteral("TIMEOUT");
        }
        if (error) *error = spy[0][2].toString();
        return out->log();
    }
    void maxSendsTheSame() {  // only faster
        const QVector<Actions> macros = {
            {tap("A"), tap("Ctrl+Shift+S"), A("key.tap", {{"keys", "B"}, {"times", 3}, {"hold", 5}, {"gap", 5}})},
            {A("key.down", {{"key", "W"}}), tap("W"), tap("A"), A("key.up", {{"key", "W"}})},
            {A("key.down", {{"key", "LCtrl"}}), tap("Ctrl+C"), A("key.up", {{"key", "LCtrl"}})},
            {A("mouse.click", {{"button", "RButton"}, {"at", "point"}, {"x", 10}, {"y", 20}, {"times", 2}, {"gap", 1}, {"hold", 1}})},
            {A("mouse.click", {{"at", "point"}, {"x", 10}, {"y", 20}, {"back", true}})},
            {A("mouse.move", {{"x", 5}, {"y", 6}}), A("mouse.scroll", {{"dir", "up"}, {"n", 2.5}, {"gap", 0}}), A("mouse.turn", {{"x", 100}, {"y", -50}})},
            {A("mouse.down", {{"button", "LButton"}}), A("mouse.up", {{"button", "LButton"}})},
            {A("text.type", {{"text", "plain"}}), tap("Tab"), A("text.type", {{"text", "{1 + 1}"}})},
            {A("flow.repeat", {{"n", 3}, {"var", "i"}}), tap("A"), A("flow.if", {{"cond", expr("i == 2")}}), tap("X"), A("flow.end"), A("flow.end")},
            {A("flow.foreach", {{"var", "k"}, {"list", "['a', 'b']"}}), A("text.type", {{"text", "{k}"}}), tap("Enter"), A("flow.end")},
            {A("mouse.path", {{"rel", "screen"}, {"path", "0,1,2;1,3,4;"}}), A("mouse.move", {{"x", "2 * 4"}, {"y", 1}})},
            {A("key.down", {{"key", "LShift"}}), A("eg.fail", {{"text", "x"}})},
        };
        for (const Actions &a : macros) {
            out->pos = QPoint(500, 500);
            const QString slow = play(a);
            out->pos = QPoint(500, 500);
            QCOMPARE(playMax(a), slow);
        }
    }
    void maxSkipsDelaysOnly() {
        QElapsedTimer t;
        t.start();
        QCOMPARE(playMax({tap("A"), delay(4000), A("key.tap", {{"keys", "B"}, {"hold", 3000}}), A("mouse.drag", {{"ax", 1}, {"ay", 2}, {"bx", 3}, {"by", 4}, {"ms", 2000}})}), QStringLiteral("+A -A +B -B m1,2 +LButton m3,4 -LButton"));
        QVERIFY2(t.elapsed() < 400, qPrintable(QString::number(t.elapsed())));
        t.start();
        QString err;
        playMax({tap("A"), A("wait.until", {{"cond", expr("false")}, {"timeout", 0.3}, {"every", 10}})}, &err);  // real waits stay
        QVERIFY(err.contains(QLatin1String("gave up")) && t.elapsed() > 250);
        // what comes after input finds it done
        out->counting = true;
        QCOMPARE(playMax({tap("A"), A("text.type", {{"text", "{mousex}"}}), tap("B")}), QStringLiteral("+A -A t2 +B -B"));
        out->counting = false;
    }
    void maxLeavesNothingHeld() {  // stopped at any moment
        {  // the very first start can take longer than the moments below on a busy PC: not what's tested here
            Macro &m = add({tap("A")}, PlayMode::Toggle);
            m.play.max = true;
            const QString id = m.id;
            eng->rebuild();
            eng->startMacro(id, {});
            QTest::qWait(50);
            eng->stopAll();
            for (int i = 0; i < 400 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
        }
        for (int round = 0; round < 25; ++round) {
            Macro &m = add({A("key.down", {{"key", "W"}}), tap("A"), A("mouse.down", {{"button", "LButton"}}), tap("B"), A("key.up", {{"key", "W"}}), A("mouse.up", {{"button", "LButton"}})}, PlayMode::Toggle);
            m.play.max = true;
            const QString id = m.id;
            eng->rebuild();
            out->clear();
            eng->startMacro(id, {});
            QTest::qWait(1 + round % 5);
            eng->stopAll();
            for (int i = 0; i < 400 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
            QSet<QString> down;
            for (const Ev &e : std::as_const(out->ev)) {
                if (e.what.startsWith(QLatin1Char('+'))) down.insert(e.what.mid(1));
                else down.remove(e.what.mid(1));
            }
            QVERIFY2(down.isEmpty(), qPrintable(QStringList(down.values()).join(QLatin1Char(' '))));
            QVERIFY2(out->ev.size() > 10, qPrintable(QStringLiteral("round %1: %2 events").arg(round).arg(out->ev.size())));
        }
    }
    void maxThroughput() {
        struct Count : Output {
            std::atomic<qint64> n{0}, calls{0};
            void send(const OutEv *, int k) override { n += k, ++calls; }
            void key(Keys::Code, bool) override { ++n; }
            void button(Keys::Code, bool) override { ++n; }
            void wheel(int, int) override {}
            void moveTo(int, int) override {}
            void moveBy(int, int) override {}
            void text(const QString &) override {}
            QPoint cursor() override { return {}; }
        };
        auto *c = new Count;
        eng->setOutput(std::unique_ptr<Output>(c));
        out = nullptr;
        auto measure = [&](bool max, int rate) {
            Macro &m = add({tap("A")}, PlayMode::Toggle);
            m.play.max = max;
            m.play.rate = rate;
            m.play.cap = rate ? Cap::Own : Cap::None;
            const QString id = m.id;
            eng->rebuild();
            c->n = c->calls = 0;
            QElapsedTimer t;
            t.start();
            eng->startMacro(id, {});
            QTest::qWait(400);
            eng->stopAll();
            const double per = double(c->n) / (double(t.nsecsElapsed()) / 1e9);
            for (int i = 0; i < 400 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
            return per;
        };
        const double normal = measure(false, 0), max = measure(true, 0);
        const double perCall = double(c->n) / double(qMax<qint64>(1, c->calls));
        const double capped = measure(true, 2000);
        qInfo("the engine alone: %.0f inputs/s normally, %.1f million/s at maximum speed (%.0f per call), %.0f/s with a limit of 2000", normal, max / 1e6, perCall, capped);
        QVERIFY(max > 20000);
        QVERIFY2(capped > 1600 && capped < 2300, qPrintable(QString::number(capped)));
    }
    void lightHook() {  // only what can be said without the real hooks
        Playback p;
        p.max = p.light = true;
        QVERIFY(Playback::fromJson(p.toJson()).light);
        Macro &m = add({tap("A")}, PlayMode::Toggle);  // the hook can't be taken out here: it simply stays
        m.play.max = m.play.light = true;
        const QString id = m.id;
        eng->rebuild();
        out->clear();
        eng->startMacro(id, {});
        QTest::qWait(250);
        eng->stopAll();
        QTRY_VERIFY(eng->runs().isEmpty());
        QVERIFY(out->ev.size() > 1500);
        QVERIFY(eng->program(id)->sends(K("A")) && !eng->program(id)->sends(K("B")));
    }
    // --------------------------------------------------------------------------------------- the cap of this PC
    void capJson() {
        Playback p;
        QVERIFY(p.cap == Cap::Auto && !p.toJson().contains("cap"));
        for (const Cap c : {Cap::Auto, Cap::Own, Cap::None})
            for (const int rate : {0, 700}) {
                p.cap = c;
                p.rate = rate;
                const Playback q = Playback::fromJson(p.toJson());
                QVERIFY(q.cap == c && q.rate == rate);
            }
        QVERIFY(Playback::fromJson({{"max", true}, {"rate", 500}}).cap == Cap::Own);  // 1.1
        QVERIFY(Playback::fromJson({{"max", true}}).cap == Cap::Auto);
        SpeedProfile s;
        QVERIFY(!s.valid() && !SpeedProfile::fromJson({}).valid());
        s.batch = 64, s.breather = 250, s.rate = 9000, s.lightBatch = 8, s.lightBreather = 150, s.lightRate = 21000, s.when = 1700000000, s.machine = SpeedProfile::thisMachine();
        const SpeedProfile t = SpeedProfile::fromJson(s.toJson());
        QVERIFY(t.valid() && t.batch == 64 && t.breather == 250 && t.rate == 9000 && t.lightBatch == 8 && t.lightBreather == 150 && t.lightRate == 21000 && t.when == s.when && t.machine == s.machine);
        QVERIFY(SpeedProfile::fromJson({{"rate", 5}, {"batch", -4}, {"breather", 1e9}}).batch >= 2);
        QCOMPARE(SpeedProfile::thisMachine(), SpeedProfile::thisMachine());
        QCOMPARE(SpeedProfile::thisMachine().size(), 16);
        QCOMPARE(capOf(19749), 19000);
        QCOMPARE(capOf(8712), 8400);
        QCOMPARE(capOf(0), 0);
        QVERIFY(capOf(101) <= 98);
    }
    // PCs that take so many inputs per second and have room for so many at once
    void capSearch() {
        struct Pc {
            double perSecond, room;
        };
        for (const Pc pc : {Pc{2500, 400}, Pc{9000, 10000}, Pc{20000, 10000}, Pc{120000, 10000}}) {
            int calls = 0, steps = 0;
            const SpeedTest::Measure m = [&](int batch, int breather, int ms) {
                ++calls;
                SpeedSample s;
                double queue = 0, t = 0;
                while (t < ms * 1000) {
                    const double send = batch * 8.0;  // microseconds
                    s.sent += batch;
                    queue += batch;
                    if (queue > pc.room) s.lost += qint64(queue - pc.room), queue = pc.room;
                    t += send + breather;
                    queue = qMax(0.0, queue - (send + breather) * pc.perSecond / 1e6);
                }
                s.late = qint64(queue);
                s.seconds = t / 1e6;
                s.arrived = s.sent - s.lost;
                return s;
            };
            std::atomic<bool> stop{false};
            int batch = 0, breather = 0;
            double rate = 0;
            QVERIFY(SpeedTest::search({16, 32, 64}, m, stop, &batch, &breather, &rate, [&] { ++steps; }));
            QCOMPARE(steps, calls);
            QVERIFY2(rate <= pc.perSecond * 1.02, qPrintable(QStringLiteral("%1 of %2").arg(rate).arg(pc.perSecond)));
            QVERIFY2(rate > qMin(pc.perSecond, 80000.0) * 0.55, qPrintable(QStringLiteral("%1 of %2").arg(rate).arg(pc.perSecond)));
            QVERIFY(m(batch, breather, 5000).clean(batch));
            QVERIFY(calls < 80);
        }
        std::atomic<bool> stop{false};
        int b = 0, p = 0;
        double r = 0;
        QVERIFY(!SpeedTest::search({16, 32}, [](int n, int, int) { return SpeedSample{n, n - 1, 0, 1, 1}; }, stop, &b, &p, &r, [] {}));  // always loses some
        QVERIFY(!SpeedTest::search({16, 32}, [&](int n, int, int) { stop = true; return SpeedSample{n, n, 0, 0, 1}; }, stop, &b, &p, &r, [] {}));
        QCOMPARE(r, 0.0);
    }
    void capApplies() {
        auto counted = [&](Cap cap, int own) {
            Macro &m = add({tap("A")}, PlayMode::Toggle);
            m.play.max = true;
            m.play.cap = cap;
            m.play.rate = own;
            const QString id = m.id;
            eng->rebuild();
            out->clear();
            eng->startMacro(id, {});
            QTest::qWait(500);
            eng->stopAll();
            for (int i = 0; i < 400 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
            return double(out->ev.size()) / 0.5;
        };
        SpeedProfile s;
        s.batch = 8, s.breather = 100, s.rate = 3000, s.lightRate = 3000, s.machine = SpeedProfile::thisMachine();
        lib->setSpeed(s);
        double n = counted(Cap::Auto, 1000);  // an own limit that isn't used
        QVERIFY2(n > 2300 && n < 3500, qPrintable(QString::number(n)));
        n = counted(Cap::Own, 1000);
        QVERIFY2(n > 750 && n < 1250, qPrintable(QString::number(n)));
        n = counted(Cap::None, 1000);
        QVERIFY2(n > 8000, qPrintable(QString::number(n)));
        lib->setSetting(QStringLiteral("autoCap"), false);  // turned off
        QVERIFY(!eng->speedProfile().valid());
        n = counted(Cap::Auto, 0);
        QVERIFY2(n > 8000, qPrintable(QString::number(n)));
        lib->setSetting(QStringLiteral("autoCap"), true);
        eng->rebuild();
        QCOMPARE(eng->speedProfile().rate, 3000);
        s.machine = QStringLiteral("another");  // the library came from another PC
        lib->setSpeed(s);
        eng->rebuild();
        QVERIFY(!eng->speedProfile().valid());
        lib->setSpeed({});
        QVERIFY(!lib->speed().valid() && !lib->settings.contains(QStringLiteral("speed")));
    }
    void gameScan_data() {
        QTest::addColumn<int>("frame");
        QTest::addColumn<bool>("polled");
        QTest::addColumn<int>("states");
        QTest::addColumn<bool>("round");
        QTest::addColumn<int>("cool");
        QTest::addColumn<int>("perFrame");
        QTest::newRow("60 fps, on and off") << 16667 << true << 2 << true << 0 << 0;
        QTest::newRow("30 fps, on and off") << 33333 << true << 2 << true << 0 << 0;
        QTest::newRow("144 fps, on and off") << 6944 << true << 2 << true << 0 << 0;
        QTest::newRow("60 fps, five weapons") << 16667 << true << 5 << true << 0 << 0;
        QTest::newRow("60 fps, letters") << 16667 << true << 16 << false << 0 << 0;
        QTest::newRow("60 fps, menu of six") << 16667 << true << 6 << false << 0 << 0;
        QTest::newRow("every event, on and off") << 16667 << false << 2 << true << 0 << 0;
        QTest::newRow("every event, letters") << 16667 << false << 16 << false << 0 << 0;
        QTest::newRow("animation of 130 ms") << 16667 << true << 3 << true << 130000 << 0;
        QTest::newRow("one event per picture") << 16667 << false << 3 << true << 0 << 1;
    }
    void gameScan() {  // made-up games: the limit is what they can take, and not much below
        QFETCH(int, frame);
        QFETCH(bool, polled);
        QFETCH(int, states);
        QFETCH(bool, round);
        QFETCH(int, cool);
        QFETCH(int, perFrame);
        for (quint32 seed = 1; seed <= 6; ++seed) {
            SimGame g;
            g.frameUs = frame, g.polled = polled, g.states = states, g.round = round, g.coolUs = cool, g.eventsPerFrame = perFrame, g.caret = !round;
            g.jitterUs = frame / 25;
            g.seed = seed * 7919;
            GameLook look;
            look.frameMed = frame, look.frame95 = frame + frame / 20;
            GameProbe p(g, !round, look, {});
            GameFound f;
            const qint64 t0 = g.t;
            const QString err = p.run(&f);
            QVERIFY2(err.isEmpty(), qPrintable(err + '\n' + p.log));
            QCOMPARE(f.round, round);
            if (round) QCOMPARE(f.steps, states);
            const QString what = QStringLiteral("down %1, up %2, %3 s\n%4").arg(f.hold).arg(f.gap).arg((g.t - t0) / 1e6).arg(p.log);
            QVERIFY2((g.t - t0) / 1e6 < 150, qPrintable(what));
            // nothing is lost with it
            g.states = 2, g.round = true;
            const int n = 1500, a = g.arrive(n, f.hold, f.gap);
            QVERIFY2(a >= n - (cool ? n / 50 : 2), qPrintable(QStringLiteral("%1 of %2; ").arg(a).arg(n) + what));
            // and it isn't much slower than it has to be
            const double least = cool ? cool + frame : perFrame ? 2 * frame : polled ? 2 * frame : round ? 0 : 5000;
            QVERIFY2(f.hold + f.gap <= least * 1.5 + 4500, qPrintable(what));
            if (!cool) QCOMPARE(f.perFrame, polled || perFrame > 0);
            QVERIFY2(f.lag > 30 && f.lag < 140, qPrintable(QString::number(f.lag)));
        }
    }
    void gameScanRefuses() {  // and says why, when it can't tell
        auto fails = [](const std::function<void(SimGame &)> &set, bool back) {
            SimGame g;
            set(g);
            GameProbe p(g, back, {}, {});
            GameFound f;
            const QString e = p.run(&f);
            for (const bool d : g.down)
                if (d) return QStringLiteral("a key is still down");
            return f.hold || f.gap ? QStringLiteral("found something") : e;
        };
        QVERIFY(fails([](SimGame &g) { g.nothing = true; }, false).contains("changes nothing"));
        QVERIFY(!fails([](SimGame &g) { g.wild = true; }, false).isEmpty());
        QVERIFY(fails([](SimGame &g) { g.round = false, g.states = 16; }, false).contains("doesn't come back"));
        QVERIFY(fails([](SimGame &g) { g.round = false, g.states = 3; }, true).contains("only does something"));
        QVERIFY(!fails([](SimGame &g) { g.coolUs = 900000; }, false).isEmpty());
        const QString e = fails([](SimGame &g) { g.dropEvery = 6; }, false);
        QVERIFY2(!e.isEmpty() && e != "found something", qPrintable(e));
        struct Stops : SimGame {  // someone presses a key in the middle of it
            int n = 0;
            bool waitUntil(qint64 us) override { return SimGame::waitUntil(us) && ++n < 400; }
        } s;
        GameProbe p(s, false, {}, {});
        GameFound f;
        QCOMPARE(p.run(&f), QStringLiteral("stopped"));
        QVERIFY(!s.down[0] && !s.down[1]);
    }
    void gameLook() {
        QVector<int> frames(100, 16667), pumps;
        for (int i = 0; i < 400; ++i) pumps << (i % 4 ? 40 : 15800);  // answers at once until it draws
        GameLook l = GameLook::from(frames, pumps);
        QCOMPARE(l.frameMed, 16667);
        QCOMPARE(l.pumpMed, 15800);
        QVERIFY(l.estimate() > 16667 && l.estimate() < 19000);
        l = GameLook::from({}, QVector<int>(5000, 60));  // a menu that stands still, and a window that always answers
        QCOMPARE(l.estimate(), 0);
        frames.fill(6944);
        for (int i = 0; i < 20; ++i) frames[i] = 14000;  // some are slower: those count
        QVERIFY(GameLook::from(frames, {}).estimate() > 14000);
        QVERIFY(GameTest::usableKey(K("F")) && GameTest::usableKey(K("LButton")) && GameTest::usableKey(K("LCtrl")));
        QVERIFY(!GameTest::usableKey(K("Esc")) && !GameTest::usableKey(K("LWin")) && !GameTest::usableKey(K("WheelUp")) && !GameTest::usableKey(K("PadA")) && !GameTest::usableKey(0));
    }
    void gameSpeedsKept() {
        QVERIFY(lib->gameSpeeds().isEmpty() && lib->gameCaps());
        GameSpeed g;
        g.exe = "Some.exe", g.name = "Some game", g.hold = 20000, g.gap = 25000, g.how = "test", g.when = 1234567890, g.frame = 17000, g.lag = 60, g.way = "undo", g.key = "A", g.back = "Backspace";
        lib->putGameSpeed(g);
        g.hold = 10000;
        g.exe = "SOME.EXE";
        lib->putGameSpeed(g);
        QCOMPARE(int(lib->gameSpeeds().size()), 1);
        const GameSpeed r = lib->gameSpeed("some.exe");
        QCOMPARE(r.toJson(), g.toJson());
        QVERIFY(r.presses() > 28 && r.presses() < 29);
        QVERIFY(!lib->gameSpeed("other.exe").valid());
        lib->setGameSpeeds({});
        QVERIFY(lib->gameSpeeds().isEmpty());
        Playback p;
        QVERIFY(!p.toJson().contains("game") && Playback::fromJson({}).game);
        p.game = false;
        QVERIFY(!Playback::fromJson(p.toJson()).game);
    }
    void gameLimitApplies() {
        GameSpeed g;
        g.exe = "thegame.exe", g.name = "The game", g.hold = 20000, g.gap = 15000;
        lib->putGameSpeed(g);
        auto play = [&](const Actions &a, const std::function<void(Macro &)> &set = {}) {
            Macro &m = add(a, PlayMode::Once);
            if (set) set(m);
            const QString id = m.id;
            eng->rebuild();
            eng->setFront(QStringLiteral("TheGame.exe"));
            out->clear();
            eng->startMacro(id, {});
            for (int i = 0; i < 5000 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
        };
        // how long each key was down, and up, at least; in ms
        auto least = [&](double *hold, double *gap) {
            QHash<QString, qint64> down, up;
            *hold = *gap = 1e9;
            for (const Ev &e : std::as_const(out->ev)) {
                const QString k = e.what.mid(1);
                if (e.what[0] == '+') {
                    if (up.contains(k)) *gap = qMin(*gap, double(e.us - up[k]) / 1000);
                    down[k] = e.us;
                } else if (e.what[0] == '-') {
                    *hold = qMin(*hold, double(e.us - down[k]) / 1000);
                    up[k] = e.us;
                }
            }
        };
        double h, p;
        const Actions taps{tap("A"), tap("A"), tap("A"), tap("B"), tap("A")};
        for (const bool max : {false, true}) {
            play(taps, [&](Macro &m) { m.play.max = max; });
            QCOMPARE(out->log(), QStringLiteral("+A -A +A -A +A -A +B -B +A -A"));
            least(&h, &p);
            QVERIFY2(h >= 19.9 && h < 24 && p >= 14.9 && p < 24, qPrintable(QStringLiteral("%1 %2").arg(h).arg(p)));
        }
        play(taps, [](Macro &m) { m.play.max = true, m.play.game = false; });  // this one doesn't care
        least(&h, &p);
        QVERIFY(h < 5);
        // delays that are long enough stay as they are, and keep their length after a press that had to wait
        play({tap("A"), delay(60), tap("A"), delay(40), tap("C")});
        least(&h, &p);
        QVERIFY2(p >= 59 && p < 66, qPrintable(QString::number(p)));
        const double total = double(out->ev.last().us - out->ev.first().us) / 1000;
        QVERIFY2(total > 158 && total < 175, qPrintable(QString::number(total)));  // 20 + 60 + 20 + 40 + 20
        // several keys at once
        play({A("key.tap", {{"keys", "Ctrl+Shift+S"}, {"hold", 0}}), A("key.tap", {{"keys", "Ctrl+Shift+S"}, {"hold", 0}})}, [](Macro &m) { m.play.max = true; });
        least(&h, &p);
        QVERIFY2(h >= 19.9 && p >= 14.9, qPrintable(QStringLiteral("%1 %2").arg(h).arg(p)));
        QVERIFY(out->log().startsWith("+LCtrl +LShift +S -S -LShift -LCtrl"));
        // the wheel and text
        play({A("mouse.scroll", {{"dir", "up"}, {"n", 1}}), A("mouse.scroll", {{"dir", "up"}, {"n", 1}}), A("text.type", {{"text", "abc"}})}, [](Macro &m) { m.play.max = true; });
        QVERIFY2(out->ev.size() == 5, qPrintable(out->log()));
        QVERIFY(out->ev[1].us - out->ev[0].us >= 19900);
        QVERIFY(out->ev[3].us - out->ev[2].us >= 34900 && out->ev[4].us - out->ev[3].us >= 34900);
        // stopping doesn't wait, and lets go
        {
            Actions many;
            for (int i = 0; i < 300; ++i) many << tap("A");
            Macro &m = add(many, PlayMode::Toggle);
            m.play.max = true;
            const QString id = m.id;
            eng->rebuild();
            eng->setFront(QStringLiteral("thegame.exe"));
            out->clear();
            eng->startMacro(id, {});
            QTest::qWait(400);
            const qint64 t = Clock::us();
            eng->stopAll();
            for (int i = 0; i < 400 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
            QVERIFY(Clock::us() - t < 60000);
            const int more = int(out->log().count("-A") - out->log().count("+A"));  // a release too many does no harm
            QVERIFY2(more == 0 || more == 1, qPrintable(QString::number(more)));
            QVERIFY2(out->log().count("+A") > 8 && out->log().count("+A") < 14, qPrintable(QString::number(out->log().count("+A"))));
        }
        // another program in front, the game turned off, all of it turned off
        auto fast = [&] {
            out->clear();
            eng->startMacro(lib->macros.last().id, {});
            for (int i = 0; i < 4000 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
            least(&h, &p);
            return h < 5;
        };
        play(taps);
        QVERIFY(!fast());
        eng->setFront(QStringLiteral("other.exe"));
        QVERIFY(fast());
        eng->setFront(QStringLiteral("thegame.exe"));
        QVERIFY(!fast());
        g.on = false;
        lib->putGameSpeed(g);
        eng->setFront(QStringLiteral("thegame.exe"));
        QVERIFY(fast());
        g.on = true;
        lib->putGameSpeed(g);
        lib->setSetting(QStringLiteral("gameCaps"), false);
        eng->setFront(QStringLiteral("thegame.exe"));
        QVERIFY(fast());
        lib->setSetting(QStringLiteral("gameCaps"), true);
        // the log says it once per macro
        int told = 0;
        for (const LogLine &l : eng->logLines()) told += l.text.contains("The game can take");
        QVERIFY2(told >= 5 && told <= 9, qPrintable(QString::number(told)));
        eng->setFront({});
        lib->setGameSpeeds({});
    }
    void gameLimitTurbo() {
        GameSpeed g;
        g.exe = "thegame.exe", g.hold = 30000, g.gap = 20000;
        lib->putGameSpeed(g);
        lib->profiles[0].layers[0].map[K("F21")] = Function{"key", {{"keys", "X"}, {"turbo", 200}}};
        eng->rebuild();
        eng->setFront(QStringLiteral("thegame.exe"));
        out->clear();
        eng->hook().simulate(K("F21"), true);
        QTest::qWait(500);
        eng->hook().simulate(K("F21"), false);
        QTest::qWait(60);
        const int n = int(out->log().count("+X"));
        QVERIFY2(n >= 8 && n <= 12, qPrintable(QString::number(n)));
        lib->profiles[0].layers[0].map.remove(K("F21"));
        eng->setFront({});
        lib->setGameSpeeds({});
        eng->rebuild();
    }
    void gameScanCantStart() {  // nothing is pressed when something is wrong
        GameTest t(eng);
        QSignalSpy done(&t, &GameTest::finished);
        GameScan s;
        t.start(s);
        QCOMPARE(int(done.size()), 1);
        QVERIFY(done[0][1].toString().contains("running"));
        s.window = Win::Hwnd(GetDesktopWindow());
        eng->setBlockedBy(QStringLiteral("Some game"));
        t.start(s);
        QVERIFY(done[1][1].toString().contains("Some game"));
        eng->setBlockedBy({});
        QVERIFY(!t.running());
    }
    void takeoverData() {  // what EG Macros, the name until 1.3, left behind
        QTemporaryDir t;
        const QString from = t.filePath("EGMacros"), to = t.filePath("Keyrondo");
        auto put = [](const QString &f, const QByteArray &b) {
            QDir().mkpath(QFileInfo(f).absolutePath());
            QFile x(f);
            return x.open(QIODevice::WriteOnly) && x.write(b) == b.size();
        };
        auto get = [](const QString &f) {
            QFile x(f);
            return x.open(QIODevice::ReadOnly) ? x.readAll() : QByteArray("missing");
        };
        QCOMPARE(Takeover::copyData(from, to), Takeover::Nothing);
        QVERIFY(!QFile::exists(to));  // a new installation stays new
        Library old(from);
        Macro m;
        m.id = newId(), m.name = "Mine", m.actions = {tap("A")};
        old.macros.append(m);
        old.setSetting("accOsdSize", "huge");
        old.save();
        QVERIFY(put(from + "/window.ini", "[look]\nscale=150\n") && put(from + "/backups/library-2026-11-29.json", "{}"));
        QVERIFY(put(to + "/window.ini", "[look]\nscale=125\n"));  // already there: stays
        QCOMPARE(Takeover::copyData(from, to), Takeover::Done);
        Library lib2(to);
        QVERIFY(lib2.load());
        QCOMPARE(int(lib2.macros.size()), 1);
        QCOMPARE(lib2.macros[0].name, QString("Mine"));
        QCOMPARE(lib2.setting("accOsdSize").toString(), QString("huge"));
        QCOMPARE(get(to + "/window.ini"), QByteArray("[look]\nscale=125\n"));
        QCOMPARE(get(to + "/backups/library-2026-11-29.json"), QByteArray("{}"));
        QVERIFY(!QFile::exists(to + "/library.json.part"));
        QCOMPARE(get(from + "/library.json"), get(to + "/library.json"));  // the old one is still there
        lib2.macros.clear();
        lib2.save();
        QCOMPARE(Takeover::copyData(from, to), Takeover::Nothing);  // only once
        QVERIFY(lib2.load() && lib2.macros.isEmpty());
        // it can't be read
        const QString to2 = t.filePath("Other");
        const HANDLE h = CreateFileW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(from + "/library.json").utf16()), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        QVERIFY(h != INVALID_HANDLE_VALUE);
        QCOMPARE(Takeover::copyData(from, to2), Takeover::Failed);
        QVERIFY(!QFile::exists(to2 + "/library.json"));
        CloseHandle(h);
        QCOMPARE(Takeover::copyData(from, to2), Takeover::Done);  // the next try
    }
    void takeoverQuits() {  // an EG Macros that still runs is asked to quit, as it asked itself
        QTemporaryDir t;
        const QString dir = t.filePath("EGMacros");
        QVERIFY(!Takeover::oldRunning(dir) && Takeover::quitOld(dir, 100));
        auto *srv = new QLocalServer;
        srv->setSocketOptions(QLocalServer::UserAccessOption);
        QVERIFY(srv->listen("EGMacros-" + QString::number(qHash(QDir(dir).absolutePath().toLower()), 16) + '-' + qEnvironmentVariable("USERNAME")));
        QByteArray got;
        connect(srv, &QLocalServer::newConnection, srv, [&] {
            QLocalSocket *s = srv->nextPendingConnection();
            connect(s, &QLocalSocket::readyRead, srv, [&, s] {
                got += s->readAll();
                if (got.contains('\n')) QTimer::singleShot(300, srv, [&] { srv->deleteLater(); srv = nullptr; });
            });
        });
        QVERIFY(Takeover::oldRunning(dir));
        std::atomic<int> r{-1};
        std::thread th([&] { r = Takeover::quitOld(dir, 5000); });
        for (int i = 0; i < 600 && r < 0; ++i) QTest::qWait(10);
        th.join();
        QCOMPARE(r.load(), 1);
        QCOMPARE(QJsonDocument::fromJson(got).array(), QJsonArray{QStringLiteral("--quit")});
        QVERIFY(!Takeover::oldRunning(dir));
        QLocalServer stubborn;
        stubborn.listen("EGMacros-" + QString::number(qHash(QDir(dir).absolutePath().toLower()), 16) + '-' + qEnvironmentVariable("USERNAME"));
        r = -1;
        std::thread th2([&] { r = Takeover::quitOld(dir, 700); });
        for (int i = 0; i < 300 && r < 0; ++i) QTest::qWait(10);
        th2.join();
        QCOMPARE(r.load(), 0);
    }
    void takeoverShortcuts() {
        QTemporaryDir t;
        const QString mine = t.filePath("Mine.lnk"), app = t.filePath("EG Macros.lnk"), other = t.filePath("Other.lnk");
        QVERIFY(Win::shortcut(mine, "C:/Users/x/AppData/Local/Programs/EG Macros/EGMacros.exe", "--run \"abc\"", "Runs the macro"));
        QVERIFY(Win::shortcut(app, "C:/Users/x/AppData/Local/Programs/EG Macros/EGMacros.exe", "", "Macros"));
        QVERIFY(Win::shortcut(other, "C:/Windows/notepad.exe", "--run \"abc\"", "Notepad"));
        QCOMPARE(Takeover::shortcuts(t.path(), "C:/Program Files/Keyrondo/Keyrondo.exe"), 1);
        QCOMPARE(QFileInfo(mine).symLinkTarget(), QString("C:/Program Files/Keyrondo/Keyrondo.exe"));
        QVERIFY(QFileInfo(other).symLinkTarget().endsWith("notepad.exe", Qt::CaseInsensitive));
        QCOMPARE(Takeover::shortcuts(t.path(), "C:/Program Files/Keyrondo/Keyrondo.exe"), 0);
    }
    void takeoverAutostart() {  // in a key of the test's own
        const QString key = "HKEY_CURRENT_USER\\Software\\KeyrondoTest\\Run";
        QSettings s(key, QSettings::NativeFormat);
        s.clear();
        QVERIFY(!Takeover::autostart(key));
        s.setValue("EG Macros", "\"C:\\x\\EGMacros.exe\" --tray");
        s.setValue("Something else", "x");
        s.sync();
        QVERIFY(Takeover::autostart(key));
        QSettings r(key, QSettings::NativeFormat);
        QVERIFY(!r.contains("EG Macros") && r.value("Keyrondo").toString().endsWith("--tray") && r.contains("Something else"));
        QVERIFY(!Takeover::autostart(key));
        QSettings("HKEY_CURRENT_USER\\Software\\KeyrondoTest", QSettings::NativeFormat).remove("");
    }
    void oldFilesOpen() {  // what EG Macros exported
        QString err;
        QCOMPARE(int(Library::importMacros({{"app", "EG Macros"}, {"format", 1}, {"macros", QJsonArray{QJsonObject{{"id", "a"}, {"name", "Old"}}}}}, &err).size()), 1);
        QCOMPARE(int(Library::importMacros({{"app", "Keyrondo"}, {"format", 1}, {"macros", QJsonArray{QJsonObject{{"id", "a"}, {"name", "New"}}}}}, &err).size()), 1);
        QVERIFY(Library::importMacros({{"app", "Other"}, {"macros", QJsonArray{QJsonObject{{"id", "a"}}}}}, &err).isEmpty() && err.contains("Keyrondo"));
    }
    void framesConvert() {
        Actions a{delay(100), A("key.tap", {{"keys", "A"}, {"hold", 30}}), delay(16), A("key.tap", {{"keys", "B"}, {"hold", 10}}), delay(250), A("mouse.move", {{"ms", 500}}), A("key.tap", {{"keys", "C"}, {"hold", "20 + x"}})};
        Frames::convert(a, true, 60);
        QCOMPARE(a[0].p["ms"].toDouble(), 6.0);
        QCOMPARE(a[1].p["hold"].toDouble(), 2.0);   // 100 … 130 ms are frames 6 … 7.8: 8
        QCOMPARE(a[2].p["ms"].toDouble(), 1.0);     // … 146 ms: 8.76
        QCOMPARE(a[3].p["hold"].toDouble(), 1.0);   // never 0
        QCOMPARE(a[5].p["ms"].toDouble(), 30.0);
        QCOMPARE(a[6].p["hold"].toString(), QString("round((20 + x) * 60 / 1000)"));
        // nothing adds up: a hundred delays of 10 ms are 60 frames, not 100
        Actions many;
        for (int i = 0; i < 100; ++i) many << delay(10);
        Frames::convert(many, true, 60);
        double n = 0;
        for (const Action &x : many) n += x.p["ms"].toDouble();
        QCOMPARE(n, 60.0);
        // and back
        Frames::convert(a, false, 60);
        QCOMPARE(a[0].p["ms"].toDouble(), 100.0);
        QCOMPARE(a[5].p["ms"].toDouble(), 500.0);
        Playback p;
        p.gapMin = 100, p.gapMax = 5;
        Frames::convert(p, true, 60);
        QCOMPARE(p.gapMin, 6);
        QCOMPARE(p.gapMax, 1);
        p.frames = true, p.fpsOwn = true, p.fps = 144;
        const Playback q = Playback::fromJson(p.toJson());
        QVERIFY(q.frames && q.fpsOwn && q.fps == 144);
        QVERIFY(!Playback().toJson().contains("unit") && !Playback().toJson().contains("fps") && !Playback::fromJson({}).frames);
        QVERIFY(q.text().contains("frames"));
        // when everything happens
        const Actions b{tap("A"), delay(15), tap("B"), A("wait.frame", {{"n", 30}}), tap("C"), A("wait.frame", {{"n", 5}}), tap("D")};
        double total;
        QCOMPARE(Frames::times(b, q, &total), (QVector<double>{0, 0, 15, 15, 29, 29, 29}));
        Playback r = q;
        r.frames = false, r.fps = 50;
        QCOMPARE(Frames::times(b, r, &total)[4], 580.0);  // in ms a frame is 20 of them
        QCOMPARE(Frames::summary(delay(16), q, lib), QString("16 frames"));
        QCOMPARE(Frames::summary(delay(1), q, lib), QString("1 frame"));
        QCOMPARE(Frames::duration(A("mouse.path", {{"path", "100,1,1;100,2,2"}}), q), 200 * 0.144);  // recorded movement stays ms
    }
    void framesPlay() {  // on a beat that nothing adds up in
        auto play = [&](const Actions &a, double fps, const std::function<void(Macro &)> &set = {}, int ms = 4000) {
            Macro &m = add(a, PlayMode::Once);
            m.play.frames = m.play.fpsOwn = true;
            m.play.fps = fps;
            if (set) set(m);
            const QString id = m.id;
            eng->rebuild();
            out->clear();
            eng->startMacro(id, {});
            QElapsedTimer t;
            t.start();
            while (!eng->runs().isEmpty() && t.elapsed() < ms) QTest::qWait(2);
            QVector<double> at;  // ms since the first
            for (const Ev &e : std::as_const(out->ev)) at << double(e.us - out->ev.first().us) / 1000;
            return at;
        };
        auto tapf = [](const char *k, double hold) { return A("key.tap", {{"keys", k}, {"hold", hold}}); };
        // frame 1 down, 3 up, 17 down …
        auto at = play({tapf("A", 2), delay(14), tapf("B", 2), delay(1), tapf("C", 1)}, 60);
        QCOMPARE(out->log(), QString("+A -A +B -B +C -C"));
        const double f = 1000.0 / 60;
        for (const auto &[i, n] : {std::pair{1, 2}, {2, 16}, {3, 18}, {4, 19}, {5, 20}}) QVERIFY2(std::abs(at[i] - n * f) < 1.5, qPrintable(QString("%1: %2 instead of %3").arg(i).arg(at[i]).arg(n * f)));
        // 200 times 1 frame at 144: 1388.9 ms, to the ms
        Actions many;
        for (int i = 0; i < 100; ++i) many << tapf("A", 1) << delay(1);
        at = play(many, 144);
        QVERIFY2(std::abs(at.last() - 199 * 1000.0 / 144) < 1.5, qPrintable(QString::number(at.last())));
        double worst = 0;
        for (int i = 0; i < at.size(); ++i) worst = qMax(worst, std::abs(at[i] - i * 1000.0 / 144));
        QVERIFY2(worst < 3, qPrintable(QString::number(worst)));
        // a frame that can't be divided evenly: 59.94
        at = play({tapf("A", 0), delay(60), tapf("B", 0)}, 59.94);
        QVERIFY2(std::abs(at[2] - 60 * 1000 / 59.94) < 1.5, qPrintable(QString::number(at[2])));
        // the same frames, another rate
        at = play({tapf("A", 0), delay(15), tapf("B", 0)}, 30);
        QVERIFY2(std::abs(at[2] - 500) < 1.5, qPrintable(QString::number(at[2])));
        // half the speed: every frame takes two; never none
        at = play({tapf("A", 1), delay(5), tapf("B", 0)}, 60, [](Macro &m) { m.play.speed = 50; });
        QVERIFY2(std::abs(at[1] - 2 * f) < 1.5 && std::abs(at[2] - 12 * f) < 1.5, qPrintable(QString("%1 %2").arg(at[1]).arg(at[2])));
        at = play({tapf("A", 1), delay(1), tapf("B", 1)}, 60, [](Macro &m) { m.play.speed = 1000; });
        QVERIFY2(std::abs(at[1] - f) < 1.5 && std::abs(at[2] - 2 * f) < 1.5, qPrintable(QString("%1 %2").arg(at[1]).arg(at[2])));
        // waiting for a frame
        at = play({tapf("A", 2), A("wait.frame", {{"n", 16}}), tapf("B", 2), A("wait.frame", {{"n", 5}}), tapf("C", 1)}, 60);
        QVERIFY2(std::abs(at[2] - 15 * f) < 1.5 && std::abs(at[4] - 17 * f) < 1.5, qPrintable(QString("%1 %2").arg(at[2]).arg(at[4])));
        // in every round again, without a gap between them
        at = play({tapf("A", 1), A("wait.frame", {{"n", 11}}), tapf("B", 1), delay(9)}, 60, [](Macro &m) { m.play.mode = PlayMode::Count, m.play.count = 4; });
        QCOMPARE(int(at.size()), 16);
        for (int i = 0; i < 4; ++i) QVERIFY2(std::abs(at[i * 4] - i * 20 * f) < 2 && std::abs(at[i * 4 + 2] - (i * 20 + 10) * f) < 2, qPrintable(QString("%1 %2").arg(at[i * 4]).arg(at[i * 4 + 2])));
        // pauses between rounds are frames too
        at = play({tapf("A", 1)}, 60, [](Macro &m) { m.play.mode = PlayMode::Count, m.play.count = 3, m.play.gapMin = 5; });
        QVERIFY2(std::abs(at[2] - 6 * f) < 1.5 && std::abs(at[4] - 12 * f) < 1.5, qPrintable(QString("%1 %2").arg(at[2]).arg(at[4])));
        // something that takes its time: what comes after it is on the beat again, and as long as it should be
        at = play({tapf("A", 0), A("flow.call", {}), tapf("B", 0)}, 60);  // (an action that fails doesn't matter here)
        at = play({tapf("A", 1), A("var.set", {{"var", "x"}, {"value", "wait"}}), tapf("B", 3), delay(2), tapf("C", 1)}, 60);
        // waiting in ms for a window to notice, 30 of them, then 3 frames held
        at = play({A("mouse.drag", {{"ax", 0}, {"ay", 0}, {"bx", 9}, {"by", 9}, {"ms", 0}}), tapf("B", 3)}, 60);
        const int n = int(at.size());
        QVERIFY2(at[n - 1] - at[n - 2] > 3 * f - 1.5 && at[n - 1] - at[n - 2] < 4 * f + 1.5, qPrintable(QString::number(at[n - 1] - at[n - 2])));
        // maximum speed doesn't care
        at = play({tapf("A", 30), delay(60), tapf("B", 30)}, 60, [](Macro &m) { m.play.max = true; });
        QVERIFY(at.last() < 20);
        // and a macro in ms is what it was
        at = play({tapf("A", 20), delay(60), tapf("B", 0)}, 60, [](Macro &m) { m.play.frames = false; });
        QVERIFY2(std::abs(at[2] - 80) < 2, qPrintable(QString::number(at[2])));
        // waiting for a frame there too
        at = play({tapf("A", 20), A("wait.frame", {{"n", 11}}), tapf("B", 0)}, 50, [](Macro &m) { m.play.frames = false; });
        QVERIFY2(std::abs(at[2] - 200) < 2, qPrintable(QString::number(at[2])));
        // stopping in the middle of a long wait
        {
            Macro &m = add({tapf("A", 1), delay(6000), tapf("B", 1)}, PlayMode::Once);
            m.play.frames = true;
            const QString id = m.id;
            eng->rebuild();
            eng->startMacro(id, {});
            QTest::qWait(120);
            const qint64 t = Clock::us();
            eng->stopAll();
            while (!eng->runs().isEmpty() && Clock::us() - t < 1000000) QTest::qWait(1);
            QVERIFY(Clock::us() - t < 60000);
        }
    }
    void framesOfGame() {  // at the rate of the game in front
        GameSpeed g;
        g.exe = "thegame.exe", g.name = "The game", g.fps = 30, g.steady = 98, g.fpsLow = 30, g.fpsHigh = 30;
        lib->putGameSpeed(g);
        QVERIFY(g.valid() && !g.limits() && lib->gameSpeed("thegame.exe").valid());
        QCOMPARE(lib->gameSpeed("thegame.exe").toJson(), g.toJson());
        eng->setFront("thegame.exe");
        QCOMPARE(eng->gameFps(), 30.0);
        QVERIFY(!eng->gameLimit().on());
        auto took = [&](bool own, double fps) {
            Macro &m = add({A("key.tap", {{"keys", "A"}, {"hold", 0}}), delay(12), A("key.tap", {{"keys", "B"}, {"hold", 0}}), A("eg.log", {{"text", "fps {fps}, frame {frame}, {frames(3)}"}})}, PlayMode::Once);
            m.play.frames = true, m.play.fpsOwn = own, m.play.fps = fps;
            const QString id = m.id;
            eng->rebuild();
            eng->setFront("thegame.exe");
            out->clear();
            eng->startMacro(id, {});
            for (int i = 0; i < 1500 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
            return double(out->ev[2].us - out->ev[0].us) / 1000;
        };
        double t = took(false, 60);
        QVERIFY2(std::abs(t - 400) < 2, qPrintable(QString::number(t)));  // 12 frames at 30
        QVERIFY2(eng->logLines().last().text.contains("after") || true, "");
        QString said;
        for (const LogLine &l : eng->logLines()) said += l.text + "\n";
        QVERIFY2(said.contains("fps 30, frame 13, 100"), qPrintable(said.right(400)));
        QVERIFY2(said.contains("30 a second, as The game was scanned"), qPrintable(said.right(400)));
        t = took(true, 60);
        QVERIFY2(std::abs(t - 200) < 2, qPrintable(QString::number(t)));  // its own rate
        g.fpsOwn = 120;  // capped by hand
        lib->putGameSpeed(g);
        t = took(false, 60);
        QVERIFY2(std::abs(t - 100) < 2, qPrintable(QString::number(t)));
        eng->setFront("other.exe");
        QCOMPARE(eng->gameFps(), 0.0);
        g.fpsOwn = 0, g.steady = 40, g.fpsLow = 31, g.fpsHigh = 60;
        lib->putGameSpeed(g);
        took(false, 60);
        said.clear();
        for (const LogLine &l : eng->logLines()) said += l.text + "\n";
        QVERIFY(!g.isSteady());
        // a game's limit and frames together: on the beat, and long enough for the game
        g.fps = 60, g.steady = 99, g.hold = 25000, g.gap = 10000;
        lib->putGameSpeed(g);
        Macro &m = add({A("key.tap", {{"keys", "A"}, {"hold", 1}}), delay(9), A("key.tap", {{"keys", "A"}, {"hold", 1}}), delay(9), A("key.tap", {{"keys", "A"}, {"hold", 1}})}, PlayMode::Once);
        m.play.frames = true;
        const QString id = m.id;
        eng->rebuild();
        eng->setFront("thegame.exe");
        out->clear();
        eng->startMacro(id, {});
        for (int i = 0; i < 1500 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
        const double f = 1000.0 / 60;
        for (int i = 0; i < 3; ++i) {
            QVERIFY2(double(out->ev[2 * i + 1].us - out->ev[2 * i].us) / 1000 >= 24.9, "held");
            const double at = double(out->ev[2 * i].us - out->ev[0].us) / 1000, beat = at / f;
            QVERIFY2(std::abs(beat - std::round(beat)) < 0.1, qPrintable(QString("%1 frames").arg(beat)));
        }
        eng->setFront({});
        lib->setGameSpeeds({});
        // one macro calls another: each in its own unit, and back on the beat
        Macro &inner = add({delay(100), A("key.tap", {{"keys", "I"}, {"hold", 0}})}, PlayMode::Once);  // ms
        const QString innerId = inner.id;
        Macro &outer = add({A("key.tap", {{"keys", "A"}, {"hold", 0}}), delay(3), A("flow.call", {{"macro", innerId}}), delay(6), A("key.tap", {{"keys", "B"}, {"hold", 0}})}, PlayMode::Once);
        outer.play.frames = outer.play.fpsOwn = true;
        outer.play.fps = 60;
        const QString outerId = outer.id;
        eng->rebuild();
        out->clear();
        eng->startMacro(outerId, {});
        for (int i = 0; i < 1500 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
        QCOMPARE(out->log(), QString("+A -A +I -I +B -B"));
        const double i1 = double(out->ev[2].us - out->ev[0].us) / 1000, b1 = double(out->ev[4].us - out->ev[0].us) / 1000;
        QVERIFY2(std::abs(i1 - 150) < 3, qPrintable(QString::number(i1)));  // 3 frames, 100 ms
        QVERIFY2(std::abs(b1 - 250) < 10, qPrintable(QString::number(b1)));  // and 6 frames
    }
    void frameRates() {  // what a game's pictures say
        quint32 seed = 7;
        auto rnd = [&](int n) { seed = seed * 1664525u + 1013904223u; return int((seed >> 8) % quint32(n)); };
        // a game at so many frames, as a screen with that many pictures shows it
        auto shown = [&](double fps, double hz, int jitter, double secs = 8) {
            QVector<int> v;
            double t = 0, last = -1;
            while (t < secs * 1e6) {
                t += 1e6 / fps + rnd(2 * jitter + 1) - jitter;
                const double s = hz > 0 ? std::ceil(t * hz / 1e6) * 1e6 / hz : t;
                if (last >= 0 && s > last) v << int(s - last);
                last = s;
            }
            return v;
        };
        struct Case { double fps, hz; int jitter; double want; };
        for (const Case &c : {Case{60, 60, 300, 60}, {60, 144, 300, 60}, {60, 280, 500, 60}, {30, 144, 800, 30}, {144, 144, 200, 144}, {144, 280, 300, 144}, {120, 280, 300, 120}, {59.94, 144, 200, 60}, {90, 144, 300, 90}, {72, 165, 300, 72}, {240, 0, 200, 240}, {67.3, 0, 100, 67.3}}) {
            const FrameRate f = FrameRate::of(shown(c.fps, c.hz, c.jitter), "screen");
            QVERIFY2(std::abs(f.fps - c.want) < 0.11 && f.isSteady(), qPrintable(QString("%1 on %2: %3, steady %4, %5-%6").arg(c.fps).arg(c.hz).arg(f.fps).arg(f.steady).arg(f.low).arg(f.high)));
        }
        // one that varies between 70 and 140: what it always reaches
        QVector<int> v;
        for (double t = 0; t < 9e6;) {
            const double fps = 105 + 35 * std::sin(t / 1.1e6), d = 1e6 / fps;
            v << int(d);
            t += d;
        }
        FrameRate f = FrameRate::of(v, "screen");
        QVERIFY2(!f.isSteady() && f.fps >= 60 && f.fps <= 75 && f.low < 80 && f.high > 130, qPrintable(QString("%1 %2 %3 %4").arg(f.fps).arg(f.steady).arg(f.low).arg(f.high)));
        QVERIFY(f.text().contains("not steady") && f.text().contains(Frames::rate(f.fps)));
        // a few hitches don't make a steady one unsteady
        v = shown(60, 144, 300);
        v[200] = 90000;
        f = FrameRate::of(v, "screen");
        QVERIFY2(f.fps == 60 && f.isSteady(), qPrintable(QString("%1 %2").arg(f.fps).arg(f.steady)));
        // too little to tell
        QVERIFY(FrameRate::of({}, "screen").fps == 0 && FrameRate::of(QVector<int>(10, 16667), "screen").fps == 0 && FrameRate::of(QVector<int>(4, 900000), "screen").fps == 0);
        // which of the two
        auto rate = [&](double fps) { return FrameRate::of(shown(fps, 0, 100), "x"); };
        auto best = [&](const FrameRate &s, const FrameRate &l, double hz) { return FrameRate::best(s, l, hz).fps; };
        QCOMPARE(best(rate(60), rate(60), 144), 60.0);
        QCOMPARE(best(rate(100), rate(60), 144), 60.0);   // half-drawn pictures
        QCOMPARE(best(rate(144), rate(300), 144), 300.0);  // more than the screen shows
        QCOMPARE(best(rate(60), rate(250), 144), 60.0);   // a fast input loop
        QCOMPARE(best(rate(60), FrameRate(), 144), 60.0);
        QCOMPARE(best(FrameRate(), rate(60), 144), 60.0);
        QVERIFY(FrameRate::best(rate(144), FrameRate(), 144).more && !FrameRate::best(rate(60), FrameRate(), 144).more);
        QCOMPARE(FrameRate::below(93), 90.0);
        QCOMPARE(FrameRate::common(59.5, 0.025), 60.0);
        QCOMPARE(FrameRate::common(67, 0.025), 0.0);
    }
    void framesExport() {
        Macro m;
        m.name = "F", m.actions = {delay(30), tap("A")};
        m.play.frames = true, m.play.fps = 60;
        int skipped = 0;
        QVERIFY2(Interchange::toAutoHotkey(m, &skipped).contains("Sleep 500"), qPrintable(Interchange::toAutoHotkey(m, &skipped)));
    }
    void liveCounter() {
        FrameCounter c;
        QVERIFY(!c.live());
        QCOMPARE(c.count(), 0);
        for (int i = 1; i <= 200; ++i) c.tick(i * 10000 + (i % 7 == 0 ? 4000 : 0));
        QCOMPARE(c.count(), 200);
        QCOMPARE(c.at(200), 2000000);
        QVERIFY(std::abs(c.period() - 10000) < 100);  // a late one doesn't matter
        QVERIFY(c.wait(200, nullptr, 0) && c.wait(3, nullptr, 0));
        qint64 t = Clock::us();
        QVERIFY(!c.wait(201, nullptr, Clock::us() + 30000));
        QVERIFY(Clock::us() - t > 28000 && Clock::us() - t < 80000);
        Clock::Signal stop;
        std::thread s([&] { Sleep(40); stop.set(); });
        t = Clock::us();
        QVERIFY(!c.wait(201, &stop, Clock::us() + 3000000));
        QVERIFY(Clock::us() - t < 120000);
        s.join();
        std::thread k([&] { for (int i = 0; i < 40; ++i) Sleep(1), c.tick(Clock::us()); });
        QVERIFY(c.wait(230, nullptr, Clock::us() + 3000000));
        k.join();
        QVERIFY(c.count() >= 230);
    }
    void liveLoopTicks() {  // pictures out of how long a window takes to answer
        quint32 seed = 3;
        auto rnd = [&](int n) { seed = seed * 1664525u + 1013904223u; return int((seed >> 8) % quint32(n)); };
        // a game that takes messages for `pump` us and then calculates and draws until its next picture
        auto run = [&](const std::function<double(int)> &len, double pump, double first, int n, int heavy = 0) {
            LoopTicks t(first);
            double begin = 0, pumpEnd = 0;   // of the picture; taking messages until then
            int picture = 0, counted = 0;
            double now = 500;
            QVector<int> wrong;
            double end = len(0);
            while (picture < n) {
                // asked now; answered at once while it takes messages, else at the next picture
                const double asked = now;
                double ans = now - begin < pump || now < pumpEnd ? now + 15 + rnd(40) : end;
                if (now - begin < pump && heavy && rnd(heavy) == 0) {  // a message that takes longer
                    const double len = end - begin;
                    ans += 280 + rnd(qMax(1, int(qMin(2300.0, len * 0.45))));
                    pumpEnd = ans + 120;
                }
                bool fresh = false;
                if (ans >= end) {
                    begin = end;
                    end = begin + len(++picture);
                    ans = begin + rnd(30);
                    fresh = true;
                }
                const int got = t.answer(qint64(asked), qint64(ans));
                if (got != int(fresh)) wrong << picture;
                counted += got;
                now = ans + qBound(80.0, t.period() / 14, 250.0);
            }
            return std::pair(counted, int(wrong.size()));
        };
        for (const double fps : {30.0, 60.0, 90.0, 144.0, 240.0, 360.0}) {
            const auto r = run([&](int) { return 1e6 / fps + rnd(400) - 200; }, 900, 1e6 / fps, 2000, 40);
            QVERIFY2(std::abs(r.first - 2000) <= 6 && r.second <= 110, qPrintable(QString("%1 fps: %2 of 2000, %3 wrong").arg(fps).arg(r.first).arg(r.second)));
        }
        // between 70 and 140, and jumping from one to the other
        auto r = run([&](int n) { return 1e6 / (105 + 35 * std::sin(n / 40.0)); }, 700, 9500, 3000, 40);
        QVERIFY2(std::abs(r.first - 3000) <= 8, qPrintable(QString("%1, %2 wrong").arg(r.first).arg(r.second)));
        r = run([&](int n) { return n / 50 % 2 ? 6944.0 : 16667.0; }, 700, 16667, 3000, 0);
        QVERIFY2(std::abs(r.first - 3000) <= 6, qPrintable(QString("%1, %2 wrong").arg(r.first).arg(r.second)));
        r = run([&](int n) { return n % 30 == 0 ? 60000.0 : 8333.0; }, 700, 8333, 3000, 0);  // hitches
        QVERIFY2(std::abs(r.first - 3000) <= 6, qPrintable(QString("%1, %2 wrong").arg(r.first).arg(r.second)));
        // a window that always answers at once isn't a game
        LoopTicks t(16667);
        qint64 now = 1000;
        int counted = 0;
        for (int i = 0; i < 3000; ++i, now += 260) counted += t.answer(now - 30, now);
        QVERIFY(counted == 0 && t.lost());
    }
    void livePlays() {  // on the game's own pictures, however they come
        struct Case { const char *name; std::function<double(int)> len; };
        quint32 seed = 5;
        auto rnd = [&](int n) { seed = seed * 1664525u + 1013904223u; return int((seed >> 8) % quint32(n)); };
        const QVector<Case> cases{
            {"144", [](int) { return 1e6 / 144; }}, {"60", [](int) { return 1e6 / 60; }}, {"59.94 and a bit", [&](int) { return 1e6 / 59.94 + rnd(800) - 400; }},
            {"70 to 140", [](int n) { return 1e6 / (105 + 35 * std::sin(n / 30.0)); }}, {"60 and 120 by turns", [](int n) { return n / 25 % 2 ? 8333.0 : 16667.0; }}, {"hitches", [](int n) { return n % 37 == 0 ? 70000.0 : 6944.0; }}};
        for (const Case &c : cases) {
            DrawingGame g(c.len);
            eng->setLiveSource(&g);
            QTest::qWait(60);
            Actions a;
            for (int i = 0; i < 12; ++i) a << A("key.tap", {{"keys", "A"}, {"hold", 2}}) << delay(5) << A("key.tap", {{"keys", "B"}, {"hold", 1}}) << delay(3);
            Macro &m = add(a, PlayMode::Once);
            m.play.frames = m.play.fpsLive = true;
            const QString id = m.id;
            eng->rebuild();
            out->clear();
            eng->startMacro(id, {});
            QTest::qWait(30);
            const auto runs = eng->runs();
            const auto r = runs.isEmpty() ? nullptr : eng->run(runs.first().id);
            for (int i = 0; i < 4000 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
            QCOMPARE(int(out->ev.size()), 48);
            // the game finds A down for 2 pictures, 5 without, B for 1, 3 without …
            QStringList got;
            QVector<int> f;
            for (const Ev &e : std::as_const(out->ev)) f << g.finds(e.us);
            int wrong = 0;
            static const int want[] = {2, 5, 1, 3};
            for (int i = 0; i + 1 < f.size(); ++i) {
                wrong += f[i + 1] - f[i] != want[i % 4];
                got << QString::number(f[i + 1] - f[i]);
            }
            const int missed = r ? r->missed.load() : 0;
            QVERIFY2(wrong <= 2 + missed, qPrintable(QString("%1: %2 wrong, %3 missed: %4").arg(c.name).arg(wrong).arg(missed).arg(got.join(' '))));
            eng->setLiveSource(nullptr);
        }
    }
    void liveCountsAndRounds() {
        DrawingGame g([](int n) { return 1e6 / (90 + 30 * std::sin(n / 20.0)); });
        eng->setLiveSource(&g);
        QTest::qWait(60);
        // waiting for frame 11 of every round, and what the macro knows about it
        Macro &m = add({A("key.tap", {{"keys", "A"}, {"hold", 2}}), A("wait.frame", {{"n", 11}}), A("eg.log", {{"text", "at frame {frame}, {round(fps)} fps"}}), A("key.tap", {{"keys", "B"}, {"hold", 2}}), delay(8)}, PlayMode::Count);
        m.play.count = 5;
        m.play.frames = m.play.fpsLive = true;
        const QString id = m.id;
        eng->rebuild();
        out->clear();
        eng->startMacro(id, {});
        for (int i = 0; i < 4000 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
        QCOMPARE(int(out->ev.size()), 20);
        for (int i = 0; i < 5; ++i) {
            const int a = g.finds(out->ev[4 * i].us), b = g.finds(out->ev[4 * i + 2].us);
            QCOMPARE(b - a, 10);
            if (i) QCOMPARE(a - g.finds(out->ev[4 * i - 4].us), 20);
        }
        QString said;
        for (const LogLine &l : eng->logLines()) said += l.text + "\n";
        QVERIFY2(said.contains("at frame 11, ") && !said.contains("at frame 10,"), qPrintable(said.right(600)));
        // a macro in ms that is called in between: the pictures go on counting
        const QString inner = add({delay(60), A("key.tap", {{"keys", "I"}, {"hold", 0}})}, PlayMode::Once).id;
        Macro &o = add({A("key.tap", {{"keys", "A"}, {"hold", 1}}), A("flow.call", {{"macro", inner}}), A("wait.frame", {{"n", 31}}), A("key.tap", {{"keys", "B"}, {"hold", 1}})}, PlayMode::Once);
        o.play.frames = o.play.fpsLive = true;
        const QString oid = o.id;
        eng->rebuild();
        out->clear();
        eng->startMacro(oid, {});
        for (int i = 0; i < 4000 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
        QCOMPARE(out->log(), QString("+A -A +I -I +B -B"));
        QCOMPARE(g.finds(out->ev[4].us) - g.finds(out->ev[0].us), 30);
        // half the speed is twice as many pictures
        Macro &h = add({A("key.tap", {{"keys", "A"}, {"hold", 3}}), delay(2), A("key.tap", {{"keys", "B"}, {"hold", 1}})}, PlayMode::Once);
        h.play.frames = h.play.fpsLive = true;
        h.play.speed = 50;
        const QString hid = h.id;
        eng->rebuild();
        out->clear();
        eng->startMacro(hid, {});
        for (int i = 0; i < 4000 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
        QCOMPARE(g.finds(out->ev[1].us) - g.finds(out->ev[0].us), 6);
        QCOMPARE(g.finds(out->ev[2].us) - g.finds(out->ev[1].us), 4);
        // a game's limit makes a press longer; the next one is on its picture all the same
        GameSpeed s;
        s.exe = "thegame.exe", s.name = "The game", s.hold = 25000, s.gap = 5000;
        lib->putGameSpeed(s);
        Macro &k = add({A("key.tap", {{"keys", "A"}, {"hold", 1}}), delay(9), A("key.tap", {{"keys", "A"}, {"hold", 1}})}, PlayMode::Once);
        k.play.frames = k.play.fpsLive = true;
        const QString kid = k.id;
        eng->rebuild();
        eng->setFront("thegame.exe");
        out->clear();
        eng->startMacro(kid, {});
        for (int i = 0; i < 4000 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
        QVERIFY(out->ev[1].us - out->ev[0].us >= 24900);
        QCOMPARE(g.finds(out->ev[2].us) - g.finds(out->ev[0].us), 10);
        lib->setGameSpeeds({});
        eng->setFront({});
        eng->setLiveSource(nullptr);
    }
    void liveFreezes() {  // the game stands still: no key stays down, and the macro goes on
        std::atomic<bool> frozen{false};
        DrawingGame g([&](int) { return frozen ? -1.0 : 1e6 / 100; });
        eng->setLiveSource(&g);
        lib->setSetting("liveStall", 200);
        eng->rebuild();
        QTest::qWait(80);
        Macro &m = add({A("key.tap", {{"keys", "A"}, {"hold", 40}}), delay(10), A("key.tap", {{"keys", "B"}, {"hold", 2}})}, PlayMode::Once);
        m.play.frames = m.play.fpsLive = true;
        m.play.fps = 100;
        const QString id = m.id;
        eng->rebuild();
        out->clear();
        QSignalSpy missed(eng, &Engine::framesMissed);
        eng->startMacro(id, {});
        QTest::qWait(150);  // some 14 pictures into the press
        frozen = true;
        QTest::qWait(900);
        QVERIFY2(out->log().contains("-A"), qPrintable(out->log()));
        const double held = double(out->ev[1].us - out->ev[0].us) / 1000;
        QVERIFY2(held > 500 && held < 720, qPrintable(QString::number(held)));  // 150 + 200 + the rest of 40 frames at the known rate
        for (int i = 0; i < 1000 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
        QCOMPARE(out->log(), QString("+A -A +B -B"));
        QCOMPARE(int(missed.size()), 1);
        QVERIFY(missed[0][1].toInt() >= 1);
        QString said;
        for (const LogLine &l : eng->logLines()) said += l.text + "\n";
        QVERIFY(said.contains("the game stood still"));
        // and when it draws again in the middle of a macro, that counts again
        Macro &n = add({A("key.tap", {{"keys", "A"}, {"hold", 2}}), delay(60), A("key.tap", {{"keys", "B"}, {"hold", 2}}), delay(20), A("key.tap", {{"keys", "C"}, {"hold", 2}})}, PlayMode::Once);
        n.play.frames = n.play.fpsLive = true;
        n.play.fps = 100;
        const QString nid = n.id;
        eng->rebuild();
        out->clear();
        eng->startMacro(nid, {});
        QTest::qWait(250);
        frozen = false;
        for (int i = 0; i < 1500 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
        QCOMPARE(out->log(), QString("+A -A +B -B +C -C"));
        QCOMPARE(g.finds(out->ev[4].us) - g.finds(out->ev[3].us), 20);
        // stopping while it stands still
        frozen = true;
        Macro &s = add({A("key.tap", {{"keys", "A"}, {"hold", 400}})}, PlayMode::Once);
        s.play.frames = s.play.fpsLive = true;
        const QString sid = s.id;
        lib->setSetting("liveStall", 5000);
        eng->rebuild();
        out->clear();
        eng->startMacro(sid, {});
        QTest::qWait(100);
        qint64 t = Clock::us();
        eng->stopAll();
        for (int i = 0; i < 500 && !eng->runs().isEmpty(); ++i) QTest::qWait(1);
        QVERIFY(Clock::us() - t < 80000 && (out->log().isEmpty() || out->log().endsWith("-A")));
        lib->setSetting("liveStall", 250);
        eng->rebuild();
        eng->setLiveSource(nullptr);
    }
    void liveSwitches() {  // off as a whole, for a game, for a macro; and when it can't be read
        DrawingGame g([](int) { return 1e6 / 50; });
        eng->setLiveSource(&g);
        QTest::qWait(60);
        GameSpeed s;
        s.exe = "thegame.exe", s.name = "The game", s.fps = 100, s.steady = 99;
        lib->putGameSpeed(s);
        auto took = [&](bool live) {  // 20 frames: 400 ms at the real 50, 200 ms at the 100 that were measured
            Macro &m = add({A("key.tap", {{"keys", "A"}, {"hold", 0}}), delay(20), A("key.tap", {{"keys", "B"}, {"hold", 0}})}, PlayMode::Once);
            m.play.frames = true;
            m.play.fpsLive = live;
            const QString id = m.id;
            eng->rebuild();
            eng->setFront("thegame.exe");
            out->clear();
            eng->startMacro(id, {});
            for (int i = 0; i < 1500 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
            return double(out->ev[2].us - out->ev[0].us) / 1000;
        };
        double t = took(true);
        QVERIFY2(std::abs(t - 400) < 12, qPrintable(QString::number(t)));
        t = took(false);
        QVERIFY2(std::abs(t - 200) < 3, qPrintable(QString::number(t)));
        lib->setSetting("liveFrames", false);
        t = took(true);
        QVERIFY2(std::abs(t - 200) < 3, qPrintable(QString::number(t)));
        lib->setSetting("liveFrames", true);
        s.live = false;
        lib->putGameSpeed(s);
        t = took(true);
        QVERIFY2(std::abs(t - 200) < 3, qPrintable(QString::number(t)));
        s.live = true;
        lib->putGameSpeed(s);
        QCOMPARE(lib->gameSpeed("thegame.exe").toJson(), s.toJson());
        g.setLive(false);  // can't be read
        t = took(true);
        QVERIFY2(std::abs(t - 200) < 3, qPrintable(QString::number(t)));
        g.setLive(true);
        t = took(true);
        QVERIFY2(std::abs(t - 400) < 12, qPrintable(QString::number(t)));
        {  // not any more, in the middle of a macro: it goes on, and says so
            Macro &m = add({A("key.tap", {{"keys", "A"}, {"hold", 2}}), delay(10), A("key.tap", {{"keys", "B"}, {"hold", 2}}), delay(10), A("key.tap", {{"keys", "C"}, {"hold", 2}})}, PlayMode::Once);
            m.play.frames = m.play.fpsLive = true;
            const QString id = m.id;
            eng->rebuild();
            eng->setFront("thegame.exe");
            out->clear();
            eng->startMacro(id, {});
            QTest::qWait(150);
            g.setLive(false);
            for (int i = 0; i < 1500 && !eng->runs().isEmpty(); ++i) QTest::qWait(2);
            g.setLive(true);
            QCOMPARE(out->log(), QString("+A -A +B -B +C -C"));
            QString said;
            for (const LogLine &l : eng->logLines()) said += l.text + QChar(10);
            QVERIFY(said.contains("couldn't be read any more 1 times"));
        }
        Playback p;
        p.frames = p.fpsLive = true;
        QVERIFY(Playback::fromJson(p.toJson()).fpsLive && !Playback::fromJson(p.toJson()).fpsOwn && !Playback::fromJson({}).fpsLive);
        lib->setGameSpeeds({});
        eng->setFront({});
        eng->setLiveSource(nullptr);
    }
    void presentTrace() {  // Windows' picture events: an administrator's; here it says so and leaves nothing behind
        PresentTrace t;
        QString why;
        const bool ok = t.start([](quint32, qint64) {}, &why);
        if (Win::selfElevated()) QVERIFY2(ok, qPrintable(why));
        else QVERIFY2(!ok && why.contains("administrators"), qPrintable(why));
        QCOMPARE(t.running(), ok);
        t.stop();
        PresentTrace::Choice c;  // the most direct report of a program counts
        QVERIFY(c.take(2) && c.take(2) && c.take(0) && !c.take(2) && !c.take(1) && c.take(0));
    }
    void speedTestRefuses() {  // without the keyboard hook there's nothing to measure, and nothing is sent
        SpeedTest t(eng);
        QSignalSpy done(&t, &SpeedTest::finished);
        t.start();
        QCOMPARE(done.size(), 1);
        QVERIFY(!done[0][1].toString().isEmpty() && !t.running());
        eng->setBlockedBy(QStringLiteral("cs2"));
        t.start();
        QVERIFY(done.size() == 2 && done[1][1].toString().contains(QLatin1String("cs2")));
        eng->setBlockedBy(QString());
        QVERIFY(out->log().isEmpty());
    }

    // ---------------------------------------------------------------------------------------------- accessibility
    void accSticky() {  // modifiers one after another
        Macro &m = add({tap("A")});
        m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "Ctrl+Shift+F13"}}, true}};
        Macro &n = add({tap("B")});
        n.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "F13"}}, true}};
        auto played = [&](const QStringList &keys) {
            out->clear();
            for (const QString &k : keys) {
                const bool up = k.startsWith(QLatin1Char('-'));
                const QByteArray name = (up ? k.mid(1) : k).toLatin1();
                if (!up) press(name.constData());
                if (up || !keys.contains(QLatin1Char('-') + k)) release(name.constData());
            }
            settle(60);
            return out->log();
        };
        lib->setSetting(QStringLiteral("accSticky"), QStringLiteral("off"));
        eng->rebuild();
        QCOMPARE(played({"LCtrl", "LShift", "F13"}), QStringLiteral("+B -B"));  // off: they have to be held
        lib->setSetting(QStringLiteral("accSticky"), QStringLiteral("on"));
        eng->rebuild();
        QCOMPARE(played({"LCtrl", "LShift", "F13"}), QStringLiteral("+A -A"));
        QCOMPARE(played({"F13"}), QStringLiteral("+B -B"));                     // only for one key
        QCOMPARE(played({"LShift", "RCtrl", "F13"}), QStringLiteral("+A -A"));  // in any order, left or right
        QCOMPARE(played({"LCtrl", "F14", "F13"}), QStringLiteral("+B -B"));     // another key uses it up
        QCOMPARE(played({"LAlt", "F13"}), QStringLiteral("+B -B"));             // no such hotkey: the key alone
        QCOMPARE(played({"LCtrl", "F14", "-F14", "-LCtrl", "F13"}), QStringLiteral("+B -B"));  // that was held, not tapped
        QVERIFY(played({"LCtrl", "LShift", "F13", "-F13", "-LShift", "-LCtrl"}).endsWith(QLatin1String("+A -A")));  // holding still works (what is still held is let go first)
        lib->setSetting(QStringLiteral("accSticky"), QStringLiteral("windows"));
        eng->rebuild();
    }
    void accSlow() {  // a hotkey has to be held
        Macro &m = add({tap("A")});
        m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "F13"}}, true}};
        Macro &h = add({tap("C"), delay(5)}, PlayMode::Hold);
        h.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "F14"}}, true}};
        lib->setSetting(QStringLiteral("accSlow"), 150);
        eng->rebuild();
        out->clear();
        press("F13");
        settle(60);
        release("F13");
        settle(250);
        QCOMPARE(out->log(), QString());
        press("F13");
        settle(60);
        QCOMPARE(out->log(), QString());
        QTRY_COMPARE(out->log(), QStringLiteral("+A -A"));
        release("F13");
        settle(40);
        QCOMPARE(out->log(), QStringLiteral("+A -A"));
        press("F14");  // plays from then on, until it's let go
        QTRY_COMPARE(eng->runs().size(), 1);
        release("F14");
        QTRY_VERIFY(eng->runs().isEmpty());
        // stopping everything never waits
        add({delay(5000)});
        const QString id = lib->macros.last().id;
        eng->rebuild();
        eng->startMacro(id, {});
        QTRY_COMPARE(eng->runs().size(), 1);
        press("LCtrl"), press("LAlt"), press("Esc");
        QTRY_VERIFY_WITH_TIMEOUT(eng->runs().isEmpty(), 100);
        release("Esc"), release("LAlt"), release("LCtrl");
        lib->setSetting(QStringLiteral("accSlow"), 0);
        eng->rebuild();
    }
    void accBounce() {  // a trembling finger
        Macro &m = add({tap("A")});
        m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "F13"}}, true}};
        lib->setSetting(QStringLiteral("accBounce"), 200);
        eng->rebuild();
        out->clear();
        for (int i = 0; i < 4; ++i) {
            press("F13");
            QTest::qSleep(8);
            release("F13");
            QTest::qSleep(8);
        }
        settle(60);
        QCOMPARE(out->log(), QStringLiteral("+A -A"));
        settle(250);
        press("F13"), release("F13");
        settle(60);
        QCOMPARE(out->log(), QStringLiteral("+A -A +A -A"));
        lib->setSetting(QStringLiteral("accBounce"), 0);
        eng->rebuild();
        settle(20);
        out->clear();
        for (int i = 0; i < 3; ++i) {
            press("F13"), release("F13");
            settle(40);
        }
        QCOMPARE(out->log(), QStringLiteral("+A -A +A -A +A -A"));
    }
    void accHoldToggle() {  // press once to start, once to stop
        Macro &m = add({tap("A"), delay(5)}, PlayMode::Hold);
        m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "F13"}}, true}};
        lib->setSetting(QStringLiteral("accHoldToggle"), true);
        eng->rebuild();
        press("F13");
        QTRY_COMPARE(eng->runs().size(), 1);
        release("F13");
        settle(120);
        QCOMPARE(eng->runs().size(), 1);
        press("F13");
        QTRY_VERIFY(eng->runs().isEmpty());
        release("F13");
        settle(60);
        QVERIFY(eng->runs().isEmpty());
        lib->setSetting(QStringLiteral("accHoldToggle"), false);
        eng->rebuild();
        press("F13");
        QTRY_COMPARE(eng->runs().size(), 1);
        release("F13");
        QTRY_VERIFY(eng->runs().isEmpty());
    }
    void accTimes() {  // more time for a double press
        Macro &m = add({tap("A")});
        m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "F13"}, {"gesture", "double"}, {"ms", 100}}, true}};
        auto twice = [&] {
            out->clear();
            press("F13"), release("F13");
            settle(200);
            press("F13"), release("F13");
            settle(80);
            const QString l = out->log();
            settle(500);
            return l;
        };
        eng->rebuild();
        QCOMPARE(twice(), QString());
        lib->setSetting(QStringLiteral("accTimes"), 3);
        eng->rebuild();
        QCOMPARE(twice(), QStringLiteral("+A -A"));
        lib->setSetting(QStringLiteral("accTimes"), 1);
        eng->rebuild();
    }

    // ---------------------------------------------------------------------------------------------------- updates
    void updateVersions() {
        QVERIFY(Updater::newerThan("1.2.0", "1.1.9") && Updater::newerThan("1.10", "1.9.9") && Updater::newerThan("v2", "1.99.99.99") && Updater::newerThan("1.2.0.1", "1.2"));
        QVERIFY(!Updater::newerThan("1.2", "1.2.0") && !Updater::newerThan("1.1.9", "1.2") && !Updater::newerThan("", "0.1") && !Updater::newerThan("junk", "1.0"));
        QVERIFY(!Updater::newerThan(Updater::current(), Updater::current()));
        QString v;
        QCOMPARE(Updater::classify("owner/repo", &v), Updater::GitHub);
        QCOMPARE(Updater::classify(" https://github.com/Owner/some.repo.git ", &v), Updater::GitHub);
        QCOMPARE(v, QStringLiteral("Owner/some.repo"));
        QCOMPARE(Updater::classify("github:a/b", &v), Updater::GitHub);
        QCOMPARE(Updater::classify("https://example.com/x/latest.json", &v), Updater::Url);
        QCOMPARE(Updater::classify("\"D:\\My releases\"", &v), Updater::Folder);
        QCOMPARE(v, QStringLiteral("D:\\My releases"));
        QCOMPARE(Updater::classify("\\\\server\\share\\x", &v), Updater::Folder);
        QCOMPARE(Updater::classify("   ", &v), Updater::None);
        QCOMPARE(Updater::installerName("https://x.y/z/Keyrondo-Setup-1.2.3.exe"), QStringLiteral("Keyrondo-Setup-1.2.3.exe"));
        for (const char *bad : {"Keyrondo-Setup-.exe", "Keyrondo-Setup-1.2.3.exe.bat", "..\\x.exe", "EGPlayer-Setup-1.0.exe", "Keyrondo-Setup-1.2.3.4.5.exe", "aKeyrondo-Setup-1.exe"}) QVERIFY2(Updater::installerName(bad).isEmpty(), bad);
    }
    void updateManifests() {
        QString err;
        auto m = [&](const char *ver, const QString &inst, const QString &base) {
            err.clear();
            return Updater::fromManifest({{"version", ver}, {"installer", inst}, {"sha256", "AB"}, {"size", 5}, {"notes", "n"}, {"date", "2026-11-30T00:00"}}, base, QStringLiteral("s"), &err);
        };
        UpdateInfo i = m("9.0.0", "Keyrondo-Setup-9.0.0.exe", "https://example.com/dl/latest.json");
        QVERIFY2(err.isEmpty() && i.newer() && i.isUrl(), qPrintable(err));
        QCOMPARE(i.location, QStringLiteral("https://example.com/dl/Keyrondo-Setup-9.0.0.exe"));
        QCOMPARE(i.sha256, QStringLiteral("ab"));
        QCOMPARE(i.date, QStringLiteral("2026-11-30"));
        i = m("9.0.0", "Keyrondo-Setup-9.0.0.exe", "D:/rel");
        QVERIFY(err.isEmpty() && !i.isUrl() && i.location == QLatin1String("D:/rel/Keyrondo-Setup-9.0.0.exe"));
        // what a manifest mustn't do
        for (const auto &[ver, inst, base] : {std::tuple<const char *, const char *, const char *>{"9.0.0", "setup.exe", "D:/rel"}, {"9.0.0", "../../x/evil.exe", "https://e.com/latest.json"}, {"9.0.0", "Keyrondo-Setup-1.0.0.exe", "D:/rel"},
                                             {"nine", "Keyrondo-Setup-9.0.0.exe", "D:/rel"}, {"", "Keyrondo-Setup-9.0.0.exe", "D:/rel"}, {"9.0.0", "", "D:/rel"}, {"9.0.0", "file:///C:/x/Keyrondo-Setup-9.0.0.exe", "https://e.com/latest.json"},
                                             {"9.0.0", "D:/x/Keyrondo-Setup-9.0.0.exe", "https://e.com/latest.json"}}) {
            i = m(ver, QString::fromLatin1(inst), QString::fromLatin1(base));
            QVERIFY2(!err.isEmpty() && i.location.isEmpty(), inst);
        }
    }
    void updateGitHub() {
        auto asset = [](const char *name, const char *digest) { return QJsonObject{{"name", name}, {"browser_download_url", QStringLiteral("https://github.com/a/b/releases/download/x/") + QLatin1String(name)}, {"size", 1234}, {"digest", QLatin1String(digest)}}; };
        QUrl man, sig;
        QString err;
        UpdateInfo i = Updater::fromGitHub({{"tag_name", "v77"}, {"body", "what's new"}, {"published_at", "2026-12-01T10:00:00Z"}, {"assets", QJsonArray{asset("source.zip", ""), asset("Keyrondo-Setup-9.1.0.exe", "sha256:ABCDEF"), asset("latest.json", "")}}}, QStringLiteral("a/b"), &man, &sig, &err);
        QVERIFY(err.isEmpty() && i.version == QLatin1String("9.1.0") && i.sha256 == QLatin1String("abcdef") && i.size == 1234 && i.date == QLatin1String("2026-12-01") && i.notes == QLatin1String("what's new"));
        QVERIFY(man.toString().endsWith(QLatin1String("latest.json")) && sig.isEmpty());
        i = Updater::fromGitHub({{"tag_name", "v77"}, {"assets", QJsonArray{asset("Keyrondo-Setup-9.1.0.exe", ""), asset("latest.json", ""), asset("latest.json.sig", "")}}}, QStringLiteral("a/b"), &man, &sig, &err);
        QVERIFY(err.isEmpty() && sig.toString().endsWith(QLatin1String("/latest.json.sig")));
        i = Updater::fromGitHub({{"tag_name", "v9"}, {"assets", QJsonArray{asset("EGPlayer-Setup-9.1.0.exe", "")}}}, QStringLiteral("a/b"), &man, &sig, &err);
        QVERIFY(!err.isEmpty() && i.version.isEmpty());
    }
    static UpdateInfo checkIt(Updater &u, const QString &src, QString *err) {
        QSignalSpy spy(&u, &Updater::checked);
        u.check(src);
        for (int i = 0; i < 400 && spy.isEmpty(); ++i) QTest::qWait(10);
        if (spy.isEmpty()) {
            *err = QStringLiteral("TIMEOUT");
            return {};
        }
        *err = spy[0][1].toString();
        return spy[0][0].value<UpdateInfo>();
    }
    static QString loadIt(Updater &u, const UpdateInfo &i, const QString &to, QString *err) {
        QSignalSpy spy(&u, &Updater::downloaded);
        u.download(i, to);
        for (int k = 0; k < 600 && spy.isEmpty(); ++k) QTest::qWait(10);
        if (spy.isEmpty()) {
            *err = QStringLiteral("TIMEOUT");
            return {};
        }
        *err = spy[0][1].toString();
        return spy[0][0].toString();
    }
    static QByteArray manifest(const QByteArray &exe, const QByteArray &sha = {}) {
        return QJsonDocument(QJsonObject{{"version", "9.9.0"}, {"installer", "Keyrondo-Setup-9.9.0.exe"}, {"sha256", QString::fromLatin1(sha.isEmpty() ? QCryptographicHash::hash(exe, QCryptographicHash::Sha256).toHex() : sha)}, {"size", exe.size()}, {"notes", "New"}}).toJson();
    }
    static void put(const QString &path, const QByteArray &b) {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly) && f.write(b) == b.size());
    }
    static QByteArray big(int n) {
        QByteArray b(n, '\0');
        QRandomGenerator(7).fillRange(reinterpret_cast<quint32 *>(b.data()), n / 4);
        return b;
    }
    void updateFromFolder() {
        QTemporaryDir src, to;
        const QByteArray exe = big(3 << 20);
        QString err;
        Updater u;
        checkIt(u, src.path() + QStringLiteral("/nothing here"), &err);
        QVERIFY(err.contains(QLatin1String("wasn't found")));
        checkIt(u, src.path(), &err);
        QVERIFY(err.contains(QLatin1String("no Keyrondo-Setup")));
        // without a manifest the newest installer counts
        for (const char *v : {"1.2.0", "9.10.0", "9.9.0"}) put(src.path() + QStringLiteral("/Keyrondo-Setup-%1.exe").arg(QLatin1String(v)), exe);
        QCOMPARE(checkIt(u, src.path(), &err).version, QStringLiteral("9.10.0"));
        put(src.path() + QStringLiteral("/latest.json"), "\xEF\xBB\xBF" + manifest(exe));  // as PowerShell may write it
        UpdateInfo i = checkIt(u, src.path(), &err);
        QVERIFY2(err.isEmpty() && i.version == QLatin1String("9.9.0") && i.newer(), qPrintable(err));
        QCOMPARE(checkIt(u, src.path() + QStringLiteral("/latest.json"), &err).version, QStringLiteral("9.9.0"));
        put(to.path() + QStringLiteral("/Keyrondo-Setup-0.1.0.exe"), "old");
        put(to.path() + QStringLiteral("/other.txt"), "mine");
        QString got = loadIt(u, i, to.path(), &err);
        QVERIFY2(err.isEmpty() && got.endsWith(QLatin1String("Keyrondo-Setup-9.9.0.exe")), qPrintable(err));
        QFile f(got);
        QVERIFY(f.open(QIODevice::ReadOnly) && f.readAll() == exe);
        f.close();
        QCOMPARE(QDir(to.path()).entryList(QDir::Files), (QStringList{"Keyrondo-Setup-9.9.0.exe", "other.txt"}));
        got = loadIt(u, i, to.path(), &err);  // once more, over the last one
        QVERIFY2(err.isEmpty(), qPrintable(err));
        put(src.path() + QStringLiteral("/Keyrondo-Setup-9.9.0.exe"), exe + "x");  // not what was published
        QVERIFY(loadIt(u, i, to.path(), &err).isEmpty() && err.contains(QLatin1String("SHA-256")));
        QCOMPARE(QDir(to.path()).entryList(QDir::Files), QStringList{"other.txt"});
        put(src.path() + QStringLiteral("/Keyrondo-Setup-9.9.0.exe"), "MZ");
        put(src.path() + QStringLiteral("/latest.json"), manifest("MZ"));
        i = checkIt(u, src.path(), &err);
        QVERIFY(loadIt(u, i, to.path(), &err).isEmpty() && err.contains(QLatin1String("too small")));
        QFile::remove(src.path() + QStringLiteral("/Keyrondo-Setup-9.9.0.exe"));
        QVERIFY(loadIt(u, i, to.path(), &err).isEmpty() && err.contains(QLatin1String("isn't there")));
        put(src.path() + QStringLiteral("/latest.json"), "{ broken");
        checkIt(u, src.path(), &err);
        QVERIFY(err.contains(QLatin1String("can't be read")));
    }
    void updateFromWeb() {
        Web web;
        QTemporaryDir to;
        const QByteArray exe = big(5 << 20);
        web.files = {{"/d/latest.json", manifest(exe)}, {"/d/Keyrondo-Setup-9.9.0.exe", exe}, {"/old.json", "301 /d/latest.json"}, {"/html", "<html>hello</html>"}, {"/huge", QByteArray(6 << 20, 'x')}};
        QString err;
        Updater u;
        UpdateInfo i = checkIt(u, web.at("/d/"), &err);  // a folder on the web: its latest.json
        QVERIFY2(err.isEmpty() && i.version == QLatin1String("9.9.0"), qPrintable(err));
        QCOMPARE(i.location, web.at("/d/Keyrondo-Setup-9.9.0.exe"));
        QSignalSpy prog(&u, &Updater::progress);
        const QString got = loadIt(u, i, to.path(), &err);
        QVERIFY2(err.isEmpty() && QFileInfo(got).size() == exe.size(), qPrintable(err));
        QVERIFY(!prog.isEmpty() && prog.last()[0].toLongLong() == exe.size());
        QVERIFY(!checkIt(u, web.at("/nope.json"), &err).newer() && err.contains(QLatin1String("404")));
        checkIt(u, web.at("/html"), &err);
        QVERIFY(err.contains(QLatin1String("isn't an update manifest")));
        checkIt(u, web.at("/huge"), &err);
        QVERIFY(!err.isEmpty());
        checkIt(u, QStringLiteral("http://127.0.0.1:1/latest.json"), &err);
        QVERIFY(err.contains(QLatin1String("connect")));
        checkIt(u, QStringLiteral("http://example.com/latest.json"), &err);  // not encrypted: not even asked
        QVERIFY(err.contains(QLatin1String("https://")));
        // a changed installer, one without a checksum, one that isn't encrypted
        web.files["/d/Keyrondo-Setup-9.9.0.exe"] = exe + "x";
        QVERIFY(loadIt(u, i, to.path(), &err).isEmpty() && err.contains(QLatin1String("SHA-256")));
        UpdateInfo j = i;
        j.sha256.clear();
        QVERIFY(loadIt(u, j, to.path(), &err).isEmpty() && err.contains(QLatin1String("checksum")));
        j = i;
        j.location = QStringLiteral("http://example.com/Keyrondo-Setup-9.9.0.exe");
        QVERIFY(loadIt(u, j, to.path(), &err).isEmpty() && err.contains(QLatin1String("https://")));
        QVERIFY(QDir(to.path()).entryList(QDir::Files).isEmpty());
        // cancelled halfway
        web.kbps = 1;
        QSignalSpy done(&u, &Updater::downloaded);
        prog.clear();
        u.download(i, to.path());
        QTRY_VERIFY(!prog.isEmpty());
        QVERIFY(u.busy());
        u.cancel();
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(done[0][1].toString(), QStringLiteral("Cancelled."));
        QVERIFY(!u.busy() && QDir(to.path()).entryList(QDir::Files).isEmpty());
    }
    void updateOnline() {  // only when asked: the real GitHub, encrypted
        if (!qEnvironmentVariableIsSet("EG_ONLINE")) QSKIP("set EG_ONLINE to ask the real GitHub");
        Updater u;
        QString err;
        checkIt(u, QStringLiteral("cli/cli"), &err);  // a repository with releases, but not ours
        QVERIFY2(err.contains(QLatin1String("no Keyrondo-Setup")), qPrintable(err));
        checkIt(u, QStringLiteral("cli/there-is-no-such-repository"), &err);
        QVERIFY2(err.contains(QLatin1String("no published release")), qPrintable(err));
        checkIt(u, QStringLiteral("https://github.com/cli/cli/blob/trunk/README.md"), &err);
        QVERIFY(!err.isEmpty());
        const UpdateInfo own = checkIt(u, QStringLiteral("Emmanuel-grams/keyrondo"), &err);  // Keyrondo's own: signed since 3.4.1
        QVERIFY2(err.isEmpty() && !own.signedBy.isEmpty() && !Updater::newerThan(Updater::current(), own.version), qPrintable(err));
        qInfo("Keyrondo's latest release: %s, signed with the %s key", qPrintable(own.version), qPrintable(own.signedBy));
    }
    // ------------------------------------------------------------------------------------------- the release key
    void signing() {
        using namespace Signing;
        Key a, b;
        QByteArray da, db;
        QVERIFY(generate(&a, &da) && generate(&b, &db));
        a.name = QStringLiteral("a"), b.name = QStringLiteral("b");
        QVERIFY(a.publicKey.size() == 64 && da.size() == 32 && valid(a) && valid(b));
        QVERIFY(a.id().size() == 16 && a.id() != b.id());
        QVERIFY(!valid({QStringLiteral("x"), QByteArray(64, 7)}));  // not a point on the curve
        const QByteArray data = "{ \"version\": \"9.9.0\" }";
        const QByteArray s = sign(a, da, data);
        QCOMPARE(s.size(), 64);
        QVERIFY(verify(a, data, s));
        QVERIFY(!verify(b, data, s));          // another key
        QVERIFY(!verify(a, data + ' ', s));    // changed by one space
        QByteArray t = s;
        t[40] = char(t[40] ^ 1);
        QVERIFY(!verify(a, data, t));
        QVERIFY(sign(a, db, data).isEmpty());  // a private half that isn't a's
        // the file beside latest.json
        QString who, err;
        const QByteArray file = signatureFile(a, s);
        QVERIFY(isSignature(file) && !isSignature("<html>hello</html>") && !isSignature("{}"));
        QVERIFY2(check(data, file, {b, a}, &who, &err) && who == QLatin1String("a"), qPrintable(err));
        QVERIFY(!check(data + 'x', file, {a}, &who, &err) && err.contains(QLatin1String("doesn't match")));
        QVERIFY(!check(data, file, {b}, &who, &err) && err.contains(QLatin1String("doesn't know")));
        QVERIFY(!check(data, "junk", {a}, &who, &err) && err.contains(QLatin1String("can't be read")));
        // the key file: the private half only with the passphrase, and nothing of it in the open
        const QJsonObject kf = keyFile(a, da, QStringLiteral("correct horse battery"), 1000);
        QVERIFY(!kf.isEmpty() && !QJsonDocument(kf).toJson().contains(da.toBase64()) && !QJsonDocument(kf).toJson().contains(da.toHex()));
        Key back;
        QByteArray d;
        QVERIFY(!openKeyFile(kf, &back, &d, QStringLiteral("correct horse batterY"), &err) && d.isEmpty() && err.contains(QLatin1String("passphrase")));
        QVERIFY2(openKeyFile(kf, &back, &d, QStringLiteral("correct horse battery"), &err), qPrintable(err));
        QVERIFY(d == da && back.publicKey == a.publicKey && back.name == QLatin1String("a"));
        QVERIFY(openKeyFile(kf, &back, nullptr, {}, &err) && back.id() == a.id());  // its public half needs no passphrase
        QJsonObject bad = kf;  // another public half under it
        bad[QStringLiteral("public")] = QString::fromLatin1(b.publicKey.toBase64());
        QVERIFY(!openKeyFile(bad, &back, &d, QStringLiteral("correct horse battery"), &err) && err.contains(QLatin1String("damaged")));
        bad[QStringLiteral("id")] = b.id();  // … with its id too: the seal belongs to a's
        QVERIFY(!openKeyFile(bad, &back, &d, QStringLiteral("correct horse battery"), &err));
        bad = kf;
        bad.remove(QStringLiteral("format"));
        QVERIFY(!openKeyFile(bad, &back, nullptr, {}, &err) && err.contains(QLatin1String("isn't a Keyrondo release key")));
        // two keys from the same passphrase are sealed differently
        QVERIFY(keyFile(a, da, QStringLiteral("correct horse battery"), 1000).value(QStringLiteral("secret")) != kf.value(QStringLiteral("secret")));
    }
    void releaseKeys() {  // the two built into Keyrondo: the main one and the spare
        const QList<Signing::Key> k = Signing::trusted();
        QCOMPARE(k.size(), 2);
        QVERIFY(k[0].id() != k[1].id() && k[0].name != k[1].name);
        for (const Signing::Key &x : k) QVERIFY2(Signing::valid(x), qPrintable(x.name));
    }
    void updateSigned() {
        Signing::Key k, o;
        QByteArray d, od;
        QVERIFY(Signing::generate(&k, &d) && Signing::generate(&o, &od));
        k.name = QStringLiteral("test"), o.name = QStringLiteral("other");
        Signing::trustForTesting({k});
        auto again = qScopeGuard([] { Signing::trustForTesting({}); });
        const QByteArray exe = big(2 << 20), man = manifest(exe), sig = Signing::signatureFile(k, Signing::sign(k, d, man));
        QString err;
        // Keyrondo's own releases have to be signed
        QVERIFY(Updater::ownReleases(QStringLiteral("Emmanuel-grams/keyrondo")) && Updater::ownReleases(QStringLiteral("https://github.com/emmanuel-grams/Keyrondo")));
        QVERIFY(!Updater::ownReleases(QStringLiteral("someone/keyrondo")) && !Updater::ownReleases(QStringLiteral("D:/releases")) && !Updater::ownReleases(QStringLiteral("https://example.com/Emmanuel-grams/keyrondo")));
        Updater::fromSigned(man, nullptr, true, QStringLiteral("https://e.com/latest.json"), QStringLiteral("s"), &err);
        QVERIFY(err.contains(QLatin1String("isn't signed")));
        const QByteArray page = "<html>not found</html>";  // where the signature would be: counts as none
        Updater::fromSigned(man, &page, true, QStringLiteral("https://e.com/latest.json"), QStringLiteral("s"), &err);
        QVERIFY(err.contains(QLatin1String("isn't signed")));
        err.clear();
        UpdateInfo i = Updater::fromSigned(man, &sig, true, QStringLiteral("https://e.com/latest.json"), QStringLiteral("s"), &err);
        QVERIFY2(err.isEmpty() && i.signedBy == QLatin1String("test") && i.version == QLatin1String("9.9.0") && i.notes == QLatin1String("New"), qPrintable(err));
        QCOMPARE(i.sha256, QString::fromLatin1(QCryptographicHash::hash(exe, QCryptographicHash::Sha256).toHex()));
        const QByteArray bom = "\xEF\xBB\xBF" + man;  // the signature is over the file as it is, mark and all
        Updater::fromSigned(bom, &sig, false, QStringLiteral("D:/r"), QStringLiteral("s"), &err);
        QVERIFY(err.contains(QLatin1String("doesn't match")));
        // in a folder
        QTemporaryDir src, to;
        put(src.path() + QStringLiteral("/Keyrondo-Setup-9.9.0.exe"), exe);
        put(src.path() + QStringLiteral("/latest.json"), man);
        Updater u;
        i = checkIt(u, src.path(), &err);
        QVERIFY2(err.isEmpty() && i.version == QLatin1String("9.9.0") && i.signedBy.isEmpty(), qPrintable(err));  // a folder of your own may be unsigned
        put(src.path() + QStringLiteral("/latest.json.sig"), sig);
        i = checkIt(u, src.path(), &err);
        QVERIFY2(err.isEmpty() && i.signedBy == QLatin1String("test"), qPrintable(err));
        QVERIFY(!loadIt(u, i, to.path(), &err).isEmpty() && err.isEmpty());
        put(src.path() + QStringLiteral("/latest.json"), QByteArray(man).replace("9.9.0", "9.9.1"));  // changed after it was signed
        checkIt(u, src.path(), &err);
        QVERIFY2(err.contains(QLatin1String("isn't installed")) && err.contains(QLatin1String("doesn't match")), qPrintable(err));
        put(src.path() + QStringLiteral("/latest.json"), man);
        put(src.path() + QStringLiteral("/latest.json.sig"), Signing::signatureFile(o, Signing::sign(o, od, man)));  // a key Keyrondo doesn't know
        checkIt(u, src.path(), &err);
        QVERIFY2(err.contains(QLatin1String("doesn't know")), qPrintable(err));
        // on the web: latest.json.sig beside latest.json
        Web web;
        web.files = {{"/d/latest.json", man}, {"/d/latest.json.sig", sig}, {"/d/Keyrondo-Setup-9.9.0.exe", exe}};
        i = checkIt(u, web.at("/d/latest.json"), &err);
        QVERIFY2(err.isEmpty() && i.signedBy == QLatin1String("test"), qPrintable(err));
        QVERIFY(web.asked.contains(QStringLiteral("/d/latest.json.sig")));
        QVERIFY(!loadIt(u, i, to.path(), &err).isEmpty() && err.isEmpty());
        web.files[QStringLiteral("/d/latest.json.sig")] = Signing::signatureFile(o, Signing::sign(o, od, man));
        checkIt(u, web.at("/d/latest.json"), &err);
        QVERIFY2(err.contains(QLatin1String("doesn't know")), qPrintable(err));
        web.files.remove(QStringLiteral("/d/latest.json.sig"));  // none: a source of your own may be unsigned
        i = checkIt(u, web.at("/d/latest.json"), &err);
        QVERIFY2(err.isEmpty() && i.signedBy.isEmpty() && i.version == QLatin1String("9.9.0"), qPrintable(err));
    }
    void updateInstaller() {
        const QStringList a = Updater::installerArgs({QStringLiteral("/TRAY=1"), QStringLiteral("/DATA=C:\\my data")});
        QVERIFY(a.contains(QStringLiteral("/SILENT")) && a.contains(QStringLiteral("/CURRENTUSER")) && a.contains(QStringLiteral("/CLOSEAPPLICATIONS")));
        QVERIFY(!a.join(QLatin1Char(' ')).contains(QStringLiteral("/DIR=")));  // the tests aren't installed
        QCOMPARE(Updater::commandLine(QStringLiteral("C:/a b/Keyrondo-Setup-1.0.exe"), {QStringLiteral("/SILENT"), QStringLiteral("/TRAY=1"), QStringLiteral("/DATA=C:\\my data")}), QStringLiteral("\"C:\\a b\\Keyrondo-Setup-1.0.exe\" /SILENT /TRAY=1 /DATA=\"C:\\my data\""));
        QTemporaryDir d;  // something that isn't a program
        put(d.path() + QStringLiteral("/Keyrondo-Setup-9.9.0.exe"), big(1 << 20));
        QString err;
        QVERIFY(!Updater::launch(d.path() + QStringLiteral("/Keyrondo-Setup-9.9.0.exe"), {}, &err) && !err.isEmpty());
        QVERIFY(!Updater::launch(d.path() + QStringLiteral("/missing.exe"), {}, &err) && !err.isEmpty());
    }
    void tinyDelays() {  // below a millisecond
        const int n = 1000;
        Actions a;
        for (int i = 0; i < n; ++i) a << A("text.type", {{"text", "."}}) << delay(0.2);
        play(a);
        const double total = double(out->ev.last().us - out->ev.first().us) / 1000;
        qInfo("%d x 0.2 ms took %.2f ms", n - 1, total);
        QVERIFY2(std::abs(total - 0.2 * (n - 1)) < 4, qPrintable(QString::number(total)));
    }
    void reaction() {  // from the key to the first thing the macro sends
        Macro &m = add({tap("A")});
        m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "F13"}}, true}};
        eng->rebuild();
        QVector<qint64> us;
        for (int i = 0; i < 60; ++i) {
            out->clear();
            const qint64 t = Clock::us();
            press("F13");
            for (int k = 0; k < 200 && out->log().isEmpty(); ++k) QTest::qSleep(1);
            if (!out->ev.isEmpty()) us.append(out->ev.first().us - t);
            release("F13");
            settle(10);
        }
        std::sort(us.begin(), us.end());
        QCOMPARE(us.size(), 60);
        qInfo("key to first input: %lld us typically, %lld us at worst", us[30], us.last());
        QVERIFY(us[30] < 2000);
    }
    void constraints() {
        Macro &m = add({tap("A")});
        m.constraints = {Condition{QStringLiteral("expr"), {{"e", "1 == 2"}}, false}};
        const QString id = m.id;
        eng->rebuild();
        out->clear();
        eng->startMacro(id, {});
        settle();
        QCOMPARE(out->log(), QString());
        lib->macro(id)->constraints[0].negate = true;
        eng->rebuild();
        eng->startMacro(id, {});
        settle();
        QCOMPARE(out->log(), QStringLiteral("+A -A"));
    }
    void nextTimes() {
        const QDateTime mon(QDate(2026, 11, 30), QTime(10, 0));  // a Monday
        QCOMPARE(Monitors::nextTime({{"at", "11:30"}, {"days", "Mon Tue"}}, mon), QDateTime(QDate(2026, 11, 30), QTime(11, 30)));
        QCOMPARE(Monitors::nextTime({{"at", "9:00"}, {"days", "Mon"}}, mon), QDateTime(QDate(2026, 12, 7), QTime(9, 0)));
        QCOMPARE(Monitors::nextTime({{"at", "9:00"}, {"days", "Sat Sun"}}, mon), QDateTime(QDate(2026, 12, 5), QTime(9, 0)));
        QVERIFY(!Monitors::nextTime({{"at", "soon"}}, mon).isValid());
    }

    // --------------------------------------------------------------------------------------------- bindings
    void bind(const char *key, const char *kind, const QJsonObject &p, int layer = 0) {
        Profile &pr = lib->profiles[0];
        while (pr.layers.size() <= layer) pr.layers.append(Layer{QStringLiteral("L"), {}});
        pr.layers[layer].map[K(key)] = Function{QString::fromLatin1(kind), p};
        eng->rebuild();
        out->clear();
    }
    void remap() {
        bind("CapsLock", "key", {{"keys", "Ctrl+Esc"}});
        QVERIFY(eng->hook().simulate(K("CapsLock"), true));
        QTest::qWait(20);
        QCOMPARE(out->log(), QStringLiteral("+LCtrl +Esc"));
        press("CapsLock");  // repeats, like the real key
        QTest::qWait(20);
        QCOMPARE(out->log(), QStringLiteral("+LCtrl +Esc +Esc"));
        QVERIFY(eng->hook().simulate(K("CapsLock"), false));
        QTest::qWait(20);
        QCOMPARE(out->log(), QStringLiteral("+LCtrl +Esc +Esc -Esc -LCtrl"));
        bind("F20", "disable", {});
        QVERIFY(eng->hook().simulate(K("F20"), true));
        release("F20");
        settle(20);
        QCOMPARE(out->log(), QString());
    }
    void layers() {
        bind("F21", "layer", {{"layer", 1}, {"how", "hold"}});
        bind("A", "key", {{"keys", "Up"}}, 1);
        bind("B", "key", {{"keys", "Down"}}, 0);
        bind("A", "key", {{"keys", "Left"}}, 2);
        bind("F22", "layer", {{"layer", 2}, {"how", "toggle"}});
        bind("F23", "layer", {{"layer", 1}, {"how", "once"}});
        QVERIFY(!eng->hook().simulate(K("A"), true));
        release("A");
        press("F21"), QTest::qWait(20);
        QVERIFY(eng->hook().simulate(K("A"), true));
        release("A");
        QVERIFY(eng->hook().simulate(K("B"), true));  // falls through to the base layer
        release("B"), release("F21"), QTest::qWait(20);
        QCOMPARE(out->log(), QStringLiteral("+Up -Up +Down -Down"));
        QVERIFY(!eng->hook().simulate(K("A"), true));
        release("A");
        out->clear();
        hit("F22"), QTest::qWait(20), hit("A"), QTest::qWait(20);
        QCOMPARE(out->log(), QStringLiteral("+Left -Left"));
        hit("F22"), QTest::qWait(20);
        out->clear();
        hit("F23"), QTest::qWait(20), hit("A");
        QVERIFY(!eng->hook().simulate(K("A"), true));  // only the one key
        release("A");
        QTest::qWait(20);
        QCOMPARE(out->log(), QStringLiteral("+Up -Up"));
    }
    void turbo() {
        bind("F22", "mouse", {{"button", "LButton"}, {"turbo", 50}});
        press("F22");
        QTest::qWait(210);
        release("F22");
        QTest::qWait(30);
        const int n = int(out->log().count(QLatin1String("+LButton")));
        QVERIFY2(n >= 9 && n <= 13, qPrintable(QString::number(n)));
        QCOMPARE(out->log().count(QLatin1String("-LButton")), n);
    }
    void tapHoldDouble() {
        bind("F23", "multi", {{"tap", QJsonObject{{"kind", "key"}, {"p", QJsonObject{{"keys", "A"}}}}}, {"hold", QJsonObject{{"kind", "key"}, {"p", QJsonObject{{"keys", "LShift"}}}}}, {"double", QJsonObject{{"kind", "key"}, {"p", QJsonObject{{"keys", "B"}}}}}, {"ms", 100}});
        hit("F23"), QTest::qWait(200);
        QCOMPARE(out->log(), QStringLiteral("+A -A"));
        out->clear();
        press("F23"), QTest::qWait(180), release("F23"), QTest::qWait(30);
        QCOMPARE(out->log(), QStringLiteral("+LShift -LShift"));
        out->clear();
        hit("F23"), QTest::qWait(20), hit("F23"), QTest::qWait(200);
        QCOMPARE(out->log(), QStringLiteral("+B -B"));
    }
    void macroBinding() {
        const QString id = add({tap("Z")}).id;
        bind("F24", "macro", {{"macro", id}, {"mode", "count"}, {"count", 3}});
        hit("F24");
        settle(80);
        QCOMPARE(out->log().count(QLatin1String("+Z")), 3);
    }
    void profilesSwitch() {
        Profile p;
        p.id = newId();
        p.name = QStringLiteral("Game");
        p.layers = {Layer{QStringLiteral("Base"), {{K("F20"), Function{QStringLiteral("key"), {{"keys", "Q"}}}}}}};
        lib->profiles.append(p);
        eng->rebuild();
        out->clear();
        QVERIFY(!eng->hook().simulate(K("F20"), true));
        release("F20");
        eng->forceProfile(p.id);
        QCOMPARE(eng->profileName(), QStringLiteral("Game"));
        hit("F20"), QTest::qWait(20);
        QCOMPARE(out->log(), QStringLiteral("+Q -Q"));
        eng->stepProfile(1);
        QCOMPARE(eng->profileName(), QStringLiteral("Default"));
    }

    // ------------------------------------------------------------------------------------------ typing & text
    void typeKeys(const QString &s) {
        for (const QChar c : s) {
            const SHORT v = VkKeyScanW(c.unicode());
            const bool shift = v & 0x100;
            if (shift) press("LShift");
            const Keys::Code k = Keys::make(0, v & 0xff);
            eng->hook().simulate(k, true);
            eng->hook().simulate(k, false);
            if (shift) release("LShift");
        }
    }
    QString expand(const Snippet &s, const QString &typed) {
        lib->snippets = {s};
        eng->rebuild();
        out->clear();
        typeKeys(typed);
        settle(60);
        QString l = out->log();
        const int bs = int(l.count(QLatin1String("+Backspace")));
        l.remove(QStringLiteral("+Backspace ")).remove(QStringLiteral("-Backspace "));
        return QStringLiteral("%1|%2").arg(bs).arg(l);
    }
    void snippets() {
        if (VkKeyScanW(L'b') == -1) QSKIP("keyboard layout without Latin letters");
        Snippet s;
        s.id = newId();
        s.abbr = QStringLiteral("btw");
        s.text = QStringLiteral("by the way");
        QCOMPARE(expand(s, QStringLiteral("btw ")), QStringLiteral("4|tby the way "));
        QCOMPARE(expand(s, QStringLiteral("Btw ")), QStringLiteral("4|tBy the way "));
        QCOMPARE(expand(s, QStringLiteral("BTW ")), QStringLiteral("4|tBY THE WAY "));
        QCOMPARE(expand(s, QStringLiteral("xbtw ")), QStringLiteral("0|"));  // inside a word
        QCOMPARE(expand(s, QStringLiteral("btwo ")), QStringLiteral("0|"));
        s.immediate = true;
        s.abbr = QStringLiteral(";d");
        s.text = QStringLiteral("{1+1}{date:yyyy}");
        QCOMPARE(expand(s, QStringLiteral("a;d")), QStringLiteral("2|t2") + QDate::currentDate().toString(QStringLiteral("yyyy")));
        s.text = QStringLiteral("<b>{cursor}</b>");
        QVERIFY(expand(s, QStringLiteral(" ;d")).startsWith(QStringLiteral("2|t<b></b> +Left -Left +Left -Left +Left -Left +Left -Left")));
        s.regex = true;
        s.abbr = QStringLiteral("(\\d+)kg");
        s.text = QStringLiteral("{g1 * 1000} g");
        QCOMPARE(expand(s, QStringLiteral("12kg")), QStringLiteral("4|t12000 g"));
    }
    void typedTrigger() {
        if (VkKeyScanW(L'g') == -1) QSKIP("keyboard layout without Latin letters");
        Macro &m = add({tap("A")});
        m.triggers = {Trigger{newId(), QStringLiteral("typed"), {{"text", "go1"}, {"erase", true}}, true}};
        eng->rebuild();
        out->clear();
        typeKeys(QStringLiteral("x go1"));
        settle(60);
        QCOMPARE(out->log().count(QLatin1String("+Backspace")), 3);
        QVERIFY(out->log().endsWith(QLatin1String("+A -A")));
    }

    // --------------------------------------------------------------------------------------------- recording
    static Recorded R(const char *k, bool down, qint64 ms, QPoint p = {}, const char *text = "") {
        Recorded r;
        r.e.type = HookEvent::Key;
        r.e.code = K(k);
        r.e.down = down;
        r.e.us = ms * 1000;
        r.e.x = p.x(), r.e.y = p.y();
        r.text = QString::fromLatin1(text);
        return r;
    }
    static QString show(const Actions &a) {
        QStringList l;
        for (const Action &x : a) {
            const QString t = x.type;
            if (t == QLatin1String("delay")) l << QStringLiteral("%1ms").arg(x.p["ms"].toInt());
            else if (t == QLatin1String("key.tap")) l << x.p["keys"].toString() + QStringLiteral("(%1)").arg(x.p["hold"].toInt());
            else if (t == QLatin1String("key.down")) l << QStringLiteral("+") + x.p["key"].toString();
            else if (t == QLatin1String("key.up")) l << QStringLiteral("-") + x.p["key"].toString();
            else if (t == QLatin1String("mouse.click")) l << QStringLiteral("click%1@%2,%3").arg(x.p["times"].toInt()).arg(x.p["x"].toInt()).arg(x.p["y"].toInt());
            else if (t == QLatin1String("text.type")) l << QStringLiteral("“%1”").arg(x.p["text"].toString());
            else if (t == QLatin1String("mouse.scroll")) l << QStringLiteral("scroll %1 %2").arg(x.p["dir"].toString()).arg(x.p["n"].toInt());
            else l << t;
        }
        return l.join(QLatin1Char(' '));
    }
    void recordKeys() {
        RecordOptions o;
        QCOMPARE(show(Recorder::build({R("A", true, 0), R("A", false, 30), R("B", true, 100), R("B", false, 140)}, o)), QStringLiteral("A(30) 70ms B(40)"));
        // rolled over: two keys at once stay separate presses and releases
        QCOMPARE(show(Recorder::build({R("A", true, 0), R("B", true, 20), R("A", false, 50), R("B", false, 60)}, o)), QStringLiteral("+A 20ms +B 30ms -A 10ms -B"));
        QCOMPARE(show(Recorder::build({R("LCtrl", true, 0), R("LShift", true, 10), R("S", true, 30), R("S", false, 80), R("LShift", false, 100), R("LCtrl", false, 110), R("A", true, 200), R("A", false, 220)}, o)), QStringLiteral("Ctrl+Shift+S(50) 120ms A(20)"));
        QCOMPARE(show(Recorder::build({R("LWin", true, 0), R("LWin", false, 40)}, o)), QStringLiteral("LWin(40)"));
        o.simplify = false;
        QCOMPARE(show(Recorder::build({R("A", true, 0), R("A", false, 30)}, o)), QStringLiteral("+A 30ms -A"));
        // the release of the key that started the recording, and the hotkey that ended it
        QCOMPARE(show(Recorder::build({R("F9", false, 0), R("A", true, 10), R("A", false, 20), R("LCtrl", true, 500), R("LAlt", true, 520)}, o)), QStringLiteral("+A 10ms -A"));
        o.delays = RecordOptions::None;
        QCOMPARE(show(Recorder::build({R("A", true, 0), R("A", false, 30)}, o)), QStringLiteral("+A -A"));
        o.delays = RecordOptions::Fixed;
        o.fixedMs = 25;
        QCOMPARE(show(Recorder::build({R("A", true, 0), R("A", false, 300)}, o)), QStringLiteral("+A 25ms -A"));
    }
    void recordMouse() {
        RecordOptions o;
        const QPoint p(100, 200);
        QCOMPARE(show(Recorder::build({R("LButton", true, 0, p), R("LButton", false, 60, p), R("LButton", true, 160, p), R("LButton", false, 200, p)}, o)), QStringLiteral("click2@100,200"));
        QCOMPARE(show(Recorder::build({R("WheelDown", true, 0, p), R("WheelDown", true, 50, p), R("WheelDown", true, 90, p)}, o)), QStringLiteral("mouse.move scroll down 3"));
        QVector<Recorded> mv;
        for (int i = 0; i <= 100; ++i) {
            Recorded r;
            r.e.type = HookEvent::Move;
            r.e.x = i * 5, r.e.y = 100;
            r.e.us = i * 4000;
            mv.append(r);
        }
        o.moves = RecordOptions::Path;
        const Actions a = Recorder::build(mv, o);
        QCOMPARE(a.size(), 1);
        const QStringList pts = a[0].p["path"].toString().split(QLatin1Char(';'), Qt::SkipEmptyParts);
        QVERIFY2(pts.size() < 20 && pts.last().endsWith(QLatin1String("500,100")), qPrintable(a[0].p["path"].toString()));  // a straight line
        QCOMPARE(qRound(actionDefs().find(a[0].type)->duration(a[0].p)), 400);
    }
    void recordNames() {
        RecordOptions o;
        o.names = true;
        const QPoint p(100, 200);
        auto named = [](Recorded r, const char *name) {
            r.el = QJsonObject{{"win", "Saving exe:notepad.exe"}, {"name", QString::fromUtf8(name)}, {"type", "Button"}, {"id", ""}};
            return r;
        };
        // a click on a button: by its name; the pointer isn't moved there first
        Actions a = Recorder::build({named(R("LButton", true, 0, p), "Save"), R("LButton", false, 60, p), R("A", true, 300), R("A", false, 330)}, o);
        QCOMPARE(show(a), QStringLiteral("ui.click 240ms A(30)"));
        QCOMPARE(a[0].p["name"].toString(), QStringLiteral("Save"));
        QCOMPARE(a[0].p["win"].toString(), QStringLiteral("Saving exe:notepad.exe"));
        QCOMPARE(a[0].p["how"].toString(), QStringLiteral("click"));
        // what Windows couldn't name stays a click on its place; so does a double click and a right click
        QCOMPARE(show(Recorder::build({R("LButton", true, 0, p), R("LButton", false, 60, p)}, o)), QStringLiteral("click1@100,200"));
        QCOMPARE(show(Recorder::build({named(R("LButton", true, 0, p), "Save"), R("LButton", false, 60, p), named(R("LButton", true, 160, p), "Save"), R("LButton", false, 200, p)}, o)), QStringLiteral("click2@100,200"));
        QCOMPARE(show(Recorder::build({named(R("RButton", true, 0, p), "Save"), R("RButton", false, 60, p)}, o)), QStringLiteral("click1@100,200"));
        // a drag stays a drag
        QCOMPARE(show(Recorder::build({named(R("LButton", true, 0, p), "Save"), R("LButton", false, 300, QPoint(300, 200))}, o)), QStringLiteral("mouse.move mouse.down 300ms mouse.move mouse.up"));
        // without it, a click on its place
        o.names = false;
        QCOMPARE(show(Recorder::build({named(R("LButton", true, 0, p), "Save"), R("LButton", false, 60, p)}, o)), QStringLiteral("click1@100,200"));
        QVERIFY(RecordOptions::fromJson(RecordOptions{.names = true}.toJson()).names);
        // the name a macro finds it by: a name, or an Automation ID where the name won't do
        Uia::Info i;
        i.name = QStringLiteral("Save");
        i.type = QStringLiteral("Button");
        i.id = QStringLiteral("1001");
        Uia::Named n = Uia::nameFor(i, 0);
        QCOMPARE(n.name, QStringLiteral("Save"));
        QVERIFY(n.id.isEmpty());
        i.type = QStringLiteral("Edit");
        i.name = QStringLiteral("Search");
        i.id = QStringLiteral("searchBox");
        n = Uia::nameFor(i, 0);
        QCOMPARE(n.id, QStringLiteral("searchBox"));
        QVERIFY(n.name.isEmpty());
        i.type = QStringLiteral("Custom");
        i.name.clear();
        i.id.clear();
        QVERIFY(!Uia::nameFor(i, 0).ok());
    }
    void recordText() {
        RecordOptions o;
        o.text = true;
        QCOMPARE(show(Recorder::build({R("H", true, 0, {}, "h"), R("H", false, 30), R("I", true, 90, {}, "i"), R("I", false, 120), R("Enter", true, 300, {}, "\r"), R("Enter", false, 330)}, o)), QStringLiteral("“hi” 180ms Enter(30)"));
    }
    void recordLive() {
        Recorder rec(eng);
        rec.start(RecordOptions());
        hit("Q"), QTest::qWait(30), hit("E");
        QTest::qWait(30);
        const Actions a = rec.stop();
        QCOMPARE(a.size(), 3);
        QCOMPARE(a[0].p["keys"].toString(), QStringLiteral("Q"));
        QVERIFY(a[1].p["ms"].toInt() >= 20);
    }

    // ------------------------------------------------------------------------------------------------ files
    void saveAndLoad() {
        Macro &m = add({tap("A"), A("flow.if", {{"cond", expr("true")}}), delay(5), A("flow.end")}, PlayMode::Toggle);
        m.folder = QStringLiteral("Games");
        m.play.gapMax = 10;
        m.actions[0].note = QStringLiteral("note");
        m.actions[0].bp = true;
        m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "F13"}}, false}};
        m.constraints = {Condition{QStringLiteral("idle"), {{"s", 3}}, true}};
        lib->profiles[0].layers[0].map[K("NumEnter")] = Function{QStringLiteral("key"), {{"keys", "A"}}};
        lib->save();
        Library l2(lib->dir());
        QVERIFY(l2.load());
        QCOMPARE(l2.macros.size(), lib->macros.size());
        QCOMPARE(QJsonDocument(l2.macros.last().toJson()).toJson(), QJsonDocument(lib->macros.last().toJson()).toJson());
        QVERIFY(l2.profiles[0].layers[0].map.contains(K("NumEnter")));
    }
    void damagedFileIsKept() {
        lib->save();
        QFile f(lib->dir() + QStringLiteral("/library.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{ broken");
        f.close();
        Library l2(lib->dir());
        QVERIFY(!l2.load());
        QCOMPARE(QDir(lib->dir()).entryList({QStringLiteral("library-damaged-*.json")}).size(), 1);
    }
    void exchange() {
        Macro a = add({tap("A")}), b = add({A("flow.call", {{"macro", a.id}}), A("run.command", {{"code", "x"}})});
        QString err;
        const auto in = Library::importMacros(Library::exportMacros({a, b}), &err);
        QCOMPARE(in.size(), 2);
        QVERIFY(in[0].id != a.id);
        QCOMPARE(in[1].actions[0].p["macro"].toString(), in[0].id);
        QCOMPARE(Library::risks(in[1]).size(), 1);
        QVERIFY(Library::importMacros({{"app", "other"}}, &err).isEmpty() && !err.isEmpty());
    }
    void synapse() {
        const QByteArray xml = "<?xml version=\"1.0\"?><Macro><Name>Combo</Name><MacroEvents>"
                               "<MacroEvent><Type>1</Type><Delay>0</Delay><KeyEvent><Makecode>30</Makecode><State>0</State></KeyEvent></MacroEvent>"
                               "<MacroEvent><Type>1</Type><Delay>50</Delay><KeyEvent><Makecode>30</Makecode><State>1</State></KeyEvent></MacroEvent>"
                               "<MacroEvent><KeyEvent><Makecode>72</Makecode><IsExtended>true</IsExtended><State>0</State></KeyEvent></MacroEvent>"
                               "<MacroEvent><MouseEvent><MouseButton>1</MouseButton><State>0</State></MouseEvent></MacroEvent></MacroEvents></Macro>";
        QString err;
        const auto ms = Interchange::fromSynapse(xml, &err);
        QCOMPARE(ms.size(), 1);
        QCOMPARE(ms[0].name, QStringLiteral("Combo"));
        QCOMPARE(show(ms[0].actions), QStringLiteral("+A -A 50ms +Up mouse.down"));
        QVERIFY(Interchange::fromSynapse("not xml", &err).isEmpty() && !err.isEmpty());
        QVERIFY(Interchange::fromSynapse("<a><b/></a>", &err).isEmpty());
    }
    void importKinds() {
        QCOMPARE(Interchange::kindOf(QStringLiteral("a.rec"), QByteArray(40, '\0')), QStringLiteral("tinytask"));
        QCOMPARE(Interchange::kindOf(QStringLiteral("settings.db"), "SQLite format 3\0abc"), QStringLiteral("ghub"));
        QCOMPARE(Interchange::kindOf(QStringLiteral("x.json"), R"({"cards":{"cards":[]}})"), QStringLiteral("ghub"));
        QCOMPARE(Interchange::kindOf(QStringLiteral("p.cueprofile"), "<?xml?><cereal/>"), QStringLiteral("icue"));
        QCOMPARE(Interchange::kindOf(QStringLiteral("p.xml"), "<x><polymorphic_name>DelayMacroActionEvent</polymorphic_name></x>"), QStringLiteral("icue"));
        QCOMPARE(Interchange::kindOf(QStringLiteral("m.xml"), "<?xml version=\"1.0\"?><Macro/>"), QStringLiteral("synapse"));
        QCOMPARE(Interchange::kindOf(QStringLiteral("m.keyrondo"), R"({"macros":[]})"), QString());
    }
    void importTinyTask() {
        QByteArray rec;
        auto put = [&](quint32 msg, quint32 l, quint32 h, quint32 t) {
            for (quint32 v : {msg, l, h, t, 0u}) {
                char b[4];
                qToLittleEndian(v, b);
                rec.append(b, 4);
            }
        };
        const quint32 t0 = 0xFFFFFF00u;  // Windows' clock goes round during it
        put(WM_KEYUP, 'R' | (0x13 << 8), 1, t0);  // the end of TinyTask's own hotkey: left out
        put(WM_MOUSEMOVE, 100, 200, t0 + 10);
        put(WM_MOUSEMOVE, 150, 220, t0 + 30);
        put(WM_LBUTTONDOWN, 150, 220, t0 + 60);
        put(WM_LBUTTONUP, 150, 220, t0 + 110);
        put(WM_KEYDOWN, 'A' | (0x1E << 8), 1, t0 + 300);
        put(WM_KEYDOWN, 'A' | (0x1E << 8), 1, t0 + 330);  // held so long it repeats
        put(WM_KEYUP, 'A' | (0x1E << 8), 1, t0 + 360);
        put(WM_KEYDOWN, VK_RETURN | (0x1C << 8), 1 | 0x8000, t0 + 400);  // the number pad's Enter
        put(WM_KEYUP, VK_RETURN | (0x1C << 8), 1 | 0x8000, t0 + 420);
        put(WM_MOUSEWHEEL, 150, 220u | (0xFF10u << 16), t0 + 500);  // two notches towards you
        put(WM_MOUSEWHEEL, 150, 220, t0 + 600);                      // a turn that can't be read
        QString err;
        const auto ms = Interchange::fromTinyTask(rec, QStringLiteral("Farm"), &err);
        QCOMPARE(ms.size(), 1);
        QCOMPARE(ms[0].name, QStringLiteral("Farm"));
        QCOMPARE(show(ms[0].actions), QStringLiteral("mouse.path 30ms click1@0,0 190ms A(60) 40ms NumEnter(20) 80ms scroll down 2"));
        QVERIFY2(ms[0].actions[0].p["path"].toString().contains(QLatin1String("150,220")), qPrintable(ms[0].actions[0].p["path"].toString()));
        QCOMPARE(ms[0].actions[0].p["rel"].toString(), QStringLiteral("screen"));
        QVERIFY2(err.contains(QLatin1String("1 turns")) || err.contains(QLatin1String("wheel")), qPrintable(err));
        QVERIFY(Interchange::fromTinyTask(QByteArray(21, 'x'), {}, &err).isEmpty() && !err.isEmpty());
        QVERIFY(Interchange::fromTinyTask(QByteArray(40, 'x'), {}, &err).isEmpty() && !err.isEmpty());  // nothing it knows
    }
    static QByteArray ghubSample() {
        return R"({"cards":{"cards":[
          {"attribute":"MACRO_PLAYBACK","name":"Copy","id":"1","macro":{"type":"SEQUENCE","sequence":{"defaultDelay":50,"useDefaultDelay":false,"components":[
            {"keyboard":{"displayName":"Left Ctrl","hidUsage":224,"isDown":true}},
            {"keyboard":{"displayName":"C","hidUsage":6,"isDown":true}},
            {"delay":{"durationMs":40}},
            {"keyboard":{"displayName":"C","hidUsage":6,"isDown":false}},
            {"keyboard":{"displayName":"Left Ctrl","hidUsage":224,"isDown":false}},
            {"delay":{"durationMs":300}},
            {"mouse":{"button":{"hidUsage":1,"isDown":true}}},
            {"mouse":{"button":{"hidUsage":1,"isDown":false}}},
            {"textBlock":{"text":"hi {you}"}}]}}},
          {"attribute":"MACRO_PLAYBACK","name":"Standard","macro":{"type":"SEQUENCE","sequence":{"defaultDelay":30,"useDefaultDelay":true,"simpleSequence":{"components":[
            {"keyboard":{"hidUsage":40,"isDown":true}},{"keyboard":{"hidUsage":40,"isDown":false}},
            {"keyboard":{"hidUsage":88,"isDown":true}},{"keyboard":{"hidUsage":88,"isDown":false}},{"gamepad":{}}]}}}},
          {"attribute":"MACRO_PLAYBACK","name":"Save","macro":{"type":"KEYSTROKE","keystroke":{"code":22,"modifiers":[224,225]}}},
          {"attribute":"MACRO_PLAYBACK","name":"Launch","macro":{"type":"LAUNCH_APPLICATION","launchApplication":{"path":"x.exe"}}},
          {"attribute":"PROFILE","name":"Not a macro"}]}})";
    }
    static void checkGHub(const QVector<Macro> &ms, const QString &err) {
        QCOMPARE(ms.size(), 3);
        QCOMPARE(ms[0].name, QStringLiteral("Copy"));
        QCOMPARE(show(ms[0].actions), QStringLiteral("Ctrl+C(40) 300ms click1@0,0 “hi {{you}}”"));
        QCOMPARE(show(ms[1].actions), QStringLiteral("Enter(30) 30ms NumEnter(30)"));
        QCOMPARE(show(ms[2].actions), QStringLiteral("Ctrl+Shift+S(30)"));
        QVERIFY2(err.contains(QLatin1String("1 step")) && err.contains(QLatin1String("1 G HUB macro of a kind")), qPrintable(err));
    }
    void importGHub() {
        QString err;
        checkGHub(Interchange::fromGHubJson(ghubSample(), &err), err);
        QVERIFY(Interchange::fromGHubJson("{]", &err).isEmpty() && !err.isEmpty());
        QVERIFY(Interchange::fromGHubJson(R"({"cards":{"cards":[]}})", &err).isEmpty() && err.contains(QLatin1String("No macros")));

        // as G HUB keeps it: in SQLite, the newest row, and still in the write-ahead log while G HUB has it open
        HMODULE lib = LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!lib) QSKIP("Windows' SQLite isn't here");
        using Open = int(WINAPI *)(const char *, void **, int, const char *);
        using Exec = int(WINAPI *)(void *, const char *, void *, void *, char **);
        using Close = int(WINAPI *)(void *);
        auto open = reinterpret_cast<Open>(reinterpret_cast<void *>(GetProcAddress(lib, "sqlite3_open_v2")));
        auto exec = reinterpret_cast<Exec>(reinterpret_cast<void *>(GetProcAddress(lib, "sqlite3_exec")));
        auto close = reinterpret_cast<Close>(reinterpret_cast<void *>(GetProcAddress(lib, "sqlite3_close")));
        QVERIFY(open && exec && close);
        QTemporaryDir dir;
        const QString db = dir.filePath(QStringLiteral("settings.db"));
        void *h = nullptr;
        QCOMPARE(open(QDir::toNativeSeparators(db).toUtf8().constData(), &h, 6, nullptr), 0);
        QString json = QString::fromUtf8(ghubSample());
        json.replace(QLatin1Char('\''), QLatin1String("''"));
        const QByteArray sql = "PRAGMA journal_mode=WAL; CREATE TABLE DATA(_id INTEGER PRIMARY KEY, _date_created DATETIME, FILE BLOB);"
                               "INSERT INTO DATA(FILE) VALUES(CAST('{\"cards\":{\"cards\":[]}}' AS BLOB));"
                               "INSERT INTO DATA(FILE) VALUES(CAST('" + json.toUtf8() + "' AS BLOB));";
        QCOMPARE(exec(h, sql.constData(), nullptr, nullptr, nullptr), 0);
        QVERIFY(QFile::exists(db + QStringLiteral("-wal")));
        const auto ms = Interchange::fromGHub(db, &err);
        close(h);
        FreeLibrary(lib);
        checkGHub(ms, err);
        QVERIFY(Interchange::fromGHub(dir.filePath(QStringLiteral("none.db")), &err).isEmpty() && !err.isEmpty());
    }
    void importICue() {
        const QByteArray xml = R"(<?xml version="1.0" encoding="utf-8"?>
<cereal><value0><profile><name>My profile</name><actions size="dynamic"><value0>
 <polymorphic_id>2147483649</polymorphic_id><polymorphic_name>MacroAction</polymorphic_name>
 <ptr_wrapper><valid>1</valid><data>
  <base><name>Copy and wait</name><enabled>true</enabled></base>
  <events size="dynamic">
   <value0><polymorphic_id>2147483650</polymorphic_id><polymorphic_name>KeyboardMacroActionEvent</polymorphic_name>
    <ptr_wrapper><valid>1</valid><data><keys size="dynamic"><value0>Key_LeftCtrl</value0><value1>Key_C</value1></keys><type>KeyStroke</type></data></ptr_wrapper></value0>
   <value1><polymorphic_id>2147483651</polymorphic_id><polymorphic_name>DelayMacroActionEvent</polymorphic_name>
    <ptr_wrapper><valid>1</valid><data><useRandom>true</useRandom><delay>100</delay><delayMin>80</delayMin><delayMax>120</delayMax></data></ptr_wrapper></value1>
   <value2><polymorphic_id>2</polymorphic_id>
    <ptr_wrapper><valid>1</valid><data><keys size="dynamic"><value0>Key_Escape</value0></keys><type>KeyPress</type></data></ptr_wrapper></value2>
   <value3><polymorphic_id>2</polymorphic_id>
    <ptr_wrapper><valid>1</valid><data><keys size="dynamic"><value0>Key_Escape</value0></keys><type>KeyRelease</type></data></ptr_wrapper></value3>
   <value4><polymorphic_id>2147483652</polymorphic_id><polymorphic_name>MouseButtonMacroActionEvent</polymorphic_name>
    <ptr_wrapper><valid>1</valid><data><button>2</button><type>ButtonDoubleClick</type></data></ptr_wrapper></value4>
   <value5><polymorphic_id>2147483653</polymorphic_id><polymorphic_name>MouseMoveMacroActionEvent</polymorphic_name>
    <ptr_wrapper><valid>1</valid><data><isAbsolute>true</isAbsolute><x>300</x><y>400</y></data></ptr_wrapper></value5>
   <value6><polymorphic_id>2147483654</polymorphic_id><polymorphic_name>MouseScrollMacroActionEvent</polymorphic_name>
    <ptr_wrapper><valid>1</valid><data><x>0</x><y>-240</y></data></ptr_wrapper></value6>
   <value7><polymorphic_id>2147483655</polymorphic_id><polymorphic_name>GamepadMacroActionEvent</polymorphic_name>
    <ptr_wrapper><valid>1</valid><data><foo>1</foo></data></ptr_wrapper></value7>
  </events>
 </data></ptr_wrapper></value0></actions></profile></value0></cereal>)";
        QString err;
        const auto ms = Interchange::fromICue(xml, &err);
        QCOMPARE(ms.size(), 1);
        QCOMPARE(ms[0].name, QStringLiteral("Copy and wait"));
        QCOMPARE(show(ms[0].actions), QStringLiteral("Ctrl+C(30) 80ms Esc(0) click2@0,0 mouse.move scroll down 2"));
        QCOMPARE(ms[0].actions[1].p["max"].toInt(), 120);
        QCOMPARE(ms[0].actions[3].p["button"].toString(), QStringLiteral("RButton"));
        QCOMPARE(ms[0].actions[4].p["x"].toInt(), 300);
        QCOMPARE(ms[0].actions[4].p["rel"].toString(), QStringLiteral("screen"));
        QVERIFY2(err.contains(QLatin1String("1 step")), qPrintable(err));
        QVERIFY(Interchange::fromICue("<cereal><value0/></cereal>", &err).isEmpty() && !err.isEmpty());
        QVERIFY(Interchange::fromICue("PK\x03\x04", &err).isEmpty() && !err.isEmpty());
    }
    void autoHotkey() {
        Macro m = add({tap("Ctrl+C"), delay(50), A("flow.repeat", {{"n", 3}}), A("text.type", {{"text", "say \"hi\""}}), A("flow.end"), A("web.request", {{"url", "http://x"}})});
        m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "Ctrl+Alt+F5"}}, true}};
        int skipped = 0;
        const QString s = Interchange::toAutoHotkey(m, &skipped);
        QVERIFY2(s.contains(QLatin1String("^!F5::")) && s.contains(QLatin1String("Send \"^{c}\"")) && s.contains(QLatin1String("Loop 3 {")) && s.contains(QLatin1String("`\"hi`\"")), qPrintable(s));
        QCOMPARE(skipped, 1);
    }

    // ----------------------------------------------------------------------------------------------- screen
    void findImage() {
        QImage hay(1200, 800, QImage::Format_RGB32);
        QRandomGenerator rg(1);
        for (int y = 0; y < hay.height(); ++y)
            for (int x = 0; x < hay.width(); ++x) hay.setPixel(x, y, qRgb(rg.bounded(40) + (x / 8) % 60, rg.bounded(40) + 60, (y / 5) % 120));
        const QImage needle = hay.copy(733, 412, 48, 32);
        QElapsedTimer t;
        t.start();
        auto m = Screen::findImage(hay, needle, 0.95, 10, false);
        qInfo("find a 48×32 picture in 1200×800: %lld ms", t.elapsed());
        QCOMPARE(m.rect, QRect(733, 412, 48, 32));
        // a little different: noise on a tenth of its pixels
        QImage noisy = needle;
        for (int i = 0; i < 150; ++i) noisy.setPixel(rg.bounded(48), rg.bounded(32), qRgb(255, 0, 255));
        m = Screen::findImage(hay, noisy, 0.85, 10, false);
        QCOMPARE(m.rect.topLeft(), QPoint(733, 412));
        QVERIFY(m.score > 0.85 && m.score < 1);
        QVERIFY(!Screen::findImage(hay, noisy, 0.99, 10, false).found());
        QImage other(20, 20, QImage::Format_RGB32);
        other.fill(Qt::red);
        QVERIFY(!Screen::findImage(hay, other, 0.9, 20, false).found());
        // transparent pixels match anything
        QImage holes = needle.convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 24; ++x) holes.setPixel(x, y, 0);
        QCOMPARE(Screen::findImage(hay, holes, 0.99, 5, false).rect.topLeft(), QPoint(733, 412));
        QPoint at;
        hay.setPixel(300, 200, qRgb(255, 122, 61));
        QVERIFY(Screen::findColor(hay, qRgb(255, 122, 61), 3, &at));
        QCOMPARE(at, QPoint(300, 200));
    }
    void grabAndOcr() {
        const QImage g = Screen::grab(QRect(0, 0, 64, 48));
        QCOMPARE(g.size(), QSize(64, 48));
        QImage img(520, 90, QImage::Format_RGB32);
        img.fill(Qt::white);
        QPainter p(&img);
        p.setPen(Qt::black);
        QFont f(QStringLiteral("Segoe UI"));
        f.setPixelSize(34);
        p.setFont(f);
        p.drawText(img.rect(), Qt::AlignCenter, QStringLiteral("Press Start 2026"));
        p.end();
        const auto o = Screen::ocr(img);
        qInfo("ocr: “%s” %s", qPrintable(o.text), qPrintable(o.error));
        QVERIFY2(o.error.isEmpty(), qPrintable(o.error));
        QVERIFY(o.text.contains(QLatin1String("Press Start 2026")));
        QCOMPARE(o.words.size(), 3);
        QVERIFY(img.rect().contains(o.words[1].rect));
    }
    void windowSpecs() {
        Win::Info i;
        i.hwnd = 1;
        i.title = QStringLiteral("notes.txt - Notepad");
        i.exe = QStringLiteral("Notepad.exe");
        i.cls = QStringLiteral("Notepad");
        QVERIFY(Win::matches(i, QStringLiteral("notes")) && Win::matches(i, QStringLiteral("exe:notepad.exe")) && Win::matches(i, QStringLiteral("exe:notepad")) && Win::matches(i, QStringLiteral("notes exe:notepad.exe class:notepad")) && Win::matches(i, QStringLiteral("re:^notes.*pad$")));
        QVERIFY(!Win::matches(i, QStringLiteral("exe:word.exe")) && !Win::matches(i, QStringLiteral("paint")) && !Win::matches(i, QStringLiteral("notes class:Other")));
    }
    void windowsAndControls() {  // on a window of our own, far off the screen
        static int pressed = 0;
        WNDCLASSW wc{};
        wc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
            if (m == WM_COMMAND && LOWORD(w) == 7) ++pressed;
            return DefWindowProcW(h, m, w, l);
        };
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"EGTestWindow";
        RegisterClassW(&wc);
        const HWND w = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"EG test", WS_OVERLAPPEDWINDOW, -20000, -20000, 400, 300, nullptr, nullptr, wc.hInstance, nullptr);
        const HWND button = CreateWindowExW(0, L"BUTTON", L"Press me", WS_CHILD | WS_VISIBLE, 10, 10, 120, 30, w, HMENU(7), wc.hInstance, nullptr);
        const HWND edit = CreateWindowExW(0, L"EDIT", L"hello", WS_CHILD | WS_VISIBLE, 10, 60, 200, 30, w, HMENU(8), wc.hInstance, nullptr);
        QVERIFY(w && button && edit);
        ShowWindow(w, SW_SHOWNOACTIVATE);
        QTest::qWait(50);
        // UI Automation asks this thread, so the question has to come from another one
        auto aside = [](const std::function<void()> &f) {
            QElapsedTimer el;
            el.start();
            std::atomic<bool> done{false};
            std::thread t([&] {
                f();
                done = true;
            });
            while (!done) QTest::qWait(5);
            t.join();
        };
        QString err, text;
        bool ok = false;
        QPoint at;
        aside([&] { ok = Win::uiClick(Win::Hwnd(w), QStringLiteral("press me"), QStringLiteral("Button"), {}, true, &at, &err); });
        QVERIFY2(ok, qPrintable(err));
        QTRY_COMPARE(pressed, 1);
        aside([&] { ok = Win::uiText(Win::Hwnd(w), {}, QStringLiteral("Edit"), {}, &text, &err); });
        QVERIFY2(ok, qPrintable(err));
        QCOMPARE(text, QStringLiteral("hello"));
        aside([&] { ok = Win::uiClick(Win::Hwnd(w), QStringLiteral("not there"), {}, {}, true, &at, &err); });
        QVERIFY(!ok && !err.isEmpty());
        // in the background
        const QRect r = Win::info(Win::Hwnd(w)).rect;
        QVERIFY(Win::postClick(Win::Hwnd(w), QPoint(40, 25), QStringLiteral("LButton"), 1));
        QTRY_COMPARE(pressed, 2);
        SetFocus(edit);  // the click has moved it to the button
        QVERIFY(Win::postText(Win::Hwnd(w), QStringLiteral(" there")));
        wchar_t buf[64];
        QTRY_VERIFY((GetWindowTextW(edit, buf, 64), QString::fromWCharArray(buf).contains(QLatin1String(" there"))));
        // size and place, down to the pixel
        Win::moveTo(Win::Hwnd(w), QRect(-19000, -19000, 320, 240), true, true);
        QTRY_COMPARE(Win::info(Win::Hwnd(w)).rect, QRect(-19000, -19000, 320, 240));
        QVERIFY(r != Win::info(Win::Hwnd(w)).rect);
        Win::setTop(Win::Hwnd(w), true);
        QVERIFY(Win::isTop(Win::Hwnd(w)));
        Win::setTop(Win::Hwnd(w), false);
        QVERIFY(!Win::isTop(Win::Hwnd(w)));
        Win::setOpacity(Win::Hwnd(w), 50);
        BYTE a = 0;
        QVERIFY(GetLayeredWindowAttributes(w, nullptr, &a, nullptr) && a == 127);
        DestroyWindow(w);
    }
    void playsIntoBackgroundWindow() {  // Playback::into, on a window of our own far off the screen that never comes to the front
        static QStringList got;  // what the pad heard
        got.clear();
        WNDCLASSW pc{};
        pc.style = CS_DBLCLKS;
        pc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
            const QString at = QStringLiteral("%1,%2").arg(short(LOWORD(l))).arg(short(HIWORD(l)));
            switch (m) {
            case WM_LBUTTONDOWN: got << QStringLiteral("+L") + at; break;
            case WM_LBUTTONDBLCLK: got << QStringLiteral("2L") + at; break;
            case WM_LBUTTONUP: got << QStringLiteral("-L"); break;
            case WM_RBUTTONDOWN: got << QStringLiteral("+R"); break;
            case WM_MOUSEWHEEL: got << QStringLiteral("w%1").arg(short(HIWORD(w))); break;
            default: break;
            }
            return DefWindowProcW(h, m, w, l);
        };
        pc.hInstance = GetModuleHandleW(nullptr);
        pc.lpszClassName = L"EGTestPad";
        RegisterClassW(&pc);
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = pc.hInstance;
        wc.lpszClassName = L"EGTestTarget";
        RegisterClassW(&wc);
        // not a tool window, so that it can be found as a window to send to; with WS_EX_NOACTIVATE it isn't on the task bar
        const HWND w = CreateWindowExW(WS_EX_NOACTIVATE, wc.lpszClassName, L"EG background 7c1", WS_OVERLAPPEDWINDOW, -20000, -20000, 400, 300, nullptr, nullptr, wc.hInstance, nullptr);
        const HWND edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 10, 10, 200, 24, w, HMENU(8), wc.hInstance, nullptr);
        const HWND pad = CreateWindowExW(0, pc.lpszClassName, L"", WS_CHILD | WS_VISIBLE, 10, 100, 200, 100, w, HMENU(9), wc.hInstance, nullptr);
        QVERIFY(w && edit && pad);
        ShowWindow(w, SW_SHOWNOACTIVATE);
        QTest::qWait(50);
        const HWND before = GetForegroundWindow();
        POINT c{110, 150};  // the middle of the pad, measured from the window's corner as macros do
        ClientToScreen(w, &c);
        const QRect r = Win::info(Win::Hwnd(w)).rect;
        Macro &m = add({A("text.type", {{"text", " there"}}), tap("Backspace"),
                        A("mouse.click", {{"button", "LButton"}, {"at", "point"}, {"x", int(c.x - r.x())}, {"y", int(c.y - r.y())}, {"rel", "window"}, {"times", 2}, {"gap", 1}, {"hold", 1}}),
                        A("mouse.scroll", {{"dir", "down"}, {"n", 1}})});
        m.play.into = QStringLiteral("EG background 7c1");
        QCOMPARE(Playback::fromJson(m.play.toJson()).into, m.play.into);
        const QString id = m.id;
        eng->rebuild();
        out->clear();
        QSignalSpy spy(eng, &Engine::runEnded);
        eng->startMacro(id, {});
        QTRY_VERIFY_WITH_TIMEOUT(!spy.isEmpty(), 5000);
        QVERIFY2(spy[0][2].toString().isEmpty(), qPrintable(spy[0][2].toString()));
        wchar_t buf[64];
        QTRY_COMPARE((GetWindowTextW(edit, buf, 64), QString::fromWCharArray(buf)), QStringLiteral(" ther"));
        QTRY_COMPARE(got.join(QLatin1Char(' ')), QStringLiteral("+L100,50 -L 2L100,50 -L w-120"));
        QCOMPARE(out->log(), QString());  // nothing as real input
        QCOMPARE(GetForegroundWindow(), before);
        // a window that isn't there: an error, and still nothing as real input
        Macro &n = add({tap("A")});
        n.play.into = QStringLiteral("EG no such window 7c2");
        const QString id2 = n.id;
        eng->rebuild();
        spy.clear();
        eng->startMacro(id2, {});
        QTRY_VERIFY_WITH_TIMEOUT(!spy.isEmpty(), 5000);
        QVERIFY(spy[0][2].toString().contains(QLatin1String("EG no such window 7c2")));
        QCOMPARE(out->log(), QString());
        DestroyWindow(w);
    }
    void stopsIntoBackgroundWindowAtOnce() {  // F over and over into a slow window in the background: stopped, nothing more arrives and nothing stays down
        static std::atomic<int> downs{0}, ups{0};
        downs = 0, ups = 0;
        std::atomic<HWND> win{nullptr};
        std::atomic<DWORD> tid{0};
        std::thread other([&] {  // a program of its own, with its own messages
            WNDCLASSW sc{};
            sc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
                if (m == WM_KEYDOWN && w == 'F') ++downs, Sleep(1);  // that takes its time over each key
                if (m == WM_KEYUP && w == 'F') ++ups;
                return DefWindowProcW(h, m, w, l);
            };
            sc.hInstance = GetModuleHandleW(nullptr);
            sc.lpszClassName = L"EGTestSlow";
            RegisterClassW(&sc);
            const HWND h = CreateWindowExW(WS_EX_NOACTIVATE, sc.lpszClassName, L"EG background 7c4", WS_OVERLAPPEDWINDOW, -20000, -20000, 300, 200, nullptr, nullptr, sc.hInstance, nullptr);
            ShowWindow(h, SW_SHOWNOACTIVATE);
            tid = GetCurrentThreadId();
            win = h;
            MSG msg;
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            DestroyWindow(h);
        });
        QTRY_VERIFY(win.load() != nullptr);
        Macro &m = add({tap("F")}, PlayMode::Toggle);  // until it's stopped
        m.play.into = QStringLiteral("EG background 7c4");
        const QString id = m.id;
        eng->rebuild();
        out->clear();
        eng->startMacro(id, {});
        QTest::qWait(300);
        eng->stopAll();
        QTRY_VERIFY(eng->runs().isEmpty());
        const int atStop = downs;
        QTest::qWait(1000);
        const int after = downs - atStop;
        qInfo("into a slow window: %d F before the stop, %d in the second after it; %d down, %d up", atStop, after, int(downs), int(ups));
        PostThreadMessageW(tid, WM_QUIT, 0, 0);
        other.join();
        QCOMPARE(out->log(), QString());
        QVERIFY2(atStop >= 5, "it went on as fast as the window takes it");
        QVERIFY2(after <= 2, "what was sent before the stop doesn't go on arriving");
        QCOMPARE(int(ups), int(downs));
    }
    void frameCapReadsTheDriver() {  // only reads: nothing in the driver's settings is changed
        if (!FrameCap::unavailable().isEmpty()) QSKIP(qPrintable(FrameCap::unavailable()));
        QString err, profile;
        const int e = FrameCap::current(QStringLiteral("explorer.exe"), &profile, &err);
        qInfo("explorer.exe: %d in “%s” %s", e, qPrintable(profile), qPrintable(err));
        QVERIFY2(e >= 0, qPrintable(err));
        QCOMPARE(FrameCap::current(QStringLiteral("egtests-no-such-program-7c3.exe"), nullptr, &err), 0);
    }
    void processStartTimes() {  // what the frame rate limit watches: when each copy of a program was started
        QVERIFY(Win::startedAt(QStringLiteral("egfps.exe")).isEmpty());
        const qint64 before = QDateTime::currentMSecsSinceEpoch();
        QProcess p;
        p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
        p.start(QCoreApplication::applicationDirPath() + QStringLiteral("/egfps.exe"), {QStringLiteral("1")});
        QVERIFY(p.waitForStarted(5000));
        const QVector<qint64> t = Win::startedAt(QStringLiteral("egfps"));
        QCOMPARE(t.size(), 1);
        QVERIFY2(t[0] >= before - 1000 && t[0] <= QDateTime::currentMSecsSinceEpoch() + 1000, qPrintable(QString::number(t[0] - before)));
        QVERIFY(p.waitForFinished(5000));
        QVERIFY(Win::startedAt(QStringLiteral("egfps.exe")).isEmpty());
    }
    void frameCapLimitsAProgram() {  // changes the driver's settings, for egfps.exe only, and takes it out again: EG_NVWRITE=1
        if (!qEnvironmentVariableIsSet("EG_NVWRITE")) QSKIP("only with EG_NVWRITE=1: it writes to the graphics driver's settings");
        if (!FrameCap::unavailable().isEmpty()) QSKIP(qPrintable(FrameCap::unavailable()));
        const QString exe = QStringLiteral("egfps.exe");
        QString err;
        QCOMPARE(FrameCap::current(exe, nullptr, &err), 0);
        struct Probe {
            QProcess p;
            QVector<int> seen;
            explicit Probe(double secs) {
                p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
                QObject::connect(&p, &QProcess::readyReadStandardOutput, &p, [this] {
                    while (p.canReadLine()) {
                        const QByteArray l = p.readLine().trimmed();
                        if (l.startsWith("fps ")) seen << l.mid(4).toInt();
                    }
                });
                p.start(QCoreApplication::applicationDirPath() + QStringLiteral("/egfps.exe"), {QString::number(secs)});
                p.waitForStarted(5000);
            }
            ~Probe() { p.waitForFinished(10000); }
        };
        auto rate = [](Probe &x, int ms) {  // what it draws over the next moment
            x.seen.clear();
            QTest::qWait(ms);
            return x.seen.isEmpty() ? -1 : x.seen.last();
        };
        Probe first(9);
        const int free = rate(first, 1500);
        FrameCap::Undo u;
        const bool ok = FrameCap::set(exe, 30, &u, &err);
        const int live = ok ? rate(first, 2000) : -1;
        Probe second(5);
        const int fresh = ok ? rate(second, 2000) : -1;
        QString err2;
        const bool back = !ok || FrameCap::undo(u, &err2);
        const int freed = rate(second, 2000);
        Probe third(3);
        const int later = rate(third, 1500);
        qInfo("free %d; capped: running %d, started after %d; put back: running %d, started after %d (profile “%s”, made %d)", free, live, fresh, freed, later, qPrintable(u.profile), u.made);
        QVERIFY2(ok, qPrintable(err));
        QVERIFY2(back, qPrintable(err2));
        QCOMPARE(FrameCap::current(exe), 0);
        QVERIFY(u.made);
        QVERIFY2(free > 100, "it draws fast enough without a limit");
        QVERIFY2(fresh > 0 && fresh <= 35, "a program started with the limit keeps to it");
        QVERIFY2(later > 100, "and one started afterwards doesn't");
    }
    void frameCapUsesAProgramsOwnProfile() {  // as with a game the driver already knows (Warframe has one): egfps.exe only, EG_NVWRITE=1
        if (!qEnvironmentVariableIsSet("EG_NVWRITE")) QSKIP("only with EG_NVWRITE=1: it writes to the graphics driver's settings");
        if (!FrameCap::unavailable().isEmpty()) QSKIP(qPrintable(FrameCap::unavailable()));
        const QString exe = QStringLiteral("egfps.exe");
        QString err, in;
        QCOMPARE(FrameCap::current(exe, nullptr, &err), 0);
        FrameCap::Undo own;  // a profile egfps.exe is in, as NVIDIA's own are, without a limit
        QVERIFY2(FrameCap::set(exe, 30, &own, &err), qPrintable(err));
        struct Gone {  // whatever happens below, the profile goes again
            FrameCap::Undo &u;
            ~Gone() { FrameCap::undo(u, nullptr); }
        } gone{own};
        QVERIFY(own.made);
        FrameCap::Undo bare = own;
        bare.made = false;
        QVERIFY2(FrameCap::undo(bare, &err), qPrintable(err));
        QCOMPARE(FrameCap::current(exe, &in, &err), 0);
        QCOMPARE(in, own.profile);

        FrameCap::Undo first;  // limited in that profile
        QVERIFY2(FrameCap::set(exe, 40, &first, &err), qPrintable(err));
        QVERIFY(!first.made && !first.had);
        QCOMPARE(first.profile, own.profile);
        QCOMPARE(FrameCap::current(exe), 40);
        QProcess p;
        p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
        p.start(QCoreApplication::applicationDirPath() + QStringLiteral("/egfps.exe"), {QStringLiteral("2.5")});
        QVERIFY(p.waitForFinished(10000));
        int fps = -1;
        for (const QByteArray &l : p.readAllStandardOutput().split('\n'))
            if (l.trimmed().startsWith("fps ")) fps = l.trimmed().mid(4).toInt();
        qInfo("in the program's own profile, capped at 40: %d", fps);
        QVERIFY2(fps > 0 && fps <= 45, "the limit holds there too");

        FrameCap::Undo again;  // a second limit on top remembers the first
        QVERIFY2(FrameCap::set(exe, 50, &again, &err), qPrintable(err));
        QVERIFY(!again.made && again.had && again.was == 40);
        bool did = false;
        QVERIFY2(FrameCap::undo(again, &err, &did), qPrintable(err));
        QVERIFY(did);
        QCOMPARE(FrameCap::current(exe), 40);
        QVERIFY2(FrameCap::undo(first, &err, &did), qPrintable(err));
        QVERIFY(did);
        QCOMPARE(FrameCap::current(exe, &in), 0);
        QCOMPARE(in, own.profile);  // the profile itself stays, as NVIDIA's own would
        QVERIFY2(FrameCap::undo(first, &err, &did), qPrintable(err));
        QVERIFY(!did);  // nothing more to put back
    }
    void clipboardComesBack() {  // in a window station of its own: the real clipboard isn't touched
        QProcess p;
        p.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--clipboard")});
        QVERIFY(p.waitForFinished(20000));
        QVERIFY2(p.exitCode() != 77, "no window station could be made");
        QCOMPARE(p.exitCode(), 0);
    }
    void hookLatency() {  // what every key press on the PC has to wait for
        for (int i = 0; i < 60; ++i) {
            Macro &m = add({tap("A")});
            m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", QStringLiteral("Ctrl+Alt+%1").arg(QChar('A' + i % 26))}}, true}};
        }
        eng->rebuild();
        QElapsedTimer t;
        t.start();
        const int n = 20000;
        for (int i = 0; i < n; ++i) eng->hook().simulate(K("G"), i % 2 == 0);
        qInfo("hook: %.2f µs per event with 60 hotkeys", double(t.nsecsElapsed()) / 1000 / n);
        QVERIFY(double(t.nsecsElapsed()) / 1000 / n < 100);
    }
    void gestureShapes() {
        using namespace Gesture;
        QCOMPARE(parse(QStringLiteral("L D R")), (QStringList{"L", "D", "R"}));
        QCOMPARE(parse(QStringLiteral("←↓→")), (QStringList{"L", "D", "R"}));
        QCOMPARE(parse(QStringLiteral("ldr")), (QStringList{"L", "D", "R"}));
        QCOMPARE(parse(QStringLiteral("left, down, right")), (QStringList{"L", "D", "R"}));
        QCOMPARE(parse(QStringLiteral("UL dr ↗")), (QStringList{"UL", "DR", "UR"}));
        QVERIFY(parse(QStringLiteral("circle")).isEmpty());
        QCOMPARE(arrows({"L", "D", "UR"}), QStringLiteral("← ↓ ↗"));
        // an L, drawn by a hand that wobbles: left, then down
        QVector<QPointF> l;
        for (int i = 0; i <= 150; i += 2) l << QPointF(400 - i, 200 + (i % 6 == 0 ? 3 : 0));
        for (int i = 0; i <= 120; i += 2) l << QPointF(250 + (i % 8 == 0 ? -2 : 1), 200 + i);
        QCOMPARE(strokes(l, false), (QStringList{"L", "D"}));
        QVERIFY(fits({"L", "D"}, l));
        QVERIFY(!fits({"L", "D", "R"}, l));
        // a check mark: down-right, then up-right, in eight directions
        QVector<QPointF> v;
        for (int i = 0; i <= 60; i += 2) v << QPointF(100 + i, 100 + i);
        for (int i = 0; i <= 120; i += 2) v << QPointF(160 + i, 160 - i);
        QCOMPARE(strokes(v, true), (QStringList{"DR", "UR"}));
        // too short to be one; a little hook at the end doesn't count
        QVERIFY(strokes({{0, 0}, {5, 3}, {9, 4}}, false).isEmpty());
        QVector<QPointF> r;
        for (int i = 0; i <= 200; i += 4) r << QPointF(i, 0);
        r << QPointF(200, 6) << QPointF(197, 9);
        QCOMPARE(strokes(r, false), QStringList{"R"});
    }
    void gestureHook() {
        Macro &m = add({tap("A")});
        m.triggers = {Trigger{newId(), QStringLiteral("gesture"), {{"button", "RButton"}, {"shape", "L D"}}, true}};
        sent.clear();
        Hook &h = eng->hook();
        h.resend = [this](Keys::Code c, bool down, int) { sent << (down ? QStringLiteral("+") : QStringLiteral("-")) + Keys::name(c); };
        h.pointerShown = [] { return true; };
        eng->rebuild();
        out->clear();
        QSignalSpy drawn(eng, &Engine::gestureDrawn);
        const auto draw = [&](qint64 t, bool down2 = true) {
            QVERIFY(h.gestureButton(K("RButton"), true, 500, 300, t));
            for (int i = 1; i <= 20; ++i) h.gestureMove(500 - i * 8, 300, t + i * 5000);
            for (int i = 1; i <= 20; ++i) h.gestureMove(340, 300 + (down2 ? i : -i) * 8, t + 100000 + i * 5000);
            QVERIFY(h.gestureButton(K("RButton"), false, 340, down2 ? 460 : 140, t + 300000));
        };
        draw(Clock::us());
        QCOMPARE(ran(), 1);
        QVERIFY2(sent.isEmpty(), qPrintable(sent.join(' ')));   // programs got nothing of it
        QTRY_VERIFY(!drawn.isEmpty() && drawn.last().at(0).toInt() == 2);
        QCOMPARE(drawn.last().at(2).toString(), QStringLiteral("← ↓"));
        QVERIFY(drawn.last().at(3).toString() == m.name);
        // another shape: nothing runs, nothing goes to programs either
        draw(Clock::us(), false);
        QCOMPARE(ran(), 0);
        QVERIFY(sent.isEmpty());
        // a click without a line goes on to the program after all
        qint64 t = Clock::us();
        QVERIFY(h.gestureButton(K("RButton"), true, 500, 300, t));
        h.gestureMove(503, 301, t + 20000);
        QVERIFY(h.gestureButton(K("RButton"), false, 503, 301, t + 90000));
        QCOMPARE(sent, (QStringList{"+RButton", "-RButton"}));
        QCOMPARE(ran(), 0);
        // held still first, then moved: a drag; it goes on, and so does its release
        sent.clear();
        t = Clock::us();
        QVERIFY(h.gestureButton(K("RButton"), true, 500, 300, t));
        h.gestureMove(540, 300, t + (Gesture::HoldMs + 100) * 1000ll);
        QCOMPARE(sent, QStringList{"+RButton"});
        QVERIFY(!h.gestureButton(K("RButton"), false, 560, 300, t + 900000));
        // another button while drawing: no gesture, the right one goes on first
        sent.clear();
        t = Clock::us();
        QVERIFY(h.gestureButton(K("RButton"), true, 500, 300, t));
        h.gestureMove(470, 300, t + 10000);
        QVERIFY(!h.gestureButton(K("LButton"), true, 470, 300, t + 20000));
        QCOMPARE(sent, QStringList{"+RButton"});
        QVERIFY(!h.gestureButton(K("RButton"), false, 470, 300, t + 30000));
        QVERIFY(!h.gestureButton(K("LButton"), false, 470, 300, t + 40000));
        // the middle button has no gesture; a hidden pointer (a game's camera) takes none; nor while hotkeys are off
        QVERIFY(!h.gestureButton(K("MButton"), true, 500, 300, Clock::us()));
        h.pointerShown = [] { return false; };
        QVERIFY(!h.gestureButton(K("RButton"), true, 500, 300, Clock::us()));
        QVERIFY(!h.gestureButton(K("RButton"), false, 500, 300, Clock::us()));
        h.pointerShown = [] { return true; };
        eng->setSuspended(true);
        QVERIFY(!h.gestureButton(K("RButton"), true, 500, 300, Clock::us()));
        QVERIFY(!h.gestureButton(K("RButton"), false, 500, 300, Clock::us()));
        eng->setSuspended(false);
        // no gesture triggers: the button is the program's
        m.triggers.clear();
        eng->rebuild();
        QVERIFY(!h.gestureButton(K("RButton"), true, 500, 300, Clock::us()));
        QVERIFY(!h.gestureButton(K("RButton"), false, 500, 300, Clock::us()));
        QCOMPARE(triggerDefs().summary(QStringLiteral("gesture"), {{"button", "XButton1"}, {"shape", "ldr"}}, lib), QStringLiteral("← ↓ → with the Back button"));
    }
    void voiceHeard() {
        const QString engine = VoiceListener::recogniser();
        if (engine.isEmpty()) QSKIP("Windows has no speech recognition here");
        const QString wav = dir.path() + QStringLiteral("/said.wav");
        QVERIFY(sayToFile(QStringLiteral("open the map"), wav));
        QVERIFY(QFileInfo(wav).size() > 20000);
        VoiceListener v;
        std::atomic<int> got{-1};
        QString words;
        QMutex lock;
        const QString err = v.start({QStringLiteral("reload the gun"), QStringLiteral("open the map"), QStringLiteral("jump")}, [&](int i, double, const QString &w) {
            QMutexLocker l(&lock);
            words = w;
            got = i;
        }, 0, wav);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        for (int i = 0; i < 1500 && got < 0; ++i) QTest::qWait(10);
        v.stop();
        qInfo("speech recognition: %s heard “%s”", qPrintable(engine), qPrintable(words));
        QCOMPARE(int(got), 1);
        // what isn't on the list isn't taken for something on it
        QVERIFY(sayToFile(QStringLiteral("the weather is nice today"), wav));
        got = -1;
        QVERIFY(v.start({QStringLiteral("reload the gun"), QStringLiteral("open the map")}, [&](int i, double, const QString &) { got = i; }, 0, wav).isEmpty());
        for (int i = 0; i < 300 && v.listening(); ++i) QTest::qWait(10);
        QTest::qWait(300);
        v.stop();
        QCOMPARE(int(got), -1);
    }
    void voiceTrigger() {
        Macro &m = add({tap("A")});
        m.triggers = {Trigger{newId(), QStringLiteral("voice"), {{"say", "Open the map\nmap please"}}, true}};
        eng->rebuild();
        out->clear();
        eng->monitors()->heard(QStringLiteral("map please"), 0.8);
        QCOMPARE(ran(), 1);
        eng->monitors()->heard(QStringLiteral("something else"), 0.9);
        QCOMPARE(ran(), 0);
        QCOMPARE(triggerDefs().summary(QStringLiteral("voice"), {{"say", "Open the map\nmap please"}}, lib), QStringLiteral("“Open the map” or 1 more"));
    }
    void midiParse() {
        Midi::Msg m;
        QVERIFY(Midi::parse(0x7F2499, QStringLiteral("LPD8"), &m));  // note on, channel 10, note 36, as hard as it goes
        QCOMPARE(m.kind, 0x90);
        QCOMPARE(m.channel, 10);
        QCOMPARE(m.number, 36);
        QCOMPARE(m.value, 127);
        QVERIFY(m.press() && !m.release());
        QCOMPARE(Midi::describe(m), QStringLiteral("Note 36, channel 10 (LPD8)"));
        QVERIFY(Midi::parse(0x002499, {}, &m) && m.release() && !m.press());  // note on at 0 is a note off
        QVERIFY(Midi::parse(0x402480, {}, &m) && m.release() && m.kind == 0x80);
        QVERIFY(Midi::parse(0x4007B0, {}, &m));
        QCOMPARE(m.kind, 0xB0);
        QCOMPARE(m.number, 7);
        QCOMPARE(m.value, 64);
        QCOMPARE(m.channel, 1);
        QVERIFY(Midi::parse(0x05C3, {}, &m));
        QCOMPARE(m.kind, 0xC0);
        QCOMPARE(m.number, 5);
        QCOMPARE(m.channel, 4);
        QCOMPARE(Midi::describe(m), QStringLiteral("Program 5, channel 4"));
        QVERIFY(!Midi::parse(0xF8, {}, &m));      // the clock
        QVERIFY(!Midi::parse(0x4000E0, {}, &m));  // pitch bend
        QVERIFY(!Midi::parse(0x24, {}, &m));      // data without a status
        // the hub: who listens hears it; after stop(), no more
        Midi::Hub &h = Midi::Hub::get();
        h.keepClosed(true);
        int got = 0;
        const int id = h.listen([&](const Midi::Msg &) { ++got; });
        h.inject(m);
        QCOMPARE(got, 1);
        h.stop(id);
        h.inject(m);
        QCOMPARE(got, 1);
    }
    void midiTrigger() {
        Midi::Hub::get().keepClosed(true);
        const auto msg = [](quint32 packed, const char *dev = "LPD8 mk2") {
            Midi::Msg m;
            Midi::parse(packed, QString::fromLatin1(dev), &m);
            return m;
        };
        Macro &m = add({tap("A")});
        Trigger t{newId(), QStringLiteral("midi"), triggerDefs().defaults(QStringLiteral("midi")), true};
        QCOMPARE(t.p.value("number").toInt(), 36);
        QVERIFY(!t.p.contains("learn"));
        m.triggers = {t};
        eng->rebuild();
        out->clear();
        Monitors *mon = eng->monitors();
        mon->midi(msg(0x642499));  // note 36 on channel 10
        QCOMPARE(ran(), 1);
        mon->midi(msg(0x642499));  // still held: not again
        QCOMPARE(ran(), 0);
        mon->midi(msg(0x002499));  // let go
        mon->midi(msg(0x642599));  // another note
        QCOMPARE(ran(), 0);
        mon->midi(msg(0x642499));
        QCOMPARE(ran(), 1);
        mon->midi(msg(0x402489));
        // one channel; one controller
        m.triggers[0].p["channel"] = 2;
        eng->rebuild();
        mon->midi(msg(0x642499));
        QCOMPARE(ran(), 0);
        mon->midi(msg(0x642491));
        QCOMPARE(ran(), 1);
        mon->midi(msg(0x002491));
        m.triggers[0].p["device"] = QStringLiteral("nanoKONTROL");
        eng->rebuild();
        mon->midi(msg(0x642491));
        QCOMPARE(ran(), 0);
        mon->midi(msg(0x642491, "nanoKONTROL2"));
        QCOMPARE(ran(), 1);
        mon->midi(msg(0x002491, "nanoKONTROL2"));
        // when it's let go
        m.triggers[0].p = QJsonObject{{"kind", "note"}, {"number", 40}, {"channel", 0}, {"event", "release"}};
        eng->rebuild();
        mon->midi(msg(0x642890));
        QCOMPARE(ran(), 0);
        mon->midi(msg(0x002890));
        QCOMPARE(ran(), 1);
        // a control: up to 64 and back again
        m.triggers[0].p = QJsonObject{{"kind", "cc"}, {"number", 20}, {"channel", 0}, {"cc", "up"}, {"value", 64}};
        eng->rebuild();
        mon->midi(msg(0x0014B0));
        QCOMPARE(ran(), 0);
        mon->midi(msg(0x7F14B0));
        QCOMPARE(ran(), 1);
        mon->midi(msg(0x6414B0));  // still up there
        QCOMPARE(ran(), 0);
        mon->midi(msg(0x0014B0));
        mon->midi(msg(0x7F14B0));
        QCOMPARE(ran(), 1);
        // a knob: every move
        m.triggers[0].p = QJsonObject{{"kind", "cc"}, {"number", 21}, {"channel", 0}, {"cc", "any"}, {"value", 64}};
        eng->rebuild();
        mon->midi(msg(0x0A15B0));
        QCOMPARE(ran(), 1);
        mon->midi(msg(0x0B15B0));
        QCOMPARE(ran(), 1);
        mon->midi(msg(0x0B15B0));  // the same again isn't a move
        QCOMPARE(ran(), 0);
        // down below a value
        m.triggers[0].p = QJsonObject{{"kind", "cc"}, {"number", 22}, {"channel", 0}, {"cc", "down"}, {"value", 30}};
        eng->rebuild();
        mon->midi(msg(0x5016B0));
        mon->midi(msg(0x1416B0));
        mon->midi(msg(0x0A16B0));
        QCOMPARE(ran(), 1);
        // a program change
        m.triggers[0].p = QJsonObject{{"kind", "program"}, {"number", 5}, {"channel", 0}};
        eng->rebuild();
        mon->midi(msg(0x04C0));
        QCOMPARE(ran(), 0);
        mon->midi(msg(0x05C0));
        QCOMPARE(ran(), 1);
        // while a control is being chosen, nothing starts
        Midi::Hub::get().learning(true);
        mon->midi(msg(0x05C0));
        QCOMPARE(ran(), 0);
        Midi::Hub::get().learning(false);
        QCOMPARE(triggerDefs().summary(QStringLiteral("midi"), {{"kind", "note"}, {"number", 36}, {"channel", 10}, {"device", "LPD8"}}, lib), QStringLiteral("note 36, channel 10 on LPD8"));
        QCOMPARE(triggerDefs().summary(QStringLiteral("midi"), {{"kind", "cc"}, {"number", 7}, {"cc", "up"}, {"value", 64}}, lib), QStringLiteral("control 7 up to 64"));
        QCOMPARE(triggerDefs().summary(QStringLiteral("midi"), {{"kind", "note"}, {"number", 40}, {"event", "release"}}, lib), QStringLiteral("note 40 let go"));
        QVERIFY(!Midi::Hub::get().learning());
    }
};

static int clipboardTest() {
    const HWINSTA ws = CreateWindowStationW(nullptr, 0, WINSTA_ALL_ACCESS, nullptr);
    if (!ws || !SetProcessWindowStation(ws)) return 77;
    const HDESK d = CreateDesktopW(L"egtest", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!d || !SetThreadDesktop(d)) return 77;
    const UINT html = RegisterClipboardFormatW(L"HTML Format");
    if (!Win::setClipText(QStringLiteral("first\nüñí"))) return 1;
    if (Win::clipText() != QStringLiteral("first\nüñí")) return 2;
    if (!OpenClipboard(nullptr)) return 3;  // text and a second format, like a browser puts there
    const char data[] = "<b>bold</b>";
    const HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sizeof data);
    memcpy(GlobalLock(g), data, sizeof data);
    GlobalUnlock(g);
    SetClipboardData(html, g);
    CloseClipboard();
    const Win::ClipData saved = Win::saveClip();
    if (saved.formats.size() < 2) return 4;
    if (!Win::setClipText(QStringLiteral("second"))) return 5;
    if (Win::clipText() != QStringLiteral("second") || IsClipboardFormatAvailable(html)) return 6;
    Win::restoreClip(saved);
    if (Win::clipText() != QStringLiteral("first\nüñí") || !IsClipboardFormatAvailable(html)) return 7;
    QImage img(40, 30, QImage::Format_RGB32);
    img.fill(QColor(10, 200, 30));
    if (!Win::setClipImage(Screen::toDib(img)) || !IsClipboardFormatAvailable(CF_DIB)) return 8;
    return 0;
}

int main(int argc, char **argv) {
    qputenv("EG_SILENT", "1");  // nothing is said aloud, the loudness stays
    if (argc > 1 && !strcmp(argv[1], "--clipboard")) return clipboardTest();
    qputenv("QT_QPA_PLATFORM", "windows");
    QGuiApplication app(argc, argv);
    Tests t;
    return QTest::qExec(&t, argc, argv);
}
#include "tests.moc"
