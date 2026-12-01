// What flows ask and show: forms, files, tables, progress. And looking at tables anywhere.
#pragma once
#include <QDialog>
#include <QJsonObject>
#include <QLabel>
#include <QProgressBar>
#include <QTableWidget>
#include <functional>
#include <memory>

#include "auto/table.h"
#include "engine/engine.h"
#include "ui/popups.h"

// A table that can be searched, sorted and copied.
class TableView : public QWidget {
    Q_OBJECT
public:
    explicit TableView(QWidget *parent = nullptr);
    void set(const Table &t);
    const Table &table() const { return m_t; }
    QList<int> chosen() const;                    // rows of the table
    void setMany(bool on);
    QTableWidget *widget() const { return m_w; }

signals:
    void picked();

private:
    void filter();
    void copy();
    Table m_t;
    QTableWidget *m_w;
    QLineEdit *m_find;
    QLabel *m_count;
};

class TableDialog : public QDialog {
    Q_OBJECT
public:
    TableDialog(const QString &title, const Table &t, QWidget *parent = nullptr);
};

// "Name: kind = suggestion", one field per line.
class AskForm : public QWidget {
    Q_OBJECT
public:
    explicit AskForm(const QString &fields, QWidget *parent = nullptr);
    QVariantMap values() const;
    QString missing() const;                      // the first field marked with * that is empty
    int fields() const { return int(m_get.size()); }

private:
    struct One {
        QString name;
        bool must;
        std::function<QVariant()> get;
    };
    QVector<One> m_get;
};

// True: it dealt with it.
bool answerMore(const std::shared_ptr<AskRequest> &r, QWidget *parent);

class ProgressBox : public FloatFrame {
    Q_OBJECT
public:
    explicit ProgressBox(Engine *e);
    void say(const QJsonObject &r);

private:
    Engine *m_e;
    quint64 m_run = 0;
    QLabel *m_title, *m_text;
    QProgressBar *m_bar;
    QTimer m_timer;
};
