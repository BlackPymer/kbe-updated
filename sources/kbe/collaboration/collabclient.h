/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#pragma once

#include "interfaces/collaborationcursor.h"

#include <QByteArray>
#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QVector>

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
              EditorInterface *editor, QString *error = 0,
              const QString &password = QString());
    void leave();
    bool isConnected() const;
    bool isJoined() const;

    QUrl serverUrl() const;
    QString code() const;
    QString password() const;
    void setPassword(const QString &password);
    QString userName() const;
    QStringList participants() const;

    //! Called when the local document has been edited.
    void notifyLocalChange();

    //! Publish the current document even if it equals the cached baseline.
    //! Used by a cloud-room host to seed a freshly created room.
    void publishCurrentState();

signals:
    void connected();
    void disconnected();
    void stateApplied(bool ok);
    void participantsChanged(const QStringList &participants);
    void cursorsChanged(const QVector<CollaborationCursor> &cursors);
    void errorOccurred(const QString &message);
    void authFailed(const QString &message);

private slots:
    void poll();
    void upload();
    void sendCursor();
    void onPollFinished();
    void onUploadFinished();
    void onCursorFinished();

private:
    QUrl endpoint(const QString &path) const;
    bool applyEditorState(const QByteArray &state);
    void deferRemoteState(const QByteArray &state, int revision,
                          const QByteArray &baseState);
    void uploadSnapshotFallback(const QByteArray &editorState);
    void fetchInfo();
    void tryApplyDeferredState();
    void failAuthentication(const QByteArray &body);

    QNetworkAccessManager *mNetwork;
    QTimer *mPollTimer;
    QTimer *mUploadTimer;
    QTimer *mCursorTimer;
    QTimer *mDeferredTimer;
    QNetworkReply *mPollReply;
    QNetworkReply *mUploadReply;
    QNetworkReply *mCursorReply;

    QUrl mBaseUrl;
    QString mCode;
    QString mName;
    QString mPassword;
    QStringList mParticipants;
    QVector<CollaborationCursor> mCursors;
    QByteArray mServerState;
    QByteArray mDeferredRemoteState;
    QByteArray mDeferredBaseState;
    QByteArray mUploadEditorState;
    int mDeferredRevision;
    int mRevision;
    bool mApplyingRemote;
    bool mJoined;
    bool mConnected;
    bool mPendingLocalChange;
    bool mCursorUnsupported;
    bool mUploadSnapshotFallback;
    QByteArray mLastCursorBody;
    qint64 mLastCursorSentMs;
    EditorInterface *mEditor;
};
