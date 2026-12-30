/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "scspanel.h"
#include "scsconverter.h"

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
    connect(mTimer, &QTimer::timeout, this, &SCgScsPanel::flushPendingEdit);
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

bool SCgScsPanel::hasPendingEdit() const
{
    return mTimer && mTimer->isActive();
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

static bool parseCoordinatePoints(const QString &token, QVector<QPointF> *points)
{
    if (!points)
        return false;
    points->clear();
    const QStringList pairs = token.trimmed().split(QLatin1Char(';'),
                                                     QString::SkipEmptyParts);
    if (pairs.size() < 2)
        return false;
    for (const QString &pair : pairs)
    {
        const QStringList xy = pair.split(QLatin1Char(','));
        if (xy.size() != 2)
            return false;
        bool okX = false, okY = false;
        const double x = xy.at(0).toDouble(&okX);
        const double y = xy.at(1).toDouble(&okY);
        if (!okX || !okY)
            return false;
        points->append(QPointF(x, y));
    }
    return true;
}

static bool arrowHoverPointsAt(const QString &line, int column,
                               QVector<QPointF> *points)
{
    const QString pluralMarker = QStringLiteral("kbe-arrows ");
    const int pluralPos = line.indexOf(pluralMarker);
    if (pluralPos >= 0)
    {
        const int start = pluralPos + pluralMarker.size();
        int regionEnd = line.size();
        const int bdots = line.indexOf(QLatin1String(" bdots="), start);
        const int edots = line.indexOf(QLatin1String(" edots="), start);
        if (bdots >= 0) regionEnd = qMin(regionEnd, bdots);
        if (edots >= 0) regionEnd = qMin(regionEnd, edots);
        if (column < start || column > regionEnd)
            return false;
        int segStart = start;
        for (int i = start; i <= regionEnd; ++i)
        {
            if (i == regionEnd || line.at(i) == QLatin1Char('|'))
            {
                if (column >= segStart && column <= i)
                {
                    const QString segment = line.mid(segStart, i - segStart);
                    const QString token = segment.trimmed();
                    if (token.isEmpty())
                        return false;
                    const int tokenStart = segStart + segment.indexOf(token);
                    if (column < tokenStart || column > tokenStart + token.size())
                        return false;
                    return parseCoordinatePoints(token, points);
                }
                segStart = i + 1;
            }
        }
        return false;
    }

    const QString singleMarker = QStringLiteral("kbe-arrow ");
    const int singlePos = line.indexOf(singleMarker);
    if (singlePos < 0)
        return false;
    const int start = singlePos + singleMarker.size();
    int end = start;
    while (end < line.size() && !line.at(end).isSpace())
        ++end;
    if (column < start || column > end)
        return false;
    return parseCoordinatePoints(line.mid(start, end - start), points);
}

void SCgScsPanel::onCursorPositionChanged()
{
    if (!mEditor)
        return;

    const QTextCursor cursor = mEditor->textCursor();
    const QTextBlock block = cursor.block();
    const QString line = block.text();
    const int column = cursor.positionInBlock();

    QVector<QPointF> arrowPoints;
    if (arrowHoverPointsAt(line, column, &arrowPoints))
    {
        mEditor->setExtraSelections(QList<QTextEdit::ExtraSelection>());
        mCoordinateHighlightActive = true;
        emit sceneArrowHovered(arrowPoints);
        return;
    }

    const QString marker = QStringLiteral("// kbe-coords ");
    const int markerIndex = line.indexOf(marker);
    const int start = markerIndex >= 0 ? markerIndex + marker.size() : -1;
    int coordsEnd = -1;
    if (start >= 0)
    {
        coordsEnd = start;
        while (coordsEnd < line.size() && !line.at(coordsEnd).isSpace())
            ++coordsEnd;
    }

    QString coordinate;
    int coordinateIndex = -1;
    if (start >= 0 && column >= start && column <= coordsEnd)
    {
        int semicolonCount = 0;
        for (int i = start; i < column && i < coordsEnd; ++i)
            if (line.at(i) == QLatin1Char(';'))
                ++semicolonCount;
        coordinateIndex = semicolonCount;
        int segStart = start;
        int seen = 0;
        int i = start;
        for (; i < coordsEnd; ++i)
        {
            if (line.at(i) == QLatin1Char(';'))
            {
                if (seen == coordinateIndex)
                    break;
                ++seen;
                segStart = i + 1;
            }
        }
        coordinate = line.mid(segStart, i - segStart).trimmed();
    }

    if (coordinate.isEmpty() || coordinateIndex < 0)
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

    // Match the coordinate pair with the corresponding object token in the
    // statement by textual order.  This keeps the highlight accurate for
    // lines with three or more objects without needing metadata comments.
    const QString code = line.left(markerIndex);
    struct TokenSpan { int start; int length; };
    QList<TokenSpan> spans;
    for (int i = 0; i < code.size(); ++i)
    {
        const QChar c = code.at(i);
        if (!(c.isLetterOrNumber() || c == QLatin1Char('_')))
            continue;
        const int tokenStart = i;
        while (i < code.size() &&
               (code.at(i).isLetterOrNumber() || code.at(i) == QLatin1Char('_')))
            ++i;
        if (i < code.size())
        {
            const QChar suffix = code.at(i);
            if (suffix == QLatin1Char('*') || suffix == QLatin1Char('\'') ||
                suffix == QLatin1Char('^'))
                ++i;
        }
        const QString token = code.mid(tokenStart, i - tokenStart);
        if (tokenStart > 0 && code.at(tokenStart - 1) == QLatin1Char('@'))
            continue; // alias reference, not an object token
        if (token == QLatin1String("kbe_contour"))
            continue;
        if (!Scs::Converter::keynodeToTypeAlias(token).isEmpty())
            continue;
        spans.append(TokenSpan{tokenStart, token.size()});
    }

    QList<QTextEdit::ExtraSelection> selections;
    if (coordinateIndex < spans.size())
    {
        const TokenSpan span = spans.at(coordinateIndex);
        QTextEdit::ExtraSelection selection;
        selection.cursor = QTextCursor(mEditor->document());
        selection.cursor.setPosition(block.position() + span.start);
        selection.cursor.setPosition(block.position() + span.start + span.length,
                                     QTextCursor::KeepAnchor);
        selection.format.setBackground(QColor(255, 196, 0, 150));
        selection.format.setForeground(QColor("#101418"));
        selections.append(selection);
    }
    mEditor->setExtraSelections(selections);
    mCoordinateHighlightActive = true;
    emit sceneCoordinateHovered(QPointF(x, y));
}

void SCgScsPanel::flushPendingEdit()
{
    mTimer->stop();
    const QString source = text();
    const QString meaningful = normalizedScsText(source);
    if (meaningful == mLastMeaningfulText)
        return;
    mLastMeaningfulText = meaningful;
    emit textEdited(source);
}

void SCgScsPanel::onEditorChanged()
{
    if (mTimer)
        mTimer->start();
    emit sourceChanged();
}
