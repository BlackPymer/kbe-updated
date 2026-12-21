/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "collabclient.h"
#include "collabstate.h"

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

const int kRequestTimeoutMs = 7000;

QNetworkRequest makeRequest(const QUrl &url)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("KBE-Studio"));
    return request;
}

void armRequestTimeout(QNetworkReply *reply, int timeoutMs = kRequestTimeoutMs)
{
    if (!reply)
        return;
    QTimer *timer = new QTimer(reply);
    timer->setSingleShot(true);
    QObject::connect(timer, &QTimer::timeout, reply, [reply]() {
        if (reply)
            reply->abort();
    });
    QObject::connect(reply, &QNetworkReply::finished, timer, &QTimer::stop);
    timer->start(timeoutMs);
}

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
    , mUploadSnapshotFallback(false)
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
    mServerState = editor->serializeDocument();
    if (mServerState.trimmed().isEmpty())
        mServerState = CollabState::emptySnapshot();
    mParticipants.clear();
    mCursors.clear();
    mJoined = true;
    mConnected = false;
    mPendingLocalChange = false;
    mCursorUnsupported = false;
    mUploadSnapshotFallback = false;
    mLastCursorBody.clear();
    mLastCursorSentMs = 0;
    mDeferredRemoteState.clear();
    mDeferredBaseState.clear();
    mDeferredRevision = -1;
    mUploadEditorState.clear();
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

    if (QNetworkReply *reply = mPollReply)
    {
        mPollReply = 0;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    if (QNetworkReply *reply = mUploadReply)
    {
        mUploadReply = 0;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    if (QNetworkReply *reply = mCursorReply)
    {
        mCursorReply = 0;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }

    const bool hadCursors = !mCursors.isEmpty();
    mEditor = 0;
    mPassword.clear();
    mRevision = -1;
    mServerState.clear();
    mLastCursorBody.clear();
    mLastCursorSentMs = 0;
    mCursorUnsupported = false;
    mUploadSnapshotFallback = false;
    mDeferredRemoteState.clear();
    mDeferredBaseState.clear();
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

    // A local edit that reverted the document to the server baseline needs no
    // upload, unless an upload is already in flight (its response must be
    // reconciled with the reverted editor) or a remote state is deferred.
    if (mDeferredRemoteState.isEmpty() && !mUploadReply)
    {
        QJsonObject patch;
        if (CollabState::diffSnapshots(mServerState, state, &patch) &&
            CollabState::patchIsEmpty(patch))
        {
            mPendingLocalChange = false;
            return;
        }
    }

    mPendingLocalChange = true;
    mUploadTimer->start();
}

void CollabClient::publishCurrentState()
{
    if (!mJoined || !mEditor)
        return;

    // Seed a freshly created (empty) room: diff the whole document against
    // an empty snapshot and publish it as one patch.
    mServerState = CollabState::emptySnapshot();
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
    QNetworkRequest request(makeRequest(endpoint(QStringLiteral("/info"))));
    QNetworkReply *reply = mNetwork->get(request);
    armRequestTimeout(reply);
    connect(reply, &QNetworkReply::finished, reply, &QNetworkReply::deleteLater);
}

void CollabClient::poll()
{
    if (!mJoined || mPollReply)
        return;
    if (!mDeferredRemoteState.isEmpty())
        return;
    if (mEditor && !mEditor->canAcceptRemoteState())
        return;

    mPollReply = mNetwork->get(makeRequest(endpoint(QStringLiteral("/state"))));
    armRequestTimeout(mPollReply);
    connect(mPollReply, &QNetworkReply::finished, this, &CollabClient::onPollFinished);
}

void CollabClient::upload()
{
    if (!mJoined || !mEditor || mUploadReply)
        return;

    if (!mDeferredRemoteState.isEmpty())
    {
        if (mEditor->canAcceptRemoteState())
            mDeferredTimer->start(0);
        return;
    }

    // Never upload while the editor is in the middle of a gesture or an SCS
    // edit conversion.  Try again shortly; the local document remains intact.
    if (!mEditor->canAcceptRemoteState())
    {
        mUploadTimer->start(100);
        return;
    }

    const QByteArray editorState = mEditor->serializeDocument();
    if (editorState.isEmpty())
        return;

    QJsonObject patch;
    QString error;
    if (!CollabState::diffSnapshots(mServerState, editorState, &patch, &error))
    {
        emit errorOccurred(error);
        mPendingLocalChange = false;
        return;
    }
    if (CollabState::patchIsEmpty(patch))
    {
        mPendingLocalChange = false;
        return;
    }

    QNetworkRequest request = makeRequest(endpoint(QStringLiteral("/patch")));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    mUploadEditorState = editorState;
    mUploadSnapshotFallback = false;
    mUploadReply = mNetwork->post(request,
                                 QJsonDocument(patch).toJson(QJsonDocument::Compact));
    armRequestTimeout(mUploadReply);
    connect(mUploadReply, &QNetworkReply::finished, this, &CollabClient::onUploadFinished);
}

void CollabClient::uploadSnapshotFallback(const QByteArray &editorState)
{
    if (!mJoined || !mEditor)
        return;
    QNetworkRequest request = makeRequest(endpoint(QStringLiteral("/state")));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    mUploadSnapshotFallback = true;
    mUploadReply = mNetwork->post(request, editorState);
    armRequestTimeout(mUploadReply);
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

    QNetworkRequest request = makeRequest(endpoint(QStringLiteral("/cursor")));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    mCursorReply = mNetwork->post(request, json);
    armRequestTimeout(mCursorReply);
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
    const QNetworkReply::NetworkError netError = reply->error();
    const QByteArray body = reply->readAll();
    reply->deleteLater();
    if (status == 401)
    {
        failAuthentication(body);
        return;
    }
    if (netError != QNetworkReply::NoError &&
        netError != QNetworkReply::OperationCanceledError &&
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
        const QJsonObject response = QJsonDocument::fromJson(body).object();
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

void CollabClient::deferRemoteState(const QByteArray &state, int revision,
                                    const QByteArray &baseState)
{
    mDeferredRemoteState = state;
    mDeferredRevision = revision;
    mDeferredBaseState = baseState;
    mUploadTimer->stop();
    mDeferredTimer->start();
}

void CollabClient::onPollFinished()
{
    QNetworkReply *reply = mPollReply;
    mPollReply = 0;
    if (!reply)
        return;

    const int httpStatus = reply->attribute(
                QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QNetworkReply::NetworkError netError = reply->error();
    const QString errorString = reply->errorString();
    const QByteArray body = (netError == QNetworkReply::OperationCanceledError)
            ? QByteArray() : reply->readAll();
    reply->deleteLater();

    if (httpStatus == 401 || httpStatus == 403)
    {
        failAuthentication(body);
        return;
    }

    if (netError != QNetworkReply::NoError)
    {
        if (netError != QNetworkReply::OperationCanceledError)
            emit errorOccurred(errorString);
        return;
    }

    if (!mConnected)
    {
        mConnected = true;
        emit connected();
    }

    const QJsonDocument document = QJsonDocument::fromJson(body);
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

    const int revision = response.value("revision").toInt(mRevision);
    if (response.contains("state"))
    {
        const QByteArray state = response.value("state").toString().toUtf8();
        if (state.isEmpty())
            return;

        if (!mEditor)
            return;

        // A remote snapshot is already deferred.  Only a newer polled
        // revision may replace it; older snapshots must not regress it or
        // drop the deferred merge baseline.
        if (!mDeferredRemoteState.isEmpty())
        {
            if (revision > mDeferredRevision)
            {
                mDeferredRemoteState = state;
                mDeferredRevision = revision;
                if (mDeferredBaseState.isEmpty())
                    mDeferredBaseState = mServerState;
                mDeferredTimer->start();
            }
            return;
        }

        // An upload is in flight.  Its response carries the authoritative
        // merged document; do not advance mRevision here so the state is
        // fetched again if the upload fails.
        if (mUploadReply)
            return;

        if (!mEditor->canAcceptRemoteState())
        {
            deferRemoteState(state, revision, mServerState);
            return;
        }

        const bool hadPending = mPendingLocalChange;
        QByteArray merged = state;
        if (hadPending)
        {
            QJsonObject localPatch;
            const QByteArray editorState = mEditor->serializeDocument();
            if (CollabState::diffSnapshots(mServerState, editorState, &localPatch) &&
                !CollabState::patchIsEmpty(localPatch))
            {
                QByteArray mergedState;
                if (CollabState::applyPatch(state, localPatch, &mergedState))
                    merged = mergedState;
            }
        }

        if (!applyEditorState(merged))
        {
            if (mEditor && !mEditor->canAcceptRemoteState())
                deferRemoteState(state, revision, mServerState);
            // Otherwise leave mRevision unchanged so the state is retried.
            return;
        }

        mServerState = state;
        mRevision = revision;

        if (hadPending)
        {
            QJsonObject remaining;
            const QByteArray editorNow = mEditor->serializeDocument();
            if (CollabState::diffSnapshots(mServerState, editorNow, &remaining) &&
                CollabState::patchIsEmpty(remaining))
            {
                mPendingLocalChange = false;
            }
            else if (mJoined && !mUploadTimer->isActive())
            {
                mPendingLocalChange = true;
                mUploadTimer->start();
            }
        }
        return;
    }

    // No state in the response means the server revision matched `since`.
    // While an upload is in flight or a remote snapshot is deferred, the
    // authoritative revision is set by the deferred/upload response instead.
    if (response.contains("revision") && !mUploadReply && mDeferredRemoteState.isEmpty())
        mRevision = revision;
}

void CollabClient::onUploadFinished()
{
    QNetworkReply *reply = mUploadReply;
    mUploadReply = 0;
    if (!reply)
        return;

    const int httpStatus = reply->attribute(
                QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QNetworkReply::NetworkError netError = reply->error();
    const QString errorString = reply->errorString();
    const QByteArray body = (netError == QNetworkReply::OperationCanceledError)
            ? QByteArray() : reply->readAll();
    reply->deleteLater();

    if (httpStatus == 401 || httpStatus == 403)
    {
        failAuthentication(body);
        return;
    }

    // Compatibility with hosts that predate field-level patches.
    if ((httpStatus == 404 || httpStatus == 405) && !mUploadSnapshotFallback)
    {
        const QByteArray uploaded = mUploadEditorState;
        uploadSnapshotFallback(uploaded);
        return;
    }

    if (netError != QNetworkReply::NoError)
    {
        if (netError != QNetworkReply::OperationCanceledError)
            emit errorOccurred(errorString);

        // Retry later; the change is still pending.
        mUploadSnapshotFallback = false;
        mPendingLocalChange = true;
        if (mJoined)
            mUploadTimer->start(1200);
        return;
    }

    mUploadSnapshotFallback = false;
    const QByteArray uploadedEditorState = mUploadEditorState;
    mUploadEditorState.clear();

    const QJsonObject response = QJsonDocument::fromJson(body).object();
    const QByteArray serverState = response.value("state").toString().toUtf8();
    const int revision = response.value("revision").toInt(mRevision);
    if (serverState.isEmpty() || !mEditor)
    {
        mPendingLocalChange = true;
        if (mJoined)
            mUploadTimer->start(1200);
        return;
    }

    const QByteArray currentEditorState = mEditor->serializeDocument();
    const bool editorChangedDuringUpload = !uploadedEditorState.isEmpty() &&
            currentEditorState != uploadedEditorState;

    if (!mEditor->canAcceptRemoteState())
    {
        deferRemoteState(serverState, revision, uploadedEditorState);
        mPendingLocalChange = true;
        return;
    }

    QByteArray merged = serverState;
    QJsonObject afterPatch;
    bool hasAfterPatch = false;
    if (editorChangedDuringUpload &&
        CollabState::diffSnapshots(uploadedEditorState, currentEditorState, &afterPatch) &&
        !CollabState::patchIsEmpty(afterPatch))
    {
        QByteArray mergedState;
        if (CollabState::applyPatch(serverState, afterPatch, &mergedState))
        {
            merged = mergedState;
            hasAfterPatch = true;
        }
    }

    if (!applyEditorState(merged))
    {
        if (mEditor && !mEditor->canAcceptRemoteState())
            deferRemoteState(serverState, revision, uploadedEditorState);
        mPendingLocalChange = true;
        if (mJoined)
            mUploadTimer->start(1200);
        return;
    }

    mDeferredRemoteState.clear();
    mDeferredBaseState.clear();
    mDeferredRevision = -1;
    mDeferredTimer->stop();
    mServerState = serverState;
    mRevision = revision;

    if (hasAfterPatch)
    {
        mPendingLocalChange = true;
        mUploadTimer->start();
        return;
    }

    QJsonObject remaining;
    if (CollabState::diffSnapshots(mServerState, mEditor->serializeDocument(), &remaining) &&
        CollabState::patchIsEmpty(remaining))
    {
        mPendingLocalChange = false;
    }
    else
    {
        mPendingLocalChange = true;
        mUploadTimer->start();
    }
}

bool CollabClient::applyEditorState(const QByteArray &state)
{
    if (!mEditor || state.isEmpty())
        return false;

    const QByteArray current = mEditor->serializeDocument();
    if (current == state)
        return true;
    QJsonObject patch;
    if (CollabState::diffSnapshots(current, state, &patch) &&
        CollabState::patchIsEmpty(patch))
        return true;

    if (!mEditor->canAcceptRemoteState())
        return false;

    // Replacing the local document emits ContentChanged; do not echo it back.
    mApplyingRemote = true;
    const bool ok = mEditor->deserializeDocument(state);
    mApplyingRemote = false;
    emit stateApplied(ok);
    return ok;
}

void CollabClient::tryApplyDeferredState()
{
    if (mDeferredRemoteState.isEmpty())
        return;
    if (!mJoined || !mEditor)
    {
        mDeferredRemoteState.clear();
        mDeferredBaseState.clear();
        mDeferredRevision = -1;
        return;
    }
    if (!mEditor->canAcceptRemoteState())
    {
        mDeferredTimer->start();
        return;
    }

    const QByteArray remote = mDeferredRemoteState;
    const int revision = mDeferredRevision;
    const QByteArray base = mDeferredBaseState.isEmpty() ? mServerState
                                                         : mDeferredBaseState;
    const QByteArray editorState = mEditor->serializeDocument();

    QByteArray merged = remote;
    QJsonObject localPatch;
    if (CollabState::diffSnapshots(base, editorState, &localPatch) &&
        !CollabState::patchIsEmpty(localPatch))
    {
        QByteArray mergedState;
        if (CollabState::applyPatch(remote, localPatch, &mergedState))
            merged = mergedState;
    }

    if (!applyEditorState(merged))
    {
        if (mEditor && !mEditor->canAcceptRemoteState())
        {
            mDeferredTimer->start();
            return;
        }
        // The remote snapshot could not be parsed; drop it and let the next
        // poll fetch it again (mRevision was never advanced).
        mDeferredRemoteState.clear();
        mDeferredBaseState.clear();
        mDeferredRevision = -1;
        return;
    }

    mDeferredRemoteState.clear();
    mDeferredBaseState.clear();
    mDeferredRevision = -1;
    mServerState = remote;
    if (revision >= 0)
        mRevision = revision;

    QJsonObject remaining;
    const QByteArray editorNow = mEditor->serializeDocument();
    if (CollabState::diffSnapshots(mServerState, editorNow, &remaining) &&
        CollabState::patchIsEmpty(remaining))
    {
        mPendingLocalChange = false;
    }
    else
    {
        mPendingLocalChange = true;
        if (mJoined)
            mUploadTimer->start();
    }
}
