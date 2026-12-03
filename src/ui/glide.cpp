#include "ui/glide.h"

#include <QGuiApplication>
#include <QPainter>
#include <QScreen>

#include "engine/clock.h"
#include "engine/output.h"
#include "ui/motion.h"
#include "ui/theme.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

GlideOverlay::GlideOverlay(QWidget *parent) : QWidget(parent, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool | Qt::WindowTransparentForInput) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAccessibleName(QStringLiteral("One-button pointer"));
    connect(&m_timer, &QTimer::timeout, this, [this] {
        const qint64 now = Clock::us();
        const double d = m_speed * (now - m_last) / 1e6;
        m_last = now;
        if (m_stage == 1) m_x = std::fmod(m_x + d, double(width()));
        else if (m_stage == 2) m_y = std::fmod(m_y + d, double(height()));
        update();
    });
}

void GlideOverlay::step(double speed) {
    m_speed = speed;
    if (m_stage == 0) {
        setGeometry(QGuiApplication::primaryScreen()->geometry());
        m_x = m_y = 0;
        m_stage = 1;
        m_last = Clock::us();
        show();
        Motion::everyFrame(m_timer, this);
        m_timer.start();
        return;
    }
    if (m_stage == 1) {
        m_stage = 2;
        return;
    }
    // where they cross, in physical pixels of the primary screen
    const double r = QGuiApplication::primaryScreen()->devicePixelRatio();
    cancel();
    SetCursorPos(int((geometry().x() + m_x) * r), int((geometry().y() + m_y) * r));
    WinOutput out;
    out.button(Keys::mouse(Keys::LButton), true);
    out.button(Keys::mouse(Keys::LButton), false);
}

void GlideOverlay::cancel() {
    m_timer.stop();
    m_stage = 0;
    hide();
}

void GlideOverlay::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setPen(QPen(Theme::ACCENT, 3));
    p.drawLine(QPointF(m_x, 0), QPointF(m_x, height()));
    if (m_stage == 2) p.drawLine(QPointF(0, m_y), QPointF(width(), m_y));
}
