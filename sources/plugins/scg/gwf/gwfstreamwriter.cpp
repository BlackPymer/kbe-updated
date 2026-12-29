/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "gwfstreamwriter.h"
#include "scgalphabet.h"
#include "scgnode.h"
#include "scgpair.h"
#include "scgcontour.h"
#include "scgbus.h"
#include "scgtextitem.h"

#include <QTextCodec>

GwfStreamWriter::GwfStreamWriter(): QXmlStreamWriter(),
                                    isWritingStarted(false)
{
}

GwfStreamWriter::GwfStreamWriter(QIODevice* device):QXmlStreamWriter(device),
                                                    isWritingStarted(false)
{
}

GwfStreamWriter::GwfStreamWriter(QByteArray* array):QXmlStreamWriter(array),
                                                    isWritingStarted(false)
{
}

GwfStreamWriter::~GwfStreamWriter()
{

}

namespace {

QString canonicalGwfType(const SCgObject *object)
{
    if (!object)
        return QString();

    const QString type = object->typeAlias();
    const QStringList parts = type.trimmed().split('/');
    const auto allowed = [](const QString &value, const QStringList &values) {
        return values.contains(value);
    };
    const QStringList constTypes = { "const", "var", "meta" };
    const QStringList posTypes = { "pos", "neg", "fuz" };
    const QStringList permTypes = { "perm", "temp", "any" };

    if (object->type() == SCgNode::Type)
    {
        QString constType = allowed(parts.value(1), constTypes)
                ? parts.at(1) : QStringLiteral("const");
        QString permanency = QStringLiteral("perm");
        QString structural = QStringLiteral("general");
        if (parts.size() >= 4)
        {
            permanency = allowed(parts.at(2), permTypes) ? parts.at(2) : QStringLiteral("-");
            structural = parts.at(3);
        }
        else if (parts.size() >= 3)
            structural = parts.at(2);

        const SCgAlphabet::SCgNodeStructType structCode =
                SCgAlphabet::getInstance().aliasToStructCode(structural);
        structural = structCode == SCgAlphabet::StructUnknown
                ? QStringLiteral("general")
                : SCgAlphabet::getInstance().aliasFromStructCode(structCode);
        if (structural == QLatin1String("not_define"))
            return QStringLiteral("node/-/-/not_define");
        return QStringLiteral("node/%1/%2/%3").arg(constType, permanency, structural);
    }

    if (object->type() == SCgPair::Type)
    {
        if (parts.size() == 2 &&
            (parts.at(1) == QLatin1String("orient") ||
             parts.at(1) == QLatin1String("noorient")))
            return QStringLiteral("pair/-/-/-/%1").arg(parts.at(1));

        if (parts.size() >= 5)
        {
            const QString constType = allowed(parts.at(1), constTypes)
                    ? parts.at(1) : QStringLiteral("-");
            const QString positivity = allowed(parts.at(2), posTypes)
                    ? parts.at(2) : QStringLiteral("-");
            const QString permanency = allowed(parts.at(3), permTypes)
                    ? parts.at(3) : QStringLiteral("perm");
            const QString orientation = parts.at(4) == QLatin1String("orient")
                    ? QStringLiteral("orient") : QStringLiteral("noorien");
            if (positivity == QLatin1String("-"))
                return QStringLiteral("pair/%1/-/%2/%3")
                        .arg(constType, permanency, orientation);
            return QStringLiteral("pair/%1/%2/%3/orient/membership")
                    .arg(constType, positivity, permanency);
        }

        if (parts.size() >= 3 && parts.first() == QLatin1String("pair"))
        {
            const QString constType = allowed(parts.at(1), constTypes)
                    ? parts.at(1) : QStringLiteral("-");
            const QString tail = parts.at(2);
            if (tail == QLatin1String("orient") || tail == QLatin1String("noorient"))
                return QStringLiteral("pair/%1/-/perm/%2")
                        .arg(constType,
                             tail == QLatin1String("orient")
                                     ? QStringLiteral("orient")
                                     : QStringLiteral("noorien"));
            return QStringLiteral("pair/%1/-/perm/orient").arg(constType);
        }

        return QStringLiteral("pair/const/pos/perm/orient/membership");
    }

    if (object->type() == SCgContour::Type)
    {
        const QString constType = allowed(parts.value(1), QStringList{ "const", "var" })
                ? parts.at(1) : QStringLiteral("const");
        const QString permanency = allowed(parts.value(2), permTypes)
                ? parts.at(2) : QStringLiteral("perm");
        return QStringLiteral("contour/%1/%2").arg(constType, permanency);
    }

    return type;
}

} // namespace

void GwfStreamWriter::setDevice(QIODevice* device)
{
    QXmlStreamWriter::setDevice(device);
}

void GwfStreamWriter::startWriting(const char* encoding)
{
    QTextCodec *codec = QTextCodec::codecForName(encoding);
    setCodec(codec);
    setAutoFormatting(true);
    writeStartDocument();
    writeStartElement("GWF");
    writeAttribute("version", "2.0");
    writeStartElement("staticSector");
    isWritingStarted = true;
}

void GwfStreamWriter::finishWriting()
{
    Q_ASSERT(isWritingStarted);

    writeEndElement(); /*staticSector*/
    writeEndElement(); /*GWF*/
    writeEndDocument();
}

void GwfStreamWriter::writeObject(SCgObject *object)
{
    Q_ASSERT(isWritingStarted);

    switch (object->type())
    {
    case SCgNode::Type:
        writeNode(object);
        break;
    case SCgPair::Type:
        writePair(object);
        break;
    case SCgBus::Type:
        writeBus(object);
        break;
    case SCgContour::Type:
        writeContour(object);
        break;
    }
}

void GwfStreamWriter::writeObjectAttributes(SCgObject *obj)
{
    // Unknown/legacy aliases are written back verbatim instead of silently
    // turning into an empty type attribute.
    writeAttribute("type", canonicalGwfType(obj));
    writeAttribute("idtf", obj->idtfValue());
    writeAttribute("shapeColor", QString::number(obj->color().value()));
    writeAttribute("id", QString::number( obj->id() ));
    writeAttribute("uid", obj->uid().toString(QUuid::WithoutBraces));
    writeAttribute("parent", QString::number( obj->parentId() ));
    writeText(obj);
}

void GwfStreamWriter::writeNode( SCgObject *obj)
{
    writeStartElement("node");
    writeObjectAttributes(obj);
    writePosition(obj, "x", "y");

    SCgNode *node = static_cast<SCgNode*>(obj);

    writeAttribute("haveBus", node->bus() ? "true" : "false");
    writeAttribute("idtf_pos", QString::number((int)node->idtfPos()));

    writeContent(node);

    writeEndElement();//node
}

void GwfStreamWriter::writeContent(SCgNode *node)
{
    writeStartElement("content");

    int cType = node->contentType();
    QString mimeType = node->contentMimeType();

    writeAttribute("type",QString::number(cType));
    writeAttribute("mime_type", node->contentMimeType());
    writeAttribute("content_visibility", node->isContentVisible() ? "true" : "false");
    writeAttribute("file_name", node->contentFileName());

    switch(cType)
    {
        case 1:
        case 2:
        case 3:
        {
            writeCDATA((node->contentData()).toString());
            break;
        }
        case 4:
        {
            QByteArray arr = node->contentData().toByteArray().toBase64();
            writeCDATA(arr);
            break;
        }
    }

    writeEndElement();//content
}

void GwfStreamWriter::writePair(SCgObject *obj)
{
    const QString gwfType = canonicalGwfType(obj);
    QString type = gwfType.mid(0,3);
    if(type=="arc")
        writeStartElement(type);
    else
        writeStartElement("pair");
    writeObjectAttributes(obj);
    SCgPair* pair = static_cast<SCgPair*>(obj);
    SCgObject* b = pair->beginObject();
    SCgObject* e = pair->endObject();
    writeAttribute("id_b", QString::number(b ? b->id() : 0));
    writeAttribute("id_e", QString::number(e ? e->id() : 0));

    if (b)
        writePosition(b,"b_x","b_y");
    if (e)
        writePosition(e,"e_x","e_y");

    writeAttribute("dotBBalance", QString::number(pair->beginDot()));
    writeAttribute("dotEBalance", QString::number(pair->endDot()));
    QVector<QPointF> points = pair->scenePoints();
    points.pop_back();
    points.pop_front();
    writePoints(points);
    writeEndElement();
}

void GwfStreamWriter::writeBus(SCgObject *obj)
{
    writeStartElement("bus");
    writeObjectAttributes(obj);
    SCgBus* bus = static_cast<SCgBus*>(obj);

    writeAttribute("owner", QString::number(bus->owner() ? bus->owner()->id() : 0));

    QVector<QPointF> points = bus->scenePoints();
    if (points.size() < 2)
    {
        writeAttribute("b_x", "0");
        writeAttribute("b_y", "0");
        writeAttribute("e_x", "0");
        writeAttribute("e_y", "0");
        writePoints(QVector<QPointF>());
        writeEndElement();//bus
        return;
    }
    writeAttribute("b_x", QString::number(points.first().x()));
    writeAttribute("b_y", QString::number(points.first().y()));
    writeAttribute("e_x", QString::number(points.last().x()));
    writeAttribute("e_y", QString::number(points.last().y()));

    // do not save begin and end points
    points.pop_back();
    points.pop_front();
    writePoints(points);

    writeEndElement();
}

void GwfStreamWriter::writeContour(SCgObject *obj)
{
    writeStartElement("contour");
    writeObjectAttributes(obj);
    SCgContour* contour = static_cast<SCgContour*>(obj);

    QVector<QPointF> points(contour->scenePoints());
    writePoints(points);

    writeEndElement();
}

void GwfStreamWriter::writePosition(SCgObject *obj,const QString& x, const QString& y)
{
    QPointF globPos = obj->scenePos();

    writeAttribute(x, QString::number(globPos.x()));
    writeAttribute(y, QString::number(globPos.y()));
}

void GwfStreamWriter::writePoints(const QVector<QPointF>& points)
{
    writeStartElement("points");

    foreach(const QPointF& point,points)
    {
        writeStartElement("point");
        writeAttribute("x", QString::number(point.x()));
        writeAttribute("y", QString::number(point.y()));
        writeEndElement();
    }
    writeEndElement();
}

void GwfStreamWriter::writeText(SCgObject *obj)
{
    if(obj->textItem())
    {
        writeAttribute("left", QString::number(obj->textItem()->boundingRect().left()));
        writeAttribute("top", QString::number(obj->textItem()->boundingRect().top()));
        writeAttribute("right", QString::number(obj->textItem()->boundingRect().right()));
        writeAttribute("bottom", QString::number(obj->textItem()->boundingRect().bottom()));

        writeAttribute("textColor", QString::number(obj->textItem()->defaultTextColor().value()));
        writeAttribute("text_angle", QString::number(obj->textItem()->rotation()));

        writeAttribute("text_font", obj->textItem()->font().family());
        writeAttribute("font_size", QString::number(obj->textItem()->font().pointSize()));
    }
}
