/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "scgscene.h"

#include "scgobject.h"
#include "scgnode.h"
#include "scgpair.h"
#include "scgbus.h"
#include "scgcontour.h"
#include "scgtextitem.h"
#include "scgpointgraphicsitem.h"
#include "scgcontentfactory.h"
#include "scgnodetextitem.h"

#include <QApplication>
#include <QDateTime>

#include "modes/scgbusmode.h"
#include "modes/scgpairmode.h"
#include "modes/scgcontourmode.h"
#include "modes/scgselectmode.h"
#include "modes/scginsertmode.h"
#include "modes/scgclonemode.h"

#include "commands/scgbasecommand.h"
#include "commands/scgcommandchangeincedentobject.h"
#include "commands/scgcommandclone.h"
#include "commands/scgcommandcontentchange.h"
#include "commands/scgcommandcontentvisibility.h"
#include "commands/scgcommandcreatebus.h"
#include "commands/scgcommandcreatecontour.h"
#include "commands/scgcommandcreatenode.h"
#include "commands/scgcommandcreatepair.h"
#include "commands/scgcommanddeletecontour.h"
#include "commands/scgcommandinsert.h"
#include "commands/scgcommandobjectdelete.h"
#include "commands/scgcommandobjectidtfchange.h"
#include "commands/scgcommandobjectmove.h"
#include "commands/scgcommandpointmove.h"
#include "commands/scgcommandobjecttypechange.h"
#include "commands/scgcommandselectedobjectmove.h"
#include "commands/scgcommandpointschange.h"
#include "commands/scgcommandidtfmove.h"
#include "commands/scgcommandswappairorient.h"
#include "commands/scgcommandremovebreakpoints.h"
#include "commands/scgcommandminimizecontour.h"

#include <QUrl>
#include <QSet>
#include <QFile>
#include <QMessageBox>
#include <QKeyEvent>
#include <QVector2D>
#include <QUndoStack>
#include <QGraphicsItemGroup>
#include <QGraphicsView>
#include <QGraphicsProxyWidget>
#include <QCursor>
#include <QMimeData>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <algorithm>
#include <cmath>
#include <functional>

SCgScene::SCgScene(QUndoStack *undoStack, QObject *parent) :
    QGraphicsScene(parent),
    mMode(0),
    mUndoStack(undoStack),
    mIsGridDrawn(false),
    mIsIdtfModelDirty(true),
    mCursor(0,0),
    mPreviousEditMode(Mode_Select),
    mMousePressed(false),
    mMousePressedAt(0)
{
    mSceneModes.fill(0,(int)Mode_Count);

    mSceneModes[Mode_Bus] = new SCgBusMode(this);
    mSceneModes[Mode_Pair] = new SCgPairMode(this);
    mSceneModes[Mode_Contour] = new SCgContourMode(this);
    mSceneModes[Mode_Select] = new SCgSelectMode(this);
    mSceneModes[Mode_InsertTemplate] = new SCgInsertMode(this);
    mSceneModes[Mode_Clone] = new SCgCloneMode(this);

    setEditMode(Mode_Select);
}

SCgScene::~SCgScene()
{
    // delete event handlers
    for (int i = 0; i < mSceneModes.size(); ++i)
        delete mSceneModes[i];
    mSceneModes.clear();
}

void SCgScene::setEditMode(EditMode mode)
{
    if (mode < 0 || mode >= Mode_Count || !mSceneModes.at(mode))
        return;

    if(mMode)
    {
        if(mMode->mode() != mode) {
            mMode->deactivate();
            mPreviousEditMode = mMode->mode();
        }

        mMode->clean();
    }

    mMode = mSceneModes.at(mode);
    mMode->activate();

    editModeChanged(mode);
}

SCgScene::EditMode SCgScene::editMode() const
{
    return mMode->mode();
}

bool SCgScene::isDrawing() const
{
    return mMode && mMode->isDrawing();
}

bool SCgScene::isUserInteracting() const
{
    if (!mMousePressed)
        return false;
    // A release event can be lost when the window loses focus, a modal dialog
    // opens or the mouse is released outside the viewport.  Do not let such a
    // stale flag block remote collaboration updates forever.  A real drag
    // still reports its pressed button through QApplication::mouseButtons().
    if ((QApplication::mouseButtons() &
         (Qt::LeftButton | Qt::RightButton | Qt::MiddleButton)) == 0 &&
        mMousePressedAt > 0 &&
        QDateTime::currentMSecsSinceEpoch() - mMousePressedAt > 4000)
        return false;
    return true;
}

void SCgScene::cancelUserInteraction()
{
    mMousePressed = false;
    mMousePressedAt = 0;
}

void SCgScene::cancelDrawing()
{
    if (mMode && mMode->isDrawing())
        mMode->clean();
}

void SCgScene::normalizeContourHierarchy()
{
    QList<SCgContour*> contours;
    for (QGraphicsItem *item : items())
        if (item && item->type() == SCgContour::Type)
        {
            SCgContour *contour = static_cast<SCgContour*>(item);
            if (!contour->isDead() && contour->scenePoints().size() >= 3)
                contours.append(contour);
        }

    if (contours.size() < 2)
        return;

    QHash<SCgContour*, QPolygonF> polygons;
    QHash<SCgContour*, qreal> areas;
    for (SCgContour *contour : contours)
    {
        const QPolygonF polygon(contour->scenePoints());
        polygons.insert(contour, polygon);
        areas.insert(contour, qAbs(polygon.boundingRect().width() *
                                   polygon.boundingRect().height()));
    }

    // Parents must be geometrically larger.  Choosing the smallest such
    // contour gives the correct innermost parent and also repairs GWF files
    // whose explicit parent attributes contradict the drawing.
    for (SCgContour *contour : contours)
    {
        const QPolygonF polygon = polygons.value(contour);
        const qreal area = areas.value(contour);
        SCgContour *best = 0;
        qreal bestArea = 0;

        for (SCgContour *candidate : contours)
        {
            if (candidate == contour || areas.value(candidate) <= area)
                continue;
            const QPolygonF candidatePolygon = polygons.value(candidate);
            bool containsAll = true;
            for (const QPointF &point : contour->scenePoints())
                if (!candidatePolygon.containsPoint(point, Qt::OddEvenFill))
                {
                    containsAll = false;
                    break;
                }
            if (!containsAll)
                continue;
            const qreal candidateArea = areas.value(candidate);
            if (!best || candidateArea < bestArea)
            {
                best = candidate;
                bestArea = candidateArea;
            }
        }

        if (contour->parentItem() != best)
            contour->setParentItem(best);
    }
}

SCgObject* SCgScene::objectAt(const QPointF &point) const
{
    QList<QGraphicsItem*> itemList = items(point, Qt::IntersectsItemShape, Qt::DescendingOrder);


    foreach(QGraphicsItem* it, itemList)
        if (SCgObject::isSCgObjectType(it->type()))
            return static_cast<SCgObject*>(it);

    return 0;
}

void SCgScene::renderToImage(QPainter *painter, const QRectF &target, const QRectF &source, Qt::AspectRatioMode aspectRatioMode)
{
    QBrush brush = backgroundBrush();
    setBackgroundBrush(QBrush(Qt::NoBrush));
    render(painter, target, source, aspectRatioMode);
    setBackgroundBrush(brush);
}

void SCgScene::updateIdtfList()
{
    mIdtfList.clear();
    foreach(QGraphicsItem* item, items())
        if(SCgObject::isSCgObjectType(item->type()))
        {
            QString idtf = static_cast<SCgObject*>(item)->idtfValue();
            if(idtf != QString())
                mIdtfList.append(idtf);
        }

    mIdtfList.removeDuplicates();
    mIsIdtfModelDirty = false;
}

QStringList SCgScene::idtfList()
{
    if(mIsIdtfModelDirty)
        updateIdtfList();

    return mIdtfList;
}

QList<SCgObject*> SCgScene::itemsByType(int type) const {
    QList<QGraphicsItem*> allItems = items();
    QList<SCgObject*> resultList;
    foreach (QGraphicsItem* item, allItems)
        if (item->type() == type) resultList.append(static_cast<SCgObject*>(item));
    return resultList;
}


void SCgScene::setIdtfDirtyFlag()
{
    mIsIdtfModelDirty = true;
}

void SCgScene::mouseDoubleClickEvent(QGraphicsSceneMouseEvent *event)
{
    mMode->mouseDoubleClick(event);
    //    if(!event->isAccepted())
    QGraphicsScene::mouseDoubleClickEvent(event);
}

void SCgScene::mousePressEvent(QGraphicsSceneMouseEvent *event)
{
    Q_ASSERT(mMode);
    mMousePressed = true;
    mMousePressedAt = QDateTime::currentMSecsSinceEpoch();

    mMode->mousePress(event);
    if (!event->isAccepted())
        QGraphicsScene::mousePressEvent(event);
}

void SCgScene::mouseMoveEvent(QGraphicsSceneMouseEvent *event)
{
    Q_ASSERT(mMode);

    mMode->mouseMove(event);
    if(!event->isAccepted())
        QGraphicsScene::mouseMoveEvent(event);
}

void SCgScene::mouseReleaseEvent(QGraphicsSceneMouseEvent *event)
{
    Q_ASSERT(mMode);
    mMousePressed = false;
    mMousePressedAt = 0;

    mMode->mouseRelease(event);
    if(!event->isAccepted())
        QGraphicsScene::mouseReleaseEvent(event);
}

void SCgScene::keyPressEvent(QKeyEvent *event)
{
    Q_ASSERT(mMode);
    //    if (event->modifiers() == Qt::ShiftModifier && mEventHandler->mode() == Mode_Select)
    //        setEditMode(Mode_Clone);
    mMode->keyPress(event);
    if(!event->isAccepted())
        QGraphicsScene::keyPressEvent(event);
}

void SCgScene::keyReleaseEvent(QKeyEvent *event)
{
    Q_ASSERT(mMode);
    mMode->keyRelease(event);
    if(!event->isAccepted())
        QGraphicsScene::keyReleaseEvent(event);
}

SCgNode* SCgScene::createSCgNode(const QPointF &pos)
{
    SCgNode *node = new SCgNode;

    node->setPos(pos);
    node->setTypeAlias("node/const/perm/general");

    addItem(node);
    return node;
}

SCgPair* SCgScene::createSCgPair(SCgObject *begObj, SCgObject *endObj, const QVector<QPointF> &points)
{
    Q_ASSERT_X(begObj && endObj,
               "SCgPair* SCgScene::createSCgPair(SCgObject *begObj, SCgObject *endObj, const QVector<QPointF> &points)",
               "Begin or end object is null");
    SCgPair *pair = new SCgPair;

    pair->setTypeAlias("pair/const/pos/perm/orient/membership");

    pair->setBeginObject(begObj);
    pair->setEndObject(endObj);

    pair->setPoints(points);

    addItem(pair);

    return pair;
}

SCgBus* SCgScene::createSCgBus(const QVector<QPointF>& points, SCgNode *owner)
{
    SCgBus* bus = new SCgBus;

    if (owner != 0)
        bus->setOwner(owner);

    bus->setPoints(points);

    addItem(bus);

    return bus;
}

SCgContour* SCgScene::createSCgContour(const QVector<QPointF> &points)
{
    SCgContour *contour = new SCgContour;

    SCgPointObject::PointFVector v = points;
    QPolygonF polygon(v);

    QPointF center = polygon.boundingRect().center();

    contour->setPos(center);
    contour->setPoints(v);
    contour->setTypeAlias("contour/const/perm");

    addItem(contour);

    return contour;
}

SCgBaseCommand* SCgScene::deleteSelObjectsCommand(SCgBaseCommand* parentCmd, bool addToStack)
{
    const QList<QGraphicsItem*> selObjects = selectedItems();
    QList<SCgBaseCommand*> commands;

    // QGraphicsScene's deletion can cascade from a node to its bus and
    // incident arrows.  Collect commands first, then execute them as one
    // macro so undo/redo covers every selected object.  (The old code put
    // every command into a parent command but never called the children's
    // redo(), so only the first object was actually deleted.)
    for (QGraphicsItem *item : selObjects)
    {
        if (!item || !SCgObject::isSCgObjectType(item->type()))
            continue;

        SCgObject *obj = static_cast<SCgObject*>(item);
        if (obj->isDead())
            continue;

        commands.append(new SCgCommandObjectDelete(this, obj, parentCmd));
    }

    // Delete points only if object is not deleted by previous operations
    if (commands.isEmpty())
    {
        SCgPointObject* parent = 0;
        SCgPointObject::PointFVector newPoints;
        QList<int> delIndexes; //< list with indexes of points which will be deleted

        for (QGraphicsItem *item : selObjects)
        {
            if (!item || item->type() != SCgPointGraphicsItem::Type)
                continue;

            SCgPointGraphicsItem *pointItem = static_cast<SCgPointGraphicsItem*>(item);
            if(!parent)
            {
                parent = pointItem->parentSCgPointObject();
                if (!parent)
                    break;
                newPoints = parent->points();
                if(newPoints.size() < 2 || (parent->type() == SCgContour::Type && newPoints.size() < 3))
                    break; //If there are not enough points, we  should do nothing.
            }
            if (parent != pointItem->parentSCgPointObject())
                continue;

            delIndexes.push_back(pointItem->pointIndex());
        }
        if(parent)
        {
            // Sort list in back order. Because after erasing item from vector, indexes
            // can be wrong. So we should delete in back order.
            std::sort(delIndexes.begin(), delIndexes.end(), std::greater<int>());

            foreach(const int& index, delIndexes)
            {
                int s = newPoints.size();
                if (index >= 0 && index < s &&
                    s > 2 && (parent->type() != SCgContour::Type || s > 3))//< another checking of points count
                    newPoints.erase(newPoints.begin()+index);
            }

            if(newPoints != parent->points())
                commands.append(new SCgCommandPointsChange(this, parent, newPoints, parentCmd));
        }
    }

    if (commands.isEmpty())
        return 0;

    if (!addToStack)
    {
        // Execute every command first, then destroy them.  Destroying a
        // command also destroys the detached objects it owns; doing that
        // between redo() calls could leave a later command pointing at an
        // object already freed when several selected objects cascade (for
        // example nested contours).
        for (SCgBaseCommand *command : commands)
            command->redo();
        for (SCgBaseCommand *command : commands)
            delete command;
        return 0;
    }

    mUndoStack->beginMacro(tr("Delete objects"));
    for (SCgBaseCommand *command : commands)
        mUndoStack->push(command);
    mUndoStack->endMacro();

    return commands.last();
}

SCgBaseCommand* SCgScene::changeIdtfCommand(SCgObject *object, const QString &idtf, SCgBaseCommand* parentCmd, bool addToStack)
{
    Q_ASSERT_X(object != 0,
               "void SCgScene::changeIdtf(SCgObject *object, const QString &idtf)",
               "Object pointer is null");

    SCgBaseCommand* cmd = new SCgCommandObjectIdtfChange(this, object, idtf, parentCmd);

    // check if need to change object type
    if (!idtf.isEmpty())
    {
        SCgAlphabet &alphabet = SCgAlphabet::getInstance();
        bool typeChanged = false;
        QStringList splittedAlias = object->typeAlias().split("/");

        // Malformed/empty aliases used to crash here with an out-of-range
        // QStringList::at(1).  Normalize the alias to the expected shape.
        while (splittedAlias.size() < 3)
            splittedAlias.append("-");

        if (object->type() == SCgNode::Type || object->type() == SCgPair::Type)
        {
            if (idtf.startsWith('_') && splittedAlias.at(1) != alphabet.aliasFromConstCode(SCgAlphabet::Var))
            {
                splittedAlias[1] = alphabet.aliasFromConstCode(SCgAlphabet::Var);
                typeChanged = true;
            }
        }

        // check possible node types
        if (object->type() == SCgNode::Type && splittedAlias.size() > 2)
        {
            int structIndex = 2;
            if (splittedAlias.size() > 3 &&
                (splittedAlias.at(2) == "perm" ||
                 splittedAlias.at(2) == "temp" ||
                 splittedAlias.at(2) == "any"))
                structIndex = 3;

            // role relation
            if (idtf.endsWith('\''))
            {
                splittedAlias[structIndex] = alphabet.aliasFromStructCode(SCgAlphabet::StructType_Role);
                typeChanged = true;
            }

            // binary relation
            if (idtf.endsWith('*'))
            {
                splittedAlias[structIndex] = alphabet.aliasFromStructCode(SCgAlphabet::StructType_Relation);
                typeChanged = true;
            }
        }

        // if type changed, then make new type alias and setup it to object
        if (typeChanged)
        {
            QString newType;
            for (int i = 0; i < splittedAlias.size(); ++i)
                newType.append(splittedAlias.at(i) + "/");

            changeObjectTypeCommand(object, newType.mid(0, newType.size() - 1), cmd, false);
        }
    }

    if (addToStack)
        mUndoStack->push(cmd);

    return cmd;
}


SCgBaseCommand* SCgScene::changeObjectTypeCommand(SCgObject *object, const QString &type, SCgBaseCommand* parentCmd, bool addToStack)
{
    QString oldType = object->typeAlias();

    SCgBaseCommand* cmd = new SCgCommandObjectTypeChange(this, object, type, parentCmd);

    if (addToStack)
        mUndoStack->push(cmd);

    return cmd;
}


SCgBaseCommand* SCgScene::deleteContourCommand(SCgContour *contour, SCgBaseCommand* parentCmd, bool addToStack)
{
    Q_ASSERT_X(contour != 0,
               "void SCgScene::deleteContour(SCgContour *contour)",
               "Pointer to contour object is null");

    SCgBaseCommand* cmd = new SCgCommandDeleteContour(this, contour, parentCmd);

    if(addToStack)
        mUndoStack->push(cmd);

    return cmd;
}

SCgBaseCommand* SCgScene::swapPairOrientCommand(SCgPair *pair, SCgBaseCommand *parentCmd, bool addToStack)
{
    Q_ASSERT_X(pair != 0,
               "SCgBaseCommand* SCgScene::swapPairOrient(SCgPair *pair, SCgBaseCommand *parentCmd, bool addToStack)",
               "Pointer to pair object is null");

    SCgBaseCommand* cmd = new SCgCommandSwapPairOrient(this, pair, parentCmd);

    if (addToStack)
        mUndoStack->push(cmd);

    return cmd;
}

SCgBaseCommand* SCgScene::changeContentVisibilityCommand(SCgNode *node, bool visibility, bool allContent, SCgBaseCommand *parentCmd, bool addToStack)
{
    SCgBaseCommand* cmd = 0;
    if (allContent)
    {
        cmd = new SCgCommandAllContentVisibility(this, visibility, parentCmd);
    }
    else {
        Q_ASSERT_X(node != 0,
                   "void SCgScene::changeContentVisibility(SCgNode *node, bool visibility)",
                   "Pointer to node object is null");

        cmd = new SCgCommandContentVisibility(this, node, visibility, parentCmd);

    }
    if(addToStack)
        mUndoStack->push(cmd);

    return cmd;
}

SCgBaseCommand* SCgScene::changeContentDataCommand(SCgNode *node, const SCgContent::ContInfo &contInfo, SCgBaseCommand* parentCmd, bool addToStack)
{
    Q_ASSERT_X(node != 0,
               "void SCgScene::changeContentData(SCgNode *node, const QVariant &data, const QString &format, "
               "SCgContent::ContType cType, const QString &fileName)",
               "Pointer to node is null");

    SCgBaseCommand* cmd = new SCgCommandContentChange(this, node, contInfo, parentCmd);

    if(addToStack)
        mUndoStack->push(cmd);

    return cmd;
}

void SCgScene::pasteCommand(QList<QGraphicsItem*> itemList, SCgContour* parent)
{
    Q_ASSERT(mMode->mode() == Mode_InsertTemplate);

    QList<SCgObject*> objList;
    foreach (QGraphicsItem* item, itemList)
        if (item && SCgObject::isSCgObjectType(item->type()))
            objList.append(static_cast<SCgObject*>(item));

    if (!objList.isEmpty())
        mUndoStack->push(new SCgCommandInsert(this,objList,parent,0));

    setEditMode(mPreviousEditMode);
}

void SCgScene::cloneCommand(QList<QGraphicsItem*> itemList, SCgContour* parent)
{
    Q_ASSERT(mMode->mode() == Mode_Clone);

    QList<SCgObject*> objList;
    foreach (QGraphicsItem* item, itemList)
        if (item && SCgObject::isSCgObjectType(item->type()))
            objList.append(static_cast<SCgObject*>(item));

    if (!objList.isEmpty())
        mUndoStack->push(new SCgCommandClone(this,objList,parent,0));

    setEditMode(mPreviousEditMode);
}


SCgScene::EditMode SCgScene::previousMode() const {
    return mPreviousEditMode;
}

SCgBaseCommand* SCgScene::moveSelectedCommand(const ItemUndoInfo& undoInfo, SCgBaseCommand* parentCmd, bool addToStack)
{
    ObjectUndoInfo objUndoInfo;
    QList<SCgBaseCommand*> commands;

    for (auto it = undoInfo.constBegin(); it != undoInfo.constEnd(); ++it)
    {
        QGraphicsItem* item = it.key();
        if (!item)
            continue;

        if (SCgObject::isSCgObjectType(item->type()))
        {
            // A node with a bus is moved through the bus; skip the duplicate
            // node command (the old "temporary fix").
            if (item->type() != SCgNode::Type ||
                !undoInfo.contains(static_cast<SCgNode*>(item)->bus()))
                objUndoInfo[item] = it.value();
        }
        else if (item->type() == SCgPointGraphicsItem::Type)
        {
            SCgPointGraphicsItem* pointItem = static_cast<SCgPointGraphicsItem*>(item);
            if (pointItem->parentSCgPointObject())
                commands.append(new SCgCommandPointMove(this, pointItem->parentSCgPointObject(),
                                                        pointItem->pointIndex(),
                                                        it.value().first.second,
                                                        it.value().second.second,
                                                        parentCmd));
        }
        else if (item->type() == SCgIncidentPointGraphicsItem::Type)
        {
            SCgIncidentPointGraphicsItem* i_item = static_cast<SCgIncidentPointGraphicsItem*>(item);
            if (!i_item->canBeFixed())
                continue;

            SCgPointObject* p = i_item->parentSCgPointObject();
            if (!p || p->isDead())
                continue;

            SCgPointObject::IncidentRole role = i_item->role();
            SCgObject* oldObject = p->objectWithRole(role);
            SCgObject* newObject = i_item->objectAtPoint();
            if (!newObject)
                continue;

            const QPointF& oldPoint = it.value().first.second;
            const QPointF& newPoint = it.value().second.second;

            if ((newObject->type() != SCgNode::Type || oldObject != newObject) &&
                (oldObject != newObject || oldPoint != newPoint))
                commands.append(new SCgCommandChangeIncedentObject(this, p, role,
                                                                   newObject, newPoint, parentCmd));
        }
        else if (item->type() == SCgTextItem::Type || item->type() == SCgNodeTextItem::Type)
        {
            SCgObject *textOwner = dynamic_cast<SCgObject*>(item->parentItem());
            if (!textOwner)
                continue;

            commands.append(new SCgCommandIdtfMove(textOwner, this,
                                                   it.value().first.second,
                                                   it.value().second.second,
                                                   parentCmd));
        }
    }

    if (!objUndoInfo.isEmpty())
        commands.prepend(new SCgCommandSelectedObjectMove(this, objUndoInfo, parentCmd));

    if (commands.isEmpty())
        return 0;

    if (!addToStack)
    {
        for (SCgBaseCommand *command : commands)
        {
            command->redo();
            delete command;
        }
        return 0;
    }

    mUndoStack->beginMacro(tr("Move objects"));
    for (SCgBaseCommand *command : commands)
        mUndoStack->push(command);
    mUndoStack->endMacro();

    return commands.first();
}


SCgBaseCommand* SCgScene::addPointCommand(SCgPointObject* obj, const QPointF& point, SCgBaseCommand* parentCmd, bool addToStack)
{
    if (!obj)
        return 0;

    SCgPointObject::PointFVector oldPoints = obj->scenePoints();
    if (oldPoints.size() < 2)
        return 0;

    SCgPointObject::PointFVector newPoints = oldPoints;
    int i = SCgPointObject::indexForPoint(oldPoints, point, obj->type() == SCgContour::Type ? true : false);
    if (i < 0)
        i = oldPoints.size();
    newPoints.insert(i, point);

    SCgBaseCommand* cmd = new SCgCommandPointsChange(this, obj, newPoints, parentCmd);

    if(addToStack)
        mUndoStack->push(cmd);

    return cmd;

}

SCgBaseCommand* SCgScene::createNodeCommand(const QPointF& pos,
                                            SCgContour* parent,
                                            SCgBaseCommand* parentCmd,
                                            bool addToStack)
{
    SCgBaseCommand* cmd = new SCgCommandCreateNode(this, pos, parent, parentCmd);

    if(addToStack)
        mUndoStack->push(cmd);

    return cmd;
}


SCgBaseCommand* SCgScene::createBusCommand(SCgNode* owner,
                                           const QVector<QPointF> &points,
                                           SCgContour* parent,
                                           SCgBaseCommand* parentCmd,
                                           bool addToStack)
{
    SCgBaseCommand* cmd = new SCgCommandCreateBus(this, owner, points, parent, parentCmd);

    if(addToStack)
        mUndoStack->push(cmd);

    return cmd;
}

SCgBaseCommand* SCgScene::createPairCommand( const QVector<QPointF> &points,
                                             SCgObject* beginObj,
                                             SCgObject* endObj,
                                             SCgContour* parent,
                                             SCgBaseCommand* parentCmd,
                                             bool addToStack)
{
    SCgBaseCommand* cmd = (new SCgCommandCreatePair(this, points, beginObj, endObj, parent, parentCmd));

    if(addToStack)
        mUndoStack->push(cmd);

    return cmd;
}

SCgBaseCommand* SCgScene::createContourCommand(const QList<QGraphicsItem*>& childs,
                                               const QVector<QPointF> &points,
                                               SCgContour* parent,
                                               SCgBaseCommand* parentCmd,
                                               bool addToStack)
{
    SCgBaseCommand* cmd = new SCgCommandCreateContour(this, childs, points, parent, parentCmd);

    if(addToStack)
        mUndoStack->push(cmd);

    return cmd;
}

SCgBaseCommand * SCgScene::removeBreakPointsCommand(SCgPair *pair, SCgBaseCommand *parentCmd, bool addToStack)
{
    Q_ASSERT_X(pair != 0,
               "SCgBaseCommand* SCgScene::removeBreakPointsCommand(SCgPair *pair, SCgBaseCommand *parentCmd, bool addToStack)",
               "Pointer to object is null");

    SCgBaseCommand *cmd = new SCgCommandRemoveBreakPoints(this, pair, parentCmd);

    if (addToStack) {
        mUndoStack->push(cmd);
    }

    return cmd;
}

SCgBaseCommand * SCgScene::minimizeContourCommand(SCgContour *contour, SCgBaseCommand *parentCmd, bool addToStack)
{
    Q_ASSERT_X(contour != 0,
               "SCgBaseCommand* SCgScene::minimizeContourCommand(SCgContour *contour, SCgBaseCommand *parentCmd, bool addToStack)",
               "Pointer to object is null");

    SCgBaseCommand *cmd = new SCgCommandMinimizeContour(this, contour, parentCmd);

    if (addToStack) {
        mUndoStack->push(cmd);
    }

    return cmd;
}

SCgBaseCommand* SCgScene::changeObjectPositionCommand(SCgObject* obj,
                                                      const QPointF& newPos,
                                                      SCgBaseCommand* parentCmd,
                                                      bool addToStack)
{
    Q_ASSERT_X(obj != 0,
               "SCgBaseCommand* SCgScene::changeObjectPositionCommand(SCgObject* obj, const QPointF& newPos, SCgBaseCommand* parentCmd)",
               "Pointer to object is null");

    SCgBaseCommand* cmd = new SCgCommandObjectMove(this, obj, obj->pos(), newPos, parentCmd);

    if(addToStack)
        mUndoStack->push(cmd);

    return cmd;
}

SCgBaseCommand* SCgScene::changeObjectPointsCommand(SCgPointObject* obj,
                                                    const QVector<QPointF>& newPoints,
                                                    SCgBaseCommand* parentCmd,
                                                    bool addToStack)
{
    Q_ASSERT_X(obj != 0,
               "SCgBaseCommand* SCgScene::changeObjectPositionCommand(SCgObject* obj, const QPointF& newPos, SCgBaseCommand* parentCmd)",
               "Pointer to object is null");

    SCgBaseCommand* cmd = new SCgCommandPointsChange(this, obj, newPoints, parentCmd);

    if(addToStack)
        mUndoStack->push(cmd);

    return cmd;
}

void SCgScene::addCommandToStack(SCgBaseCommand* cmd)
{
    Q_ASSERT_X(cmd != 0,
               "SCgScene::addCommandToStack(SCgBaseCommand* cmd)",
               "Pointer to command is null");

    mUndoStack->push(cmd);
}

void SCgScene::setDrawGrid(bool draw, QColor color, int xStep, int yStep)
{
    mXStep = xStep;
    mYStep = yStep;
    mIsGridDrawn = draw;
    mGridColor = color;
    update();
    if (!views().isEmpty() && views().first())
        views().first()->viewport()->update();
}

void SCgScene::drawBackground(QPainter* painter, const QRectF& rect)
{
    // Always paint the background brush first; the original code skipped it
    // when the grid was enabled, which made dark themes look broken.
    QGraphicsScene::drawBackground(painter, rect);

    if (!mIsGridDrawn || mXStep <= 0 || mYStep <= 0)
        return;

    // Keep the grid at a constant *screen* density.  A fixed scene step
    // disappears at 4% zoom (and becomes a solid wall at 900%), which made the
    // "Show grid" menu item look broken.
    qreal scale = 1.0;
    if (!views().isEmpty() && views().first())
        scale = qAbs(views().first()->transform().m11());
    scale = qBound<qreal>(0.01, scale, 100.0);

    const qreal stepX = mXStep / scale;
    const qreal stepY = mYStep / scale;
    if (stepX <= 0.0 || stepY <= 0.0)
        return;

    const qreal columns = rect.width() / stepX;
    const qreal rows = rect.height() / stepY;
    if (columns * rows > 100000)
        return;

    // Anchor the grid to the scene origin.  The old code derived the phase
    // from the (fractional) exposed rectangle and truncated the step to an
    // integer; moving a node changed the scene rect and made the whole grid
    // jump by a pixel or two.  Computing the first/last line from zero keeps
    // the grid stable while objects move, zoom or scroll.
    const int firstColumn = int(std::floor(rect.left() / stepX));
    const int firstRow = int(std::floor(rect.top() / stepY));
    const int lastColumn = int(std::ceil(rect.right() / stepX));
    const int lastRow = int(std::ceil(rect.bottom() / stepY));

    QVector<QLineF> minorLines;
    QVector<QLineF> majorLines;
    minorLines.reserve(lastColumn - firstColumn + lastRow - firstRow + 2);
    majorLines.reserve((minorLines.capacity() / 5) + 2);

    for (int col = firstColumn; col <= lastColumn; ++col)
    {
        const qreal x = col * stepX;
        QLineF line(x, rect.top(), x, rect.bottom());
        if (col % 5 == 0)
            majorLines.append(line);
        else
            minorLines.append(line);
    }

    for (int row = firstRow; row <= lastRow; ++row)
    {
        const qreal y = row * stepY;
        QLineF line(rect.left(), y, rect.right(), y);
        if (row % 5 == 0)
            majorLines.append(line);
        else
            minorLines.append(line);
    }

    painter->save();
    QColor minor = mGridColor;
    minor.setAlpha(90);
    painter->setPen(QPen(minor, 1.0 / scale));
    painter->drawLines(minorLines);
    QColor major = mGridColor;
    major.setAlpha(150);
    painter->setPen(QPen(major, 1.35 / scale));
    painter->drawLines(majorLines);
    painter->restore();
}


void SCgScene::setCursorPos(const QPointF& cursor)
{
    mCursor = cursor;
}


//! @return true if first item @p it1 lies left and above to item @p it2
bool topToBottomleftToRightSortingPredicate(SCgObject* it1, SCgObject* it2)
{
    Q_ASSERT(it1 && it2);
    bool isLeft = it1->sceneBoundingRect().x() < it2->sceneBoundingRect().x();
    bool isAbove = it1->sceneBoundingRect().y() < it2->sceneBoundingRect().y();
    bool haveSameY = it1->sceneBoundingRect().y() == it2->sceneBoundingRect().y();

    return isAbove || (isLeft && haveSameY);
}

SCgObject* SCgScene::find(const QString &ttf, FindFlags flg)
{
    if(ttf.isEmpty())
        return 0;

    // only SCgObjects
    QList<SCgObject*> list;
    foreach(QGraphicsItem* it, items())
    {
        if(SCgObject::isSCgObjectType(it->type()))
            list.append(static_cast<SCgObject*>(it));
    }

    if(list.isEmpty())
        return 0;

    //for providing the same order in different calls of this function
    //we sort itemList by scene positions of items.
    qSort(list.begin(), list.end(), topToBottomleftToRightSortingPredicate);
    QList<SCgObject*>::const_iterator beginIt = list.begin();

    //Finds item (rather iterator), that lies closer to mCursor. From this position find process begins.
    while (true)
    {
        SCgObject *curr = *beginIt;
        bool isRight = curr->sceneBoundingRect().x() >= mCursor.x();
        bool isBelow = curr->sceneBoundingRect().y() >= mCursor.y();
        if (isRight && isBelow)
            break;

        ++beginIt;
        if(beginIt == list.end())
            break;
    }

    //If we don't have to check item under mCursor
    //then we'll change iterator position corresponding to search direction
    if(beginIt != list.end())
    {
        if( !(flg & CheckCurrent) && (*beginIt)->sceneBoundingRect().topLeft() == mCursor)
        {
            if(flg & FindForward)
                ++beginIt;
            else if( beginIt != list.begin())
                --beginIt;
            else
                return 0;
        }
    }
    else if (flg & FindForward)
        return 0;
    else
        --beginIt;

    SCgObject* result = 0;

    //iterate over all
    QList<SCgObject*>::const_iterator it = beginIt;
    while(true)
    {
        if( (*it)->idtfValue().startsWith(ttf, ((flg & CaseSensitive) ? Qt::CaseSensitive : Qt::CaseInsensitive)))
        {
            result = *it;
            break;
        }

        if (flg & FindForward)
        {
            ++it;
            if(it == list.end())
                break;
        }
        else
        {
            if(it == list.begin())
                break;
            --it;
        }
    }

    return result;
}

namespace {

QJsonArray pointToJson(const QPointF &point)
{
    QJsonArray array;
    array.append(point.x());
    array.append(point.y());
    return array;
}

QPointF pointFromJson(const QJsonValue &value)
{
    const QJsonArray array = value.toArray();
    if (array.size() < 2)
        return QPointF();
    return QPointF(array.at(0).toDouble(), array.at(1).toDouble());
}

QJsonArray pointsToJson(const QVector<QPointF> &points)
{
    QJsonArray array;
    for (const QPointF &point : points)
        array.append(pointToJson(point));
    return array;
}

QVector<QPointF> pointsFromJson(const QJsonValue &value)
{
    QVector<QPointF> points;
    const QJsonArray array = value.toArray();
    for (const QJsonValue &item : array)
        points.append(pointFromJson(item));
    return points;
}

QString objectUid(const SCgObject *object)
{
    return object ? object->uid().toString(QUuid::WithoutBraces) : QString();
}

QJsonObject contentToJson(SCgNode *node)
{
    QJsonObject content;
    SCgContent::ContInfo info;
    node->contentInfo(info);

    content["type"] = int(info.type);
    content["mime"] = info.mimeType;
    content["file"] = info.fileName;
    content["visible"] = node->isContentVisible();

    if (info.type == SCgContent::Data)
        content["data"] = QString::fromLatin1(info.data.toByteArray().toBase64());
    else if (info.type != SCgContent::Empty)
        content["data"] = info.data.toString();

    return content;
}

} // namespace

QByteArray SCgScene::serializeState() const
{
    QJsonObject root;
    root["format"] = "kbe-state";
    root["version"] = 2;

    QList<QJsonObject> serializedObjects;
    const QList<QGraphicsItem*> allItems = items();

    for (QGraphicsItem *item : allItems)
    {
        if (!item || !SCgObject::isSCgObjectType(item->type()))
            continue;

        SCgObject *object = static_cast<SCgObject*>(item);
        if (object->isDead())
            continue;

        QJsonObject json;
        json["uid"] = objectUid(object);
        json["type_alias"] = object->typeAlias();
        json["idtf"] = object->idtfValue();

        if (SCgObject *parent = dynamic_cast<SCgObject*>(object->parentItem()))
            json["parent"] = objectUid(parent);

        switch (object->type())
        {
        case SCgNode::Type:
        {
            SCgNode *node = static_cast<SCgNode*>(object);
            json["kind"] = "node";
            json["x"] = node->scenePos().x();
            json["y"] = node->scenePos().y();
            json["idtf_pos"] = int(node->idtfPos());
            json["content"] = contentToJson(node);
            break;
        }
        case SCgContour::Type:
        {
            SCgContour *contour = static_cast<SCgContour*>(object);
            json["kind"] = "contour";
            json["points"] = pointsToJson(contour->scenePoints());
            json["color_back"] = contour->colorBack().name(QColor::HexArgb);
            break;
        }
        case SCgBus::Type:
        {
            SCgBus *bus = static_cast<SCgBus*>(object);
            json["kind"] = "bus";
            json["owner"] = objectUid(bus->owner());
            json["points"] = pointsToJson(bus->scenePoints());
            break;
        }
        case SCgPair::Type:
        {
            SCgPair *pair = static_cast<SCgPair*>(object);
            json["kind"] = "pair";
            json["begin"] = objectUid(pair->beginObject());
            json["end"] = objectUid(pair->endObject());
            json["begin_dot"] = double(pair->beginDot());
            json["end_dot"] = double(pair->endDot());
            json["points"] = pointsToJson(pair->scenePoints());
            break;
        }
        default:
            continue;
        }

        serializedObjects.append(json);
    }

    // QGraphicsScene::items() order depends on stacking and is not stable
    // across processes.  Sort by UUID so snapshots are byte-for-byte stable,
    // which makes collaboration diffs and tests deterministic.
    std::sort(serializedObjects.begin(), serializedObjects.end(),
              [](const QJsonObject &a, const QJsonObject &b) {
        return a.value("uid").toString() < b.value("uid").toString();
    });

    QJsonArray objects;
    for (const QJsonObject &object : serializedObjects)
        objects.append(object);

    root["objects"] = objects;
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

bool SCgScene::applyState(const QByteArray &state, QString *error)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(state, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
    {
        if (error)
            *error = parseError.errorString();
        return false;
    }

    const QJsonObject root = document.object();
    if (root.value("format").toString() != QStringLiteral("kbe-state") ||
        !root.value("objects").isArray())
    {
        if (error)
            *error = tr("Unsupported collaboration document format");
        return false;
    }

    const QJsonArray objects = root.value("objects").toArray();

    // A remote state replaces the document.  Undo history belongs to the old
    // document and must be discarded together with its detached objects.
    if (mMode)
        mMode->clean();

    if (mUndoStack)
        mUndoStack->clear();

    clearSelection();

    // Collect the top-level objects before deleting anything: deleting a
    // contour also destroys its child items, and the original list contains
    // pointers to those children as well.
    QList<SCgObject*> oldTopLevel;
    const QList<QGraphicsItem*> oldItems = items();
    for (QGraphicsItem *item : oldItems)
    {
        if (!item || item->parentItem())
            continue;
        if (!SCgObject::isSCgObjectType(item->type()))
            continue;
        oldTopLevel.append(static_cast<SCgObject*>(item));
    }
    for (SCgObject *object : oldTopLevel)
        delete object;

    mIsIdtfModelDirty = true;

    QMap<QString, SCgObject*> byUid;
    QMap<QString, QString> parents;
    QList<QJsonObject> pairs;
    QList<QJsonObject> buses;

    // Pass 1: nodes and contours.
    for (const QJsonValue &value : objects)
    {
        const QJsonObject json = value.toObject();
        const QString kind = json.value("kind").toString();
        const QString uid = json.value("uid").toString();
        if (uid.isEmpty())
            continue;

        if (kind == "node")
        {
            SCgNode *node = createSCgNode(QPointF(json.value("x").toDouble(),
                                                 json.value("y").toDouble()));
            node->setUid(QUuid(uid));
            node->setTypeAlias(json.value("type_alias").toString("node/const/perm/general"));
            node->setIdtfValue(json.value("idtf").toString());
            node->setIdtfPos(SCgNode::IdentifierPosition(json.value("idtf_pos").toInt()));

            const QJsonObject content = json.value("content").toObject();
            if (!content.isEmpty())
            {
                const int type = content.value("type").toInt();
                QVariant data;
                if (type == int(SCgContent::Data))
                    data = QVariant(QByteArray::fromBase64(content.value("data").toString().toLatin1()));
                else if (type != int(SCgContent::Empty))
                    data = QVariant(content.value("data").toString());

                node->setContent(content.value("mime").toString(), data,
                                 content.value("file").toString(),
                                 SCgContent::ContType(type));
                if (content.value("visible").toBool() && type != int(SCgContent::Empty))
                    node->showContent();
            }

            byUid[uid] = node;
            if (json.contains("parent"))
                parents[uid] = json.value("parent").toString();
        }
        else if (kind == "contour")
        {
            const QVector<QPointF> points = pointsFromJson(json.value("points"));
            if (points.size() < 3)
                continue;

            SCgContour *contour = createSCgContour(points);
            contour->setUid(QUuid(uid));
            contour->setTypeAlias(json.value("type_alias").toString("contour/const/perm"));
            contour->setIdtfValue(json.value("idtf").toString());
            contour->setColorBack(QColor(json.value("color_back").toString("#fafafa")));

            byUid[uid] = contour;
            if (json.contains("parent"))
                parents[uid] = json.value("parent").toString();
        }
        else if (kind == "bus")
            buses.append(json);
        else if (kind == "pair")
            pairs.append(json);
    }

    // Pass 2: buses (owner must already exist).
    for (const QJsonObject &json : buses)
    {
        const QString uid = json.value("uid").toString();
        if (uid.isEmpty())
            continue;
        SCgNode *owner = dynamic_cast<SCgNode*>(byUid.value(json.value("owner").toString(), 0));
        const QVector<QPointF> points = pointsFromJson(json.value("points"));
        if (points.size() < 2)
            continue;

        SCgBus *bus = createSCgBus(points, owner);
        bus->setUid(QUuid(uid));
        bus->setTypeAlias(json.value("type_alias").toString("bus"));
        bus->setIdtfValue(json.value("idtf").toString());

        byUid[uid] = bus;
        if (json.contains("parent"))
            parents[uid] = json.value("parent").toString();
    }

    // Pass 3: pairs.  A pair may point at another pair (compound edges);
    // JSON object order is UUID-sorted, so create them in dependency order.
    QSet<QString> pendingPairUids;
    for (const QJsonObject &json : pairs)
    {
        const QString uid = json.value("uid").toString();
        if (!uid.isEmpty())
            pendingPairUids.insert(uid);
    }
    QList<QJsonObject> pendingPairs = pairs;
    while (!pendingPairs.isEmpty())
    {
        QList<QJsonObject> deferred;
        bool progressed = false;
        for (const QJsonObject &json : pendingPairs)
        {
            const QString uid = json.value("uid").toString();
            if (uid.isEmpty())
                continue;
            const QString beginUid = json.value("begin").toString();
            const QString endUid = json.value("end").toString();
            SCgObject *begin = byUid.value(beginUid, 0);
            SCgObject *end = byUid.value(endUid, 0);
            if (!begin || !end)
            {
                if (begin == end && begin)
                    continue;
                const bool waitingForObject =
                        (!begin && pendingPairUids.contains(beginUid)) ||
                        (!end && pendingPairUids.contains(endUid));
                if (waitingForObject)
                    deferred.append(json);
                continue;
            }
            if (begin == end)
                continue;

            const QVector<QPointF> points = pointsFromJson(json.value("points"));
            SCgPair *pair = createSCgPair(begin, end, points);
            pair->setUid(QUuid(uid));
            pair->setTypeAlias(json.value("type_alias").toString("pair/const/pos/perm/orient/membership"));
            pair->setIdtfValue(json.value("idtf").toString());
            pair->setBeginDot(float(json.value("begin_dot").toDouble()));
            pair->setEndDot(float(json.value("end_dot").toDouble()));

            byUid[uid] = pair;
            pendingPairUids.remove(uid);
            if (json.contains("parent"))
                parents[uid] = json.value("parent").toString();
            progressed = true;
        }
        if (!progressed)
            break;
        pendingPairs = deferred;
    }

    // Pass 4: parent contours.  Positions are mapped by SCgObject::itemChange.
    for (auto it = parents.constBegin(); it != parents.constEnd(); ++it)
    {
        SCgObject *object = byUid.value(it.key(), 0);
        SCgObject *parent = byUid.value(it.value(), 0);
        if (object && parent && object != parent)
            object->setParentItem(parent);
    }

    normalizeContourHierarchy();

    // Refit every pair after the hierarchy has been restored.
    for (SCgObject *object : byUid)
        if (object->type() == SCgPair::Type)
            object->positionChanged();

    update();
    return true;
}

void SCgScene::dropEvent(QGraphicsSceneDragDropEvent *event)
{
    if (!event->mimeData()->hasUrls() || event->mimeData()->urls().isEmpty())
    {
        event->ignore();
        return;
    }

    // get only the first file
    QString fileName = event->mimeData()->urls().at(0).toLocalFile();
    if (fileName.isEmpty())
    {
        event->ignore();
        return;
    }

    QString ext = fileName.mid(fileName.lastIndexOf(".") + 1).toLower();
    QMap<QString, SCgContentFactory::MimeAndSCgTypes> ext2MIME = SCgContentFactory::registeredExtentions2MIME();
    if (ext2MIME.contains(ext))
    {
        QGraphicsItem *item = itemAt(event->scenePos());
        SCgContour *parentContour = 0;
        SCgNode *node = 0;

        // check if we have a contour object under cursor
        if (!item)
            createNodeCommand(event->scenePos(), 0);
        else if (item->type() == SCgContour::Type)
        {
            parentContour = dynamic_cast<SCgContour*>(item);
            createNodeCommand(event->scenePos(), parentContour);
        }

        item = itemAt(event->scenePos());
        if (!item)
        {
            event->ignore();
            return;
        }

        // check item we have a proxy widget under cursor
        if (item->type() == QGraphicsProxyWidget::Type)
            item = item->parentItem();
        node = qgraphicsitem_cast<SCgNode*>(item);
        if (!node)
        {
            event->ignore();
            return;
        }

        QString MIMEType = ext2MIME.value(ext).first;
        SCgContent::ContType cType = ext2MIME.value(ext).second;
        QFile file(fileName);
        if (file.open(QFile::ReadOnly))
            changeContentDataCommand(node, SCgContent::ContInfo(QVariant(file.readAll()), MIMEType, fileName, cType));
        else
            QMessageBox::information(0, tr("File opening error"), file.errorString());

        event->acceptProposedAction();
    }
    else {
        QMessageBox::information(0,
                                 tr("Unsupported extension"),
                                 tr("This file extension is not supported"));
        event->ignore();
    }
}

void SCgScene::ensureSelectedItemVisible()
{
    if (!selectedItems().isEmpty() && !views().isEmpty())
        views().first()->ensureVisible(selectedItems().first());
}

QGraphicsItem* SCgScene::itemAt(const QPointF & point) const
{
    if (views().isEmpty())
        return 0;
    return QGraphicsScene::itemAt(point, views().first()->transform());
}

SCgContour* SCgScene::contourAt(const QPointF &scenePos, QGraphicsItem *exclude) const
{
    SCgContour *best = 0;
    qreal bestArea = 0;
    for (QGraphicsItem *item : items())
    {
        if (!item || item->type() != SCgContour::Type)
            continue;
        SCgContour *contour = static_cast<SCgContour*>(item);
        if (contour->isDead() || contour == exclude)
            continue;
        if (exclude && exclude->isAncestorOf(contour))
            continue;
        const QVector<QPointF> points = contour->scenePoints();
        if (points.size() < 3)
            continue;
        const QPolygonF polygon(points);
        if (!polygon.containsPoint(scenePos, Qt::OddEvenFill))
            continue;
        const QRectF bounds = polygon.boundingRect();
        const qreal area = qAbs(bounds.width() * bounds.height());
        if (!best || area < bestArea)
        {
            best = contour;
            bestArea = area;
        }
    }
    return best;
}
