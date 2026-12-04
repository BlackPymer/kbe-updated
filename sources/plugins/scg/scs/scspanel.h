/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#pragma once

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

signals:
    //! Emitted after a short idle period, not on every keystroke.
    void textEdited(const QString &text);

private slots:
    void onEditorChanged();

private:
    QPlainTextEdit *mEditor;
    QLabel *mStatus;
    QTimer *mTimer;
    QSyntaxHighlighter *mHighlighter;
};
