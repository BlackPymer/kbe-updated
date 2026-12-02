/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#pragma once

#include <QDateTime>
#include <QDialog>
#include <QJsonObject>
#include <QMap>
#include <QUrl>

class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QTabWidget;
class QUdpSocket;
class QTimer;
class CollabServer;
class CollabClient;
class EditorInterface;

/*! Start / join a live session and show its connection details. */
class CollabDialog : public QDialog
{
    Q_OBJECT
public:
    explicit CollabDialog(CollabServer *server, CollabClient *client,
                          EditorInterface *editor, QWidget *parent = 0);
    ~CollabDialog();

    void refresh();

    //! Pre-fill the join form from a shared link and optionally connect.
    void prepareJoin(const QUrl &serverUrl, const QString &code, bool autoJoin = true);

    //! Current invite link (respects the address edited by the host).
    QString currentLink() const;

signals:
    void sessionChanged();

private slots:
    void startHosting();
    void stopHosting();
    void copyLink();
    void joinSession();
    void leaveSession();
    void updateParticipants();
    void readDiscovery();
    void refreshDiscovery();
    void useDiscoveredSession(QListWidgetItem *item);

private:
    QWidget *createHostTab();
    QWidget *createJoinTab();
    void setStatus(const QString &text, bool error = false);

    CollabServer *mServer;
    CollabClient *mClient;
    EditorInterface *mEditor;

    QTabWidget *mTabs;
    QLabel *mHostStatus;
    QLineEdit *mCodeEdit;
    QLineEdit *mLinkEdit;
    QLineEdit *mAddressEdit;
    QListWidget *mParticipants;
    QPushButton *mHostButton;
    QPushButton *mCopyButton;

    QLineEdit *mJoinAddress;
    QLineEdit *mJoinCode;
    QLineEdit *mJoinName;
    QPushButton *mJoinButton;
    QLabel *mJoinStatus;

    QListWidget *mDiscoveryList;
    QUdpSocket *mDiscoverySocket;
    QTimer *mDiscoveryTimer;
    QMap<QString, QJsonObject> mDiscovered;
    QMap<QString, QDateTime> mDiscoverySeen;
};
