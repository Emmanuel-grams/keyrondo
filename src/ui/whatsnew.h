// "What's new": once after an update (never on the first start), and from Help whenever it's wanted.
#pragma once
#include <QDialog>

class QSettings;

class WhatsNew : public QDialog {
public:
    // since: the version used before; the changes of every version after it are shown. "": those of this one.
    explicit WhatsNew(const QString &since, QWidget *parent = nullptr);
    // The version used before, when this one is new to someone who used an older one; else "".
    // It's taken note of then: it isn't shown again by itself.
    static QString due(QSettings &s);
    static int compare(const QString &a, const QString &b);  // of two versions: <0, 0, >0
};
