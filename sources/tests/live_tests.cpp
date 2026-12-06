/*
 * End-to-end live-session test: two real SCg documents, embedded host and
 * HTTP client.  Run with QT_QPA_PLATFORM=offscreen ./bin/live_tests
 */

#include "scgwindow.h"
#include "scgview.h"
#include "scgminimap.h"
#include "scs/scspanel.h"
#include "collaboration/collabserver.h"
#include "collaboration/collabclient.h"

#include <QApplication>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <QUrl>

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
    node["type_alias"] = "node/const/general";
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

    if (failures == 0)
    {
        std::printf("All live-session tests passed.\n");
        return 0;
    }

    std::fprintf(stderr, "%d test(s) failed.\n", failures);
    return 1;
}
