/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#pragma once

#include <QDateTime>
#include <QDialog>
#include <QJsonObject>
#include <QJsonArray>
#include <QMap>
#include <QUrl>

class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QCheckBox;
class QComboBox;
class QNetworkAccessManager;
class QNetworkReply;
class QShowEvent;
class QHideEvent;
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

    //! Base URL of the optional cloud relay.
    static QString cloudRelayUrl();

    //! Current invite link (respects the address edited by the host).
    QString currentLink() const;

signals:
    void sessionChanged();

protected:
    void showEvent(QShowEvent *event);
    void hideEvent(QHideEvent *event);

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
    void refreshCloudRooms();
    void joinCloudRoom();

private:
    QWidget *createHostTab();
    QWidget *createCloudTab();
    QWidget *createJoinTab();
    void setStatus(const QString &text, bool error = false);
    void setCloudStatus(const QString &text, bool error = false);
    void createCloudRoom(const QString &displayName, const QString &title,
                         const QString &password);
    void updateCloudHostPassword();
    void stopCloudHosting();
    QString displayName() const;

    CollabServer *mServer;
    CollabClient *mClient;
    EditorInterface *mEditor;

    QTabWidget *mTabs;
    QLabel *mHostStatus;
    QLineEdit *mCodeEdit;
    QLineEdit *mLinkEdit;
    QLineEdit *mAddressEdit;
    QCheckBox *mHostLocked;
    QLineEdit *mHostPassword;
    QListWidget *mParticipants;
    QPushButton *mHostButton;
    QPushButton *mCopyButton;

    QLineEdit *mDisplayName;
    QLineEdit *mCloudPassword;
    QComboBox *mHostMode;
    QLabel *mHostModeHint;

    QListWidget *mCloudRoomsList;
    QLabel *mCloudStatus;
    QPushButton *mCloudRefreshButton;
    QPushButton *mCloudJoinButton;
    QNetworkAccessManager *mCloudNetwork;
    QTimer *mCloudRoomsTimer;
    QNetworkReply *mCloudRoomsReply;
    bool mCloudAvailable;
    bool mCloudHosted;
    bool mCloudJoinedAsGuest;
    QString mCloudRoomCode;
    QString mCloudRoomName;
    QString mCloudHostPassword;

    QLineEdit *mJoinAddress;
    QLineEdit *mJoinCode;
    QLineEdit *mJoinPassword;
    QPushButton *mJoinButton;
    QLabel *mJoinStatus;

    QListWidget *mDiscoveryList;
    QUdpSocket *mDiscoverySocket;
    QTimer *mDiscoveryTimer;
    QMap<QString, QJsonObject> mDiscovered;
    QMap<QString, QDateTime> mDiscoverySeen;
};
