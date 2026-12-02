/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#pragma once

#include <QWidget>

class QListWidget;

/*! Landing page shown when no document is open. */
class WelcomeWidget : public QWidget
{
    Q_OBJECT
public:
    explicit WelcomeWidget(QWidget *parent = 0);

    void setRecentFiles(const QStringList &files);
    void setVersion(const QString &version);

signals:
    void newDocumentRequested();
    void openDocumentRequested();
    void collaborationRequested();
    void recentDocumentRequested(const QString &fileName);

private:
    QListWidget *mRecentList;
    class QLabel *mVersionLabel;
};
