/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#pragma once

#include "interfaces/collaborationcursor.h"

#include <QByteArray>
#include <QColor>
#include <QDateTime>
#include <QHash>
#include <QMap>
#include <QObject>
#include <QStringList>
#include <QVector>

class QTcpServer;
class QTcpSocket;
class QUdpSocket;
class QTimer;
class QJsonArray;
class EditorInterface;

/*!
 * Zero-configuration collaboration host.
 *
 * A tiny HTTP server is embedded into KBE.  It is intentionally based only on
 * QTcpServer (no extra modules, no accounts, no third-party service):
 *
 *   GET  /info?code=XXXX                 – session metadata
 *   GET  /state?code=XXXX&since=N        – latest document snapshot
 *   POST /state?code=XXXX&name=NAME      – publish a snapshot
 *   POST /cursor?code=XXXX&name=NAME     – publish a pointer position
 *   GET  /join?code=XXXX                 – human readable join page
 *
 * Clients exchange full JSON snapshots.  The host performs a three-way merge
 * using each peer's last published snapshot as a baseline, so concurrent
 * edits of different objects do not overwrite each other.  On the same object
 * the last writer wins.
 */
class CollabServer : public QObject
{
    Q_OBJECT
public:
    explicit CollabServer(QObject *parent = 0);
    ~CollabServer();

    bool start(quint16 port = 0, QString *error = 0);
    void stop();
    bool isRunning() const;

    quint16 port() const;
    QString code() const;
    void setCode(const QString &code);
    QString password() const;
    void setPassword(const QString &password);

    QStringList localUrls() const;
    QString joinUrl() const;
    QString partyName() const;
    void setPartyName(const QString &name);

    void setEditor(EditorInterface *editor);
    EditorInterface *editor() const;

    //! Display name of the participant running this server.
    void setLocalName(const QString &name);
    QString localName() const;

    //! Pointers of all currently active participants (including the host).
    QVector<CollaborationCursor> collaborationCursors() const;

    //! Called when the host document is modified locally.
    void notifyLocalChange();

    //! Enable/disable UDP LAN discovery announcements (default: enabled).
    void setDiscoverable(bool enabled);
    bool isDiscoverable() const;

    //! UDP port used for LAN discovery.
    static quint16 discoveryPort();

    QStringList participants() const;

signals:
    void participantsChanged();
    void stateApplied(bool ok);
    void cursorsChanged(const QVector<CollaborationCursor> &cursors);
    void logMessage(const QString &message);

private slots:
    void onNewConnection();
    void onReadyRead();
    void announce();
    void pollPresence();

private:
    struct Request
    {
        QByteArray method;
        QByteArray path;
        QByteArray query;
        QByteArray body;
        QByteArray host;
    };

    static Request parseRequest(const QByteArray &data);
    static QMap<QString, QByteArray> parseHeaders(const QByteArray &data);
    void handleRequest(QTcpSocket *socket, const Request &request);
    void sendResponse(QTcpSocket *socket, int status, const QByteArray &contentType,
                      const QByteArray &body);

    QByteArray currentState() const;
    QByteArray mergePeerState(const QString &name, const QByteArray &snapshot, QString *error = 0);
    void scheduleApply(int delayMs);
    void applyPendingState();
    QByteArray buildJoinPage(const QString &hostHeader = QString()) const;
    QString preferredAddress() const;
    QJsonArray cursorsJson() const;
    QColor colorForName(const QString &name);
    void broadcastCursors();
    void clearPresence();

    QTcpServer *mServer;
    QUdpSocket *mDiscoverySocket;
    QTimer *mAnnounceTimer;
    bool mDiscoverable;
    QMap<QTcpSocket*, QByteArray> mBuffers;
    QMap<QString, QByteArray> mPeerBaselines;
    QMap<QString, QDateTime> mPeers;
    QMap<QString, CollaborationCursor> mCursorStates;
    QMap<QString, QDateTime> mCursorUpdated;
    QHash<QString, QColor> mCursorColors;
    QVector<CollaborationCursor> mLastCursors;
    QTimer *mCursorTimer;
    QTimer *mApplyTimer;

    QString mLocalName;
    QString mCode;
    QString mPassword;
    QString mPartyName;
    QByteArray mState;
    QByteArray mHostBaseline;
    int mRevision;
    bool mApplyingRemote;
    bool mApplyPending;

    EditorInterface *mEditor;
};
