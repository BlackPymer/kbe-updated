/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "scgnode.h"

#include "scgcontentfactory.h"
#include "scgcontentviewer.h"
#include "scgbus.h"
#include "scgview.h"
#include "scgnodetextitem.h"
#include "scgconfig.h"

#include <QPainter>
#include <QVector2D>
#include <QGraphicsScene>
#include <QGraphicsView>

#define DEFAULT_IDTF_POS BottomRight

SCgNode::SCgNode(QGraphicsItem *parent) :
    SCgObject(parent),
    SCgContent(),
    mStructType(SCgAlphabet::StructUnknown),
    mPermType(SCgAlphabet::Permanent),
    mIsContentVisible(false),
    mContentViewer(0),
    mBus(0)
{
    mSize = QSizeF(22.f, 22.f);
    setFlag(QGraphicsItem::ItemIsMovable, true);
    setToolTip(QObject::tr("sc.g-node"));
    setZValue(2);
}

SCgNode::~SCgNode()
{
    //Q_ASSERT(!mBus);    // must be deleted before
    if (mContentViewer)
    {
        delete mContentViewer;
        mContentViewer = 0;
    }

    if (mBus)
    {
    	mBus->setOwner(0);
    	mBus = 0;
    }
}

void SCgNode::setTypeAlias(const QString &typeAlias)
{
    SCgObject::setTypeAlias(typeAlias);
    updateType();
}

SCgAlphabet::SCgNodeStructType SCgNode::structType() const
{
    return mStructType;
}

void SCgNode::updateType()
{
    /* updating information based on type alias */
    const QStringList sl = mTypeAlias.split('/');
    const auto part = [&sl](int index, const QString &fallback) {
        return index < sl.size() ? sl.at(index) : fallback;
    };

    mConstType = SCgAlphabet::getInstance().aliasToConstCode(part(1, "const"));

    // Newer KBE/GWF files use a four-part alias:
    //   node/const/perm/struct, node/var/perm/general, ...
    // while the older editor used node/const/struct.  Support both layouts.
    int structIndex = 2;
    const QString permanency = part(2, "");
    // Canonical four-part aliases include node/-/-/not_define, where the
    // permanency field is "-" rather than perm/temp/any.
    if (sl.size() > 3)
        structIndex = 3;

    mStructType = SCgAlphabet::getInstance().aliasToStructCode(part(structIndex, "general"));

    mPermType = SCgAlphabet::getInstance().aliasToPermanencyCode(permanency);
    if (mPermType == SCgAlphabet::PermUnknown)
        mPermType = SCgAlphabet::Permanent;
}

QRectF SCgNode::boundingRect() const
{
    QRectF res;

    if (!mIsContentVisible)
    {
        res = QRectF(-mSize.width() / 2.f, -mSize.height() / 2.f, mSize.width(), mSize.height());
    }else
    {
        QSizeF size(10, 10);
        if (mContentViewer)
            size = mContentViewer->size();

        res = QRectF(0, 0, size.width(), size.height());
        res.moveCenter(QPointF(0.f, 0.f));
        res.adjust(-5, -5, 5, 5);
    }

    return res;
}

QPainterPath SCgNode::shape() const
{
    QPainterPath path;
    QRectF boundRect = boundingRect();

    if (mIsContentVisible)
    {
        path.addRect(boundRect);
    }else
    {
        QMatrix matrix;
        switch (mConstType)
        {
        case SCgAlphabet::Const:
        case SCgAlphabet::ConstUnknown:
            path.addEllipse(boundRect);
            break;

        case SCgAlphabet::Var:
            path.addRect(boundRect);
            break;

        case SCgAlphabet::Meta:
        {
            QPolygonF diamond;
            diamond << QPointF(0, boundRect.top())
                    << QPointF(boundRect.right(), 0)
                    << QPointF(0, boundRect.bottom())
                    << QPointF(boundRect.left(), 0);
            path.addPolygon(diamond);
            path.closeSubpath();
            break;
        }

        default:
            break;
        }
    }

    return path;
}

QVariant SCgNode::itemChange(GraphicsItemChange change, const QVariant &value)
{
    if (mBus && !mBus->isDead() && change == QGraphicsItem::ItemParentHasChanged)
    {
        mBus->setParentItem(parentItem());
        updateConnected();
    }

    return SCgObject::itemChange(change, value);
}

void SCgNode::positionChanged()
{
}

void SCgNode::objectDelete(SCgObject *object)
{
    Q_UNUSED(object);
    if (mBus)
        mBus->setOwner(0);
}

void SCgNode::del(QList<SCgObject*> &delList)
{
    if (isDead())
        return;

    if(mIsContentVisible && mContentViewer)
        mContentViewer->hide();

    if(mBus)
        mBus->del(delList);

    // Delete incident arrows, but never their other endpoints.
    const SCgObjectList connected = mConnectedObjects;
    for (SCgObject *object : connected)
        if (object && !object->isDead())
            object->del(delList);

    SCgObject::del(delList);
}

void SCgNode::undel(SCgScene* scene)
{
    if(mBus)
        mBus->undel(scene);

    SCgObject::undel(scene);
    if(mIsContentVisible)
        mContentViewer->show();
}

QPointF SCgNode::cross(const QPointF &from, float dot) const
{
    Q_UNUSED(dot);

    QPointF p(0.f, 0.f);

    if (!mIsContentVisible)
    {
        QVector2D vec(from - scenePos());
        p = vec.normalized().toPointF() * (mSize.width() / 2.f);
    }else
    {

        // count intersection with content border
        QPolygonF polygon(boundingRect());
        QPointF p1 = polygon.last();
        QPointF p2, intersectPoint;
        QLineF line, pair(p, mapFromScene(from));
        bool haveItersect = false;

        for (int i = 0; i < polygon.size(); i++)
        {
            p2 = polygon.at(i);
            line = QLineF(p1, p2);
            QLineF::IntersectType intersectType = line.intersect(pair, &intersectPoint);
            if (intersectType == QLineF::BoundedIntersection)
            {
                haveItersect = true;
                break;
            }

            p1 = p2;
        }
        p = haveItersect ? intersectPoint : p;
    }

    return mapToScene(p);
}

float SCgNode::dotPos(const QPointF &point) const
{
    Q_UNUSED(point);
    return 0.f;
}

void SCgNode::paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget)
{
    /* need to rebuild that code to more flexible.
       Just for example make drawers class for different types.
     */

    QRectF boundRect = boundingRect();

    if (!mIsContentVisible)
    {
        painter->save();

        // The classic SCg look: no shadow/glow, clean outlines.  This also
        // avoids any half-painted trails while dragging vertices.
        SCgAlphabet::getInstance().paintNode(painter, mColor, boundRect, mConstType,
                                             mPermType, mStructType, true,
                                             mPermType == SCgAlphabet::Temporary);
        painter->restore();

        if (isContentData())
        {
            QBrush brush(QColor(128, 0, 255), Qt::SolidPattern);
            painter->setBrush(brush);

            painter->drawRect(boundRect.right() - 5, boundRect.bottom() - 5, 5, 5);
        }
    }else
    {
        QPen pen(mColor);
        pen.setWidthF(3.f);
        painter->setPen(pen);
        painter->drawRect(boundRect.adjusted(2, 2, -2, -2));
    }

    SCgObject::paint(painter, option, widget);

    // draw content corner
    if (mIsContentVisible)
    {
        QRectF rc = boundRect.adjusted(2, 2, -2, -2);
        QPolygonF polygon;
        polygon.append(rc.topLeft());
        polygon.append(QPointF(rc.left() + 10, rc.top()));
        polygon.append(QPointF(rc.left(), rc.top() + 10));

        QPainterPath path;
        path.addPolygon(polygon);
        path.closeSubpath();

        painter->fillPath(path, QBrush(mColor));

    }
}

void SCgNode::updateConnected()
{
    SCgObject::updateConnected();
    if (mBus && !mBus->isDead())
        mBus->positionChanged();
}

void SCgNode::setContent(const QString& mimeType, const QVariant& data,
                         const QString& fileName, SCgContent::ContType cType)
{
    SCgContent::setContent(mimeType, data, fileName, cType);
    updateContentViewer();
    emit(contentChanged());
}

void SCgNode::showContent()
{
    if (mIsContentVisible || !mContentViewer)
        return;

    prepareGeometryChange();

    mIsContentVisible = true;
    updateConnected();

    mContentViewer->show();
    update();
}

void SCgNode::hideContent()
{
    if (!mIsContentVisible || !mContentViewer)
        return;

    prepareGeometryChange();

    mIsContentVisible = false;
    updateConnected();

    mContentViewer->hide();
    update();
}

bool SCgNode::isContentVisible() const
{
    return mIsContentVisible;
}


void SCgNode::updateContentViewer()
{
    bool isCntVis = mIsContentVisible;

    if(isCntVis)
        hideContent();

    if (mContentViewer != 0)
    {
        delete mContentViewer;
        mContentViewer = 0;
    }

    if (contentType() != SCgContent::Empty)
    {
        // creating new viewer
        if (!mContentViewer && SCgContentFactory::supportedFormats().contains(contentFormat()))
            mContentViewer = SCgContentFactory::createViewer(contentFormat());

        if (mContentViewer)
        {
            mContentViewer->setData(contentData());
            mContentViewer->setParentItem(this);

            if (isCntVis)
                showContent();
        }
    }
    update();
}

bool SCgNode::isContentData() const
{
    return mContentViewer != 0;
}

SCgBus* SCgNode::bus() const
{
    return mBus;
}

void SCgNode::setBus(SCgBus *bus)
{
    mBus = bus;
}


void SCgNode::setIdtfValue(const QString &idtf)
{
    mIdtfValue = idtf;
    if (idtf != "")
    {
        if (!mTextItem)
        {
            mTextItem = new SCgNodeTextItem(idtf,this);

            QFont font("Times New Roman [Arial]", 10, 10, false);
            font.setBold(true);
            font.setItalic(true);

            mTextItem->setFont(font);
            mTextItem->setParentItem(this);
            mTextItem->setZValue(7);
            mTextItem->setDefaultTextColor(scg_cfg_get_value_color(scg_text_element_color_normal));
        }

        mTextItem->setPlainText(mIdtfValue);
    }
    else if (mTextItem)
    {
        delete mTextItem;
        mTextItem = 0;
    }

    positionChanged();
}

SCgNode::IdentifierPosition SCgNode::idtfPos() const
{
    if (!mTextItem)
        return DEFAULT_IDTF_POS;

    SCgNodeTextItem* pItem = static_cast<SCgNodeTextItem*>(mTextItem);
    Q_CHECK_PTR(pItem);

    if (pItem)
        return pItem->nodeTextPos();

    return DEFAULT_IDTF_POS;
}


void SCgNode::setIdtfPos(IdentifierPosition pos)
{
    if (!mTextItem)
        return;

    SCgNodeTextItem* pItem = static_cast<SCgNodeTextItem*>(mTextItem);
    Q_CHECK_PTR(pItem);

    if (pItem)
        pItem->setNodeTextPos(pos);
}
