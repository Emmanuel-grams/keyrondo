// Whose work is in Keyrondo.
#pragma once
#include <QDialog>
#include <vector>

struct ModelCredit {
    QString title, author, url, used;  // used: what it's shown for
};
const std::vector<ModelCredit> &modelCredits();

class CreditsDialog : public QDialog {
    Q_OBJECT
public:
    explicit CreditsDialog(QWidget *parent);
};
