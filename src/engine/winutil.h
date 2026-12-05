// Windows, processes, the clipboard and other parts of the system. Everything here works from any thread.
#pragma once
#include <QByteArray>
#include <QPoint>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QVector>

namespace Win {
using Hwnd = quintptr;

struct Info {
    Hwnd hwnd = 0;
    QString title, exe, cls;
    QRect rect;
    quint32 pid = 0;
};

// ---- windows. A spec is part of a title, plus "exe:name.exe" and/or "class:name"; "re:…" is a regular
// expression for the title; "" is the active window.
Hwnd active();
Info info(Hwnd h);
QString exeOf(Hwnd h);
QString title(Hwnd h);
bool matches(const Info &i, const QString &spec);
Hwnd find(const QString &spec);
QVector<Info> list();                // windows the user can switch to
Hwnd at(QPoint p);                   // the top-level window at a point
QString specFor(const Info &i);      // a good spec for this window
bool activate(Hwnd h);
void close(Hwnd h);
void setState(Hwnd h, const QString &state);  // minimize, maximize, restore, hide, show
void setTop(Hwnd h, bool on);
bool isTop(Hwnd h);
void setOpacity(Hwnd h, int percent);
void moveTo(Hwnd h, const QRect &r, bool move, bool size);
QPoint clientOrigin(Hwnd h);
Hwnd focusIn(Hwnd h);                // the control in it that takes keys, also in the background
bool postKeys(Hwnd h, quint32 vk, bool down);  // to a window in the background
bool postText(Hwnd h, const QString &s);
bool postClick(Hwnd h, QPoint client, const QString &button, int count);
bool elevated(quint32 pid);          // runs as administrator (or can't be asked, which means the same)
bool selfElevated();

// ---- processes
bool running(const QString &exe);
QVector<qint64> startedAt(const QString &exe);  // when each running copy of it was started, ms since 1970
int kill(const QString &exe, bool force);
QStringList processes();

// ---- input state
bool physicallyDown(quint32 vk);
bool toggled(quint32 vk);
qint64 idleMs();

// ---- clipboard
QString clipText();
bool setClipText(const QString &s);
struct ClipData {
    QVector<QPair<quint32, QByteArray>> formats;
};
ClipData saveClip();
void restoreClip(const ClipData &c);
quint32 clipSerial();
bool setClipImage(const QByteArray &dib);

// ---- system
bool setVolume(double percent, bool relative);
double volume();
void setMute(int mode);  // 0 off, 1 on, 2 toggle
bool muted();
bool power(const QString &what, QString *err);  // lock, sleep, hibernate, shutdown, restart, signout, monitoroff
bool recycle(const QString &path);
int battery();           // percent, or -1
bool pluggedIn();
bool sessionLocked();
bool startWithWindows();
void setStartWithWindows(bool on);
// What Windows' own accessibility settings say.
bool stickyKeys();
bool highContrast();
bool animations();
void speak(const QString &text, int rate, const std::atomic<bool> *stop);
void hush();       // whatever is being said ends now
bool silent();     // for tests (EG_SILENT): nothing is said, the loudness stays, the PC stays on
bool shortcut(const QString &lnk, const QString &target, const QString &args, const QString &desc);
bool retarget(const QString &lnk, const QString &oldExe, const QString &newTarget);  // if it starts a program of that name with arguments

// ---- UI Automation
struct Element {
    QString name, type, id;
    QRect rect;
};
bool uiClick(Hwnd root, const QString &name, const QString &type, const QString &autoId, bool invoke, QPoint *where, QString *err);
bool uiText(Hwnd root, const QString &name, const QString &type, const QString &autoId, QString *out, QString *err);
Element uiAt(QPoint p);
}  // namespace Win
