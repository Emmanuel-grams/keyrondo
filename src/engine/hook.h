// The low-level keyboard and mouse hooks. They live on a thread of their own, only look things up in a table and
// pass on what happened: Windows throws out hooks that take their time.
#pragma once
#include <QHash>
#include <QSet>
#include <QStringList>
#include <QVector>
#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include "core/keys.h"
#include "engine/assistlive.h"
#include "engine/clock.h"

struct HookEvent {
    // Flush: let go of everything. While inputs are watched: Seen, as it comes (index: 1 when it's kept from programs, 2 when
    // Keyrondo sent it itself), and From, the same again with its device. From without a code: another mouse moves now
    // Gesture: a mouse gesture; index 0 it begins at x, y, 1 the pointer is at x, y, 2 it's drawn, 3 it was a click or a drag after all
    enum Type { Hot, Bind, Key, Move, Raw, Capture, Flush, Panic, Seen, From, Gesture } type;
    int index = -1;         // Hot: which entry; Bind: the layer it was found in
    Keys::Code code = 0;
    bool down = false;
    bool repeat = false;
    quint8 mods = 0;        // held when it happened
    bool caps = false;
    quint32 scan = 0;
    int x = 0, y = 0;       // pointer position, or the raw movement
    qint64 us = 0;
    int gen = 0;            // Hot, Bind: the table it was matched with
    int dev = -1;           // which device, as Devices counts them; -1: unknown
};

class Hook {
public:
    struct Hot {
        Keys::Combo combo;
        bool block = true, any = false, system = false;  // system: also while suspended or recording
        QStringList from;   // only from these devices; empty: from any
        bool sure = false;  // every device that's connected is one of them: nobody has to be asked
        bool late = false;  // keeps a keyboard's key from programs and finds out at the release which keyboard it was
    };
    struct Table {
        QVector<Hot> hots;
        QHash<Keys::Code, QVector<int>> byCode;
        QVector<QSet<Keys::Code>> layers;
        bool typing = false;   // someone wants every key press
        bool mouse = false;    // the mouse hook is needed
        bool moves = false;    // someone wants pointer movement
        bool rawKeys = false, rawMouse = false;  // some hotkey has to know the device
        bool typingDevs = false;                 // and so do those who want every key press
        QSet<Keys::Code> gestures;               // mouse buttons that draw gestures while held
        int gen = 0;           // counts up with every new table
        // accessibility
        bool sticky = false;   // Ctrl, Shift, Alt and Win may be pressed before a hotkey's key instead of with it
        int bounceMs = 0;      // a key that comes again this soon after its release doesn't count
        void index();
    };

    Hook();
    ~Hook();
    void start();
    void stop();
    void setTable(std::shared_ptr<const Table> t);
    void setSuspended(bool on) { m_suspended = on; }
    void setRecording(bool on, bool moves, bool raw, bool devices = false);
    // Everything that's pressed goes to the dispatcher as well, for the checks. quiet: and hotkeys, bindings and snippets rest.
    void setWatch(bool on, bool quiet);
    // When each mouse has moved lately, in us; forgets it.
    QHash<int, QVector<qint64>> takeMoves();
    void setCapture(bool on);
    // For measuring: raw input of the keyboard rests. Windows leaves this program's hook out while it's on and one of its
    // own windows is in front.
    void setRawRest(bool on);
    void setLayer(int l) { m_layer = l; }
    void setOneShot(int l) { m_oneShot = l; }
    int layer() const { return m_layer; }
    bool isDown(Keys::Code c) const;      // physically
    void forgetKeys();                    // after the secure desktop: key releases were missed
    void reinstall();
    // Takes the keyboard hook out, so that it doesn't slow down a macro at maximum speed. The panic key then comes
    // from Windows' own hotkeys. False: that isn't possible, and the hook stays.
    bool setLight(bool on, const Keys::Combo &panic);
    bool light() const { return m_light; }
    bool working() const { return m_keyboard.load() != nullptr; }
    bool resting() const { return m_watchQuiet; }  // keys are being checked
    // What the hand presses goes to the dispatcher as Seen, without raw input and without changing anything: for tools that
    // show keys.
    void setSee(bool on);
    bool rawKeysOn() const { return m_rawKeysOn; }
    bool seesMouse() const { return m_mouse.load() != nullptr; }

    // the queue, for the thread that handles the events
    bool take(HookEvent &e);
    Clock::Signal &ready() { return m_ready; }
    void post(const HookEvent &e);

    // Which device raw input means by a handle, and whether it fits a rule. Set before start().
    std::function<int(quint64 handle)> who;
    std::function<bool(int dev, const QStringList &rules)> fits;
    // Sends what had been kept from programs after all.
    std::function<void(Keys::Code c, bool down, int wheel)> resend;

    // ---- Assistance: works on the user's own input before anything else here sees it. Null: off.
    void setAssist(std::shared_ptr<AssistLive> a);
    bool assisted() const { return m_assistOn; }
    void setLocked(qint64 untilUs);       // keyboard and mouse do nothing until then (cleaning); Ctrl+Alt+Shift ends it
    bool locked() const { return m_lockedUntil > Clock::us(); }
    void releaseStuck();                  // keys Windows still takes for held, that nobody holds
    std::atomic<int> pressedLeft{0}, pressedRight{0}, clicked{0};   // for Strain
    // What Assistance does, counted on the hook's thread, for the Overview to read now and then.
    struct Counts {
        std::atomic<quint32> keys{0}, clicks{0};      // pressed by the hand
        std::atomic<quint32> in{0}, changed{0};       // keys and buttons Assistance looked at; those it held back or added to
        std::atomic<quint32> moves{0}, moved{0};      // pointer movements; those it changed
        static constexpr int Kept = 64;
        std::atomic<qint32> delay[Kept];              // us, of keys that were held back and let out later
        std::atomic<quint32> delays{0};
        std::atomic<qint32> costNs{0};                // what the last key cost Assistance, in ns
        Counts() {
            for (auto &d : delay) d = 0;
        }
    };
    Counts counts;
    bool handHeld(Keys::Code c) const { return m_phys[slot(c)]; }   // held by the hand
    bool sentHeld(Keys::Code c) const { return m_sent[slot(c)]; }   // held as far as programs go, after Assistance
    // Sends what Assistance lets out. Tests replace it.
    std::function<void(const Assist::Ev &e)> assistSend;
    // Tests: a key as it comes from a keyboard, through Assistance and the matching. True: kept from programs.
    bool simulateAssisted(Keys::Code c, bool down, quint32 scan = 0, bool repeat = false);
    void simulateAssistTime(qint64 us) { assistTick(us); }

    // ---- mouse gestures: the button is kept from programs until it's clear whether a line is drawn; a click or a drag
    // without one goes on to the program after all. Not while the pointer is hidden (a game's camera).
    bool gestureButton(Keys::Code c, bool down, int x, int y, qint64 us);   // true: kept from programs
    void gestureMove(int x, int y, qint64 us);
    bool drawing() const { return m_gButton != 0; }
    std::function<bool()> pointerShown;     // tests replace it

    // Feeds an event through the matching, as if it came from Windows (tests). True: swallowed.
    enum { Ask = -2 };  // the device isn't known yet: raw input will say
    bool simulate(Keys::Code c, bool down, int dev = 0) { return handle(c, down, 0, 0, 0, false, dev); }
    void simulateRaw(Keys::Code c, bool down, int dev, bool unheard = false) { raw(c, 0, down, dev, unheard); }
    void simulateTold(Keys::Code c, quint32 scan, bool down, qint64 us) { tell(c, scan, down, us); }
    bool wasTold(Keys::Code c, quint32 scan, bool down, qint64 us) { return told(c, scan, down, us); }
    void simulateTime(qint64 us) { expire(us); }

private:
    friend struct HookProcs;
    bool handle(Keys::Code c, bool down, quint32 scan, int x, int y, bool caps, int dev, int wheel = 0);
    void raw(Keys::Code c, quint32 scan, bool down, int dev, bool unheard);
    void tell(Keys::Code c, quint32 scan, bool down, qint64 us);
    bool told(Keys::Code c, quint32 scan, bool down, qint64 us);
    bool unheard(Keys::Code c, quint32 scan, bool down);
    void expire(qint64 now);
    void flushKeys(qint64 now);
    void key(HookEvent e, int dev);
    struct Waiting;
    void decide(Waiting &w, int dev);
    void wantTime();
    bool rawOn(Keys::Code c) const;
    void seen(Keys::Code c, bool down, bool repeat, quint32 scan, qint64 us, int how);
    void loop();
    int assistKey(Keys::Code c, bool down, bool repeat, quint32 scan, qint64 us, bool caps);
    void assistOut(const Assist::Ev &e, bool caps);
    void assistTick(qint64 us);
    void assistSwap();
    void armTimer();
    bool lockedNow(Keys::Code c, bool down);
    void install();
    void uninstall();
    void updateMouse();
    bool goLight(bool on, quint32 mods, quint32 vk);
    quint8 mods(Keys::Code except) const;
    void own(Keys::Code c, bool down);
    static int slot(Keys::Code c);

    std::thread m_thread;
    std::atomic<unsigned long> m_threadId{0};
    std::atomic<void *> m_keyboard{nullptr}, m_mouse{nullptr};
    void *m_window = nullptr;
    std::shared_ptr<const Table> m_table;
    std::atomic<bool> m_tableMouse{false}, m_tableMoves{false};
    std::atomic<bool> m_suspended{false}, m_recording{false}, m_recMoves{false}, m_recRaw{false}, m_capture{false};
    std::atomic<bool> m_light{false}, m_rawRest{false}, m_recDevs{false}, m_watch{false}, m_watchQuiet{false};
    std::atomic<bool> m_tableRawKeys{false}, m_tableRawMouse{false}, m_rawKeysOn{false}, m_rawMouseOn{false};
    std::atomic<int> m_layer{0}, m_oneShot{-1};
    std::atomic<quint32> m_gestureButtons{0};   // 1 << the mouse button's number
    Keys::Code m_gButton = 0;                   // held for a gesture; on the hook's thread
    int m_gx = 0, m_gy = 0;
    qint64 m_gAt = 0;
    bool m_gMoved = false, m_gPassed = false;

    static constexpr int Slots = 1024;
    std::atomic<bool> m_down[Slots];
    bool m_swallowed[Slots] = {}, m_ourUp[Slots] = {};
    qint64 m_upAt[Slots] = {};
    quint8 m_tapping = 0, m_latched = 0;  // sticky modifiers: pressed alone so far; tapped, for the next key
    qint64 m_latchedAt = 0;
    struct Engaged {
        int gen;
        QVector<int> hots;
    };
    QHash<Keys::Code, Engaged> m_engagedHot;  // pressed: what the release belongs to
    QHash<Keys::Code, int> m_engagedBind;

    // pressed, and which device it was isn't known yet
    struct Waiting {
        HookEvent e;
        QVector<int> hots;
        std::shared_ptr<const Table> table;
        bool held = false;   // kept from programs until then
        bool late = false;   // until it's let go
        qint64 up = 0;       // let go in the meantime
        int wheel = 0;
    };
    std::deque<Waiting> m_wait;
    struct WaitingKey {
        HookEvent e;
        bool known;
    };
    std::deque<WaitingKey> m_keys;  // in the order they came
    bool m_mouseAfter = true;       // a mouse button that's kept from programs is still reported with its device
    bool m_timing = false;
    struct Told {
        Keys::Code code;
        quint32 scan;
        bool down;
        qint64 us;
    };
    std::deque<Told> m_told;        // what the hook was called for and raw input hasn't told yet
    bool m_open = false;            // what is handled now can't be kept from programs
    int m_lastMouse = -1;
    QHash<int, QVector<qint64>> m_moves;
    std::mutex m_movesLock;

    std::deque<HookEvent> m_queue;
    std::mutex m_queueLock;
    Clock::Signal m_ready;

    // Assistance; m_assist only on the hook's thread
    std::shared_ptr<AssistLive> m_assist, m_assistNext;
    std::mutex m_assistLock;
    std::atomic<bool> m_assistOn{false}, m_assistMouse{false}, m_assistRaw{false};
    std::atomic<qint64> m_lockedUntil{0};
    std::atomic<bool> m_phys[Slots];      // held by the hand, whatever Assistance made of it
    std::atomic<bool> m_sent[Slots];      // what Assistance let out of it
    qint64 m_heldAt[Slots] = {};          // held back since; 0: not
    bool m_heldDown[Slots] = {};
    std::atomic<bool> m_see{false};
    bool watching() const { return m_watch || m_see; }
    std::deque<Assist::Ev> m_after;       // to be sent once the hook has let the key it was called for go on
    QPointF m_frac, m_rawFrac;
    void *m_timer = nullptr;
};
