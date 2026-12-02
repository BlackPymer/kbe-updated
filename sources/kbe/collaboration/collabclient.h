/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#pragma once

#include <QByteArray>
#include <QObject>
#include <QStringList>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;
class EditorInterface;

/*! Client side of the built-in KBE live session (HTTP + polling). */
class CollabClient : public QObject
{
    Q_OBJECT
public:
    explicit CollabClient(QObject *parent = 0);
    ~CollabClient();

    bool join(const QUrl &serverUrl, const QString &code, const QString &name,
              EditorInterface *editor, QString *error = 0);
    void leave();
    bool isConnected() const;
    bool isJoined() const;

    QUrl serverUrl() const;
    QString code() const;
    QString userName() const;
    QStringList participants() const;

    //! Called when the local document has been edited.
    void notifyLocalChange();

signals:
    void connected();
    void disconnected();
    void stateApplied(bool ok);
    void participantsChanged(const QStringList &participants);
    void errorOccurred(const QString &message);

private slots:
    void poll();
    void upload();
    void onPollFinished();
    void onUploadFinished();

private:
    QUrl endpoint(const QString &path) const;
    bool applyServerState(const QByteArray &state);
    void fetchInfo();

    QNetworkAccessManager *mNetwork;
    QTimer *mPollTimer;
    QTimer *mUploadTimer;
    QNetworkReply *mPollReply;
    QNetworkReply *mUploadReply;

    QUrl mBaseUrl;
    QString mCode;
    QString mName;
    QStringList mParticipants;
    QByteArray mLastSent;
    int mRevision;
    bool mApplyingRemote;
    bool mJoined;
    bool mConnected;
    bool mPendingLocalChange;
    EditorInterface *mEditor;
};
