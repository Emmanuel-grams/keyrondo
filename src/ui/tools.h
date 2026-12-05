// The Tools page: a list of tools in groups on the left, the one chosen on the right.
#pragma once
#include <QAbstractNativeEventFilter>
#include <QHash>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QWidget>

#include "core/keys.h"
#include "core/schema.h"
#include "engine/winutil.h"
#include "ui/forms.h"

class QImage;
class QLabel;

// One tool. Its timers run only while it's shown.
class Tool : public QWidget {
    Q_OBJECT
public:
    explicit Tool(FormContext *c, QWidget *parent = nullptr) : QWidget(parent), m_c(c) {}
    virtual bool grabs() const { return false; }   // Ctrl+Shift+C does something here
    virtual void grab() {}                          // Ctrl+Shift+C, from anywhere, while it's the one shown
    virtual void shown(bool) {}                     // shown or hidden
    virtual bool hot(int) { return false; }         // a global hotkey of its own came
    virtual void stopAll() {}                       // the emergency stop, or Keyrondo closing
signals:
    void said(const QString &text);                 // a short line at the bottom: what was copied, what happened
    void useInMacro(const Action &a);               // into the macro or flow that's open

protected:
    FormContext *m_c;
};

class ToolsPage : public QWidget, public QAbstractNativeEventFilter {
    Q_OBJECT
public:
    explicit ToolsPage(FormContext *c, QWidget *parent = nullptr);
    ~ToolsPage() override;
    void select(const QString &key);
    QString current() const { return m_cur; }
    Tool *tool(const QString &key) const { return m_tools.value(key); }
    QStringList keys() const { return m_order; }
    QTreeWidget *list() const { return m_list; }
    QLabel *saidLabel() const { return m_said; }
    bool nativeEventFilter(const QByteArray &type, void *message, qintptr *result) override;

    // The tools' global hotkeys. An empty combination takes it away. True: Windows gave it.
    enum { HotCopy = 0xA5C1, HotTop = 0xA5C2, HotWatch = 0xA5C3 };
    static bool hotkey(int id, const QString &combo);

signals:
    void useInMacro(const Action &a);

protected:
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;

private:
    void add(const char *key, const QString &name, const QString &tip, Tool *t);
    void group(const QString &name);
    void show_(const QString &key);
    void copyKey();                                 // Ctrl+Shift+C: while the page is shown and the tool takes it
    FormContext *m_c;
    QTreeWidget *m_list;
    QStackedWidget *m_stack;
    QLabel *m_title, *m_hint, *m_said;
    QHash<QString, Tool *> m_tools;
    QHash<QString, QTreeWidgetItem *> m_items;
    QHash<QString, int> m_index;
    QHash<QString, QPair<QString, QString>> m_names;   // name, what it does
    QStringList m_order;
    QString m_cur;
    bool m_copyOn = false, m_firstGroup = true;
};

// Each tool, made where it's written: tools.cpp (clicking and the pointer), tools2.cpp (tests, windows, time, showing).
Tool *makeClicker(FormContext *c);
Tool *makePresser(FormContext *c);
Tool *makePointer(FormContext *c);
Tool *makeColours(FormContext *c);
Tool *makeRuler(FormContext *c);
Tool *makeReader(FormContext *c);
Tool *makeWatch(FormContext *c);
Tool *makeKeyTester(FormContext *c);
Tool *makeRollover(FormContext *c);
Tool *makeClickSpeed(FormContext *c);
Tool *makeReaction(FormContext *c);
Tool *makeOnTop(FormContext *c);
Tool *makeSize(FormContext *c);
Tool *makeBorderless(FormContext *c);
Tool *makeFrameLimit(FormContext *c);
Tool *makeTimer(FormContext *c);
Tool *makeAwake(FormContext *c);
Tool *makeFreeKeys(FormContext *c);
Tool *makeKeysShown(FormContext *c);
Tool *makeInputOverlay(FormContext *c);

// For tests: the inside of some tools.
QString toolPointerText(Tool *t, const QString &what);
void toolPointerSet(Tool *t, QPoint p, const QColor &c, const Win::Info &w);
void toolRulerSet(Tool *t, QPoint a, QPoint b);
QPair<int, int> toolRulerReach(const QImage &line, bool across, int mid, int tol);
double toolWatchChanged(const QImage &a, const QImage &b, int tol);
void toolColoursKeep(Tool *t, const QColor &c);
bool toolKeyTesterRun(Tool *t, bool on);
QString toolRolloverVerdict(const QStringList &want, const QSet<QString> &best, const QSet<QString> &extra);
QString toolKeysShownText(Tool *t, Keys::Code c, quint8 mods);
QString toolFreeKeys(Tool *t, const QString &combo);
QRect toolSizeTarget(quintptr h, QSize want, bool inside, const QString &where, QPoint at);

// Small parts the tools share.
namespace ToolUi {
QLabel *title(const QString &t);                    // a part's name, small and in capitals
QLabel *note(const QString &t);                     // a dim line that wraps
QWidget *row(std::initializer_list<QWidget *> w, bool stretch = true);
bool copy(const QString &text);                     // to the clipboard
void beep();                                        // a short sound, unless Keyrondo is silent (tests)
}  // namespace ToolUi
