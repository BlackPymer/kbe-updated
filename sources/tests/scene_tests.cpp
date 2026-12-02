/*
 * Headless regression tests for the SCg scene.
 *
 * Run with:  QT_QPA_PLATFORM=offscreen ./bin/kbe_tests
 */

#include "scgscene.h"
#include "scgnode.h"
#include "scgpair.h"
#include "scgbus.h"
#include "scgcontour.h"
#include "gwf/gwffilewriter.h"
#include "gwf/gwffileloader.h"
#include "gwf/gwfobjectinforeader.h"
#include "scgobjectsinfo.h"

#include <QApplication>
#include <QDomDocument>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUndoStack>
#include <QtMath>

#include <cstdio>

static int failures = 0;

#define CHECK(condition, message)                                              \
    do {                                                                       \
        if (!(condition)) {                                                    \
            std::fprintf(stderr, "FAIL: %s (line %d)\n", message, __LINE__);   \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static bool pointsClose(const QPointF &a, const QPointF &b, qreal eps = 0.75)
{
    return QLineF(a, b).length() <= eps;
}

static void testBusExtensionKeepsArrowAnchor()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    SCgNode *owner = scene.createSCgNode(QPointF(0, 0));
    owner->setTypeAlias("node/const/general");
    owner->setIdtfValue("owner");

    SCgNode *target = scene.createSCgNode(QPointF(160, 40));
    target->setTypeAlias("node/const/general");
    target->setIdtfValue("target");

    // Deliberately a two-point bus: this is the single-segment case where a
    // relative dot moves every attached arrow when the endpoint is dragged.
    QVector<QPointF> busPoints;
    busPoints << QPointF(0, 10) << QPointF(0, 160);
    SCgBus *bus = scene.createSCgBus(busPoints, owner);
    bus->setPoints(busPoints);

    SCgPair *pair = scene.createSCgPair(bus, target,
                                        QVector<QPointF>() << QPointF(0, 120)
                                                           << QPointF(160, 40));
    pair->setBeginDot(0.5f);
    pair->setEndDot(0.f);
    pair->positionChanged();

    const QPointF before = pair->scenePoints().first();

    // Insert a bend point into the first bus segment.  This shifts every
    // sector index after it; the arrow must stay at the same place.
    scene.addPointCommand(bus, QPointF(0, 45));
    const QPointF after = pair->scenePoints().first();

    CHECK(pointsClose(before, after, 1.5),
          "arrow anchored to a bus must not jump when a bend point is inserted");
    CHECK(bus->points().size() == 3, "bus must gain exactly one point");

    // Stretching the bus by dragging its end handle must not move attached
    // arrows either (the single-segment case is the important one).
    QVector<QPointF> beforeStretch = bus->points();
    QPointF endLocal = beforeStretch.last();
    const QPointF anchorBeforeStretch = pair->scenePoints().first();
    bus->changePointPosition(bus->points().size() - 1, endLocal + QPointF(0, 120));
    const QPointF anchorAfterStretch = pair->scenePoints().first();
    CHECK(pointsClose(anchorBeforeStretch, anchorAfterStretch, 1.5),
          "stretching a bus must not move arrows attached to it");

    // Dragging the bus body must not move its owner node.
    const QPointF ownerBefore = owner->pos();
    bus->setPos(bus->pos() + QPointF(40, 30));
    CHECK(pointsClose(owner->pos(), ownerBefore, 0.01),
          "moving a bus must not drag its owner node (and all of its arrows)");
}

static void testDetachedArrowDoesNotCrash()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    SCgNode *a = scene.createSCgNode(QPointF(0, 0));
    SCgNode *b = scene.createSCgNode(QPointF(100, 0));
    SCgPair *pair = scene.createSCgPair(a, b,
                                        QVector<QPointF>() << QPointF(0, 0)
                                                           << QPointF(100, 0));

    // This used to dereference a null endpoint when the user released an
    // arrow over empty canvas.
    pair->setEndObject(0);
    pair->positionChanged();
    pair->updateShape();
    pair->changePointPosition(0, QPointF(10, 10));
    pair->setEndObject(b);
    pair->positionChanged();

    CHECK(pair->endObject() == b, "pair must survive a transient null endpoint");
}

static void testMultiSelectionDeleteIsUndoable()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    SCgNode *a = scene.createSCgNode(QPointF(0, 0));
    SCgNode *b = scene.createSCgNode(QPointF(50, 0));
    SCgNode *c = scene.createSCgNode(QPointF(100, 0));

    a->setSelected(true);
    b->setSelected(true);

    scene.deleteSelObjectsCommand();
    CHECK(a->scene() == 0 && b->scene() == 0,
          "both selected nodes must be deleted in one operation");
    CHECK(c->scene() == &scene, "unselected node must stay");

    undo.undo();
    CHECK(a->scene() == &scene && b->scene() == &scene,
          "one undo must restore every object of a multi-delete");

    undo.redo();
    CHECK(a->scene() == 0 && b->scene() == 0,
          "one redo must delete every object of a multi-delete");
}

static void testSerializationRoundTrip()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    SCgNode *a = scene.createSCgNode(QPointF(10, 20));
    a->setIdtfValue("A");
    SCgNode *b = scene.createSCgNode(QPointF(110, 20));
    b->setIdtfValue("B");
    scene.createSCgPair(a, b, QVector<QPointF>() << QPointF(10, 20) << QPointF(110, 20));

    QVector<QPointF> busPoints;
    busPoints << QPointF(10, 30) << QPointF(10, 120);
    scene.createSCgBus(busPoints, a);

    const QByteArray state = scene.serializeState();

    QUndoStack undo2;
    SCgScene scene2(&undo2);
    QString error;
    CHECK(scene2.applyState(state, &error),
          qPrintable(QString("state must apply: %1").arg(error)));

    int nodes = 0, pairs = 0, buses = 0, contours = 0;
    for (QGraphicsItem *item : scene2.items())
    {
        switch (item->type())
        {
        case SCgNode::Type: ++nodes; break;
        case SCgPair::Type: ++pairs; break;
        case SCgBus::Type: ++buses; break;
        case SCgContour::Type: ++contours; break;
        default: break;
        }
    }

    CHECK(nodes == 2, "round-trip must preserve nodes");
    CHECK(pairs == 1, "round-trip must preserve pairs");
    CHECK(buses == 1, "round-trip must preserve buses");
    CHECK(contours == 0, "round-trip must preserve contours");

    const QByteArray state2 = scene2.serializeState();
    CHECK(state == state2, "serialization must be stable");
}

static void testDeletingNodeDoesNotDeleteNeighbours()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    SCgNode *a = scene.createSCgNode(QPointF(0, 0));
    SCgNode *b = scene.createSCgNode(QPointF(100, 0));
    a->setIdtfValue("A");
    b->setIdtfValue("B");
    SCgPair *pair = scene.createSCgPair(a, b,
                                        QVector<QPointF>() << QPointF(0, 0)
                                                           << QPointF(100, 0));

    a->setSelected(true);
    scene.deleteSelObjectsCommand();
    undo.undo();

    CHECK(b->scene() == &scene && !b->isDead(),
          "deleting a node must keep the node at the other end of an arrow");
    CHECK(a->scene() == &scene && !a->isDead(), "undo must restore the deleted node");
    CHECK(pair->scene() == &scene && !pair->isDead(), "undo must restore the deleted arrow");

    // Redo and make sure the neighbour is still alive.
    undo.redo();
    CHECK(b->scene() == &scene && !b->isDead(),
          "redoing node deletion must not delete the neighbour");
}

static void testContourDeleteUndo()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    QVector<QPointF> points;
    points << QPointF(0, 0) << QPointF(100, 0)
           << QPointF(100, 100) << QPointF(0, 100);
    SCgContour *contour = scene.createSCgContour(points);

    scene.deleteContourCommand(contour);
    CHECK(contour->scene() == 0, "contour must be deleted");

    undo.undo();
    CHECK(contour->scene() == &scene, "contour must be restored by undo");

    undo.redo();
    CHECK(contour->scene() == 0, "contour must be deleted again by redo");
}

static void testLegacyGwfTypes()
{
    const QByteArray xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
        "<GWF version=\"2.0\"><staticSector>"
        "<node type=\"node/const/perm/struct\" idtf=\"S\" shapeColor=\"0\" id=\"1\" parent=\"0\""
        " x=\"0\" y=\"0\"><content type=\"0\" mime_type=\"\" file_name=\"\"/></node>"
        "<node type=\"node/const/perm/general\" idtf=\"G\" shapeColor=\"0\" id=\"2\" parent=\"0\""
        " x=\"100\" y=\"0\"><content type=\"0\" mime_type=\"\" file_name=\"\"/></node>"
        "<arc type=\"pair/const/pos/perm/orient/membership\" idtf=\"\" shapeColor=\"0\""
        " id=\"3\" parent=\"0\" id_b=\"1\" id_e=\"2\" dotBBalance=\"0\" dotEBalance=\"0\">"
        "<points/></arc>"
        "</staticSector></GWF>";

    QDomDocument document;
    CHECK(document.setContent(xml), "legacy GWF must parse as XML");

    GwfObjectInfoReader reader;
    CHECK(reader.read(document), "legacy GWF types must be accepted");

    bool hasStruct = false;
    bool hasGeneral = false;
    for (SCgObjectInfo *info : reader.objectsInfo().value(SCgNode::Type))
    {
        if (info->typeAlias().contains("struct"))
            hasStruct = true;
        if (info->typeAlias().contains("general"))
            hasGeneral = true;
    }
    CHECK(hasStruct, "node/const/perm/struct must keep struct semantics");
    CHECK(hasGeneral, "node/const/perm/general must stay general");

    const QList<SCgObjectInfo*> pairs = reader.objectsInfo().value(SCgPair::Type);
    CHECK(pairs.size() == 1, "membership pair must be accepted");
    if (!pairs.isEmpty())
        CHECK(pairs.first()->typeAlias().contains("membership"),
              "membership pair alias must be preserved");
}

static void testGwfRoundTripKeepsUid()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    SCgNode *node = scene.createSCgNode(QPointF(30, 40));
    node->setIdtfValue("persistent");
    node->setTypeAlias("node/const/perm/struct");

    const QString uid = node->uid().toString(QUuid::WithoutBraces);

    QTemporaryDir dir;
    CHECK(dir.isValid(), "temporary directory must be available");
    const QString file = dir.filePath("roundtrip.gwf");

    GWFFileWriter writer;
    CHECK(writer.save(file, &scene), "GWF must save");

    QUndoStack undo2;
    SCgScene scene2(&undo2);
    GWFFileLoader loader;
    CHECK(loader.load(file, &scene2), "GWF must load");

    bool found = false;
    for (QGraphicsItem *item : scene2.items())
    {
        if (item->type() == SCgNode::Type)
        {
            SCgNode *loaded = static_cast<SCgNode*>(item);
            if (loaded->idtfValue() == "persistent")
            {
                found = true;
                CHECK(loaded->uid().toString(QUuid::WithoutBraces) == uid,
                      "GWF must preserve the stable UUID");
                CHECK(loaded->typeAlias() == "node/const/perm/struct",
                      "GWF must preserve four-part legacy type aliases");
            }
        }
    }
    CHECK(found, "GWF must preserve the node");
    CHECK(scene2.selectedItems().isEmpty(),
          "loading a document must not leave nodes selected");
}

static void testUndoRedoDoesNotDoubleDelete()
{
    QUndoStack undo;
    {
        SCgScene scene(&undo);
        SCgNode *node = scene.createSCgNode(QPointF(0, 0));
        node->setIdtfValue("temp");
        node->setSelected(true);
        scene.deleteSelObjectsCommand();
        undo.undo();
        undo.redo();
    }
    // Scene is destroyed before the undo stack: command destructors must not
    // touch already-destroyed scene items.
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    testBusExtensionKeepsArrowAnchor();
    testDetachedArrowDoesNotCrash();
    testDeletingNodeDoesNotDeleteNeighbours();
    testMultiSelectionDeleteIsUndoable();
    testContourDeleteUndo();
    testLegacyGwfTypes();
    testSerializationRoundTrip();
    testGwfRoundTripKeepsUid();
    testUndoRedoDoesNotDoubleDelete();

    if (failures == 0)
    {
        std::printf("All scene tests passed.\n");
        return 0;
    }

    std::fprintf(stderr, "%d test(s) failed.\n", failures);
    return 1;
}
