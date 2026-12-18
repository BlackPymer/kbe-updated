/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "collabclient.h"

#include "interfaces/editorinterface.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrlQuery>

namespace {

QVector<CollaborationCursor> parseCursors(const QJsonObject &response)
{
    QVector<CollaborationCursor> cursors;
    const QJsonArray array = response.value("cursors").toArray();
    for (const QJsonValue &value : array)
    {
        const QJsonObject item = value.toObject();
        CollaborationCursor cursor;
        cursor.name = item.value("name").toString();
        if (cursor.name.isEmpty())
            continue;
        cursor.color = QColor(item.value("color").toString());
        if (!cursor.color.isValid())
            cursor.color = QColor(QStringLiteral("#38bdf8"));
        cursor.scenePosition = QPointF(item.value("x").toDouble(),
                                       item.value("y").toDouble());
        cursor.textPosition = item.value("text").toInt(-1);
        cursor.inText = item.value("in_text").toBool(false);
        cursor.visible = true;
        cursors.append(cursor);
    }
    return cursors;
}

QMap<QString, QJsonObject> stateObjectsByUid(const QJsonObject &root)
{
    QMap<QString, QJsonObject> result;
    const QJsonArray objects = root.value("objects").toArray();
    for (const QJsonValue &value : objects)
    {
        const QJsonObject object = value.toObject();
        const QString uid = object.value("uid").toString();
        if (!uid.isEmpty())
            result[uid] = object;
    }
    return result;
}

QByteArray mergeClientState(const QByteArray &baselineBytes,
                            const QByteArray &incomingBytes,
                            const QByteArray &targetBytes)
{
    const QJsonDocument incomingDoc = QJsonDocument::fromJson(incomingBytes);
    const QJsonDocument targetDoc = QJsonDocument::fromJson(targetBytes);
    const QJsonDocument baselineDoc = QJsonDocument::fromJson(baselineBytes);
    if (!incomingDoc.isObject() || !targetDoc.isObject() || !baselineDoc.isObject())
        return QByteArray();

    QJsonObject targetRoot = targetDoc.object();
    if (targetRoot.value("format").toString() != QStringLiteral("kbe-state") ||
        !targetRoot.value("objects").isArray())
        return QByteArray();

    QMap<QString, QJsonObject> targetObjects = stateObjectsByUid(targetRoot);
    const QMap<QString, QJsonObject> incomingObjects = stateObjectsByUid(incomingDoc.object());
    const QMap<QString, QJsonObject> baselineObjects = stateObjectsByUid(baselineDoc.object());

    for (auto it = incomingObjects.constBegin(); it != incomingObjects.constEnd(); ++it)
    {
        if (!baselineObjects.contains(it.key()) ||
            baselineObjects.value(it.key()) != it.value())
            targetObjects[it.key()] = it.value();
    }
    for (auto it = baselineObjects.constBegin(); it != baselineObjects.constEnd(); ++it)
        if (!incomingObjects.contains(it.key()))
            targetObjects.remove(it.key());

    QJsonArray objects;
    for (const QJsonObject &object : targetObjects)
        objects.append(object);
    targetRoot["objects"] = objects;
    return QJsonDocument(targetRoot).toJson(QJsonDocument::Compact);
}

} // namespace

CollabClient::CollabClient(QObject *parent)
    : QObject(parent)
    , mNetwork(new QNetworkAccessManager(this))
    , mPollTimer(new QTimer(this))
    , mUploadTimer(new QTimer(this))
    , mCursorTimer(new QTimer(this))
    , mDeferredTimer(new QTimer(this))
    , mPollReply(0)
    , mUploadReply(0)
    , mCursorReply(0)
    , mDeferredRevision(-1)
    , mRevision(-1)
    , mApplyingRemote(false)
    , mJoined(false)
    , mConnected(false)
    , mPendingLocalChange(false)
    , mCursorUnsupported(false)
    , mLastCursorSentMs(0)
    , mEditor(0)
{
    mPollTimer->setInterval(200);
    mPollTimer->setSingleShot(false);
    connect(mPollTimer, &QTimer::timeout, this, &CollabClient::poll);

    mUploadTimer->setInterval(180);
    mUploadTimer->setSingleShot(true);
    connect(mUploadTimer, &QTimer::timeout, this, &CollabClient::upload);

    mCursorTimer->setInterval(100);
    connect(mCursorTimer, &QTimer::timeout, this, &CollabClient::sendCursor);

    mDeferredTimer->setSingleShot(true);
    mDeferredTimer->setInterval(100);
    connect(mDeferredTimer, &QTimer::timeout, this, &CollabClient::tryApplyDeferredState);
}

CollabClient::~CollabClient()
{
    leave();
}

bool CollabClient::join(const QUrl &serverUrl, const QString &code, const QString &name,
                        EditorInterface *editor, QString *error, const QString &password)
{
    leave();

    if (!editor)
    {
        if (error)
            *error = tr("Open a document before joining a live session");
        return false;
    }

    QUrl url = serverUrl;
    if (url.scheme().isEmpty())
        url = QUrl(QStringLiteral("http://") + serverUrl.toString());

    if (!url.isValid() || url.host().isEmpty())
    {
        if (error)
            *error = tr("Invalid host address: %1").arg(serverUrl.toString());
        return false;
    }

    // Accept a full join link (…/join?code=XXXX) as well as a plain address.
    if (url.path().endsWith(QStringLiteral("/join"), Qt::CaseInsensitive))
    {
        const QUrlQuery query(url);
        if (code.isEmpty())
            mCode = query.queryItemValue("code");
        url.setPath(QString());
        url.setQuery(QString());
    }

    mBaseUrl = url;
    if (mBaseUrl.path().endsWith('/'))
        mBaseUrl.setPath(mBaseUrl.path().left(mBaseUrl.path().size() - 1));

    mCode = code.trimmed().toUpper();
    mName = name.trimmed();
    mPassword = password;
    if (mName.isEmpty())
        mName = tr("Guest");
    mEditor = editor;
    mRevision = -1;
    mLastSent = editor->serializeDocument();
    mParticipants.clear();
    mCursors.clear();
    mJoined = true;
    mConnected = false;
    mPendingLocalChange = false;
    mCursorUnsupported = false;
    mLastCursorBody.clear();
    mLastCursorSentMs = 0;
    mDeferredRemoteState.clear();
    mDeferredRevision = -1;
    mDeferredTimer->stop();

    // The first poll fetches the whole document.  The connected() signal is
    // emitted only after the host actually answers.
    mPollTimer->start();
    mCursorTimer->start();
    poll();
    sendCursor();
    return true;
}

void CollabClient::leave()
{
    const bool wasConnected = mConnected;
    mJoined = false;
    mConnected = false;
    mPendingLocalChange = false;
    mPollTimer->stop();
    mUploadTimer->stop();
    mCursorTimer->stop();
    mDeferredTimer->stop();

    if (mPollReply)
    {
        mPollReply->abort();
        mPollReply = 0;
    }
    if (mUploadReply)
    {
        mUploadReply->abort();
        mUploadReply = 0;
    }
    if (mCursorReply)
    {
        mCursorReply->abort();
        mCursorReply = 0;
    }

    const bool hadCursors = !mCursors.isEmpty();
    mEditor = 0;
    mPassword.clear();
    mRevision = -1;
    mLastSent.clear();
    mLastCursorBody.clear();
    mLastCursorSentMs = 0;
    mCursorUnsupported = false;
    mDeferredRemoteState.clear();
    mUploadEditorState.clear();
    mDeferredRevision = -1;
    mParticipants.clear();
    mCursors.clear();

    if (hadCursors)
        emit cursorsChanged(QVector<CollaborationCursor>());
    if (wasConnected)
        emit disconnected();
}

bool CollabClient::isConnected() const
{
    return mConnected;
}

bool CollabClient::isJoined() const
{
    return mJoined;
}

QUrl CollabClient::serverUrl() const
{
    return mBaseUrl;
}

QString CollabClient::code() const
{
    return mCode;
}

QString CollabClient::password() const
{
    return mPassword;
}

void CollabClient::setPassword(const QString &password)
{
    mPassword = password;
}

QString CollabClient::userName() const
{
    return mName;
}

QStringList CollabClient::participants() const
{
    return mParticipants;
}

void CollabClient::notifyLocalChange()
{
    if (!mJoined || mApplyingRemote || !mEditor)
        return;

    const QByteArray state = mEditor->serializeDocument();
    if (state.isEmpty())
        return;
    if (state == mLastSent && mDeferredRemoteState.isEmpty())
        return;

    // A remote snapshot must not overwrite a local edit that has not been
    // published yet.
    mPendingLocalChange = true;
    mUploadTimer->start();
}

void CollabClient::publishCurrentState()
{
    if (!mJoined || !mEditor)
        return;
    mLastSent.clear();
    mPendingLocalChange = true;
    mUploadTimer->start(0);
}

QUrl CollabClient::endpoint(const QString &path) const
{
    QUrl url = mBaseUrl;
    url.setPath(path);

    QUrlQuery query;
    query.addQueryItem("code", mCode);
    query.addQueryItem("name", mName);
    if (!mPassword.isEmpty())
        query.addQueryItem("password", mPassword);
    if (path == QStringLiteral("/state"))
        query.addQueryItem("since", QString::number(mRevision));
    url.setQuery(query);
    return url;
}

void CollabClient::fetchInfo()
{
    QNetworkRequest request(endpoint(QStringLiteral("/info")));
    QNetworkReply *reply = mNetwork->get(request);
    connect(reply, &QNetworkReply::finished, reply, &QNetworkReply::deleteLater);
}

void CollabClient::poll()
{
    if (!mJoined || mPollReply)
        return;
    if (mEditor && !mEditor->canAcceptRemoteState())
        return;

    mPollReply = mNetwork->get(QNetworkRequest(endpoint(QStringLiteral("/state"))));
    connect(mPollReply, &QNetworkReply::finished, this, &CollabClient::onPollFinished);
}

void CollabClient::upload()
{
    if (!mJoined || !mEditor || mUploadReply)
        return;

    const QByteArray editorState = mEditor->serializeDocument();
    if (editorState.isEmpty())
        return;

    QByteArray state = editorState;
    if (!mDeferredRemoteState.isEmpty())
    {
        const QByteArray merged = mergeClientState(mLastSent, editorState,
                                                   mDeferredRemoteState);
        if (!merged.isEmpty())
            state = merged;
    }

    if (state == mLastSent)
    {
        mPendingLocalChange = false;
        if (!mDeferredRemoteState.isEmpty())
            mDeferredTimer->start(0);
        return;
    }

    QNetworkRequest request(endpoint(QStringLiteral("/state")));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    mUploadEditorState = editorState;
    mUploadReply = mNetwork->post(request, state);
    connect(mUploadReply, &QNetworkReply::finished, this, &CollabClient::onUploadFinished);
}

void CollabClient::sendCursor()
{
    if (!mJoined || !mEditor || mCursorReply || mCursorUnsupported)
        return;

    CollaborationCursor cursor;
    if (!mEditor->localCollaborationCursor(&cursor))
        return;

    QJsonObject body;
    body["x"] = cursor.scenePosition.x();
    body["y"] = cursor.scenePosition.y();
    body["text"] = cursor.textPosition;
    body["in_text"] = cursor.inText;
    body["visible"] = cursor.visible;
    const QByteArray json = QJsonDocument(body).toJson(QJsonDocument::Compact);

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (json == mLastCursorBody && now - mLastCursorSentMs < 1500)
        return;
    mLastCursorBody = json;
    mLastCursorSentMs = now;

    QNetworkRequest request(endpoint(QStringLiteral("/cursor")));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    mCursorReply = mNetwork->post(request, json);
    connect(mCursorReply, &QNetworkReply::finished,
            this, &CollabClient::onCursorFinished);
}

void CollabClient::onCursorFinished()
{
    QNetworkReply *reply = mCursorReply;
    mCursorReply = 0;
    if (!reply)
        return;

    const int status = reply->attribute(
                QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 401)
    {
        failAuthentication(reply->readAll());
        return;
    }
    if (reply->error() != QNetworkReply::NoError &&
        reply->error() != QNetworkReply::OperationCanceledError &&
        (status == 403 || status == 404 || status == 405))
    {
        // Older hosts do not implement /cursor.  Keep document syncing and
        // stop wasting requests.
        mCursorUnsupported = true;
        mCursorTimer->stop();
    }
    else if (status == 200)
    {
        // Hosts include the current cursor table in the cursor response, so
        // moving the local pointer also refreshes remote pointers quickly.
        const QJsonObject response = QJsonDocument::fromJson(reply->readAll()).object();
        if (response.contains("cursors"))
        {
            const QVector<CollaborationCursor> cursors = parseCursors(response);
            if (cursors != mCursors)
            {
                mCursors = cursors;
                emit cursorsChanged(mCursors);
            }
        }
    }
    reply->deleteLater();
}

static QString authErrorMessage(const QByteArray &body)
{
    const QJsonObject root = QJsonDocument::fromJson(body).object();
    const QString error = root.value("error").toString();
    if (error == QLatin1String("password required"))
        return CollabClient::tr("This room requires a password.");
    if (error == QLatin1String("invalid code"))
        return CollabClient::tr("Invalid room code.");
    return CollabClient::tr("Wrong room password.");
}

void CollabClient::failAuthentication(const QByteArray &body)
{
    const QString message = authErrorMessage(body);
    leave();
    emit authFailed(message);
    emit errorOccurred(message);
}

void CollabClient::onPollFinished()
{
    QNetworkReply *reply = mPollReply;
    mPollReply = 0;
    if (!reply)
        return;

    reply->deleteLater();

    const int httpStatus = reply->attribute(
                QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (httpStatus == 401 || httpStatus == 403)
    {
        failAuthentication(reply->readAll());
        return;
    }

    if (reply->error() != QNetworkReply::NoError)
    {
        if (reply->error() != QNetworkReply::OperationCanceledError)
            emit errorOccurred(reply->errorString());
        return;
    }

    if (!mConnected)
    {
        mConnected = true;
        emit connected();
    }

    const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
    const QJsonObject response = document.object();

    const QStringList participants = [&response]() {
        QStringList result;
        for (const QJsonValue &value : response.value("participants").toArray())
            result.append(value.toString());
        return result;
    }();

    if (participants != mParticipants)
    {
        mParticipants = participants;
        emit participantsChanged(mParticipants);
    }

    if (response.contains("cursors"))
    {
        const QVector<CollaborationCursor> cursors = parseCursors(response);
        if (cursors != mCursors)
        {
            mCursors = cursors;
            emit cursorsChanged(mCursors);
        }
    }

    // While a local edit is queued/in flight, ignore remote snapshots: the
    // upload response will contain the authoritative merged document.
    bool revisionKnown = true;
    if (response.contains("state") && !mPendingLocalChange)
    {
        const QByteArray state = response.value("state").toString().toUtf8();
        if (mEditor && !mEditor->canAcceptRemoteState())
        {
            // A modal dialog, context menu or mouse gesture owns the current
            // objects.  Keep the latest server snapshot and apply it later.
            mDeferredRemoteState = state;
            mDeferredRevision = response.value("revision").toInt();
            mDeferredTimer->start();
            revisionKnown = false;
        }
        else if (!applyServerState(state))
            revisionKnown = false;
    }

    if (response.contains("revision") && revisionKnown)
        mRevision = response.value("revision").toInt();
}

void CollabClient::onUploadFinished()
{
    QNetworkReply *reply = mUploadReply;
    mUploadReply = 0;
    if (!reply)
        return;

    reply->deleteLater();

    const int httpStatus = reply->attribute(
                QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (httpStatus == 401 || httpStatus == 403)
    {
        failAuthentication(reply->readAll());
        return;
    }

    if (reply->error() != QNetworkReply::NoError)
    {
        if (reply->error() != QNetworkReply::OperationCanceledError)
            emit errorOccurred(reply->errorString());

        // Retry later; the change is still pending.
        mPendingLocalChange = true;
        if (mJoined)
            mUploadTimer->start(1200);
        return;
    }

    mPendingLocalChange = false;
    const QByteArray uploadedEditorState = mUploadEditorState;
    mUploadEditorState.clear();
    const bool editorChangedDuringUpload =
            mEditor && !uploadedEditorState.isEmpty() &&
            mEditor->serializeDocument() != uploadedEditorState;

    const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
    const QJsonObject response = document.object();
    const int revision = response.value("revision").toInt();
    if (response.contains("state"))
    {
        QByteArray state = response.value("state").toString().toUtf8();
        if (mEditor && !mEditor->canAcceptRemoteState())
        {
            mDeferredRemoteState = state;
            mDeferredRevision = revision;
            mDeferredTimer->start();
        }
        else
        {
            if (editorChangedDuringUpload && mEditor)
            {
                const QByteArray merged = mergeClientState(
                            uploadedEditorState, mEditor->serializeDocument(), state);
                if (!merged.isEmpty())
                {
                    const QByteArray serverState = state;
                    applyServerState(merged);
                    // The server has not seen the newer local edit yet; keep
                    // the server snapshot as baseline so upload() sends it.
                    mLastSent = serverState;
                    state = serverState;
                }
                else
                    applyServerState(state);
            }
            else
                applyServerState(state);
        }
    }

    if (response.contains("revision"))
        mRevision = revision;

    if (editorChangedDuringUpload && mJoined)
    {
        mPendingLocalChange = true;
        mUploadTimer->start();
    }
}

bool CollabClient::applyServerState(const QByteArray &state)
{
    if (!mEditor || state.isEmpty())
        return false;

    if (mEditor->serializeDocument() == state)
    {
        mLastSent = state;
        if (mDeferredRemoteState == state)
        {
            mDeferredRemoteState.clear();
            mDeferredRevision = -1;
        }
        return true;
    }

    if (!mEditor->canAcceptRemoteState())
    {
        mDeferredRemoteState = state;
        mDeferredTimer->start();
        return false;
    }

    // Replacing the local document emits ContentChanged; do not echo it back.
    mApplyingRemote = true;
    const bool ok = mEditor->deserializeDocument(state);
    mApplyingRemote = false;

    if (ok)
    {
        mLastSent = state;
        mDeferredRemoteState.clear();
        mDeferredRevision = -1;
        mDeferredTimer->stop();
        emit stateApplied(true);
    }
    else
        emit stateApplied(false);

    return ok;
}

void CollabClient::tryApplyDeferredState()
{
    if (mDeferredRemoteState.isEmpty())
        return;
    if (!mJoined || !mEditor)
    {
        mDeferredRemoteState.clear();
        mDeferredRevision = -1;
        return;
    }
    if (!mEditor->canAcceptRemoteState())
    {
        mDeferredTimer->start();
        return;
    }
    if (mPendingLocalChange)
    {
        // upload() merges the local edit with the deferred server snapshot.
        if (!mUploadReply && !mUploadTimer->isActive())
            mUploadTimer->start();
        return;
    }

    const QByteArray state = mDeferredRemoteState;
    const int revision = mDeferredRevision;
    mDeferredRemoteState.clear();
    mDeferredRevision = -1;
    if (applyServerState(state))
    {
        if (revision >= 0)
            mRevision = revision;
    }
    else if (!mDeferredRemoteState.isEmpty())
        mDeferredTimer->start();
}
