// The list of a macro's actions, and the document behind it (with undo).
#pragma once
#include <QAbstractListModel>
#include <QListView>
#include <QStyledItemDelegate>
#include <QUndoStack>

#include "core/frames.h"
#include "core/schema.h"

// The macro being edited. Every change goes through here, so that it can be undone.
class Document : public QObject {
    Q_OBJECT
public:
    explicit Document(Library *lib, QObject *parent = nullptr);
    void open(const QString &id);
    QString id() const { return m_id; }
    Macro *macro() const { return m_lib->macro(m_id); }
    Library *library() const { return m_lib; }
    const Actions &actions() const { return m_actions; }
    QUndoStack *undo() { return &m_undo; }
    Playback play() const { const Macro *m = macro(); return m ? m->play : Playback(); }
    void setFrames(bool on);                     // times in frames, or in ms; what is there is converted
    void refresh() {                             // the frame rate changed
        m_quiet = true;
        emit changed({});
        m_quiet = false;
    }
    bool quiet() const { return m_quiet; }       // what changes is how it's shown: nobody chose an action

    // Replaces the actions. mergeId ≥ 0: quick changes of one kind become one undo step.
    void apply(const QString &what, const Actions &a, const QSet<quint32> &select = {}, int mergeId = -1);
    int rowOf(quint32 uid) const;

    // ---- edits that keep blocks whole
    void insert(int row, const Actions &a, const QString &what);
    void remove(QVector<int> rows);
    bool move(QVector<int> rows, int to);        // false: that would break a block
    void wrap(QVector<int> rows, const QString &type);
    void toggle(QVector<int> rows);
    void setParams(int row, const QJsonObject &p);
    static QVector<int> whole(const Actions &a, QVector<int> rows);  // with what blocks need: their Else and End
    static Actions withEnd(const QString &type);

signals:
    void changed(const QSet<quint32> &select);   // the actions, or another macro was opened
    void opened();
    void unitChanged();

private:
    friend class SetActions;
    void set(const Actions &a, const QSet<quint32> &select, const Playback *unit = nullptr);
    Library *m_lib;
    QString m_id;
    Actions m_actions;
    QUndoStack m_undo;
    bool m_quiet = false;
};

class ActionModel : public QAbstractListModel {
    Q_OBJECT
public:
    explicit ActionModel(Document *d);
    int rowCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : int(m_d->actions().size()); }
    QVariant data(const QModelIndex &i, int role) const override;
    Qt::ItemFlags flags(const QModelIndex &i) const override;
    void reload();
    int depth(int row) const { return m_depth.value(row); }
    QString error() const { return m_error; }
    int errorRow() const { return m_errorRow; }
    int frameOf(int row) const { return m_inFrames ? int(m_times.value(row)) + 1 : 0; }  // 0: not timed in frames

private:
    Document *m_d;
    QVector<int> m_depth;
    QVector<double> m_times;
    bool m_inFrames = false;
    QString m_error;
    int m_errorRow = -1;
};

class ActionList : public QListView {
    Q_OBJECT
public:
    explicit ActionList(Document *d, QWidget *parent = nullptr);
    QVector<int> rows() const;                   // selected, in order
    void select(const QSet<quint32> &uids);
    void setRunning(quint32 uid);
    void setFailed(quint32 uid, const QString &why);
    quint32 running() const { return m_running; }
    quint32 failed() const { return m_failed; }
    int insertRow() const;                       // where a new action would go
    ActionModel *model() const { return m_model; }
    Document *doc() const { return m_d; }
    void setEmptyText(const QString &none, const QString &empty) { m_none = none, m_nothing = empty; }
    void setNumbers(bool on) {
        if (m_numbers != on) m_numbers = on, viewport()->update();
    }
    void copy();
    void cut();
    void paste();

signals:
    void selectionMade();
    void message(const QString &text);
    void editRequested();
    void contextMenu(const QPoint &global);
    void insertRequested();

protected:
    void selectionChanged(const QItemSelection &a, const QItemSelection &b) override;
    void startDrag(Qt::DropActions a) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dragMoveEvent(QDragMoveEvent *e) override;
    void dragLeaveEvent(QDragLeaveEvent *e) override;
    void dropEvent(QDropEvent *e) override;
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    int dropRow(const QPoint &p) const;
    QString m_none = QStringLiteral("Choose a macro on the left, or make a new one."), m_nothing = QStringLiteral("Nothing in here yet.\n\nPress Record and do it once, or add actions with Insert.");
    Document *m_d;
    ActionModel *m_model;
    quint32 m_running = 0, m_failed = 0;
    QString m_failure;
    int m_drop = -1;
    bool m_numbers = true;
    friend class ActionDelegate;
};
