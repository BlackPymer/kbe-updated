/*
 * End-to-end live-session test: two real SCg documents, embedded host and
 * HTTP client.  Run with QT_QPA_PLATFORM=offscreen ./bin/live_tests
 */

#include "scgwindow.h"
#include "scgview.h"
#include "scgminimap.h"
#include "scgscene.h"
#include "scgnode.h"
#include "scgpair.h"
#include "scs/scspanel.h"
#include "collaboration/collabserver.h"
#include "collaboration/collabclient.h"
#include "interfaces/editorinterface.h"

#include <QApplication>
#include <QMouseEvent>
#include <QGraphicsSceneMouseEvent>
#include <QPlainTextEdit>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>
#include <QUndoStack>

#include <cstdio>

static int failures = 0;

#define CHECK(condition, message)                                              \
    do {                                                                       \
        if (!(condition)) {                                                    \
            std::fprintf(stderr, "FAIL: %s (line %d)\n", message, __LINE__);   \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static QByteArray stateWithIdtf(const QString &idtf)
{
    QJsonObject node;
    node["uid"] = "22222222-2222-2222-2222-222222222222";
    node["kind"] = "node";
    node["type_alias"] = "node/const/perm/general";
    node["idtf"] = idtf;
    node["x"] = 20;
    node["y"] = 20;

    QJsonObject root;
    root["format"] = "kbe-state";
    root["version"] = 2;
    root["objects"] = QJsonArray() << node;
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

static void waitFor(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

static bool pointsNear(const QPointF &a, const QPointF &b, qreal eps = 0.75)
{
    return QLineF(a, b).length() <= eps;
}

struct LiveForwardingObserver : EditorObserverInterface
{
    CollabServer *server;
    CollabClient *client;

    LiveForwardingObserver(CollabServer *s, CollabClient *c)
        : server(s), client(c)
    {
    }

    void updateEvent(EditorInterface *, EditEvents event) override
    {
        if (event == ContentSaved)
            return;
        if (server)
            server->notifyLocalChange();
        if (client)
            client->notifyLocalChange();
    }
};

static void sendViewportMouse(QWidget *viewport, QEvent::Type type, const QPointF &pos,
                              Qt::MouseButton button, Qt::MouseButtons buttons)
{
    QMouseEvent event(type, pos, button, buttons, Qt::NoModifier);
    QApplication::sendEvent(viewport, &event);
}

static SCgNode *findNodeByIdtf(SCgScene *scene, const QString &idtf)
{
    if (!scene)
        return 0;
    for (QGraphicsItem *item : scene->items())
        if (item->type() == SCgNode::Type)
        {
            SCgNode *node = static_cast<SCgNode*>(item);
            if (node->idtfValue() == idtf)
                return node;
        }
    return 0;
}

static int countSceneObjects(SCgScene *scene, int type)
{
    int count = 0;
    if (!scene)
        return 0;
    for (QGraphicsItem *item : scene->items())
        if (item->type() == type)
            ++count;
    return count;
}

static void testConcurrentEditsWhileDragging()
{
    SCgWindow host("live-drag-host");
    SCgWindow guest("live-drag-guest");
    host.setAttribute(Qt::WA_DeleteOnClose, false);
    guest.setAttribute(Qt::WA_DeleteOnClose, false);
    host.resize(1000, 700);
    guest.resize(1000, 700);
    host.show();
    guest.show();

    SCgScene *hostScene = host.findChild<SCgScene*>();
    SCgScene *guestScene = guest.findChild<SCgScene*>();
    CHECK(hostScene && guestScene, "drag test needs both scenes");
    if (!hostScene || !guestScene)
        return;

    SCgNode *hostA = hostScene->createSCgNode(QPointF(130, 140));
    hostA->setIdtfValue("drag_host_a");
    SCgNode *hostB = hostScene->createSCgNode(QPointF(430, 140));
    hostB->setIdtfValue("drag_host_b");
    host.undoStack()->clear();

    CollabServer server;
    QString error;
    CHECK(server.start(0, &error), qPrintable("drag test server: " + error));
    server.setEditor(&host);
    server.setLocalName("Host");
    LiveForwardingObserver hostObserver(&server, 0);
    host._setObserver(&hostObserver);

    CollabClient client;
    CHECK(client.join(QUrl(QString("http://127.0.0.1:%1").arg(server.port())),
                      server.code(), "Guest", &guest, &error),
          qPrintable("drag test client: " + error));
    LiveForwardingObserver guestObserver(0, &client);
    guest._setObserver(&guestObserver);

    waitFor(1000);
    SCgView *guestView = guest.findChild<SCgView*>();
    SCgNode *guestB = findNodeByIdtf(guestScene, "drag_host_b");
    CHECK(guestView && guestB, "guest must have the graph view and node");
    if (!guestView || !guestB)
        return;

    // Simulate the user holding the mouse button on the canvas.
    const QPointF downPos = guestB->scenePos();
    QGraphicsSceneMouseEvent press(QEvent::GraphicsSceneMousePress);
    press.setScenePos(downPos);
    press.setButton(Qt::LeftButton);
    press.setButtons(Qt::LeftButton);
    press.setButtonDownScenePos(Qt::LeftButton, downPos);
    press.setLastScenePos(downPos);
    press.setWidget(guestView->viewport());
    press.setAccepted(false);
    QApplication::sendEvent(guestScene, &press);
    CHECK(!guest.canAcceptRemoteState(),
          "remote snapshots must be deferred while the mouse is held");

    // Host edits another node while the guest is still interacting.
    hostScene->changeObjectPositionCommand(hostA, QPointF(333, 222));
    waitFor(1000);
    CHECK(guestB->scene() == guestScene,
          "the interacting node must not be destroyed by a deferred remote update");

    // Local edit (the drag itself) while the remote state is still pending.
    guestScene->changeObjectPositionCommand(guestB, QPointF(520, 210));
    waitFor(800);
    CHECK(guestB->scene() == guestScene,
          "local edit and pending remote state must coexist safely");

    QGraphicsSceneMouseEvent release(QEvent::GraphicsSceneMouseRelease);
    release.setScenePos(QPointF(520, 210));
    release.setLastScenePos(QPointF(520, 210));
    release.setButton(Qt::LeftButton);
    release.setButtons(Qt::NoButton);
    release.setButtonDownScenePos(Qt::LeftButton, downPos);
    release.setWidget(guestView->viewport());
    release.setAccepted(false);
    QApplication::sendEvent(guestScene, &release);
    waitFor(1800);

    SCgNode *hostA2 = findNodeByIdtf(hostScene, "drag_host_a");
    SCgNode *guestA2 = findNodeByIdtf(guestScene, "drag_host_a");
    SCgNode *hostB2 = findNodeByIdtf(hostScene, "drag_host_b");
    SCgNode *guestB2 = findNodeByIdtf(guestScene, "drag_host_b");
    CHECK(hostA2 && guestA2 && hostB2 && guestB2,
          "both nodes must survive a concurrent edit");
    if (hostA2 && guestA2 && hostB2 && guestB2)
    {
        CHECK(pointsNear(guestA2->scenePos(), QPointF(333, 222)),
              "the host edit must reach the guest after the interaction ends");
        CHECK(pointsNear(guestB2->scenePos(), QPointF(520, 210)),
              "the guest edit must be preserved");
        CHECK(pointsNear(hostB2->scenePos(), guestB2->scenePos()),
              "the guest edit must merge back to the host");
    }
    CHECK(host.serializeDocument() == guest.serializeDocument(),
          "both participants must converge after concurrent edits");

    guest._setObserver(0);
    host._setObserver(0);
    client.leave();
    server.stop();
}

static void testHostDrawingKeepsGuestEdit()
{
    SCgWindow host("live-draw-host");
    SCgWindow guest("live-draw-guest");
    host.setAttribute(Qt::WA_DeleteOnClose, false);
    guest.setAttribute(Qt::WA_DeleteOnClose, false);
    host.resize(1000, 700);
    guest.resize(1000, 700);
    host.show();
    guest.show();

    SCgScene *hostScene = host.findChild<SCgScene*>();
    SCgScene *guestScene = guest.findChild<SCgScene*>();
    CHECK(hostScene && guestScene, "draw test needs both scenes");
    if (!hostScene || !guestScene)
        return;

    SCgNode *hostA = hostScene->createSCgNode(QPointF(100, 150));
    hostA->setIdtfValue("draw_a");
    SCgNode *hostB = hostScene->createSCgNode(QPointF(400, 150));
    hostB->setIdtfValue("draw_b");
    host.undoStack()->clear();

    CollabServer server;
    QString error;
    CHECK(server.start(0, &error), qPrintable("draw test server: " + error));
    server.setEditor(&host);
    server.setLocalName("Host");
    LiveForwardingObserver hostObserver(&server, 0);
    host._setObserver(&hostObserver);

    CollabClient client;
    CHECK(client.join(QUrl(QString("http://127.0.0.1:%1").arg(server.port())),
                      server.code(), "Guest", &guest, &error),
          qPrintable("draw test client: " + error));
    LiveForwardingObserver guestObserver(0, &client);
    guest._setObserver(&guestObserver);
    waitFor(1000);

    SCgView *hostView = host.findChild<SCgView*>();
    CHECK(hostView != 0, "host view must exist");
    if (!hostView)
        return;

    hostScene->setEditMode(SCgScene::Mode_Pair);
    const QPoint pa = hostView->mapFromScene(hostA->scenePos());
    const QPoint pb = hostView->mapFromScene(hostB->scenePos());
    sendViewportMouse(hostView->viewport(), QEvent::MouseButtonPress, pa,
                      Qt::LeftButton, Qt::LeftButton);
    sendViewportMouse(hostView->viewport(), QEvent::MouseButtonRelease, pa,
                      Qt::LeftButton, Qt::NoButton);
    sendViewportMouse(hostView->viewport(), QEvent::MouseMove, pb,
                      Qt::NoButton, Qt::NoButton);
    CHECK(!host.canAcceptRemoteState(),
          "host remote apply must be deferred while drawing an arrow");

    SCgNode *guestB = findNodeByIdtf(guestScene, "draw_b");
    CHECK(guestB != 0, "guest must have node B");
    if (!guestB)
        return;
    guestScene->changeObjectPositionCommand(guestB, QPointF(450, 180));
    waitFor(900);

    // Finish the host's two-click arrow gesture.
    sendViewportMouse(hostView->viewport(), QEvent::MouseButtonPress, pb,
                      Qt::LeftButton, Qt::LeftButton);
    sendViewportMouse(hostView->viewport(), QEvent::MouseButtonRelease, pb,
                      Qt::LeftButton, Qt::NoButton);
    waitFor(1800);

    CHECK(countSceneObjects(hostScene, SCgPair::Type) == 1,
          "the host arrow gesture must create one arrow");
    CHECK(countSceneObjects(guestScene, SCgPair::Type) == 1,
          "the new arrow must reach the guest");
    SCgNode *hostB2 = findNodeByIdtf(hostScene, "draw_b");
    SCgNode *guestB2 = findNodeByIdtf(guestScene, "draw_b");
    CHECK(hostB2 && guestB2, "node B must survive the drawing merge");
    if (hostB2 && guestB2)
    {
        CHECK(pointsNear(hostB2->scenePos(), QPointF(450, 180)),
              "guest edit made while host was drawing must not be lost");
        CHECK(pointsNear(hostB2->scenePos(), guestB2->scenePos()),
              "both participants must agree on the guest's node position");
    }
    CHECK(host.serializeDocument() == guest.serializeDocument(),
          "host and guest must converge after drawing plus remote edit");

    guest._setObserver(0);
    host._setObserver(0);
    client.leave();
    server.stop();
}

static void testScsEditKeepsDuplicateNodesOnline()
{
    SCgWindow host("live-scs-host");
    SCgWindow guest("live-scs-guest");
    host.setAttribute(Qt::WA_DeleteOnClose, false);
    guest.setAttribute(Qt::WA_DeleteOnClose, false);
    host.resize(1100, 720);
    guest.resize(1100, 720);
    host.show();
    guest.show();

    SCgScene *hostScene = host.findChild<SCgScene*>();
    SCgScene *guestScene = guest.findChild<SCgScene*>();
    CHECK(hostScene && guestScene, "SCS online test needs both scenes");
    if (!hostScene || !guestScene)
        return;

    SCgNode *hostA = hostScene->createSCgNode(QPointF(120, 90));
    hostA->setIdtfValue("room");
    SCgNode *hostB = hostScene->createSCgNode(QPointF(430, 140));
    hostB->setIdtfValue("room");
    hostScene->createSCgPair(hostA, hostB, QVector<QPointF>());
    host.undoStack()->clear();

    CollabServer server;
    QString error;
    CHECK(server.start(0, &error), qPrintable("SCS test server: " + error));
    server.setEditor(&host);
    server.setLocalName("Host");
    LiveForwardingObserver hostObserver(&server, 0);
    host._setObserver(&hostObserver);

    CollabClient client;
    CHECK(client.join(QUrl(QString("http://127.0.0.1:%1").arg(server.port())),
                      server.code(), "Guest", &guest, &error),
          qPrintable("SCS test client: " + error));
    LiveForwardingObserver guestObserver(0, &client);
    guest._setObserver(&guestObserver);
    waitFor(1000);

    QPlainTextEdit *guestScs = guest.findChild<QPlainTextEdit*>("scsEditor");
    CHECK(guestScs != 0, "guest SCS editor must exist");
    if (!guestScs)
        return;
    const QString base = guestScs->toPlainText();
    guestScs->setPlainText(base + QStringLiteral("extra_room -> room;;\n"));
    waitFor(2000);

    SCgNode *hostA2 = findNodeByIdtf(hostScene, "room");
    SCgNode *guestA2 = findNodeByIdtf(guestScene, "room");
    CHECK(hostA2 && guestA2, "duplicate nodes must survive an online SCS edit");
    CHECK(countSceneObjects(hostScene, SCgNode::Type) == 3,
          "host must keep both duplicate nodes and add the new one");
    CHECK(countSceneObjects(guestScene, SCgNode::Type) == 3,
          "guest must keep both duplicate nodes and add the new one");

    bool hostPositionsOk = false;
    bool guestPositionsOk = false;
    for (QGraphicsItem *item : hostScene->items())
        if (item->type() == SCgNode::Type &&
            pointsNear(static_cast<SCgNode*>(item)->scenePos(), QPointF(120, 90)))
            hostPositionsOk = true;
    for (QGraphicsItem *item : guestScene->items())
        if (item->type() == SCgNode::Type &&
            pointsNear(static_cast<SCgNode*>(item)->scenePos(), QPointF(430, 140)))
            guestPositionsOk = true;
    CHECK(hostPositionsOk, "host duplicate node must stay at its position");
    CHECK(guestPositionsOk, "guest duplicate node must stay at its position");
    CHECK(host.serializeDocument() == guest.serializeDocument(),
          "host and guest must converge after an online SCS edit");

    guest._setObserver(0);
    host._setObserver(0);
    client.leave();
    server.stop();
}

static SCgPair *findPairBetween(SCgScene *scene, SCgNode *begin, SCgNode *end)
{
    if (!scene || !begin || !end)
        return 0;
    for (QGraphicsItem *item : scene->items())
    {
        if (!item || item->type() != SCgPair::Type)
            continue;
        SCgPair *pair = static_cast<SCgPair*>(item);
        if (pair->beginObject() == begin && pair->endObject() == end)
            return pair;
    }
    return 0;
}

static void testSimultaneousArrowAndScsEdits()
{
    SCgWindow host("live-arrow-scs-host");
    SCgWindow guest("live-arrow-scs-guest");
    host.setAttribute(Qt::WA_DeleteOnClose, false);
    guest.setAttribute(Qt::WA_DeleteOnClose, false);
    host.resize(1100, 720);
    guest.resize(1100, 720);
    host.show();
    guest.show();

    SCgScene *hostScene = host.findChild<SCgScene*>();
    SCgScene *guestScene = guest.findChild<SCgScene*>();
    CHECK(hostScene && guestScene, "arrow/SCS stress test needs both scenes");
    if (!hostScene || !guestScene)
        return;

    SCgNode *a = hostScene->createSCgNode(QPointF(120, 120));
    a->setIdtfValue("sim_a");
    a->setTypeAlias("node/const/perm/group");
    SCgNode *b = hostScene->createSCgNode(QPointF(460, 120));
    b->setIdtfValue("sim_b");
    b->setTypeAlias("node/const/perm/group");
    QVector<QPointF> points;
    points << QPointF(120, 120) << QPointF(290, 70) << QPointF(460, 120);
    SCgPair *ab = hostScene->createSCgPair(a, b, points);
    ab->setPoints(points);
    host.undoStack()->clear();

    CollabServer server;
    QString error;
    CHECK(server.start(0, &error), qPrintable("arrow/SCS server: " + error));
    server.setEditor(&host);
    server.setLocalName("Host");
    LiveForwardingObserver hostObserver(&server, 0);
    host._setObserver(&hostObserver);

    CollabClient client;
    CHECK(client.join(QUrl(QString("http://127.0.0.1:%1").arg(server.port())),
                      server.code(), "Guest", &guest, &error),
          qPrintable("arrow/SCS client: " + error));
    LiveForwardingObserver guestObserver(0, &client);
    guest._setObserver(&guestObserver);
    waitFor(1200);

    QPlainTextEdit *guestScs = guest.findChild<QPlainTextEdit*>("scsEditor");
    CHECK(guestScs != 0, "guest SCS editor must exist for stress test");
    if (!guestScs)
        return;

    for (int i = 0; i < 6; ++i)
    {
        SCgNode *hostA = findNodeByIdtf(hostScene, "sim_a");
        SCgNode *hostB = findNodeByIdtf(hostScene, "sim_b");
        SCgPair *hostPair = findPairBetween(hostScene, hostA, hostB);
        CHECK(hostPair != 0, "arrow between sim_a and sim_b must survive");
        if (hostPair)
        {
            hostPair->changePointPosition(1, QPointF(250 + i * 15, 60 + i * 20));
            server.notifyLocalChange();
        }

        // Edit SCS on the guest at the same time the host changes arrow
        // geometry; both sides must merge and converge without crashing.
        const QString current = guestScs->toPlainText();
        guestScs->setPlainText(current +
                QStringLiteral("sim_guest_%1 -> sim_b;;\n").arg(i));
        waitFor(430);
        client.notifyLocalChange();
        waitFor(260);
    }
    waitFor(900);

    const int hostNodes = countSceneObjects(hostScene, SCgNode::Type);
    const int guestNodes = countSceneObjects(guestScene, SCgNode::Type);
    CHECK(hostNodes >= 8 && guestNodes >= 8,
          "concurrent arrow and SCS edits must keep all nodes");
    CHECK(countSceneObjects(hostScene, SCgPair::Type) ==
          countSceneObjects(guestScene, SCgPair::Type),
          "concurrent edits must not duplicate arrows");
    CHECK(host.serializeDocument() == guest.serializeDocument(),
          "host and guest must converge after simultaneous arrow/SCS edits");

    guest._setObserver(0);
    host._setObserver(0);
    client.leave();
    server.stop();
}

static void testThreeParticipantFieldMerge()
{
    SCgWindow host("merge3-host");
    SCgWindow guest1("merge3-guest1");
    SCgWindow guest2("merge3-guest2");
    host.setAttribute(Qt::WA_DeleteOnClose, false);
    guest1.setAttribute(Qt::WA_DeleteOnClose, false);
    guest2.setAttribute(Qt::WA_DeleteOnClose, false);
    host.resize(1000, 700);
    guest1.resize(1000, 700);
    guest2.resize(1000, 700);
    host.show();
    guest1.show();
    guest2.show();

    SCgScene *hostScene = host.findChild<SCgScene*>();
    SCgScene *g1Scene = guest1.findChild<SCgScene*>();
    SCgScene *g2Scene = guest2.findChild<SCgScene*>();
    CHECK(hostScene && g1Scene && g2Scene, "three-way merge test needs all scenes");
    if (!hostScene || !g1Scene || !g2Scene)
        return;

    SCgNode *a = hostScene->createSCgNode(QPointF(100, 100));
    a->setIdtfValue("merge_a");
    SCgNode *b = hostScene->createSCgNode(QPointF(300, 100));
    b->setIdtfValue("merge_b");
    SCgNode *c = hostScene->createSCgNode(QPointF(500, 100));
    c->setIdtfValue("merge_c");
    host.undoStack()->clear();

    CollabServer server;
    QString error;
    CHECK(server.start(0, &error), qPrintable("merge3 server: " + error));
    server.setEditor(&host);
    server.setLocalName("Host");
    LiveForwardingObserver hostObserver(&server, 0);
    host._setObserver(&hostObserver);

    CollabClient client1;
    CollabClient client2;
    CHECK(client1.join(QUrl(QString("http://127.0.0.1:%1").arg(server.port())),
                       server.code(), "Guest 1", &guest1, &error),
          qPrintable("merge3 guest1: " + error));
    CHECK(client2.join(QUrl(QString("http://127.0.0.1:%1").arg(server.port())),
                       server.code(), "Guest 2", &guest2, &error),
          qPrintable("merge3 guest2: " + error));
    LiveForwardingObserver g1Observer(0, &client1);
    LiveForwardingObserver g2Observer(0, &client2);
    guest1._setObserver(&g1Observer);
    guest2._setObserver(&g2Observer);
    waitFor(1500);

    SCgNode *hostA = findNodeByIdtf(hostScene, "merge_a");
    SCgNode *g1B = findNodeByIdtf(g1Scene, "merge_b");
    SCgNode *g2C = findNodeByIdtf(g2Scene, "merge_c");
    CHECK(hostA && g1B && g2C, "all participants must have the initial graph");
    if (!hostA || !g1B || !g2C)
        return;

    // Three participants edit three different objects at the same time.
    hostScene->changeObjectPositionCommand(hostA, QPointF(150, 150));
    g1Scene->changeObjectPositionCommand(g1B, QPointF(350, 180));
    g2Scene->changeObjectPositionCommand(g2C, QPointF(550, 220));
    waitFor(1800);

    SCgNode *hA = findNodeByIdtf(hostScene, "merge_a");
    SCgNode *hB = findNodeByIdtf(hostScene, "merge_b");
    SCgNode *hC = findNodeByIdtf(hostScene, "merge_c");
    SCgNode *gA = findNodeByIdtf(g1Scene, "merge_a");
    SCgNode *gB = findNodeByIdtf(g1Scene, "merge_b");
    SCgNode *gC = findNodeByIdtf(g1Scene, "merge_c");
    SCgNode *tA = findNodeByIdtf(g2Scene, "merge_a");
    SCgNode *tB = findNodeByIdtf(g2Scene, "merge_b");
    SCgNode *tC = findNodeByIdtf(g2Scene, "merge_c");
    CHECK(hA && hB && hC && gA && gB && gC && tA && tB && tC,
          "all objects must survive three concurrent edits");
    if (hA && hB && hC && gA && gB && gC && tA && tB && tC)
    {
        CHECK(pointsNear(gA->scenePos(), QPointF(150, 150)) &&
              pointsNear(tA->scenePos(), QPointF(150, 150)),
              "host edit must reach both guests");
        CHECK(pointsNear(hB->scenePos(), QPointF(350, 180)) &&
              pointsNear(tB->scenePos(), QPointF(350, 180)),
              "guest 1 edit must reach host and guest 2");
        CHECK(pointsNear(hC->scenePos(), QPointF(550, 220)) &&
              pointsNear(gC->scenePos(), QPointF(550, 220)),
              "guest 2 edit must reach host and guest 1");
    }
    CHECK(host.serializeDocument() == guest1.serializeDocument() &&
          host.serializeDocument() == guest2.serializeDocument(),
          "three participants must converge");

    // Host moves node A while guest 1 renames the same node concurrently.
    // Field-level patches must preserve both changes.
    hostA = findNodeByIdtf(hostScene, "merge_a");
    SCgNode *g1A = findNodeByIdtf(g1Scene, "merge_a");
    CHECK(hostA && g1A, "node A must exist before the field merge");
    if (!hostA || !g1A)
        return;
    hostScene->changeObjectPositionCommand(hostA, QPointF(180, 190));
    g1A->setIdtfValue("merge_a_renamed");
    client1.notifyLocalChange();
    waitFor(1800);

    SCgNode *hRenamed = findNodeByIdtf(hostScene, "merge_a_renamed");
    SCgNode *gRenamed = findNodeByIdtf(g1Scene, "merge_a_renamed");
    SCgNode *tRenamed = findNodeByIdtf(g2Scene, "merge_a_renamed");
    CHECK(hRenamed && gRenamed && tRenamed,
          "concurrent idtf change must survive on all participants");
    if (hRenamed && gRenamed && tRenamed)
    {
        CHECK(pointsNear(hRenamed->scenePos(), QPointF(180, 190)) &&
              pointsNear(gRenamed->scenePos(), QPointF(180, 190)) &&
              pointsNear(tRenamed->scenePos(), QPointF(180, 190)),
              "concurrent position change of the same object must survive");
    }
    CHECK(host.serializeDocument() == guest1.serializeDocument() &&
          host.serializeDocument() == guest2.serializeDocument(),
          "participants must converge after a field-level merge");

    // Sequential edits of the same field: the later writer wins everywhere.
    hostScene->changeObjectPositionCommand(
                findNodeByIdtf(hostScene, "merge_a_renamed"), QPointF(200, 200));
    waitFor(700);
    g2Scene->changeObjectPositionCommand(
                findNodeByIdtf(g2Scene, "merge_a_renamed"), QPointF(220, 210));
    waitFor(1800);
    hRenamed = findNodeByIdtf(hostScene, "merge_a_renamed");
    gRenamed = findNodeByIdtf(g1Scene, "merge_a_renamed");
    tRenamed = findNodeByIdtf(g2Scene, "merge_a_renamed");
    CHECK(hRenamed && gRenamed && tRenamed &&
          pointsNear(hRenamed->scenePos(), QPointF(220, 210)) &&
          pointsNear(gRenamed->scenePos(), QPointF(220, 210)) &&
          pointsNear(tRenamed->scenePos(), QPointF(220, 210)),
          "last writer must win for the same field");
    CHECK(host.serializeDocument() == guest1.serializeDocument() &&
          host.serializeDocument() == guest2.serializeDocument(),
          "participants must converge after same-field edits");

    guest1._setObserver(0);
    guest2._setObserver(0);
    host._setObserver(0);
    client1.leave();
    client2.leave();
    server.stop();
}

static void testRepeatedConcurrentEdits()
{
    SCgWindow host("repeat-host");
    SCgWindow guest("repeat-guest");
    host.setAttribute(Qt::WA_DeleteOnClose, false);
    guest.setAttribute(Qt::WA_DeleteOnClose, false);
    host.resize(1000, 700);
    guest.resize(1000, 700);
    host.show();
    guest.show();

    SCgScene *hostScene = host.findChild<SCgScene*>();
    SCgScene *guestScene = guest.findChild<SCgScene*>();
    CHECK(hostScene && guestScene, "repeat test needs both scenes");
    if (!hostScene || !guestScene)
        return;

    SCgNode *a = hostScene->createSCgNode(QPointF(100, 100));
    a->setIdtfValue("repeat_a");
    SCgNode *b = hostScene->createSCgNode(QPointF(400, 100));
    b->setIdtfValue("repeat_b");
    host.undoStack()->clear();

    CollabServer server;
    QString error;
    CHECK(server.start(0, &error), qPrintable("repeat server: " + error));
    server.setEditor(&host);
    server.setLocalName("Host");
    LiveForwardingObserver hostObserver(&server, 0);
    host._setObserver(&hostObserver);

    CollabClient client;
    CHECK(client.join(QUrl(QString("http://127.0.0.1:%1").arg(server.port())),
                      server.code(), "Guest", &guest, &error),
          qPrintable("repeat guest: " + error));
    LiveForwardingObserver guestObserver(0, &client);
    guest._setObserver(&guestObserver);
    waitFor(1300);

    QPointF lastA;
    QPointF lastB;
    for (int i = 0; i < 10; ++i)
    {
        SCgNode *hostA = findNodeByIdtf(hostScene, "repeat_a");
        SCgNode *guestB = findNodeByIdtf(guestScene, "repeat_b");
        CHECK(hostA && guestB, "nodes must stay available during repeated edits");
        if (!hostA || !guestB)
            return;
        lastA = QPointF(100 + i * 13, 100 + i * 7);
        lastB = QPointF(400 + i * 11, 100 + i * 5);
        hostScene->changeObjectPositionCommand(hostA, lastA);
        guestScene->changeObjectPositionCommand(guestB, lastB);
        waitFor(240);
    }
    waitFor(1800);

    SCgNode *hA = findNodeByIdtf(hostScene, "repeat_a");
    SCgNode *gA = findNodeByIdtf(guestScene, "repeat_a");
    SCgNode *hB = findNodeByIdtf(hostScene, "repeat_b");
    SCgNode *gB = findNodeByIdtf(guestScene, "repeat_b");
    CHECK(hA && gA && hB && gB, "nodes must survive repeated concurrent edits");
    if (hA && gA && hB && gB)
    {
        CHECK(pointsNear(hA->scenePos(), lastA) && pointsNear(gA->scenePos(), lastA),
              "latest host edit must reach both participants");
        CHECK(pointsNear(hB->scenePos(), lastB) && pointsNear(gB->scenePos(), lastB),
              "latest guest edit must reach both participants");
    }
    CHECK(host.serializeDocument() == guest.serializeDocument(),
          "participants must converge after repeated concurrent edits");

    // While the guest is interacting, several host revisions arrive.  None
    // of them may be marked as seen while the remote state is deferred.
    SCgView *guestView = guest.findChild<SCgView*>();
    SCgNode *hostA = findNodeByIdtf(hostScene, "repeat_a");
    CHECK(guestView && hostA, "guest view and host node must exist");
    if (guestView && hostA)
    {
        const QPointF downPos = findNodeByIdtf(guestScene, "repeat_b")->scenePos();
        QGraphicsSceneMouseEvent press(QEvent::GraphicsSceneMousePress);
        press.setScenePos(downPos);
        press.setButton(Qt::LeftButton);
        press.setButtons(Qt::LeftButton);
        press.setButtonDownScenePos(Qt::LeftButton, downPos);
        press.setLastScenePos(downPos);
        press.setWidget(guestView->viewport());
        press.setAccepted(false);
        QApplication::sendEvent(guestScene, &press);

        hostScene->changeObjectPositionCommand(hostA, QPointF(700, 700));
        waitFor(300);
        hostScene->changeObjectPositionCommand(
                    findNodeByIdtf(hostScene, "repeat_a"), QPointF(750, 720));
        waitFor(300);
        SCgNode *guestB = findNodeByIdtf(guestScene, "repeat_b");
        guestScene->changeObjectPositionCommand(guestB, QPointF(450, 450));
        waitFor(500);

        QGraphicsSceneMouseEvent release(QEvent::GraphicsSceneMouseRelease);
        release.setScenePos(QPointF(450, 450));
        release.setLastScenePos(QPointF(450, 450));
        release.setButton(Qt::LeftButton);
        release.setButtons(Qt::NoButton);
        release.setButtonDownScenePos(Qt::LeftButton, downPos);
        release.setWidget(guestView->viewport());
        release.setAccepted(false);
        QApplication::sendEvent(guestScene, &release);
        waitFor(2000);

        SCgNode *hA2 = findNodeByIdtf(hostScene, "repeat_a");
        SCgNode *gA2 = findNodeByIdtf(guestScene, "repeat_a");
        SCgNode *hB2 = findNodeByIdtf(hostScene, "repeat_b");
        SCgNode *gB2 = findNodeByIdtf(guestScene, "repeat_b");
        CHECK(hA2 && gA2 && hB2 && gB2,
              "deferred multi-revision test must keep all nodes");
        if (hA2 && gA2 && hB2 && gB2)
        {
            CHECK(pointsNear(gA2->scenePos(), QPointF(750, 720)),
                  "guest must receive the latest host revision after interaction");
            CHECK(pointsNear(hB2->scenePos(), QPointF(450, 450)),
                  "guest edit made during interaction must merge back");
        }
        CHECK(host.serializeDocument() == guest.serializeDocument(),
              "participants must converge after deferred updates");
    }

    guest._setObserver(0);
    host._setObserver(0);
    client.leave();
    server.stop();
}

static void testLocalRoomPassword()
{
    SCgWindow hostWindow("password-host");
    SCgWindow guestWindow("password-guest");
    hostWindow.setAttribute(Qt::WA_DeleteOnClose, false);
    guestWindow.setAttribute(Qt::WA_DeleteOnClose, false);
    CHECK(hostWindow.deserializeDocument(stateWithIdtf("Password room")),
          "password host document must load");
    hostWindow.undoStack()->clear();

    CollabServer server;
    QString error;
    CHECK(server.start(0, &error), qPrintable("password server: " + error));
    server.setEditor(&hostWindow);
    server.setLocalName("Host");
    server.setPassword(QStringLiteral("s3cret"));

    CollabClient client;
    bool authFailed = false;
    QString authMessage;
    QObject::connect(&client, &CollabClient::authFailed,
                     [&](const QString &message) {
        authFailed = true;
        authMessage = message;
    });
    const QUrl url(QString("http://127.0.0.1:%1").arg(server.port()));
    CHECK(client.join(url, server.code(), "Guest", &guestWindow, &error,
                      QStringLiteral("wrong")),
          qPrintable("wrong-password join must start: " + error));
    waitFor(900);
    CHECK(authFailed, "wrong room password must emit authFailed");
    CHECK(!authMessage.isEmpty(), "wrong room password must produce a message");
    CHECK(!client.isConnected(), "wrong room password must not connect");

    authFailed = false;
    CHECK(client.join(url, server.code(), "Guest", &guestWindow, &error,
                      QStringLiteral("s3cret")),
          qPrintable("correct-password join must start: " + error));
    waitFor(1200);
    CHECK(!authFailed, "correct room password must not fail authentication");
    CHECK(client.isConnected(), "correct room password must connect");
    CHECK(guestWindow.serializeDocument().contains("Password room"),
          "correct room password must receive the host document");
    client.leave();
    server.stop();
}

static void testCloudRelayIfRequested()
{
    const QString base = qEnvironmentVariable("KBE_CLOUD_TEST_URL").trimmed();
    if (base.isEmpty())
        return;
    QString baseUrl = base;
    while (baseUrl.endsWith(QLatin1Char('/')))
        baseUrl.chop(1);

    SCgWindow hostWindow("cloud-host");
    SCgWindow guestWindow("cloud-guest");
    CHECK(hostWindow.deserializeDocument(stateWithIdtf("Cloud initial")),
          "cloud host document must accept a state");
    hostWindow.undoStack()->clear();

    QNetworkAccessManager network;
    QNetworkRequest createRequest(QUrl(baseUrl + QStringLiteral("/rooms")));
    createRequest.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    QJsonObject roomBody;
    roomBody["title"] = "KBE test room";
    roomBody["host"] = "CloudHost";
    QNetworkReply *createReply = network.post(
                createRequest, QJsonDocument(roomBody).toJson(QJsonDocument::Compact));
    QEventLoop createLoop;
    QObject::connect(createReply, &QNetworkReply::finished, &createLoop, &QEventLoop::quit);
    QTimer::singleShot(8000, &createLoop, &QEventLoop::quit);
    createLoop.exec();
    const QString code = QJsonDocument::fromJson(createReply->readAll()).object()
            .value("code").toString();
    createReply->deleteLater();
    CHECK(!code.isEmpty(), "cloud relay must create a room");

    CollabClient hostClient;
    CollabClient guestClient;
    QString error;
    CHECK(hostClient.join(QUrl(baseUrl), code, "CloudHost", &hostWindow, &error),
          qPrintable("cloud host must join: " + error));
    waitFor(700);
    hostClient.publishCurrentState();
    waitFor(900);
    CHECK(guestClient.join(QUrl(baseUrl), code, "CloudGuest", &guestWindow, &error),
          qPrintable("cloud guest must join: " + error));
    waitFor(1400);
    CHECK(guestWindow.serializeDocument().contains("Cloud initial"),
          "cloud guest must receive the host document");
    CHECK(hostWindow.serializeDocument().contains("Cloud initial"),
          "cloud host must keep its initial document");

    CHECK(guestWindow.deserializeDocument(stateWithIdtf("Cloud guest edit")),
          "cloud guest edit must apply locally");
    guestClient.notifyLocalChange();
    waitFor(1600);
    CHECK(hostWindow.serializeDocument().contains("Cloud guest edit"),
          "cloud host must receive the guest edit");

    CHECK(hostWindow.deserializeDocument(stateWithIdtf("Cloud host edit")),
          "cloud host edit must apply locally");
    hostClient.notifyLocalChange();
    waitFor(1600);
    CHECK(guestWindow.serializeDocument().contains("Cloud host edit"),
          "cloud guest must receive the host edit");

    guestClient.leave();
    hostClient.leave();
    QNetworkRequest deleteRequest(QUrl(baseUrl + QStringLiteral("/rooms?code=") + code));
    QNetworkReply *deleteReply = network.sendCustomRequest(deleteRequest, "DELETE");
    QEventLoop deleteLoop;
    QObject::connect(deleteReply, &QNetworkReply::finished, &deleteLoop, &QEventLoop::quit);
    QTimer::singleShot(4000, &deleteLoop, &QEventLoop::quit);
    deleteLoop.exec();
    deleteReply->deleteLater();
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    SCgWindow hostWindow("host");
    SCgWindow guestWindow("guest");
    SCgWindow secondGuestWindow("guest-2");
    hostWindow.resize(1000, 700);
    guestWindow.resize(1000, 700);
    secondGuestWindow.resize(1000, 700);
    hostWindow.show();
    guestWindow.show();
    secondGuestWindow.show();

    CHECK(hostWindow.deserializeDocument(stateWithIdtf("Host initial")),
          "host document must accept a state");
    hostWindow.undoStack()->clear();

    CollabServer server;
    QString error;
    CHECK(server.start(0, &error), qPrintable("host must start: " + error));
    server.setEditor(&hostWindow);
    server.setLocalName("Host");

    const auto localCursors = [](const QVector<CollaborationCursor> &all,
                                 const QString &localName) {
        QVector<CollaborationCursor> remote;
        for (const CollaborationCursor &cursor : all)
            if (cursor.name != localName)
                remote.append(cursor);
        return remote;
    };
    QObject::connect(&server, &CollabServer::cursorsChanged,
                     [&](const QVector<CollaborationCursor> &cursors) {
        hostWindow.setCollaborationCursors(localCursors(cursors, "Host"));
    });

    CollabClient client;
    CHECK(client.join(QUrl(QString("http://127.0.0.1:%1").arg(server.port())),
                      server.code(), "Guest", &guestWindow, &error),
          qPrintable("guest must join: " + error));

    QObject::connect(&client, &CollabClient::cursorsChanged,
                     [&](const QVector<CollaborationCursor> &cursors) {
        guestWindow.setCollaborationCursors(localCursors(cursors, "Guest"));
    });

    waitFor(1200);
    CHECK(guestWindow.serializeDocument().contains("Host initial"),
          "guest must receive the initial host document");

    // Pointer synchronisation: screen positions are converted to scene
    // coordinates by the editor and rendered by the other participant.
    SCgView *hostView = hostWindow.findChild<SCgView*>();
    SCgView *guestView = guestWindow.findChild<SCgView*>();
    SCgMinimap *guestMinimap = guestWindow.findChild<SCgMinimap*>();
    CHECK(hostView && guestView, "both windows must expose a graph view");
    CHECK(guestMinimap, "the guest window must expose a minimap");

    QMouseEvent hostMove(QEvent::MouseMove, QPointF(180, 140),
                         Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(hostView->viewport(), &hostMove);
    waitFor(1700);
    CHECK(guestView->remoteCursorCount() >= 1,
          "guest must see the host cursor");
    bool foundHostCursor = false;
    for (const CollaborationCursor &cursor : guestView->collaborationCursors())
    {
        if (cursor.name != "Host")
            continue;
        foundHostCursor = true;
        CHECK(cursor.color.isValid(), "host cursor must have a bright colour");
        CHECK(!cursor.inText, "host graph cursor must not be marked as text");
    }
    CHECK(foundHostCursor, "guest must receive the host cursor under its name");
    if (qEnvironmentVariableIsSet("KBE_CURSOR_SHOT"))
        guestView->grab().save(qEnvironmentVariable("KBE_CURSOR_SHOT"));
    if (guestMinimap)
    {
        CHECK(guestMinimap->remoteCursorCount() >= 1,
              "the minimap must mark remote participant cursors");
        if (qEnvironmentVariableIsSet("KBE_CURSOR_MINIMAP_SHOT"))
            guestMinimap->grab().save(qEnvironmentVariable("KBE_CURSOR_MINIMAP_SHOT"));
    }

    // Force the host cursor outside the guest viewport to exercise the edge
    // arrow.  The cursor remains inside the scene, so the minimap still shows
    // its point.
    if (qEnvironmentVariableIsSet("KBE_CURSOR_EDGE_SHOT") && guestView)
    {
        QPointF hostPoint;
        for (const CollaborationCursor &cursor : guestView->collaborationCursors())
            if (cursor.name == "Host")
                hostPoint = cursor.scenePosition;
        const QRectF oldSceneRect = guestView->sceneRect();
        guestView->setSceneRect(oldSceneRect.adjusted(-3000, -3000, 3000, 3000));
        guestView->setTransform(QTransform::fromScale(4.0, 4.0));
        guestView->centerOn(hostPoint + QPointF(1200, 1200));
        if (guestMinimap)
            guestMinimap->hide();
        waitFor(150);
        guestWindow.grab().save(qEnvironmentVariable("KBE_CURSOR_EDGE_SHOT"));
        guestView->resetTransform();
        guestView->setSceneRect(oldSceneRect);
        guestView->centerOn(hostPoint);
        if (guestMinimap)
            guestMinimap->show();
        waitFor(100);
    }

    QMouseEvent guestMove(QEvent::MouseMove, QPointF(260, 200),
                          Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(guestView->viewport(), &guestMove);
    waitFor(1700);
    CHECK(hostView->remoteCursorCount() >= 1,
          "host must see the guest cursor");
    bool foundGuestCursor = false;
    for (const CollaborationCursor &cursor : hostView->collaborationCursors())
        if (cursor.name == "Guest")
            foundGuestCursor = true;
    CHECK(foundGuestCursor, "host must receive the guest cursor under its name");

    // The SCS panel gets its own caret and name badge.
    QPlainTextEdit *guestScs = guestWindow.findChild<QPlainTextEdit*>("scsEditor");
    QPlainTextEdit *hostScs = hostWindow.findChild<QPlainTextEdit*>("scsEditor");
    SCgScsPanel *hostScsPanel = hostWindow.findChild<SCgScsPanel*>();
    CHECK(guestScs && hostScs && hostScsPanel, "both windows must expose SCS panels");
    if (guestScs)
    {
        QMouseEvent scsMove(QEvent::MouseMove, QPointF(80, 30),
                            Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(guestScs->viewport(), &scsMove);
        waitFor(1700);
        CHECK(hostScsPanel->remoteCursorCount() >= 1,
              "host must see the guest SCS caret");
        if (qEnvironmentVariableIsSet("KBE_CURSOR_SCS_SHOT"))
            hostWindow.grab().save(qEnvironmentVariable("KBE_CURSOR_SCS_SHOT"));
    }

    CHECK(hostWindow.deserializeDocument(stateWithIdtf("Host edit")),
          "host edit must apply");
    server.notifyLocalChange();
    waitFor(1000);
    CHECK(guestWindow.serializeDocument().contains("Host edit"),
          "guest must receive a host edit");

    CHECK(guestWindow.deserializeDocument(stateWithIdtf("Guest edit")),
          "guest edit must apply");
    client.notifyLocalChange();
    waitFor(1200);
    CHECK(hostWindow.serializeDocument().contains("Guest edit"),
          "host must receive a guest edit");

    // Second participant joins after the session is already running.
    CollabClient secondClient;
    CHECK(secondClient.join(QUrl(QString("http://127.0.0.1:%1").arg(server.port())),
                            server.code(), "Guest 2", &secondGuestWindow, &error),
          qPrintable("second guest must join: " + error));
    waitFor(1200);
    CHECK(secondGuestWindow.serializeDocument().contains("Guest edit"),
          "a late participant must receive the current document");

    // Mixed SCG+SCS projects: an SCS edit on one side must appear in the
    // other SCS panel, not just in the graph snapshot.
    if (guestScs && hostScs)
    {
        guestScs->setPlainText(QStringLiteral("GuestScs -> synced;;\n"));
        waitFor(650);
        client.notifyLocalChange();
        waitFor(1700);
        CHECK(hostWindow.serializeDocument().contains("GuestScs"),
              "host graph must receive a guest SCS edit");
        CHECK(hostScs->toPlainText().contains("GuestScs"),
              "host SCS panel must show a guest SCS edit");

        hostScs->setPlainText(QStringLiteral("HostScs -> synced;;\n"));
        waitFor(650);
        server.notifyLocalChange();
        waitFor(1700);
        CHECK(guestWindow.serializeDocument().contains("HostScs"),
              "guest graph must receive a host SCS edit");
        CHECK(guestScs->toPlainText().contains("HostScs"),
              "guest SCS panel must show a host SCS edit");
    }

    // The second participant edits; both other documents converge.
    CHECK(secondGuestWindow.deserializeDocument(stateWithIdtf("Second guest edit")),
          "second guest edit must apply");
    secondClient.notifyLocalChange();
    waitFor(1500);
    CHECK(hostWindow.serializeDocument().contains("Second guest edit"),
          "host must receive the second guest edit");
    CHECK(guestWindow.serializeDocument().contains("Second guest edit"),
          "the other guest must receive the second guest edit");

    secondClient.leave();
    client.leave();
    server.stop();

    testCloudRelayIfRequested();

    testConcurrentEditsWhileDragging();
    testHostDrawingKeepsGuestEdit();
    testScsEditKeepsDuplicateNodesOnline();
    testSimultaneousArrowAndScsEdits();
    testThreeParticipantFieldMerge();
    testRepeatedConcurrentEdits();
    testLocalRoomPassword();

    if (failures == 0)
    {
        std::printf("All live-session tests passed.\n");
        return 0;
    }

    std::fprintf(stderr, "%d test(s) failed.\n", failures);
    return 1;
}
