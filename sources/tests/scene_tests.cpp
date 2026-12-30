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
#include "scgalphabet.h"
#include "gwf/gwffilewriter.h"
#include "gwf/gwffileloader.h"
#include "gwf/gwfobjectinforeader.h"
#include "scgobjectsinfo.h"
#include "scs/scsconverter.h"

#include <QApplication>
#include <QDomDocument>
#include <QGraphicsView>
#include <QImage>
#include <QPainter>
#include <QTemporaryDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUndoStack>
#include <QtMath>

#include <cstdio>

#include "version.h"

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
    owner->setTypeAlias("node/const/perm/general");
    owner->setIdtfValue("owner");

    SCgNode *target = scene.createSCgNode(QPointF(160, 40));
    target->setTypeAlias("node/const/perm/general");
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

static SCgObject *findObjectByUid(SCgScene &scene, const QUuid &uid)
{
    for (QGraphicsItem *item : scene.items())
    {
        if (!SCgObject::isSCgObjectType(item->type()))
            continue;
        SCgObject *object = static_cast<SCgObject*>(item);
        if (object->uid() == uid)
            return object;
    }
    return 0;
}

class GridRenderScene : public SCgScene
{
public:
    explicit GridRenderScene(QUndoStack *undo) : SCgScene(undo) {}

    void renderGrid(QImage &image, const QRectF &rect)
    {
        image.fill(Qt::white);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing, false);
        painter.translate(-rect.topLeft());
        drawBackground(&painter, rect);
        painter.end();
    }
};

static void testGridPhaseIsStableWhileObjectsMove()
{
    QUndoStack undo;
    GridRenderScene scene(&undo);
    QGraphicsView view(&scene);
    view.scale(1.3, 1.3); // fractional scene step, the old jitter trigger
    scene.setDrawGrid(true, QColor("#8090a0"), 20, 20);

    const QSize size(180, 140);
    const QRectF first(-0.37, -0.29, size.width(), size.height());
    const qreal step = 20.0 / 1.3;
    // Five steps is the major-line period, so the visible pattern is the
    // same; only the old floating-point phase drift would change it.
    const QRectF next = first.translated(5 * step, 5 * step);

    QImage image1(size, QImage::Format_ARGB32_Premultiplied);
    QImage image2(size, QImage::Format_ARGB32_Premultiplied);
    scene.renderGrid(image1, first);
    scene.renderGrid(image2, next);

    CHECK(image1 == image2,
          "grid must stay anchored to the scene when the exposed rect moves "
          "by one grid step");
}

static void testSerializationPreservesContourContents()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    SCgContour *outer = scene.createSCgContour(
        QVector<QPointF>() << QPointF(0, 0) << QPointF(400, 0)
                           << QPointF(400, 400) << QPointF(0, 400));
    SCgContour *inner = scene.createSCgContour(
        QVector<QPointF>() << QPointF(150, 150) << QPointF(350, 150)
                           << QPointF(350, 350) << QPointF(150, 350));
    SCgNode *insideInner = scene.createSCgNode(QPointF(220, 220));
    SCgNode *insideOuter = scene.createSCgNode(QPointF(80, 80));
    insideInner->setIdtfValue("inside inner");
    insideOuter->setIdtfValue("inside outer");

    inner->setParentItem(outer);
    insideInner->setParentItem(inner);
    insideOuter->setParentItem(outer);

    const QUuid outerUid = outer->uid();
    const QUuid innerUid = inner->uid();
    const QUuid innerNodeUid = insideInner->uid();
    const QUuid outerNodeUid = insideOuter->uid();
    const QPointF innerNodeScenePos = insideInner->scenePos();
    const QPointF outerNodeScenePos = insideOuter->scenePos();

    const QByteArray state = scene.serializeState();
    const QJsonArray serialized =
        QJsonDocument::fromJson(state).object().value("objects").toArray();
    CHECK(serialized.size() == 4,
          "live state must include objects nested in contours");

    QUndoStack undo2;
    SCgScene scene2(&undo2);
    QString error;
    CHECK(scene2.applyState(state, &error),
          qPrintable(QString("nested state must apply: %1").arg(error)));

    SCgObject *outer2 = findObjectByUid(scene2, outerUid);
    SCgObject *inner2 = findObjectByUid(scene2, innerUid);
    SCgNode *innerNode2 = static_cast<SCgNode*>(
        findObjectByUid(scene2, innerNodeUid));
    SCgNode *outerNode2 = static_cast<SCgNode*>(
        findObjectByUid(scene2, outerNodeUid));

    CHECK(outer2 && inner2 && innerNode2 && outerNode2,
          "nested contours and their nodes must survive a live-state round trip");
    if (outer2 && inner2 && innerNode2 && outerNode2)
    {
        CHECK(inner2->parentItem() == outer2,
              "inner contour must remain inside the outer contour");
        CHECK(innerNode2->parentItem() == inner2,
              "node must remain inside the inner contour");
        CHECK(outerNode2->parentItem() == outer2,
              "node must remain inside the outer contour");
        CHECK(pointsClose(innerNode2->scenePos(), innerNodeScenePos),
              "node inside the inner contour must keep its scene position");
        CHECK(pointsClose(outerNode2->scenePos(), outerNodeScenePos),
              "node inside the outer contour must keep its scene position");
    }

    CHECK(scene2.serializeState() == state,
          "nested-contour serialization must be stable");
}

static void testIdentifiersCompatibleWithKbe04()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    SCgNode *left = scene.createSCgNode(QPointF(0, 0));
    left->setIdtfValue("left");
    left->setTypeAlias("node/const/perm/general");
    left->setIdtfPos(SCgNode::Left);

    SCgNode *right = scene.createSCgNode(QPointF(100, 0));
    right->setIdtfValue("right");
    right->setTypeAlias("node/const/perm/general");
    right->setIdtfPos(SCgNode::Right);

    CHECK(int(SCgNode::Left) == 4 && int(SCgNode::Right) == 5,
          "KBE 0.4 identifier positions must keep persisted values 4 and 5");
    CHECK(left->idtfPos() == SCgNode::Left,
          "left identifier position must survive the enum");
    CHECK(right->idtfPos() == SCgNode::Right,
          "right identifier position must survive the enum");
}

static SCgNode *findNodeByIdtf(SCgScene &scene, const QString &idtf)
{
    for (QGraphicsItem *item : scene.items())
    {
        if (item->type() != SCgNode::Type)
            continue;
        SCgNode *node = static_cast<SCgNode*>(item);
        if (node->idtfValue() == idtf)
            return node;
    }
    return 0;
}

static void testFullTypeAlphabet()
{
    SCgAlphabet &alphabet = SCgAlphabet::getInstance();

    SCgAlphabet::SCgObjectTypesMap nodeTypes;
    for (const SCgAlphabet::SCgConstType constType : {
             SCgAlphabet::Const, SCgAlphabet::Var, SCgAlphabet::Meta })
    {
        for (const SCgAlphabet::SCgPermType permType : {
                 SCgAlphabet::Permanent, SCgAlphabet::Temporary })
            alphabet.getNodeTypes(constType, permType, nodeTypes);
    }
    CHECK(nodeTypes.size() == 48,
          "full node alphabet must expose 48 selectable types");

    SCgAlphabet::SCgObjectTypesMap pairTypes;
    for (const SCgAlphabet::SCgConstType constType : {
             SCgAlphabet::Const, SCgAlphabet::Var, SCgAlphabet::Meta })
        alphabet.getPairTypes(constType, pairTypes);
    CHECK(pairTypes.size() == 30,
          "full pair alphabet must expose 30 selectable types");

    SCgAlphabet::SCgObjectTypesMap unknownTypes;
    alphabet.getNodeTypes(SCgAlphabet::ConstUnknown, unknownTypes);
    CHECK(unknownTypes.contains("node/-/-/not_define"),
          "constancy-unknown node must be selectable");

    CHECK(Scs::Converter::typeAliasToKeynode("node/-/-/not_define") ==
          "sc_node_not_define",
          "not_define node must map to sc_node_not_define");
    CHECK(Scs::Converter::keynodeToTypeAlias("sc_node_not_define") ==
          "node/-/-/not_define",
          "sc_node_not_define must map back to node/-/-/not_define");

    alphabet.getPairTypes(SCgAlphabet::ConstUnknown, unknownTypes);
    CHECK(unknownTypes.contains("pair/-/-/-/orient") &&
          unknownTypes.contains("pair/-/-/-/noorient"),
          "constancy-unknown pairs must be selectable");

    SCgAlphabet::SCgObjectTypesMap contourTypes;
    alphabet.getContourTypes(SCgAlphabet::Const, contourTypes);
    alphabet.getContourTypes(SCgAlphabet::Var, contourTypes);
    CHECK(contourTypes.size() == 4,
          "full contour alphabet must expose 4 selectable types");

    // Every selectable node type must round-trip through its SCS type
    // keynode, including meta/temporary and variable variants.
    for (auto it = nodeTypes.constBegin(); it != nodeTypes.constEnd(); ++it)
    {
        const QString alias = it.key();
        const QString keynode = Scs::Converter::typeAliasToKeynode(alias);
        CHECK(!keynode.isEmpty(),
              qPrintable(QString("node type %1 must have an SCS keynode").arg(alias)));
        if (keynode.isEmpty())
            continue;
        CHECK(Scs::Converter::keynodeToTypeAlias(keynode) == alias,
              qPrintable(QString("node type %1 must round-trip via %2")
                                 .arg(alias, keynode)));
    }

    for (auto it = pairTypes.constBegin(); it != pairTypes.constEnd(); ++it)
    {
        const QString alias = it.key();
        const QString keynode = Scs::Converter::typeAliasToKeynode(alias);
        Q_UNUSED(keynode);
        CHECK(Scs::Converter::typeAliasToKeynode(alias).isEmpty() ||
              Scs::Converter::keynodeToTypeAlias(
                  Scs::Converter::typeAliasToKeynode(alias)) == alias,
              qPrintable(QString("pair type %1 must round-trip").arg(alias)));
    }
}

static void testScsRoundTrip()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    SCgNode *a = scene.createSCgNode(QPointF(240, 160));
    a->setIdtfValue("alpha");
    a->setTypeAlias("node/const/perm/group");

    SCgNode *b = scene.createSCgNode(QPointF(500, 160));
    b->setIdtfValue("beta");
    b->setTypeAlias("node/const/perm/terminal");

    SCgNode *c = scene.createSCgNode(QPointF(500, 360));
    c->setIdtfValue("gamma");

    SCgPair *ab = scene.createSCgPair(a, b, QVector<QPointF>());
    ab->setTypeAlias("pair/const/pos/perm/orient/membership");
    SCgPair *bc = scene.createSCgPair(b, c, QVector<QPointF>());
    bc->setTypeAlias("pair/const/neg/perm/orient/membership");

    const QString text = Scs::Converter::generate(&scene);
    CHECK(text.contains("alpha <- sc_node_class;;"),
          "SCS must encode class node types as type keynodes");
    CHECK(text.contains("beta <- sc_node_terminal;;"),
          "SCS must encode terminal node types");
    CHECK(text.contains("alpha -> beta;;"), "SCS must encode positive arcs");
    CHECK(text.contains("beta -|> gamma;;"), "SCS must encode negative arcs");

    const Scs::Document document = Scs::Converter::parse(text);
    CHECK(document.errors.isEmpty(), "generated SCS must parse without errors");

    QUndoStack undo2;
    SCgScene scene2(&undo2);
    QString error;
    CHECK(Scs::Converter::apply(&scene2, document, &error),
          qPrintable(QString("SCS apply failed: %1").arg(error)));

    SCgNode *a2 = findNodeByIdtf(scene2, "alpha");
    SCgNode *b2 = findNodeByIdtf(scene2, "beta");
    SCgNode *c2 = findNodeByIdtf(scene2, "gamma");
    CHECK(a2 && b2 && c2, "all SCS nodes must be restored");
    if (a2 && b2 && c2)
    {
        CHECK(a2->typeAlias() == "node/const/perm/group",
              "SCS must restore class node types");
        CHECK(b2->typeAlias() == "node/const/perm/terminal",
              "SCS must restore terminal node types");
    }

    int pairs = 0;
    for (QGraphicsItem *item : scene2.items())
        if (item->type() == SCgPair::Type)
            ++pairs;
    CHECK(pairs == 2, "SCS must restore both edges");
}

static void testScsPreservesExistingLayout()
{
    QUndoStack undo;
    SCgScene scene(&undo);
    SCgNode *a = scene.createSCgNode(QPointF(42, 77));
    a->setIdtfValue("layout_node");
    SCgNode *b = scene.createSCgNode(QPointF(300, 200));
    b->setIdtfValue("other_node");
    scene.createSCgPair(a, b, QVector<QPointF>());

    const QString text = Scs::Converter::generate(&scene);
    const Scs::Document document = Scs::Converter::parse(text);
    QString error;
    CHECK(Scs::Converter::apply(&scene, document, &error),
          qPrintable(QString("SCS re-apply failed: %1").arg(error)));

    SCgNode *again = findNodeByIdtf(scene, "layout_node");
    CHECK(again && pointsClose(again->pos(), QPointF(42, 77)),
          "applying SCS must keep existing node positions");
}

static void testScsBlankLinesKeepLayout()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    SCgNode *a = scene.createSCgNode(QPointF(120, 90));
    a->setIdtfValue("blank_a");
    a->setTypeAlias("node/const/perm/group");
    SCgNode *b = scene.createSCgNode(QPointF(430, 180));
    b->setIdtfValue("blank_b");
    b->setTypeAlias("node/const/perm/general");
    SCgNode *c = scene.createSCgNode(QPointF(260, 360));
    c->setIdtfValue("blank_c");
    scene.createSCgPair(a, b, QVector<QPointF>());
    scene.createSCgPair(b, c, QVector<QPointF>());

    const QString original = Scs::Converter::generate(&scene);
    CHECK(!original.contains(QStringLiteral("// kbe-node")),
          "node metadata must not be emitted as a leading comment block");
    CHECK(!original.trimmed().startsWith(QStringLiteral("//")),
          "generated SCS must start with a real sentence");
    CHECK(original.contains(QStringLiteral("// kbe-coords 120,90")),
          "each SCS statement must list the coordinates of its vertices");
    QStringList variants;
    variants << original;
    variants << QStringLiteral("\n") + original;
    variants << original + QStringLiteral("\n\n");
    variants << QString(original).replace(QStringLiteral("\n"), QStringLiteral("\n\n"));

    for (const QString &text : variants)
    {
        const Scs::Document document = Scs::Converter::parse(text);
        CHECK(document.errors.isEmpty(), "blank lines must not break SCS parsing");
        QString error;
        CHECK(Scs::Converter::apply(&scene, document, &error),
              qPrintable(QString("blank-line SCS apply failed: %1").arg(error)));

        SCgNode *a2 = findNodeByIdtf(scene, "blank_a");
        SCgNode *b2 = findNodeByIdtf(scene, "blank_b");
        SCgNode *c2 = findNodeByIdtf(scene, "blank_c");
        CHECK(a2 && b2 && c2, "blank lines must keep every node");
        if (a2 && b2 && c2)
        {
            CHECK(pointsClose(a2->pos(), QPointF(120, 90)),
                  "blank lines must keep node A position");
            CHECK(pointsClose(b2->pos(), QPointF(430, 180)),
                  "blank lines must keep node B position");
            CHECK(pointsClose(c2->pos(), QPointF(260, 360)),
                  "blank lines must keep node C position");
        }
    }
}

static void testNestedContourGeometryRepairsParenting()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    QVector<QPointF> outerPoints;
    outerPoints << QPointF(0, 0) << QPointF(500, 0)
                << QPointF(500, 400) << QPointF(0, 400);
    QVector<QPointF> innerPoints;
    innerPoints << QPointF(120, 80) << QPointF(380, 80)
                << QPointF(380, 320) << QPointF(120, 320);

    SCgContour *outer = scene.createSCgContour(outerPoints);
    SCgContour *inner = scene.createSCgContour(innerPoints);
    CHECK(outer && inner, "nested contour test needs both contours");

    // Simulate a GWF file whose explicit parents contradict the drawing:
    // the large contour is stored as a child of the small one.
    outer->setParentItem(inner);
    scene.normalizeContourHierarchy();

    CHECK(inner->parentItem() == outer,
          "geometry must make the small contour a child of the large one");
    CHECK(outer->parentItem() == 0,
          "the large contour must become top-level again");

    const QPointF before = inner->scenePos();
    outer->setPos(outer->pos() + QPointF(70, 30));
    CHECK(pointsClose(inner->scenePos(), before + QPointF(70, 30)),
          "moving the repaired outer contour must move its child");
}

static void testScsTripleCoordinateComments()
{
    const QString input = QStringLiteral("a -> b: c;;\n");
    const Scs::Document document = Scs::Converter::parse(input);
    CHECK(document.errors.isEmpty(), "attribute SCS must parse");
    QUndoStack undo;
    SCgScene scene(&undo);
    QString error;
    CHECK(Scs::Converter::apply(&scene, document, &error), "attribute SCS must apply");
    const QString text = Scs::Converter::generate(&scene);
    CHECK(text.contains(QStringLiteral("// kbe-coords ")),
          "generated SCS must contain inline coordinate comments");
    bool foundThree = false;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &line : lines)
    {
        const QString marker = QStringLiteral("// kbe-coords ");
        const int start = line.indexOf(marker);
        if (start < 0)
            continue;
        const QStringList coordinates = line.mid(start + marker.size()).trimmed()
                .split(QLatin1Char(';'), QString::SkipEmptyParts);
        if (coordinates.size() >= 3)
        {
            foundThree = true;
            break;
        }
    }
    CHECK(foundThree, "a line with three objects must list three coordinate pairs");
}

static void testScsPreservesLegacyMembershipPairOnBus()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    SCgNode *owner = scene.createSCgNode(QPointF(80, 120));
    owner->setIdtfValue("bus_owner");
    SCgNode *target = scene.createSCgNode(QPointF(360, 120));
    target->setIdtfValue("bus_target");
    QVector<QPointF> busPoints;
    busPoints << QPointF(80, 100) << QPointF(80, 320);
    SCgBus *bus = scene.createSCgBus(busPoints, owner);
    SCgPair *pair = scene.createSCgPair(bus, target, QVector<QPointF>());
    pair->setTypeAlias(QStringLiteral("pair/const/pos/perm/orient/membership"));
    pair->setBeginDot(0.25f);
    pair->positionChanged();
    const QUuid pairUid = pair->uid();
    const QVector<QPointF> beforePoints = pair->scenePoints();
    CHECK(beforePoints.size() >= 2, "bus arrow must have geometry");

    const QString text = Scs::Converter::generate(&scene);
    CHECK(text.contains(QStringLiteral("kbe-arrow ")),
          "bus arrow must carry inline geometry");
    const Scs::Document document = Scs::Converter::parse(text);
    CHECK(document.errors.isEmpty(), "bus arrow SCS must parse");

    QString error;
    CHECK(Scs::Converter::apply(&scene, document, &error),
          qPrintable(QString("bus arrow re-apply failed: %1").arg(error)));

    int pairs = 0;
    SCgPair *restored = 0;
    for (QGraphicsItem *item : scene.items())
        if (item->type() == SCgPair::Type)
        {
            ++pairs;
            if (static_cast<SCgPair*>(item)->uid() == pairUid)
                restored = static_cast<SCgPair*>(item);
        }
    CHECK(pairs == 1, "re-applying SCS must not duplicate the bus arrow");
    CHECK(restored != 0, "legacy membership arrow must be reused by identity");
    if (restored)
    {
        CHECK(restored->beginObject() == bus,
              "bus arrow must stay attached to its bus after SCS apply");
        CHECK(restored->typeAlias() == QStringLiteral("pair/const/pos/perm/orient/membership"),
              "legacy membership arrow type alias must be preserved");
        const QVector<QPointF> afterPoints = restored->scenePoints();
        CHECK(afterPoints.size() == beforePoints.size(),
              "bus arrow geometry point count must be preserved");
        for (int i = 0; i < qMin(afterPoints.size(), beforePoints.size()); ++i)
            CHECK(pointsClose(afterPoints.at(i), beforePoints.at(i), 1.0),
                  "bus arrow geometry must not collapse to node centers");
    }
}

static void testContourInteractionLayering()
{
    QUndoStack undo;
    SCgScene scene(&undo);
    QVector<QPointF> points;
    points << QPointF(0, 0) << QPointF(400, 0)
           << QPointF(400, 300) << QPointF(0, 300);
    SCgContour *contour = scene.createSCgContour(points);
    SCgNode *inside = scene.createSCgNode(QPointF(200, 150));
    inside->setIdtfValue("inside_node");
    SCgPair *pair = scene.createSCgPair(inside, inside, QVector<QPointF>());
    Q_UNUSED(pair);

    CHECK(inside->zValue() > contour->zValue(),
          "nodes inside contours must be drawn above the contour");
    const QList<QGraphicsItem*> centerItems =
            scene.items(QPointF(200, 150), Qt::IntersectsItemShape, Qt::DescendingOrder);
    CHECK(!centerItems.contains(contour),
          "clicking inside a contour must pass through to the objects inside it");
    CHECK(scene.contourAt(QPointF(200, 150)) == contour,
          "contourAt must still find the innermost contour at an interior point");
    CHECK(scene.contourAt(QPointF(600, 600)) == 0,
          "contourAt must return null outside all contours");

    const QList<QGraphicsItem*> borderItems =
            scene.items(QPointF(200, 0), Qt::IntersectsItemShape, Qt::DescendingOrder);
    CHECK(borderItems.contains(contour),
          "contour border must remain interactive for selecting/resizing");
}
static void testScsArrowGeometryComments()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    SCgNode *a = scene.createSCgNode(QPointF(100, 100));
    a->setIdtfValue("arrow_a");
    SCgNode *b = scene.createSCgNode(QPointF(400, 100));
    b->setIdtfValue("arrow_b");
    SCgNode *c = scene.createSCgNode(QPointF(250, 300));
    c->setIdtfValue("arrow_c");

    QVector<QPointF> bent;
    bent << QPointF(100, 100) << QPointF(220, 40)
         << QPointF(320, 160) << QPointF(400, 100);
    SCgPair *ab = scene.createSCgPair(a, b, bent);
    ab->setPoints(bent);
    SCgPair *arrowToEdge = scene.createSCgPair(c, ab, QVector<QPointF>());
    arrowToEdge->setEndDot(0.5f);
    arrowToEdge->positionChanged();
    const QVector<QPointF> expectedAb = ab->scenePoints();
    CHECK(expectedAb.size() == 4 and
          pointsClose(expectedAb.at(1), QPointF(220, 40), 1.0),
          "bent arrow must keep its interior bend points");

    const QString text = Scs::Converter::generate(&scene);
    QStringList expectedTokens;
    for (const QPointF &pt : expectedAb)
        expectedTokens << QStringLiteral("%1,%2")
                .arg(QString::number(pt.x(), 'g', 12),
                     QString::number(pt.y(), 'g', 12));
    CHECK(text.contains(QStringLiteral("kbe-arrows ") +
                        expectedTokens.join(QLatin1Char(';'))),
          "bent arrow must carry its full polyline in kbe-arrows comment");
    CHECK(text.contains(QStringLiteral("edots=")),
          "arrow attached to another arrow must include attachment dots");

    const Scs::Document document = Scs::Converter::parse(text);
    CHECK(document.errors.isEmpty(), "SCS with arrow geometry must parse");
    bool geometryFound = false;
    bool dotsFound = false;
    for (const Scs::PairSpec &pair : document.pairs)
    {
        if (!pair.hasArrowPoints)
            continue;
        if (pair.arrowPoints.size() == expectedAb.size())
        {
            bool same = true;
            for (int i = 0; i < expectedAb.size(); ++i)
                if (!pointsClose(pair.arrowPoints.at(i), expectedAb.at(i), 0.01))
                    same = false;
            if (same)
                geometryFound = true;
        }
        if (pair.hasEndDot && qAbs(pair.endDot - 0.5f) < 0.001f)
            dotsFound = true;
    }
    CHECK(geometryFound, "parser must read bent arrow points from kbe-arrow comment");
    CHECK(dotsFound, "parser must read arrow attachment dot from kbe-arrows comment");

    QUndoStack undo2;
    SCgScene fresh(&undo2);
    QString error;
    CHECK(Scs::Converter::apply(&fresh, document, &error),
          qPrintable(QString("arrow geometry SCS apply failed: %1").arg(error)));
    SCgNode *freshA = findNodeByIdtf(fresh, "arrow_a");
    SCgNode *freshB = findNodeByIdtf(fresh, "arrow_b");
    SCgPair *freshPair = 0;
    for (QGraphicsItem *item : fresh.items())
        if (item->type() == SCgPair::Type &&
            static_cast<SCgPair*>(item)->beginObject() == freshA &&
            static_cast<SCgPair*>(item)->endObject() == freshB)
            freshPair = static_cast<SCgPair*>(item);
    CHECK(freshA && freshB && freshPair,
          "fresh import must restore arrow endpoints");
    if (freshPair)
    {
        const QVector<QPointF> scenePoints = freshPair->scenePoints();
        CHECK(scenePoints.size() == expectedAb.size(),
              "fresh import must keep all arrow bend points");
        for (int i = 0; i < qMin(scenePoints.size(), expectedAb.size()); ++i)
            CHECK(pointsClose(scenePoints.at(i), expectedAb.at(i), 1.0),
                  "fresh import must restore arrow point coordinates");
    }

    // Editing a bend coordinate in the comment and reverting it must move the
    // arrow and then restore the exact shape.
    QString edited = text;
    const int bendPos = edited.indexOf(QStringLiteral("220,40"));
    CHECK(bendPos >= 0, "bent arrow comment must be editable");
    if (bendPos >= 0)
    {
        edited.replace(bendPos, QStringLiteral("220,40").size(),
                       QStringLiteral("220,90"));
        const Scs::Document editedDoc = Scs::Converter::parse(edited);
        CHECK(Scs::Converter::apply(&scene, editedDoc, &error),
              qPrintable(QString("edited arrow apply failed: %1").arg(error)));
        QVector<QPointF> afterEdit;
        for (QGraphicsItem *item : scene.items())
            if (item->type() == SCgPair::Type)
            {
                SCgPair *pair = static_cast<SCgPair*>(item);
                if (pair->beginObject() == a && pair->endObject() == b)
                    afterEdit = pair->scenePoints();
            }
        CHECK(afterEdit.size() >= 3 && pointsClose(afterEdit.at(1), QPointF(220, 90), 1.0),
              "editing a kbe-arrow bend coordinate must move the arrow bend");

        const Scs::Document originalDoc = Scs::Converter::parse(text);
        CHECK(Scs::Converter::apply(&scene, originalDoc, &error),
              qPrintable(QString("reverted arrow apply failed: %1").arg(error)));
        QVector<QPointF> afterRevert;
        for (QGraphicsItem *item : scene.items())
            if (item->type() == SCgPair::Type)
            {
                SCgPair *pair = static_cast<SCgPair*>(item);
                if (pair->beginObject() == a && pair->endObject() == b)
                    afterRevert = pair->scenePoints();
            }
        CHECK(afterRevert.size() == expectedAb.size(),
              "reverting arrow coordinate must restore bend point count");
        for (int i = 0; i < qMin(afterRevert.size(), expectedAb.size()); ++i)
            CHECK(pointsClose(afterRevert.at(i), expectedAb.at(i), 1.0),
                  "reverting arrow coordinate must restore exact bend positions");
    }
}

static void testScsReadableContoursAndCoordinateEditRevert()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    SCgNode *account = scene.createSCgNode(QPointF(100, 100));
    account->setIdtfValue(QStringLiteral("bank account"));
    account->setTypeAlias("node/const/perm/group");
    SCgNode *client = scene.createSCgNode(QPointF(320, 140));
    client->setIdtfValue(QStringLiteral("client name"));
    client->setTypeAlias("node/const/perm/group");

    QVector<QPointF> contourPoints;
    contourPoints << QPointF(40, 40) << QPointF(420, 40)
                  << QPointF(420, 240) << QPointF(40, 240);
    SCgContour *zone = scene.createSCgContour(contourPoints);
    zone->setIdtfValue(QStringLiteral("zone"));
    account->setParentItem(zone);
    client->setParentItem(zone);
    scene.createSCgPair(account, client, QVector<QPointF>());

    // Parent contour transforms child coordinates; use scene positions in the
    // expectations below.
    const QPointF accountPos = account->scenePos();
    const QPointF clientPos = client->scenePos();

    const QString text = Scs::Converter::generate(&scene);
    CHECK(!text.startsWith(QStringLiteral("//")),
          "SCS must not begin with a metadata comment block");
    CHECK(!text.contains(QStringLiteral("kbe_node_")),
          "named nodes must use readable tokens instead of opaque ids");
    CHECK(!text.contains(QStringLiteral("kbe-node")),
          "clean SCS must not contain kbe-node metadata comments");
    CHECK(text.contains(QStringLiteral("bank_account <- sc_node_class;;")),
          "sanitized node names must stay readable in type definitions");
    CHECK(text.contains(QStringLiteral("zone <- kbe_contour;;")),
          "contour declaration must stay readable");
    CHECK(text.contains(QStringLiteral("zone -> bank_account;;")),
          "contour membership must use readable vertex names");

    const QString accountCoord = QStringLiteral("%1,%2")
            .arg(QString::number(accountPos.x(), 'g', 12),
                 QString::number(accountPos.y(), 'g', 12));
    const QString clientCoord = QStringLiteral("%1,%2")
            .arg(QString::number(clientPos.x(), 'g', 12),
                 QString::number(clientPos.y(), 'g', 12));
    CHECK(text.contains(QStringLiteral("// kbe-coords %1").arg(accountCoord)),
          "node definition line must list its coordinates");
    CHECK(text.contains(clientCoord),
          "all scene vertices must have coordinates in the inline comments");

    int expectedNodes = 0, expectedPairs = 0, expectedContours = 0;
    for (QGraphicsItem *item : scene.items())
    {
        if (!item) continue;
        if (item->type() == SCgNode::Type) ++expectedNodes;
        else if (item->type() == SCgPair::Type) ++expectedPairs;
        else if (item->type() == SCgContour::Type) ++expectedContours;
    }

    // Edit one coordinate occurrence, apply, then change it back exactly.
    QString edited = text;
    const QString marker = QStringLiteral("// kbe-coords ") + accountCoord;
    const int markerPos = edited.indexOf(marker);
    CHECK(markerPos >= 0, "account coordinate marker must exist");
    const QPointF moved(250, 210);
    const QString movedCoord = QStringLiteral("%1,%2")
            .arg(QString::number(moved.x(), 'g', 12),
                 QString::number(moved.y(), 'g', 12));
    edited.replace(markerPos, marker.size(),
                   QStringLiteral("// kbe-coords ") + movedCoord);

    const Scs::Document editedDoc = Scs::Converter::parse(edited);
    CHECK(editedDoc.errors.isEmpty(), "edited coordinate comment must parse");
    QString error;
    CHECK(Scs::Converter::apply(&scene, editedDoc, &error),
          qPrintable(QString("edited SCS apply failed: %1").arg(error)));
    CHECK(pointsClose(account->scenePos(), moved, 0.05),
          "editing an inline coordinate must move the corresponding node");

    const QString revertDir = QString();
    Q_UNUSED(revertDir);
    const Scs::Document originalDoc = Scs::Converter::parse(text);
    CHECK(originalDoc.errors.isEmpty(), "reverted coordinate comment must parse");
    CHECK(Scs::Converter::apply(&scene, originalDoc, &error),
          qPrintable(QString("reverted SCS apply failed: %1").arg(error)));
    CHECK(pointsClose(account->scenePos(), accountPos, 0.05),
          "changing a coordinate back must restore the original layout");
    CHECK(pointsClose(client->scenePos(), clientPos, 0.05),
          "other vertices must not move after an edit and revert");

    int nodes = 0, pairs = 0, contours = 0;
    for (QGraphicsItem *item : scene.items())
    {
        if (!item) continue;
        if (item->type() == SCgNode::Type) ++nodes;
        else if (item->type() == SCgPair::Type) ++pairs;
        else if (item->type() == SCgContour::Type) ++contours;
    }
    CHECK(nodes == expectedNodes && pairs == expectedPairs &&
          contours == expectedContours,
          "editing and reverting coordinates must not duplicate graph objects");
}

static void testScsEdgeKindsAndSuffixes()
{
    const QString text = QStringLiteral(
        "a => b;;\n"
        "c -> d;;\n"
        "e <=> f;;\n"
        "relation* -> role';;\n"
        "parameter^ -> value;;\n");

    const Scs::Document document = Scs::Converter::parse(text);
    CHECK(document.errors.isEmpty(), "edge-kind SCS must parse");

    QUndoStack undo;
    SCgScene scene(&undo);
    QString error;
    CHECK(Scs::Converter::apply(&scene, document, &error),
          qPrintable(QString("edge-kind SCS apply failed: %1").arg(error)));

    const auto pairType = [&scene](const QString &beginIdtf) -> QString {
        for (QGraphicsItem *item : scene.items())
        {
            if (item->type() != SCgPair::Type)
                continue;
            SCgPair *pair = static_cast<SCgPair*>(item);
            SCgNode *begin = qgraphicsitem_cast<SCgNode*>(pair->beginObject());
            if (begin && begin->idtfValue() == beginIdtf)
                return pair->typeAlias();
        }
        return QString();
    };

    CHECK(pairType("a") == "pair/const/-/perm/orient",
          "=> must be a common oriented arc");
    CHECK(pairType("c") == "pair/const/pos/perm/orient/membership",
          "-> must be a membership arc");
    CHECK(pairType("e") == "pair/const/-/perm/noorien",
          "<=> must be an undirected common edge");
    CHECK(pairType("relation*") == "pair/const/pos/perm/orient/membership",
          "suffix inference must not change the arrow kind");

    SCgNode *relation = findNodeByIdtf(scene, "relation*");
    SCgNode *role = findNodeByIdtf(scene, "role'");
    SCgNode *parameter = findNodeByIdtf(scene, "parameter^");
    CHECK(relation && relation->typeAlias() == "node/const/perm/relation",
          "* suffix must create a non-role relation node");
    CHECK(role && role->typeAlias() == "node/const/perm/role",
          "' suffix must create a role relation node");
    CHECK(parameter && parameter->typeAlias() == "node/const/perm/group",
          "^ suffix must create a parameter/class node");

    const QString regenerated = Scs::Converter::generate(&scene);
    CHECK(regenerated.contains("a => b;;"),
          "=> must round-trip as =>, not as ->");
    CHECK(regenerated.contains("c -> d;;"),
          "-> must round-trip as ->");
    CHECK(regenerated.contains("e <=> f;;"),
          "<=> must round-trip as <=>");
}

static void testArrowToEdgeUsesMiddle()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    SCgNode *a = scene.createSCgNode(QPointF(100, 100));
    a->setIdtfValue("a");
    SCgNode *b = scene.createSCgNode(QPointF(400, 100));
    b->setIdtfValue("b");
    SCgNode *c = scene.createSCgNode(QPointF(250, 320));
    c->setIdtfValue("c");

    SCgPair *base = scene.createSCgPair(a, b, QVector<QPointF>());
    base->setPoints(QVector<QPointF>() << QPointF(100, 100) << QPointF(400, 100));

    SCgPair *arrow = scene.createSCgPair(c, base, QVector<QPointF>());
    CHECK(arrow->endObject() == base, "arrow must point to the edge");
    CHECK(qAbs(arrow->endDot() - 0.5f) < 0.001f,
          "an arrow to an edge must use the edge midpoint");

    const QPointF end = arrow->scenePoints().last();
    CHECK(pointsClose(end, QPointF(250, 100), 1.0),
          "arrow to an edge must end at the middle, not the edge endpoint");
}

static void testScsPreservesContours()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    SCgContour *outer = scene.createSCgContour(
        QVector<QPointF>() << QPointF(20, 20) << QPointF(520, 20)
                           << QPointF(520, 420) << QPointF(20, 420));
    SCgContour *inner = scene.createSCgContour(
        QVector<QPointF>() << QPointF(160, 120) << QPointF(380, 120)
                           << QPointF(380, 320) << QPointF(160, 320));
    SCgNode *innerNode = scene.createSCgNode(QPointF(250, 220));
    innerNode->setIdtfValue("inner_node");
    SCgNode *outerNode = scene.createSCgNode(QPointF(80, 80));
    outerNode->setIdtfValue("outer_node");

    inner->setParentItem(outer);
    innerNode->setParentItem(inner);
    outerNode->setParentItem(outer);

    const QUuid outerUid = outer->uid();
    const QUuid innerUid = inner->uid();
    const QUuid innerNodeUid = innerNode->uid();
    const QUuid outerNodeUid = outerNode->uid();
    const QVector<QPointF> outerPoints = outer->scenePoints();
    const QVector<QPointF> innerPoints = inner->scenePoints();

    const QString text = Scs::Converter::generate(&scene);
    CHECK(!text.contains("kbe-contours-managed"),
          "generated SCS must not emit a leading contour metadata header");
    CHECK(!text.startsWith("//"),
          "generated SCS must start with a statement, not comments");
    CHECK(text.contains("<- kbe_contour;;") &&
          text.contains("-> inner_node;;") &&
          text.contains("-> outer_node;;"),
          "generated SCS must contain contour membership");

    const Scs::Document document = Scs::Converter::parse(text);
    CHECK(document.contours.size() == 2,
          "SCS must parse both contours");
    CHECK(document.contourManaged,
          "SCS must remember that contours are managed");

    QUndoStack undo2;
    SCgScene scene2(&undo2);
    QString error;
    CHECK(Scs::Converter::apply(&scene2, document, &error),
          qPrintable(QString("contour SCS apply failed: %1").arg(error)));

    SCgContour *outer2 = static_cast<SCgContour*>(
        findObjectByUid(scene2, outerUid));
    SCgContour *inner2 = static_cast<SCgContour*>(
        findObjectByUid(scene2, innerUid));
    SCgNode *innerNode2 = findNodeByIdtf(scene2, "inner_node");
    SCgNode *outerNode2 = findNodeByIdtf(scene2, "outer_node");
    Q_UNUSED(innerNodeUid);
    Q_UNUSED(outerNodeUid);

    CHECK(outer2 && inner2 && innerNode2 && outerNode2,
          "contours and their children must survive an SCS round trip");
    if (outer2 && inner2 && innerNode2 && outerNode2)
    {
        CHECK(inner2->parentItem() == outer2,
              "nested contour must stay inside the outer contour");
        CHECK(innerNode2->parentItem() == inner2,
              "inner node must stay inside the inner contour");
        CHECK(outerNode2->parentItem() == outer2,
              "outer node must stay inside the outer contour");
        CHECK(outer2->scenePoints() == outerPoints,
              "outer contour geometry must be preserved");
        CHECK(inner2->scenePoints() == innerPoints,
              "inner contour geometry must be preserved");
    }
}

static void testScsPreservesBuses()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    SCgNode *owner = scene.createSCgNode(QPointF(80, 120));
    owner->setIdtfValue("owner");
    SCgNode *a = scene.createSCgNode(QPointF(320, 80));
    a->setIdtfValue("target_a");
    SCgNode *b = scene.createSCgNode(QPointF(320, 220));
    b->setIdtfValue("target_b");

    QVector<QPointF> busPoints;
    busPoints << QPointF(80, 140) << QPointF(80, 260);
    SCgBus *bus = scene.createSCgBus(busPoints, owner);
    SCgPair *pa = scene.createSCgPair(bus, a, QVector<QPointF>());
    SCgPair *pb = scene.createSCgPair(bus, b, QVector<QPointF>());
    Q_UNUSED(pa);
    Q_UNUSED(pb);

    const QString text = Scs::Converter::generate(&scene);
    CHECK(text.contains("owner -> target_a;;") &&
          text.contains("owner -> target_b;;"),
          "bus arrows must be represented from their owner node");

    const Scs::Document document = Scs::Converter::parse(text);
    QString error;
    CHECK(Scs::Converter::apply(&scene, document, &error),
          qPrintable(QString("bus SCS re-apply failed: %1").arg(error)));

    int buses = 0, pairs = 0;
    for (QGraphicsItem *item : scene.items())
    {
        if (item->type() == SCgBus::Type) ++buses;
        else if (item->type() == SCgPair::Type) ++pairs;
    }
    CHECK(buses == 1, "SCS round-trip must keep the bus");
    CHECK(pairs == 2, "SCS round-trip must keep both bus arrows");
}

static void testScsLevel4AndContent()
{
    const QString text = QStringLiteral(
        "fruit -> apple;\n"
        "  -> banana;;\n"
        "apple -> [red apple];;\n"
        "apple <- sc_node_material;;\n");

    const Scs::Document document = Scs::Converter::parse(text);
    CHECK(document.errors.isEmpty(), "level-4 SCS must parse");

    QUndoStack undo;
    SCgScene scene(&undo);
    QString error;
    CHECK(Scs::Converter::apply(&scene, document, &error),
          qPrintable(QString("level-4 SCS apply failed: %1").arg(error)));

    SCgNode *fruit = findNodeByIdtf(scene, "fruit");
    SCgNode *apple = findNodeByIdtf(scene, "apple");
    SCgNode *banana = findNodeByIdtf(scene, "banana");
    CHECK(fruit && apple && banana, "level-4 continuation must create all nodes");
    if (apple)
        CHECK(apple->typeAlias() == "node/const/perm/terminal",
              "SCS type keynode must change the node type");

    bool linkFound = false;
    for (QGraphicsItem *item : scene.items())
    {
        if (item->type() != SCgNode::Type)
            continue;
        SCgNode *node = static_cast<SCgNode*>(item);
        SCgContent::ContInfo info;
        node->contentInfo(info);
        if (info.type != SCgContent::Empty &&
            info.data.toString().contains("red apple"))
            linkFound = true;
    }
    CHECK(linkFound, "SCS [text] must create a node with content");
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

static void testSerializationChainedPairs()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    SCgNode *a = scene.createSCgNode(QPointF(40, 60));
    a->setIdtfValue("chain_a");
    SCgNode *b = scene.createSCgNode(QPointF(260, 60));
    b->setIdtfValue("chain_b");
    SCgPair *base = scene.createSCgPair(a, b,
                                        QVector<QPointF>() << QPointF(40, 60)
                                                           << QPointF(260, 60));
    SCgPair *compound = scene.createSCgPair(b, base,
                                            QVector<QPointF>() << QPointF(260, 60)
                                                               << QPointF(150, 60));
    const QUuid compoundUid = compound->uid();
    const QUuid baseUid = base->uid();

    const QByteArray state = scene.serializeState();
    QUndoStack undo2;
    SCgScene scene2(&undo2);
    QString error;
    CHECK(scene2.applyState(state, &error),
          qPrintable(QString("chained-pair state must apply: %1").arg(error)));

    int pairs = 0;
    for (QGraphicsItem *item : scene2.items())
        if (item->type() == SCgPair::Type)
            ++pairs;
    CHECK(pairs == 2, "compound arrow must survive a live-state round trip");

    SCgObject *base2 = findObjectByUid(scene2, baseUid);
    SCgObject *compound2 = findObjectByUid(scene2, compoundUid);
    CHECK(base2 && compound2, "both chained pairs must be restored");
    if (base2 && compound2)
    {
        SCgPair *compoundPair = static_cast<SCgPair*>(compound2);
        CHECK(compoundPair->beginObject() != 0 && compoundPair->endObject() == base2,
              "compound arrow must keep its target arrow endpoint");
    }

    // Applying over an existing scene must also be safe repeatedly.
    CHECK(scene2.applyState(state, &error), "re-applying chained state must succeed");
    CHECK(scene2.applyState(state, &error), "repeated state apply must not crash");
}

static void testScsPreservesDuplicateAndSpecialNodes()
{
    QUndoStack undo;
    SCgScene scene(&undo);

    SCgNode *dup1 = scene.createSCgNode(QPointF(120, 80));
    dup1->setIdtfValue("same_name");
    SCgNode *dup2 = scene.createSCgNode(QPointF(380, 90));
    dup2->setIdtfValue("same_name");
    SCgNode *padded = scene.createSCgNode(QPointF(170, 260));
    padded->setIdtfValue(QStringLiteral("  padded name  "));
    SCgNode *punct = scene.createSCgNode(QPointF(430, 290));
    punct->setIdtfValue(QStringLiteral("a;b -> c"));
    SCgNode *anon1 = scene.createSCgNode(QPointF(240, 420));
    anon1->setIdtfValue(QString());
    anon1->setContent(QStringLiteral("text/plain"), QVariant(QStringLiteral("hello")),
                      QString(), SCgContent::String);
    SCgNode *anon2 = scene.createSCgNode(QPointF(500, 430));
    anon2->setIdtfValue(QString());
    anon2->setContent(QStringLiteral("text/plain"), QVariant(QStringLiteral("hello")),
                      QString(), SCgContent::String);
    SCgNode *isolated = scene.createSCgNode(QPointF(620, 520));
    isolated->setIdtfValue("isolated_node");

    const QVector<SCgNode*> original = {dup1, dup2, padded, punct, anon1, anon2, isolated};
    QVector<QUuid> originalUids;
    QVector<QPointF> originalPos;
    QVector<QString> originalIdtf;
    for (SCgNode *node : original)
    {
        originalUids.append(node->uid());
        originalPos.append(node->scenePos());
        originalIdtf.append(node->idtfValue());
    }

    scene.createSCgPair(dup1, dup2, QVector<QPointF>());
    scene.createSCgPair(dup2, anon1, QVector<QPointF>());
    scene.createSCgPair(anon1, padded, QVector<QPointF>());
    scene.createSCgPair(anon2, punct, QVector<QPointF>());
    scene.createSCgPair(dup1, anon2, QVector<QPointF>());

    const QString text = Scs::Converter::generate(&scene);
    CHECK(text.contains(QStringLiteral("isolated_node <- sc_node;;")),
          "isolated default nodes must still be declared in SCS");
    const Scs::Document document = Scs::Converter::parse(text);
    CHECK(document.errors.isEmpty(), "generated SCS with metadata must parse");
    CHECK(document.nodes.size() == original.size(),
          "all duplicate content nodes must be represented in SCS");

    QString error;
    CHECK(Scs::Converter::apply(&scene, document, &error),
          qPrintable(QString("SCS apply with duplicate nodes failed: %1").arg(error)));

    int nodes = 0, pairs = 0;
    for (QGraphicsItem *item : scene.items())
    {
        if (item->type() == SCgNode::Type) ++nodes;
        else if (item->type() == SCgPair::Type) ++pairs;
    }
    CHECK(nodes == original.size(),
          "editing SCS must not drop or merge duplicate nodes");
    CHECK(pairs == 5, "editing SCS must preserve every arrow");

    for (int i = 0; i < original.size(); ++i)
    {
        SCgObject *restored = findObjectByUid(scene, originalUids.at(i));
        CHECK(restored != 0, "every existing node must keep its UUID after SCS apply");
        if (!restored)
            continue;
        SCgNode *node = static_cast<SCgNode*>(restored);
        CHECK(pointsClose(node->scenePos(), originalPos.at(i)),
              "editing SCS must keep duplicate/special node positions");
        CHECK(node->idtfValue() == originalIdtf.at(i),
              "editing SCS must keep the exact original identifier");
    }

    // Importing the same text into a fresh scene must restore all duplicates.
    QUndoStack undo2;
    SCgScene fresh(&undo2);
    CHECK(Scs::Converter::apply(&fresh, document, &error),
          qPrintable(QString("SCS import with duplicates failed: %1").arg(error)));
    int freshNodes = 0, freshPairs = 0;
    for (QGraphicsItem *item : fresh.items())
    {
        if (item->type() == SCgNode::Type) ++freshNodes;
        else if (item->type() == SCgPair::Type) ++freshPairs;
    }
    CHECK(freshNodes == original.size(), "fresh SCS import must keep all duplicate nodes");
    CHECK(freshPairs == 5, "fresh SCS import must keep all arrows");

    int sameName = 0;
    int paddedCount = 0;
    int contentCount = 0;
    for (QGraphicsItem *item : fresh.items())
    {
        if (item->type() != SCgNode::Type)
            continue;
        SCgNode *node = static_cast<SCgNode*>(item);
        if (node->idtfValue().startsWith(QStringLiteral("same_name")))
            ++sameName;
        if (node->idtfValue() == QStringLiteral("padded_name"))
            ++paddedCount;
        SCgContent::ContInfo info;
        node->contentInfo(info);
        if (info.type == SCgContent::String && info.data.toString() == QStringLiteral("hello"))
            ++contentCount;
    }
    CHECK(sameName == 2, "fresh import must keep both duplicate identifiers distinct");
    CHECK(paddedCount == 1, "fresh import must keep a readable sanitized identifier");
    CHECK(contentCount == 2, "fresh import must keep content of anonymous nodes");
}

static void testDeleteUndoDeleteClearDoesNotCrash()
{
    QUndoStack undo;
    SCgScene scene(&undo);
    SCgNode *node = scene.createSCgNode(QPointF(0, 0));
    node->setIdtfValue("temp");
    node->setSelected(true);
    scene.deleteSelObjectsCommand();
    undo.undo();
    for (QGraphicsItem *item : scene.items())
        if (item->type() == SCgNode::Type)
            item->setSelected(true);
    scene.deleteSelObjectsCommand();
    undo.clear();
    int nodes = 0;
    for (QGraphicsItem *item : scene.items())
        if (item->type() == SCgNode::Type)
            ++nodes;
    CHECK(nodes == 0, "deleted node must stay removed after clearing undo stack");
}

static void testScsApplyAfterUndoDeleteDoesNotDoubleDelete()
{
    QUndoStack undo;
    SCgScene scene(&undo);
    SCgNode *oldNode = scene.createSCgNode(QPointF(0, 0));
    oldNode->setIdtfValue("old");
    oldNode->setSelected(true);
    scene.deleteSelObjectsCommand();
    undo.undo();
    CHECK(!oldNode->isDead(), "undo must restore the deleted node");

    QString error;
    const Scs::Document document = Scs::Converter::parse(
                QStringLiteral("kept <- sc_node;;"));
    CHECK(Scs::Converter::apply(&scene, document, &error),
          qPrintable(QString("SCS apply after undo failed: %1").arg(error)));
    undo.clear();

    int nodes = 0;
    bool foundKept = false;
    for (QGraphicsItem *item : scene.items())
    {
        if (item->type() != SCgNode::Type)
            continue;
        ++nodes;
        if (static_cast<SCgNode*>(item)->idtfValue() == QStringLiteral("kept"))
            foundKept = true;
    }
    CHECK(nodes == 1 && foundKept,
          "SCS apply must leave only the document node after clearing undo history");
}

static void testNotDefinedNodeVisibleAndRoundTrips()
{
    QUndoStack undo;
    SCgScene scene(&undo);
    SCgNode *node = scene.createSCgNode(QPointF(0, 0));
    node->setIdtfValue("undefined_kind");
    node->setTypeAlias("node/-/-/not_define");
    CHECK(node->structType() == SCgAlphabet::StructType_NotDefine,
          "node/-/-/not_define must parse as a Not defined node");

    // Render the node alone on a white image and ensure it draws visible pixels.
    scene.setDrawGrid(false);
    const QRectF source(-40, -40, 80, 80);
    scene.setSceneRect(source);
    QImage image(80, 80, QImage::Format_ARGB32);
    image.fill(Qt::white);
    QPainter painter(&image);
    scene.render(&painter, QRectF(0, 0, 80, 80), source);
    painter.end();
    int visiblePixels = 0;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if (qGray(image.pixel(x, y)) < 220)
                ++visiblePixels;
    CHECK(visiblePixels > 0, "Not defined node must be visible when rendered");

    QTemporaryDir dir;
    CHECK(dir.isValid(), "temporary directory must be available");
    const QString file = dir.filePath("not_defined.gwf");
    GWFFileWriter writer;
    CHECK(writer.save(file, &scene), "GWF with Not defined node must save");

    QUndoStack undo2;
    SCgScene loadedScene(&undo2);
    GWFFileLoader loader;
    CHECK(loader.load(file, &loadedScene), "GWF with Not defined node must load");
    bool found = false;
    for (QGraphicsItem *item : loadedScene.items())
    {
        if (item->type() != SCgNode::Type)
            continue;
        SCgNode *loaded = static_cast<SCgNode*>(item);
        if (loaded->idtfValue() != "undefined_kind")
            continue;
        found = true;
        CHECK(loaded->typeAlias() == "node/-/-/not_define",
              "GWF must preserve node/-/-/not_define");
        CHECK(loaded->structType() == SCgAlphabet::StructType_NotDefine,
              "loaded Not defined node must keep its structure type");
    }
    CHECK(found, "GWF must keep the Not defined node");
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

static void testVersionOrder()
{
    const Version older(0, 7, 3, QString(), 0, QString());
    const Version newer(0, 7, 4, QString(), 0, QString());
    const Version nextMajor(1, 0, 0, QString(), 0, QString());
    CHECK(older < newer && older != newer, "patch numbers must affect ordering");
    CHECK(newer < nextMajor && !(nextMajor < newer), "major must take precedence");
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    testVersionOrder();
    testBusExtensionKeepsArrowAnchor();
    testDetachedArrowDoesNotCrash();
    testDeletingNodeDoesNotDeleteNeighbours();
    testMultiSelectionDeleteIsUndoable();
    testContourDeleteUndo();
    testLegacyGwfTypes();
    testGridPhaseIsStableWhileObjectsMove();
    testSerializationRoundTrip();
    testSerializationPreservesContourContents();
    testIdentifiersCompatibleWithKbe04();
    testFullTypeAlphabet();
    testScsRoundTrip();
    testScsPreservesExistingLayout();
    testScsBlankLinesKeepLayout();
    testNestedContourGeometryRepairsParenting();
    testScsTripleCoordinateComments();
    testScsArrowGeometryComments();
    testContourInteractionLayering();
    testScsPreservesLegacyMembershipPairOnBus();
    testScsReadableContoursAndCoordinateEditRevert();
    testScsEdgeKindsAndSuffixes();
    testArrowToEdgeUsesMiddle();
    testScsPreservesContours();
    testScsPreservesBuses();
    testScsLevel4AndContent();
    testGwfRoundTripKeepsUid();
    testSerializationChainedPairs();
    testScsPreservesDuplicateAndSpecialNodes();
    testDeleteUndoDeleteClearDoesNotCrash();
    testScsApplyAfterUndoDeleteDoesNotDoubleDelete();
    testNotDefinedNodeVisibleAndRoundTrips();
    testUndoRedoDoesNotDoubleDelete();

    if (failures == 0)
    {
        std::printf("All scene tests passed.\n");
        return 0;
    }

    std::fprintf(stderr, "%d test(s) failed.\n", failures);
    return 1;
}
