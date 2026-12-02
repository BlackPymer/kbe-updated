/*
 * UI-level regression tests for the SCg canvas.
 *
 * Simulates the exact gesture that used to crash: dragging an arrow endpoint
 * and releasing it over empty canvas.
 */

#include "scgwindow.h"
#include "scgview.h"
#include "scgscene.h"
#include "scgnode.h"
#include "scgpair.h"
#include "scgpointgraphicsitem.h"

#include <QApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>
#include <QTimer>

#include <cstdio>

static int failures = 0;

#define CHECK(condition, message)                                              \
    do {                                                                       \
        if (!(condition)) {                                                    \
            std::fprintf(stderr, "FAIL: %s (line %d)\n", message, __LINE__);   \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static QByteArray twoNodePairState()
{
    QJsonArray objects;

    QJsonObject a;
    a["uid"] = "aaaaaaaa-1111-1111-1111-111111111111";
    a["kind"] = "node";
    a["type_alias"] = "node/const/general";
    a["idtf"] = "A";
    a["x"] = 120;
    a["y"] = 160;
    objects.append(a);

    QJsonObject b;
    b["uid"] = "bbbbbbbb-1111-1111-1111-111111111111";
    b["kind"] = "node";
    b["type_alias"] = "node/const/general";
    b["idtf"] = "B";
    b["x"] = 420;
    b["y"] = 160;
    objects.append(b);

    QJsonObject pair;
    pair["uid"] = "cccccccc-1111-1111-1111-111111111111";
    pair["kind"] = "pair";
    pair["type_alias"] = "pair/const/pos/perm/orient/accessory";
    pair["begin"] = a["uid"];
    pair["end"] = b["uid"];
    pair["begin_dot"] = 0;
    pair["end_dot"] = 0;
    QJsonArray points;
    points.append(QJsonArray() << 120 << 160);
    points.append(QJsonArray() << 420 << 160);
    pair["points"] = points;
    objects.append(pair);

    QJsonObject root;
    root["format"] = "kbe-state";
    root["version"] = 2;
    root["objects"] = objects;
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

class CountingObserver : public EditorObserverInterface
{
public:
    int changed = 0;
    void updateEvent(EditorInterface *, EditEvents event) override
    {
        if (event == ContentChanged)
            ++changed;
    }
};

static QByteArray oneNodeState()
{
    QJsonObject node;
    node["uid"] = "dddddddd-1111-1111-1111-111111111111";
    node["kind"] = "node";
    node["type_alias"] = "node/const/general";
    node["idtf"] = "Drag me";
    node["x"] = 220;
    node["y"] = 220;

    QJsonObject root;
    root["format"] = "kbe-state";
    root["version"] = 2;
    root["objects"] = QJsonArray() << node;
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    SCgWindow window("ui-test");
    // MainWindow manages tab deletion; standalone test windows should not
    // self-delete on close (otherwise the stack object is destroyed twice).
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.resize(900, 650);
    window.show();

    CHECK(window.deserializeDocument(twoNodePairState()), "document must load");
    QTest::qWait(150);

    SCgView *view = window.findChild<SCgView*>();
    CHECK(view != 0, "canvas view must exist");
    if (!view)
        return 1;

    SCgScene *scene = qobject_cast<SCgScene*>(view->scene());
    CHECK(scene != 0, "canvas scene must exist");
    if (!scene)
        return 1;

    SCgPair *pair = 0;
    for (QGraphicsItem *item : scene->items())
        if (item->type() == SCgPair::Type)
            pair = static_cast<SCgPair*>(item);
    CHECK(pair != 0, "pair must exist");
    if (!pair)
        return 1;

    pair->createPointObjects();
    QTest::qWait(50);

    SCgIncidentPointGraphicsItem *endHandle = 0;
    for (QGraphicsItem *child : pair->childItems())
        if (child->type() == SCgIncidentPointGraphicsItem::Type)
        {
            SCgIncidentPointGraphicsItem *candidate =
                    static_cast<SCgIncidentPointGraphicsItem*>(child);
            if (candidate->pointIndex() == pair->points().size() - 1)
                endHandle = candidate;
        }

    CHECK(endHandle != 0, "end handle must exist");
    if (!endHandle)
        return 1;

    const QPoint from = view->mapFromScene(endHandle->scenePos());
    const QPoint to = view->mapFromScene(QPointF(760, 520));

    QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::NoModifier, from);
    QTest::mouseMove(view->viewport(), to, 40);
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::NoModifier, to);
    QTest::qWait(120);

    CHECK(pair->beginObject() != 0 && pair->endObject() != 0,
          "releasing an arrow over empty canvas must snap it back safely");
    CHECK(pair->scenePoints().size() >= 2, "pair geometry must stay valid");

    // Every undo-stack command must emit ContentChanged, not only the first
    // clean→dirty transition.  This is what live collaboration relies on.
    CountingObserver observer;
    window._setObserver(&observer);
    SCgScene *observerScene = window.findChild<SCgScene*>();
    if (observerScene)
    {
        observer.changed = 0;
        observerScene->createNodeCommand(QPointF(600, 200), 0);
        observerScene->createNodeCommand(QPointF(700, 200), 0);
        CHECK(observer.changed >= 2,
              "each edit must notify the collaboration observer");
    }
    window._setObserver(0);

    window.close();

    // Visual regression helper: drag a node and capture the canvas when
    // KBE_UI_DRAG_SHOT is set (used to check for paint trails).
    if (qEnvironmentVariableIsSet("KBE_UI_DRAG_SHOT"))
    {
        SCgWindow dragWindow("drag-test");
        dragWindow.setAttribute(Qt::WA_DeleteOnClose, false);
        dragWindow.resize(900, 650);
        dragWindow.show();
        dragWindow.deserializeDocument(oneNodeState());
        QTest::qWait(150);

        SCgView *dragView = dragWindow.findChild<SCgView*>();
        SCgScene *dragScene = dragView ? qobject_cast<SCgScene*>(dragView->scene()) : 0;
        SCgNode *dragNode = 0;
        if (dragScene)
            for (QGraphicsItem *item : dragScene->items())
                if (item->type() == SCgNode::Type)
                    dragNode = static_cast<SCgNode*>(item);

        if (dragView && dragNode)
        {
            dragNode->setSelected(true);
            const QPoint from = dragView->mapFromScene(dragNode->scenePos());
            const QPoint to = from + QPoint(260, 120);
            QTest::mousePress(dragView->viewport(), Qt::LeftButton, Qt::NoModifier, from);
            QTest::mouseMove(dragView->viewport(), to, 80);
            QTest::mouseRelease(dragView->viewport(), Qt::LeftButton, Qt::NoModifier, to);
            QTest::qWait(80);
            dragView->grab().save(qEnvironmentVariable("KBE_UI_DRAG_SHOT"));
        }
        dragWindow.close();
    }

    if (failures == 0)
    {
        std::printf("All UI tests passed.\n");
        return 0;
    }

    std::fprintf(stderr, "%d test(s) failed.\n", failures);
    return 1;
}
