// EG Player's look: Fusion palette, stylesheet and icon-font helpers.
#pragma once
#include <QColor>
#include <QFont>
#include <QIcon>
#include <QLabel>
#include <QString>
#include <QToolButton>

class QApplication;

namespace Theme {
// Set once, before the first window; high contrast and other colours change them.
inline QColor BG(0x15, 0x15, 0x17), PANEL(0x1d, 0x1d, 0x20), PANEL_2(0x24, 0x24, 0x28), BORDER(0x2f, 0x2f, 0x34), TEXT(0xd8, 0xd8, 0xdc),
    TEXT_DIM(0x8b, 0x8b, 0x93), ACCENT(0xff, 0x7a, 0x3d), ACCENT_2(0x3d, 0x8b, 0xff), PLAYHEAD(0xff, 0x4d, 0x3d), CLIP_BLUE(0x3b, 0x5f, 0x9a),
    CLIP_GREEN(0x2f, 0x7d, 0x56), FIELD(0x11, 0x11, 0x13), SELECTED(0x3a, 0x2a, 0x22), ERROR_(0xe0, 0x70, 0x70), GOOD(0x7f, 0xc9, 0x9a);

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
    QColor bg, panel, panel2, border, text, dim, accent, accent2, field, selected, error, good, playhead;
};
Tones tones(const Style &s);
double contrast(const QColor &a, const QColor &b);
void style(const Style &s);                  // before setup()
bool light();
bool high();                                 // high contrast
int spacing();                               // -1 compact, 0, 1 roomy
double corners();                            // times the usual radius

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
QLabel *panelTitle(const QString &text);
QLabel *dim(const QString &text, bool wrap = false);
QColor category(const QString &cat);         // of actions
void darkTitleBar(QWidget *w);
}  // namespace Theme
