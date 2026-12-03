/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "scgalphabet.h"
#include "scgpair.h"
#include "scgbus.h"
#include "scgcontour.h"

#include <math.h>
#include <QApplication>
#include <QPalette>

#define LINE_THIN_WIDTH 2.f
#define LINE_FAT_WIDTH 8.f
#define LINE_FATIN_WIDTH (LINE_FAT_WIDTH * 0.6f)
#define LINE_COM_ACCESS_MARK_WIDTH 4.f

#define LINE_MARK_NEG_LENGTH  4.f
#define LINE_MARK_FUZ_LENGTH  5.f

SCgAlphabet* SCgAlphabet::msInstance = 0;
QString SCgAlphabet::msEmptyTypeAlias = "-";

QVector<qreal> SCgAlphabet::msPermVarAccesDashPattern = QVector<qreal>();
QVector<qreal> SCgAlphabet::msPermVarNoAccesDashPattern = QVector<qreal>();
QVector<qreal> SCgAlphabet::msTempConstAccesDashPattern = QVector<qreal>();
QVector<qreal> SCgAlphabet::msTempVarAccesDashPattern = QVector<qreal>();
QVector<qreal> SCgAlphabet::msCommonAccessoryDashPattern = QVector<qreal>();


SCgAlphabet::SCgAlphabet(QObject *parent) :
    QObject(parent)
{

}

SCgAlphabet& SCgAlphabet::getInstance()
{
    if (!msInstance)
    {
        msInstance = new SCgAlphabet;
        msInstance->initialize();
    }

    return *msInstance;
}

void SCgAlphabet::initialize()
{
    mConstTypes["const"] = Const;
    mConstTypes["var"] = Var;
    mConstTypes["meta"] = Meta;

    mConstAliases[Const] = "const";
    mConstAliases[Var] = "var";
    mConstAliases[Meta] = "meta";

    mAlias2ConstType.push_back("const");
    mAlias2ConstType.push_back("var");
    mAlias2ConstType.push_back("meta");
    mAlias2ConstType.push_back("-");

    mPosTypes["pos"] = Positive;
    mPosTypes["neg"] = Negative;
    mPosTypes["fuz"] = Fuzzy;

    mPositivityAliases[Positive] = "pos";
    mPositivityAliases[Negative] = "neg";
    mPositivityAliases[Fuzzy] = "fuz";

    mPermTypes["perm"] = Permanent;
    mPermTypes["temp"] = Temporary;
    mPermTypes["any"] = PermAny;

    mPermanencyAliases[Permanent] = "perm";
    mPermanencyAliases[Temporary] = "temp";
    mPermanencyAliases[PermAny] = "any";

    mStructTypes["not_define"] = StructType_NotDefine;
    mStructTypes["general"] = StructType_General;
    mStructTypes["abstract"] = StructType_Abstract;
    mStructTypes["material"] = StructType_Material;
    mStructTypes["struct"] = StructType_Struct;
    mStructTypes["tuple"] = StructType_Tuple;
    mStructTypes["role"] = StructType_Role;
    mStructTypes["relation"] = StructType_Relation;
    mStructTypes["group"] = StructType_Group;
    mStructTypes["super_group"] = StructType_SuperGroup;
    mStructTypes["terminal"] = StructType_Terminal;


    mStructAliases[StructType_NotDefine] = "not_define";
    mStructAliases[StructType_General] = "general";
    mStructAliases[StructType_Abstract] = "abstract";
    mStructAliases[StructType_Material] = "material";
    mStructAliases[StructType_Struct] = "struct";
    mStructAliases[StructType_Tuple] = "tuple";
    mStructAliases[StructType_Role] = "role";
    mStructAliases[StructType_Relation] = "relation";
    mStructAliases[StructType_Group] = "group";
    mStructAliases[StructType_SuperGroup] = "super_group";
    mStructAliases[StructType_Terminal] = "terminal";

    // initiliaze patterns
    msPermVarAccesDashPattern << 16 / LINE_THIN_WIDTH
                              << 12 / LINE_THIN_WIDTH;

    msPermVarNoAccesDashPattern << 12 / LINE_FATIN_WIDTH
                                << 16 / LINE_FATIN_WIDTH;

    qreal temp_dash = 2 / LINE_THIN_WIDTH;
    msTempConstAccesDashPattern << temp_dash
                                << temp_dash
                                << temp_dash
                                << temp_dash;
    msTempVarAccesDashPattern << temp_dash
                              << temp_dash
                              << temp_dash
                              << temp_dash
                              << temp_dash
                              << temp_dash
                              << temp_dash
                              << 7 * temp_dash;

    msCommonAccessoryDashPattern << 4.f / LINE_COM_ACCESS_MARK_WIDTH << 10.f / LINE_COM_ACCESS_MARK_WIDTH;

    QSize size(24, 24);

    mObjectTypes["node/-/not_define"] = createNodeIcon(size, Const, StructType_NotDefine);

    mObjectTypes["node/const/general"] = createNodeIcon(size, Const, StructType_General);
    mObjectTypes["node/const/abstract"] = createNodeIcon(size, Const, StructType_Abstract);
    mObjectTypes["node/const/material"] = createNodeIcon(size, Const, StructType_Material);
    mObjectTypes["node/const/struct"] = createNodeIcon(size, Const, StructType_Struct);
    mObjectTypes["node/const/tuple"] = createNodeIcon(size, Const, StructType_Tuple);
    //mObjectTypes["node/const/asymmetry"] = createNodeIcon(size, Const, Tuple);
    mObjectTypes["node/const/role"] = createNodeIcon(size, Const, StructType_Role);
    mObjectTypes["node/const/relation"] = createNodeIcon(size, Const, StructType_Relation);
    mObjectTypes["node/const/group"] = createNodeIcon(size, Const, StructType_Group);

    //mObjectTypes["node/var/not_define"] = createNodeIcon(size, Var, NotDefine);
    mObjectTypes["node/var/general"] = createNodeIcon(size, Var, StructType_General);
    mObjectTypes["node/var/abstract"] = createNodeIcon(size, Var, StructType_Abstract);
    mObjectTypes["node/var/material"] = createNodeIcon(size, Var, StructType_Material);
    mObjectTypes["node/var/struct"] = createNodeIcon(size, Var, StructType_Struct);
    mObjectTypes["node/var/tuple"] = createNodeIcon(size, Var, StructType_Tuple);
    //mObjectTypes["node/var/asymmetry"] = createNodeIcon(size, Var, Tuple);
    mObjectTypes["node/var/role"] = createNodeIcon(size, Var, StructType_Role);
    mObjectTypes["node/var/relation"] = createNodeIcon(size, Var, StructType_Relation);
    mObjectTypes["node/var/group"] = createNodeIcon(size, Var, StructType_Group);


    QSize pairSize(24, 24);

    // scg core pairs
    mObjectTypes["pair/-/-/-/orient/accessory"] = createPairIcon(pairSize, "pair/-/-/-/orient/accessory");
    mObjectTypes["pair/-/-/-/noorient"] = createPairIcon(pairSize, "pair/-/-/-/noorient");
    mObjectTypes["pair/-/-/-/orient"] = createPairIcon(pairSize, "pair/-/-/-/orient");

    // scg extencion pairs
    mObjectTypes["pair/const/pos/perm/orient/accessory"] = createPairIcon(pairSize, "pair/const/pos/perm/orient/accessory");
    mObjectTypes["pair/const/neg/perm/orient/accessory"] = createPairIcon(pairSize, "pair/const/neg/perm/orient/accessory");
    mObjectTypes["pair/const/fuz/perm/orient/accessory"] = createPairIcon(pairSize, "pair/const/fuz/perm/orient/accessory");
    mObjectTypes["pair/const/pos/temp/orient/accessory"] = createPairIcon(pairSize, "pair/const/pos/temp/orient/accessory");
    mObjectTypes["pair/const/neg/temp/orient/accessory"] = createPairIcon(pairSize, "pair/const/neg/temp/orient/accessory");
    mObjectTypes["pair/const/fuz/temp/orient/accessory"] = createPairIcon(pairSize, "pair/const/fuz/temp/orient/accessory");
    mObjectTypes["pair/const/-/-/noorien"] = createPairIcon(pairSize, "pair/const/-/-/noorien");
    mObjectTypes["pair/const/-/-/orient"] = createPairIcon(pairSize, "pair/const/-/-/orient");

    mObjectTypes["pair/var/pos/perm/orient/accessory"] = createPairIcon(pairSize, "pair/var/pos/perm/orient/accessory");
    mObjectTypes["pair/var/neg/perm/orient/accessory"] = createPairIcon(pairSize, "pair/var/neg/perm/orient/accessory");
    mObjectTypes["pair/var/fuz/perm/orient/accessory"] = createPairIcon(pairSize, "pair/var/fuz/perm/orient/accessory");
    mObjectTypes["pair/var/pos/temp/orient/accessory"] = createPairIcon(pairSize, "pair/var/pos/temp/orient/accessory");
    mObjectTypes["pair/var/neg/temp/orient/accessory"] = createPairIcon(pairSize, "pair/var/neg/temp/orient/accessory");
    mObjectTypes["pair/var/fuz/temp/orient/accessory"] = createPairIcon(pairSize, "pair/var/fuz/temp/orient/accessory");
    mObjectTypes["pair/var/-/-/noorien"] = createPairIcon(pairSize, "pair/var/-/-/noorien");
    mObjectTypes["pair/var/-/-/orient"] = createPairIcon(pairSize, "pair/var/-/-/orient");

}

QIcon SCgAlphabet::createNodeIcon(const QSize &size, const SCgConstType &type_const,
                                   const SCgNodeStructType &type_struct)
{
    QIcon icon;
//    for (int mode = QIcon::Normal; mode <= QIcon::Selected; mode++)
 //       for (int state = QIcon::On; state <= QIcon::Off; state++)
        {
            QPixmap pixmap(size);
            QPainter painter;

            pixmap.fill(Qt::transparent);

            painter.begin(&pixmap);
            painter.setRenderHint(QPainter::Antialiasing, true);

            QColor color;

            painter.translate(size.width() / 2.f, size.height() / 2.f);
            painter.scale(0.8f, 0.8f);

            paintNode(&painter, QColor(0, 0, 0, 255),//(state == QIcon::On) ? 255 : 128),
                      QRectF(-size.width() / 2.f, - size.height() / 2.f, size.width(), size.height()),
                      type_const, type_struct, false);
            painter.end();

            for (int mode = QIcon::Normal; mode <= QIcon::Selected; mode++)
                for (int state = QIcon::On; state <= QIcon::Off; state++)
                    icon.addPixmap(pixmap, (QIcon::Mode)mode, (QIcon::State)state);

        }

    return icon;
}

QIcon SCgAlphabet::createPairIcon(const QSize &size, QString type)
{
    QIcon icon;

    SCgPair *pair = new SCgPair;
    pair->setTypeAlias(type);

    QVector<QPointF> points;
    points.push_back(QPointF(-size.width() / 2.f, 0.f));
    points.push_back(QPointF(size.width() / 2.f, 0.f));

    pair->setPoints(points);

    QPixmap pixmap(size);
    QPainter painter;

    pixmap.fill(Qt::transparent);

    painter.begin(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    pair->setColor(QColor(0, 0, 0, 255));//(state == QIcon::On) ? 255 : 128));

    painter.translate(size.width() / 2.f, size.height() / 2.f);
    painter.scale(0.9f, 0.9f);

    paintPair(&painter, pair);

    painter.end();

    for (int mode = QIcon::Normal; mode <= QIcon::Selected; mode++)
        for (int state = QIcon::On; state <= QIcon::Off; state++)
            icon.addPixmap(pixmap, (QIcon::Mode)mode, (QIcon::State)state);

    delete pair;

    return icon;
}

void SCgAlphabet::getNodeTypes(SCgConstType type, SCgAlphabet::SCgObjectTypesMap &res)
{
    getObjectTypes("node", type, res);
}

void SCgAlphabet::getPairTypes(SCgConstType type, SCgAlphabet::SCgObjectTypesMap &res)
{
    getObjectTypes("pair", type, res);
}

void SCgAlphabet::getObjectTypes(const QString &object_name, const SCgConstType const_type, SCgObjectTypesMap &res)
{
    SCgObjectTypesMap::iterator it;
    for (it = mObjectTypes.begin(); it != mObjectTypes.end(); ++it)
    {
        if (!it.key().startsWith(object_name)) continue;

        const QStringList sl = it.key().split('/');
        if (sl.size() > 1 && mAlias2ConstType.value(const_type) == sl.at(1))
            res[it.key()] = it.value();
    }
}

SCgAlphabet::SCgConstType SCgAlphabet::aliasToConstCode(const QString &alias) const
{
    if (!mConstTypes.contains(alias))
        return ConstUnknown;

    return mConstTypes[alias];
}

SCgAlphabet::SCgNodeStructType SCgAlphabet::aliasToStructCode(const QString &alias) const
{
    if (!mStructTypes.contains(alias))
        return StructUnknown;

    return mStructTypes[alias];
}

SCgAlphabet::SCgPosType SCgAlphabet::aliasToPositiveCode(const QString &alias) const
{
    if (!mPosTypes.contains(alias))
        return PosUnknown;

    return mPosTypes[alias];
}

SCgAlphabet::SCgPermType SCgAlphabet::aliasToPermanencyCode(const QString &alias) const
{
    if (!mPermTypes.contains(alias))
        return PermUnknown;

    return mPermTypes[alias];
}

QString SCgAlphabet::aliasFromConstCode(SCgAlphabet::SCgConstType code) const
{
    if (!mConstAliases.contains(code))
        return msEmptyTypeAlias;

    return mConstAliases[code];
}

QString SCgAlphabet::aliasFromStructCode(SCgAlphabet::SCgNodeStructType code) const
{
    if (!mStructAliases.contains(code))
        return msEmptyTypeAlias;

    return mStructAliases[code];
}

QString SCgAlphabet::aliasFromPositiveCode(SCgAlphabet::SCgPosType code) const
{
    if (!mPositivityAliases.contains(code))
        return msEmptyTypeAlias;

    return mPositivityAliases[code];
}

QString SCgAlphabet::aliasFromPermanencyCode(SCgAlphabet::SCgPermType code) const
{
    if (!mPermanencyAliases.contains(code))
        return msEmptyTypeAlias;

    return mPermanencyAliases[code];
}

void SCgAlphabet::paintNode(QPainter *painter, const QColor &color, const QRectF &boundRect,
                            const SCgConstType &type, const SCgNodeStructType &type_struct,
                            bool useThemeFill, bool temporary)
{

    // Use the theme's base color as the node fill.  In the light theme this is
    // white, in the dark theme it is a deep blue.  Small type-picker icons
    // always use the classic white fill.
    QColor brush_color = (useThemeFill && qApp)
            ? qApp->palette().color(QPalette::Base)
            : QColor(255, 255, 255);
    brush_color.setAlpha(224);

    // to draw not defined nodes we just need to scale them
    if (type_struct == StructType_NotDefine)
    {
        painter->scale(0.3f, 0.3f);
        brush_color = color;
        brush_color.setAlpha(224);
    }


    // Uniform line-art style: every node has the same optical weight.
    QPen pen(QBrush(color, Qt::SolidPattern), 1.7, temporary ? Qt::DashLine : Qt::SolidLine,
             Qt::RoundCap, Qt::RoundJoin);
    QBrush brush(brush_color, Qt::SolidPattern);
    painter->setPen(pen);
    painter->setBrush(brush);

    const QRectF bound = boundRect.adjusted(1.5, 1.5, -1.5, -1.5);
    QPainterPath outline;

    if (type_struct == StructType_NotDefine)
    {
        painter->drawEllipse(bound);
        return;
    }

    switch (type)
    {
    case Const:
        outline.addEllipse(bound);
        break;
    case Var:
    {
        const QRectF r = bound.adjusted(1.2, 1.2, -1.2, -1.2);
        outline.addRect(r);
        break;
    }
    case Meta:
    {
        const QPointF c = bound.center();
        const qreal d = qMin(bound.width(), bound.height()) / 2.0;
        outline.moveTo(c + QPointF(0, -d));
        outline.lineTo(c + QPointF(d, 0));
        outline.lineTo(c + QPointF(0, d));
        outline.lineTo(c + QPointF(-d, 0));
        outline.closeSubpath();
        break;
    }
    default:
        break;
    }

    if (outline.isEmpty())
        return;

    painter->drawPath(outline);
    painter->save();
    painter->setClipPath(outline, Qt::IntersectClip);

    QPen glyphPen = pen;
    glyphPen.setStyle(Qt::SolidLine);
    glyphPen.setWidthF(1.35);
    painter->setPen(glyphPen);
    painter->setBrush(Qt::NoBrush);
    paintStruct(painter, color, bound, type_struct);
    painter->restore();
}

void SCgAlphabet::paintStruct(QPainter *painter, const QColor &color,
                              const QRectF &boundRect, const SCgNodeStructType &type)
{
    QPen pen = QPen(QBrush(color, Qt::SolidPattern), 1.35, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter->setPen(pen);

    // structure types
    QPointF c, d;
    switch (type)
    {
    case StructType_Struct:
    {
        // Structure: the classic central dot.
        const qreal w = boundRect.width() / 10.f;
        const qreal h = boundRect.height() / 10.f;
        painter->setBrush(QBrush(color, Qt::SolidPattern));
        painter->drawEllipse(-w, -h, w * 2 - 1, h * 2 - 1);
        painter->setBrush(Qt::NoBrush);
        break;
    }

    case StructType_Abstract:
    {
        QPen p = painter->pen();
        p.setWidthF(0);
        painter->setPen(p);
        qreal x1, x2, top, bottom;
        top = boundRect.top();
        bottom = boundRect.bottom();
        x1 = boundRect.left();
        x2 = boundRect.right();

        for (qreal y = top; y < bottom; y += 3)
            painter->drawLine(QLineF(x1, y, x2, y));

        break;
    }

    case StructType_Material:
    {
        QPen p = painter->pen();
        p.setWidthF(0);
        painter->setPen(p);
        qreal y1, y2, left, right;
        left = boundRect.left();
        right = boundRect.right();


        qreal dist = right - left;

        y1 = boundRect.top();
        y2 = boundRect.bottom();

        for (qreal d = 0; d <= dist; d += 4.2)
        {
            painter->drawLine(QLineF(left + d, y1, left, y1 + d));
            painter->drawLine(QLineF(right - d, y2, right, y2 - d));
        }

        break;
    }

    case StructType_Tuple:
        c = boundRect.center();
        d = QPointF(boundRect.width() / 2.0, 0.f);
        painter->drawLine(c - d, c + d);
        break;

    case StructType_Role:
        c = boundRect.center();
        d = QPointF(boundRect.width() / 2.0, 0.f);
        painter->drawLine(c - d, c + d);
        d = QPointF(0.f, boundRect.height() / 2.0);
        painter->drawLine(c - d, c + d);
        break;

    case StructType_Relation:
        painter->drawLine(boundRect.topLeft(), boundRect.bottomRight());
        painter->drawLine(boundRect.topRight(), boundRect.bottomLeft());
        break;

    case StructType_Group:
    {
        // Class/group: a full-bleed 3x3 grid, clipped by the circle.  It
        // touches the outline like the original OSTIS node glyph.
        const QRectF r = boundRect;
        const qreal x1 = r.left() + r.width() / 3.0;
        const qreal x2 = r.left() + r.width() * 2.0 / 3.0;
        const qreal y1 = r.top() + r.height() / 3.0;
        const qreal y2 = r.top() + r.height() * 2.0 / 3.0;
        painter->drawLine(QPointF(x1, r.top()), QPointF(x1, r.bottom()));
        painter->drawLine(QPointF(x2, r.top()), QPointF(x2, r.bottom()));
        painter->drawLine(QPointF(r.left(), y1), QPointF(r.right(), y1));
        painter->drawLine(QPointF(r.left(), y2), QPointF(r.right(), y2));
        break;
    }

    case StructType_SuperGroup:
    {
        const qreal w = boundRect.width();
        const qreal h = boundRect.height();
        const QRectF r = boundRect;
        const qreal x1 = r.left() + r.width() / 3.0;
        const qreal x2 = r.left() + r.width() * 2.0 / 3.0;
        const qreal y1 = r.top() + r.height() / 3.0;
        const qreal y2 = r.top() + r.height() * 2.0 / 3.0;
        painter->drawLine(QPointF(x1, r.top()), QPointF(x1, r.bottom()));
        painter->drawLine(QPointF(x2, r.top()), QPointF(x2, r.bottom()));
        painter->drawLine(QPointF(r.left(), y1), QPointF(r.right(), y1));
        painter->drawLine(QPointF(r.left(), y2), QPointF(r.right(), y2));
        const qreal rr = qMin(w, h) * 0.43;
        painter->drawEllipse(boundRect.center(), rr, rr);
        break;
    }

    case StructType_Terminal:
        // A short "connector" mark, distinct from group/relation.
        painter->drawLine(boundRect.left() + boundRect.width() * 0.18,
                          boundRect.center().y(),
                          boundRect.right() - boundRect.width() * 0.18,
                          boundRect.center().y());
        painter->drawLine(boundRect.center().x(), boundRect.center().y(),
                          boundRect.center().x(), boundRect.bottom() - boundRect.height() * 0.18);
        break;

    default:
        break;
    }
}

void SCgAlphabet::paintPair(QPainter *painter, SCgPair *pair)
{
    if (!pair)
        return;

    QVector<QPointF> points = pair->points();
    if (points.size() < 2)
        return;

    static float arrowLength = 10.f;
    static float arrowWidth = LINE_FAT_WIDTH;

    if (pair->isOrient())
    {

        static const QPointF arrowPoints[3] = {QPointF(-arrowWidth / 2.f, 0.f),
                                               QPointF(arrowWidth / 2.f, 0.f),
                                               QPointF(0.f, arrowLength)};

        // draw arrow for orient pairs
        QLineF line(points[points.size() - 2], points.last());
        double angle = ::atan2(line.dx(), line.dy());

        painter->save();
        painter->translate(line.p2());
        painter->rotate(-angle * 180.f / M_PI);
        painter->translate(0.f, -arrowLength);

        painter->setBrush(QBrush(pair->color(), Qt::SolidPattern));
        painter->setPen(Qt::NoPen);
        painter->drawConvexPolygon(arrowPoints, 3);

        painter->restore();

        // correct last point
        points.last() -= QPointF((arrowLength) * ::sin(angle), (arrowLength) * ::cos(angle));
    }

    // get type data
    SCgPosType posType = pair->posType();
    SCgConstType constType = pair->constType();
    SCgPermType permType = pair->permType();

    painter->setBrush(Qt::NoBrush);

    QPen pen(pair->color());
    pen.setCapStyle(Qt::FlatCap);
    pen.setJoinStyle(Qt::RoundJoin);

    // draw all cases
    if (pair->isAccessory())
    {       
        pen.setWidthF(LINE_THIN_WIDTH);
        QPen markPen = pen;

        if (constType == ConstUnknown && posType == PosUnknown)
        {
            painter->setPen(pen);
            painter->drawPolyline(&(points[0]), points.size());

            markPen.setWidthF(LINE_COM_ACCESS_MARK_WIDTH);
            markPen.setDashPattern(msCommonAccessoryDashPattern);

            painter->setPen(markPen);
            painter->drawPolyline(&(points[0]), points.size());
        }else
        {

            if (permType == Permanent && constType == Var)
                pen.setDashPattern(msPermVarAccesDashPattern);

            if (permType == Temporary)
            {
                if (constType == Const)
                    pen.setDashPattern(msTempConstAccesDashPattern);
                else
                    pen.setDashPattern(msTempVarAccesDashPattern);
            }

            painter->setPen(pen);
            painter->drawPolyline(&(points[0]), points.size());

            // draw negative lines
            if (posType == Negative)
            {
                painter->setPen(markPen);

                QPainterPath path = pair->shapeNormal();
                float length = path.length() - arrowLength - 3;
                int i = 0;

                qreal mult = 28.f;
                qreal offset = 22.f;
                qreal l = offset;

                while (l < length)
                {
                    qreal perc = path.percentAtLength(l);

                    painter->save();
                    painter->translate(path.pointAtPercent(perc));
                    painter->rotate(-path.angleAtPercent(perc));
                    painter->drawLine(0.f, -LINE_MARK_NEG_LENGTH, 0.f, LINE_MARK_NEG_LENGTH);
                    painter->restore();

                    l = (++i) * mult + offset;
                }

            }else   // draw fuzzy lines
                if (posType == Fuzzy)
                {
                    painter->setPen(markPen);

                    QPainterPath path = pair->shapeNormal();
                    float length = path.length() - arrowLength - 3;
                    int i = 0;

                    qreal mult = 28.f;
                    qreal offset = 22.f;
                    qreal l = offset;

                    while (l < length)
                    {
                        qreal perc = path.percentAtLength(l);

                        painter->save();
                        painter->translate(path.pointAtPercent(perc));
                        painter->rotate(-path.angleAtPercent(perc));

                        if (i % 2 == 0)
                            painter->drawLine(0.f, -LINE_MARK_FUZ_LENGTH, 0.f, 0.f);
                        else
                            painter->drawLine(0.f, LINE_MARK_FUZ_LENGTH, 0.f, 0.f);
                        painter->restore();

                        l = (++i) * mult + offset;
                    }
                }
        }
    }else // draw binary pairs
    {
        pen.setWidthF(LINE_FAT_WIDTH);
        painter->setPen(pen);
        painter->drawPolyline(&(points[0]), points.size());

        if (constType == Var)
        {
            pen.setWidthF(LINE_FATIN_WIDTH);
            pen.setDashPattern(msPermVarNoAccesDashPattern);
            pen.setDashOffset(20);
            pen.setColor(QColor(255, 255, 255));
            painter->setPen(pen);
            painter->drawPolyline(&(points[0]), points.size());
        }else
        {
            pen.setWidthF(LINE_FATIN_WIDTH);
            pen.setColor(Qt::white);
            painter->setPen(pen);
            painter->drawPolyline(&(points[0]), points.size());

            if (constType == ConstUnknown)
            {
                pen.setWidthF(LINE_THIN_WIDTH);
                pen.setDashPattern(msPermVarAccesDashPattern);
                pen.setColor(pair->color());

                painter->setPen(pen);
                painter->drawPolyline(&(points[0]), points.size());
            }
        }
    }
}

void SCgAlphabet::paintBus(QPainter *painter, SCgBus *bus)
{
    const SCgBus::PointFVector points = bus->points();
    if (points.size() < 2)
        return;

    QPen pen(bus->color());
    pen.setWidthF(bus->getWidth());
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);

    painter->setPen(pen);
    painter->drawPolyline(points.constData(), points.size());
}

void SCgAlphabet::paintContour(QPainter *painter, SCgContour *contour)
{
    QPen pen(contour->color());
    pen.setWidthF(LINE_THIN_WIDTH);

    if (contour->constType() == SCgAlphabet::Var)
        pen.setDashPattern(msPermVarAccesDashPattern);

    QColor back = contour->colorBack();
    // Contours used a translucent fill by default; users perceived it as a
    // blur over the graph.  Keep the fill solid.  Legacy light fills follow
    // the current theme with a subtle accent tint so they stay visible on
    // both light and dark canvases; explicit custom fills are preserved.
    const QPalette pal = qApp->palette();
    const bool darkTheme = pal.color(QPalette::Window).lightness() < 128;
    const bool legacyFill = !back.isValid()
            || back.rgb() == QColor(250, 250, 250).rgb()
            || back.rgb() == QColor(238, 242, 248).rgb();
    if (legacyFill || (darkTheme && back.lightness() > 160))
    {
        const QColor base = pal.color(QPalette::Base);
        const QColor accent = pal.color(QPalette::Highlight);
        const auto mix = [](int a, int b) { return (a * 86 + b * 14) / 100; };
        back = QColor(mix(base.red(), accent.red()),
                      mix(base.green(), accent.green()),
                      mix(base.blue(), accent.blue()),
                      255);
    }
    back.setAlpha(255);
    QBrush brush(back, Qt::SolidPattern);

    painter->setPen(pen);
    painter->setBrush(brush);

    painter->drawPath(contour->shapeNormal());
}
