// Small shared parts of the EG look: a message that goes away by itself, what an empty area says instead of nothing.
#pragma once
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QWidget>
#include <functional>

class QAbstractItemView;
class QVariantAnimation;

// A short message at the bottom centre of the window that goes away by itself; pointing at it keeps it.
class Toast : public QWidget {
    Q_OBJECT
public:
    explicit Toast(QWidget *parent);
    // kind: "info", "check", "warning", "error"
    void say(const QString &text, const QString &kind = QStringLiteral("info"), const QString &action = {}, const std::function<void()> &f = {});
    QString text() const { return m_text->text(); }

protected:
    void paintEvent(QPaintEvent *) override;
    bool eventFilter(QObject *o, QEvent *e) override;
    void enterEvent(QEnterEvent *) override { m_timer.stop(); }
    void leaveEvent(QEvent *) override {
        if (isVisible() && m_shown > .5) m_timer.start();
    }
    void mousePressEvent(QMouseEvent *) override;

private:
    void place();
    void fade(bool in);
    QLabel *m_icon, *m_text;
    QPushButton *m_action;
    std::function<void()> m_f;
    QTimer m_timer;
    QVariantAnimation *m_anim;
    double m_shown = 0;
};

// What an empty area says: a large dim picture, a few words, maybe one button.
class EmptyState : public QWidget {
    Q_OBJECT
public:
    EmptyState(const QString &icon, const QString &title, const QString &text, const QString &button = {}, QWidget *parent = nullptr);
    void setText(const QString &title, const QString &text);
    QPushButton *button() const { return m_button; }
signals:
    void clicked();

private:
    QLabel *m_title, *m_text;
    QPushButton *m_button = nullptr;
};

// An empty list says so, in the middle of where its rows would be.
void emptyHint(QAbstractItemView *view, const QString &text);

// The heading of a side panel: its name, how many there are (when `count` is given), and at the right what adds to it.
QWidget *sideHeading(const QString &title, QLabel **count, const QList<QWidget *> &actions);
// The "New" button of such a heading: a plus and one word; what it makes is in its name and its tip.
QPushButton *newButton(const QString &name, const QString &tip);
