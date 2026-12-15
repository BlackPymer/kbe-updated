/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "collabserver.h"

#include "interfaces/editorinterface.h"

#include <QDateTime>
#include <QHostAddress>
#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>

namespace {

const int kCursorTimeoutMs = 6000;

QString randomCode()
{
    static const char alphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    QString code;
    for (int i = 0; i < 6; ++i)
        code.append(alphabet[QRandomGenerator::global()->bounded(int(sizeof(alphabet) - 1))]);
    return code;
}

QMap<QString, QJsonObject> objectsByUid(const QJsonObject &root)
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

QByteArray mergeSnapshots(const QByteArray &baselineBytes,
                          const QByteArray &incomingBytes,
                          const QByteArray &targetBytes,
                          QString *error)
{
    const QJsonDocument incomingDoc = QJsonDocument::fromJson(incomingBytes);
    const QJsonDocument targetDoc = QJsonDocument::fromJson(targetBytes);
    const QJsonDocument baselineDoc = QJsonDocument::fromJson(baselineBytes);
    if (!incomingDoc.isObject() || !targetDoc.isObject() || !baselineDoc.isObject())
    {
        if (error)
            *error = QObject::tr("Malformed collaboration snapshot");
        return QByteArray();
    }

    QJsonObject targetRoot = targetDoc.object();
    if (targetRoot.value("format").toString() != QStringLiteral("kbe-state") ||
        !targetRoot.value("objects").isArray())
    {
        if (error)
            *error = QObject::tr("Unsupported collaboration snapshot");
        return QByteArray();
    }

    QMap<QString, QJsonObject> targetObjects = objectsByUid(targetRoot);
    const QMap<QString, QJsonObject> incomingObjects =
            objectsByUid(incomingDoc.object());
    const QMap<QString, QJsonObject> baselineObjects =
            objectsByUid(baselineDoc.object());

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

CollabServer::CollabServer(QObject *parent)
    : QObject(parent)
    , mServer(new QTcpServer(this))
    , mDiscoverySocket(0)
    , mAnnounceTimer(0)
    , mDiscoverable(true)
    , mCursorTimer(new QTimer(this))
    , mCode(randomCode())
    , mPartyName(tr("KBE Live session"))
    , mRevision(0)
    , mApplyingRemote(false)
    , mApplyPending(false)
    , mEditor(0)
{
    mApplyTimer = new QTimer(this);
    mApplyTimer->setSingleShot(true);
    connect(mApplyTimer, &QTimer::timeout, this, [this]() { applyPendingState(); });
    connect(mServer, &QTcpServer::newConnection, this, &CollabServer::onNewConnection);
    mCursorTimer->setInterval(100);
    connect(mCursorTimer, &QTimer::timeout, this, &CollabServer::pollPresence);
}

CollabServer::~CollabServer()
{
    stop();
}

bool CollabServer::start(quint16 port, QString *error)
{
    if (mServer->isListening())
        return true;

    if (mCode.isEmpty())
        mCode = randomCode();

    if (!mServer->listen(QHostAddress::Any, port))
    {
        if (error)
            *error = mServer->errorString();
        return false;
    }

    mRevision = 0;
    mState = currentState();
    mHostBaseline = mState;
    mApplyPending = false;
    if (mApplyTimer)
        mApplyTimer->stop();
    mPeerBaselines.clear();
    mPeers.clear();
    clearPresence();
    mCursorTimer->start();
    pollPresence();

    // UDP beacon: lets people on the same LAN find the party without typing
    // an IP address.  It is only a broadcast on the local network; no data
    // ever leaves it.
    if (mDiscoverable)
    {
        if (!mDiscoverySocket)
        {
            mDiscoverySocket = new QUdpSocket(this);
            mAnnounceTimer = new QTimer(this);
            mAnnounceTimer->setInterval(1500);
            connect(mAnnounceTimer, &QTimer::timeout, this, &CollabServer::announce);
        }

        if (!mDiscoverySocket->state())
        {
            mDiscoverySocket->bind(QHostAddress::AnyIPv4, discoveryPort(),
                                   QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint);
        }

        if (mDiscoverySocket->state())
        {
            mAnnounceTimer->start();
            announce();
        }
    }

    emit logMessage(tr("Live session started on port %1 (code %2)")
                    .arg(mServer->serverPort()).arg(mCode));
    return true;
}

void CollabServer::stop()
{
    if (mAnnounceTimer)
        mAnnounceTimer->stop();

    if (mDiscoverySocket)
    {
        mDiscoverySocket->close();
    }

    for (QTcpSocket *socket : mBuffers.keys())
        socket->abort();
    mBuffers.clear();

    if (mServer->isListening())
        mServer->close();

    mPeerBaselines.clear();
    mPeers.clear();
    mCursorTimer->stop();
    mApplyPending = false;
    if (mApplyTimer)
        mApplyTimer->stop();
    mEditor = 0;
    clearPresence();
}

void CollabServer::setDiscoverable(bool enabled)
{
    mDiscoverable = enabled;
    if (!enabled)
    {
        if (mAnnounceTimer)
            mAnnounceTimer->stop();
        if (mDiscoverySocket)
            mDiscoverySocket->close();
    }
    else if (isRunning())
    {
        // Restart the beacon without touching the TCP session.
        if (mDiscoverySocket && mAnnounceTimer)
        {
            if (!mDiscoverySocket->state())
                mDiscoverySocket->bind(QHostAddress::AnyIPv4, discoveryPort(),
                                       QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint);
            mAnnounceTimer->start();
            announce();
        }
    }
}

bool CollabServer::isDiscoverable() const
{
    return mDiscoverable && mDiscoverySocket &&
            mDiscoverySocket->state() == QAbstractSocket::BoundState;
}

quint16 CollabServer::discoveryPort()
{
    return 45454;
}

void CollabServer::announce()
{
    if (!mDiscoverySocket || mDiscoverySocket->state() != QAbstractSocket::BoundState ||
        !mServer->isListening())
        return;

    QJsonObject beacon;
    beacon["kbe"] = 2;
    beacon["name"] = mPartyName;
    beacon["port"] = int(port());
    beacon["code"] = mCode;
    beacon["host"] = QHostInfo::localHostName();
    beacon["address"] = preferredAddress();
    beacon["revision"] = mRevision;

    const QByteArray datagram = QJsonDocument(beacon).toJson(QJsonDocument::Compact);

    QList<QHostAddress> targets;
    targets.append(QHostAddress(QHostAddress::Broadcast));

    for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces())
    {
        if (!(iface.flags() & QNetworkInterface::IsUp) ||
            !(iface.flags() & QNetworkInterface::IsRunning) ||
            (iface.flags() & QNetworkInterface::IsLoopBack))
            continue;

        for (const QNetworkAddressEntry &entry : iface.addressEntries())
        {
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol)
                continue;
            if (entry.netmask().isNull())
                continue;

            const quint32 ip = entry.ip().toIPv4Address();
            const quint32 mask = entry.netmask().toIPv4Address();
            const quint32 broadcast = ip | ~mask;
            targets.append(QHostAddress(broadcast));
        }
    }

    QList<QHostAddress> uniqueTargets;
    for (const QHostAddress &target : targets)
        if (!uniqueTargets.contains(target))
            uniqueTargets.append(target);

    for (const QHostAddress &target : uniqueTargets)
        mDiscoverySocket->writeDatagram(datagram, target, discoveryPort());
}

bool CollabServer::isRunning() const
{
    return mServer->isListening();
}

quint16 CollabServer::port() const
{
    return mServer->isListening() ? mServer->serverPort() : 0;
}

QString CollabServer::code() const
{
    return mCode;
}

void CollabServer::setCode(const QString &code)
{
    mCode = code.trimmed().toUpper();
}

QString CollabServer::password() const
{
    return mPassword;
}

void CollabServer::setPassword(const QString &password)
{
    mPassword = password;
}

QString CollabServer::preferredAddress() const
{
    // Prefer a classic LAN address over container / VPN / CGNAT addresses.
    // This keeps the invite link useful on machines with Docker, Tailscale,
    // libvirt or multiple NICs.
    const auto score = [](const QHostAddress &address) {
        const quint32 ip = address.toIPv4Address();
        if ((ip & 0xffff0000u) == 0xc0a80000u) return 0; // 192.168/16
        if ((ip & 0xff000000u) == 0x0a000000u) return 1; // 10/8
        if ((ip & 0xfff00000u) == 0xac100000u) return 2; // 172.16/12
        if ((ip & 0xffc00000u) == 0x64400000u) return 5; // 100.64/10 (CGNAT/VPN)
        if ((ip & 0xffff0000u) == 0xa9fe0000u) return 9; // link-local
        return 3;
    };

    QHostAddress best;
    int bestScore = 100;
    for (const QHostAddress &address : QNetworkInterface::allAddresses())
    {
        if (address.isLoopback() || address.protocol() != QAbstractSocket::IPv4Protocol)
            continue;
        const int current = score(address);
        if (current < bestScore)
        {
            best = address;
            bestScore = current;
        }
    }

    return best.isNull() ? QStringLiteral("127.0.0.1") : best.toString();
}

QStringList CollabServer::localUrls() const
{
    QStringList urls;
    if (!mServer->isListening())
        return urls;

    const quint16 serverPort = port();
    const QString preferred = preferredAddress();
    urls.append(QString("http://%1:%2").arg(preferred).arg(serverPort));

    for (const QHostAddress &address : QNetworkInterface::allAddresses())
    {
        if (address.isLoopback() || address.protocol() != QAbstractSocket::IPv4Protocol)
            continue;
        urls.append(QString("http://%1:%2").arg(address.toString()).arg(serverPort));
    }

    urls.removeDuplicates();
    // Put the loopback address last: the first entry is what we share.
    urls.append(QString("http://127.0.0.1:%1").arg(serverPort));
    return urls;
}

QString CollabServer::joinUrl() const
{
    const QStringList urls = localUrls();
    if (urls.isEmpty())
        return QString();
    return QString("%1/join?code=%2").arg(urls.first(), mCode);
}

QString CollabServer::partyName() const
{
    return mPartyName;
}

void CollabServer::setPartyName(const QString &name)
{
    mPartyName = name;
}

void CollabServer::setEditor(EditorInterface *editor)
{
    mEditor = editor;
    mState = currentState();
    mHostBaseline = mState;
    mApplyPending = false;
    if (mApplyTimer)
        mApplyTimer->stop();
    if (isRunning() && !mCursorTimer->isActive())
        mCursorTimer->start();
    pollPresence();
}

void CollabServer::setLocalName(const QString &name)
{
    const QString cleaned = name.trimmed();
    if (mLocalName == cleaned)
        return;
    if (!mLocalName.isEmpty())
    {
        mCursorStates.remove(mLocalName);
        mCursorUpdated.remove(mLocalName);
    }
    mLocalName = cleaned.isEmpty() ? tr("Host") : cleaned;
    pollPresence();
}

QString CollabServer::localName() const
{
    return mLocalName.isEmpty() ? tr("Host") : mLocalName;
}

QVector<CollaborationCursor> CollabServer::collaborationCursors() const
{
    QVector<CollaborationCursor> result;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (auto it = mCursorStates.constBegin(); it != mCursorStates.constEnd(); ++it)
    {
        const QDateTime updated = mCursorUpdated.value(it.key());
        if (!it.value().visible || updated.msecsTo(now) > kCursorTimeoutMs)
            continue;
        result.append(it.value());
    }
    std::sort(result.begin(), result.end(),
              [](const CollaborationCursor &a, const CollaborationCursor &b) {
                  return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
              });
    return result;
}

void CollabServer::pollPresence()
{
    const QDateTime now = QDateTime::currentDateTimeUtc();

    if (mEditor)
    {
        CollaborationCursor cursor;
        if (mEditor->localCollaborationCursor(&cursor))
        {
            cursor.name = localName();
            cursor.color = colorForName(cursor.name);
            mCursorStates[cursor.name] = cursor;
            mCursorUpdated[cursor.name] = now;
        }
    }

    for (auto it = mCursorUpdated.begin(); it != mCursorUpdated.end(); )
    {
        if (it.value().msecsTo(now) > kCursorTimeoutMs)
        {
            mCursorStates.remove(it.key());
            it = mCursorUpdated.erase(it);
        }
        else
            ++it;
    }

    broadcastCursors();
}

QColor CollabServer::colorForName(const QString &name)
{
    if (mCursorColors.contains(name))
        return mCursorColors.value(name);

    // A curated palette instead of a raw hue: yellow and other very light
    // colours disappear on the canvas, especially in the dark theme.
    static const QVector<QColor> palette = {
        QColor(QStringLiteral("#ff3d71")), // pink
        QColor(QStringLiteral("#ff7a18")), // orange
        QColor(QStringLiteral("#00c2ff")), // cyan
        QColor(QStringLiteral("#2f7bff")), // blue
        QColor(QStringLiteral("#8b5cf6")), // violet
        QColor(QStringLiteral("#d946ef")), // magenta
        QColor(QStringLiteral("#14b8a6")), // teal
        QColor(QStringLiteral("#22c55e")), // green
        QColor(QStringLiteral("#ef4444")), // red
        QColor(QStringLiteral("#06b6d4"))  // deep cyan
    };

    QVector<QColor> available;
    for (const QColor &candidate : palette)
        if (!mCursorColors.values().contains(candidate))
            available.append(candidate);

    QColor chosen;
    if (!available.isEmpty())
        chosen = available.at(QRandomGenerator::global()->bounded(available.size()));
    else
    {
        // More participants than palette entries: pick any non-yellow hue.
        int hue = 0;
        do {
            hue = QRandomGenerator::global()->bounded(360);
        } while (hue >= 35 && hue <= 80);
        chosen = QColor::fromHsv(hue, 220, 235);
    }

    mCursorColors.insert(name, chosen);
    return chosen;
}

void CollabServer::broadcastCursors()
{
    const QVector<CollaborationCursor> current = collaborationCursors();
    if (current == mLastCursors)
        return;
    mLastCursors = current;
    emit cursorsChanged(current);
}

void CollabServer::clearPresence()
{
    mCursorStates.clear();
    mCursorUpdated.clear();
    mCursorColors.clear();
    if (!mLastCursors.isEmpty())
    {
        mLastCursors.clear();
        emit cursorsChanged(QVector<CollaborationCursor>());
    }
}

EditorInterface *CollabServer::editor() const
{
    return mEditor;
}

void CollabServer::notifyLocalChange()
{
    if (mApplyingRemote || !mEditor)
        return;

    const QByteArray state = mEditor->serializeDocument();
    if (state.isEmpty())
        return;
    if (state == mState)
    {
        if (mApplyPending)
        {
            mApplyPending = false;
            if (mApplyTimer)
                mApplyTimer->stop();
        }
        mHostBaseline = mState;
        return;
    }

    const QByteArray local = state;
    const QByteArray merged = mergeSnapshots(mHostBaseline, local, mState, 0);
    mState = merged.isEmpty() ? local : merged;
    ++mRevision;

    if (mState == local)
    {
        // The local editor already contains the merged document.
        mHostBaseline = mState;
        mApplyPending = false;
        if (mApplyTimer)
            mApplyTimer->stop();
        return;
    }

    // Merged remote changes have to be applied to the host editor, but this
    // method is often called from QUndoStack::indexChanged() while a command
    // is still being pushed.  Never rebuild the scene synchronously there;
    // defer until the current event handler has finished.
    mApplyPending = true;
    scheduleApply(0);
}

void CollabServer::scheduleApply(int delayMs)
{
    if (!mApplyTimer)
    {
        mApplyTimer = new QTimer(this);
        mApplyTimer->setSingleShot(true);
        connect(mApplyTimer, &QTimer::timeout, this, [this]() { applyPendingState(); });
    }
    mApplyTimer->start(delayMs);
}

void CollabServer::applyPendingState()
{
    if (!mEditor || !mApplyPending)
        return;
    if (!mEditor->canAcceptRemoteState())
    {
        scheduleApply(125);
        return;
    }

    const QByteArray target = mState;
    mApplyPending = false;
    mApplyingRemote = true;
    const bool ok = mEditor->deserializeDocument(target);
    mApplyingRemote = false;
    if (ok)
    {
        mHostBaseline = target;
        emit stateApplied(true);
    }
    else
        emit stateApplied(false);
}

QStringList CollabServer::participants() const
{
    QStringList result;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (auto it = mPeers.constBegin(); it != mPeers.constEnd(); ++it)
    {
        if (it.value().secsTo(now) < 15)
            result.append(it.key());
    }
    result.removeDuplicates();
    result.sort(Qt::CaseInsensitive);
    return result;
}

void CollabServer::onNewConnection()
{
    while (mServer->hasPendingConnections())
    {
        QTcpSocket *socket = mServer->nextPendingConnection();
        mBuffers[socket] = QByteArray();

        connect(socket, &QTcpSocket::readyRead, this, &CollabServer::onReadyRead);
        connect(socket, &QTcpSocket::disconnected, this, [this, socket]() {
            mBuffers.remove(socket);
            socket->deleteLater();
        });
    }
}

void CollabServer::onReadyRead()
{
    QTcpSocket *socket = qobject_cast<QTcpSocket*>(sender());
    if (!socket)
        return;

    QByteArray &buffer = mBuffers[socket];
    buffer.append(socket->readAll());

    const int headerEnd = buffer.indexOf("\r\n\r\n");
    if (headerEnd < 0)
    {
        if (buffer.size() > 1024 * 1024)
            socket->abort();
        return;
    }

    const QMap<QString, QByteArray> headers = parseHeaders(buffer.left(headerEnd));
    const int contentLength = headers.value("content-length", "0").toInt();
    if (contentLength < 0 || contentLength > 32 * 1024 * 1024)
    {
        sendResponse(socket, 413, "text/plain", "Snapshot too large");
        return;
    }
    if (buffer.size() < headerEnd + 4 + contentLength)
        return;

    Request request = parseRequest(buffer);
    request.body = buffer.mid(headerEnd + 4, contentLength);
    request.host = headers.value("host");
    buffer.clear();

    handleRequest(socket, request);
}

CollabServer::Request CollabServer::parseRequest(const QByteArray &data)
{
    Request request;
    const QByteArray firstLine = data.left(data.indexOf("\r\n"));
    const QList<QByteArray> parts = firstLine.split(' ');
    if (parts.size() >= 2)
    {
        request.method = parts.at(0).trimmed().toUpper();
        const QByteArray target = parts.at(1).trimmed();
        const int queryPos = target.indexOf('?');
        if (queryPos >= 0)
        {
            request.path = target.left(queryPos);
            request.query = target.mid(queryPos + 1);
        }
        else
            request.path = target;
    }
    return request;
}

QMap<QString, QByteArray> CollabServer::parseHeaders(const QByteArray &data)
{
    QMap<QString, QByteArray> headers;
    const QList<QByteArray> lines = data.split('\n');
    for (int i = 1; i < lines.size(); ++i)
    {
        const QByteArray line = lines.at(i).trimmed();
        const int colon = line.indexOf(':');
        if (colon <= 0)
            continue;
        headers[line.left(colon).trimmed().toLower()] = line.mid(colon + 1).trimmed();
    }
    return headers;
}

void CollabServer::handleRequest(QTcpSocket *socket, const Request &request)
{
    const QUrl url(QString::fromLatin1("http://localhost") + QString::fromLatin1(request.path)
                   + (request.query.isEmpty() ? QString()
                                              : QStringLiteral("?") + QString::fromLatin1(request.query)));
    const QUrlQuery query(url);
    const QString providedCode = query.queryItemValue("code").trimmed().toUpper();
    const QString name = query.queryItemValue("name").trimmed();
    const QString providedPassword = query.queryItemValue("password");

    const bool passwordOk = mPassword.isEmpty() || providedPassword == mPassword;
    const QByteArray passwordError = mPassword.isEmpty() || providedPassword == mPassword
            ? QByteArray()
            : (providedPassword.isEmpty()
               ? QByteArrayLiteral("{\"error\":\"password required\"}")
               : QByteArrayLiteral("{\"error\":\"invalid password\"}"));

    if (!name.isEmpty() && passwordOk)
    {
        const bool isNew = !mPeers.contains(name);
        mPeers[name] = QDateTime::currentDateTimeUtc();
        if (isNew)
            emit participantsChanged();
    }

    if (request.path == "/" || request.path == "/join")
    {
        sendResponse(socket, 200, "text/html; charset=utf-8",
                     buildJoinPage(QString::fromLatin1(request.host)));
        return;
    }

    if (request.path == "/info")
    {
        if (!mCode.isEmpty() && providedCode != mCode)
        {
            sendResponse(socket, 403, "application/json", "{\"error\":\"invalid code\"}");
            return;
        }
        if (!passwordError.isEmpty())
        {
            sendResponse(socket, 401, "application/json", passwordError);
            return;
        }

        QJsonObject info;
        info["name"] = mPartyName;
        info["code"] = mCode;
        info["revision"] = mRevision;
        info["locked"] = !mPassword.isEmpty();
        info["participants"] = QJsonArray::fromStringList(participants());
        sendResponse(socket, 200, "application/json",
                     QJsonDocument(info).toJson(QJsonDocument::Compact));
        return;
    }

    if (!mCode.isEmpty() && providedCode != mCode)
    {
        sendResponse(socket, 403, "application/json", "{\"error\":\"invalid code\"}");
        return;
    }
    if (!passwordError.isEmpty())
    {
        sendResponse(socket, 401, "application/json", passwordError);
        return;
    }

    if (request.path == "/cursor")
    {
        if (request.method != "POST" || name.isEmpty())
        {
            sendResponse(socket, request.method == "POST" ? 400 : 405,
                         "application/json", "{\"error\":\"name required\"}");
            return;
        }

        const QJsonDocument document = QJsonDocument::fromJson(request.body);
        const QJsonObject body = document.object();
        CollaborationCursor cursor;
        cursor.name = name;
        cursor.color = colorForName(name);
        cursor.visible = body.value("visible").toBool(true);
        cursor.inText = body.value("in_text").toBool(false);
        cursor.textPosition = body.value("text").toInt(-1);
        const double x = body.value("x").toDouble(0.0);
        const double y = body.value("y").toDouble(0.0);
        if (!qIsFinite(x) || !qIsFinite(y))
            cursor.visible = false;
        cursor.scenePosition = QPointF(x, y);

        mCursorStates[name] = cursor;
        mCursorUpdated[name] = QDateTime::currentDateTimeUtc();
        broadcastCursors();

        QJsonObject response;
        response["ok"] = true;
        response["color"] = cursor.color.name();
        response["cursors"] = cursorsJson();
        sendResponse(socket, 200, "application/json",
                     QJsonDocument(response).toJson(QJsonDocument::Compact));
        return;
    }

    if (request.path != "/state")
    {
        sendResponse(socket, 404, "text/plain", "Not found");
        return;
    }

    if (request.method == "GET")
    {
        int since = -1;
        if (query.hasQueryItem("since"))
            since = query.queryItemValue("since").toInt();
        if (!name.isEmpty())
            mPeerBaselines[name] = mState;

        QJsonObject response;
        response["revision"] = mRevision;
        response["participants"] = QJsonArray::fromStringList(participants());
        response["cursors"] = cursorsJson();

        if (since != mRevision && !mState.isEmpty())
        {
            response["state"] = QString::fromUtf8(mState);
            response["full"] = true;
        }
        else
            response["unchanged"] = true;

        sendResponse(socket, 200, "application/json",
                     QJsonDocument(response).toJson(QJsonDocument::Compact));
        return;
    }

    if (request.method == "POST")
    {
        QString error;
        const QByteArray merged = mergePeerState(name, request.body, &error);
        if (merged.isEmpty())
        {
            QJsonObject response;
            response["error"] = error;
            sendResponse(socket, 400, "application/json",
                         QJsonDocument(response).toJson(QJsonDocument::Compact));
            return;
        }

        QJsonObject response;
        response["revision"] = mRevision;
        response["state"] = QString::fromUtf8(merged);
        response["participants"] = QJsonArray::fromStringList(participants());
        response["cursors"] = cursorsJson();
        sendResponse(socket, 200, "application/json",
                     QJsonDocument(response).toJson(QJsonDocument::Compact));
        return;
    }

    sendResponse(socket, 405, "text/plain", "Method not allowed");
}

QJsonArray CollabServer::cursorsJson() const
{
    QJsonArray result;
    for (const CollaborationCursor &cursor : collaborationCursors())
    {
        QJsonObject item;
        item["name"] = cursor.name;
        item["color"] = cursor.color.name();
        item["x"] = cursor.scenePosition.x();
        item["y"] = cursor.scenePosition.y();
        item["text"] = cursor.textPosition;
        item["in_text"] = cursor.inText;
        result.append(item);
    }
    return result;
}

void CollabServer::sendResponse(QTcpSocket *socket, int status, const QByteArray &contentType,
                                const QByteArray &body)
{
    const char *reason = "OK";
    if (status == 400)
        reason = "Bad Request";
    else if (status == 401)
        reason = "Unauthorized";
    else if (status == 403)
        reason = "Forbidden";
    else if (status == 404)
        reason = "Not Found";
    else if (status == 405)
        reason = "Method Not Allowed";

    QByteArray response;
    response += "HTTP/1.1 " + QByteArray::number(status) + " " + reason + "\r\n";
    response += "Content-Type: " + contentType + "\r\n";
    response += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    response += "Cache-Control: no-store\r\n";
    response += "Access-Control-Allow-Origin: *\r\n";
    response += "Connection: close\r\n\r\n";
    response += body;

    socket->write(response);
    socket->disconnectFromHost();
}

QByteArray CollabServer::currentState() const
{
    if (mEditor)
    {
        const QByteArray state = mEditor->serializeDocument();
        if (!state.isEmpty())
            return state;
    }
    return mState;
}

QByteArray CollabServer::mergePeerState(const QString &name, const QByteArray &snapshot,
                                        QString *error)
{
    QJsonParseError parseError;
    const QJsonDocument incomingDoc = QJsonDocument::fromJson(snapshot, &parseError);
    if (parseError.error != QJsonParseError::NoError || !incomingDoc.isObject())
    {
        if (error)
            *error = tr("Malformed snapshot: %1").arg(parseError.errorString());
        return QByteArray();
    }

    const QJsonObject incomingRoot = incomingDoc.object();
    if (incomingRoot.value("format").toString() != QStringLiteral("kbe-state"))
    {
        if (error)
            *error = tr("Unsupported snapshot format");
        return QByteArray();
    }

    QByteArray hostBytes = mState;
    if (hostBytes.isEmpty())
        hostBytes = currentState();
    QJsonParseError hostError;
    QJsonObject hostRoot = QJsonDocument::fromJson(hostBytes, &hostError).object();
    if (hostRoot.isEmpty())
    {
        hostRoot["format"] = "kbe-state";
        hostRoot["version"] = 2;
        hostRoot["objects"] = QJsonArray();
    }

    QMap<QString, QJsonObject> hostObjects = objectsByUid(hostRoot);
    const QMap<QString, QJsonObject> incomingObjects = objectsByUid(incomingRoot);

    QByteArray baselineBytes = mPeerBaselines.value(name);
    const bool firstPublish = baselineBytes.isEmpty();
    if (firstPublish)
    {
        // First publish from this peer: compare against the host state.  This
        // keeps objects that the peer has not touched (they are equal) and
        // applies only real differences.
        baselineBytes = hostBytes;
    }

    QJsonObject baselineRoot = QJsonDocument::fromJson(baselineBytes, &hostError).object();
    const QMap<QString, QJsonObject> baselineObjects = objectsByUid(baselineRoot);

    for (auto it = incomingObjects.constBegin(); it != incomingObjects.constEnd(); ++it)
    {
        const QJsonObject baselineObject = baselineObjects.value(it.key());
        if (!baselineObjects.contains(it.key()) || baselineObject != it.value())
            hostObjects[it.key()] = it.value();
    }

    // Only honour deletions after the peer has received a baseline.  A very
    // early first POST (before the initial GET completes) must not wipe the
    // host document just because the client had not downloaded it yet.
    if (!firstPublish)
    {
        for (auto it = baselineObjects.constBegin(); it != baselineObjects.constEnd(); ++it)
        {
            if (!incomingObjects.contains(it.key()))
                hostObjects.remove(it.key());
        }
    }

    QJsonArray objects;
    for (const QJsonObject &object : hostObjects)
        objects.append(object);
    hostRoot["objects"] = objects;

    const QByteArray merged = QJsonDocument(hostRoot).toJson(QJsonDocument::Compact);
    mPeerBaselines[name] = snapshot;
    mState = merged;
    ++mRevision;

    if (mEditor)
    {
        if (mEditor->serializeDocument() == merged)
        {
            mHostBaseline = merged;
            mApplyPending = false;
            if (mApplyTimer)
                mApplyTimer->stop();
            emit stateApplied(true);
        }
        else if (mEditor->canAcceptRemoteState())
        {
            mApplyingRemote = true;
            const bool ok = mEditor->deserializeDocument(merged);
            mApplyingRemote = false;
            if (ok)
            {
                mHostBaseline = merged;
                mApplyPending = false;
                if (mApplyTimer)
                    mApplyTimer->stop();
            }
            emit stateApplied(ok);
        }
        else
        {
            // The host is drawing, dragging or has a modal dialog open.  Keep
            // the merged state authoritative and apply it when interaction
            // ends.
            mApplyPending = true;
            scheduleApply(125);
        }
    }

    return merged;
}

QByteArray CollabServer::buildJoinPage(const QString &hostHeader) const
{
    // When the page is opened through a tunnel / Tailscale / reverse proxy,
    // the visible address must be the one the visitor actually used, not our
    // preferred LAN IP.
    QString baseUrl;
    if (!hostHeader.trimmed().isEmpty())
    {
        const QString host = hostHeader.trimmed();
        baseUrl = host.startsWith("http://", Qt::CaseInsensitive) ||
                  host.startsWith("https://", Qt::CaseInsensitive)
                ? host : QString("http://") + host;
    }
    else
        baseUrl = localUrls().value(0);

    const QString url = QString("%1/join?code=%2").arg(baseUrl, mCode).toHtmlEscaped();
    const QString code = mCode.toHtmlEscaped();
    const QString appUrl = QString("kbe://join?url=%1&code=%2")
            .arg(QString::fromLatin1(QUrl::toPercentEncoding(baseUrl)),
                 QString::fromLatin1(QUrl::toPercentEncoding(mCode)));

    const QString html = QStringLiteral(
        "<!doctype html><html><head><meta charset=\"utf-8\">"
        "<title>KBE Live session</title>"
        "<style>"
        "body{font-family:system-ui,-apple-system,'Segoe UI',sans-serif;background:#0f172a;"
        "color:#e2e8f0;margin:0;display:flex;min-height:100vh;align-items:center;justify-content:center}"
        ".card{max-width:560px;padding:40px;border-radius:20px;background:#172033;"
        "box-shadow:0 30px 80px rgba(0,0,0,.45);border:1px solid #263449}"
        "h1{margin:0 0 8px;font-size:30px}p{color:#94a3b8;line-height:1.55}"
        ".code{font:700 34px/1.2 ui-monospace,monospace;letter-spacing:8px;color:#6aa6ff;"
        "background:#1d3557;border-radius:12px;padding:18px;text-align:center;margin:22px 0}"
        "code{background:#0f172a;padding:3px 7px;border-radius:6px;color:#cbd5e1}"
        "a{color:#6aa6ff}.button{display:inline-block;margin:6px 0;padding:11px 18px;border-radius:9px;background:#2f6fed;color:#fff;text-decoration:none;font-weight:600}"
        "</style></head><body><div class=\"card\">"
        "<h1>KBE Live session</h1>"
        "<p>Open <b>KBE Studio</b>, choose <b>Live session → Join</b> and paste the link below.</p>"
        "<div class=\"code\">%1</div>"
        "<p><a class=\"button\" href=\"%4\">Open in KBE Studio</a></p>"
        "<p>Session link: <a href=\"%2\">%2</a></p>"
        "<p>Or enter host address <code>%3</code> and code <code>%1</code> manually.</p>"
        "<p style=\"font-size:12px;margin-top:26px\">The session is hosted directly by KBE. "
        "No account or third-party service is required. Traffic is not encrypted — use it on a "
        "trusted network or through a private tunnel.</p>"
        "</div></body></html>")
        .arg(code, url, localUrls().value(0).toHtmlEscaped(), appUrl.toHtmlEscaped());

    return html.toUtf8();
}
