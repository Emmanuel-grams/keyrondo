// Makes the short film: Keyrondo itself, played by a script, without showing a window.
//   egfilm prepare <folder>            real results of the recipes (Excel, Word), as files
//   egfilm music <out.wav> <seconds>
//   egfilm film <folder> <out.mp4> <ffmpeg>   the film; <folder> also has the pictures of those results
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QWindow>
#include <cmath>

#include "auto/recipes.h"
#include "auto/samples.h"
#include "auto/store.h"
#include "core/defs.h"
#include "engine/engine.h"
#include "ui/access.h"
#include "ui/mainwindow.h"
#include "ui/theme.h"

struct Quiet : Output {
    void key(Keys::Code, bool) override {}
    void button(Keys::Code, bool) override {}
    void wheel(int, int) override {}
    void moveTo(int, int) override {}
    void moveBy(int, int) override {}
    void text(const QString &) override {}
    QPoint cursor() override { return {400, 300}; }
};

static constexpr int FPS = 30, W = 1920, H = 1080;
static constexpr QRect SCREEN(80, 18, 1760, 990);

static double ease(double t) { return t < 0 ? 0 : t > 1 ? 1 : t * t * (3 - 2 * t); }

class Film {
public:
    MainWindow *w = nullptr;
    QProcess ff;
    QPointF at{720, 400};
    double ring = -1;                 // how long ago something was clicked
    bool pointer = true;
    QString say, saidBefore;
    double sayAge = 10;
    qint64 frames = 0;
    QElapsedTimer clock;
    struct Out {
        QPixmap p;
        QPointF at;
        double in = 0;                         // how far it has come in
    };
    QVector<Out> results;
    std::function<void()> tick;                // every frame
    std::function<void(QPainter &)> over;

    void start(const QString &ffmpeg, const QString &out) {
        ff.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        ff.start(ffmpeg, {"-y", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "bgra", "-s", QStringLiteral("%1x%2").arg(W).arg(H), "-r", QString::number(FPS), "-i", "-", "-c:v", "libx264", "-preset", "medium", "-crf", "20", "-pix_fmt", "yuv420p", "-movflags", "+faststart", out});
        ff.waitForStarted();
        clock.start();
    }
    void end() {
        ff.closeWriteChannel();
        ff.waitForFinished(-1);
    }
    void caption(const char *t) {
        saidBefore = say;
        say = QString::fromUtf8(t);
        sayAge = 0;
    }
    QImage shot() {
        QImage img(QSize(1760, 990), QImage::Format_ARGB32_Premultiplied);
        img.fill(Theme::BG);
        QPainter p(&img);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const QPixmap m = w->grab();
        p.drawPixmap(QRectF(0, 0, 1760, 990), m, QRectF(m.rect()));
        for (QWidget *t : QApplication::topLevelWidgets()) {
            if (t == w || !t->isVisible() || t->windowType() == Qt::ToolTip || !t->testAttribute(Qt::WA_DontShowOnScreen)) continue;
            const QPixmap x = t->grab();
            const QPointF o = (QPointF(t->pos() - w->pos())) * 1760.0 / w->width();
            p.drawPixmap(QRectF(o, QSizeF(t->size()) * 1760.0 / w->width()), x, QRectF(x.rect()));
        }
        return img;
    }
    void backdrop(QPainter &p) {
        QLinearGradient g(0, 0, W, H);
        g.setColorAt(0, QColor(0x22, 0x1a, 0x17));
        g.setColorAt(0.5, QColor(0x10, 0x10, 0x12));
        g.setColorAt(1, QColor(0x14, 0x18, 0x20));
        p.fillRect(QRect(0, 0, W, H), g);
    }
    void put(const QImage &img) {
        ff.write(reinterpret_cast<const char *>(img.constBits()), img.sizeInBytes());
        while (ff.bytesToWrite() > 64 << 20) ff.waitForBytesWritten(100);
        ++frames;
        sayAge += 1.0 / FPS;
        if (ring >= 0) ring += 1.0 / FPS;
        if (ring > 0.5) ring = -1;
    }
    void frame(double fade = 1) {
        if (tick) tick();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        const QImage s = shot();
        QImage img(W, H, QImage::Format_RGB32);
        QPainter p(&img);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        backdrop(p);
        for (int i = 10; i > 0; --i) {  // a shadow
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, 14));
            p.drawRoundedRect(QRectF(SCREEN).adjusted(-i * 2, -i * 2 + 4, i * 2, i * 2 + 4), 14 + i, 14 + i);
        }
        QPainterPath clip;
        clip.addRoundedRect(SCREEN, 12, 12);
        p.save();
        p.setClipPath(clip);
        p.drawImage(SCREEN, s);
        p.restore();
        p.setPen(QPen(QColor(255, 255, 255, 28), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(SCREEN, 12, 12);
        if (over) over(p);
        if (!results.isEmpty()) p.fillRect(SCREEN, QColor(0, 0, 0, int(120 * ease(results.first().in))));
        for (const Out &r : std::as_const(results)) {  // what came out
            const double k = ease(r.in);
            p.save();
            p.translate(0, (1 - k) * 260);
            p.setOpacity(k);
            const QRectF to(r.at, QSizeF(r.p.size()));
            for (int i = 8; i > 0; --i) {
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(0, 0, 0, 18));
                p.drawRoundedRect(to.adjusted(-i * 3, -i * 3 + 8, i * 3, i * 3 + 8), 10, 10);
            }
            p.drawPixmap(to.topLeft(), r.p);
            p.restore();
        }
        // the pointer
        if (pointer) {
            const QPointF c = QPointF(SCREEN.topLeft()) + at * 1760.0 / w->width();
            if (ring >= 0) {
                p.setPen(QPen(QColor(0xff, 0x7a, 0x3d, int(255 * (1 - ring / 0.5))), 4));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(c, 8 + ring * 70, 8 + ring * 70);
            }
            p.save();
            p.translate(c);
            p.scale(1.55, 1.55);
            QPainterPath a;
            a.moveTo(0, 0);
            a.lineTo(0, 17);
            a.lineTo(4, 13.2);
            a.lineTo(6.8, 19.4);
            a.lineTo(9.4, 18.2);
            a.lineTo(6.7, 12.2);
            a.lineTo(12, 12);
            a.closeSubpath();
            p.setPen(QPen(QColor(0, 0, 0, 220), 1.4));
            p.setBrush(Qt::white);
            p.drawPath(a);
            p.restore();
        }
        words(p);
        if (fade < 1) p.fillRect(img.rect(), QColor(0x10, 0x10, 0x12, int(255 * (1 - fade))));
        p.end();
        put(img);
        // so that what the app does by itself takes as long as it does
        while (clock.elapsed() < frames * 1000 / FPS) QCoreApplication::processEvents(QEventLoop::AllEvents, 4);
        if (clock.elapsed() > frames * 1000 / FPS + 400) late();
    }
    void late() {  // it doesn't have to catch up
        const qint64 is = clock.elapsed();
        m_shift += is - frames * 1000 / FPS;
        clock.start();
        m_base = frames;
        frames = 0;
        total += m_base;
    }
    void words(QPainter &p) {
        QFont f(QStringLiteral("Segoe UI"));
        f.setPixelSize(30);
        f.setWeight(QFont::DemiBold);
        p.setFont(f);
        const auto line = [&](const QString &t, double a, double dy) {
            if (a <= 0 || t.isEmpty()) return;
            p.setPen(QColor(245, 245, 247, int(255 * a)));
            p.drawText(QRectF(0, SCREEN.bottom() + 8 + dy, W, 56), Qt::AlignCenter, t);
        };
        line(saidBefore, 1 - sayAge / 0.25, -sayAge * 30);
        line(say, ease((sayAge - 0.15) / 0.4), 10 * (1 - ease((sayAge - 0.15) / 0.4)));
    }
    void hold(double s) {
        for (int i = 0; i < qRound(s * FPS); ++i) frame();
    }
    QPoint mid(QWidget *x, double fx = 0.5, double fy = 0.5) { return x ? x->mapTo(w, QPoint(int(x->width() * fx), int(x->height() * fy))) : QPoint(700, 400); }
    void go(QPointF to, double s = 0.7) {
        const QPointF from = at;
        const int n = qMax(1, qRound(s * FPS));
        const QPointF bend((to.y() - from.y()) * 0.08, (from.x() - to.x()) * 0.08);
        for (int i = 1; i <= n; ++i) {
            const double t = ease(double(i) / n);
            at = from + (to - from) * t + bend * std::sin(t * M_PI);
            if (w->windowHandle()) QTest::mouseMove(w->windowHandle(), at.toPoint());
            frame();
        }
    }
    void click(bool wait = true) {
        ring = 0;
        if (w->windowHandle()) QTest::mouseClick(w->windowHandle(), Qt::LeftButton, {}, at.toPoint());
        if (wait) hold(0.35);
    }
    void tap(QWidget *x, double s = 0.7) {
        go(mid(x), s);
        click();
    }
    // a card over everything
    void card(const QString &big, const QString &small, double s, const QPixmap &icon, bool in, bool out) {
        const int n = qRound(s * FPS);
        for (int i = 0; i < n; ++i) {
            QImage img(W, H, QImage::Format_RGB32);
            QPainter p(&img);
            p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
            backdrop(p);
            const double t = double(i) / FPS, a = qMin(in ? ease(t / 0.6) : 1.0, out ? ease((s - t) / 0.5) : 1.0), up = in ? 24 * (1 - ease(t / 0.9)) : 0;
            p.setOpacity(a);
            p.drawPixmap(QRectF(W / 2.0 - 110, 270 + up, 220, 220), icon, QRectF(icon.rect()));
            QFont f(QStringLiteral("Segoe UI"));
            f.setPixelSize(92);
            f.setWeight(QFont::DemiBold);
            p.setFont(f);
            p.setPen(QColor(0xf4, 0xf4, 0xf6));
            p.drawText(QRectF(0, 520 + up, W, 120), Qt::AlignCenter, big);
            f.setPixelSize(36);
            f.setWeight(QFont::Normal);
            p.setFont(f);
            p.setPen(QColor(0xc0, 0xc0, 0xc8));
            p.setOpacity(a * (in ? ease((t - 0.4) / 0.7) : 1));
            p.drawText(QRectF(0, 650 + up, W, 130), Qt::AlignHCenter | Qt::AlignTop, small);
            p.end();
            put(img);
        }
        clock.start();
        total += frames;
        frames = 0;
    }
    qint64 total = 0;

private:
    qint64 m_shift = 0, m_base = 0;
};

static Macro recipe(const char *id, const QString &folder) {
    for (const Recipe &r : recipes())
        if (r.id == QLatin1String(id)) {
            Macro m = r.make();
            m.id = newId();
            m.name = r.name;
            m.folder = r.cat;
            for (Action &a : m.actions) {
                if (a.type == QLatin1String("run.open")) a.on = false;
                if (a.type == QLatin1String("br.open")) a.p["hidden"] = true;
                if (a.type == QLatin1String("var.text") && a.p["var"].toString() == QLatin1String("folder")) a.p["value"] = folder;
            }
            return m;
        }
    return {};
}

static int prepare(const QString &dir) {
    QTemporaryDir tmp;
    Library lib(tmp.path());
    lib.load();
    Engine e(&lib);
    e.start(false);
    Samples::make(dir);
    for (const char *id : {"invoices", "monthly", "supplier"}) {
        Macro m = recipe(id, QDir::toNativeSeparators(dir));
        if (QLatin1String(id) == QLatin1String("supplier"))  // as a page as well
            for (int i = 0; i < m.actions.size(); ++i)
                if (m.actions[i].type == QLatin1String("xl.save")) {
                    m.actions.insert(i + 1, makeAction(QStringLiteral("xl.pdf"), {{"file", "{folder}\\Invoice check.pdf"}}));
                    break;
                }
        lib.macros.append(m);
        e.rebuild();
        QSignalSpy spy(&e, &Engine::runEnded);
        e.startMacro(m.id, {});
        while (spy.isEmpty()) QTest::qWait(50);
        qInfo("%s: %s", id, qPrintable(spy[0][2].toString().isEmpty() ? QStringLiteral("ok") : spy[0][2].toString()));
    }
    return 0;
}

// Quiet music of its own: four chords, a bass, and notes that go through them.
static int music(const QString &file, double seconds) {
    constexpr int RATE = 44100;
    const int n = int(seconds * RATE);
    std::vector<float> l(size_t(n), 0), r(size_t(n), 0);
    const auto hz = [](double note) { return 440 * std::pow(2, (note - 69) / 12); };
    const double beat = 60.0 / 92, bar = beat * 4;
    const int chords[8][4] = {{57, 60, 64, 71}, {53, 57, 60, 67}, {48, 55, 64, 67}, {55, 59, 62, 69}, {57, 60, 64, 72}, {53, 60, 64, 69}, {50, 57, 62, 65}, {52, 59, 62, 68}};
    const auto add = [&](double at, double len, double f, double vol, double pan, int kind) {
        const int a = int(at * RATE), m = int(len * RATE);
        for (int i = 0; i < m && a + i < n; ++i) {
            if (a + i < 0) continue;
            const double t = double(i) / RATE, x = 2 * M_PI * f * t;
            double s = 0, env = 0;
            if (kind == 0) {  // a pad: soft, slightly out of tune with itself
                env = std::min(1.0, t / 1.1) * std::min(1.0, (len - t) / 1.4);
                s = std::sin(x * 0.997) + std::sin(x * 1.003) + 0.35 * std::sin(x * 2.004) + 0.12 * std::sin(x * 3);
            } else if (kind == 1) {  // plucked
                env = std::exp(-t * 4.2) * std::min(1.0, t / 0.004);
                s = std::sin(x) + 0.5 * std::sin(2 * x) * std::exp(-t * 6) + 0.25 * std::sin(3 * x) * std::exp(-t * 10);
            } else {  // bass
                env = std::exp(-t * 1.5) * std::min(1.0, t / 0.012) * std::min(1.0, (len - t) / 0.05);
                s = std::sin(x) + 0.28 * std::sin(2 * x);
            }
            const float v = float(s * env * vol);
            l[size_t(a + i)] += v * float(1 - pan);
            r[size_t(a + i)] += v * float(pan);
        }
    };
    const int bars = int(seconds / bar) + 1;
    for (int b = 0; b < bars; ++b) {
        const int *c = chords[b % 8];
        const double at = b * bar;
        for (int k = 0; k < 4; ++k) add(at - 0.3, bar + 1.2, hz(c[k]), 0.030, 0.3 + 0.13 * k, 0);
        if (b >= 2)
            for (const double q : {0.0, 2.5}) add(at + q * beat, beat * 1.6, hz(c[0] - 24), 0.13, 0.5, 2);
        if (b >= 1 && b < bars - 2)
            for (int e = 0; e < 8; ++e) {
                static const int order[] = {0, 2, 1, 3, 2, 3, 1, 2};
                if (b < 3 && e % 2) continue;
                add(at + e * beat / 2, 1.1, hz(c[order[(e + b) % 8]] + 12 + (e == 5 && b % 4 == 3 ? 12 : 0)), 0.052 + (e % 4 ? 0 : 0.016), e % 2 ? 0.68 : 0.32, 1);
            }
    }
    // an echo
    const int d = int(beat * 0.75 * RATE);
    for (int i = d; i < n; ++i) {
        l[size_t(i)] += 0.26f * r[size_t(i - d)];
        r[size_t(i)] += 0.26f * l[size_t(i - d)];
    }
    QFile f(file);
    if (!f.open(QIODevice::WriteOnly)) return 1;
    QByteArray pcm(n * 4, 0);
    auto *o = reinterpret_cast<qint16 *>(pcm.data());
    for (int i = 0; i < n; ++i) {
        const double t = double(i) / RATE, g = std::min(1.0, t / 1.5) * std::min(1.0, (seconds - t) / 3.5) * 1.15;
        o[2 * i] = qint16(std::tanh(l[size_t(i)] * g) * 30000);
        o[2 * i + 1] = qint16(std::tanh(r[size_t(i)] * g) * 30000);
    }
    const auto u32 = [&](quint32 v) { f.write(reinterpret_cast<const char *>(&v), 4); };
    const auto u16 = [&](quint16 v) { f.write(reinterpret_cast<const char *>(&v), 2); };
    f.write("RIFF"), u32(quint32(36 + pcm.size())), f.write("WAVEfmt "), u32(16), u16(1), u16(2), u32(RATE), u32(RATE * 4), u16(4), u16(16), f.write("data"), u32(quint32(pcm.size())), f.write(pcm);
    return 0;
}

int main(int argc, char **argv) {
    qputenv("EG_SILENT", "1");  // nothing is said aloud, the loudness stays
    qputenv("EG_NO_XINPUT", "1");
    qputenv("QT_SCALE_FACTOR", "1.2222");
    QApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.value(1) == QLatin1String("prepare")) return prepare(args.value(2));
    if (args.value(1) == QLatin1String("music")) return music(args.value(2), args.value(3).toDouble());
    const QString dir = args.value(2);
    Access::install(app, {});
    Theme::apply(app);
    QTemporaryDir tmp;
    Library lib(tmp.path());
    lib.load();
    QFile f(QStringLiteral("assets/examples.keyrondo"));
    if (!f.open(QIODevice::ReadOnly)) return 2;
    for (Macro m : Library::importMacros(QJsonDocument::fromJson(f.readAll()).object(), nullptr)) {
        m.folder = QStringLiteral("Examples");
        lib.macros.append(m);
    }
    auto fn = [](const char *kind, const QJsonObject &p) { return Function{QString::fromLatin1(kind), p}; };
    auto &base = lib.profiles[0].layers[0].map;
    base[Keys::fromName(QStringLiteral("CapsLock"))] = fn("multi", {{"tap", QJsonObject{{"kind", "key"}, {"p", QJsonObject{{"keys", "Esc"}}}}}, {"hold", QJsonObject{{"kind", "key"}, {"p", QJsonObject{{"keys", "LCtrl"}}}}}, {"double", QJsonObject{}}, {"ms", 200}});
    base[Keys::fromName(QStringLiteral("XButton1"))] = fn("macro", {{"macro", lib.macros[1].id}, {"mode", "hold"}});
    base[Keys::fromName(QStringLiteral("F1"))] = fn("disable", {});
    base[Keys::fromName(QStringLiteral("Pause"))] = fn("media", {{"key", "MediaPlay"}});
    lib.profiles[0].name = QStringLiteral("Default");
    Engine e(&lib);
    e.setOutput(std::make_unique<Quiet>());
    e.start(false);
    MainWindow w(&lib, &e, false);
    w.setAttribute(Qt::WA_DontShowOnScreen);
    w.resize(1440, 810);
    w.show();
    w.resize(1440, 810);
    QTest::qWait(300);
    Film film;
    film.w = &w;
    const QPixmap icon(QStringLiteral("assets/keyrondo.png"));
    auto *tabs = w.findChild<QTabBar *>(QStringLiteral("pageTabs"));
    const auto tab = [&](const char *name) {
        for (int i = 0; i < tabs->count(); ++i)
            if (tabs->isTabVisible(i) && tabs->tabText(i) == QLatin1String(name)) return QPointF(tabs->mapTo(&w, tabs->tabRect(i).center()));
        return QPointF(300, 30);
    };
    const auto goTab = [&](const char *name) {
        film.go(tab(name), 0.6);
        film.click();
    };
    const auto button = [&](QWidget *in, const char *text) -> QWidget * {
        for (auto *b : in->findChildren<QPushButton *>())
            if (b->isVisible() && b->text() == QString::fromUtf8(text)) return b;
        return nullptr;
    };
    const auto row = [&](MacroPage *p, int i) { return QPointF(p->list()->viewport()->mapTo(&w, p->list()->visualRect(p->list()->model()->index(i, 0)).center())) - QPointF(150, 0); };

    MacroPage *mp = w.macros();
    const auto macro = [&](const char *n) { return lib.macroByName(QString::fromLatin1(n)); };
    mp->open(macro("Key combo")->id);
    // controllers, ready before they're shown
    {
        Devices::Seen s;
        s.d.kind = Device::Pad;
        s.d.id = QStringLiteral("pad:054C:0CE6");
        s.d.unit = s.d.id + QStringLiteral("@14");
        s.d.name = QStringLiteral("PlayStation 5 controller");
        s.handle = 14;
        Devices::Seen k = s;
        k.d.kind = Device::Keyboard;
        k.d.id = QStringLiteral("kb:31E3:1402");
        k.d.unit = k.d.id + QStringLiteral("@11");
        k.d.name = QStringLiteral("Wide keyboard");
        k.handle = 11;
        e.devices().set({k, s});
        w.setPage(5);
        w.devices()->show(2);
        e.pads().feed(14, Pads::Type::Ps5, QByteArray(), 64, Clock::us());
        PadCheck *pc = w.devices()->findChild<PadCheck *>();
        for (auto *c : pc->findChildren<QComboBox *>())
            if (c->accessibleName() == QLatin1String("Shown as"))
                for (int i = 1; i < c->count(); ++i) P3::ready(Pads::typeFromKey(c->itemData(i).toString()));
        for (int i = 0; i < 400 && !pc->view()->ready(); ++i) QTest::qWait(20);
        w.setPage(0);
    }
    film.start(args.value(4), args.value(3));

    // ------------------------------------------------------------------------------------------ the title
    film.card(QStringLiteral("Keyrondo"), QStringLiteral("Macros for games. Automation for everything else."), 3.4, icon, true, false);
    film.at = {900, 520};
    for (int i = 0; i < 14; ++i) film.frame(double(i) / 14);

    // --------------------------------------------------------------------------------------------- gaming
    film.caption("Gaming: record it, then drag it into shape");
    film.go(row(mp, 6), 0.8);
    film.click();
    film.hold(0.5);
    {  // a bar of the timeline
        TimelineView *tv = mp->timeline();
        const auto where = [&](double ms, int lane) { return QPointF(tv->mapTo(&w, QPoint(int((ms - tv->scroll()) * tv->pps()) + 74, 36 + lane * 24))); };
        QPointF a = where(tv->timeOf(6) + 20, 2);
        film.go(a, 0.8);
        QTest::mousePress(w.windowHandle(), Qt::LeftButton, {}, film.at.toPoint());
        for (int i = 0; i < 28; ++i) {
            film.at = a + QPointF(ease(i / 27.0) * 92, 0);
            QTest::mouseMove(w.windowHandle(), film.at.toPoint());
            film.frame();
        }
        QTest::mouseRelease(w.windowHandle(), Qt::LeftButton, {}, film.at.toPoint());
        film.hold(0.6);
    }
    film.caption("Play it once, while a key is held, or a frame at a time");
    film.go(QPointF(30, 768), 0.6);
    film.ring = 0;
    lib.setSetting(QStringLiteral("testDelay"), 0.1);
    if (Macro *m = macro("Key combo")) m->play.mode = PlayMode::Count, m->play.count = 3, m->play.speed = 55, m->play.gapMin = 120;
    e.rebuild();
    mp->play();
    film.hold(3.6);
    goTab("Bindings");
    film.caption("Change what any key does, per program, in layers");
    for (auto *k : w.findChildren<KeyboardView *>()) {
        film.go(film.mid(k, 0.06, 0.52), 0.7);
        film.ring = 0;
        emit k->picked(Keys::fromName(QStringLiteral("CapsLock")));
    }
    film.hold(1.9);
    goTab("Devices");
    film.caption("A live 3D skeleton of the controller in your hands");
    {
        PadCheck *pc = w.devices()->findChild<PadCheck *>();
        Pads::State s;
        e.pads().feed(14, Pads::Type::Ps5, QByteArray(), 64, Clock::us());
        film.hold(0.1);
        for (auto *lw : w.devices()->findChildren<QListWidget *>())
            for (int i = 0; i < lw->count(); ++i)
                if (lw->item(i)->text().startsWith(QLatin1String("PlayStation 5"))) lw->setCurrentRow(i);
        int n = 0;
        film.tick = [&] {
            ++n;
            const double t = n / double(FPS);
            s.lx = 0.95 * std::cos(t * 2.6), s.ly = 0.95 * std::sin(t * 2.6);
            s.rx = 0.7 * std::sin(t * 1.9), s.ry = 0.5 * std::cos(t * 2.7);
            s.lt = float(0.5 - 0.5 * std::cos(t * 2.2)), s.rt = float(0.5 - 0.5 * std::cos(t * 3.1 + 1));
            static const int seq[] = {Pads::A, Pads::B, Pads::Y, Pads::X, Pads::Up, Pads::Right, Pads::RB, Pads::Down, Pads::LB, Pads::Start};
            s.buttons = std::fmod(t, 0.34) < 0.22 ? Pads::bit(seq[int(t / 0.34) % 10]) : 0;
            s.battery = 85;
            e.pads().setState(14, Pads::Type::Ps5, s, Clock::us());
        };
        film.hold(2.4);
        // turned by hand
        const QPointF c = film.mid(pc->view(), 0.5, 0.55);
        film.go(c, 0.5);
        QTest::mousePress(w.windowHandle(), Qt::LeftButton, {}, film.at.toPoint());
        for (int i = 0; i < 66; ++i) {
            const double t = i / 65.0;
            film.at = c + QPointF(170 * std::sin(t * M_PI * 2), -70 * std::sin(t * M_PI));
            QTest::mouseMove(w.windowHandle(), film.at.toPoint());
            film.frame();
        }
        QTest::mouseRelease(w.windowHandle(), Qt::LeftButton, {}, film.at.toPoint());
        for (auto *cb : pc->findChildren<QComboBox *>())
            if (cb->accessibleName() == QLatin1String("Shown as"))
                for (const char *key : {"gamecube", "switchpro", "xboxelite"}) {
                    const int i = cb->findData(QLatin1String(key));
                    if (i < 0) continue;
                    cb->setCurrentIndex(i);
                    emit cb->activated(i);
                    film.hold(0.9);
                }
        film.tick = nullptr;
    }

    // ----------------------------------------------------------------------------------------- automation
    {
        for (const char *id : {"supplier", "portal", "invoices", "monthly"}) {
            Macro m = recipe(id, QDir::toNativeSeparators(dir));
            for (int i = 0; i < m.actions.size(); ++i)
                if (QLatin1String(id) == QLatin1String("supplier") && (m.actions[i].type == QLatin1String("pdf.text") || m.actions[i].type == QLatin1String("xl.write") || m.actions[i].type == QLatin1String("fs.find"))) m.actions.insert(i++, makeAction(QStringLiteral("delay"), {{"ms", 420}}));  // slow enough to be seen
            lib.macros.append(m);
        }
        lib.touch();
        w.flows()->openFirst();
    }
    film.caption("And the other side: Automation");
    film.tap(button(&w, "Automation"), 0.9);
    film.hold(0.7);
    goTab("Recipes");
    film.caption(qPrintable(QStringLiteral("%1 finished flows across Excel, Word, Outlook, the web, PDFs and scripts").arg(recipes().size())));
    for (auto *a : w.recipePage()->findChildren<QScrollArea *>())
        if (a->verticalScrollBar()->maximum() > 400) {
            film.go(film.mid(a, 0.5, 0.5), 0.5);
            for (int i = 0; i < 66; ++i) {
                a->verticalScrollBar()->setValue(int(ease(i / 65.0) * a->verticalScrollBar()->maximum()));
                film.frame();
            }
            film.hold(0.3);
            for (int i = 0; i < 26; ++i) {
                a->verticalScrollBar()->setValue(int((1 - ease(i / 25.0)) * a->verticalScrollBar()->maximum()));
                film.frame();
            }
        }
    for (auto *b : w.recipePage()->findChildren<QPushButton *>())
        if (b->accessibleName() == QLatin1String("Check supplier invoices against orders")) film.tap(b, 0.7);
    film.hold(0.9);
    film.go(film.mid(button(w.recipePage(), "Add it to my flows")), 0.6);
    film.ring = 0;
    for (const Macro &m : std::as_const(lib.macros))
        if (m.name == QLatin1String("Check supplier invoices against orders")) {
            w.setPage(QStringLiteral("flows"));
            w.flows()->open(m.id);
            break;
        }
    film.hold(1.0);
    film.caption("PDFs in, every total checked against its order…");
    film.go(QPointF(30, 768), 0.7);
    film.ring = 0;
    w.flows()->play();
    {
        bool ended = false;
        QObject::connect(&e, &Engine::runEnded, &w, [&](quint64, const QString &, const QString &err, quint32) {
            ended = true;
            if (!err.isEmpty()) qWarning("flow: %s", qPrintable(err));
        }, Qt::QueuedConnection);
        for (int i = 0; i < FPS * 14 && !ended; ++i) film.frame();
        film.hold(0.5);
    }
    film.caption("…and a coloured workbook, invoices and a report come out");
    {
        const QPixmap c(dir + QStringLiteral("/check.png")), inv(dir + QStringLiteral("/invoice.png")), rep(dir + QStringLiteral("/report.png"));
        if (c.isNull() || inv.isNull() || rep.isNull()) qWarning("the results are missing");
        const QPixmap c1 = c.copy(60, 70, 620, 180).scaledToWidth(800, Qt::SmoothTransformation), r1 = rep.copy(0, 30, rep.width(), int(rep.height() * 0.66)).scaledToWidth(800, Qt::SmoothTransformation), i1 = inv.copy(0, 0, int(inv.width() * 0.8), int(inv.height() * 0.62)).scaledToHeight(720, Qt::SmoothTransformation);
        film.results = {{c1, {190, 130}, 0}, {r1, {190, 130.0 + c1.height() + 36}, 0}, {i1, {1030, 130}, 0}};
    }
    film.pointer = false;
    for (int i = 0; i < 112; ++i) {
        for (int k = 0; k < film.results.size(); ++k) film.results[k].in = (i - k * 14) / 18.0;
        film.frame();
    }
    for (int i = 0; i < 12; ++i) {
        for (auto &r : film.results) r.in = 1 - i / 11.0;
        film.frame();
    }
    film.results.clear();
    film.pointer = true;
    // the insert window
    film.caption("More than 250 actions, found by typing");
    {
        auto *pop = w.flows()->findChild<InsertPopup *>();
        pop->setAttribute(Qt::WA_DontShowOnScreen);
        QWidget *ins = button(w.flows(), "Insert");
        film.go(film.mid(ins), 0.7);
        film.ring = 0;
        pop->popup(ins->mapToGlobal(QPoint(0, ins->height() + 4)));
        film.hold(0.6);
        auto *ed = pop->findChild<QLineEdit *>();
        for (const QChar c : QStringLiteral("table")) {
            ed->setText(ed->text() + c);
            film.hold(0.14);
        }
        film.hold(0.9);
        pop->hide();
    }
    film.caption("It looks itself over before it runs");
    for (const Macro &m : std::as_const(lib.macros))
        if (m.name == QLatin1String("Sign in and download a report")) {
            w.flows()->open(m.id);
            break;
        }
    film.hold(0.5);
    w.flows()->inspector()->showMacro();
    film.go(QPointF(w.width() - 150, 140), 0.7);
    film.hold(1.6);
    // scripts
    goTab("Scripts");
    film.caption("AutoHotkey, PowerShell, Python: write, run, keep on, or use in flows");
    w.scriptPage()->add(QStringLiteral("ahk2"), QStringLiteral("Hotkeys"), QStringLiteral("#Requires AutoHotkey v2\n#SingleInstance Force\n\n; Ctrl+Alt+D types today's date\n^!d::SendText(FormatTime(, \"yyyy-MM-dd\"))\n\n; an abbreviation\n::kr::Kind regards\n\n; Ctrl+Alt+Space keeps the window in front on top\n^!Space:: {\n    WinSetAlwaysOnTop(-1, \"A\")\n    ToolTip(\"On top\")\n    SetTimer(() => ToolTip(), -1200)\n}\n"), true);
    w.scriptPage()->add(QStringLiteral("powershell"), QStringLiteral("Drives"), QStringLiteral("Get-CimInstance Win32_LogicalDisk -Filter 'DriveType=3' |\n    Select-Object DeviceID,\n        @{n='SizeGB';e={[math]::Round($_.Size / 1GB)}}\n"));
    const QString py = w.scriptPage()->add(QStringLiteral("python"), QStringLiteral("Orders per region"), QString());
    {
        auto *code = w.scriptPage()->findChild<CodeEdit *>();
        const QString text = QStringLiteral("import csv, collections\n\ntotals = collections.Counter()\nwith open(r'%1\\orders.csv', encoding='utf-8-sig') as f:\n    for row in csv.DictReader(f):\n        totals[row['Region']] += int(row['Qty']) * float(row['Price'])\n\nfor region, total in totals.most_common():\n    Out(f'{region:8}{total:10.2f}')\nGive('best', totals.most_common(1)[0][0])\n").arg(QDir::toNativeSeparators(dir));
        for (int i = 0; i < text.size();) {
            const int n = 5;
            code->setPlainText(text.left(i += n));
            code->moveCursor(QTextCursor::End);
            film.frame();
        }
        film.hold(0.2);
        film.tap(button(w.scriptPage(), "Run"), 0.6);
        film.hold(2.0);
    }
    // runs
    {
        Past p;
        for (const auto &x : {std::tuple{"One report from many workbooks", "done", 8.4, 0}, {"Sign in and download a report", "failed", 21.7, 0}, {"Invoices from a list", "done", 11.2, 0}, {"Tidy up a list", "done", 3.1, 0}, {"Watch prices", "done", 2.6, 0}}) {
            p = Past();
            p.name = QString::fromLatin1(std::get<0>(x));
            p.macroId = p.name;
            p.result = QString::fromLatin1(std::get<1>(x));
            p.seconds = std::get<2>(x);
            p.source = QStringLiteral("on working days at 09:00");
            static int ago = 1;
            p.at = QDateTime::currentDateTime().addSecs(-3700 * ago++);
            p.steps = {{QStringLiteral("Read"), 0.0}, {QStringLiteral("Work out"), p.seconds * 0.35}, {QStringLiteral("Write"), p.seconds * 0.6}};
            if (p.result == QLatin1String("failed")) p.error = QStringLiteral("“text=Download” isn't on the page"), p.failedAt = QStringLiteral("Download: text=Download");
            e.history().add(p);
        }
    }
    goTab("Runs");
    film.caption("Every run on record: how long each step took, and where it failed");
    for (auto *t : w.runsPage()->findChildren<QTreeWidget *>()) {
        film.go(QPointF(t->viewport()->mapTo(&w, QPoint(200, 14))), 0.6);
        film.hold(1.0);
        for (int i = 0; i < t->topLevelItemCount(); ++i)
            if (t->topLevelItem(i)->text(2) == QLatin1String("failed")) {
                film.go(QPointF(t->viewport()->mapTo(&w, t->visualItemRect(t->topLevelItem(i)).center())) - QPointF(120, 0), 0.6);
                film.click();
                break;
            }
    }
    film.hold(1.5);
    // the stop
    film.caption("And whatever runs: hold Esc, and everything stops");
    film.pointer = false;
    {
        double left = 3;
        film.over = [&](QPainter &p) {
            const QString t = left > 0 ? QStringLiteral("Keep holding Esc: everything stops in %1 s").arg(int(std::ceil(left))) : QStringLiteral("Everything stopped");
            QFont fo(QStringLiteral("Segoe UI"));
            fo.setPixelSize(34);
            fo.setWeight(QFont::DemiBold);
            p.setFont(fo);
            const double ww = QFontMetricsF(fo).horizontalAdvance(t) + 90;
            const QRectF r(W / 2.0 - ww / 2, 760, ww, 84);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0x1d, 0x1d, 0x20, 242));
            p.drawRoundedRect(r, 18, 18);
            p.setPen(left > 0 ? QColor(0xf4, 0xf4, 0xf6) : QColor(0xff, 0x7a, 0x3d));
            p.drawText(r, Qt::AlignCenter, t);
        };
        for (int i = 0; i < FPS * 4; ++i) {
            left = 3 - i / double(FPS);
            film.frame();
        }
        film.over = nullptr;
    }
    for (int i = 0; i < 12; ++i) film.frame(1 - i / 11.0);
    film.card(QStringLiteral("Keyrondo"), QStringLiteral("Free and open source, for Windows 10 and 11\ngithub.com/Emmanuel-grams/keyrondo"), 4.0, icon, true, true);
    film.end();
    qInfo("%.1f s", double(film.total + film.frames) / FPS);
    e.stopAll();
    return 0;
}
