/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#pragma once

#include "interfaces/collaborationcursor.h"

#include <QHash>
#include <QPointF>
#include <QString>
#include <QVector>
#include <QWidget>

class QLabel;
class QPlainTextEdit;
class QTimer;
class QSyntaxHighlighter;

/*! Right-hand SCS source panel for an SCg document. */
class SCgScsPanel : public QWidget
{
    Q_OBJECT

public:
    explicit SCgScsPanel(QWidget *parent = 0);
    ~SCgScsPanel();

    QString text() const;
    void setText(const QString &text);

    void setError(const QString &error);
    void setStatus(const QString &status);

    //! Paint remote participants' carets and name badges.
    void setCollaborationCursors(const QVector<CollaborationCursor> &cursors);
    int remoteCursorCount() const;

    //! Viewport of the text editor (for cursor hit-testing).
    QWidget *editorViewport() const;
    int cursorPositionAt(const QPoint &viewportPos) const;
    int currentCursorPosition() const;
    bool editorHasFocus() const;
    //! True while an SCS text edit is waiting for the conversion debounce.
    bool hasPendingEdit() const;
    void flushPendingEdit();

signals:
    //! The source is dirty even before conversion or if parsing fails.
    void sourceChanged();
    //! Emitted after a short idle period, not on every keystroke.
    void textEdited(const QString &text);
    //! The text cursor is on a coordinate pair inside `// kbe-coords`.
    void sceneCoordinateHovered(const QPointF &position);
    //! The cursor is on an arrow geometry inside kbe-arrow/kbe-arrows.
    void sceneArrowHovered(const QVector<QPointF> &points);
    //! The cursor left a coordinate pair / coordinate highlight was cleared.
    void sceneCoordinateCleared();

private slots:
    void onEditorChanged();
    void onCursorPositionChanged();

private:
    void clearCoordinateHighlight(bool notify = true);

    QPlainTextEdit *mEditor;
    QLabel *mStatus;
    QString mLastMeaningfulText;
    QTimer *mTimer;
    QSyntaxHighlighter *mHighlighter;
    QString mCoordinateTokenText;
    QHash<QString, QString> mCoordinateTokens;
    bool mCoordinateHighlightActive;
};
