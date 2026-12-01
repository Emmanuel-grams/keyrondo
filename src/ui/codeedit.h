// An editor for scripts: line numbers, colours, indenting.
#pragma once
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSyntaxHighlighter>

class CodeColors : public QSyntaxHighlighter {
public:
    explicit CodeColors(QTextDocument *d) : QSyntaxHighlighter(d) {}
    void setLang(const QString &lang);

protected:
    void highlightBlock(const QString &text) override;

private:
    struct Rule {
        QRegularExpression re;
        QTextCharFormat f;
    };
    QVector<Rule> m_rules;
    QRegularExpression m_open, m_close;   // comments over several lines
    QTextCharFormat m_dim;
};

class CodeEdit : public QPlainTextEdit {
    Q_OBJECT
public:
    explicit CodeEdit(QWidget *parent = nullptr);
    void setLang(const QString &lang);
    void mark(int line);                  // an error; 0: none
    int gutter() const;
    void paintGutter(QPaintEvent *e);

protected:
    void resizeEvent(QResizeEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    void comment();
    QWidget *m_gutter;
    CodeColors *m_colors;
    QString m_lang;
    int m_marked = 0;
};
