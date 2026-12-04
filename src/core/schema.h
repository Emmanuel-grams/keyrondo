// Every action, condition, trigger and key function is described by a schema: the forms that edit it, the text
// that sums it up and the code that runs it all come from there.
#pragma once
#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QVector>
#include <functional>

#include "core/model.h"
#include "engine/output.h"

class Run;

enum class PT {
    Text,     // one line, {expr} allowed
    Lines,    // several lines, {expr} allowed
    Num,      // number or expression
    Check,
    Choice,
    Editable, // text with suggestions
    Combo,    // "Ctrl+Shift+A"
    Key,      // "A", "LButton": any input, no modifiers
    Point,    // two Num params: id + "x" / "y"; shown as one row with a picker
    Region,   // "x,y,w,h" or "" (whole screen)
    Color,    // "#RRGGBB"
    File, SaveFile, Folder,
    Image,    // a PNG, kept inside the macro
    Window,   // a window spec
    Exe,      // "game.exe"
    MacroRef, ProfileRef, LayerRef,
    ScriptRef, VaultRef, PrinterRef,   // a saved script; a password's name; a printer's name
    WebEl,    // an element of a web page: text that can be picked
    Pick,     // no value: a button that finds an element of a window
    Device,   // a keyboard, mouse or controller; its ID
    Var,      // variable name
    Expr,     // expression
    Cond,     // a Condition as an object
    Code,     // several lines, taken literally
    Func,     // a key function as an object
    Gesture,  // directions of a mouse gesture, "L D R"; drawn or written
    Midi,     // no value: a button that learns a control by pressing it on the MIDI controller
};

struct Param {
    QString id, label;
    PT type = PT::Text;
    QJsonValue def;
    QVector<QPair<QString, QString>> options;  // value, label
    QString suffix, tip;
    QString showIf;  // "id=a|b" or "id!=a"
    double min = -1e9, max = 1e9;
    bool time = false;  // in a macro that is timed in frames: frames, not ms
    QString pick;       // keys chosen on a picture as well: "keys", "pairs", "groups", "combos", "key", "padkeys", "padpairs", "padkey"

    Param &sfx(const char *s) { suffix = QString::fromUtf8(s); return *this; }
    Param &hint(const char *s) { tip = QString::fromUtf8(s); return *this; }
    Param &when(const char *s) { showIf = QString::fromUtf8(s); return *this; }
    Param &range(double a, double b) { min = a; max = b; return *this; }
    Param &timed() { suffix = QStringLiteral("ms"); time = true; return *this; }
    Param &picks(const char *s) { pick = QLatin1String(s); return *this; }
};

using Params = QVector<Param>;
using Summary = std::function<QString(const QJsonObject &p, const Library *lib)>;

enum class Block { None, Open, Mid, Close };

struct Def {
    QString id, name, cat, icon, tip;
    QString side;                    // "auto", "game", or both
    Params params;
    Summary summary;
    Block block = Block::None;
    QString group;  // blocks: what may close or continue what
    std::function<void(Run &, const Action &)> run;
    std::function<bool(Run &, const QJsonObject &)> test;   // conditions
    std::function<double(const QJsonObject &)> duration;    // ms, for the timeline
};

class Registry {
public:
    void add(const Def &d);
    const Def *find(const QString &id) const;
    const QVector<Def> &all() const { return m_all; }
    QStringList categories() const;
    QJsonObject defaults(const QString &id) const;
    QString summary(const QString &id, const QJsonObject &p, const Library *lib) const;

private:
    QVector<Def> m_all;
    QHash<QString, int> m_index;
    QStringList m_cats;
};

Registry &actionDefs();
Registry &conditionDefs();
Registry &triggerDefs();
Registry &functionDefs();

bool paramVisible(const Param &p, const QJsonObject &values);
Action makeAction(const QString &type, const QJsonObject &p = {});   // with default values

// ---- params, written short
namespace P {
Param text(const char *id, const char *label, const char *def = "");
Param lines(const char *id, const char *label, const char *def = "");
Param num(const char *id, const char *label, double def = 0);
Param check(const char *id, const char *label, bool def = false);
Param choice(const char *id, const char *label, const QVector<QPair<const char *, const char *>> &opts, const char *def = nullptr);
Param of(PT type, const char *id, const char *label, const QJsonValue &def = QString());
Param point(const char *id, const char *label);
}  // namespace P

// ---- macro structure
struct Program {
    QString macroId, name;
    Actions a;
    QVector<int> next;    // Open / Mid: the next Mid or the Close of the same block
    QVector<int> end;     // Open / Mid: its Close
    QVector<int> open;    // Mid / Close: its Open
    QVector<int> depth;
    QHash<QString, int> labels;
    QVector<const Def *> def;
    // maximum speed: what an action sends, worked out beforehand. Not ok: it has to be worked out while running.
    struct Fast {
        bool ok = false;
        bool holds = false;   // presses or lets go of something for later actions
        QVector<OutEv> ev;
    };
    QVector<Fast> fast;
    static Fast fastOf(const Action &a);
    struct Section {
        QString role;     // "", press, hold, release, step
        int from, to;
    };
    QVector<Section> sections;
    Playback play;
    QVector<Condition> constraints;
    QStringList profiles;
    DeviceRules devices;
    bool on = true;
    QString side, onFail;
    double limit = 0;     // seconds; 0: none
    bool picture = false;
    QString error;        // not empty: can't run
    int errorAt = -1;

    void prepareFast();
    bool sends(Keys::Code c) const;   // as far as is known beforehand
    static Program compile(const Macro &m);
    const Section *section(const QString &role) const;
};
QVector<int> depths(const Actions &a);       // for display; tolerant of mistakes
QString structureError(const Actions &a, int *at = nullptr);
