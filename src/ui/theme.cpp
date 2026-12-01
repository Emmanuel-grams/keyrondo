#include "ui/theme.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QHash>
#include <QPainter>
#include <QPalette>
#include <QRegularExpression>
#include <QSettings>
#include <QStyleHints>
#include <QWidget>
#include <cmath>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>

namespace Theme {
static bool g_high = false, g_easy = false;
static QString g_font;
static Style g_style;
static const QColor OWN_ACCENT(0xff, 0x7a, 0x3d);

Style loadStyle(const QString &dir) {
    const QSettings s(dir + QStringLiteral("/window.ini"), QSettings::IniFormat);
    Style x;
    const auto one = [&](const char *key, const QString &def, std::initializer_list<const char *> of) {
        const QString v = s.value(QLatin1String(key)).toString();
        for (const char *o : of)
            if (v == QLatin1String(o)) return v;
        return def;
    };
    x.base = one("style/base", x.base, {"dark", "black", "soft", "light"});
    x.corners = one("style/corners", x.corners, {"square", "normal", "round"});
    x.spacing = one("style/spacing", x.spacing, {"compact", "normal", "roomy"});
    const QColor a(s.value(QStringLiteral("style/accent")).toString());
    if (a.isValid()) x.accent = a;
    return x;
}

void saveStyle(const QString &dir, const Style &x) {
    QSettings s(dir + QStringLiteral("/window.ini"), QSettings::IniFormat);
    s.setValue(QStringLiteral("style/base"), x.base);
    s.setValue(QStringLiteral("style/accent"), x.accent.name());
    s.setValue(QStringLiteral("style/corners"), x.corners);
    s.setValue(QStringLiteral("style/spacing"), x.spacing);
}

double contrast(const QColor &a, const QColor &b) {
    const auto lum = [](const QColor &c) {
        const auto f = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
        return 0.2126 * f(c.redF()) + 0.7152 * f(c.greenF()) + 0.0722 * f(c.blueF());
    };
    const double x = lum(a), y = lum(b);
    return (qMax(x, y) + 0.05) / (qMin(x, y) + 0.05);
}

static QColor mix(const QColor &a, const QColor &b, double t) { return QColor(qRound(a.red() * (1 - t) + b.red() * t), qRound(a.green() * (1 - t) + b.green() * t), qRound(a.blue() * (1 - t) + b.blue() * t)); }

// Lighter or darker until it can be read on every one of these.
static QColor readable(QColor c, const QVector<QColor> &on, double need, bool lighter) {
    for (int i = 0; i < 100; ++i) {
        double least = 99;
        for (const QColor &o : on) least = qMin(least, contrast(c, o));
        if (least >= need) break;
        c = mix(c, lighter ? QColor(Qt::white) : QColor(Qt::black), 0.04);
    }
    return c;
}

Tones tones(const Style &s) {
    Tones t{QColor(0x15, 0x15, 0x17), QColor(0x1d, 0x1d, 0x20), QColor(0x24, 0x24, 0x28), QColor(0x2f, 0x2f, 0x34), QColor(0xd8, 0xd8, 0xdc), QColor(0x8b, 0x8b, 0x93),
            s.accent, QColor(0x3d, 0x8b, 0xff), QColor(0x11, 0x11, 0x13), QColor(0x3a, 0x2a, 0x22), QColor(0xe0, 0x70, 0x70), QColor(0x7f, 0xc9, 0x9a), QColor(0xff, 0x4d, 0x3d)};
    if (s.base == QLatin1String("black")) t.bg = QColor(0, 0, 0), t.panel = QColor(0x0c, 0x0c, 0x0e), t.panel2 = QColor(0x18, 0x18, 0x1b), t.field = QColor(0x06, 0x06, 0x07), t.border = QColor(0x2a, 0x2a, 0x2f);
    else if (s.base == QLatin1String("soft")) t.bg = QColor(0x22, 0x23, 0x28), t.panel = QColor(0x2a, 0x2b, 0x31), t.panel2 = QColor(0x32, 0x34, 0x3b), t.field = QColor(0x1c, 0x1d, 0x21), t.border = QColor(0x40, 0x42, 0x4b), t.text = QColor(0xe2, 0xe3, 0xe8), t.dim = QColor(0xa0, 0xa2, 0xac);
    else if (s.base == QLatin1String("light")) {
        t = {QColor(0xf1, 0xf1, 0xf4), QColor(0xfa, 0xfa, 0xfb), QColor(0xe6, 0xe6, 0xeb), QColor(0xc9, 0xc9, 0xd1), QColor(0x1c, 0x1c, 0x21), QColor(0x5b, 0x5b, 0x66),
             s.accent, QColor(0x12, 0x5c, 0xc4), QColor(0xff, 0xff, 0xff), {}, QColor(0xb0, 0x2a, 0x2a), QColor(0x1a, 0x70, 0x40), QColor(0xc8, 0x24, 0x16)};
    }
    const bool l = s.base == QLatin1String("light");
    const QVector<QColor> on{t.bg, t.panel, t.panel2, t.field};
    t.accent = readable(t.accent, on, 4.5, !l);
    t.accent2 = readable(t.accent2, on, 4.5, !l);
    t.error = readable(t.error, on, 4.5, !l);
    t.good = readable(t.good, on, 4.5, !l);
    t.dim = readable(t.dim, on, 4.5, !l);
    if (s.accent != OWN_ACCENT || s.base != QLatin1String("dark")) t.selected = mix(t.panel, t.accent, l ? 0.16 : 0.17);
    t.selected = readable(t.selected, {t.text}, 7, l);
    return t;
}

void style(const Style &s) { g_style = s; }
bool high() { return g_high; }
bool light() { return g_style.base == QLatin1String("light") && !g_high; }
int spacing() { return g_style.spacing == QLatin1String("compact") ? -1 : g_style.spacing == QLatin1String("roomy") ? 1 : 0; }
double corners() { return g_style.corners == QLatin1String("square") ? 0 : g_style.corners == QLatin1String("round") ? 1.9 : 1; }
static bool plain() { return !g_high && !g_easy && g_style.base == QLatin1String("dark") && g_style.accent == OWN_ACCENT; }

// High contrast: backgrounds go black, lines light grey, greys of texts lighter. Easy colours: what's green becomes blue
// and what's red yellow, so that nothing is told by red against green.
QColor tone(const QColor &in) {
    if (plain()) return in;
    int h, s, l, a;
    in.getHsl(&h, &s, &l, &a);
    const int spread = qMax(in.red(), qMax(in.green(), in.blue())) - qMin(in.red(), qMin(in.green(), in.blue()));
    const bool grey = spread < 24;
    // what goes with the accent goes with another one, too
    if (!grey && h >= 10 && h <= 28 && g_style.accent != OWN_ACCENT) {
        int ah, as, al;
        g_style.accent.getHsl(&ah, &as, &al);
        h = ah < 0 ? 0 : (ah + h - 19 + 360) % 360;
        s = ah < 0 ? 0 : s * qMax(as, 40) / 255;
    }
    if (light()) {
        if (grey) l = l <= 70 ? 255 - l * 7 / 10 : l <= 110 ? 255 - l * 11 / 10 : qMax(20, 235 - l);
        else if (l >= 105) return readable(QColor::fromHsl(qMax(h, 0), s, qMin(l, 128), a), {QColor(0xe6, 0xe6, 0xeb)}, 4.5, false);
        else if (l < 75) l = 255 - l * 8 / 10;
    } else if (!g_high && grey && l < 90) {  // backgrounds and lines
        if (g_style.base == QLatin1String("black")) l = l <= 23 ? l / 2 : l - 8;
        else if (g_style.base == QLatin1String("soft")) l += 14;
    }
    if (g_easy && !grey) {
        if (h >= 75 && h <= 180) h = 205;
        else if (h <= 14 || h >= 335) {
            h = 52;
            if (l > 90) l = qMax(l, 140), s = qMax(s, 200);
        }
    }
    if (g_high) {
        if (grey) l = l >= 88 ? 150 + (l - 88) * 105 / 167 : l >= 46 ? 140 : l / 4;
        else if (l >= 105) l = qMax(l, 165);
    }
    return QColor::fromHsl(qMax(h, 0), s, qBound(0, l, 255), a);
}

QString hex(const char *c) { return tone(QColor(QLatin1String(c))).name(); }

QString rich(QString html) { return html.replace(QLatin1String("color:DIM"), QStringLiteral("color:") + TEXT_DIM.name()); }

void setup(bool high, bool easy, const QString &font) {
    g_high = high;
    g_easy = easy;
    g_font = font;
    if (!high && !(g_style == Style())) {
        const Tones t = tones(g_style);
        BG = t.bg, PANEL = t.panel, PANEL_2 = t.panel2, BORDER = t.border, TEXT = t.text, TEXT_DIM = t.dim, ACCENT = t.accent, ACCENT_2 = t.accent2, FIELD = t.field, SELECTED = t.selected, ERROR_ = t.error, GOOD = t.good, PLAYHEAD = t.playhead;
    }
    if (high) {
        BG = Qt::black;
        PANEL = QColor(0x0a, 0x0a, 0x0a);
        PANEL_2 = QColor(0x1c, 0x1c, 0x1c);
        FIELD = Qt::black;
        BORDER = QColor(0x9a, 0x9a, 0x9a);
        TEXT = Qt::white;
        TEXT_DIM = QColor(0xdc, 0xdc, 0xdc);
        ACCENT = QColor(0xff, 0x9d, 0x5c);
        ACCENT_2 = QColor(0x7d, 0xb8, 0xff);
        SELECTED = QColor(0x6b, 0x32, 0x0c);
    }
    if (g_high || g_easy)
        for (QColor *c : {&PLAYHEAD, &ERROR_, &GOOD}) *c = light() ? *c : tone(*c);
    if (easy) CLIP_GREEN = QColor(0x2f, 0x67, 0x7d);  // these two have white text on them
    if (easy) PLAYHEAD = QColor(0xf0, 0xe4, 0x42);
}

// Segoe Fluent Icons (Windows 11) and Segoe MDL2 Assets (Windows 10) share these code points.
static const QHash<QString, char16_t> &glyphs() {
    static const QHash<QString, char16_t> g = {
        {"keyboard", 0xE765}, {"table", 0xE80A}, {"system", 0xE770}, {"mail", 0xE715}, {"slides", 0xE786}, {"pdf", 0xEA90}, {"web", 0xE774}, {"database", 0xE7B8}, {"mouse", 0xE962}, {"clock", 0xE823}, {"wait", 0xE916}, {"branch", 0xE8AB}, {"loop", 0xE8EE}, {"list", 0xE8FD},
        {"shuffle", 0xE8B1}, {"shield", 0xEA18}, {"folder", 0xE8B7}, {"end", 0xE70E}, {"exit", 0xE8A7}, {"next", 0xE893}, {"prev", 0xE892}, {"tag", 0xE8EC},
        {"goto", 0xE751}, {"section", 0xE76F}, {"layers", 0xE81E}, {"comment", 0xE90A}, {"bolt", 0xE945}, {"stop", 0xE71A}, {"variable", 0xE943},
        {"question", 0xE9CE}, {"profile", 0xE77B}, {"toggle", 0xEC11}, {"check", 0xE73E}, {"pause", 0xE769}, {"play", 0xE768}, {"speed", 0xEC4A},
        {"warning", 0xE7BA}, {"keydown", 0xE74B}, {"keyup", 0xE74A}, {"text", 0xE8D2}, {"lock", 0xE72E}, {"mousedown", 0xE74B}, {"mouseup", 0xE74A},
        {"cursor", 0xE8B0}, {"path", 0xE7AD}, {"drag", 0xE7C2}, {"scroll", 0xE8CB}, {"window", 0xE737}, {"resize", 0xE740}, {"target", 0xE7C9},
        {"info", 0xE946}, {"open", 0xE8A7}, {"terminal", 0xE756}, {"close", 0xE711}, {"image", 0xE91B}, {"color", 0xE790}, {"camera", 0xE722},
        {"copy", 0xE8C8}, {"paste", 0xE77F}, {"cut", 0xE8C6}, {"file", 0xE8A5}, {"delete", 0xE74D}, {"globe", 0xE774}, {"download", 0xE896}, {"bell", 0xEA8F},
        {"volume", 0xE767}, {"speak", 0xE720}, {"power", 0xE7E8}, {"game", 0xE7FC}, {"usb", 0xE88E}, {"screen", 0xE7F4}, {"record", 0xE7C8},
        {"add", 0xE710}, {"search", 0xE721}, {"star", 0xE734}, {"starred", 0xE735}, {"settings", 0xE713}, {"history", 0xE81C}, {"undo", 0xE7A7},
        {"redo", 0xE7A6}, {"edit", 0xE70F}, {"save", 0xE74E}, {"import", 0xE8E5}, {"export", 0xEDE1}, {"fit", 0xE9A6}, {"zoom_in", 0xE8A3}, {"zoom_out", 0xE71F},
        {"grid", 0xE80A}, {"tools", 0xE90F}, {"activity", 0xE9D9}, {"crop", 0xE7A8}, {"region", 0xEF20}, {"more", 0xE712}, {"down", 0xE70D}, {"up", 0xE70E},
        {"step", 0xE893}, {"refresh", 0xE72C}, {"admin", 0xE7EF}, {"pin", 0xE718}, {"breakpoint", 0xE7C8}, {"gears", 0xE9F5}, {"library", 0xE8F1},
    };
    return g;
}

static QStringList iconFamilies() {
    static const QStringList f = [] {
        QStringList l;
        const QStringList have = QFontDatabase::families();
        for (const char *n : {"Segoe Fluent Icons", "Segoe MDL2 Assets"})
            if (have.contains(QLatin1String(n))) l << QLatin1String(n);
        return l;
    }();
    return f;
}

QString glyph(const QString &name) {
    const char16_t c = glyphs().value(name, 0);
    return c ? QString(QChar(c)) : QString();
}

QFont iconFont(int px) {
    QFont f;
    if (!iconFamilies().isEmpty()) f.setFamilies(iconFamilies());
    f.setPixelSize(px);
    return f;
}

QIcon icon(const QString &name, int px, const QColor &c, const QColor &on) {
    QIcon ic;
    const int s = px * 3;
    for (const auto &[state, col] : {std::pair{QIcon::Off, c}, std::pair{QIcon::On, on}}) {
        QPixmap pm(s, s);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::TextAntialiasing);
        p.setFont(iconFont(s));
        p.setPen(col);
        p.drawText(pm.rect(), Qt::AlignCenter, glyph(name));
        p.end();
        ic.addPixmap(pm, QIcon::Normal, state);
    }
    return ic;
}

QIcon appIcon() {
    const QSettings s(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"), QSettings::NativeFormat);
    const bool light = s.value(QStringLiteral("SystemUsesLightTheme"), 0).toBool();
    const QString dir = QCoreApplication::applicationDirPath() + QStringLiteral("/assets/");
    QString f = dir + (light ? QStringLiteral("keyrondo-light.ico") : QStringLiteral("keyrondo.ico"));
    if (!QFile::exists(f)) f = QCoreApplication::applicationDirPath() + QStringLiteral("/../assets/keyrondo.ico");
    return QIcon(f);
}

QToolButton *iconButton(const QString &name, const QString &tip, int px, bool checkable) {
    auto *b = new QToolButton;
    b->setText(glyph(name));
    b->setFont(iconFont(px));
    b->setToolTip(tip);
    b->setAccessibleName(tip);
    b->setCheckable(checkable);
    b->setAutoRaise(true);
    b->setFocusPolicy(Qt::TabFocus);  // not by clicking: the list keeps its focus then
    b->setProperty("iconbtn", true);
    return b;
}

void setGlyph(QToolButton *b, const QString &name) { b->setText(glyph(name)); }

QLabel *panelTitle(const QString &text) {
    auto *l = new QLabel(text);
    l->setProperty("panelTitle", true);
    return l;
}

QLabel *dim(const QString &text, bool wrap) {
    auto *l = new QLabel(text);
    l->setProperty("dim", true);
    l->setWordWrap(wrap);
    return l;
}

QColor category(const QString &c) {
    static const QHash<QString, QColor> m = {
        {"Keyboard", QColor(0xff, 0x7a, 0x3d)}, {"Mouse", QColor(0x5a, 0x9c, 0xff)}, {"Timing", QColor(0x8b, 0x8b, 0x93)}, {"Flow", QColor(0xb3, 0x94, 0xff)},
        {"Variables", QColor(0x46, 0xc2, 0xb0)}, {"Windows", QColor(0x7d, 0xb4, 0xff)}, {"Programs", QColor(0xe6, 0xb8, 0x55)}, {"Screen", QColor(0x5f, 0xc4, 0x8a)},
        {"Excel", QColor(0x4f, 0xc0, 0x7f)}, {"Word", QColor(0x6f, 0xa8, 0xff)}, {"PowerPoint", QColor(0xff, 0x8a, 0x5c)}, {"Outlook", QColor(0x59, 0xb6, 0xf0)}, {"Mail", QColor(0x59, 0xb6, 0xf0)}, {"Mail server", QColor(0x59, 0xb6, 0xf0)},
        {"Office", QColor(0x4f, 0xc0, 0x7f)}, {"This PC", QColor(0xe8, 0x83, 0x83)}, {"Browser", QColor(0x62, 0xcb, 0xe0)}, {"Window elements", QColor(0x7d, 0xb4, 0xff)}, {"Tables and lists", QColor(0x46, 0xc2, 0xb0)}, {"Data files", QColor(0xd1, 0xaa, 0x78)}, {"Data", QColor(0x46, 0xc2, 0xb0)},
        {"Text", QColor(0xc9, 0xb4, 0x6a)}, {"Date and time", QColor(0x9a, 0xb0, 0xc8)}, {"PDF", QColor(0xf0, 0x7a, 0x7a)}, {"Scripts", QColor(0xb3, 0x94, 0xff)}, {"Passwords", QColor(0xe6, 0xb8, 0x55)}, {"Work lists", QColor(0xd8, 0x97, 0xd8)}, {"Dialogs", QColor(0xff, 0xb0, 0x7a)}, {"Databases", QColor(0x8f, 0xc9, 0x7a)},
        {"Clipboard", QColor(0xd8, 0x97, 0xd8)}, {"Files", QColor(0xd1, 0xaa, 0x78)}, {"Programs and windows", QColor(0xe6, 0xb8, 0x55)}, {"Web", QColor(0x62, 0xcb, 0xe0)}, {"System", QColor(0xe8, 0x83, 0x83)}, {"Keyrondo", QColor(0xff, 0x9a, 0x66)},
    };
    return m.contains(c) ? tone(m.value(c)) : TEXT_DIM;
}

void darkTitleBar(QWidget *w) {
    const BOOL on = !light();
    DwmSetWindowAttribute(reinterpret_cast<HWND>(w->winId()), 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &on, sizeof on);
}

void apply(QApplication &app) {
    app.setStyle(QStringLiteral("Fusion"));
    app.styleHints()->setColorScheme(light() ? Qt::ColorScheme::Light : Qt::ColorScheme::Dark);
    QPalette p;
    p.setColor(QPalette::Window, BG);
    p.setColor(QPalette::WindowText, TEXT);
    p.setColor(QPalette::Base, FIELD);
    p.setColor(QPalette::AlternateBase, PANEL);
    p.setColor(QPalette::ToolTipBase, PANEL_2);
    p.setColor(QPalette::ToolTipText, TEXT);
    p.setColor(QPalette::Text, TEXT);
    p.setColor(QPalette::Button, PANEL_2);
    p.setColor(QPalette::ButtonText, TEXT);
    p.setColor(QPalette::BrightText, light() ? Qt::black : Qt::white);
    p.setColor(QPalette::Highlight, ACCENT);
    p.setColor(QPalette::HighlightedText, tone(0x11, 0x11, 0x11));
    p.setColor(QPalette::Link, ACCENT_2);
    p.setColor(QPalette::PlaceholderText, TEXT_DIM);
    for (const auto r : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) p.setColor(QPalette::Disabled, r, tone(0x5a, 0x5a, 0x60));
    app.setPalette(p);
    QFont f = app.font();
    f.setFamily(g_font.isEmpty() ? QStringLiteral("Segoe UI") : g_font);
    f.setPointSizeF(9);
    app.setFont(f);

    QString css = QStringLiteral(R"(
QMainWindow, QDialog { background: BG; }
QWidget { color: TEXT; }
QToolTip { background: PANEL_2; color: TEXT; border: 1px solid BORDER; padding: 4px; }
QMenuBar { background: BG; border-bottom: 1px solid BORDER; }
QMenuBar::item { padding: 4px 10px; background: transparent; }
QMenuBar::item:selected { background: PANEL_2; }
QMenu { background: PANEL; border: 1px solid BORDER; padding: 4px; }
QMenu::item { padding: 5px 26px 5px 22px; border-radius: 3px; }
QMenu::item:selected { background: ACCENT; color: #111111; }
QMenu::item:disabled { color: #5a5a60; background: transparent; }
QMenu::separator { height: 1px; background: BORDER; margin: 4px 6px; }
QToolButton { border: none; border-radius: 4px; padding: 4px 6px; background: transparent; }
QToolButton:hover { background: PANEL_2; }
QToolButton:pressed { background: #34343a; }
QToolButton:checked { background: SELECTED; color: ACCENT; }
QToolButton:disabled { color: #5a5a60; }
QToolButton::menu-indicator { image: none; width: 0; }
QPushButton { background: PANEL_2; border: 1px solid BORDER; border-radius: 4px; padding: 5px 14px; }
QPushButton:hover { border-color: #4a4a52; }
QPushButton:pressed { background: #2e2e34; }
QPushButton:default, QPushButton[accent="true"] { background: ACCENT; color: #141414; border: 1px solid ACCENT; font-weight: 600; }
QPushButton[accent="true"]:hover { background: #ff8f58; }
QPushButton:disabled { color: #5a5a60; background: PANEL_2; border-color: BORDER; }
QPushButton::menu-indicator { image: none; width: 0; }
QPushButton[recording="true"] { background: #4a1f1c; border-color: PLAYHEAD; color: #ff8a80; font-weight: 600; }
QLineEdit, QSpinBox, QDoubleSpinBox, QDateEdit, QComboBox, QPlainTextEdit, QTextEdit {
    background: #111113; border: 1px solid BORDER; border-radius: 4px; padding: 3px 6px;
    selection-background-color: ACCENT; selection-color: #111111;
}
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus, QPlainTextEdit:focus { border-color: ACCENT; }
QLineEdit[bad="true"], QPlainTextEdit[bad="true"] { border-color: #c0504a; }
QComboBox QAbstractItemView { background: PANEL; border: 1px solid BORDER; selection-background-color: ACCENT; selection-color: #111111; outline: none; }
QSpinBox::up-button, QDoubleSpinBox::up-button, QSpinBox::down-button, QDoubleSpinBox::down-button { width: 14px; }
QSlider::groove:horizontal { height: 4px; background: #34343a; border-radius: 2px; }
QSlider::sub-page:horizontal { background: ACCENT; border-radius: 2px; }
QSlider::handle:horizontal { background: #e6e6ea; width: 12px; height: 12px; margin: -4px 0; border-radius: 6px; }
QSlider::handle:horizontal:hover { background: #ffffff; }
QGroupBox { border: 1px solid BORDER; border-radius: 6px; margin-top: 14px; padding: 8px 6px 6px 6px; }
QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 4px; color: TEXT_DIM; }
QSplitter::handle { background: BG; }
QSplitter::handle:horizontal { width: 4px; }
QSplitter::handle:vertical { height: 4px; }
QSplitter::handle:hover { background: ACCENT; }
QScrollBar:horizontal { height: 10px; background: transparent; }
QScrollBar:vertical { width: 10px; background: transparent; }
QScrollBar::handle { background: #3a3a40; border-radius: 4px; min-width: 24px; min-height: 24px; }
QScrollBar::handle:hover { background: #4a4a52; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QScrollArea { background: transparent; border: none; }
QScrollArea > QWidget > QWidget#scrollBody { background: transparent; }
QListView, QTreeView { icon-size: 15px; }
QListView, QListWidget { background: #111113; border: none; outline: none; }
QListWidget::item { border-radius: 4px; padding: 4px; color: TEXT; }
QListWidget::item:selected { background: SELECTED; color: TEXT; }
QListWidget::item:hover { background: PANEL_2; }
QTreeWidget, QTableWidget { background: #111113; border: none; outline: none; gridline-color: BORDER; alternate-background-color: #151517; }
QTreeWidget::item, QTableWidget::item { padding: 4px 6px; border: none; }
QTreeWidget::item:selected, QTableWidget::item:selected { background: SELECTED; color: TEXT; }
QTreeWidget::item:hover { background: PANEL_2; }
QHeaderView { background: PANEL; border: none; }
QHeaderView::section { background: PANEL; color: TEXT_DIM; border: none; border-bottom: 1px solid BORDER; padding: 5px 8px; font-weight: 600; }
QTableCornerButton::section { background: PANEL; border: none; }
QProgressBar { background: #111113; border: 1px solid BORDER; border-radius: 4px; text-align: center; height: 18px; }
QProgressBar::chunk { background: ACCENT; border-radius: 3px; }
QStatusBar { background: BG; color: TEXT_DIM; border-top: 1px solid BORDER; }
QStatusBar::item { border: none; }
QTabWidget::pane { border: none; }
QCheckBox::indicator { width: 14px; height: 14px; border: 1px solid #55555c; border-radius: 3px; background: #111113; }
QCheckBox::indicator:checked { background: ACCENT; border-color: ACCENT; }
QRadioButton::indicator { width: 12px; height: 12px; border: 1px solid #66666e; border-radius: 7px; background: #111113; }
QRadioButton::indicator:checked { border: 4px solid ACCENT; width: 6px; height: 6px; background: #141414; }
QLabel[panelTitle="true"] { color: TEXT_DIM; font-weight: 600; letter-spacing: 1px; padding: 6px 8px; }
QFrame[panel="true"] { background: PANEL; border: 1px solid BORDER; border-radius: 6px; }
QFrame[panel="true"] QLabel { background: transparent; }
QLabel[timecode="true"] { font-family: Consolas, 'Cascadia Mono', monospace; font-size: 13px; color: #f0f0f0; }
QLabel[dim="true"] { color: TEXT_DIM; }
QLabel[error="true"] { color: #e07070; }
QWidget#topRow { background: BG; border-bottom: 1px solid BORDER; }
QTabBar#pageTabs { background: BG; border-bottom: none; }
QFrame#sideSwitch { background: #111113; border: 1px solid BORDER; border-radius: 6px; }
QPushButton#sideButton { background: transparent; border: none; border-radius: 5px; padding: 3px 12px; color: TEXT_DIM; font-weight: 600; }
QPushButton#sideButton:hover { color: TEXT; }
QPushButton#sideButton:checked { background: ACCENT; color: #141414; }
QTabBar#pageTabs::tab, QTabBar#innerTabs::tab { background: transparent; color: TEXT_DIM; padding: 7px 16px 6px 12px; border: none;
    border-bottom: 2px solid transparent; font-weight: 600; }
QTabBar#innerTabs::tab { padding: 6px 14px 5px 14px; }
QTabBar#pageTabs::tab:hover, QTabBar#innerTabs::tab:hover { color: TEXT; background: PANEL; }
QTabBar#pageTabs::tab:selected, QTabBar#innerTabs::tab:selected { color: TEXT; border-bottom: 2px solid ACCENT; }
QWidget#browserSide { background: PANEL; border-right: 1px solid BORDER; }
QWidget#inspector { background: PANEL; border-left: 1px solid BORDER; }
QTreeWidget#browserTree { background: transparent; border: none; outline: none; show-decoration-selected: 0; }
QTreeWidget#browserTree { icon-size: 14px; }
QTreeWidget#browserTree::item { padding: 4px 2px; border-radius: 4px; }
QTreeWidget#browserTree::item:hover { background: PANEL_2; }
QTreeWidget#browserTree::item:selected { background: SELECTED; color: ACCENT; }
QListView#actionList { background: BG; }
QLabel#browserTitle { font-size: 17px; font-weight: 600; }
QLineEdit#macroName { font-size: 17px; font-weight: 600; background: transparent; border: 1px solid transparent; padding: 2px 4px; }
QLineEdit#macroName:hover { border-color: BORDER; }
QLineEdit#macroName:focus { border-color: ACCENT; background: #111113; }
QLabel#welcomeTitle { font-size: 24px; font-weight: 600; padding-top: 10px; }
QPushButton#welcomeButton { padding: 10px 26px; font-size: 14px; }
QPushButton#linkButton { background: transparent; border: none; color: ACCENT_2; padding: 4px; }
QPushButton#linkButton:hover { color: #7ab0ff; }
QPushButton#chip { border-radius: 10px; padding: 2px 10px; font-size: 11px; color: TEXT_DIM; background: PANEL_2; }
QPushButton#chip:hover { color: TEXT; }
QPushButton#keyField { text-align: left; background: #111113; padding: 4px 8px; }
QPushButton#keyField[capturing="true"] { border-color: ACCENT; color: ACCENT; }
QFrame#osd { background: transparent; border: none; }
QFrame#osd QLabel { background: transparent; font-size: 15px; }
QFrame#hud { background: transparent; border: none; }
QFrame#hud QLabel { background: transparent; }
QFrame#popup { background: PANEL; border: 1px solid #3a3a40; border-radius: 8px; }
QFrame#popup QLineEdit { font-size: 14px; padding: 7px 10px; }
)");
    if (!g_high) css.replace(QLatin1String("#111113"), FIELD.name());
    if (!plain()) {  // the fixed ones
        static const QRegularExpression re(QStringLiteral("#[0-9a-f]{6}"));
        QString out;
        qsizetype at = 0;
        for (auto it = re.globalMatch(css); it.hasNext();) {
            const auto m = it.next();
            const bool field = !g_high && m.captured() == FIELD.name();
            out += css.mid(at, m.capturedStart() - at) + (field ? m.captured() : tone(QColor(m.captured())).name());
            at = m.capturedEnd();
        }
        css = out + css.mid(at);
    }
    if (g_high || g_easy) {
        css += QStringLiteral("QCheckBox::indicator:checked { image: url(egassets:check.png); }");
    }
    if (corners() != 1) {
        static const QRegularExpression re(QStringLiteral("border-radius: (\\d+)px"));
        QString out;
        for (const QString &line : css.split(QLatin1Char('\n'))) {
            QString x = line;
            const bool round = line.contains(QLatin1String("::handle")) || line.contains(QLatin1String("QRadioButton")) || line.contains(QLatin1String("::groove"));  // circles stay circles
            if (!round) {
                qsizetype at = 0;
                QString y;
                for (auto it = re.globalMatch(line); it.hasNext();) {
                    const auto m = it.next();
                    y += line.mid(at, m.capturedStart() - at) + QStringLiteral("border-radius: %1px").arg(qMin(10, qRound(m.captured(1).toInt() * corners())));
                    at = m.capturedEnd();
                }
                x = y + line.mid(at);
            }
            out += x + QLatin1Char('\n');
        }
        css = out;
    }
    QDir::setSearchPaths(QStringLiteral("egassets"), {QCoreApplication::applicationDirPath() + QStringLiteral("/assets"), QCoreApplication::applicationDirPath() + QStringLiteral("/../assets")});
    if (light()) css += QStringLiteral("QComboBox::drop-down { border: none; width: 20px; } QComboBox::down-arrow { image: url(egassets:down.png); width: 10px; height: 10px; }");
    if (const int d = spacing()) {
        const auto pad = [&](const char *from, const char *compact, const char *roomy) {
            css.replace(QLatin1String(from), QLatin1String(d < 0 ? compact : roomy));
        };
        pad("border-radius: 4px; padding: 5px 14px; }", "border-radius: 4px; padding: 3px 12px; }", "border-radius: 4px; padding: 7px 16px; }");
        pad("border-radius: 4px; padding: 3px 6px;", "border-radius: 4px; padding: 1px 5px;", "border-radius: 4px; padding: 5px 8px;");
        pad("QListWidget::item { border-radius: 4px; padding: 4px;", "QListWidget::item { border-radius: 4px; padding: 2px;", "QListWidget::item { border-radius: 4px; padding: 7px;");
        pad("::item { padding: 4px 6px; border: none; }", "::item { padding: 2px 6px; border: none; }", "::item { padding: 7px 8px; border: none; }");
        pad("QTreeWidget#browserTree::item { padding: 4px 2px;", "QTreeWidget#browserTree::item { padding: 2px 2px;", "QTreeWidget#browserTree::item { padding: 7px 2px;");
        pad("QMenu::item { padding: 5px 26px 5px 22px;", "QMenu::item { padding: 3px 24px 3px 20px;", "QMenu::item { padding: 8px 30px 8px 24px;");
    }
    const QPair<const char *, QColor> vars[] = {{"SELECTED", SELECTED}, {"PANEL_2", PANEL_2}, {"TEXT_DIM", TEXT_DIM}, {"ACCENT_2", ACCENT_2}, {"PLAYHEAD", PLAYHEAD}, {"PANEL", PANEL}, {"BORDER", BORDER}, {"TEXT", TEXT}, {"ACCENT", ACCENT}};
    for (const auto &v : vars) css.replace(QRegularExpression(QStringLiteral("\\b%1\\b").arg(QLatin1String(v.first))), v.second.name());
    css.replace(QRegularExpression(QStringLiteral("\\bBG\\b")), BG.name());
    app.setStyleSheet(css);
}
}  // namespace Theme
