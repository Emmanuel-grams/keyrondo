#include "ui/codeedit.h"

#include <QPainter>
#include <QTextBlock>

#include "ui/theme.h"

namespace {
class Gutter : public QWidget {
public:
    explicit Gutter(CodeEdit *e) : QWidget(e), m_e(e) {}
    QSize sizeHint() const override { return {m_e->gutter(), 0}; }

protected:
    void paintEvent(QPaintEvent *e) override { m_e->paintGutter(e); }

private:
    CodeEdit *m_e;
};
}  // namespace

void CodeColors::setLang(const QString &lang) {
    m_rules.clear();
    m_open = m_close = QRegularExpression();
    QTextCharFormat key, text, num, com, fn, var, hot;
    key.setForeground(Theme::tone(0xb3, 0x94, 0xff));
    text.setForeground(Theme::tone(0x8f, 0xc9, 0x7a));
    num.setForeground(Theme::tone(0xe6, 0xb8, 0x55));
    com.setForeground(Theme::TEXT_DIM);
    com.setFontItalic(true);
    fn.setForeground(Theme::tone(0x7d, 0xb4, 0xff));
    var.setForeground(Theme::tone(0x46, 0xc2, 0xb0));
    hot.setForeground(Theme::ACCENT);
    hot.setFontWeight(QFont::DemiBold);
    m_dim = com;
    const auto rule = [&](const char *re, const QTextCharFormat &f, bool anyCase = true) { m_rules.append({QRegularExpression(QString::fromUtf8(re), anyCase ? QRegularExpression::CaseInsensitiveOption : QRegularExpression::NoPatternOption), f}); };
    rule("\\b\\d+(\\.\\d+)?\\b|\\b0x[0-9a-f]+\\b", num);
    rule("\\b[A-Za-z_]\\w*(?=\\s*\\()", fn);
    const bool ahk = lang == QLatin1String("ahk2") || lang == QLatin1String("ahk1"), ps = lang == QLatin1String("powershell") || lang == QLatin1String("pwsh");
    if (ahk) {
        rule("\\b(if|else|loop|while|for|in|return|break|continue|try|catch|finally|throw|switch|case|default|global|static|local|class|extends|new|and|or|not|until|goto)\\b", key);
        rule("^\\s*#\\w+", key);
        rule("\\bA_\\w+\\b|%\\w+%", var);
        rule("^[^\\s:\"]+(\\s&\\s[^\\s:]+)?::|^:[^:]*:[^:]+::", hot);
    } else if (ps) {
        rule("\\b(if|elseif|else|foreach|for|while|do|until|switch|function|param|return|break|continue|try|catch|finally|throw|begin|process|end|in|class|enum)\\b", key);
        rule("\\b[A-Z][a-z]+-[A-Z]\\w+\\b", fn, false);
        rule("\\$[\\w:]+|\\$\\{[^}]+\\}", var);
        rule("(?<=\\s)-[a-z]+\\b", hot);
    } else if (lang == QLatin1String("python")) {
        rule("\\b(and|as|assert|async|await|break|class|continue|def|del|elif|else|except|finally|for|from|global|if|import|in|is|lambda|nonlocal|not|or|pass|raise|return|try|while|with|yield|None|True|False|match|case)\\b", key, false);
        rule("^\\s*@\\w+", var);
    } else if (lang == QLatin1String("batch")) {
        rule("\\b(echo|set|if|else|for|in|do|goto|call|exit|rem|not|exist|errorlevel|equ|neq|lss|gtr|setlocal|endlocal|start|copy|move|del|mkdir|rmdir|cd|pause)\\b", key);
        rule("%[^%\\s]+%|%%\\w|![^!\\s]+!", var);
        rule("^\\s*:\\w+", hot);
    } else if (lang == QLatin1String("vbs")) rule("\\b(dim|set|if|then|else|elseif|end|for|each|next|in|to|step|while|wend|do|loop|until|function|sub|call|exit|on|error|resume|goto|select|case|with|new|nothing|true|false|and|or|not|const|redim|preserve)\\b", key);
    else rule("\\b(var|let|const|if|else|for|of|in|while|do|return|break|continue|function|class|extends|new|try|catch|finally|throw|switch|case|default|import|from|export|async|await|this|null|undefined|true|false|typeof)\\b", key, false);
    // texts, and then comments
    if (lang == QLatin1String("batch")) {
        rule("\"[^\"]*\"", text);
        rule("^\\s*(rem\\b|::).*", com);
    } else if (ahk) {
        rule("\"(?:[^\"`]|`.|\"\")*\"", text);
        if (lang == QLatin1String("ahk2")) rule("'(?:[^'`]|`.)*'", text);
        rule("(^|\\s);.*$", com);
        m_open = QRegularExpression(QStringLiteral("^\\s*/\\*"));
        m_close = QRegularExpression(QStringLiteral("\\*/\\s*$"));
    } else if (ps) {
        rule("\"(?:[^\"`]|`.)*\"|'[^']*'", text);
        rule("#.*$", com);
        m_open = QRegularExpression(QStringLiteral("<#"));
        m_close = QRegularExpression(QStringLiteral("#>"));
    } else if (lang == QLatin1String("python")) {
        rule("f?r?\"(?:[^\"\\\\]|\\\\.)*\"|f?r?'(?:[^'\\\\]|\\\\.)*'", text);
        rule("#.*$", com);
    } else if (lang == QLatin1String("vbs")) {
        rule("\"(?:[^\"]|\"\")*\"", text);
        rule("'.*$", com);
    } else {
        rule("\"(?:[^\"\\\\]|\\\\.)*\"|'(?:[^'\\\\]|\\\\.)*'|`(?:[^`\\\\]|\\\\.)*`", text);
        rule("//.*$", com);
        m_open = QRegularExpression(QStringLiteral("/\\*"));
        m_close = QRegularExpression(QStringLiteral("\\*/"));
    }
    rehighlight();
}

void CodeColors::highlightBlock(const QString &t) {
    for (const Rule &r : std::as_const(m_rules)) {
        auto it = r.re.globalMatch(t);
        while (it.hasNext()) {
            const auto m = it.next();
            setFormat(int(m.capturedStart()), int(m.capturedLength()), r.f);
        }
    }
    setCurrentBlockState(0);
    if (m_open.pattern().isEmpty()) return;
    qsizetype from = previousBlockState() == 1 ? 0 : m_open.match(t).capturedStart();
    bool inside = previousBlockState() == 1;
    while (from >= 0) {
        const auto c = m_close.match(t, inside ? from : qMin(t.size(), from + 2));
        const qsizetype end = c.hasMatch() ? c.capturedEnd() : t.size();
        setFormat(int(from), int(end - from), m_dim);
        if (!c.hasMatch()) {
            setCurrentBlockState(1);
            return;
        }
        inside = false;
        from = m_open.match(t, end).capturedStart();
    }
}

CodeEdit::CodeEdit(QWidget *parent) : QPlainTextEdit(parent) {
    const QFont mono = Theme::code(13);
    setFont(mono);
    setLineWrapMode(NoWrap);
    setTabStopDistance(QFontMetricsF(mono).horizontalAdvance(QStringLiteral("0000")));  // EG Tessel's space is narrow: four figures
    m_gutter = new Gutter(this);
    m_colors = new CodeColors(document());
    const auto width = [this] { setViewportMargins(gutter(), 0, 0, 0); };
    connect(this, &QPlainTextEdit::blockCountChanged, this, width);
    connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect &r, int dy) {
        if (dy) m_gutter->scroll(0, dy);
        else m_gutter->update(0, r.y(), m_gutter->width(), r.height());
    });
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] { m_gutter->update(); });
    connect(this, &QPlainTextEdit::textChanged, this, [this] { mark(0); });
    width();
}

void CodeEdit::setLang(const QString &l) {
    if (l == m_lang) return;
    m_lang = l;
    const QSignalBlocker b(this);
    m_colors->setLang(l);
}

void CodeEdit::mark(int line) {
    if (line == m_marked) return;
    m_marked = line;
    m_gutter->update();
    if (line <= 0) return;
    const QTextBlock b = document()->findBlockByNumber(line - 1);
    if (b.isValid()) setTextCursor(QTextCursor(b));
    centerCursor();
}

int CodeEdit::gutter() const {
    const int digits = qMax(2, int(QString::number(blockCount()).size()));
    return 14 + fontMetrics().horizontalAdvance(QString(digits, QLatin1Char('0')));
}

void CodeEdit::resizeEvent(QResizeEvent *e) {
    QPlainTextEdit::resizeEvent(e);
    const QRect r = contentsRect();
    m_gutter->setGeometry(r.left(), r.top(), gutter(), r.height());
}

void CodeEdit::paintGutter(QPaintEvent *e) {
    QPainter p(m_gutter);
    p.fillRect(e->rect(), Theme::PANEL);
    p.setFont(font());
    for (QTextBlock b = firstVisibleBlock(); b.isValid(); b = b.next()) {
        const QRectF r = blockBoundingGeometry(b).translated(contentOffset());
        if (r.top() > e->rect().bottom()) break;
        if (!b.isVisible()) continue;
        const int n = b.blockNumber() + 1;
        if (n == m_marked) p.fillRect(QRectF(0, r.top(), m_gutter->width(), r.height()), Theme::ERROR_);
        p.setPen(n == m_marked ? Theme::BG : b == textCursor().block() ? Theme::TEXT : Theme::TEXT_DIM);
        p.drawText(QRectF(0, r.top(), m_gutter->width() - 7, r.height()), Qt::AlignRight | Qt::AlignTop, QString::number(n));
    }
}

void CodeEdit::comment() {
    const QString c = m_lang == QLatin1String("python") || m_lang == QLatin1String("powershell") || m_lang == QLatin1String("pwsh") ? QStringLiteral("# ") : m_lang.startsWith(QLatin1String("ahk")) ? QStringLiteral("; ") : m_lang == QLatin1String("batch") ? QStringLiteral("rem ") : m_lang == QLatin1String("vbs") ? QStringLiteral("' ") : QStringLiteral("// ");
    QTextCursor t = textCursor();
    const int a = document()->findBlock(t.selectionStart()).blockNumber(), b = document()->findBlock(qMax(t.selectionStart(), t.selectionEnd() - (t.hasSelection() ? 1 : 0))).blockNumber();
    bool all = true;
    for (int i = a; i <= b; ++i) {
        const QString s = document()->findBlockByNumber(i).text().trimmed();
        all &= s.isEmpty() || s.startsWith(c.trimmed());
    }
    t.beginEditBlock();
    for (int i = a; i <= b; ++i) {
        const QTextBlock bl = document()->findBlockByNumber(i);
        QTextCursor x(bl);
        if (all) {
            const qsizetype at = bl.text().indexOf(c.trimmed());
            if (at < 0) continue;
            x.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, int(at));
            x.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, int(bl.text().mid(at).startsWith(c) ? c.size() : c.trimmed().size()));
            x.removeSelectedText();
        } else if (!bl.text().trimmed().isEmpty()) x.insertText(c);
    }
    t.endEditBlock();
}

void CodeEdit::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Slash && e->modifiers() == Qt::ControlModifier) return comment();
    QTextCursor c = textCursor();
    if (e->key() == Qt::Key_Tab || e->key() == Qt::Key_Backtab) {
        const bool out = e->key() == Qt::Key_Backtab;
        if (!c.hasSelection() && !out) {
            c.insertText(QStringLiteral("    "));
            return;
        }
        const int a = document()->findBlock(c.selectionStart()).blockNumber(), b = document()->findBlock(qMax(c.selectionStart(), c.selectionEnd() - (c.hasSelection() ? 1 : 0))).blockNumber();
        c.beginEditBlock();
        for (int i = a; i <= b; ++i) {
            QTextCursor x(document()->findBlockByNumber(i));
            if (!out) x.insertText(QStringLiteral("    "));
            else
                for (int k = 0; k < 4 && !x.block().text().isEmpty() && x.block().text()[0].isSpace(); ++k) x.deleteChar();
        }
        c.endEditBlock();
        return;
    }
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {  // as far in as the line before
        const QString line = c.block().text().left(c.positionInBlock());
        QString in;
        for (const QChar ch : line) {
            if (!ch.isSpace()) break;
            in += ch;
        }
        const QString t = line.trimmed();
        if (t.endsWith(QLatin1Char('{')) || (m_lang == QLatin1String("python") && t.endsWith(QLatin1Char(':')))) in += QStringLiteral("    ");
        c.insertText(QLatin1Char('\n') + in);
        ensureCursorVisible();
        return;
    }
    QPlainTextEdit::keyPressEvent(e);
}
