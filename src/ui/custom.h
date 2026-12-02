// How Keyrondo looks and what it shows, as someone wants it.
#pragma once
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QToolButton>

#include "ui/forms.h"
#include "ui/theme.h"

namespace Custom {
QStringList allPages();                        // "macros", "bindings", …
QStringList standardPages();                   // the same, in the order they come in
QString pageName(const QString &key);
QString pageIcon(const QString &key);
QString pageSide(const QString &key);          // "game", "auto", "assist", "" for both of the first two
bool onSide(const QString &key, const QString &side);   // shown on this side: its own pages, and what it shares
QStringList pages(const Library *lib);         // those that are shown, in their order
QStringList statusItems();                     // all there are
bool status(const Library *lib, const QString &item);  // shown?
QStringList standardQuick();
QStringList quick(const Library *lib);         // actions with a button of their own above a macro
QStringList quickFlows();                      // … and above a flow
// A new action of this type, and a new macro, as it's wanted.
void apply(const Library *lib, Action *a);
void apply(const Library *lib, Macro *m);
}  // namespace Custom

// What a style looks like, drawn small.
class StylePreview : public QWidget {
    Q_OBJECT
public:
    explicit StylePreview(QWidget *parent = nullptr);
    void set(const Theme::Style &s) { m_s = s, update(); }
    QSize sizeHint() const override { return {520, 190}; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    Theme::Style m_s;
};

// A list that's put in order with two buttons.
class OrderList : public QWidget {
    Q_OBJECT
public:
    OrderList(const QString &name, bool ticks, QWidget *parent = nullptr);
    QListWidget *list() const { return m_list; }
    void add(const QString &key, const QString &text, const QIcon &icon, bool on);
    QStringList keys(bool ticked) const;
    QVBoxLayout *buttons() const { return m_buttons; }

signals:
    void changed();

private:
    void move(int d);
    QListWidget *m_list;
    QVBoxLayout *m_buttons;
    bool m_ticks;
};

class CustomDialog : public QDialog {
    Q_OBJECT
public:
    CustomDialog(FormContext *c, QWidget *parent);
    void choose(const QColor &accent);

private:
    void store();
    void swatches();
    FormContext *m_c;
    Theme::Style m_was, m_now;
    StylePreview *m_preview;
    QVector<QToolButton *> m_swatches;
    QLabel *m_note;
    QPushButton *m_again;
};
