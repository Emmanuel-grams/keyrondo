#include "ui/theme.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QHash>
#include <QLayout>
#include <QPainter>
#include <QPalette>
#include <QRegularExpression>
#include <QResource>
#include <QSettings>
#include <QStyle>
#include <QStyleHints>
#include <QWidget>
#include <algorithm>
#include <cmath>

#include "ui/motion.h"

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
QColor blend(const QColor &a, const QColor &b, double k) { return mix(a, b, k); }
QColor alpha(const QColor &c, double a) {
    QColor x = c;
    x.setAlphaF(float(a));
    return x;
}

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

// Freepad's themes: Dark, Midnight ("black"), Graphite ("soft") and Light.
Tones tones(const Style &s) {
    Tones t;
    t.bg = QColor(0x15, 0x15, 0x17), t.panel = QColor(0x1a, 0x1a, 0x1d), t.panel2 = QColor(0x24, 0x24, 0x28), t.field = QColor(0x11, 0x11, 0x13);
    t.line = QColor(0x26, 0x26, 0x2a), t.border = QColor(0x35, 0x35, 0x3b), t.text = QColor(0xe6, 0xe6, 0xea), t.dim = QColor(0xa0, 0xa0, 0xaa), t.text3 = QColor(0x74, 0x74, 0x7e);
    t.accent = s.accent, t.accent2 = QColor(0x5b, 0x9d, 0xff), t.good = QColor(0x56, 0xc2, 0x8a), t.warn = QColor(0xf0, 0xb1, 0x3c), t.error = QColor(0xff, 0x6b, 0x5e), t.playhead = QColor(0xff, 0x4d, 0x3d);
    const bool l = s.base == QLatin1String("light");
    if (s.base == QLatin1String("black")) {
        t.bg = QColor(0, 0, 0), t.panel = QColor(0x08, 0x08, 0x0a), t.panel2 = QColor(0x17, 0x17, 0x1a), t.field = QColor(0x0c, 0x0c, 0x0e), t.line = QColor(0x1b, 0x1b, 0x1f), t.border = QColor(0x2b, 0x2b, 0x31);
    } else if (s.base == QLatin1String("soft")) {
        t.bg = QColor(0x24, 0x25, 0x2a), t.panel = QColor(0x29, 0x2a, 0x30), t.panel2 = QColor(0x34, 0x35, 0x3c), t.field = QColor(0x1f, 0x20, 0x24), t.line = QColor(0x36, 0x37, 0x3e), t.border = QColor(0x45, 0x46, 0x4f);
        t.text = QColor(0xe9, 0xe9, 0xee), t.dim = QColor(0xad, 0xae, 0xb8), t.text3 = QColor(0x82, 0x83, 0x8e);
    } else if (l) {
        t.bg = QColor(0xee, 0xee, 0xf1), t.panel = QColor(0xf6, 0xf6, 0xf8), t.panel2 = QColor(0xff, 0xff, 0xff), t.field = QColor(0xff, 0xff, 0xff), t.line = QColor(0xe0, 0xe0, 0xe5), t.border = QColor(0xd0, 0xd0, 0xd7);
        t.text = QColor(0x1d, 0x1d, 0x22), t.dim = QColor(0x5a, 0x5a, 0x64), t.text3 = QColor(0x85, 0x85, 0x8f);
        t.accent = s.accent.darker(108), t.accent2 = QColor(0x1a, 0x66, 0xd0), t.good = QColor(0x1f, 0x8a, 0x53), t.warn = QColor(0xb2, 0x6a, 0x00), t.error = QColor(0xcf, 0x35, 0x27), t.playhead = QColor(0xc8, 0x24, 0x16);
    }
    const QVector<QColor> on{t.bg, t.panel, t.panel2, t.field};
    // the accent is written in too (links, icons, chosen words), so it stays readable everywhere: Freepad's accentText
    t.accent = readable(t.accent, on, 4.5, !l);
    t.accent2 = readable(t.accent2, on, 4.5, !l);
    t.error = readable(t.error, on, 4.5, !l);
    t.good = readable(t.good, on, 4.5, !l);
    t.warn = readable(t.warn, on, 4.5, !l);
    t.dim = readable(t.dim, on, 4.5, !l);
    t.selected = readable(mix(t.panel, t.accent, l ? 0.14 : 0.17), {t.text}, 7, l);
    return t;
}

void style(const Style &s) { g_style = s; }
bool high() { return g_high; }
bool light() { return g_style.base == QLatin1String("light") && !g_high; }
int spacing() { return g_style.spacing == QLatin1String("compact") ? -1 : g_style.spacing == QLatin1String("roomy") ? 1 : 0; }
double corners() { return g_style.corners == QLatin1String("square") ? 0 : g_style.corners == QLatin1String("round") ? 1.6 : 1; }
static bool plain() { return !g_high && !g_easy && g_style.base == QLatin1String("dark") && g_style.accent == OWN_ACCENT; }
QColor hover() { return g_high ? alpha(TEXT, .18) : light() ? QColor(0, 0, 0, 13) : QColor(255, 255, 255, 15); }
QColor pressed() { return g_high ? alpha(TEXT, .30) : light() ? QColor(0, 0, 0, 24) : QColor(255, 255, 255, 26); }
QColor accentSoft() { return g_high ? SELECTED : alpha(ACCENT, light() ? .12 : .16); }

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
        else if (l >= 105) return readable(QColor::fromHsl(qMax(h, 0), s, qMin(l, 128), a), {QColor(0xee, 0xee, 0xf1)}, 4.5, false);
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
    if (!high) {
        const Tones t = tones(g_style);
        BG = t.bg, PANEL = t.panel, PANEL_2 = t.panel2, BORDER = t.border, TEXT = t.text, TEXT_DIM = t.dim, ACCENT = t.accent, ACCENT_2 = t.accent2, FIELD = t.field, SELECTED = t.selected, ERROR_ = t.error, GOOD = t.good,
        PLAYHEAD = t.playhead, LINE = t.line, TEXT_3 = t.text3, WARN = t.warn;
    } else {  // edges instead of shades, and every colour at 7:1
        BG = Qt::black;
        PANEL = QColor(0x0a, 0x0a, 0x0a);
        PANEL_2 = QColor(0x1c, 0x1c, 0x1c);
        FIELD = Qt::black;
        LINE = BORDER = QColor(0xc8, 0xc8, 0xc8);
        TEXT = TEXT_DIM = Qt::white;
        TEXT_3 = QColor(0xd2, 0xd2, 0xd2);
        ACCENT = g_style.accent;
        for (int i = 0; i < 30 && contrast(ACCENT, PANEL_2) < 7; ++i) ACCENT = ACCENT.lighter(107);
        ACCENT_2 = QColor(0x7f, 0xd4, 0xff);
        GOOD = QColor(0x5c, 0xff, 0x8a);
        WARN = QColor(0xff, 0xe1, 0x4d);
        ERROR_ = QColor(0xff, 0x9a, 0x91);
        SELECTED = mix(BG, ACCENT, .34);
    }
    if (g_high || g_easy)
        for (QColor *c : {&PLAYHEAD, &ERROR_, &GOOD}) *c = light() ? *c : tone(*c);
    if (easy) CLIP_GREEN = QColor(0x2f, 0x67, 0x7d);  // these two have white text on them
    if (easy) PLAYHEAD = QColor(0xf0, 0xe4, 0x42);
    const QColor ink(0x17, 0x12, 0x0f);
    ON_ACCENT = contrast(ACCENT, Qt::white) > contrast(ACCENT, ink) ? QColor(Qt::white) : ink;
}

// ---------------------------------------------------------------- type
// EG Tessel, the EG apps' own typeface, is built in, under the SIL Open Font License 1.1 (OFL.txt beside the program, and
// ☰ › Help › Credits): the static, hinted weights Keyrondo uses (Light for the name at the start, Regular, Italic, SemiBold,
// Bold). Read in place from the program, once, before the first text; Segoe UI if they can't be loaded. Windows' own
// drawing (GDI, the speed test's window) gets Regular and SemiBold, for this program only.
static QString builtIn() {
    static const QString f = [] {
        static QList<QByteArray> kept;  // Qt and Windows read the fonts from here while they use them
        int ok = 0;
        for (const char *s : {"Regular", "Italic", "Light", "SemiBold", "Bold"}) {
            const QResource r(QStringLiteral(":/fonts/EGTessel-%1.ttf").arg(QLatin1String(s)));
            if (!r.isValid()) continue;
            kept << (r.compressionAlgorithm() == QResource::NoCompression ? QByteArray::fromRawData(reinterpret_cast<const char *>(r.data()), r.size())
                                                                           : r.uncompressedData());
            if (QFontDatabase::addApplicationFontFromData(kept.last()) < 0) continue;
            ++ok;
            if (qstrcmp(s, "Regular") == 0 || qstrcmp(s, "SemiBold") == 0) {
                DWORD n = 0;
                AddFontMemResourceEx(const_cast<char *>(kept.last().constData()), DWORD(kept.last().size()), nullptr, &n);
            }
        }
        return ok == 5 ? QStringLiteral("EG Tessel") : QStringLiteral("Segoe UI");
    }();
    return f;
}

QString standardFamily() { return builtIn(); }
QString family() { return g_font.isEmpty() ? builtIn() : g_font; }

QFont font(Type t) {
    QFont f;
    f.setFamily(family());
    const int px[] = {11, 13, 13, 15, 20, 30};
    f.setPixelSize(px[int(t)]);
    if (t != Type::Caption && t != Type::Body) f.setWeight(QFont::DemiBold);
    return f;
}

QFont figures(int px, bool bold) {
    QFont f;
    f.setFamily(family());
    f.setPixelSize(px);
    if (bold) f.setWeight(QFont::Bold);
    f.setFeature(QFont::Tag("tnum"), 1);
    return f;
}

QFont code(int px) {
    QFont f = figures(px);
    f.setFeature(QFont::Tag("zero"), 1);
    return f;
}

void type(QWidget *w, Type t) {
    static const char *const names[] = {"caption", "body", "strong", "subtitle", "title", "display"};
    w->setProperty("type", QLatin1String(names[int(t)]));
    if (w->style()) {
        w->style()->unpolish(w);
        w->style()->polish(w);
    }
}

QLabel *label(const QString &text, Type t, bool dimmed) {
    auto *l = new QLabel(text);
    type(l, t);
    if (dimmed) l->setProperty("dim", true);
    return l;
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
        {"menu", 0xE700}, {"error", 0xEA39}, {"accept", 0xE8FB}, {"mic", 0xE720}, {"music", 0xE8D6}, {"video", 0xE714}, {"gesture", 0xE7AD}, {"new", 0xE734},
    };
    return g;
}

static QStringList iconFamilies() {
    static const QStringList f = [] {
        QStringList l;
        for (const char *n : {"Segoe Fluent Icons", "Segoe MDL2 Assets"})  // one at a time: listing every font is slow
            if (QFontDatabase::hasFamily(QLatin1String(n))) l << QLatin1String(n);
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
    f.setStyleStrategy(QFont::NoFontMerging);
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
        // kinds of ready-made macros
        {"Movement", QColor(0xff, 0x7a, 0x3d)}, {"Hold and toggle", QColor(0xe6, 0xb8, 0x55)}, {"Clicking", QColor(0x5a, 0x9c, 0xff)}, {"Skills and combos", QColor(0xb3, 0x94, 0xff)}, {"Fighting games", QColor(0xf0, 0x7a, 0x7a)}, {"MMO and RPG", QColor(0xd8, 0x97, 0xd8)}, {"Survival and crafting", QColor(0x5f, 0xc4, 0x8a)},
        {"Strategy and building", QColor(0x46, 0xc2, 0xb0)}, {"Racing, flight and space", QColor(0x62, 0xcb, 0xe0)}, {"Open worlds", QColor(0x8f, 0xc9, 0x7a)}, {"Chat", QColor(0xc9, 0xb4, 0x6a)}, {"Capture and stream", QColor(0xe8, 0x83, 0x83)}, {"Timers and reminders", QColor(0x9a, 0xb0, 0xc8)}, {"Camera and view", QColor(0x7d, 0xb4, 0xff)},
        {"Controller", QColor(0xff, 0x9a, 0x66)}, {"Idle and clicker games", QColor(0xd1, 0xaa, 0x78)}, {"Retro and emulators", QColor(0xb3, 0x94, 0xff)}, {"Easier to play", QColor(0x46, 0xc2, 0xb0)}, {"Table and party", QColor(0xff, 0xb0, 0x7a)}, {"Around the game", QColor(0x7d, 0xb4, 0xff)},
        {"Typing", QColor(0xff, 0x7a, 0x3d)}, {"Search", QColor(0x62, 0xcb, 0xe0)}, {"Time and reminders", QColor(0x9a, 0xb0, 0xc8)}, {"Excel: cells", QColor(0x4f, 0xc0, 0x7f)}, {"Excel: text and numbers", QColor(0x4f, 0xc0, 0x7f)}, {"Excel: rows and columns", QColor(0x4f, 0xc0, 0x7f)}, {"Excel: sheets and files", QColor(0x4f, 0xc0, 0x7f)},
        {"Papers and numbers", QColor(0xd1, 0xaa, 0x78)}, {"Windows and desktop", QColor(0x7d, 0xb4, 0xff)}, {"Meetings", QColor(0xb3, 0x94, 0xff)}, {"Programming", QColor(0x8f, 0xc9, 0x7a)}, {"Creative programs", QColor(0xd8, 0x97, 0xd8)},
        {"Clipboard", QColor(0xd8, 0x97, 0xd8)}, {"Files", QColor(0xd1, 0xaa, 0x78)}, {"Programs and windows", QColor(0xe6, 0xb8, 0x55)}, {"Web", QColor(0x62, 0xcb, 0xe0)}, {"System", QColor(0xe8, 0x83, 0x83)}, {"Keyrondo", QColor(0xff, 0x9a, 0x66)},
    };
    return m.contains(c) ? tone(m.value(c)) : TEXT_DIM;
}

void darkTitleBar(QWidget *w) {
    const BOOL on = !light();
    const HWND h = reinterpret_cast<HWND>(w->winId());
    DwmSetWindowAttribute(h, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &on, sizeof on);
    const COLORREF cap = RGB(BG.red(), BG.green(), BG.blue());  // the caption is the frame's colour
    DwmSetWindowAttribute(h, 35 /* DWMWA_CAPTION_COLOR */, &cap, sizeof cap);
}

void roundPopup(QWidget *w) {
    const HWND h = reinterpret_cast<HWND>(w->winId());
    const int round = w->inherits("QTipLabel") ? 3 : 2;  // DWMWCP_ROUNDSMALL, DWMWCP_ROUND
    DwmSetWindowAttribute(h, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &round, sizeof(round));
    const COLORREF c = RGB(BORDER.red(), BORDER.green(), BORDER.blue());
    DwmSetWindowAttribute(h, 34 /* DWMWA_BORDER_COLOR */, &c, sizeof(c));
}

namespace {
// Windows 11's rounded corners for the windows Qt makes by itself: menus, tips, the lists of combo boxes
class Polisher : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject *o, QEvent *e) override {
        if (e->type() == QEvent::Show && o->isWidgetType()) {
            auto *w = static_cast<QWidget *>(o);
            if (w->isWindow() && (w->inherits("QMenu") || w->inherits("QTipLabel") || w->inherits("QComboBoxPrivateContainer"))) roundPopup(w);
            // a group box is a heading over its rows: they start where its title starts
            if (w->inherits("QGroupBox") && w->layout() && !w->property("egEdge").isValid()) {
                const QMargins m = w->layout()->contentsMargins();
                w->layout()->setContentsMargins(0, m.top(), 0, m.bottom());
                w->setProperty("egEdge", true);
            }
        }
        return false;
    }
};
}  // namespace

// ---------------------------------------------------------------- the style sheet
// Depth, from the bottom up: the work itself in wells (@field: steps, tables, logs), the frame and page bodies (@window),
// side and bottom panels (@panel) with a hairline where they meet the body, then controls and what floats (@raised).
// Each surface has its edge, so parts never run into each other; in high contrast the edges do it all.
// @names are the colours of now; longer names are replaced first, so @text doesn't eat the start of @text2.
static const char *const SHEET = R"CSS(
QMainWindow, QDialog { background: @window; }
QWidget { color: @text; }
QToolTip { background: @raised; color: @text; border: none; padding: 5px 8px; }
QMenuBar { background: @window; border: none; padding: 1px 6px; }
QMenuBar::item { padding: 4px 10px; background: transparent; border-radius: 5px; color: @text2; }
QMenuBar::item:selected { background: @hover; color: @text; }
QMenu { background: @raised; border: none; padding: 5px; }
QMenu::item { padding: @padMenu; border-radius: 5px; margin: 0 1px; }
QMenu::item:selected { background: @accentSoft; color: @text; }
QMenu::item:disabled { color: @text3; background: transparent; }
QMenu::separator { height: 1px; background: @line; margin: 5px 6px; }
QMenu::icon { padding-left: 8px; }
QMenu::indicator { width: 14px; height: 14px; padding-left: 8px; }
QToolButton { border: none; border-radius: 6px; padding: 4px 6px; background: transparent; }
QToolButton:hover { background: @fxHover; }
QToolButton:pressed { background: @fxPressed; }
QToolButton:checked { background: @fxChecked; color: @accent; }
QToolButton:disabled { color: @text3; }
QToolButton::menu-indicator { image: none; width: 0; }
QPushButton { background: @raised; border: 1px solid @border; border-radius: 6px; padding: @padButton; min-height: 18px; }
QPushButton:hover { background: @fxRaised; border-color: @borderHover; }
QPushButton:pressed { background: @raised; color: @text2; }
QPushButton:disabled { color: @text3; background: @raised; border-color: @line; }
QPushButton:default, QPushButton[accent="true"] { background: @accent; color: @onAccent; border: 1px solid @accent; font-weight: 600; }
QPushButton:default:hover, QPushButton[accent="true"]:hover { background: @fxAccent; border-color: @fxAccent; }
QPushButton:default:disabled, QPushButton[accent="true"]:disabled { background: @raised; color: @text3; border-color: @line; }
QPushButton[kind="ghost"] { background: transparent; border-color: transparent; color: @text2; }
QPushButton[kind="ghost"]:hover { background: @fxHover; color: @text; }
QPushButton::menu-indicator { image: none; width: 0; }
QPushButton[recording="true"] { background: @recordBack; border-color: @playhead; color: @recordText; font-weight: 600; }
QPushButton#linkButton, QPushButton[kind="link"] { background: transparent; border: none; color: @accent; padding: 4px 2px; min-height: 0; }
QPushButton#linkButton:hover, QPushButton[kind="link"]:hover { text-decoration: underline; }
QPushButton#linkButton:disabled { color: @text3; }
QPushButton#chip { border-radius: 11px; padding: 1px 9px; font-size: 11px; color: @text2; background: @raised; border: 1px solid @border; min-height: 0; }
QPushButton#chip:hover { color: @text; border-color: @borderHover; }
QPushButton#keyField { text-align: left; background: @field; padding: 4px 8px; border-bottom-color: @fieldEdge; }
QPushButton#keyField[capturing="true"] { border-color: @accent; color: @accent; }
QLineEdit, QSpinBox, QDoubleSpinBox, QDateEdit, QTimeEdit, QDateTimeEdit, QComboBox, QPlainTextEdit, QTextEdit {
    background: @field; border: 1px solid @border; border-bottom-color: @fieldEdge; border-radius: 6px; padding: @padField;
    selection-background-color: @selection; selection-color: @text;
}
QLineEdit:hover, QSpinBox:hover, QDoubleSpinBox:hover, QDateEdit:hover, QTimeEdit:hover, QComboBox:hover { border-color: @borderHover; }
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QDateEdit:focus, QTimeEdit:focus, QComboBox:editable:focus, QComboBox:on, QPlainTextEdit:focus, QTextEdit:focus { border-color: @fxFocus; }
QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QComboBox:disabled, QPlainTextEdit:disabled { color: @text3; border-color: @line; }
QLineEdit[bad="true"], QPlainTextEdit[bad="true"] { border-color: @bad; }
QComboBox::drop-down { border: none; width: 24px; }
QComboBox::down-arrow { image: url(:/ui/down-@mode.png); width: 10px; height: 10px; }
QComboBox QAbstractItemView { background: @raised; border: none; padding: 4px; outline: none; selection-background-color: @accentSoft; selection-color: @text; }
QComboBox QAbstractItemView::item { min-height: 26px; border-radius: 5px; padding: 0 8px; }
QSpinBox::up-button, QDoubleSpinBox::up-button, QSpinBox::down-button, QDoubleSpinBox::down-button { width: 0; border: none; }
QSlider::groove:horizontal { height: 4px; background: @track; border-radius: 2px; }
QSlider::sub-page:horizontal { background: @accent; border-radius: 2px; }
QSlider::handle:horizontal { background: @knob; width: 14px; height: 14px; margin: -5px 0; border-radius: 7px; }
QSlider::handle:horizontal:hover { background: @knobHover; }
QSlider::sub-page:horizontal:disabled { background: @text3; }
QGroupBox { border: none; margin-top: 24px; padding: 6px 0 0 0; font-weight: 600; }
QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top left; left: 0; padding: 0 0 2px 0; color: @text; }
QSplitter::handle { background: @window; }
QSplitter::handle:horizontal { width: 4px; }
QSplitter::handle:vertical { height: 4px; }
QSplitter::handle:hover { background: @accent; }
QScrollBar:horizontal { height: 12px; background: transparent; margin: 0; }
QScrollBar:vertical { width: 12px; background: transparent; margin: 0; }
QScrollBar::handle { background: @scroll; border-radius: 3px; min-width: 28px; min-height: 28px; margin: 3px; }
QScrollBar::handle:hover { background: @scrollHover; border-radius: 4px; margin: 2px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QAbstractScrollArea::corner { background: transparent; }
QScrollArea { background: transparent; border: none; }
QScrollArea > QWidget > QWidget#scrollBody { background: transparent; }
QListView, QTreeView { icon-size: 15px; }
QListView, QListWidget { background: @field; border: none; outline: none; }
QListWidget::item { border-radius: 5px; padding: @padItem; color: @text; }
QListWidget::item:hover { background: @hover; }
QListWidget::item:selected { background: @accentSoft; color: @text; }
QTreeWidget, QTableWidget, QTreeView, QTableView { background: @field; border: 1px solid @line; border-radius: 6px; padding: 2px; outline: none; gridline-color: @line; alternate-background-color: @panel; }
QListWidget[well="true"], QPlainTextEdit[well="true"] { background: @field; border: 1px solid @line; border-radius: 6px; padding: 2px; }
QTreeWidget::item, QTableWidget::item { padding: @padRow; border: none; }
QTreeWidget::item:hover { background: @hover; }
QTreeWidget::item:selected, QTableWidget::item:selected { background: @accentSoft; color: @text; }
QHeaderView { background: @panel; border: none; }
QHeaderView::section { background: @panel; color: @text2; border: none; border-bottom: 1px solid @line; padding: 5px 8px; }
QTableCornerButton::section { background: @panel; border: none; }
QProgressBar { background: @field; border: 1px solid @border; border-radius: 6px; text-align: center; height: 18px; }
QProgressBar::chunk { background: @accent; border-radius: 5px; }
QStatusBar { background: @window; color: @text2; border-top: 1px solid @line; }
QStatusBar::item { border: none; }
QStatusBar QToolButton { color: @text2; padding: 2px 8px; border-radius: 4px; }
QStatusBar QToolButton:hover { color: @text; }
QStatusBar QLabel { color: @text2; }
QTabWidget::pane { border: none; }
QCheckBox { spacing: 8px; }
QCheckBox::indicator { width: 16px; height: 16px; border: 1px solid @boxEdge; border-radius: 4px; background: @field; }
QCheckBox::indicator:hover { border-color: @accent; }
QCheckBox::indicator:checked { background: @accent; border: 1px solid @accent; image: url(:/ui/check-@ink.png); }
QCheckBox::indicator:disabled { border-color: @line; background: @panel; }
QCheckBox::indicator:checked:disabled { background: @text3; border-color: @text3; }
QAbstractItemView::indicator { width: 16px; height: 16px; border: 1px solid @boxEdge; border-radius: 4px; background: @field; margin-right: 6px; }
QAbstractItemView::indicator:hover { border-color: @accent; }
QAbstractItemView::indicator:checked { background: @accent; border: 1px solid @accent; image: url(:/ui/check-@ink.png); }
QAbstractItemView::indicator:disabled { border-color: @line; background: @panel; }
QCheckBox:disabled { color: @text3; }
QRadioButton { spacing: 8px; }
QRadioButton::indicator { width: 14px; height: 14px; border: 1px solid @boxEdge; border-radius: 8px; background: @field; }
QRadioButton::indicator:hover { border-color: @accent; }
QRadioButton::indicator:checked { border: 5px solid @accent; width: 6px; height: 6px; background: @onAccent; }
QRadioButton:disabled { color: @text3; }
*[type="caption"] { font-size: 11px; }
*[type="strong"] { font-weight: 600; }
*[type="subtitle"] { font-size: 15px; font-weight: 600; }
*[type="title"] { font-size: 20px; font-weight: 600; }
*[type="display"] { font-size: 30px; font-weight: 600; }
QLabel[panelTitle="true"] { color: @text2; font-weight: 600; padding: 6px 8px; }
QFrame[panel="true"] { background: @panel; border: 1px solid @line; border-radius: 10px; }
QFrame[panel="true"] QLabel { background: transparent; }
QLabel[timecode="true"] { color: @text; }
QLabel[dim="true"] { color: @text2; }
QLabel[hint="true"] { color: @text3; }
QLabel[error="true"] { color: @bad; }
QWidget#topRow { background: @window; border-bottom: 1px solid @line; }
QWidget#topPad { background: @window; }  /* over it, a maximised window goes beyond the screen */
QToolButton#menuButton { padding: 0; border-radius: 6px; }
QToolButton#settingsButton { color: @text2; padding: 2px 10px 7px 8px; }  /* its words on the tabs' line */
QToolButton#settingsButton:hover { color: @text; }
QToolButton#findButton { padding: 2px 0 7px 0; }
QListView#palette { background: transparent; border: none; outline: none; }
QListView#palette::item { min-height: 36px; }
QLineEdit#paletteField { background: transparent; border: none; border-radius: 0; padding: 4px 2px; }
QLineEdit#paletteField:focus { border: none; }
QTabBar#pageTabs { background: transparent; border: none; }
QFrame#sideSwitch { background: @field; border: 1px solid @line; border-radius: 7px; }
QPushButton#sideButton { background: transparent; border: none; border-radius: 5px; padding: 4px 12px; color: @text2; font-weight: 600; min-height: 0; }
QPushButton#sideButton:hover { color: @text; }
QPushButton#sideButton:checked { background: @fxSegment; color: @text; }
QTabBar#pageTabs::tab, QTabBar#innerTabs::tab { background: transparent; color: @text2; padding: 7px 14px 7px 12px; border: none; border-bottom: 2px solid transparent; }
QTabBar#innerTabs::tab { padding: 6px 14px 6px 14px; }
QTabBar#pageTabs::tab:hover, QTabBar#innerTabs::tab:hover { color: @text; }
QTabBar#pageTabs::tab:selected, QTabBar#innerTabs::tab:selected { color: @text; border-bottom: 2px solid @fxLine; }
QTabBar QToolButton { background: @window; border-radius: 5px; }
QTabBar QToolButton::left-arrow { image: url(:/ui/left-@mode.png); width: 10px; height: 10px; }
QTabBar QToolButton::right-arrow { image: url(:/ui/right-@mode.png); width: 10px; height: 10px; }
QTabBar QToolButton:hover { background: @raised; }
QWidget#browserSide { background: @panel; border-right: 1px solid @line; }
QWidget#inspector { background: @panel; border-left: 1px solid @line; }
QTreeWidget#browserTree { background: transparent; border: none; border-radius: 0; padding: 0; outline: none; show-decoration-selected: 0; icon-size: 14px; }
QTreeWidget#browserTree::item { padding: @padBrowser; border-radius: 5px; }
QTreeWidget#browserTree::item:hover { background: @hover; }
QTreeWidget#browserTree::item:selected { background: @accentSoft; color: @text; }
QTreeWidget#browserTree[library="true"]::item, QTreeWidget#browserTree[library="true"]::item:hover, QTreeWidget#browserTree[library="true"]::item:selected { background: transparent; border: none; }
QTreeWidget#browserTree[library="true"]::branch { background: transparent; image: none; }
QTreeWidget#browserTree[library="true"]::branch:has-children:closed { image: url(:/ui/right-@mode.png); }
QTreeWidget#browserTree[library="true"]::branch:has-children:open { image: url(:/ui/down-@mode.png); }
QPushButton[compact="true"] { padding: 3px 10px; min-height: 0; }
QListView#actionList { background: @field; border: 1px solid @line; border-radius: 8px; padding: 3px 0; }
QWidget#bottomPanel, QWidget#transport { background: @panel; border-top: 1px solid @line; }
QTabBar#innerTabs[rule="true"] { border-bottom: 1px solid @line; }
QLabel#browserTitle { font-size: 20px; font-weight: 600; }
QLineEdit#macroName { font-size: 15px; font-weight: 600; background: transparent; border: 1px solid transparent; padding: 2px 4px; }
QLineEdit#macroName:hover { border-color: @border; }
QLineEdit#macroName:focus { border-color: @accent; background: @field; }
QLabel#welcomeTitle { font-size: 30px; font-weight: 600; padding-top: 10px; }
QPushButton#welcomeButton { padding: 10px 26px; font-size: 15px; }
QFrame#osd { background: transparent; border: none; }
QFrame#osd QLabel { background: transparent; font-size: 15px; }
QFrame#hud { background: transparent; border: none; }
QFrame#hud QLabel { background: transparent; }
QFrame#popup { background: @raised; border: 1px solid @border; border-radius: 12px; }
QFrame#popup QLineEdit { font-size: 15px; padding: 7px 10px; }
QLabel#emptyIcon { color: @text3; }
QLabel#emptyTitle { font-size: 15px; font-weight: 600; }
QLabel#emptyText { color: @text2; }
)CSS";

// High contrast: shapes get edges instead of shades.
static const char *const EDGES = R"CSS(
QMenu, QToolTip, QFrame#popup { border: 1px solid @border; }
QToolButton:hover { border: 1px solid @border; }
QToolButton:checked { border: 1px solid @accent; }
QMenu::item:selected { border: 1px solid @accent; }
QPushButton { border: 1px solid @border; }
QSlider::groove:horizontal { background: @border; }
QListWidget::item:selected, QTreeWidget::item:selected, QTreeWidget#browserTree::item:selected { border: 1px solid @accent; }
QScrollBar::handle { background: @border; }
QPushButton#sideButton:checked { border: 1px solid @accent; }
QFrame[panel="true"] { border: 1px solid @border; }
)CSS";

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
    p.setColor(QPalette::Highlight, blend(FIELD, ACCENT, light() ? .30 : .42));
    p.setColor(QPalette::HighlightedText, TEXT);
    p.setColor(QPalette::Link, ACCENT);
    p.setColor(QPalette::PlaceholderText, TEXT_3);
    p.setColor(QPalette::Accent, ACCENT);
    p.setColor(QPalette::Light, PANEL_2);
    p.setColor(QPalette::Mid, BORDER);
    p.setColor(QPalette::Midlight, LINE);
    for (const auto r : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) p.setColor(QPalette::Disabled, r, TEXT_3);
    app.setPalette(p);
    app.setFont(font(Type::Body));

    const bool l = light(), fx = Motion::on();
    const QColor none(0, 0, 0, 0);
    QVector<QPair<QString, QColor>> vars = {
        {QStringLiteral("@window"), BG}, {QStringLiteral("@panel"), PANEL}, {QStringLiteral("@raised"), PANEL_2}, {QStringLiteral("@field"), FIELD}, {QStringLiteral("@line"), LINE},
        {QStringLiteral("@border"), BORDER}, {QStringLiteral("@borderHover"), blend(BORDER, TEXT, .18)}, {QStringLiteral("@text"), TEXT}, {QStringLiteral("@text2"), TEXT_DIM}, {QStringLiteral("@text3"), TEXT_3},
        {QStringLiteral("@accent"), ACCENT}, {QStringLiteral("@onAccent"), ON_ACCENT}, {QStringLiteral("@accentSoft"), accentSoft()}, {QStringLiteral("@hover"), hover()}, {QStringLiteral("@pressed"), pressed()},
        {QStringLiteral("@bad"), ERROR_}, {QStringLiteral("@playhead"), PLAYHEAD}, {QStringLiteral("@selection"), blend(FIELD, ACCENT, l ? .30 : .42)},
        {QStringLiteral("@track"), blend(PANEL, TEXT, .16)}, {QStringLiteral("@knobHover"), l ? ACCENT.darker(108) : QColor(Qt::white)}, {QStringLiteral("@knob"), l ? ACCENT : TEXT},
        {QStringLiteral("@scrollHover"), alpha(TEXT, .34)}, {QStringLiteral("@scroll"), alpha(TEXT, .18)},
        // where the outline is the only thing that shows the control, it is at 3:1 (WCAG 1.4.11), a little more than EG's borders
        {QStringLiteral("@fieldEdge"), g_high ? BORDER : blend(BORDER, TEXT, l ? .35 : .28)}, {QStringLiteral("@boxEdge"), g_high ? BORDER : blend(BORDER, TEXT, l ? .45 : .35)},
        {QStringLiteral("@recordBack"), blend(PANEL_2, PLAYHEAD, l ? .14 : .26)}, {QStringLiteral("@recordText"), l ? PLAYHEAD.darker(115) : blend(PLAYHEAD, TEXT, .4)},
        // with animations, what is pointed at, pressed or chosen is painted by Motion, and fades
        {QStringLiteral("@fxHover"), fx ? none : hover()}, {QStringLiteral("@fxPressed"), fx ? none : pressed()}, {QStringLiteral("@fxChecked"), fx ? none : accentSoft()},
        {QStringLiteral("@fxRaised"), fx ? PANEL_2 : blend(PANEL_2, TEXT, .07)}, {QStringLiteral("@fxAccent"), fx ? ACCENT : (l ? ACCENT.darker(108) : ACCENT.lighter(112))},
        {QStringLiteral("@fxFocus"), fx ? BORDER : ACCENT}, {QStringLiteral("@fxLine"), fx ? none : ACCENT}, {QStringLiteral("@fxSegment"), fx ? none : blend(FIELD, TEXT, l ? .10 : .13)},
    };
    std::sort(vars.begin(), vars.end(), [](const auto &a, const auto &b) { return a.first.size() > b.first.size(); });
    QString css = QString::fromUtf8(SHEET);
    if (g_high) css += QString::fromUtf8(EDGES);
    const int d = spacing();
    const auto pad = [&](const char *name, const char *compact, const char *normal, const char *roomy) { css.replace(QLatin1String(name), QLatin1String(d < 0 ? compact : d > 0 ? roomy : normal)); };
    pad("@padButton", "3px 12px", "5px 14px", "7px 16px");
    pad("@padField", "2px 6px", "4px 8px", "6px 10px");
    pad("@padItem", "2px", "4px", "7px");
    pad("@padRow", "2px 6px", "4px 6px", "7px 8px");
    pad("@padBrowser", "2px 2px", "4px 2px", "7px 2px");
    pad("@padMenu", "4px 26px 4px 10px", "6px 28px 6px 12px", "9px 30px 9px 14px");
    css.replace(QLatin1String("@mode"), l ? QLatin1String("light") : QLatin1String("dark"));
    css.replace(QLatin1String("@ink"), ON_ACCENT == QColor(Qt::white) ? QLatin1String("light") : QLatin1String("dark"));
    const auto rgba = [](const QColor &c) { return QStringLiteral("rgba(%1,%2,%3,%4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(c.alpha()); };
    for (const auto &[k, v] : vars) css.replace(k, v.alpha() == 255 ? v.name() : rgba(v));
    if (corners() != 1) {  // circles stay circles
        static const QRegularExpression re(QStringLiteral("border-radius: (\\d+)px"));
        QString out;
        for (const QString &line : css.split(QLatin1Char('\n'))) {
            QString x = line;
            const bool round = line.contains(QLatin1String("::handle")) || line.contains(QLatin1String("QRadioButton")) || line.contains(QLatin1String("::groove")) || line.contains(QLatin1String("#chip"));
            if (!round) {
                qsizetype at = 0;
                QString y;
                for (auto it = re.globalMatch(line); it.hasNext();) {
                    const auto m = it.next();
                    y += line.mid(at, m.capturedStart() - at) + QStringLiteral("border-radius: %1px").arg(qMin(12, qRound(m.captured(1).toInt() * corners())));
                    at = m.capturedEnd();
                }
                x = y + line.mid(at);
            }
            out += x + QLatin1Char('\n');
        }
        css = out;
    }
    app.setStyleSheet(css);
    // Windows gives some kinds of controls a font of their own (lists, trees and tables, menus, tooltips, the status
    // bar, message boxes), which wins over the app's: they get the app's family too, at the size Windows gives them.
    // After the style sheet: setting one hands Windows' fonts out again.
    for (const char *c : {"QAbstractItemView", "QMenu", "QMenuBar", "QTipLabel", "QStatusBar", "QMessageBox", "QDockWidgetTitle", "QMdiSubWindowTitleBar"}) {
        QFont f = QApplication::font(c);
        f.setFamilies({family()});
        QApplication::setFont(f, c);
    }
    static bool once = false;
    if (!once) {
        once = true;
        app.installEventFilter(new Polisher(&app));
        Motion::install();
    }
}
}  // namespace Theme
