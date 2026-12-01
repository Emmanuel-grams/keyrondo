#include "ui/framehud.h"

#include <QGuiApplication>
#include <QHBoxLayout>
#include <QScreen>

#include "core/frames.h"
#include "engine/winutil.h"
#include "ui/theme.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

FrameHud::FrameHud(Engine *e) : FloatFrame(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput), m_e(e) {
    setObjectName(QStringLiteral("osd"));
    setAttribute(Qt::WA_StyledBackground);
    setProperty("stay", true);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(12, 6, 12, 6);
    m_label = new QLabel;
    m_label->setTextFormat(Qt::RichText);
    l->addWidget(m_label);
    m_timer.setInterval(120);
    connect(&m_timer, &QTimer::timeout, this, &FrameHud::tick);
    connect(e->library(), &Library::changed, this, &FrameHud::settings);
    connect(e, &Engine::runStarted, this, [this] {
        if (m_mode != QLatin1String("off")) m_timer.start();
    }, Qt::QueuedConnection);
    settings();
}

FrameHud::~FrameHud() {
    if (m_holding) m_e->frames().release();
}

void FrameHud::settings() {
    Library *lib = m_e->library();
    const QString size = lib->setting(QStringLiteral("hudSize")).toString(), face = lib->setting(QStringLiteral("hudFace")).toString(), where = lib->setting(QStringLiteral("hudPos")).toString();
    const int opacity = lib->setting(QStringLiteral("hudOpacity"), 94).toInt();
    m_off = lib->setting(QStringLiteral("hudOff")).toStringList();
    const QString look = size + QLatin1Char('|') + face + QLatin1Char('|') + where + QLatin1Char('|') + QString::number(opacity) + m_off.join(QLatin1Char(','));
    if (look != m_look) {
        m_look = look;
        setFace(face, opacity);
        m_label->setStyleSheet(QStringLiteral("color: %1; font-size: %2px;").arg(ink().name()).arg(size == QLatin1String("small") ? 11 : size == QLatin1String("large") ? 22 : 15));
        m_said.clear();
        if (isVisible()) hide();  // the next look at it puts it where it belongs
    }
    const QString mode = lib->setting(QStringLiteral("liveHud"), QStringLiteral("macro")).toString();
    if (mode == m_mode) return;
    m_mode = mode;
    const bool hold = mode == QLatin1String("always");
    if (hold != m_holding) {
        m_holding = hold;
        hold ? m_e->frames().acquire() : m_e->frames().release();
    }
    if (hold) m_timer.start();
    if (mode == QLatin1String("off")) {
        m_timer.stop();
        hide();
    }
}

QString FrameHud::text(double fps, bool reading, int frame, int missed, int frozen, const QStringList &off, const QColor &ink) {
    // on a face of its own everything is in one colour: the others may not show there
    const bool own = ink.isValid() && ink != Theme::TEXT;
    const QString dim = own ? ink.name() : Theme::TEXT_DIM.name(), loud = own ? ink.name() : Theme::ACCENT.name();
    QString s = QStringLiteral("<span style='color:%1'>%2</span>").arg(own ? ink.name() : reading ? Theme::GOOD.name() : Theme::TEXT_DIM.name(), own && !reading ? QStringLiteral("○") : QStringLiteral("●"));
    if (!off.contains(QLatin1String("fps"))) {
        s += QStringLiteral("&nbsp; <b>%1 fps</b>").arg(fps > 0 ? Frames::rate(std::round(fps)) : QStringLiteral("–"));
        if (!reading) s += QStringLiteral("&nbsp; <span style='color:%1'>as set</span>").arg(dim);
    }
    if (frame > 0 && !off.contains(QLatin1String("frame"))) s += QStringLiteral("&nbsp;&nbsp; frame %1").arg(frame);
    if (missed > 0 && !off.contains(QLatin1String("missed"))) s += QStringLiteral("&nbsp;&nbsp; <span style='color:%1'><b>%2 missed</b></span>").arg(loud).arg(missed);
    if (frozen > 0 && !off.contains(QLatin1String("missed"))) s += QStringLiteral("&nbsp;&nbsp; <span style='color:%1'>stood still %2×</span>").arg(loud).arg(frozen);
    return s;
}

void FrameHud::tick() {
    std::shared_ptr<Run> run;
    for (const RunInfo &i : m_e->runs())
        if (const auto r = m_e->run(i.id); r && r->inFrames() && r->prog->play.fpsLive) run = r;
    const bool reading = m_e->liveFrames() && m_e->liveFrames()->live();
    if (!run && (m_mode != QLatin1String("always") || !reading)) {
        hide();
        if (m_mode != QLatin1String("always") && m_e->runs().isEmpty()) m_timer.stop();
        return;
    }
    const double fps = reading ? 1e6 / qMax(1.0, m_e->liveFrames()->period()) : run ? run->shownFps() : 0;
    const QString t = text(fps, run ? run->onPictures() : reading, run ? run->frame() : 0, run ? run->missed.load() : 0, run ? run->frozen.load() : 0, m_off, ink());
    if (t != m_said) {
        m_said = t;
        m_label->setText(t);
        adjustSize();
        if (isVisible()) place();  // at the right its left side moves
    }
    if (!isVisible()) {
        place();
        show();
        place();
    }
}

void FrameHud::place() {
    // on the monitor with the game, where the least is
    const QRect r = Win::info(Win::active()).rect;
    const QScreen *s = nullptr;
    for (const QScreen *x : QGuiApplication::screens())
        if (x->geometry().contains(QPoint(qRound(r.center().x() / x->devicePixelRatio()), qRound(r.center().y() / x->devicePixelRatio())))) s = x;
    if (!s) s = QGuiApplication::primaryScreen();
    const QString where = m_e->library()->setting(QStringLiteral("hudPos")).toString();
    const QRect g = s->geometry().adjusted(16, 16, -16, -16);
    move(where.endsWith(QLatin1String("right")) ? g.right() - width() : g.left(), where.startsWith(QLatin1String("bottom")) ? g.bottom() - height() : g.top());
    const HWND h = reinterpret_cast<HWND>(winId());
    SetWindowLongPtrW(h, GWL_EXSTYLE, GetWindowLongPtrW(h, GWL_EXSTYLE) | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_NOACTIVATE);
    SetWindowDisplayAffinity(h, WDA_EXCLUDEFROMCAPTURE);  // or it would be part of the pictures that are counted
}
