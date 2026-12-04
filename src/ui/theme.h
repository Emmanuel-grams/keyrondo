// The EG look (Freepad's tokens, EG Player's names): Fusion palette, style sheet, type scale and icon-font helpers.
#pragma once
#include <QColor>
#include <QFont>
#include <QIcon>
#include <QLabel>
#include <QString>
#include <QToolButton>

class QApplication;

namespace Theme {
// Set once, before the first window; the style, high contrast and other colours change them.
//   BG window, PANEL panel, PANEL_2 raised, FIELD fields and working areas, LINE hairlines, BORDER outlines of controls,
//   TEXT, TEXT_DIM secondary, TEXT_3 hints and what is off, ACCENT (readable as text too), ACCENT_2 info, GOOD, WARN, ERROR_ bad.
inline QColor BG(0x15, 0x15, 0x17), PANEL(0x1a, 0x1a, 0x1d), PANEL_2(0x24, 0x24, 0x28), BORDER(0x35, 0x35, 0x3b), TEXT(0xe6, 0xe6, 0xea),
    TEXT_DIM(0xa0, 0xa0, 0xaa), ACCENT(0xff, 0x7a, 0x3d), ACCENT_2(0x5b, 0x9d, 0xff), PLAYHEAD(0xff, 0x4d, 0x3d), CLIP_BLUE(0x3b, 0x5f, 0x9a),
    CLIP_GREEN(0x2f, 0x7d, 0x56), FIELD(0x11, 0x11, 0x13), SELECTED(0x3f, 0x29, 0x22), ERROR_(0xff, 0x6b, 0x5e), GOOD(0x56, 0xc2, 0x8a),
    LINE(0x26, 0x26, 0x2a), TEXT_3(0x74, 0x74, 0x7e), WARN(0xf0, 0xb1, 0x3c), ON_ACCENT(0x17, 0x12, 0x0f);

// How someone wants it: window.ini, read when Keyrondo starts.
struct Style {
    QString base = QStringLiteral("dark");       // dark, black, soft, light
    QColor accent = QColor(0xff, 0x7a, 0x3d);
    QString corners = QStringLiteral("normal");  // square, normal, round
    QString spacing = QStringLiteral("normal");  // compact, normal, roomy
    bool operator==(const Style &) const = default;
};
Style loadStyle(const QString &dataDir);
void saveStyle(const QString &dataDir, const Style &s);
// The main colours a style comes to; `accent` is as close to what was chosen as can be read.
struct Tones {
    QColor bg, panel, panel2, border, text, dim, accent, accent2, field, selected, error, good, playhead, line, text3, warn;
};
Tones tones(const Style &s);
double contrast(const QColor &a, const QColor &b);
QColor blend(const QColor &a, const QColor &b, double k);  // from a towards b
QColor alpha(const QColor &c, double a);                   // the same, this opaque
QColor hover();                                            // laid over what is pointed at
QColor pressed();
QColor accentSoft();                                       // chosen rows and buttons, laid over
void style(const Style &s);                  // before setup()
bool light();
bool high();                                 // high contrast
int spacing();                               // -1 compact, 0, 1 roomy
double corners();                            // times the usual radius

// Sizes, in device-independent pixels
inline constexpr int R_CONTROL = 6, R_CARD = 10, R_FLOAT = 12, R_ROW = 5, H_CONTROL = 30, H_TOP = 42, H_STATUS = 27;

// The type scale: EG Tessel 11, 13, 13 semibold, 15, 20 and 30 semibold.
enum class Type { Caption, Body, Strong, Subtitle, Title, Display };
QFont font(Type t);
QFont figures(int px, bool bold = false);    // numbers that change in place (times, counters, line numbers): figures of one width
QFont code(int px = 13);                     // code, expressions, logs: the same, and a slashed zero so that 0 and O differ
QString family();                            // the app's font: the one chosen under Accessibility, else EG Tessel (built in)
QString standardFamily();                    // EG Tessel; Segoe UI if it couldn't be loaded
void type(QWidget *w, Type t);               // a label or a button in that size, by the style sheet
QLabel *label(const QString &text, Type t, bool dim = false);

void setup(bool highContrast, bool easyColors, const QString &font);
QColor tone(const QColor &c);                // a fixed colour, as it has to be with these settings
inline QColor tone(int r, int g, int b) { return tone(QColor(r, g, b)); }
QString rich(QString html);                   // "color:DIM" becomes the dim colour
QString hex(const char *c);                  // the same for "#rrggbb", in texts and stylesheets

void apply(QApplication &app);
QString glyph(const QString &name);          // a character of the icon font
QFont iconFont(int px);
QIcon icon(const QString &name, int px = 16, const QColor &c = TEXT_DIM, const QColor &on = ACCENT);
QIcon appIcon();                             // dark, or orange while Windows is in light mode
QToolButton *iconButton(const QString &name, const QString &tip, int px = 15, bool checkable = false);
void setGlyph(QToolButton *b, const QString &name);
QLabel *panelTitle(const QString &text);     // a section's name: semibold, secondary, in sentence case
QLabel *dim(const QString &text, bool wrap = false);
QColor category(const QString &cat);         // of actions
void darkTitleBar(QWidget *w);
void roundPopup(QWidget *w);                 // Windows 11's rounded corners and border for menus, lists and tips
}  // namespace Theme
