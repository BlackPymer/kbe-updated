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

namespace {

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

} // namespace

CollabServer::CollabServer(QObject *parent)
    : QObject(parent)
    , mServer(new QTcpServer(this))
    , mDiscoverySocket(0)
    , mAnnounceTimer(0)
    , mDiscoverable(true)
    , mCode(randomCode())
    , mPartyName(tr("KBE Live session"))
    , mRevision(0)
    , mApplyingRemote(false)
    , mEditor(0)
{
    connect(mServer, &QTcpServer::newConnection, this, &CollabServer::onNewConnection);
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
    mPeerBaselines.clear();
    mPeers.clear();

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
    if (state.isEmpty() || state == mState)
        return;

    mState = state;
    ++mRevision;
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

    if (!name.isEmpty())
    {
        mPeers[name] = QDateTime::currentDateTimeUtc();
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

        QJsonObject info;
        info["name"] = mPartyName;
        info["code"] = mCode;
        info["revision"] = mRevision;
        info["participants"] = QJsonArray::fromStringList(participants());
        sendResponse(socket, 200, "application/json",
                     QJsonDocument(info).toJson(QJsonDocument::Compact));
        return;
    }

    if (request.path != "/state")
    {
        sendResponse(socket, 404, "text/plain", "Not found");
        return;
    }

    if (!mCode.isEmpty() && providedCode != mCode)
    {
        sendResponse(socket, 403, "application/json", "{\"error\":\"invalid code\"}");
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
        sendResponse(socket, 200, "application/json",
                     QJsonDocument(response).toJson(QJsonDocument::Compact));
        return;
    }

    sendResponse(socket, 405, "text/plain", "Method not allowed");
}

void CollabServer::sendResponse(QTcpSocket *socket, int status, const QByteArray &contentType,
                                const QByteArray &body)
{
    const char *reason = "OK";
    if (status == 400)
        reason = "Bad Request";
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

    const QByteArray hostBytes = currentState();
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
        mApplyingRemote = true;
        const bool ok = mEditor->deserializeDocument(merged);
        mApplyingRemote = false;
        emit stateApplied(ok);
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
