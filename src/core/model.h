// What gets saved: macros, profiles with their bindings, text snippets and settings.
#pragma once
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QTimer>
#include <QVector>

#include "core/device.h"
#include "core/keys.h"

struct Action {
    QString type;
    QJsonObject p;
    bool on = true;
    bool bp = false;  // breakpoint
    QString note;
    quint32 uid = 0;  // while running and editing; not saved

    Action() : uid(nextUid()) {}
    explicit Action(const QString &t, const QJsonObject &params = {}) : type(t), p(params), uid(nextUid()) {}
    static quint32 nextUid();
    QJsonObject toJson() const;
    static Action fromJson(const QJsonObject &o);
};
using Actions = QVector<Action>;

struct Condition {
    QString kind;
    QJsonObject p;
    bool negate = false;
    QJsonObject toJson() const;
    static Condition fromJson(const QJsonObject &o);
};

struct Trigger {
    QString id, kind;
    QJsonObject p;
    bool on = true;
    QJsonObject toJson() const;
    static Trigger fromJson(const QJsonObject &o);
};

enum class PlayMode { Once, Count, Hold, Toggle, Sequence, Cycle };
enum class Cap { Auto, Own, None };  // maximum speed: the cap measured for this PC, one of its own, none
enum class Again { Ignore, Restart, Stop, Queue, Parallel };

struct Playback {
    PlayMode mode = PlayMode::Once;
    int count = 2;
    double speed = 100;          // percent
    int gapMin = 0, gapMax = 0;  // ms between repeats
    Again again = Again::Ignore; // triggered while it is already running
    bool finishPass = false;     // hold / toggle: let the current pass finish
    bool releaseMods = true;     // let go of the trigger's modifiers first
    bool max = false;            // as fast as Windows allows: no delays, no holding
    bool light = false;          // max: without Keyrondo's own keyboard hook while it runs
    Cap cap = Cap::Auto;
    int rate = 0;                // Cap::Own: at most this many inputs per second; 0: no limit
    bool game = true;            // keep to what the game in front can take, where that is known
    bool frames = false;         // every time in the macro, and the pauses here, are whole frames instead of ms
    bool fpsOwn = false;         // at `fps` frames a second; else at the rate of the game in front, where that is known
    bool fpsLive = false;        // frames are the pictures the game in front really draws, where they can be read
    double fps = 60;
    // Where its keys, text and clicks go: a window spec (part of a title, "exe:name.exe"…). To that window in the
    // background, as window messages, wherever it is and whatever is in front. "": real input, to the window in front
    QString into;
    QJsonObject toJson() const;
    static Playback fromJson(const QJsonObject &o);
    QString text() const;
};

struct Macro {
    QString id, name, folder, note;
    QString side;              // "": a macro for games and the keyboard; "auto": a flow of the Automation side
    QString onFail;            // a flow that's run when this one fails
    double limit = 0;          // seconds it may take; 0: as long as it likes
    bool picture = false;      // of the screen, when it fails
    bool on = true, favourite = false;
    bool flow() const { return side == QLatin1String("auto"); }
    Actions actions;
    Playback play;
    QVector<Trigger> triggers;
    QVector<Condition> constraints;
    QStringList profiles;  // only while one of these profiles is active; empty: always
    DeviceRules devices;   // which keyboards, mice and controllers start it, or have to be there
    qint64 created = 0, runs = 0, lastRun = 0;
    QJsonObject toJson() const;
    static Macro fromJson(const QJsonObject &o);
};

// What a key does in a profile.
struct Function {
    QString kind;  // "" = nothing special
    QJsonObject p;
    QJsonObject toJson() const;
    static Function fromJson(const QJsonObject &o);
    bool operator==(const Function &o) const { return kind == o.kind && p == o.p; }
};

struct Layer {
    QString name;
    QMap<Keys::Code, Function> map;
};

struct Profile {
    QString id, name;
    bool on = true;
    QStringList apps;        // exe names, e.g. "game.exe"
    QString title;           // also has to match this part of the window title
    QVector<Layer> layers;   // [0] is the base layer
    QJsonObject toJson() const;
    static Profile fromJson(const QJsonObject &o);
};

struct Snippet {
    QString id, abbr, text, folder;
    bool on = true;
    bool immediate = false;      // no ending key needed
    bool insideWord = false;
    bool matchCase = false;
    bool regex = false;
    bool paste = false;          // paste instead of typing
    QString apps;                // only in these exe names, comma separated
    QJsonObject toJson() const;
    static Snippet fromJson(const QJsonObject &o);
};

// A script in another language.
struct Script {
    QString id, name, lang, code, note;
    bool background = false;     // stays on when it's started, such as one with hotkeys
    bool atStart = false;        // is started with Keyrondo
    QJsonObject toJson() const;
    static Script fromJson(const QJsonObject &o);
};

// A game whose rules or anti-cheat don't go together with macros.
struct Game {
    QString exe, name;
    bool on = true;
};

// How fast a game takes input, as found out by a scan or set by hand.
struct GameSpeed {
    QString exe, name;
    bool on = true;
    int hold = 0, gap = 0;       // microseconds a key has to stay down, and up, so that the game doesn't miss it
    QString how;                 // "test", "look" (an estimate, nothing was pressed) or "hand"
    qint64 when = 0;             // seconds since 1970
    int frame = 0;               // microseconds between two pictures of the game, rarely more; 0: unknown
    int lag = 0;                 // ms until a press shows on the screen; 0: unknown
    QString way, key, back;      // how it was scanned, for the next time
    double fps = 0;              // its frame rate, as measured: the steady one, or one it always reaches; 0: unknown
    double fpsLow = 0, fpsHigh = 0;  // between which it varies
    int steady = 0;              // percent of the time it's that rate
    qint64 fpsWhen = 0;
    double fpsOwn = 0;           // what it's capped at, entered by hand; 0: as measured
    bool live = true;            // macros may follow its real pictures
    double rate() const { return fpsOwn > 0 ? fpsOwn : fps; }
    bool isSteady() const { return fpsOwn > 0 || steady >= 85; }
    bool limits() const { return hold + gap > 0; }
    double presses() const { return hold + gap > 0 ? 1e6 / (hold + gap) : 0; }  // of one key, a second
    bool valid() const { return !exe.isEmpty() && (limits() || rate() > 0); }
    QJsonObject toJson() const;
    static GameSpeed fromJson(const QJsonObject &o);
};

QString newId();

struct SpeedProfile;

class Library : public QObject {
    Q_OBJECT
public:
    explicit Library(const QString &dir, QObject *parent = nullptr);

    bool load();  // false: the file was damaged (and has been set aside)
    void save();  // now
    QString dir() const { return m_dir; }

    QVector<Macro> macros;
    QVector<Profile> profiles;  // [0] is the default profile
    QVector<Snippet> snippets;
    QVector<Script> scripts;
    QStringList folders;        // including empty ones
    QJsonObject settings;
    QJsonObject globals;        // variables kept between runs

    Macro *macro(const QString &id);
    Macro *macroByName(const QString &name);
    Profile *profile(const QString &id);
    Script *script(const QString &id);
    QString scriptName(const QString &id) const;
    QStringList allFolders(const QString &side = {}) const;
    QStringList ownFolders(const QString &side) const;       // those that were made by hand
    void setOwnFolders(const QString &side, const QStringList &l);
    QString deviceName(const QString &id) const;  // of one that was connected before
    QString uniqueName(const QString &base) const;

    QVariant setting(const QString &key, const QVariant &def = {}) const;
    void setSetting(const QString &key, const QVariant &v);

    bool autoCap() const { return setting(QStringLiteral("autoCap"), true).toBool(); }
    SpeedProfile speed() const;          // as measured; maybe on another PC
    void setSpeed(const SpeedProfile &p);

    bool liveFrames() const { return setting(QStringLiteral("liveFrames"), true).toBool(); }
    bool gameCaps() const { return setting(QStringLiteral("gameCaps"), true).toBool(); }
    QVector<GameSpeed> gameSpeeds() const;
    void setGameSpeeds(const QVector<GameSpeed> &g);
    GameSpeed gameSpeed(const QString &exe) const;       // not valid: not known
    void putGameSpeed(const GameSpeed &g);               // adds it, or takes its place

    bool blockGames() const { return setting(QStringLiteral("blockGames"), true).toBool(); }
    QVector<Game> games() const;         // the list, the standard one at first
    void setGames(const QVector<Game> &g);
    static QVector<Game> standardGames();
    static QString gameExe(const QString &pathOrName);  // "C:\x\Game.EXE" → "Game.EXE"; adds .exe

    void touch();  // something changed: save soon, tell everyone

    // with the scripts they use
    static QJsonObject exportMacros(const QVector<Macro> &ms, const QVector<Script> &all = {});
    static QVector<Macro> importMacros(const QJsonObject &o, QString *err, QVector<Script> *scripts = nullptr);
    static QStringList risks(const Macro &m);  // what an imported macro could do to the PC

signals:
    void changed();
    void saveFailed(const QString &why);

private:
    QString m_dir;
    QTimer m_save;
    QString m_lastBackup;
};
