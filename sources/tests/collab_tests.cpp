/*
 * Headless collaboration protocol tests (HTTP host + merge logic).
 *
 * Run with: QT_QPA_PLATFORM=offscreen ./bin/collab_tests
 */

#include "collaboration/collabserver.h"
#include "collaboration/collabclient.h"
#include "interfaces/editorinterface.h"

#include <QApplication>
#include <QColor>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QThread>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>
#include <QUrlQuery>

#include <cstdio>

static int failures = 0;

#define CHECK(condition, message)                                              \
    do {                                                                       \
        if (!(condition)) {                                                    \
            std::fprintf(stderr, "FAIL: %s (line %d)\n", message, __LINE__);   \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

class MockEditor : public EditorInterface
{
public:
    QByteArray state;

    QWidget *widget() { return 0; }
    QToolBar *toolBar() { return 0; }
    QList<QWidget*> widgetsForDocks() { return QList<QWidget*>(); }
    bool isSaved() const { return true; }
    void _update() {}
    QIcon icon() const { return QIcon(); }
    QStringList supportedFormatsExt() const { return QStringList(); }

    QByteArray serializeDocument() const { return state; }
    bool deserializeDocument(const QByteArray &data) { state = data; return true; }
    bool localCollaborationCursor(CollaborationCursor *cursor) const
    {
        cursor->scenePosition = QPointF(12, 34);
        cursor->visible = true;
        return true;
    }
};

static QByteArray makeState(const QString &idtf)
{
    QJsonObject object;
    object["uid"] = "11111111-1111-1111-1111-111111111111";
    object["kind"] = "node";
    object["type_alias"] = "node/const/perm/general";
    object["idtf"] = idtf;
    object["x"] = 10;
    object["y"] = 20;

    QJsonObject root;
    root["format"] = "kbe-state";
    root["version"] = 2;
    root["objects"] = QJsonArray() << object;
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

static QByteArray twoNodeState(const QString &aIdtf, const QString &bIdtf)
{
    QJsonObject a;
    a["uid"] = "aaaaaaaa-1111-1111-1111-111111111111";
    a["kind"] = "node";
    a["type_alias"] = "node/const/perm/general";
    a["idtf"] = aIdtf;
    a["x"] = 1;
    a["y"] = 1;

    QJsonObject b;
    b["uid"] = "bbbbbbbb-1111-1111-1111-111111111111";
    b["kind"] = "node";
    b["type_alias"] = "node/const/perm/general";
    b["idtf"] = bIdtf;
    b["x"] = 2;
    b["y"] = 2;

    QJsonObject root;
    root["format"] = "kbe-state";
    root["version"] = 2;
    root["objects"] = QJsonArray() << a << b;
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

static QJsonObject nodeObject(const QString &uid, const QString &idtf,
                              double x = 1, double y = 1)
{
    QJsonObject node;
    node["uid"] = uid;
    node["kind"] = "node";
    node["type_alias"] = "node/const/perm/general";
    node["idtf"] = idtf;
    node["x"] = x;
    node["y"] = y;
    return node;
}

static QByteArray snapshotOf(const QJsonArray &objects)
{
    QJsonObject root;
    root["format"] = "kbe-state";
    root["version"] = 2;
    root["objects"] = objects;
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

static QByteArray patchOf(const QJsonArray &added, const QJsonArray &updated,
                          const QJsonArray &deleted)
{
    QJsonObject patch;
    patch["format"] = "kbe-patch";
    patch["version"] = 1;
    patch["added"] = added;
    patch["updated"] = updated;
    patch["deleted"] = deleted;
    return QJsonDocument(patch).toJson(QJsonDocument::Compact);
}

static QByteArray request(const QUrl &url, const QByteArray &body = QByteArray(),
                          const QByteArray &method = "GET", int *status = 0)
{
    QNetworkAccessManager manager;
    QNetworkRequest req(url);
    if (!body.isEmpty())
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    QNetworkReply *reply = body.isEmpty() ? manager.get(req) : manager.post(req, body);

    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer::singleShot(4000, &loop, &QEventLoop::quit);
    loop.exec();

    if (status)
        *status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

    const QByteArray data = reply->readAll();
    reply->deleteLater();
    return data;
}

static QUrl endpoint(const CollabServer &server, const QString &path, const QString &code,
                     const QString &name = QString(), int since = -1)
{
    QUrl url(QString("http://127.0.0.1:%1%2").arg(server.port()).arg(path));
    QUrlQuery query;
    query.addQueryItem("code", code);
    if (!name.isEmpty())
        query.addQueryItem("name", name);
    if (since >= 0)
        query.addQueryItem("since", QString::number(since));
    url.setQuery(query);
    return url;
}

static void testPatchProtocol()
{
    const QString uidA = "aaaaaaaa-1111-4111-8111-111111111111";
    const QString uidB = "bbbbbbbb-2222-4222-8222-222222222222";
    const QString uidC = "cccccccc-3333-4333-8333-333333333333";

    MockEditor editor;
    editor.state = snapshotOf(QJsonArray()
            << nodeObject(uidA, "A", 1, 1)
            << nodeObject(uidB, "B", 2, 2));

    CollabServer server;
    QString error;
    CHECK(server.start(0, &error), qPrintable("patch server must start: " + error));
    server.setEditor(&editor);
    const QString code = server.code();

    int status = 0;
    // Host edits only A.x.  A concurrent peer patch changes A.y and adds C.
    editor.state = snapshotOf(QJsonArray()
            << nodeObject(uidA, "A", 10, 1)
            << nodeObject(uidB, "B", 2, 2));
    server.notifyLocalChange();

    QJsonObject changeA;
    changeA["uid"] = uidA;
    QJsonObject setA;
    setA["y"] = 20;
    changeA["set"] = setA;

    const QByteArray patch = patchOf(
                QJsonArray() << nodeObject(uidC, "C", 3, 3),
                QJsonArray() << changeA,
                QJsonArray());
    const QByteArray response = request(
                endpoint(server, "/patch", code, "Guest"), patch, "POST", &status);
    CHECK(status == 200, "field patch must succeed");
    const QJsonObject responseRoot = QJsonDocument::fromJson(response).object();
    CHECK(responseRoot.value("revision").toInt() > 0,
          "field patch must advance the revision");
    const QString merged = responseRoot.value("state").toString();
    CHECK(merged.contains("\"idtf\":\"A\"") &&
          merged.contains("\"x\":10") && merged.contains("\"y\":20"),
          "concurrent edits of different fields of one object must merge");
    CHECK(merged.contains("\"idtf\":\"C\""),
          "added object must be merged");
    CHECK(editor.state == responseRoot.value("state").toString().toUtf8(),
          "host editor must receive the merged patch state");

    // Deletion via patch.
    const QByteArray deleteResponse = request(
                endpoint(server, "/patch", code, "Guest"),
                patchOf(QJsonArray(), QJsonArray(), QJsonArray() << uidB),
                "POST", &status);
    CHECK(status == 200, "deletion patch must succeed");
    CHECK(!editor.state.contains("\"idtf\":\"B\""),
          "deletion patch must remove the object");

    // An update to a concurrently deleted object is ignored, not recreated.
    QJsonObject changeB;
    changeB["uid"] = uidB;
    QJsonObject setB;
    setB["idtf"] = "B2";
    changeB["set"] = setB;
    const QByteArray staleResponse = request(
                endpoint(server, "/patch", code, "Guest"),
                patchOf(QJsonArray(), QJsonArray() << changeB, QJsonArray()),
                "POST", &status);
    CHECK(status == 200, "stale update to deleted object must be accepted");
    CHECK(!editor.state.contains("\"idtf\":\"B2\""),
          "update to a deleted object must not resurrect it");

    // Malformed patches are rejected.
    request(endpoint(server, "/patch", code, "Guest"), "{bad", "POST", &status);
    CHECK(status == 400, "malformed patch JSON must be rejected");
    QJsonObject badPatch;
    badPatch["format"] = "kbe-patch";
    badPatch["version"] = 1;
    badPatch["added"] = QJsonArray() << QJsonObject{{"kind", "node"}};
    request(endpoint(server, "/patch", code, "Guest"),
            QJsonDocument(badPatch).toJson(QJsonDocument::Compact), "POST", &status);
    CHECK(status == 400, "patch with an object lacking uid must be rejected");

    // Legacy full snapshots also merge field-by-field.
    editor.state = snapshotOf(QJsonArray()
            << nodeObject(uidA, "A", 1, 1)
            << nodeObject(uidB, "B", 2, 2));
    server.stop();
    CHECK(server.start(0, &error), qPrintable("legacy merge server must start: " + error));
    server.setEditor(&editor);
    const QString legacyCode = server.code();

    request(endpoint(server, "/state", legacyCode, "Legacy", -1),
            QByteArray(), "GET", &status);
    CHECK(status == 200, "legacy baseline must load");

    editor.state = snapshotOf(QJsonArray()
            << nodeObject(uidA, "A", 10, 1)
            << nodeObject(uidB, "B", 2, 2));
    server.notifyLocalChange();

    const QByteArray legacy = request(
                endpoint(server, "/state", legacyCode, "Legacy"),
                snapshotOf(QJsonArray()
                           << nodeObject(uidA, "A", 1, 20)
                           << nodeObject(uidB, "B", 2, 2)),
                "POST", &status);
    CHECK(status == 200, "legacy concurrent publish must succeed");
    const QJsonObject legacyRoot = QJsonDocument::fromJson(legacy).object();
    const QString legacyState = legacyRoot.value("state").toString();
    CHECK(legacyState.contains("\"x\":10") && legacyState.contains("\"y\":20"),
          "legacy snapshots must preserve different fields of one object");

    server.stop();
}

static void testHttpSession()
{
    MockEditor editor;
    editor.state = makeState("Original");

    // Listener for the LAN beacon (same port, shared bind).
    QUdpSocket beaconListener;
    const bool listening = beaconListener.bind(
        QHostAddress::AnyIPv4, CollabServer::discoveryPort(),
        QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint);
    QByteArray beacon;
    QObject::connect(&beaconListener, &QUdpSocket::readyRead, [&]() {
        while (beaconListener.hasPendingDatagrams())
        {
            QByteArray data;
            data.resize(int(beaconListener.pendingDatagramSize()));
            beaconListener.readDatagram(data.data(), data.size());
            if (data.contains("\"kbe\":2"))
                beacon = data;
        }
    });

    CollabServer server;
    QString error;
    CHECK(server.start(0, &error), qPrintable("server must start: " + error));
    server.setEditor(&editor);
    const QString code = server.code();

    if (listening)
    {
        QElapsedTimer waitTimer;
        waitTimer.start();
        while (beacon.isEmpty() && waitTimer.elapsed() < 3000)
        {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
            QThread::msleep(20);
        }
        CHECK(!beacon.isEmpty(), "host must announce itself on the local network");
        CHECK(beacon.contains(code.toUtf8()), "beacon must contain the party code");
    }

    int status = 0;
    const QByteArray info = request(endpoint(server, "/info", code), QByteArray(), "GET", &status);
    CHECK(status == 200, "info request must succeed");
    const QJsonObject infoObject = QJsonDocument::fromJson(info).object();
    CHECK(!infoObject.value("name").toString().isEmpty(), "info must contain a session name");

    const QByteArray invitePage = request(endpoint(server, "/join", code),
                                          QByteArray(), "GET", &status);
    CHECK(status == 200, "invite page must load");
    CHECK(invitePage.contains("Open in KBE Studio"), "invite page must offer the app link");

    const QByteArray state = request(endpoint(server, "/state", code, "Guest", -1), QByteArray(), "GET", &status);
    CHECK(status == 200, "state request must succeed");
    CHECK(QJsonDocument::fromJson(state).object().value("state").toString().contains("Original"),
          "guest must receive the host document");

    // A guest edits the node and publishes a full snapshot.
    const QByteArray edited = makeState("Edited by guest");
    const QByteArray response = request(endpoint(server, "/state", code, "Guest"), edited, "POST", &status);
    CHECK(status == 200, "publishing a snapshot must succeed");
    CHECK(editor.state.contains("Edited by guest"),
          "host editor must receive the guest's change");
    CHECK(QJsonDocument::fromJson(response).object().value("revision").toInt() > 0,
          "revision must advance after a change");

    // An early first publish from a peer that has not downloaded the
    // document yet must not erase the host's objects.
    editor.state = twoNodeState("A0", "B0");
    server.notifyLocalChange();
    QJsonObject emptyRoot;
    emptyRoot["format"] = "kbe-state";
    emptyRoot["version"] = 2;
    emptyRoot["objects"] = QJsonArray();
    request(endpoint(server, "/state", code, "EarlyGuest"),
            QJsonDocument(emptyRoot).toJson(QJsonDocument::Compact), "POST", &status);
    CHECK(status == 200, "early publish must succeed");
    CHECK(editor.state.contains("\"idtf\":\"A0\""),
          "early first publish must not wipe host objects");

    // Object-level three-way merge: concurrent edits of different objects
    // must both survive.

    const QByteArray baseline = request(endpoint(server, "/state", code, "Merger", -1),
                                        QByteArray(), "GET", &status);
    CHECK(status == 200 && !baseline.isEmpty(), "merge baseline must load");

    // Host edits B while the guest still has B0.
    editor.state = twoNodeState("A0", "B1");
    server.notifyLocalChange();

    // Guest edits A and publishes its old view of B.
    request(endpoint(server, "/state", code, "Merger"),
            twoNodeState("A1", "B0"), "POST", &status);
    CHECK(status == 200, "concurrent publish must succeed");
    CHECK(editor.state.contains("\"idtf\":\"A1\""),
          "guest edit of A must be merged");
    CHECK(editor.state.contains("\"idtf\":\"B1\""),
          "host edit of B must not be overwritten by the guest's stale copy");

    // Live pointers: the host assigns a stable bright colour per participant
    // and includes scene coordinates in every state response.
    QJsonObject cursor;
    cursor["x"] = 123.5;
    cursor["y"] = -42.25;
    cursor["text"] = 7;
    cursor["in_text"] = false;
    cursor["visible"] = true;
    const QByteArray cursorReply = request(
        endpoint(server, "/cursor", code, "Guest"),
        QJsonDocument(cursor).toJson(QJsonDocument::Compact), "POST", &status);
    CHECK(status == 200, "cursor publish must succeed");
    const QString guestColor = QJsonDocument::fromJson(cursorReply).object()
            .value("color").toString();
    const QColor guestRgb(guestColor);
    CHECK(guestRgb.isValid(), "server must return an assigned cursor colour");
    CHECK(guestRgb.saturation() > 150, "cursor colour must be bright");
    CHECK(guestRgb.value() > 180, "cursor colour must be visible on dark backgrounds");
    CHECK(guestRgb.hue() < 35 || guestRgb.hue() > 80,
          "cursor palette must avoid pale yellow");

    QJsonObject secondCursor = cursor;
    secondCursor["x"] = 10;
    const QByteArray secondReply = request(
        endpoint(server, "/cursor", code, "Second"),
        QJsonDocument(secondCursor).toJson(QJsonDocument::Compact), "POST", &status);
    CHECK(status == 200, "second cursor publish must succeed");
    const QString secondColor = QJsonDocument::fromJson(secondReply).object()
            .value("color").toString();
    CHECK(!secondColor.isEmpty() && secondColor != guestColor,
          "participants must receive different cursor colours");

    const QByteArray stateWithCursors = request(
        endpoint(server, "/state", code, "Observer", -1), QByteArray(), "GET", &status);
    const QJsonArray cursors = QJsonDocument::fromJson(stateWithCursors).object()
            .value("cursors").toArray();
    bool foundGuest = false;
    for (const QJsonValue &value : cursors)
    {
        const QJsonObject item = value.toObject();
        if (item.value("name").toString() != "Guest")
            continue;
        foundGuest = true;
        CHECK(qAbs(item.value("x").toDouble() - 123.5) < 0.001,
              "state must carry graph cursor x in scene coordinates");
        CHECK(qAbs(item.value("y").toDouble() + 42.25) < 0.001,
              "state must carry graph cursor y in scene coordinates");
        CHECK(item.value("color").toString() == guestColor,
              "cursor colour must stay stable for a participant");
    }
    CHECK(foundGuest, "state must include active participant cursors");

    // Invisible pointers are omitted instead of leaving ghost cursors.
    QJsonObject hiddenCursor = cursor;
    hiddenCursor["visible"] = false;
    request(endpoint(server, "/cursor", code, "Guest"),
            QJsonDocument(hiddenCursor).toJson(QJsonDocument::Compact), "POST", &status);
    const QByteArray hiddenState = request(
        endpoint(server, "/state", code, "Observer", -1), QByteArray(), "GET", &status);
    bool hiddenStillVisible = false;
    for (const QJsonValue &value : QJsonDocument::fromJson(hiddenState).object()
             .value("cursors").toArray())
        if (value.toObject().value("name").toString() == "Guest")
            hiddenStillVisible = true;
    CHECK(!hiddenStillVisible, "hidden cursors must not be published");

    // Authentication.
    request(endpoint(server, "/info", "WRONG"), QByteArray(), "GET", &status);
    CHECK(status == 403, "wrong party code must be rejected");

    server.stop();
    CHECK(!server.isRunning(), "server must stop");
}

static void testClientRecoversFromHungPoll()
{
    // A fake relay that never answers the first GET /state.  The client must
    // time it out, keep polling and apply the next snapshot instead of
    // stopping document updates forever while cursor requests still work.
    QTcpServer relay;
    CHECK(relay.listen(QHostAddress::LocalHost, 0), "fake relay must listen");
    if (!relay.isListening())
        return;

    QByteArray hungSocket;
    int stateRequests = 0;
    int cursorRequests = 0;
    const QByteArray recovered = makeState("Recovered after timeout");

    QObject::connect(&relay, &QTcpServer::newConnection, [&]() {
        while (relay.hasPendingConnections())
        {
            QTcpSocket *socket = relay.nextPendingConnection();
            QByteArray *buffer = new QByteArray;
            QObject::connect(socket, &QTcpSocket::disconnected, socket, [socket, buffer]() {
                delete buffer;
                socket->deleteLater();
            });
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket, buffer]() {
                buffer->append(socket->readAll());
                const int headerEnd = buffer->indexOf("\r\n\r\n");
                if (headerEnd < 0)
                    return;
                const QByteArray head = buffer->left(headerEnd);
                const QList<QByteArray> lines = head.split('\n');
                if (lines.isEmpty())
                    return;
                const QList<QByteArray> first = lines.first().trimmed().split(' ');
                if (first.size() < 2)
                    return;
                const QByteArray path = first.at(1).split('?').first();
                int contentLength = 0;
                for (const QByteArray &line : lines)
                    if (line.toLower().startsWith("content-length:"))
                        contentLength = line.mid(15).trimmed().toInt();
                if (buffer->size() < headerEnd + 4 + contentLength)
                    return;
                buffer->clear();

                if (path == "/cursor")
                {
                    ++cursorRequests;
                    const QByteArray body = "{\"ok\":true,\"cursors\":[]}";
                    QByteArray response = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                            + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
                    socket->write(response);
                    socket->disconnectFromHost();
                    return;
                }
                if (path != "/state")
                {
                    socket->disconnectFromHost();
                    return;
                }
                ++stateRequests;
                if (stateRequests == 1)
                {
                    // Hold the first poll open until the client times out.
                    hungSocket = QByteArray::number(quintptr(socket), 16);
                    return;
                }
                QJsonObject root;
                root["revision"] = 1;
                root["state"] = QString::fromUtf8(recovered);
                root["participants"] = QJsonArray() << "Host";
                root["cursors"] = QJsonArray();
                const QByteArray body = QJsonDocument(root).toJson(QJsonDocument::Compact);
                QByteArray response = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                        + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
                socket->write(response);
                socket->disconnectFromHost();
            });
        }
    });

    MockEditor editor;
    editor.state = makeState("Initial local");
    CollabClient client;
    QString error;
    CHECK(client.join(QUrl(QString("http://127.0.0.1:%1").arg(relay.serverPort())),
                      "ABC234", "Guest", &editor, &error),
          qPrintable("hung-poll client must join: " + error));

    QElapsedTimer timer;
    timer.start();
    while (!editor.state.contains("Recovered after timeout") && timer.elapsed() < 12000)
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        QThread::msleep(20);
    }
    CHECK(editor.state.contains("Recovered after timeout"),
          "client must resume applying document updates after a hung poll");
    CHECK(stateRequests >= 2, "client must retry /state after a poll timeout");
    CHECK(cursorRequests >= 1, "cursor requests must continue independently");
    CHECK(timer.elapsed() >= 3000, "first poll must actually have been held open");
    client.leave();
    relay.close();
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    testHttpSession();
    testPatchProtocol();
    testClientRecoversFromHungPoll();

    if (failures == 0)
    {
        std::printf("All collaboration tests passed.\n");
        return 0;
    }

    std::fprintf(stderr, "%d test(s) failed.\n", failures);
    return 1;
}
