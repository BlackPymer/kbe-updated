/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "gwfobjectinforeader.h"

#include <memory>

#include "scgalphabet.h"
#include "scgobjectsinfo.h"
#include "scgnode.h"
#include "scgbus.h"
#include "scgcontour.h"
#include "scgpair.h"

GwfObjectInfoReader::GwfObjectInfoReader(bool isOwner) :
    mIsOwner(isOwner),
    mVersion(qMakePair(0, 0))
{
    createTypesMap();
}

GwfObjectInfoReader::GwfObjectInfoReader(const QDomDocument& document, bool isOwner):
                                                        mIsOwner(isOwner)
{
    createTypesMap();
    read(document);
}

GwfObjectInfoReader::~GwfObjectInfoReader()
{
    if (mIsOwner)
        del();
}

void GwfObjectInfoReader::del()
{
    TypeToObjectsMap::iterator it = mObjectsInfo.begin();
    ObjectInfoList::iterator itList;

    for(;it != mObjectsInfo.end(); ++it)
    {
        for(itList = it.value().begin(); itList != it.value().end(); ++itList)
            delete *itList;
        it.value().clear();
    }
    mObjectsInfo.clear();
}

void GwfObjectInfoReader::createTypesMap()
{
    // All GWF type strings are canonicalised in normalizeTypeAlias(); the
    // table is intentionally left empty so canonical KBE 0.7.x aliases,
    // legacy 0.3/0.4 spellings and old OSTIS arc names all go through the
    // same normalisation path.
}

QString GwfObjectInfoReader::normalizeTypeAlias(const QString &type, int objectType) const
{
    const QStringList parts = type.trimmed().split('/');
    const auto allowed = [](const QString &value, const QStringList &values) {
        return values.contains(value);
    };

    const QStringList constTypes = { "const", "var", "meta" };
    const QStringList posTypes = { "pos", "neg", "fuz" };
    const QStringList permTypes = { "perm", "temp", "any" };

    if (objectType == SCgNode::Type)
    {
        if (parts.size() < 2 || parts.first() != "node")
            return QStringLiteral("node/const/perm/general");

        QString constType = parts.value(1);
        if (!allowed(constType, constTypes))
            constType = "const";

        QString permanency = "perm";
        QString structural = "general";
        if (parts.size() >= 4)
        {
            permanency = allowed(parts.at(2), permTypes) ? parts.at(2) : "-";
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

    if (objectType == SCgPair::Type)
    {
        if (parts.isEmpty() || parts.first().isEmpty())
            return QStringLiteral("pair/const/pos/perm/orient/membership");

        if (parts.first() == QLatin1String("pair"))
        {
            if (parts.size() == 2 &&
                (parts.at(1) == QLatin1String("orient") ||
                 parts.at(1) == QLatin1String("noorient")))
            {
                return QStringLiteral("pair/-/-/-/%1").arg(parts.at(1));
            }

            if (parts.size() >= 5)
            {
                QString constType = allowed(parts.at(1), constTypes)
                        ? parts.at(1) : QStringLiteral("-");
                QString positivity = allowed(parts.at(2), posTypes)
                        ? parts.at(2) : QStringLiteral("-");
                QString permanency = allowed(parts.at(3), permTypes)
                        ? parts.at(3) : QStringLiteral("perm");
                QString orientation = parts.at(4) == QLatin1String("orient")
                        ? QStringLiteral("orient") : QStringLiteral("noorien");

                if (positivity == QLatin1String("-"))
                    return QStringLiteral("pair/%1/-/%2/%3")
                            .arg(constType, permanency, orientation);

                const QString accessory = parts.size() > 5 ? parts.at(5) : QString();
                if (accessory == QLatin1String("membership") ||
                    accessory == QLatin1String("accessory"))
                {
                    return QStringLiteral("pair/%1/%2/%3/orient/membership")
                            .arg(constType, positivity, permanency);
                }
                return QStringLiteral("pair/%1/%2/%3/%4")
                        .arg(constType, positivity, permanency, orientation);
            }

            // Legacy three-part spellings such as pair/const/orient and
            // pair/const/synonym.
            QString constType = allowed(parts.value(1), constTypes)
                    ? parts.at(1) : QStringLiteral("-");
            const QString tail = parts.value(2);
            if (tail == QLatin1String("orient") || tail == QLatin1String("noorient"))
                return QStringLiteral("pair/%1/-/perm/%2")
                        .arg(constType,
                             tail == QLatin1String("orient")
                                     ? QStringLiteral("orient")
                                     : QStringLiteral("noorien"));
            if (tail == QLatin1String("synonym"))
                return QStringLiteral("pair/%1/-/perm/noorien").arg(constType);
            return QStringLiteral("pair/%1/-/perm/orient").arg(constType);
        }

        if (parts.first() == QLatin1String("arc"))
        {
            QString constType = allowed(parts.value(1), constTypes)
                    ? parts.at(1) : QStringLiteral("-");
            QString positivity = allowed(parts.value(2), posTypes)
                    ? parts.at(2) : QStringLiteral("-");
            const QString permanency = type.contains(QLatin1String("temp"))
                    ? QStringLiteral("temp") : QStringLiteral("perm");
            if (positivity == QLatin1String("-"))
                return QStringLiteral("pair/%1/-/%2/orient").arg(constType, permanency);
            return QStringLiteral("pair/%1/%2/%3/orient/membership")
                    .arg(constType, positivity, permanency);
        }

        return QStringLiteral("pair/const/pos/perm/orient/membership");
    }

    if (objectType == SCgContour::Type)
    {
        QString constType = allowed(parts.value(1), QStringList{ "const", "var" })
                ? parts.at(1) : QStringLiteral("const");
        const QString permanency = allowed(parts.value(2), permTypes)
                ? parts.at(2) : QStringLiteral("perm");
        return QStringLiteral("contour/%1/%2").arg(constType, permanency);
    }

    return type;
}

bool GwfObjectInfoReader::read(const QDomDocument& document)
{
    if (mIsOwner)
        del();
    mLastError.clear();

    QDomElement root = document.documentElement();

    if (root.tagName() != "GWF")
    {
        mLastError = QString(QObject::tr("Given document has unsupported format %1").arg(root.tagName()));
        return false;
    }
    else
    {
        QStringList v_list = root.attribute("version").split(".");
        mVersion.first = v_list.first().toInt();
        mVersion.second = v_list.last().toInt();
        if (mVersion != qMakePair(1, 6) && mVersion != qMakePair(2, 0))
        {
            mLastError = QString(QObject::tr("Version %1 of GWF files not supported.\n"
                                        "Just 1.6 and 2.0 versions supported.")).arg(root.attribute("version"));
            return false;
        }
    }

    // get static sector
    QDomElement staticSector = root.firstChildElement("staticSector");

    // parse nodes
    QDomElement element = staticSector.firstChildElement("node");
    while (!element.isNull())
    {
        if (!parseNode(element))
            return false;

        element = element.nextSiblingElement("node");
    }

    // parse arcs
    element = staticSector.firstChildElement("arc");
    while (!element.isNull())
    {
        if (!parsePair(element))
            return false;

        element = element.nextSiblingElement("arc");
    }

    // parse pairs
    element = staticSector.firstChildElement("pair");
    while (!element.isNull())
    {
        if (!parsePair(element))
            return false;

        element = element.nextSiblingElement("pair");
    }

    // parse bus
    element = staticSector.firstChildElement("bus");
    while (!element.isNull())
    {
        if (!parseBus(element))
            return false;

        element = element.nextSiblingElement("bus");
    }

    // parse contour
    element = staticSector.firstChildElement("contour");
    while (!element.isNull())
    {
        if (!parseContour(element))
            return false;

        element = element.nextSiblingElement("contour");
    }
    return true;
}

bool GwfObjectInfoReader::parseObject(const QDomElement &element, SCgObjectInfo* info)
{
    if(info->objectType() == SCgPair::Type || info->objectType() == SCgNode::Type)
    {
        QString& type = info->typeAliasRef();
        if (getAttributeString(element, "type", type))
        {
            if (mGWFType2TypeAlias.contains(type))
                type = mGWFType2TypeAlias.value(type);
            else
                type = normalizeTypeAlias(type, info->objectType());

            if (type.isEmpty())
            {
                errorUnknownElementType(element.tagName(), type);
                return false;
            }
        }
        else
            type = normalizeTypeAlias(QString(), info->objectType());
    }

    if (!getAttributeString(element, "id", info->idRef()))
        return false;

    if (!getAttributeString(element, "parent", info->parentIdRef()))
        return false;

    if (!getAttributeString(element, "idtf", info->idtfValueRef()))
        return false;

    // "uid" is an optional extension added in KBE 2.0.  Old files simply get
    // a fresh UUID when loaded.
    if (element.hasAttribute("uid"))
        getAttributeString(element, "uid", info->uidRef());

    return true;
}

bool GwfObjectInfoReader::parseNode(const QDomElement &element)
{
    std::unique_ptr<SCgNodeInfo> nodeInfo(new SCgNodeInfo());

    if(!parseObject(element,nodeInfo.get()))
        return false;

    qreal& x = nodeInfo->posRef().rx();
    qreal& y = nodeInfo->posRef().ry();
    if (!getAttributeDouble(element, "x", x) || !getAttributeDouble(element, "y", y))
        return false;


    // get identifier position
    int& idtfPos = nodeInfo->idtfPosRef();
    if (!getAttributeInt(element, "idtf_pos", idtfPos))
        idtfPos = 0;

    // get content element
    QDomElement contEl = element.firstChildElement("content");
    if (contEl.isNull())
    {
        errorHaventContent(element.tagName());
        return false;
    }

    // get content type
    int& cType = nodeInfo->contentTypeRef();
    if (!getAttributeInt(contEl, "type", cType))
        return false;

    // get mime type
    if (!getAttributeString(contEl, "mime_type", nodeInfo->contentMimeTypeRef()))
        return false;

    // in old versions format, there wasn't content_visibility attribute, so we need to check if it exists
    if (contEl.hasAttribute("content_visibility") && !getAttributeBool(contEl, "content_visibility", nodeInfo->contentVisibleRef()))
        return false;

    // set content to nodeInfo
    if (cType > 0 && cType < 5)
    {
        if (cType == 1 || cType == 2 || cType == 3)
            nodeInfo->contentDataRef() = QVariant(
                        contEl.firstChild().isNull() ? QString()
                                                     : contEl.firstChild().nodeValue());
        else if (cType == 4)
        {
            // get file name
            getAttributeString(contEl, "file_name", nodeInfo->contentFilenameRef());
            QString cData = contEl.firstChild().isNull() ? QString()
                                                         : contEl.firstChild().nodeValue();
            QByteArray arr = QByteArray::fromBase64(cData.toLocal8Bit());
            nodeInfo->contentDataRef() = QVariant(arr);
        }else
        {
            mLastError = QObject::tr("Content type '%1' doesn't supported for now").arg(cType);
            return false;
        }
    }else if (cType != 0)
    {
        mLastError = QObject::tr("Unknown content type '%1'").arg(cType);
        return false;
    }

    mObjectsInfo[SCgNode::Type].append(nodeInfo.release());
    return true;
}

bool GwfObjectInfoReader::parsePair(const QDomElement &element)
{
    std::unique_ptr<SCgPairInfo> pairInfo(new SCgPairInfo());

    if(!parseObject(element,pairInfo.get()))
        return false;

    if (!getAttributeString(element, "id_b", pairInfo->beginObjectIdRef()) ||
        !getAttributeString(element, "id_e", pairInfo->endObjectIdRef()))
        return false;

    if (!getAttributeDouble(element, "dotBBalance", pairInfo->beginDotRef()) ||
        !getAttributeDouble(element, "dotEBalance", pairInfo->endDotRef()))
        return false;

    pairInfo->pointsRef().push_back(QPointF());
    if (!getElementPoints(element, pairInfo->pointsRef()))
        return false;
    pairInfo->pointsRef().push_back(QPointF());

    mObjectsInfo[SCgPair::Type].append(pairInfo.release());
    return true;
}

bool GwfObjectInfoReader::parseBus(const QDomElement &element)
{
    std::unique_ptr<SCgBusInfo> busInfo(new SCgBusInfo());

    if(!parseObject(element,busInfo.get()))
        return false;

    if (!getAttributeString(element, "owner", busInfo->ownerIdRef()))
        return false;

    double bx, by;
    if (!getAttributeDouble(element, "b_x", bx) || !getAttributeDouble(element, "b_y", by))
        return false;
    double ex, ey;
    if (!getAttributeDouble(element, "e_x", ex) || !getAttributeDouble(element, "e_y", ey))
        return false;

    busInfo->pointsRef().append(QPointF(bx, by));

    if (!getElementPoints(element, busInfo->pointsRef()))
        return false;

    busInfo->pointsRef().append(QPointF(ex, ey));

    mObjectsInfo[SCgBus::Type].append(busInfo.release());
    return true;
}

bool GwfObjectInfoReader::parseContour(const QDomElement &element)
{
    std::unique_ptr<SCgContourInfo> contourInfo(new SCgContourInfo());

    if(!parseObject(element,contourInfo.get()))
        return false;

    if (!getElementPoints(element, contourInfo->pointsRef()))
        return false;

    mObjectsInfo[SCgContour::Type].append(contourInfo.release());
    return true;
}

bool GwfObjectInfoReader::getAttributeString(const QDomElement &element, QString attribute, QString &result)
{
    if (element.hasAttribute(attribute))
    {
        result = element.attribute(attribute);
        return true;
    }

    errorHaventAttribute(element.tagName(), attribute);
    return false;
}

bool GwfObjectInfoReader::getAttributeBool(const QDomElement &element, QString attribute, bool &result)
{
    QString strResult;
    if (!getAttributeString(element, attribute, strResult))
        return false;
    else
        if (strResult == "false")
            result = false;
        else if (strResult == "true")
            result = true;
        else
        {
            errorBoolParse(element.tagName(), attribute);
            return false;
        }
    return true;
}

bool GwfObjectInfoReader::getAttributeDouble(const QDomElement &element, QString attribute, double &result)
{
    if (element.hasAttribute(attribute))
    {
        bool res;
        result = element.attribute(attribute).toDouble(&res);

        if (!res) return false;

        return true;
    }

    errorHaventAttribute(element.tagName(), attribute);
    return false;
}

bool GwfObjectInfoReader::getAttributeInt(const QDomElement &element, QString attribute, int &result)
{
    if (element.hasAttribute(attribute))
    {
        bool res;
        result = element.attribute(attribute).toInt(&res);

        if (!res) return false;

        return true;
    }
    errorHaventAttribute(element.tagName(), attribute);
    return false;
}

bool GwfObjectInfoReader::getElementPoints(const QDomElement &element, QVector<QPointF> &result)
{
    QDomElement points = element.firstChildElement("points");
    if (points.isNull())
    {
        mLastError = QObject::tr("There are no points data for element '%1'").arg(element.tagName());
        return false;
    }

    QDomElement point = points.firstChildElement("point");
    while (!point.isNull())
    {
        double x, y;
        if (!getAttributeDouble(point, "x", x) || !getAttributeDouble(point, "y", y))
            return false;
        result.push_back(QPointF(x, y));
        point = point.nextSiblingElement("point");
    }

    return true;
}

void GwfObjectInfoReader::errorHaventAttribute(QString element, QString attribute)
{
    mLastError = QObject::tr("'%1' element haven't '%2' attribute").arg(element).arg(attribute);
}

void GwfObjectInfoReader::errorFloatParse(QString element, QString attribute)
{
    mLastError = QObject::tr("invalid float value in attribute '%1' of element '%2'").arg(attribute).arg(element);
}

void GwfObjectInfoReader::errorBoolParse(QString element, QString attribute)
{
    mLastError = QObject::tr("invalid bollean value in attribute '%1' of element '%2'").arg(attribute).arg(element);
}

void GwfObjectInfoReader::errorHaventContent(QString element)
{
    mLastError = QObject::tr("node element '%1' haven't content tag").arg(element);
}

void GwfObjectInfoReader::errorUnknownElementType(QString element, QString type)
{
    mLastError = QObject::tr("type '%1' is unknown for element '%2'").arg(type).arg(element);
}
