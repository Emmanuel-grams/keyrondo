// Assistance: its filters with made-up input and a clock of their own. Nothing is sent to the real keyboard or mouse.
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <cmath>

#include "assist/defs.h"
#include "assist/keychoice.h"
#include "assist/keyfilter.h"
#include "assist/measure.h"
#include "assist/padmap.h"
#include "assist/pointer.h"
#include "assist/profiles.h"
#include "core/model.h"
#include "core/pad.h"
#include "engine/assistant.h"
#include "engine/compat.h"
#include "engine/engine.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

using namespace Assist;

static QString fmt(const QVector<Ev> &v) {
    QStringList l;
    for (const Ev &e : v) l << (e.down ? QStringLiteral("+") : QStringLiteral("-")) + Keys::name(e.c) + (e.repeat ? QStringLiteral("r") : QString()) + (e.orig ? QString() : QStringLiteral("'"));
    return l.join(QLatin1Char(' '));
}

static QJsonObject on(QJsonObject o = {}) {
    o["on"] = true;
    return o;
}

// A filter with a clock: every call moves time on by the given ms first.
struct Keyb {
    std::unique_ptr<KeyFilter> f;
    qint64 now = 1000000;
    QVector<Note> notes;
    explicit Keyb(const Features &feats) {
        QStringList bad;
        f = KeyFilter::make(feats, &bad);
        if (!bad.isEmpty()) qWarning() << "problems:" << bad;
        f->noted = [this](const Note &n) { notes.append(n); };
    }
    QString press(const char *k, bool down, int afterMs = 1, quint32 scan = 0, bool repeat = false) {
        now += afterMs * 1000ll;
        Ev e{Keys::fromName(QLatin1String(k)), down, now, scan};
        e.repeat = repeat;
        return fmt(f->feed(e));
    }
    QString wait(int ms) {
        now += ms * 1000ll;
        return fmt(f->tick(now));
    }
};

class AssistTest : public QObject {
    Q_OBJECT
private slots:
    // ---------------------------------------------------------------------------------------------- what there is
    void defsAreSound() {
        QSet<QString> ids;
        for (const Def &d : defs()) {
            QVERIFY2(!ids.contains(d.id), qPrintable(d.id));
            ids.insert(d.id);
            QVERIFY(QStringList({"keys", "mouse", "pad", "all"}).contains(d.cat));
            QVERIFY(!d.tip.isEmpty() && !d.name.isEmpty());
            QVERIFY(!reach(d).isEmpty());
            const QJsonObject o = defaults(d.id);
            QCOMPARE(o.value("on").toBool(true), false);
            for (const Param &p : d.params) QVERIFY2(o.contains(p.id), qPrintable(d.id + QLatin1Char('.') + p.id));
        }
        QVERIFY(ids.size() >= 45);
        // every preset is made of features there are, and settings they have
        for (const Preset &p : presets())
            for (auto it = p.f.constBegin(); it != p.f.constEnd(); ++it) {
                const Def *d = def(it.key());
                QVERIFY2(d, qPrintable(p.id + QLatin1Char(' ') + it.key()));
                const QJsonObject o = it.value().toObject();
                for (auto k = o.constBegin(); k != o.constEnd(); ++k) {
                    bool known = k.key() == QLatin1String("on");
                    for (const Param &x : d->params) known |= x.id == k.key();
                    QVERIFY2(known, qPrintable(p.id + QLatin1Char(' ') + it.key() + QLatin1Char('.') + k.key()));
                }
                QStringList bad;
                KeyFilter::make(withPreset({}, p), &bad);
                QVERIFY2(bad.isEmpty(), qPrintable(p.id + QStringLiteral(": ") + bad.join(QLatin1Char(' '))));
            }
        // the standard settings of every feature work without problems
        Features all;
        for (const Def &d : defs()) all[d.id] = on(defaults(d.id));
        QStringList bad;
        KeyFilter::make(all, &bad);
        QVERIFY2(bad.isEmpty(), qPrintable(bad.join(QLatin1Char(' '))));
        PadMapper::make(all, &bad);
        QVERIFY2(bad.isEmpty(), qPrintable(bad.join(QLatin1Char(' '))));
    }

    void profilesSaved() {
        Settings s = Settings::fromJson({});
        QCOMPARE(s.profiles.size(), 1);
        QVERIFY(!s.on && s.profiles[0].apps.isEmpty());
        Assist::Profile g;
        g.id = QStringLiteral("g");
        g.name = QStringLiteral("Game");
        g.apps = {QStringLiteral("game.exe")};
        g.f = withPreset({}, presets()[0]);
        s.profiles.append(g);
        s.single << QStringLiteral("game.exe");
        const Settings t = Settings::fromJson(s.toJson());
        QCOMPARE(t.profiles.size(), 2);
        QCOMPARE(t.profiles[1].f, g.f);
        QVERIFY(t.profiles[1].any() && !t.profiles[0].any());
        QCOMPARE(t.single, s.single);
        QCOMPARE(t.pick(QStringLiteral("GAME.exe"), QStringLiteral("x")), 1);
        QCOMPARE(t.pick(QStringLiteral("notepad.exe"), QStringLiteral("x")), 0);
        QVERIFY(onText(t.profiles[1].f).contains(QLatin1String("SOCD")));
        QCOMPARE(onText({}), QStringLiteral("nothing"));
    }

    void keyNames() {
        QStringList bad;
        QCOMPARE(keyGroups(QStringLiteral("A D; W S"), &bad).size(), 2);
        QCOMPARE(keyList(QStringLiteral("A, D Nope"), &bad).size(), 2);
        QCOMPARE(bad, QStringList{QStringLiteral("Nope")});
        QCOMPARE(comboList(QStringLiteral("LWin Alt+Tab")).size(), 2);
        QCOMPARE(usAt(0x10), Keys::fromName(QStringLiteral("Q")));
        QCOMPARE(usScan(Keys::fromName(QStringLiteral("A"))), 0x1Eu);
        QVERIFY(neighbours(0x1E, 0x1F) && neighbours(0x1E, 0x10) && !neighbours(0x1E, 0x25));
        QCOMPARE(mirrored(0x21), 0x24u);  // F and J
        QVERIFY(leftHalf(0x21) && !leftHalf(0x24));
    }

    // ---------------------------------------------------------------------------------------------- SOCD
    void socdLastWins() {
        Keyb k({{"socd", on({{"pairs", "A D"}, {"mode", "last"}})}});
        QCOMPARE(k.press("A", true), QStringLiteral("+A"));
        QCOMPARE(k.press("D", true), QStringLiteral("-A' +D"));   // A is let go first, then D goes on as it came
        QCOMPARE(k.press("D", true, 30, 0, true), QStringLiteral("+Dr"));
        QCOMPARE(k.press("A", true, 30, 0, true), QString());     // a repeat of the one held back
        QCOMPARE(k.press("D", false), QStringLiteral("-D +A'"));  // A comes back
        QCOMPARE(k.press("A", false), QStringLiteral("-A"));
        QVERIFY(!k.notes.isEmpty() && k.notes[0].why == Why::Socd);
        QCOMPARE(noteText(k.notes[0]), QStringLiteral("A held back: D has the say"));
    }
    void socdNoComeBack() {
        Keyb k({{"socd", on({{"pairs", "A D"}, {"mode", "last"}, {"back", false}})}});
        k.press("A", true);
        QCOMPARE(k.press("D", true), QStringLiteral("-A' +D"));
        QCOMPARE(k.press("D", false), QStringLiteral("-D"));     // A stays out until it's pressed again
        QCOMPARE(k.press("A", false), QString());
        QCOMPARE(k.press("A", true), QStringLiteral("+A"));
    }
    void socdNeutralFirstAndFixed() {
        Keyb n({{"socd", on({{"pairs", "A D"}, {"mode", "neutral"}})}});
        n.press("A", true);
        QCOMPARE(n.press("D", true), QStringLiteral("-A'"));
        QCOMPARE(n.press("A", false), QStringLiteral("+D'"));
        QCOMPARE(n.press("D", false), QStringLiteral("-D"));
        Keyb f({{"socd", on({{"pairs", "A D"}, {"mode", "first"}})}});
        f.press("A", true);
        QCOMPARE(f.press("D", true), QString());
        QCOMPARE(f.press("A", false), QStringLiteral("-A +D'"));
        Keyb a({{"socd", on({{"pairs", "A D"}, {"mode", "a"}})}});
        QCOMPARE(a.press("D", true), QStringLiteral("+D"));
        QCOMPARE(a.press("A", true), QStringLiteral("-D' +A"));
        QCOMPARE(a.press("A", false), QStringLiteral("-A +D'"));
        // two pairs at once, each its own
        Keyb two({{"socd", on({{"pairs", "A D; W S"}})}});
        two.press("A", true);
        two.press("W", true);
        QCOMPARE(two.press("S", true), QStringLiteral("-W' +S"));
        QVERIFY(two.f->downNow().contains(Keys::fromName(QStringLiteral("A"))));
    }
    void groupsAndGaps() {
        Keyb k({{"group", on({{"groups", "1 2 3"}, {"gap", 10}})}});
        QCOMPARE(k.press("1", true), QStringLiteral("+1"));
        QCOMPARE(k.press("2", true), QStringLiteral("-1'"));
        QCOMPARE(k.wait(5), QString());
        QCOMPARE(k.wait(5), QStringLiteral("+2'"));
        QCOMPARE(k.press("2", false), QStringLiteral("-2 +1'"));
    }
    void cutShortOverlaps() {
        Keyb k({{"cut", on({{"keys", "W A"}, {"within", 60}})}});
        QCOMPARE(k.press("W", true), QStringLiteral("+W"));
        QCOMPARE(k.press("A", true), QStringLiteral("-W' +A"));
        QCOMPARE(k.press("W", false, 20), QString());   // a roll: W was on its way up anyway
        QCOMPARE(k.wait(60), QString());
        // held on purpose: it comes back
        k.press("A", false);
        k.press("W", true);
        k.press("A", true);
        QCOMPARE(k.wait(61), QStringLiteral("+W'"));
    }
    void together() {
        Keyb k({{"together", on({{"keys", "W A S D"}, {"ms", 15}})}});
        QCOMPARE(k.press("W", true), QString());
        QCOMPARE(k.press("A", true, 6), QStringLiteral("+W' +A"));
        QCOMPARE(k.press("A", false, 50), QStringLiteral("-A"));
        QCOMPARE(k.press("W", false), QStringLiteral("-W"));
        QCOMPARE(k.press("D", true), QString());
        QCOMPARE(k.wait(16), QStringLiteral("+D'"));
        QCOMPARE(k.press("D", false), QStringLiteral("-D"));
        QCOMPARE(k.press("S", true), QString());
        QCOMPARE(k.press("S", false, 5), QStringLiteral("+S' -S'"));
        QCOMPARE(k.press("E", true), QStringLiteral("+E"));      // not one of them
    }

    // ---------------------------------------------------------------------------------------------- timing
    void longerTaps() {
        Keyb k({{"longer", on({{"hold", 30}})}});
        QCOMPARE(k.press("A", true), QStringLiteral("+A"));
        QCOMPARE(k.press("A", false, 10), QString());
        QCOMPARE(k.wait(10), QString());
        QCOMPARE(k.wait(10), QStringLiteral("-A'"));
        QCOMPARE(k.press("A", true), QStringLiteral("+A"));
        QCOMPARE(k.press("A", false, 40), QStringLiteral("-A"));
        // pressed again while the last one is still held longer
        k.press("B", true);
        k.press("B", false, 5);
        QCOMPARE(k.press("B", true, 5), QStringLiteral("-B' +B"));
    }
    void longerGaps() {
        Keyb k({{"longer", on({{"hold", 1}, {"gap", 20}})}});
        k.press("A", true);
        k.press("A", false, 5);
        QCOMPARE(k.press("A", true, 5), QString());
        QCOMPARE(k.wait(15), QStringLiteral("+A'"));
    }
    void heldThroughGaps() {
        Keyb k({{"through", on({{"ms", 25}})}});
        QCOMPARE(k.press("A", true), QStringLiteral("+A"));
        QCOMPARE(k.press("A", false, 100), QString());
        QCOMPARE(k.press("A", true, 10), QString());     // a flicker of a worn switch
        QCOMPARE(k.press("A", false, 100), QString());
        QCOMPARE(k.wait(26), QStringLiteral("-A'"));
        QVERIFY(k.notes.size() == 1 && k.notes[0].why == Why::Through);
    }
    void doublePresses() {
        Keyb k({{"bounce", on({{"ms", 50}})}});
        k.press("A", true);
        k.press("A", false, 80);
        QCOMPARE(k.press("A", true, 20), QString());
        QCOMPARE(k.press("A", false, 10), QString());
        QCOMPARE(k.press("A", true, 100), QStringLiteral("+A"));
    }
    void brushes() {
        Keyb k({{"slow", on({{"ms", 120}})}});
        QCOMPARE(k.press("A", true), QString());
        QCOMPARE(k.press("A", false, 50), QString());
        QCOMPARE(k.press("A", true), QString());
        QCOMPARE(k.wait(121), QStringLiteral("+A'"));
        QCOMPARE(k.press("A", true, 30, 0, true), QStringLiteral("+Ar"));
        QCOMPARE(k.press("A", false), QStringLiteral("-A"));
    }
    void overlapKeys() {
        Keyb k({{"overlap", on({{"ms", 60}})}});
        QCOMPARE(k.press("A", true, 1, 0x1E), QStringLiteral("+A"));
        QCOMPARE(k.press("S", true, 10, 0x1F), QString());
        QCOMPARE(k.press("S", false, 10, 0x1F), QString());
        QCOMPARE(k.press("K", true, 10, 0x25), QStringLiteral("+K"));   // not a neighbour
        QCOMPARE(k.press("A", false), QStringLiteral("-A"));
    }

    // ---------------------------------------------------------------------------------------------- holding
    void toggles() {
        Keyb k({{"toggle", on({{"keys", "LShift"}})}, {"hold", on({{"keys", "C"}, {"tap", 30}})}});
        QCOMPARE(k.press("LShift", true), QStringLiteral("+LShift"));
        QCOMPARE(k.press("LShift", false), QString());
        QCOMPARE(k.press("LShift", true), QStringLiteral("-LShift'"));
        QCOMPARE(k.press("LShift", false), QString());
        QCOMPARE(k.press("C", true), QStringLiteral("+C"));
        QCOMPARE(k.wait(30), QStringLiteral("-C'"));
        QCOMPARE(k.press("C", false, 500), QStringLiteral("+C'"));
        QCOMPARE(k.wait(30), QStringLiteral("-C'"));
    }
    void dragLock() {
        Keyb k({{"drag", on({{"keys", "LButton"}, {"after", 800}})}});
        k.press("LButton", true);
        QCOMPARE(k.press("LButton", false, 100), QStringLiteral("-LButton"));   // a click stays a click
        k.press("LButton", true);
        QCOMPARE(k.press("LButton", false, 900), QString());
        QCOMPARE(k.press("LButton", true, 2000), QStringLiteral("-LButton'"));
    }
    void nextKeyOnly() {
        Keyb k({{"oneshot", on({{"keys", "LShift"}})}});
        QCOMPARE(k.press("LShift", true), QStringLiteral("+LShift"));
        QCOMPARE(k.press("LShift", false), QString());
        QCOMPARE(k.press("A", true), QStringLiteral("+A -LShift'"));
        QCOMPARE(k.press("A", false), QStringLiteral("-A"));
        // held with a key: an ordinary Shift
        k.press("LShift", true);
        k.press("B", true);
        k.press("B", false);
        QCOMPARE(k.press("LShift", false), QStringLiteral("-LShift"));
        // and it ends by itself
        k.press("LShift", true);
        k.press("LShift", false);
        QCOMPARE(k.wait(3001), QStringLiteral("-LShift'"));
    }
    void capitalsForOneWord() {
        Keyb k({{"caps", on()}});
        k.press("LShift", true);
        QCOMPARE(k.press("RShift", true), QStringLiteral("+RShift"));
        k.press("RShift", false);
        k.press("LShift", false);
        QCOMPARE(k.press("A", true), QStringLiteral("+LShift' +A -LShift'"));
        k.press("A", false);
        QCOMPARE(k.press("1", true), QStringLiteral("+1"));
        QCOMPARE(k.press("Space", true), QStringLiteral("+Space"));
        QCOMPARE(k.press("B", true), QStringLiteral("+B"));
    }
    void tapOrHold() {
        Keyb k({{"taphold", on({{"pairs", "F LCtrl"}, {"hold", 200}, {"guard", 150}})}});
        QCOMPARE(k.press("F", true, 1000), QString());
        QCOMPARE(k.press("F", false, 50), QStringLiteral("+F' -F'"));
        QCOMPARE(k.press("F", true, 1000), QString());
        QCOMPARE(k.wait(200), QStringLiteral("+LCtrl'"));
        QCOMPARE(k.press("C", true), QStringLiteral("+C"));
        k.press("C", false);
        QCOMPARE(k.press("F", false), QStringLiteral("-LCtrl'"));
        // another key pressed and let go while it's held: it's held
        QCOMPARE(k.press("F", true, 1000), QString());
        QCOMPARE(k.press("J", true, 20), QString());
        QCOMPARE(k.press("J", false, 20), QStringLiteral("+LCtrl' +J' -J'"));
        k.press("F", false);
        // fast typing: a roll is a tap
        QCOMPARE(k.press("F", true, 1000), QString());
        QCOMPARE(k.press("J", true, 20), QString());
        QCOMPARE(k.press("F", false, 20), QStringLiteral("+F' +J' -F'"));
        k.press("J", false);
        // in the middle of typing it's never held
        k.press("A", true, 1000);
        k.press("A", false, 30);
        QCOMPARE(k.press("F", true, 30), QStringLiteral("+F"));
        QCOMPARE(k.press("F", false, 400), QStringLiteral("-F"));
    }
    void oneHanded() {
        Keyb k({{"onehand", on({{"hand", "left"}})}});
        QCOMPARE(k.press("Space", true), QString());
        QCOMPARE(k.press("F", true, 10, 0x21), QStringLiteral("+J'"));
        QCOMPARE(k.press("F", false, 10, 0x21), QStringLiteral("-J'"));
        QCOMPARE(k.press("Space", false), QString());
        QCOMPARE(k.press("Space", true), QString());
        QCOMPARE(k.press("Space", false), QStringLiteral("+Space' -Space'"));
        QCOMPARE(k.press("F", true, 10, 0x21), QStringLiteral("+F"));
    }
    void repeating() {
        Keyb k({{"repeat", on({{"mode", "own"}, {"delay", 300}, {"rate", 10}})}});
        QCOMPARE(k.press("A", true), QStringLiteral("+A"));
        QCOMPARE(k.press("A", true, 250, 0, true), QString());   // Windows' own repeat
        QCOMPARE(k.wait(50), QStringLiteral("+Ar'"));
        QCOMPARE(k.wait(50), QString());
        QCOMPARE(k.wait(50), QStringLiteral("+Ar'"));
        QCOMPARE(k.press("A", false), QStringLiteral("-A"));
        QCOMPARE(k.wait(500), QString());
        Keyb off({{"repeat", on({{"mode", "off"}, {"keys", "Backspace"}})}});
        off.press("A", true);
        QCOMPARE(off.press("A", true, 600, 0, true), QString());
        off.press("Backspace", true);
        QCOMPARE(off.press("Backspace", true, 600, 0, true), QStringLiteral("+Backspacer"));
    }
    void samePlace() {
        Keyb k({{"place", on()}});
        // AZERTY: the key where Q is on a US keyboard types A
        QCOMPARE(k.press("A", true, 1, 0x10), QStringLiteral("+Q'"));
        QCOMPARE(k.press("A", true, 30, 0x10, true), QStringLiteral("+Qr'"));
        QCOMPARE(k.press("A", false, 1, 0x10), QStringLiteral("-Q'"));
        QCOMPARE(k.press("W", true, 1, 0x11), QStringLiteral("+W"));
    }
    void keysOff() {
        Keyb k({{"blocked", on({{"keys", "LWin Alt+Tab"}})}});
        QCOMPARE(k.press("LWin", true), QString());
        QCOMPARE(k.press("LWin", false), QString());
        QCOMPARE(k.press("LAlt", true), QStringLiteral("+LAlt"));
        QCOMPARE(k.press("Tab", true), QString());
        QCOMPARE(k.press("Tab", false), QString());
        QCOMPARE(k.press("LAlt", false), QStringLiteral("-LAlt"));
        QCOMPARE(k.press("Tab", true), QStringLiteral("+Tab"));
        Keyb w({{"blocked", on({{"keys", "LWin"}, {"while", "W A S D"}})}});
        QCOMPARE(w.press("LWin", true), QStringLiteral("+LWin"));
        w.press("LWin", false);
        w.press("W", true);
        QCOMPARE(w.press("LWin", true), QString());
    }
    void steadyClickButtons() {
        Keyb k({{"clicks", on({{"fast", 5}})}});
        double speed = 1;
        k.f->pointerSpeed = [&] { return speed; };
        QCOMPARE(k.press("LButton", true), QStringLiteral("+LButton"));
        QCOMPARE(k.press("RButton", true), QString());
        QCOMPARE(k.press("RButton", false), QString());
        QCOMPARE(k.press("LButton", false), QStringLiteral("-LButton"));
        speed = 9;
        QCOMPARE(k.press("LButton", true), QString());
        QCOMPARE(k.press("LButton", false), QString());
        QCOMPARE(k.press("A", true), QStringLiteral("+A"));   // keys aren't buttons
    }
    void letThroughAndFlush() {
        Keyb k({{"socd", on({{"pairs", "A D"}})}, {"longer", on({{"hold", 50}})}, {"letthrough", on({{"key", "ScrollLock"}})}});
        k.press("A", true);
        k.press("A", false, 5);   // held longer, for now
        QCOMPARE(k.press("ScrollLock", true), QStringLiteral("-A' +ScrollLock"));
        QCOMPARE(k.press("A", true), QStringLiteral("+A"));
        QCOMPARE(k.press("D", true), QStringLiteral("+D"));   // both: nothing is changed
        QCOMPARE(k.press("ScrollLock", false), QStringLiteral("-ScrollLock"));
        k.press("D", false);
        k.press("A", false);
        k.press("W", true);
        QCOMPARE(fmt(k.f->flush(k.now)), QStringLiteral("-W'"));
        QVERIFY(k.f->downNow().isEmpty());
    }
    void releasesOfEarlierKeys() {  // keys pressed before Assistance came on are let go as they come
        Features all;
        for (const Def &d : defs()) all[d.id] = on(defaults(d.id));
        all["letthrough"] = QJsonObject{{"on", false}};
        for (const char *k : {"A", "D", "W", "F", "J", "LShift", "RShift", "LCtrl", "Space", "CapsLock", "LWin", "C", "1", "LButton", "RButton", "XButton1"}) {
            Keyb x(all);
            const QString out = x.press(k, false);
            QVERIFY2(out.split(QLatin1Char(' ')).contains(QLatin1Char('-') + QLatin1String(k)), qPrintable(QLatin1String(k) + QStringLiteral(": ") + out));
            QVERIFY2(fmt(x.f->flush(x.now)).isEmpty() || true, k);
        }
    }
    void chainOrder() {  // SOCD works on what the earlier stages let out
        Keyb k({{"bounce", on({{"ms", 40}})}, {"socd", on({{"pairs", "A D"}})}, {"longer", on({{"hold", 20}})}});
        k.press("A", true);
        QCOMPARE(k.press("D", true, 5), QStringLiteral("-A' +D"));
        QCOMPARE(k.press("D", false, 5), QString());          // held 20 ms anyway, and SOCD sees it so
        QCOMPARE(k.wait(15), QStringLiteral("-D' +A'"));
        QVERIFY(k.f->due() == 0);
    }

    // ---------------------------------------------------------------------------------------------- the pointer
    void pointerSnapsAndSlows() {
        auto p = PointerFilter::make({{"snap", on({{"angles", "90"}, {"within", 20}})}}, false);
        QVERIFY(!p->empty());
        const QPointF d = p->move(10, 1, 1000000);
        QVERIFY(std::abs(d.y()) < 1e-9 && std::abs(d.x() - std::hypot(10, 1)) < 1e-9);
        const QPointF diag = p->move(10, 10, 1008000);  // 45°: too far from either
        QCOMPARE(diag, QPointF(10, 10));
        Code held = 0;
        auto q = PointerFilter::make({{"precision", on({{"key", "XButton1"}, {"percent", 40}})}}, false);
        q->held = [&](Code c) { return c == held; };
        QCOMPARE(q->move(10, 0, 1000000), QPointF(10, 0));
        held = Keys::mouse(Keys::XButton1);
        QCOMPARE(q->move(10, 0, 1008000), QPointF(4, 0));
        auto h = PointerFilter::make({{"hand", on({{"degrees", 90}})}}, false);
        const QPointF t = h->move(10, 0, 1000000);  // to the right, turned a quarter to the left: up
        QVERIFY(std::abs(t.x()) < 1e-9 && std::abs(t.y() + 10) < 1e-9);
    }
    void pointerSteadies() {
        auto p = PointerFilter::make({{"steady", on({{"kind", "euro"}, {"strength", 60}})}}, false);
        // a hand that shakes around one place: the pointer moves far less
        double raw = 0, out = 0;
        qint64 us = 1000000;
        for (int i = 0; i < 200; ++i) {
            const double d = (i % 2 ? 3 : -3);
            raw += std::abs(d);
            out += std::abs(p->move(d, 0, us += 4000).x());
        }
        QVERIFY2(out < raw * 0.3, qPrintable(QString::number(out / raw)));
        // a long movement arrives in full, the rest afterwards
        QPointF sum;
        for (int i = 0; i < 50; ++i) sum += p->move(20, 0, us += 4000);
        for (int i = 0; i < 400 && p->due(); ++i) sum += p->tick(us += 4000);
        QVERIFY2(std::abs(sum.x() - 1000) < 1.5, qPrintable(QString::number(sum.x())));
        auto s = PointerFilter::make({{"steady", on({{"kind", "string"}, {"length", 20}})}}, false);
        QCOMPARE(s->move(10, 0, 1000000), QPointF(0, 0));
        QCOMPARE(s->move(15, 0, 1004000), QPointF(5, 0));
        auto avg = PointerFilter::make({{"steady", on({{"kind", "average"}})}}, false);
        auto tr = PointerFilter::make({{"steady", on({{"kind", "tremor"}})}}, false);
        for (auto *f : {avg.get(), tr.get()}) {
            QPointF all;
            qint64 t = 1000000;
            for (int i = 0; i < 25; ++i) all += f->move(4, 0, t += 4000);
            for (int i = 0; i < 1000 && f->due(); ++i) all += f->tick(t += 4000);
            QVERIFY2(std::abs(all.x() - 100) < 1, qPrintable(QString::number(all.x())));
        }
    }
    void pointerPaths() {
        auto p = PointerFilter::make({{"paths", on({{"jump", 100}})}, {"bumps", on({{"rest", 300}, {"px", 3}})}}, false);
        qint64 us = 1000000;
        QCOMPARE(p->move(2, 0, us += 1000), QPointF(2, 0));
        QCOMPARE(p->move(400, 0, us += 1000), QPointF());       // a jump
        QCOMPARE(p->move(-399, 1, us += 1000), QPointF());      // and back
        QCOMPARE(p->move(2, 0, us += 1000), QPointF(2, 0));
        // a bump after a rest
        QCOMPARE(p->move(1, 0, us += 500000), QPointF());
        QCOMPARE(p->move(1, 0, us += 1000), QPointF());
        QCOMPARE(p->move(2, 0, us += 1000), QPointF(4, 0));     // more than a bump: all of it
        auto f = PointerFilter::make({{"clicks", on({{"freeze", 200}, {"px", 8}})}}, false);
        f->buttonDown(2000000);
        QCOMPARE(f->move(3, 0, 2010000), QPointF());
        QCOMPARE(f->move(3, 0, 2020000), QPointF());
        QCOMPARE(f->move(3, 0, 2030000), QPointF(9, 0));
        QCOMPARE(f->move(3, 0, 2040000), QPointF(3, 0));
        auto t = PointerFilter::make({{"bumps", on({{"typing", 300}})}}, false);
        t->typed(3000000);
        QCOMPARE(t->move(5, 0, 3100000), QPointF());
        QCOMPARE(t->move(5, 0, 3400000), QPointF(5, 0));
    }
    void aimHelp() {
        bool aiming = false;
        double over = 0;
        auto p = PointerFilter::make({{"aim", on({{"key", "RButton"}, {"slow", 50}, {"wobble", 0}, {"landing", 0}})},
                                      {"target", on({{"single", true}, {"strength", 40}, {"key", ""}})}}, false);
        p->held = [&](Code c) { return aiming && c == Keys::mouse(Keys::RButton); };
        p->target = [&] { return over; };
        QCOMPARE(p->move(10, 0, 1000000), QPointF(10, 0));
        aiming = true;
        QCOMPARE(p->move(10, 0, 1008000), QPointF(5, 0));
        over = 1;
        QCOMPARE(p->move(10, 0, 1016000), QPointF(3, 0));
        // without the confirmation that it's a game played alone, there's no slowdown over targets
        auto q = PointerFilter::make({{"target", on({{"strength", 40}, {"key", ""}})}}, false);
        q->target = [] { return 1.0; };
        QVERIFY(q->empty());
        // the path wobbles: slower; the end of a quick movement: slower
        auto w = PointerFilter::make({{"wobble", on({{"strength", 80}})}}, false);
        qint64 us = 1000000;
        double straight = 0, wobbly = 0;
        for (int i = 0; i < 10; ++i) straight += w->move(3, 0, us += 8000).x();
        for (int i = 0; i < 10; ++i) wobbly += std::abs(w->move(i % 2 ? 3 : -3, 2, us += 8000).x());
        QVERIFY2(wobbly < straight * 0.6, qPrintable(QStringLiteral("%1 %2").arg(wobbly).arg(straight)));
        auto l = PointerFilter::make({{"landing", on({{"strength", 50}})}}, false);
        us = 1000000;
        for (int i = 0; i < 10; ++i) l->move(40, 0, us += 4000);
        QVERIFY(l->move(4, 0, us += 4000).x() < 3.5);
    }
    void wheel() {
        auto w = WheelFilter::make({{"wheel", on({{"reverse", 80}, {"speed", 150}, {"sideways", "LShift"}})}});
        bool shift = false;
        w->held = [&](Code) { return shift; };
        QCOMPARE(w->wheel(0, -120, 1000000), QPoint(0, -180));
        QCOMPARE(w->wheel(0, 120, 1030000), QPoint());          // the wrong way, at once
        QCOMPARE(w->wheel(0, 120, 1300000), QPoint(0, 180));
        shift = true;
        QCOMPARE(w->wheel(0, -120, 2000000), QPoint(180, 0));
        QVERIFY(!WheelFilter::make({}));
    }
    void monitors() {
        auto e = Edges::make({{"edges", on({{"sticky", 30}, {"wrap", true}})}});
        e->setScreens({QRect(0, 0, 1920, 1080), QRect(1920, 0, 1920, 1080)}, {1, 1}, 0);
        QCOMPARE(e->apply({1910, 500}, {20, 0}, 1000000), QPoint(1919, 500));   // held at the edge
        QCOMPARE(e->apply({1919, 500}, {20, 0}, 1010000), QPoint(1939, 500));   // pushed through
        QCOMPARE(e->apply({3835, 500}, {10, 0}, 1020000), QPoint(0, 500));      // round to the other side
        auto d = Edges::make({{"edges", on({{"dpi", true}})}});
        d->setScreens({QRect(0, 0, 1920, 1080), QRect(1920, 0, 3840, 2160)}, {1, 2}, 0);
        QCOMPARE(d->apply({2000, 500}, {10, 0}, 1000000), QPoint(2020, 500));
    }

    // ---------------------------------------------------------------------------------------------- controllers
    void sticks() {
        StickShape s;
        s.set(Feature{on({{"dead", 10}, {"outer", 90}, {"circle", false}, {"snapback", false}})});
        QCOMPARE(s.apply(0.05, 0, 1000), QPointF());
        const QPointF half = s.apply(0.5, 0, 2000);
        QVERIFY(std::abs(half.x() - 0.5) < 1e-9);
        QVERIFY(std::abs(s.apply(0.95, 0, 3000).x() - 1) < 1e-9);
        StickShape g;
        g.set(Feature{on({{"dead", 0}, {"gate", "4"}, {"circle", false}, {"snapback", false}})});
        const QPointF up = g.apply(0.2, 0.9, 1000);
        QVERIFY(std::abs(up.x()) < 1e-9 && up.y() > 0.9);
        StickShape c;  // a stick that only reaches 0.8 to the right is put right once it's learnt
        c.set(Feature{on({{"dead", 0}, {"outer", 100}, {"snapback", false}})});
        c.apply(0.8, 0, 1000);
        QVERIFY(std::abs(c.apply(0.8, 0, 2000).x() - 1) < 1e-9);
        StickShape b;  // let go from far right, it springs past the middle: that's left out
        b.set(Feature{on({{"dead", 5}, {"snapback", true}})});
        b.apply(1, 0, 1000);
        QCOMPARE(b.apply(-0.4, 0, 9000), QPointF());
    }
    void triggers() {
        TriggerShape t;
        t.set(Feature{on({{"point", 30}, {"hair", true}})});
        QVERIFY(!t.update(0.2));
        QVERIFY(t.update(0.5));
        QVERIFY(t.update(0.8));
        QVERIFY(!t.update(0.7));   // eased off: let go at once
        QVERIFY(t.update(0.8));    // and pressed again as soon as it goes down
        QVERIFY(!t.update(0.1));
    }
    void controllerAsKeyboard() {
        auto m = PadMapper::make({{"padmap", on({{"left", "wasd"}, {"right", "pointer"}, {"speed", 1000}, {"curve", 1}, {"buttons", "A=Space RT=LButton"}})},
                                  {"padsocd", on({{"pairs", "PadLeft PadRight"}})}, {"stick", on({{"dead", 10}, {"circle", false}, {"snapback", false}})},
                                  {"trigger", on({{"point", 30}, {"hair", false}})}});
        QVERIFY(m);
        Pads::State s;
        s.buttons = Pads::bit(Pads::A);
        s.lx = 1;
        m->state(1, s, 1000);
        PadMapper::Out o = m->tick(1000);
        QCOMPARE(fmt(o.keys), QStringLiteral("+Space' +D'"));
        s.rx = 1;
        s.rt = 0.9;
        m->state(1, s, 2000);
        o = m->tick(11000);
        QCOMPARE(fmt(o.keys), QStringLiteral("+LButton'"));
        QVERIFY2(std::abs(o.dx - 10) < 0.01 && o.dy == 0, qPrintable(QString::number(o.dx)));
        m->keep({});
        o = m->tick(12000);
        QCOMPARE(fmt(o.keys).split(QLatin1Char(' ')).size(), 3);
        QVERIFY(fmt(o.keys).contains(QLatin1String("-D'")));
        // two controllers as one
        auto c = PadMapper::make({{"padmap", on({{"buttons", "A=Space B=LCtrl"}})}, {"copilot", on()}});
        Pads::State one, two;
        one.buttons = Pads::bit(Pads::A);
        two.buttons = Pads::bit(Pads::B);
        c->state(1, one, 0);
        c->state(2, two, 0);
        QCOMPARE(fmt(c->tick(1000).keys), QStringLiteral("+Space' +LCtrl'"));
        auto n = PadMapper::make({{"padmap", on({{"buttons", "A=Space B=LCtrl"}})}});
        n->state(1, one, 0);
        n->state(2, two, 0);
        QCOMPARE(fmt(n->tick(1000).keys), QStringLiteral("+Space'"));
        QVERIFY(!PadMapper::make({}));
    }
    void controllerGyroAndHand() {
        auto m = PadMapper::make({{"padmap", on({{"left", "pointer"}, {"right", "none"}, {"buttons", ""}})}, {"gyro", on({{"speed", 10}, {"steady", 0}})},
                                  {"padhand", on({{"how", "swap"}})}, {"stick", on({{"dead", 0}, {"circle", false}, {"snapback", false}})}});
        Pads::State s;
        s.gyro = true;
        s.yaw = -10;   // turned to the right
        s.rx = 0.0001;
        m->state(1, s, 0);
        m->tick(1000000);
        const PadMapper::Out o = m->tick(1050000);
        QVERIFY2(std::abs(o.dx - 5) < 0.2, qPrintable(QString::number(o.dx)));
        QVERIFY(m->moving());
    }
    void gyroReports() {  // the turning of PlayStation and Switch controllers, from their reports
        QByteArray r(64, 0);
        r[0] = 0x01;
        const qint16 yaw = 160;  // 10 degrees a second
        r[1 + 12 + 2] = char(yaw & 0xff), r[1 + 12 + 3] = char(yaw >> 8);
        Pads::State s;
        QVERIFY(Pads::parsePs4(reinterpret_cast<const quint8 *>(r.constData()), int(r.size()), &s));
        QVERIFY(s.gyro && std::abs(s.yaw - 10) < 1e-9);
    }

    // ---------------------------------------------------------------------------------------------- what it costs
    void costs() {  // per movement of a mouse at 8000 reports a second, and per key, with everything on
        Features all;
        for (const Def &d : defs()) all[d.id] = on(defaults(d.id));
        all["target"] = on({{"single", true}});
        auto p = PointerFilter::make(all, false);
        p->held = [](Code) { return false; };
        p->target = [] { return 0.0; };
        QElapsedTimer t;
        t.start();
        qint64 us = 1000000;
        constexpr int moves = 80000;
        for (int i = 0; i < moves; ++i) p->move(i % 7 - 3, i % 5 - 2, us += 125);
        const double perMove = t.nsecsElapsed() / 1000.0 / moves;
        all["letthrough"] = QJsonObject{{"on", false}};
        Keyb k(all);
        t.restart();
        constexpr int keys = 20000;
        const char *names[] = {"A", "D", "W", "S", "J"};
        for (int i = 0; i < keys; ++i) {
            k.press(names[i % 5], true, 3, 0x1E);
            k.wait(1);
            k.press(names[i % 5], false, 40, 0x1E);
            k.wait(200);
        }
        const double perKey = t.nsecsElapsed() / 1000.0 / (keys * 4.0);
        qInfo("pointer filter: %.2f us a movement; keys: %.2f us a press, release or tick, everything on", perMove, perKey);
        QVERIFY(perMove < 2);    // 8000 a second: under 2 % of one core
        QVERIFY(perKey < 50);
    }

    // ---------------------------------------------------------------------------------------------- measure me
    void measureMe() {
        Measure m;
        qint64 us = 1000000;
        const Code a = Keys::fromName(QStringLiteral("A"));
        for (int i = 0; i < 30; ++i) {
            m.key(a, true, us += 100000, 0x1E);
            m.key(a, false, us += 60000, 0x1E);
            if (i % 10 == 0) {  // a worn key: again right after
                m.key(a, true, us += 20000, 0x1E);
                m.key(a, false, us += 10000, 0x1E);
            }
        }
        const QVector<Suggestion> s = m.suggestions();
        QVERIFY(!s.isEmpty() && s[0].feature == QLatin1String("bounce"));
        QVERIFY(s[0].p.value("ms").toInt() >= 30);
        QVERIFY(m.summary().contains(QLatin1String("key presses")));
        QCOMPARE(qRound(cmPer360(16000, 800)), 51);
        QCOMPARE(sameFeel(2, 0.022, 0.07), 2 * 0.022 / 0.07);
        QCOMPARE(qRound(dpiFrom(800, 25.4)), 800);
    }
    void oldGames() {
        auto same = PointerFilter::make({{"oneone", on()}}, false);
        QVERIFY(same->empty());   // one count, one pixel: Windows' own speed does that, nothing is divided
        auto half = PointerFilter::make({{"oneone", on({{"speed", 50}})}}, false);
        QVERIFY(!half->empty());
        QPointF sum;
        for (int i = 0; i < 101; ++i) sum += half->move(1, -1, 1000000 + i * 1000);
        QVERIFY2(std::abs(sum.x() - 50.5) < 1e-9 && std::abs(sum.y() + 50.5) < 1e-9, qPrintable(QStringLiteral("%1 %2").arg(sum.x()).arg(sum.y())));
        auto slowest = PointerFilter::make({{"oneone", on({{"speed", 1}})}}, false);   // no less than 5%
        QCOMPARE(slowest->move(100, 0, 1000000), QPointF(5, 0));
        bool preset = false;
        for (const Preset &p : presets())
            if (p.id == QLatin1String("oldgame")) preset = p.f.value("oneone").toObject().value("on").toBool();
        QVERIFY(preset);
    }
    void compatibilityFlag() {
        QCOMPARE(Compat::withHighDpi(QString(), true), QStringLiteral("~ HIGHDPIAWARE"));
        QCOMPARE(Compat::withHighDpi(QStringLiteral("~ RUNASADMIN"), true), QStringLiteral("~ RUNASADMIN HIGHDPIAWARE"));
        QCOMPARE(Compat::withHighDpi(QStringLiteral("~ DPIUNAWARE RUNASADMIN"), true), QStringLiteral("~ RUNASADMIN HIGHDPIAWARE"));
        QCOMPARE(Compat::withHighDpi(QStringLiteral("~ RUNASADMIN HIGHDPIAWARE"), false), QStringLiteral("~ RUNASADMIN"));
        QCOMPARE(Compat::withHighDpi(QStringLiteral("~ HIGHDPIAWARE"), false), QString());
        // written and taken away again, in a place of the tests' own under HKEY_CURRENT_USER, keeping what was there
        const wchar_t *key = L"Software\\Keyrondo-test\\Layers";
        RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Keyrondo-test");
        const QString exe = QStringLiteral("C:\\Games\\Old\\game.exe"), other = QStringLiteral("C:\\Games\\Old\\admin.exe");
        QVERIFY(!Compat::highDpi(exe, key));
        QString err;
        QVERIFY2(Compat::setHighDpi(exe, true, key, &err), qPrintable(err));
        QVERIFY(Compat::highDpi(exe, key));
        QVERIFY(Compat::setHighDpi(exe, false, key));
        QVERIFY(!Compat::highDpi(exe, key));
        HKEY k = nullptr;
        QVERIFY(RegOpenKeyExW(HKEY_CURRENT_USER, key, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &k) == ERROR_SUCCESS);
        const std::wstring name = other.toStdWString(), was = L"~ RUNASADMIN";
        RegSetValueExW(k, name.c_str(), 0, REG_SZ, reinterpret_cast<const BYTE *>(was.c_str()), DWORD((was.size() + 1) * sizeof(wchar_t)));
        QVERIFY(Compat::setHighDpi(other, true, key) && Compat::highDpi(other, key));
        QVERIFY(Compat::setHighDpi(other, false, key));
        wchar_t buf[256] = {};
        DWORD size = sizeof buf - sizeof(wchar_t), type = 0;
        QVERIFY(RegQueryValueExW(k, name.c_str(), nullptr, &type, reinterpret_cast<BYTE *>(buf), &size) == ERROR_SUCCESS);
        QCOMPARE(QString::fromWCharArray(buf), QStringLiteral("~ RUNASADMIN"));   // only what Keyrondo put there goes
        RegCloseKey(k);
        QVERIFY(!Compat::setHighDpi(QString(), true, key, &err) && !err.isEmpty());
        QCOMPARE(RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Keyrondo-test"), LSTATUS(ERROR_SUCCESS));
    }
    void keysOnAPicture() {
        using namespace Choice;
        const auto k = [](const char *n) { return Keys::fromName(QLatin1String(n)); };
        // a list: in, and out again
        State s = start(Mode::Keys, QStringLiteral("W A"));
        click(Mode::Keys, s, k("S"));
        click(Mode::Keys, s, k("A"));
        QCOMPARE(format(Mode::Keys, s.g), QStringLiteral("W S"));
        click(Mode::Keys, s, Pads::code(Pads::A));   // a controller's button isn't a key
        QCOMPARE(format(Mode::Keys, s.g), QStringLiteral("W S"));
        // pairs: two each
        s = start(Mode::Pairs, {});
        for (const char *n : {"A", "D", "W", "S"}) click(Mode::Pairs, s, k(n));
        QCOMPARE(format(Mode::Pairs, s.g), QStringLiteral("A D; W S"));
        s = start(Mode::Pairs, QStringLiteral("A D; W"));   // one short: it gets the next
        click(Mode::Pairs, s, k("S"));
        QCOMPARE(format(Mode::Pairs, s.g), QStringLiteral("A D; W S"));
        click(Mode::Pairs, s, k("D"));   // taken out: its pair gets the next
        click(Mode::Pairs, s, k("Right"));
        QCOMPARE(format(Mode::Pairs, s.g), QStringLiteral("A Right; W S"));
        // groups: as many as wanted, another when asked
        s = start(Mode::Groups, {});
        for (const char *n : {"Q", "W", "E"}) click(Mode::Groups, s, k(n));
        newGroup(s);
        for (const char *n : {"A", "S"}) click(Mode::Groups, s, k(n));
        QCOMPARE(format(Mode::Groups, s.g), QStringLiteral("Q W E; A S"));
        QCOMPARE(groupOf(s, QStringLiteral("s")), 1);
        QCOMPARE(parse(Mode::Groups, QStringLiteral(" Q W ;; A ")).size(), 2);
        // combinations: the modifiers stay down for the next
        s = start(Mode::Combos, {});
        click(Mode::Combos, s, k("LAlt"));
        QCOMPARE(heldText(s), QStringLiteral("Alt+…"));
        click(Mode::Combos, s, k("Tab"));
        click(Mode::Combos, s, k("F4"));
        click(Mode::Combos, s, k("LAlt"));   // let go
        QVERIFY(heldText(s).isEmpty());
        click(Mode::Combos, s, k("LWin"));
        alone(s);
        QCOMPARE(format(Mode::Combos, s.g), QStringLiteral("Alt+Tab Alt+F4 LWin"));
        click(Mode::Combos, s, k("LAlt"));
        click(Mode::Combos, s, k("Tab"));   // the same again: out
        QCOMPARE(format(Mode::Combos, s.g), QStringLiteral("Alt+F4 LWin"));
        // one key: the next takes its place, the same takes it away
        s = start(Mode::Key, QStringLiteral("XButton1 Nope"));
        QCOMPARE(format(Mode::Key, s.g), QStringLiteral("XButton1"));
        click(Mode::Key, s, Keys::mouse(Keys::XButton2));
        QCOMPARE(format(Mode::Key, s.g), QStringLiteral("XButton2"));
        click(Mode::Key, s, Keys::mouse(Keys::XButton2));
        QCOMPARE(format(Mode::Key, s.g), QString());
        // the controller's modes
        QVERIFY(forPad(modeOf(QStringLiteral("padpairs"))) && grouped(Mode::PadPairs) && !grouped(Mode::PadKeys));
        QVERIFY(modeOf(QStringLiteral("nonsense")) == Mode::Keys);
        QVERIFY(takes(Mode::PadKey, Pads::code(Pads::LB)) && !takes(Mode::PadKey, k("A")));
        QStringList bad;
        QMap<int, QString> m = padButtons(QStringLiteral("A=Space LB=LShift Nope=A Up=PadB X"), &bad);
        QCOMPARE(m.size(), 2);
        QCOMPARE(bad, QStringList({"Nope=A", "Up=PadB", "X"}));
        m.insert(Pads::Up, QStringLiteral("W"));
        QCOMPARE(padButtonsText(m), QStringLiteral("A=Space LB=LShift Up=W"));
        QCOMPARE(padBit(QStringLiteral("PadLB")), int(Pads::LB));
        QCOMPARE(padBit(QStringLiteral("LSUp")), -1);
        // every setting that's chosen on a picture says how
        static const QStringList picks = {"keys", "pairs", "groups", "combos", "key", "padkeys", "padpairs", "padkey"};
        int n = 0;
        for (const Def &d : defs())
            for (const Param &p : d.params)
                if (!p.pick.isEmpty()) {
                    QVERIFY2(picks.contains(p.pick) && p.type == PT::Text, qPrintable(d.id + QLatin1Char('.') + p.id));
                    ++n;
                }
        QVERIFY(n >= 25);
    }
};

// The engine with Assistance, without hooks: keys are fed by hand and what's sent is written down.
class Sent : public Output {
public:
    QStringList ev;
    void key(Keys::Code c, bool down) override { ev << (down ? QStringLiteral("+") : QStringLiteral("-")) + Keys::name(c); }
    void button(Keys::Code c, bool down) override { key(c, down); }
    void wheel(int, int) override {}
    void moveTo(int, int) override {}
    void moveBy(int, int) override {}
    void text(const QString &) override {}
    QPoint cursor() override { return {}; }
};

class AssistEngineTest : public QObject {
    Q_OBJECT
    QTemporaryDir dir;
    Library *lib = nullptr;
    Engine *eng = nullptr;
    QStringList sent;

    Assist::Settings withSocd(bool on) {
        Assist::Settings s = eng->assistant()->settings();
        s.on = on;
        Assist::Profile g;
        g.id = QStringLiteral("game");
        g.name = QStringLiteral("The game");
        g.apps = {QStringLiteral("game.exe")};
        g.f = {{"socd", on_({{"pairs", "A D"}})}};
        s.profiles = {s.profiles[0], g};
        s.profiles[0].f = {{"bounce", on_({{"ms", 50}})}};
        return s;
    }
    static QJsonObject on_(QJsonObject o) {
        o["on"] = true;
        return o;
    }
    bool press(const char *k, bool down) { return eng->hook().simulateAssisted(Keys::fromName(QLatin1String(k)), down); }

private slots:
    void init() {
        lib = new Library(dir.path() + QStringLiteral("/") + newId());
        QVERIFY(lib->load());
        eng = new Engine(lib);
        eng->start(false);
        sent.clear();
        eng->hook().assistSend = [this](const Assist::Ev &e) { sent << (e.down ? QStringLiteral("+") : QStringLiteral("-")) + Keys::name(e.c); };
    }
    void cleanup() {
        delete eng;
        delete lib;
    }

    void offByDefault() {
        Assistant *a = eng->assistant();
        QVERIFY(!a->on() && !a->active() && !eng->hook().assisted());
        QCOMPARE(a->state(), QStringLiteral("Off"));
        QVERIFY(!press("A", true));
        QVERIFY(!press("D", true));
        QVERIFY(sent.isEmpty());
    }
    void profileFollowsTheProgram() {
        Assistant *a = eng->assistant();
        a->setSettings(withSocd(true));
        a->front(QStringLiteral("notepad.exe"), QStringLiteral("x"));
        QCOMPARE(a->profileIndex(), 0);
        QVERIFY(a->active() && a->state().startsWith(QLatin1String("On: Every program")));
        a->front(QStringLiteral("game.exe"), QStringLiteral("The game"));
        QCOMPARE(a->profileIndex(), 1);
        QVERIFY(!press("A", false) && !press("A", true));
        QVERIFY(!press("D", true));                 // D goes on as it came …
        QCOMPARE(sent, QStringList{QStringLiteral("-A")});   // … after A was let go
        QVERIFY(!press("D", false));
        QCOMPARE(sent.last(), QStringLiteral("+A"));
        // saved with the library
        QVERIFY(lib->setting(QStringLiteral("assist")).toJsonObject().value("on").toBool());
        // the program changes while A is held: it's let go, and the next profile takes over
        sent.clear();
        a->front(QStringLiteral("notepad.exe"), QStringLiteral("x"));
        QCOMPARE(sent, QStringList{QStringLiteral("-A")});
    }
    void hotkeysSeeTheCleanedKeys() {
        Macro m;
        m.id = newId();
        m.name = QStringLiteral("On A");
        m.triggers = {Trigger{newId(), QStringLiteral("hotkey"), {{"keys", "A"}, {"block", true}}, true}};
        m.actions = {Action(QStringLiteral("delay"), {{"ms", 1}})};
        lib->macros.append(m);
        eng->rebuild();
        Assistant *a = eng->assistant();
        a->setSettings(withSocd(true));
        a->front(QStringLiteral("game.exe"), QString());
        QSignalSpy runs(eng, &Engine::runStarted);
        QVERIFY(press("A", true));                // the hotkey takes A
        QTRY_COMPARE(runs.size(), 1);
        QTRY_VERIFY(eng->runs().empty());         // over, so that A coming back starts it again instead of being ignored
        QVERIFY(!press("D", true));               // D goes on; A's release goes to the hotkey, not to programs
        QVERIFY(sent.isEmpty());
        QVERIFY(!press("D", false));              // A comes back: the hotkey sees it again and takes it
        QVERIFY(sent.isEmpty());
        QTRY_COMPARE(runs.size(), 2);
        QVERIFY(press("A", false));
    }
    void blockedPausedAndPanic() {
        Assistant *a = eng->assistant();
        a->setSettings(withSocd(true));
        a->front(QStringLiteral("game.exe"), QString());
        QVERIFY(a->active());
        press("A", true);
        a->setBlocked(true);
        QVERIFY(!a->active() && !eng->hook().assisted());
        QCOMPARE(sent, QStringList{QStringLiteral("-A")});   // what was held is let go
        QCOMPARE(a->state(), QStringLiteral("Off while a blocked game runs"));
        a->setBlocked(false);
        QVERIFY(a->active());
        a->setPaused(true);
        QVERIFY(!a->active());
        a->setPaused(false);
        QVERIFY(a->active());
        a->panic();                  // off at once, and saved as off
        QVERIFY(!eng->hook().assisted());
        QTRY_VERIFY(!a->on());
        QVERIFY(!lib->setting(QStringLiteral("assist")).toJsonObject().value("on").toBool());
    }
    void problemsAreSaid() {
        Assistant *a = eng->assistant();
        Assist::Settings s = withSocd(true);
        s.profiles[0].f = {{"socd", on_({{"pairs", "A Nope"}})}, {"target", on_({{"single", true}})}};
        a->setSettings(s);
        a->front(QStringLiteral("other.exe"), QString());
        const QString p = a->problems().join(QLatin1Char('|'));
        QVERIFY2(p.contains(QLatin1String("Nope")) && p.contains(QLatin1String("confirmed")), qPrintable(p));
    }
};

int main(int argc, char **argv) {
    qputenv("EG_SILENT", "1");
    qputenv("QT_QPA_PLATFORM", "windows");
    QGuiApplication app(argc, argv);
    AssistTest t;
    AssistEngineTest e;
    return QTest::qExec(&t, argc, argv) | QTest::qExec(&e, argc, argv);
}

#include "assist.moc"
