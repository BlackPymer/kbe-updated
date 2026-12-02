/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "scgbus.h"

#include "scgalphabet.h"
#include "scgnode.h"
#include "scgtextitem.h"
#include "scgpointgraphicsitem.h"

#include <QPainterPathStroker>
#include <QVector2D>

SCgBus::SCgBus() :
        mWidth(5.f),
        mOwner(0)
{
    mTypeAlias = "bus";

    // A bus is attached to its owner node.  Moving the bus body used to move
    // the owner node (and therefore every arrow connected to it), which made
    // "extending" a bus look like the whole diagram shifted down.  Buses are
    // now resized by dragging their point handles instead.
    setFlag(QGraphicsItem::ItemIsMovable, false);
    setToolTip(QObject::tr("sc.g-bus"));
    mDefaultZValue = 0;
}

SCgBus::~SCgBus()
{
    //Q_ASSERT(mOwner);   // must be deleted before
    if (mOwner)
    {
        mOwner->setBus(0);
        mOwner = 0;
    }
}

QRectF SCgBus::boundingRect() const
{
    return mShape.boundingRect().adjusted(-5, -5, 5, 5);
}

QPainterPath SCgBus::shape() const
{
    return mShape;
}

void SCgBus::paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget)
{
    SCgAlphabet::paintBus(painter, this);

    SCgObject::paint(painter, option, widget);
}

QVariant SCgBus::itemChange(GraphicsItemChange change, const QVariant &value)
{
    if (change == QGraphicsItem::ItemParentHasChanged && mOwner && !mOwner->isDead())
        mOwner->setParentItem(parentItem());

    return SCgObject::itemChange(change, value);
}

void SCgBus::positionChanged()
{
    // A bus without two points cannot be drawn.  Also, the owner may already
    // be dead while the undo stack is restoring a partially deleted subgraph.
    if (mPoints.size() < 2)
        return;

    if (mOwner && !mOwner->isDead())
    {
        mOwnerPos = mapFromScene(mOwner->scenePos());
        mPoints.first() = mapFromScene(mOwner->cross(mapToScene(mPoints.at(1)), 0.f));
    }

    updateShape();
}

void SCgBus::updateShape()
{
    if (mPoints.size() < 2)
        return;

    prepareGeometryChange();

    // creating shape
    mShape = QPainterPath();

    mShape.moveTo(mPoints.at(0));
    for (int i = 1; i < mPoints.size(); i++)
        mShape.lineTo(mPoints.at(i));

    QPainterPathStroker path_stroker;
    path_stroker.setJoinStyle(Qt::MiterJoin);
    path_stroker.setWidth(SCgAlphabet::lineWidthForShape());
    mShape = path_stroker.createStroke(mShape);

    mLineShape = mShape;

    // update item
    update();

    // update connected objects
    updateConnected();

    // update text position
    if (mTextItem)
        mTextItem->setTextPos((mPoints.at(0) + mPoints.at(1)) / 2.f);
}

void SCgBus::objectDelete(SCgObject *object)
{
    Q_UNUSED(object);
    if (mOwner)
        mOwner->setBus(0);
    mOwner = 0;
}

void SCgBus::del(QList<SCgObject*> &delList)
{
    if (isDead())
        return;

    // Arrows attached to the bus become invalid, but their other endpoints
    // must survive.
    const SCgObjectList connected = mConnectedObjects;
    for (SCgObject *object : connected)
        if (object && !object->isDead())
            object->del(delList);

    if (mOwner)
        mOwner->setBus(0);
    mOwner = 0;

    SCgObject::del(delList);
}

void SCgBus::undel(SCgScene *scene)
{
	if (mOwner)
		mOwner->setBus(this);
	SCgObject::undel(scene);
}

QPointF SCgBus::cross(const QPointF &from, float dot) const
{
    Q_UNUSED(from);
    if (mPoints.size() < 2)
        return scenePos();

    // get sector num
    int s = (int)dot;
    // get relative pos in sector
    float ds = dot - s;

    // calculating position
    if (!qIsFinite(dot) || s < 0)
    {
        s = 0;
        ds = 0.f;
    }
    if (s >= mPoints.size() - 1)
        s = mPoints.size() - 2;

    return mapToScene(mPoints[s] + (mPoints[s+1] - mPoints[s]) * ds);
}

float SCgBus::dotPos(const QPointF &point) const
{
    // get sector with minimal distance to point
    // and calculates relative dot position on it

    qreal minDist = -1.f;
    qreal result = 0.f;
    if (mPoints.size() < 2)
        return 0.f;
    QPointF np = mapFromScene(point);

    for (int i = 1; i < mPoints.size(); i++)
    {
        QPointF p1 = mPoints[i - 1];
        QPointF p2 = mPoints[i];

        QVector2D v(p2 - p1);
        QVector2D vp(np - p1);

        QVector2D vn = v.normalized();
        //vp.normalize();

        // calculate point on line
        QVector2D p = QVector2D(p1) + vn * QVector2D::dotProduct(vn, vp);
        if(v.length() == 0)
            return result;
        qreal dotPos = QVector2D(p.toPointF() - p1).length() / v.length();

        if (dotPos < 0.f || dotPos > 1.f)
            continue;

        // we doesn't need to get real length, because we need minimum
        // so we get squared length to make that procedure faster
        qreal d = QVector2D(np - p.toPointF()).lengthSquared();

        // compare with minimum distance
        if (minDist < 0.f || minDist > d)
        {
            minDist = d;
            result = (i - 1) + dotPos;
        }
    }

    return result;
}

SCgPointGraphicsItem* SCgBus::createPointItem(int pointIndex)
{
    if(pointIndex == 0)
        return new SCgIncidentPointGraphicsItem(this, pointIndex);

    return new SCgPointGraphicsItem(this, pointIndex);
}

bool SCgBus::isAcceptable(SCgObject* obj, SCgPointObject::IncidentRole role) const
{
    if(obj && obj->type() == SCgNode::Type && role == IncidentBegin)
        return true;
    return false;
}

void SCgBus::changeIncidentObject(SCgObject* obj, const QPointF& point, SCgPointObject::IncidentRole role)
{
    Q_UNUSED(point);
    if (isAcceptable(obj, role))
        setOwner(static_cast<SCgNode*>(obj));
}

SCgObject* SCgBus::objectWithRole(SCgPointObject::IncidentRole role) const
{
    if(role == IncidentBegin)
        return mOwner;
    return 0;
}

float SCgBus::getWidth() const
{
    return mWidth;
}

void SCgBus::setOwner(SCgNode *owner)
{
    if (mOwner == owner)
        return;

    if (mOwner)
    {
        if (!mOwner->isDead())
            mOwner->setBus(0);
        if (!mPoints.empty())
            mPoints.first() = mapFromScene(mOwner->scenePos());
    }

    mOwner = owner;
    if (mOwner)
        mOwner->setBus(this);
    positionChanged();
}

SCgNode* SCgBus::owner() const
{
    return mOwner;
}

void SCgBus::changePointPosition(int pointIndex, const QPointF& newPos)
{
    if (pointIndex < 0 || pointIndex >= mPoints.size())
        return;

    // The first point is owned by the node.  Dragging it must never detach
    // the bus from its owner.
    if (pointIndex == 0)
    {
        positionChanged();
        return;
    }

    SCgPointObject::changePointPosition(pointIndex, newPos);
    positionChanged();
}
