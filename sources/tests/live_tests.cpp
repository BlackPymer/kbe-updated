/*
 * End-to-end live-session test: two real SCg documents, embedded host and
 * HTTP client.  Run with QT_QPA_PLATFORM=offscreen ./bin/live_tests
 */

#include "scgwindow.h"
#include "collaboration/collabserver.h"
#include "collaboration/collabclient.h"

#include <QApplication>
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

    CHECK(hostWindow.deserializeDocument(stateWithIdtf("Host initial")),
          "host document must accept a state");
    hostWindow.undoStack()->clear();

    CollabServer server;
    QString error;
    CHECK(server.start(0, &error), qPrintable("host must start: " + error));
    server.setEditor(&hostWindow);

    CollabClient client;
    CHECK(client.join(QUrl(QString("http://127.0.0.1:%1").arg(server.port())),
                      server.code(), "Guest", &guestWindow, &error),
          qPrintable("guest must join: " + error));

    waitFor(1200);
    CHECK(guestWindow.serializeDocument().contains("Host initial"),
          "guest must receive the initial host document");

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
