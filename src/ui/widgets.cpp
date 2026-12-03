#include "ui/widgets.h"

#include <QAbstractItemView>
#include <QEvent>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QPainter>
#include <QVariantAnimation>
#include <QVBoxLayout>

#include "ui/access.h"
#include "ui/motion.h"
#include "ui/theme.h"

// ---------------------------------------------------------------- toast
Toast::Toast(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("toast"));
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(26, 18, 26, 24);
    h->setSpacing(10);
    m_icon = new QLabel;
    m_icon->setFont(Theme::iconFont(16));
    m_text = new QLabel;
    m_text->setWordWrap(true);
    m_text->setMaximumWidth(380);
    m_action = new QPushButton;
    m_action->setObjectName(QStringLiteral("linkButton"));
    m_action->setFocusPolicy(Qt::NoFocus);
    m_action->setCursor(Qt::PointingHandCursor);
    h->addWidget(m_icon);
    h->addWidget(m_text, 1);
    h->addWidget(m_action);
    connect(m_action, &QPushButton::clicked, this, [this] {
        fade(false);
        if (m_f) m_f();
    });
    m_timer.setSingleShot(true);
    m_timer.setInterval(3800);
    connect(&m_timer, &QTimer::timeout, this, [this] { fade(false); });
    m_anim = new QVariantAnimation(this);
    auto *fx = new QGraphicsOpacityEffect(this);
    fx->setOpacity(0);
    setGraphicsEffect(fx);
    connect(m_anim, &QVariantAnimation::valueChanged, this, [this, fx](const QVariant &v) {
        m_shown = v.toDouble();
        fx->setOpacity(m_shown);
        place();
    });
    connect(m_anim, &QVariantAnimation::finished, this, [this] {
        if (m_shown < .01) hide();
    });
    parent->installEventFilter(this);
    hide();
}

void Toast::say(const QString &text, const QString &kind, const QString &action, const std::function<void()> &f) {
    const QColor c = kind == QLatin1String("error") ? Theme::ERROR_ : kind == QLatin1String("warning") ? Theme::WARN : kind == QLatin1String("check") ? Theme::GOOD : Theme::ACCENT_2;
    m_icon->setText(Theme::glyph(kind == QLatin1String("error") ? QStringLiteral("error") : kind == QLatin1String("warning") ? QStringLiteral("warning") : kind == QLatin1String("check") ? QStringLiteral("check") : QStringLiteral("info")));
    m_icon->setStyleSheet(QStringLiteral("color: %1;").arg(c.name()));
    m_text->setText(text);
    m_action->setText(action);
    m_action->setVisible(!action.isEmpty());
    m_f = f;
    m_text->setMaximumWidth(qMax(120, qMin(380, parentWidget()->width() - 140)));
    const QFontMetrics fm(m_text->font());
    m_text->setMinimumWidth(qMin(m_text->maximumWidth(), fm.horizontalAdvance(text) + 6));
    adjustSize();
    raise();
    show();
    fade(true);
    m_timer.start(kind == QLatin1String("error") ? 6000 : 3800);
    Access::announce(this, text);
}

void Toast::mousePressEvent(QMouseEvent *) { fade(false); }

void Toast::fade(bool in) {
    m_anim->stop();
    m_anim->setStartValue(m_shown);
    m_anim->setEndValue(in ? 1.0 : 0.0);
    // up into its place, quickly away
    m_anim->setDuration(Motion::on() ? (in ? Motion::NORMAL : Motion::FAST) : 1);
    m_anim->setEasingCurve(in ? QEasingCurve::OutQuart : QEasingCurve::InQuad);
    m_anim->start();
}

void Toast::place() {
    const QWidget *p = parentWidget();
    move((p->width() - width()) / 2, p->height() - height() - 6 + int((1 - m_shown) * 22));
}

bool Toast::eventFilter(QObject *o, QEvent *e) {
    if (o == parent() && e->type() == QEvent::Resize && isVisible()) place();
    return QWidget::eventFilter(o, e);
}

void Toast::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(12.5, 8.5, -12.5, -14.5);
    p.setPen(Qt::NoPen);
    if (!Theme::high())
        for (int i = 10; i > 0; i -= 2) {  // a soft shadow: widening translucent outlines
            p.setBrush(QColor(0, 0, 0, Theme::light() ? int(60 * .14 * (1 - i / 12.0)) : int(170 * .14 * (1 - i / 12.0))));
            p.drawRoundedRect(r.adjusted(-i, -i + 3, i, i + 3), 10 + i, 10 + i);
        }
    p.setBrush(Theme::PANEL_2);
    p.setPen(QPen(Theme::BORDER, 1));
    const double rad = Theme::R_CARD * Theme::corners();
    p.drawRoundedRect(r, rad, rad);
}

// ---------------------------------------------------------------- empty
EmptyState::EmptyState(const QString &icon, const QString &title, const QString &text, const QString &button, QWidget *parent) : QWidget(parent) {
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(20, 24, 20, 24);
    v->setSpacing(6);
    v->addStretch(2);
    auto *ic = new QLabel(Theme::glyph(icon));
    ic->setObjectName(QStringLiteral("emptyIcon"));
    ic->setFont(Theme::iconFont(32));
    ic->setAlignment(Qt::AlignCenter);
    ic->setAccessibleName(title);
    v->addWidget(ic, 0, Qt::AlignHCenter);
    v->addSpacing(6);
    m_title = new QLabel(title);
    m_title->setObjectName(QStringLiteral("emptyTitle"));
    m_title->setAlignment(Qt::AlignCenter);
    m_title->setWordWrap(true);
    m_text = new QLabel(text);
    m_text->setObjectName(QStringLiteral("emptyText"));
    m_text->setAlignment(Qt::AlignCenter);
    m_text->setWordWrap(true);
    m_text->setMaximumWidth(520);
    v->addWidget(m_title, 0, Qt::AlignHCenter);
    v->addWidget(m_text, 0, Qt::AlignHCenter);
    m_text->setVisible(!text.isEmpty());
    if (!button.isEmpty()) {
        v->addSpacing(10);
        m_button = new QPushButton(button);
        m_button->setProperty("accent", true);
        connect(m_button, &QPushButton::clicked, this, &EmptyState::clicked);
        v->addWidget(m_button, 0, Qt::AlignHCenter);
    }
    v->addStretch(3);
}

void EmptyState::setText(const QString &title, const QString &text) {
    m_title->setText(title);
    m_text->setText(text);
    m_text->setVisible(!text.isEmpty());
}

// ---------------------------------------------------------------- an empty list
namespace {
class Hint : public QObject {
public:
    Hint(QAbstractItemView *v, const QString &text) : QObject(v), m_view(v), m_text(text) { v->viewport()->installEventFilter(this); }
    bool eventFilter(QObject *o, QEvent *e) override {
        if (e->type() != QEvent::Paint || o != m_view->viewport() || !m_view->model() || m_view->model()->rowCount(m_view->rootIndex()) > 0) return false;
        QPainter p(m_view->viewport());
        p.setPen(Theme::TEXT_3);
        p.setFont(Theme::font(Theme::Type::Body));
        const QRect r = m_view->viewport()->rect().adjusted(16, 0, -16, 0);
        p.drawText(QRect(r.x(), r.y() + qMin(48, r.height() / 3), r.width(), r.height()), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, m_text);
        return false;
    }

private:
    QAbstractItemView *m_view;
    QString m_text;
};
}  // namespace

void emptyHint(QAbstractItemView *view, const QString &text) { new Hint(view, text); }

QWidget *sideHeading(const QString &title, QLabel **count, const QList<QWidget *> &actions) {
    auto *w = new QWidget;
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(6, 0, 0, 0);
    h->setSpacing(2);
    auto *t = new QLabel(title);
    Theme::type(t, Theme::Type::Subtitle);
    h->addWidget(t);
    if (count) {
        h->addSpacing(6);
        *count = Theme::dim({});
        h->addWidget(*count, 0, Qt::AlignBottom);
    }
    h->addStretch(1);
    for (QWidget *a : actions) {
        if (qobject_cast<QPushButton *>(a)) h->addSpacing(4);
        h->addWidget(a);
    }
    return w;
}

QPushButton *newButton(const QString &name, const QString &tip) {
    auto *b = new QPushButton(Theme::icon(QStringLiteral("add"), 12), QStringLiteral("New"));
    b->setAccessibleName(name);
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::TabFocus);
    b->setProperty("compact", true);
    return b;
}
