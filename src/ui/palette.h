// Find anything (Ctrl+Shift+P, F1): one field for every command, page, tool, macro, flow and ready-made one.
#pragma once
#include <QIcon>
#include <QVector>
#include <functional>

#include "ui/popups.h"

class QLabel;
class QLineEdit;
class QListView;
class PaletteModel;

struct PaletteItem {
    QIcon icon;
    QString title, detail, keys;     // keys: as key caps at the right, "Ctrl+Shift+R"
    std::function<void()> act;
    int boost = 0;                   // comes first among those that fit as well
    QString id;                      // for "recently used": title and detail when empty
};

// How well `query` fits `text`: 0 not at all. The letters in order; at the start of words, together and early count more.
int fuzzyScore(const QString &query, const QString &text, QVector<int> *hits = nullptr);

class CommandPalette : public FloatFrame {
    Q_OBJECT
public:
    using Source = std::function<QVector<PaletteItem>()>;
    CommandPalette(QWidget *window, const Source &source);
    void open(const QString &initial = {});
    // what it shows now, for tests
    int shownCount() const;
    QString titleAt(int row) const;
    QString detailAt(int row) const;
    QLineEdit *field() const { return m_field; }
    void setRecent(const QStringList &ids) { m_recent = ids; }
    QStringList recent() const { return m_recent; }
    void accept();

signals:
    void used(const QString &id);    // so that it comes first the next time

protected:
    bool eventFilter(QObject *o, QEvent *e) override;
    void hideEvent(QHideEvent *e) override;

private:
    void refresh();
    Source m_source;
    QVector<PaletteItem> m_all;
    QLineEdit *m_field;
    QListView *m_list;
    QLabel *m_none, *m_hint;
    PaletteModel *m_model;
    QStringList m_recent;
};
