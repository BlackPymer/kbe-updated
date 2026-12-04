/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "scspanel.h"

#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QTimer>
#include <QVBoxLayout>

namespace {

class ScsHighlighter : public QSyntaxHighlighter
{
public:
    explicit ScsHighlighter(QTextDocument *document)
        : QSyntaxHighlighter(document)
    {
        mKeyword.setForeground(QColor("#6aa6ff"));
        mKeyword.setFontWeight(QFont::DemiBold);

        mEdge.setForeground(QColor("#dc8bff"));
        mEdge.setFontWeight(QFont::DemiBold);

        mString.setForeground(QColor("#d6a45c"));

        mComment.setForeground(QColor("#7d8aa0"));
        mComment.setFontItalic(true);

        mAlias.setForeground(QColor("#8fd18f"));
    }

protected:
    void highlightBlock(const QString &text) override
    {
        // Comments are highlighted first and win over the rest of the line.
        const int lineComment = text.indexOf(QStringLiteral("//"));
        if (lineComment >= 0)
        {
            setFormat(lineComment, text.size() - lineComment, mComment);
            return;
        }

        static const QRegularExpression keyword(
            QStringLiteral("\\bsc_(?:node|link|edge|arc)[A-Za-z0-9_]*"));
        static const QRegularExpression edge(
            QStringLiteral("(?:<=>|<>|<\\|-|-\\|>|</-|-/>|<\\|~|~\\|>|</~|~/>|<-|->|<=|=>|<~|~>|<|>)"));
        static const QRegularExpression alias(
            QStringLiteral("@[A-Za-z_][A-Za-z0-9_.-]*"));
        static const QRegularExpression string(
            QStringLiteral("\\[[^\\]]*\\]"));

        QRegularExpressionMatchIterator it = keyword.globalMatch(text);
        while (it.hasNext())
        {
            const QRegularExpressionMatch match = it.next();
            setFormat(match.capturedStart(), match.capturedLength(), mKeyword);
        }

        it = edge.globalMatch(text);
        while (it.hasNext())
        {
            const QRegularExpressionMatch match = it.next();
            setFormat(match.capturedStart(), match.capturedLength(), mEdge);
        }

        it = alias.globalMatch(text);
        while (it.hasNext())
        {
            const QRegularExpressionMatch match = it.next();
            setFormat(match.capturedStart(), match.capturedLength(), mAlias);
        }

        it = string.globalMatch(text);
        while (it.hasNext())
        {
            const QRegularExpressionMatch match = it.next();
            setFormat(match.capturedStart(), match.capturedLength(), mString);
        }
    }

private:
    QTextCharFormat mKeyword;
    QTextCharFormat mEdge;
    QTextCharFormat mString;
    QTextCharFormat mComment;
    QTextCharFormat mAlias;
};

} // namespace

SCgScsPanel::SCgScsPanel(QWidget *parent)
    : QWidget(parent)
    , mEditor(0)
    , mStatus(0)
    , mTimer(0)
    , mHighlighter(0)
{
    setObjectName(QStringLiteral("ScsPanel"));
    setWindowTitle(tr("SCS code"));

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    QWidget *header = new QWidget(this);
    header->setObjectName(QStringLiteral("scsHeader"));
    QHBoxLayout *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(8, 4, 8, 4);
    headerLayout->setSpacing(8);

    QLabel *title = new QLabel(tr("SCS code"), header);
    title->setObjectName(QStringLiteral("scsTitle"));
    mStatus = new QLabel(tr("generated from the graph"), header);
    mStatus->setObjectName(QStringLiteral("scsStatus"));

    headerLayout->addWidget(title);
    headerLayout->addStretch(1);
    headerLayout->addWidget(mStatus);
    layout->addWidget(header);

    mEditor = new QPlainTextEdit(this);
    mEditor->setObjectName(QStringLiteral("scsEditor"));
    mEditor->setLineWrapMode(QPlainTextEdit::NoWrap);
    mEditor->setTabStopDistance(28);
    mEditor->setPlaceholderText(tr(
        "SCS source of this graph.\n\n"
        "Example:\n"
        "  fruit -> apple;;\n"
        "  apple -> [red apple];;\n\n"
        "Edits are converted back into the graph after a short pause."));

    QFont codeFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    codeFont.setPointSize(10);
    mEditor->setFont(codeFont);
    layout->addWidget(mEditor, 1);

    mHighlighter = new ScsHighlighter(mEditor->document());

    mTimer = new QTimer(this);
    mTimer->setSingleShot(true);
    mTimer->setInterval(300);
    connect(mTimer, &QTimer::timeout, this, [this]() {
        emit textEdited(mEditor->toPlainText());
    });
    connect(mEditor, &QPlainTextEdit::textChanged, this, &SCgScsPanel::onEditorChanged);
}

SCgScsPanel::~SCgScsPanel()
{
}

QString SCgScsPanel::text() const
{
    return mEditor ? mEditor->toPlainText() : QString();
}

void SCgScsPanel::setText(const QString &text)
{
    if (!mEditor || mEditor->toPlainText() == text)
        return;

    mTimer->stop();
    const QSignalBlocker blocker(mEditor);
    mEditor->setPlainText(text);
}

void SCgScsPanel::setError(const QString &error)
{
    if (!mStatus)
        return;
    mStatus->setStyleSheet(QStringLiteral("color: #ff7b72;"));
    mStatus->setText(error);
}

void SCgScsPanel::setStatus(const QString &status)
{
    if (!mStatus)
        return;
    mStatus->setStyleSheet(QString());
    mStatus->setText(status);
}

void SCgScsPanel::onEditorChanged()
{
    if (mTimer)
        mTimer->start();
}
