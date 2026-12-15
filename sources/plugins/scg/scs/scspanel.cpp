/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "scspanel.h"

#include <QFontDatabase>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QTimer>
#include <QTextEdit>
#include <QUrl>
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

QString normalizedScsText(const QString &text)
{
    // Blank lines and indentation do not change the graph.  Ignoring them
    // prevents an accidental Enter from re-applying the whole document and
    // re-creating anonymous nodes at their default positions.
    QStringList lines;
    for (QString line : text.split(QLatin1Char('\n')))
    {
        line = line.trimmed();
        if (!line.isEmpty())
            lines.append(line);
    }
    return lines.join(QLatin1Char('\n'));
}

class ScsEditor : public QPlainTextEdit
{
public:
    explicit ScsEditor(QWidget *parent)
        : QPlainTextEdit(parent)
    {
        setMouseTracking(true);
    }

    void setRemoteCursors(const QVector<CollaborationCursor> &cursors)
    {
        mRemoteCursors = cursors;
        viewport()->update();
    }

    int remoteCursorCount() const
    {
        int count = 0;
        for (const CollaborationCursor &cursor : mRemoteCursors)
            if (cursor.inText && cursor.visible && cursor.textPosition >= 0)
                ++count;
        return count;
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QPlainTextEdit::paintEvent(event);
        if (mRemoteCursors.isEmpty())
            return;

        QPainter painter(viewport());
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QRect area = viewport()->rect();
        const int lastPosition = qMax(0, document()->characterCount() - 1);
        const QColor outline = palette().color(QPalette::Window).lightnessF() < 0.5
                ? QColor(255, 255, 255, 210) : QColor(10, 15, 25, 220);

        for (const CollaborationCursor &cursor : mRemoteCursors)
        {
            if (!cursor.inText || !cursor.visible || cursor.textPosition < 0)
                continue;

            QTextCursor textCursor(document());
            textCursor.setPosition(qBound(0, cursor.textPosition, lastPosition));
            QRect caret = cursorRect(textCursor);
            if (caret.height() <= 0)
                caret.setHeight(fontMetrics().height());
            if (!area.intersects(caret.adjusted(-2, -2, 2, 2)))
                continue;

            painter.setPen(QPen(outline, 3.2));
            painter.drawLine(caret.left(), caret.top(),
                             caret.left(), caret.bottom());
            painter.setPen(QPen(cursor.color, 1.8));
            painter.drawLine(caret.left(), caret.top(),
                             caret.left(), caret.bottom());

            QFont font = painter.font();
            font.setPointSizeF(8.5);
            font.setBold(true);
            painter.setFont(font);
            const QFontMetrics metrics(font);
            const QString name = metrics.elidedText(cursor.name, Qt::ElideRight, 180);
            const int width = metrics.horizontalAdvance(name) + 10;
            const int height = metrics.height() + 3;
            QPoint label(caret.left(), caret.bottom() + 1);
            if (label.x() + width > area.right() - 2)
                label.setX(area.right() - width - 2);
            if (label.y() + height > area.bottom() - 2)
                label.setY(caret.top() - height - 1);
            label.setX(qMax(2, label.x()));
            label.setY(qMax(2, label.y()));

            const QRectF badge(label, QSizeF(width, height));
            painter.setPen(QPen(outline, 1.0));
            painter.setBrush(cursor.color);
            painter.drawRoundedRect(badge, 3, 3);
            painter.setPen(collaborationCursorTextColor(cursor.color));
            painter.drawText(badge, Qt::AlignCenter, name);
        }
    }

private:
    QVector<CollaborationCursor> mRemoteCursors;
};

} // namespace

SCgScsPanel::SCgScsPanel(QWidget *parent)
    : QWidget(parent)
    , mEditor(0)
    , mStatus(0)
    , mTimer(0)
    , mHighlighter(0)
    , mCoordinateHighlightActive(false)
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

    mEditor = new ScsEditor(this);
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
        const QString text = mEditor->toPlainText();
        const QString meaningful = normalizedScsText(text);
        if (meaningful == mLastMeaningfulText)
            return;
        mLastMeaningfulText = meaningful;
        emit textEdited(text);
    });
    connect(mEditor, &QPlainTextEdit::textChanged, this, &SCgScsPanel::onEditorChanged);
    connect(mEditor, &QPlainTextEdit::cursorPositionChanged,
            this, &SCgScsPanel::onCursorPositionChanged);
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
    mLastMeaningfulText = normalizedScsText(text);
    mCoordinateTokenText.clear();
    mCoordinateTokens.clear();
    clearCoordinateHighlight(false);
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

void SCgScsPanel::setCollaborationCursors(const QVector<CollaborationCursor> &cursors)
{
    if (ScsEditor *editor = dynamic_cast<ScsEditor*>(mEditor))
        editor->setRemoteCursors(cursors);
}

int SCgScsPanel::remoteCursorCount() const
{
    if (ScsEditor *editor = dynamic_cast<ScsEditor*>(mEditor))
        return editor->remoteCursorCount();
    return 0;
}

QWidget *SCgScsPanel::editorViewport() const
{
    return mEditor ? mEditor->viewport() : 0;
}

int SCgScsPanel::cursorPositionAt(const QPoint &viewportPos) const
{
    return mEditor ? mEditor->cursorForPosition(viewportPos).position() : -1;
}

int SCgScsPanel::currentCursorPosition() const
{
    return mEditor ? mEditor->textCursor().position() : -1;
}

bool SCgScsPanel::editorHasFocus() const
{
    return mEditor && mEditor->hasFocus();
}

void SCgScsPanel::clearCoordinateHighlight(bool notify)
{
    if (!mEditor)
        return;
    mEditor->setExtraSelections(QList<QTextEdit::ExtraSelection>());
    if (mCoordinateHighlightActive && notify)
        emit sceneCoordinateCleared();
    mCoordinateHighlightActive = false;
}

void SCgScsPanel::onCursorPositionChanged()
{
    if (!mEditor)
        return;

    const QTextCursor cursor = mEditor->textCursor();
    const QTextBlock block = cursor.block();
    const QString line = block.text();
    const int column = cursor.positionInBlock();
    const QString marker = QStringLiteral("// kbe-coords ");
    const int markerIndex = line.indexOf(marker);
    const int start = markerIndex >= 0 ? markerIndex + marker.size() : -1;

    QString coordinate;
    if (start >= 0 && column >= start && column <= line.size())
    {
        int segStart = start;
        while (segStart <= line.size())
        {
            int sep = line.indexOf(QLatin1Char(';'), segStart);
            if (sep < 0)
                sep = line.size();
            if (column >= segStart && column <= sep)
            {
                coordinate = line.mid(segStart, sep - segStart).trimmed();
                break;
            }
            if (sep >= line.size())
                break;
            segStart = sep + 1;
        }
    }

    if (coordinate.isEmpty())
    {
        clearCoordinateHighlight(true);
        return;
    }

    const QStringList xy = coordinate.split(QLatin1Char(','));
    bool okX = false, okY = false;
    const double x = xy.size() == 2 ? xy.at(0).trimmed().toDouble(&okX) : 0.0;
    const double y = xy.size() == 2 ? xy.at(1).trimmed().toDouble(&okY) : 0.0;
    if (!okX || !okY)
    {
        clearCoordinateHighlight(true);
        return;
    }

    const QString key = QStringLiteral("%1,%2")
            .arg(QString::number(x, 'g', 12), QString::number(y, 'g', 12));
    const QString text = mEditor->toPlainText();
    if (text != mCoordinateTokenText)
    {
        mCoordinateTokenText = text;
        mCoordinateTokens.clear();
        const QStringList lines = text.split(QLatin1Char('\n'));
        for (const QString &rawLine : lines)
        {
            const QString trimmed = rawLine.trimmed();
            if (!trimmed.startsWith(QLatin1String("// kbe-node ")) &&
                !trimmed.startsWith(QLatin1String("// kbe-contour ")))
                continue;
            const QStringList tokens = trimmed.mid(2).split(
                        QRegularExpression(QStringLiteral("\\s+")),
                        QString::SkipEmptyParts);
            if (tokens.size() < 2)
                continue;
            QString token = tokens.at(1);
            if (tokens.at(0) == QLatin1String("kbe-node"))
                token = QUrl::fromPercentEncoding(token.toUtf8());
            QString xs, ys;
            for (int i = 2; i < tokens.size(); ++i)
            {
                if (tokens.at(i).startsWith(QLatin1String("x=")))
                    xs = tokens.at(i).mid(2);
                else if (tokens.at(i).startsWith(QLatin1String("y=")))
                    ys = tokens.at(i).mid(2);
            }
            if (!xs.isEmpty() && !ys.isEmpty())
                mCoordinateTokens.insert(xs + QLatin1Char(',') + ys, token);
        }
    }

    const QString token = mCoordinateTokens.value(key);
    QList<QTextEdit::ExtraSelection> selections;
    if (!token.isEmpty())
    {
        const QString statement = line.left(markerIndex);
        const auto isWordChar = [](QChar c) {
            return c.isLetterOrNumber() || c == QLatin1Char('_');
        };
        int found = -1;
        int from = 0;
        while (from <= statement.size())
        {
            const int pos = statement.indexOf(token, from);
            if (pos < 0)
                break;
            const bool leftOk = pos == 0 || !isWordChar(statement.at(pos - 1));
            const int after = pos + token.size();
            const bool rightOk = after >= statement.size() || !isWordChar(statement.at(after));
            if (leftOk && rightOk)
            {
                found = pos;
                break;
            }
            from = pos + 1;
        }
        if (found >= 0)
        {
            QTextEdit::ExtraSelection selection;
            selection.cursor = QTextCursor(mEditor->document());
            selection.cursor.setPosition(block.position() + found);
            selection.cursor.setPosition(block.position() + found + token.size(),
                                         QTextCursor::KeepAnchor);
            selection.format.setBackground(QColor(255, 196, 0, 150));
            selection.format.setForeground(QColor("#101418"));
            selections.append(selection);
        }
    }
    mEditor->setExtraSelections(selections);
    mCoordinateHighlightActive = true;
    emit sceneCoordinateHovered(QPointF(x, y));
}

void SCgScsPanel::onEditorChanged()
{
    if (mTimer)
        mTimer->start();
}
