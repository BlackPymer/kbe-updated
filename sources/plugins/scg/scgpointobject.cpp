/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "scgpointobject.h"
#include "scgpointgraphicsitem.h"
#include "scgpair.h"

#include <QVector2D>

////////////////////////////////////////////////////////////////////////////////////////////////////
SCgPointObject::SCgPointObject(QGraphicsItem *parent)
    : SCgObject(parent)
{

}

SCgPointObject::~SCgPointObject()
{
}

SCgPointObject::PointFVector SCgPointObject::points() const
{
    return mPoints;
}

SCgPointObject::PointFVector SCgPointObject::scenePoints() const
{
    return mapToScene(mPoints);
}

void SCgPointObject::updateConnected()
{
    if(!mPointItems.empty())
    {
        foreach(SCgPointGraphicsItem* p, mPointItems)
        {
            if (p->pointIndex() >= 0 && p->pointIndex() < mPoints.size())
                p->setPos(mPoints.at(p->pointIndex()));
        }
    }
    SCgObject::updateConnected();
}

void SCgPointObject::createPointObjects()
{
    int i = mPoints.size() - 1;
    while(i >= 0)
    {
        SCgPointGraphicsItem* p = createPointItem(i);
        mPointItems.push_front(p);
        --i;
    }
    setZValue(100);
}

void SCgPointObject::destroyPointObjects()
{
    foreach(SCgPointGraphicsItem* p, mPointItems)
        delete p;
    mPointItems.clear();
    setZValue(mDefaultZValue);
}

namespace {

struct PairAttachment
{
    SCgPair *pair;
    bool isBegin;
    QPointF sceneAnchor;
};

} // namespace

void SCgPointObject::changePointPosition(int pointIndex, const QPointF& newPos)
{
    if (pointIndex < 0 || pointIndex >= mPoints.size())
        return;

    // Keep arrows that are attached to this line at the same *scene* point
    // while the line is stretched by dragging its handle.  Without this, a
    // two-point bus uses one segment and every attached arrow moves down with
    // the endpoint because its dot is stored as a relative fraction.
    QList<PairAttachment> attachments;
    foreach (SCgObject *connected, mConnectedObjects)
    {
        if (connected->type() != SCgPair::Type || connected->isDead())
            continue;

        SCgPair *pair = static_cast<SCgPair*>(connected);
        if (pair->beginObject() == this)
            attachments.append({pair, true, cross(QPointF(), pair->beginDot())});
        else if (pair->endObject() == this)
            attachments.append({pair, false, cross(QPointF(), pair->endDot())});
    }

    mPoints[pointIndex] = newPos;

    foreach (const PairAttachment &attachment, attachments)
    {
        if (attachment.isBegin)
            attachment.pair->setBeginDot(dotPos(attachment.sceneAnchor));
        else
            attachment.pair->setEndDot(dotPos(attachment.sceneAnchor));
    }
}

void SCgPointObject::setPoints(const PointFVector &points)
{
    if (points.size() < 2)
        return;

    // Remember where the arrows attached to this line are anchored.  Their
    // dot is stored as a sector index (0.5 = middle of the first segment).
    // Inserting a bend point shifts every sector after it, so without this
    // adjustment all attached arrows jump to a different segment — the
    // "everything moves down when I extend a bus" bug.
    QList<PairAttachment> attachments;
    foreach (SCgObject *connected, mConnectedObjects)
    {
        if (connected->type() != SCgPair::Type || connected->isDead())
            continue;

        SCgPair *pair = static_cast<SCgPair*>(connected);
        if (pair->beginObject() == this)
            attachments.append({pair, true, cross(QPointF(), pair->beginDot())});
        else if (pair->endObject() == this)
            attachments.append({pair, false, cross(QPointF(), pair->endDot())});
    }

    mPoints = points;
    for (int idx = 0; idx < mPoints.size(); ++idx)
        mPoints[idx] = mapFromScene(mPoints[idx]);

    // update points if they're displayed
    if(!mPointItems.empty())
    {
        destroyPointObjects();
        createPointObjects();
    }

    positionChanged();

    // Re-bind every attachment to the same geometric point on the new line.
    foreach (const PairAttachment &attachment, attachments)
    {
        if (attachment.isBegin)
            attachment.pair->setBeginDot(dotPos(attachment.sceneAnchor));
        else
            attachment.pair->setEndDot(dotPos(attachment.sceneAnchor));
    }
}

qreal SCgPointObject::distanceToSubpath(const QPointF& p0, const QPointF& p1, const QPointF& p)
{
    QVector2D v(p1 - p0);
    QVector2D w(p - p0);

    qreal dp1 = QVector2D::dotProduct(w,v);
    qreal dp2 = QVector2D::dotProduct(v,v);

    if (dp1 <= 0)
        return w.lengthSquared();
    if (dp2 <= dp1)
        return QVector2D(p - p1).lengthSquared();

    qreal b = dp1 / dp2;
    QPointF pb = p0 + (b*v).toPointF();
    return QVector2D(p - pb).lengthSquared();
}

int SCgPointObject::indexForPoint(const PointFVector& vector, const QPointF& point, bool closed)
{
    if (vector.size() < 2)
        return 0;

    ////////////////////////////////////////////
    // get sector with minimal distance to point
    qreal minDist = -1.f;
    int pointIndex = -1;

    int i = 1;

    for (; i < vector.size(); i++)
    {
        qreal curDist = distanceToSubpath(vector.at(i-1), vector.at(i), point);

        if(minDist < 0 || minDist > curDist)
        {
            minDist = curDist;
            pointIndex = i;
        }
    }

    if (closed)
    {
        qreal curDist = distanceToSubpath(vector.at(i-1), vector.at(0), point);

        if(minDist < 0 || minDist > curDist)
        {
            minDist = curDist;
            pointIndex = i;
        }
    }

    return pointIndex;
}

QPointF SCgPointObject::pointAt(int index) const
{
    if (index < 0 || index >= mPoints.size())
        return QPointF();
    return mPoints.at(index);
}

bool SCgPointObject::isAcceptable(SCgObject *obj, SCgPointObject::IncidentRole role) const
{
    Q_ASSERT_X(obj != 0,
               "bool SCgPointObject::isAcceptable(SCgObject *obj, IncidentRole role) const",
               "obj is null");
    Q_ASSERT_X(role >= 0 && role < SCgPointObject::IncidentRolesCount,
               "bool SCgPointObject::isAcceptable(SCgObject *obj, SCgPointObject::IncidentRole role) const",
               "unknown incident role");
    return false;
}

void SCgPointObject::changeIncidentObject(SCgObject *obj, const QPointF &point, SCgPointObject::IncidentRole role)
{
    Q_UNUSED(point);
    Q_UNUSED(obj);
    Q_UNUSED(role);
    Q_ASSERT_X(obj != 0,
               "void SCgPointObject::changeIncidentObject(SCgObject *obj, const QPointF &point, SCgPointObject::IncidentRole role)",
               "obj is null");
    Q_ASSERT_X(role >= 0 && role < SCgPointObject::IncidentRolesCount,
               "bool SCgPointObject::isAcceptable(SCgObject *obj, SCgPointObject::IncidentRole role) const",
               "unknown incident role");
}

SCgObject* SCgPointObject::objectWithRole(SCgPointObject::IncidentRole role) const
{
    Q_ASSERT_X(role >= 0 && role < SCgPointObject::IncidentRolesCount,
               "SCgObject* SCgPointObject::objectWithRole(SCgPointObject::IncidentRole role) const",
               "unknown incident role");
    return 0;
}

qreal SCgPointObject::dotAtRole(SCgPointObject::IncidentRole role) const
{
    Q_ASSERT_X(role >= 0 && role < SCgPointObject::IncidentRolesCount,
               "qreal SCgPointObject::dotAtRole(SCgPointObject::IncidentRole role) const",
               "unknown incident role");
    return 0;
}
