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

} // namespace

CollabClient::CollabClient(QObject *parent)
    : QObject(parent)
    , mNetwork(new QNetworkAccessManager(this))
    , mPollTimer(new QTimer(this))
    , mUploadTimer(new QTimer(this))
    , mCursorTimer(new QTimer(this))
    , mPollReply(0)
    , mUploadReply(0)
    , mCursorReply(0)
    , mRevision(-1)
    , mApplyingRemote(false)
    , mJoined(false)
    , mConnected(false)
    , mPendingLocalChange(false)
    , mCursorUnsupported(false)
    , mLastCursorSentMs(0)
    , mEditor(0)
{
    mPollTimer->setInterval(750);
    mPollTimer->setSingleShot(false);
    connect(mPollTimer, &QTimer::timeout, this, &CollabClient::poll);

    mUploadTimer->setInterval(180);
    mUploadTimer->setSingleShot(true);
    connect(mUploadTimer, &QTimer::timeout, this, &CollabClient::upload);

    mCursorTimer->setInterval(250);
    connect(mCursorTimer, &QTimer::timeout, this, &CollabClient::sendCursor);
}

CollabClient::~CollabClient()
{
    leave();
}

bool CollabClient::join(const QUrl &serverUrl, const QString &code, const QString &name,
                        EditorInterface *editor, QString *error)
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
    mRevision = -1;
    mLastSent.clear();
    mLastCursorBody.clear();
    mLastCursorSentMs = 0;
    mCursorUnsupported = false;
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
    if (state.isEmpty() || state == mLastSent)
        return;

    // A remote snapshot must not overwrite a local edit that has not been
    // published yet.
    mPendingLocalChange = true;
    mUploadTimer->start();
}

QUrl CollabClient::endpoint(const QString &path) const
{
    QUrl url = mBaseUrl;
    url.setPath(path);

    QUrlQuery query;
    query.addQueryItem("code", mCode);
    query.addQueryItem("name", mName);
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

    mPollReply = mNetwork->get(QNetworkRequest(endpoint(QStringLiteral("/state"))));
    connect(mPollReply, &QNetworkReply::finished, this, &CollabClient::onPollFinished);
}

void CollabClient::upload()
{
    if (!mJoined || !mEditor || mUploadReply)
        return;

    const QByteArray state = mEditor->serializeDocument();
    if (state.isEmpty() || state == mLastSent)
        return;

    QNetworkRequest request(endpoint(QStringLiteral("/state")));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    mLastSent = state;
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
    if (reply->error() != QNetworkReply::NoError &&
        reply->error() != QNetworkReply::OperationCanceledError &&
        (status == 403 || status == 404 || status == 405))
    {
        // Older hosts do not implement /cursor.  Keep document syncing and
        // stop wasting requests.
        mCursorUnsupported = true;
        mCursorTimer->stop();
    }
    reply->deleteLater();
}

void CollabClient::onPollFinished()
{
    QNetworkReply *reply = mPollReply;
    mPollReply = 0;
    if (!reply)
        return;

    reply->deleteLater();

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
    if (response.contains("state") && !mPendingLocalChange)
    {
        const QByteArray state = response.value("state").toString().toUtf8();
        applyServerState(state);
    }

    if (response.contains("revision"))
        mRevision = response.value("revision").toInt();
}

void CollabClient::onUploadFinished()
{
    QNetworkReply *reply = mUploadReply;
    mUploadReply = 0;
    if (!reply)
        return;

    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError)
    {
        if (reply->error() != QNetworkReply::OperationCanceledError)
            emit errorOccurred(reply->errorString());

        // Retry later; mLastSent must be invalidated so notifyLocalChange()
        // and upload() consider the change still pending.
        mLastSent.clear();
        if (mJoined)
            mUploadTimer->start(1200);
        return;
    }

    mPendingLocalChange = false;

    const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
    const QJsonObject response = document.object();
    if (response.contains("state"))
    {
        const QByteArray state = response.value("state").toString().toUtf8();
        if (state != mLastSent)
            applyServerState(state);
    }

    if (response.contains("revision"))
        mRevision = response.value("revision").toInt();
}

bool CollabClient::applyServerState(const QByteArray &state)
{
    if (!mEditor || state.isEmpty())
        return false;

    if (state == mLastSent)
        return true;

    // Replacing the local document emits ContentChanged; do not echo it back.
    mApplyingRemote = true;
    const bool ok = mEditor->deserializeDocument(state);
    mApplyingRemote = false;

    if (ok)
    {
        mLastSent = state;
        emit stateApplied(true);
    }
    else
        emit stateApplied(false);

    return ok;
}
