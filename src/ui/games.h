// The blocked games: while one of them runs, macros are off.
#pragma once
#include <QDialog>
#include <QLabel>
#include <QTreeWidget>

#include "core/model.h"
#include "ui/forms.h"

class QCheckBox;

class GamesDialog : public QDialog {
    Q_OBJECT
public:
    GamesDialog(FormContext *c, QWidget *parent);
    // A program file → what to put on the list: itself, and the real game when it's only a launcher.
    static QVector<Game> fromFile(const QString &path);
    bool add(const Game &g);             // false: it's on the list already
    int addFiles(const QStringList &files);

protected:
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;

private:
    void fill(const QVector<Game> &g);
    void store();
    void state();
    FormContext *m_c;
    QCheckBox *m_on, *m_quit;
    QTreeWidget *m_list;
    QLabel *m_state, *m_note;
    QPushButton *m_remove;
    bool m_busy = false;
};
