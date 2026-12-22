/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "scsconverter.h"

#include "scgscene.h"
#include "scgnode.h"
#include "scgpair.h"
#include "scgbus.h"
#include "scgcontour.h"
#include "scgobject.h"
#include "scgcontent.h"

#include <QColor>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QUrl>
#include <QGraphicsItem>
#include <QRegExp>
#include <QSet>
#include <QStringList>
#include <QUuid>
#include <QtMath>
#include <functional>

using Scs::ContourSpec;
using Scs::Document;
using Scs::NodeSpec;
using Scs::PairSpec;

namespace {

struct Element
{
    enum Kind { Node, Pair } kind;
    QString key;
    QString idtf;

    Element() : kind(Node) {}
    Element(Kind k, const QString &key, const QString &idtf = QString())
        : kind(k), key(key), idtf(idtf) {}
};

struct PairOp
{
    QString op;
    QString typeAlias;
    bool variable;
};

const char *const kDefaultPairType = "pair/const/pos/perm/orient/membership";
const char *const kDefaultNodeType = "node/const/perm/general";

QString stripComments(const QString &text)
{
    QString out;
    out.reserve(text.size());

    bool inString = false;
    bool inSquare = false;
    bool inLineComment = false;
    bool inBlockComment = false;

    for (int i = 0; i < text.size(); ++i)
    {
        const QChar c = text.at(i);
        const QChar next = (i + 1 < text.size()) ? text.at(i + 1) : QChar();

        if (inLineComment)
        {
            if (c == QLatin1Char('\n'))
            {
                inLineComment = false;
                out.append(c);
            }
            continue;
        }
        if (inBlockComment)
        {
            if (c == QLatin1Char('*') && next == QLatin1Char('/'))
            {
                inBlockComment = false;
                ++i;
            }
            continue;
        }

        if (inString)
        {
            out.append(c);
            if (c == QLatin1Char('"') && (i == 0 || text.at(i - 1) != QLatin1Char('\\')))
                inString = false;
            continue;
        }

        if (c == QLatin1Char('"'))
        {
            inString = true;
            out.append(c);
            continue;
        }
        if (c == QLatin1Char('['))
            inSquare = true;
        else if (c == QLatin1Char(']') && inSquare)
            inSquare = false;

        if (!inSquare && c == QLatin1Char('/') && next == QLatin1Char('/'))
        {
            inLineComment = true;
            ++i;
            continue;
        }
        if (!inSquare && c == QLatin1Char('/') && next == QLatin1Char('*'))
        {
            inBlockComment = true;
            ++i;
            continue;
        }

        out.append(c);
    }
    return out;
}

bool isTopLevel(const QString &text, int pos, int &square, int &round,
                int &brace, bool &inString)
{
    square = round = brace = 0;
    inString = false;
    for (int i = 0; i < pos && i < text.size(); ++i)
    {
        const QChar c = text.at(i);
        if (inString)
        {
            if (c == QLatin1Char('"') && (i == 0 || text.at(i - 1) != QLatin1Char('\\')))
                inString = false;
            continue;
        }
        if (c == QLatin1Char('"'))
        {
            inString = true;
            continue;
        }
        if (c == QLatin1Char('[')) ++square;
        else if (c == QLatin1Char(']') && square > 0) --square;
        else if (c == QLatin1Char('(')) ++round;
        else if (c == QLatin1Char(')') && round > 0) --round;
        else if (c == QLatin1Char('{')) ++brace;
        else if (c == QLatin1Char('}') && brace > 0) --brace;
    }
    return square == 0 && round == 0 && brace == 0 && !inString;
}

QVector<QString> splitTopLevel(const QString &text, const QChar &separator,
                               bool keepEmpty = false)
{
    QVector<QString> result;
    QString current;
    int square = 0, round = 0, brace = 0;
    bool inString = false;

    for (int i = 0; i < text.size(); ++i)
    {
        const QChar c = text.at(i);
        if (inString)
        {
            current.append(c);
            if (c == QLatin1Char('"') && (i == 0 || text.at(i - 1) != QLatin1Char('\\')))
                inString = false;
            continue;
        }
        if (c == QLatin1Char('"'))
        {
            inString = true;
            current.append(c);
            continue;
        }
        if (c == QLatin1Char('[')) ++square;
        else if (c == QLatin1Char(']') && square > 0) --square;
        else if (c == QLatin1Char('(')) ++round;
        else if (c == QLatin1Char(')') && round > 0) --round;
        else if (c == QLatin1Char('{')) ++brace;
        else if (c == QLatin1Char('}') && brace > 0) --brace;

        if (c == separator && square == 0 && round == 0 && brace == 0)
        {
            if (keepEmpty || !current.trimmed().isEmpty())
                result.append(current);
            current.clear();
        }
        else
            current.append(c);
    }
    if (keepEmpty || !current.trimmed().isEmpty())
        result.append(current);
    return result;
}

QVector<QString> splitSentences(const QString &text)
{
    QVector<QString> result;
    QString current;
    int square = 0, round = 0, brace = 0;
    bool inString = false;

    for (int i = 0; i < text.size(); ++i)
    {
        const QChar c = text.at(i);
        const QChar next = (i + 1 < text.size()) ? text.at(i + 1) : QChar();
        if (inString)
        {
            current.append(c);
            if (c == QLatin1Char('"') && (i == 0 || text.at(i - 1) != QLatin1Char('\\')))
                inString = false;
            continue;
        }
        if (c == QLatin1Char('"'))
        {
            inString = true;
            current.append(c);
            continue;
        }
        if (c == QLatin1Char('[')) ++square;
        else if (c == QLatin1Char(']') && square > 0) --square;
        else if (c == QLatin1Char('(')) ++round;
        else if (c == QLatin1Char(')') && round > 0) --round;
        else if (c == QLatin1Char('{')) ++brace;
        else if (c == QLatin1Char('}') && brace > 0) --brace;

        if (c == QLatin1Char(';') && next == QLatin1Char(';') &&
            square == 0 && round == 0 && brace == 0)
        {
            if (!current.trimmed().isEmpty())
                result.append(current.trimmed());
            current.clear();
            ++i;
        }
        else
            current.append(c);
    }
    if (!current.trimmed().isEmpty())
        result.append(current.trimmed());
    return result;
}

QString prettyToken(const QString &token)
{
    return token.trimmed();
}

QString normalizeIdtf(QString text)
{
    text = text.trimmed();
    if (text.startsWith(QLatin1Char('.')))
    {
        while (text.startsWith(QLatin1Char('.')))
            text.remove(0, 1);
    }
    return text.trimmed();
}

QString nodeKeyForIdtf(const QString &idtf)
{
    return QStringLiteral("n:") + idtf;
}

QString canonicalNodeTypeAlias(const QString &constancy,
                              const QString &permanency,
                              const QString &structural)
{
    if (structural == QLatin1String("not_define"))
        return QStringLiteral("node/-/-/not_define");
    return QStringLiteral("node/%1/%2/%3").arg(constancy, permanency, structural);
}

QString structuralKindFromToken(const QString &token)
{
    static const QHash<QString, QString> map = {
        {"general", "general"},
        {"class", "group"},
        {"superclass", "super_group"},
        {"role_relation", "role"},
        {"norole_relation", "relation"},
        {"non_role_relation", "relation"},
        {"struct", "struct"},
        {"structure", "struct"},
        {"tuple", "tuple"},
        {"terminal", "terminal"},
        {"material", "terminal"},
        {"abstract", "general"},
        {"not_define", "not_define"},
        {"not_relation", "relation"},
        {"not_binary_tuple", "tuple"},
        {"super_group", "super_group"},
        {"group", "group"},
        {"role", "role"},
        {"relation", "relation"}
    };
    return map.value(token);
}

QString tokenForStructuralKind(const QString &kind)
{
    static const QHash<QString, QString> map = {
        {"general", "general"},
        {"group", "class"},
        {"super_group", "superclass"},
        {"relation", "norole_relation"},
        {"role", "role_relation"},
        {"struct", "struct"},
        {"tuple", "tuple"},
        {"terminal", "terminal"},
        {"not_define", "not_define"}
    };
    return map.value(kind);
}

QString keynodeType(const QString &idtf)
{
    static const QHash<QString, QString> base = {
        {"sc_node", "node/const/perm/general"},
        {"sc_node_class", "node/const/perm/group"},
        {"sc_node_material", "node/const/perm/terminal"},
        {"sc_node_terminal", "node/const/perm/terminal"},
        {"sc_node_struct", "node/const/perm/struct"},
        {"sc_node_structure", "node/const/perm/struct"},
        {"sc_node_tuple", "node/const/perm/tuple"},
        {"sc_node_role_relation", "node/const/perm/role"},
        {"sc_node_norole_relation", "node/const/perm/relation"},
        {"sc_node_non_role_relation", "node/const/perm/relation"},
        {"sc_node_not_relation", "node/const/perm/relation"},
        {"sc_node_not_binary_tuple", "node/const/perm/tuple"},
        {"sc_node_superclass", "node/const/perm/super_group"},
        {"sc_node_super_group", "node/const/perm/super_group"},
        {"sc_node_abstract", "node/const/perm/general"},
        {"sc_node_not_define", "node/-/-/not_define"},
        {"sc_link", "node/const/perm/general"}
    };
    if (base.contains(idtf))
        return base.value(idtf);

    QString rest = idtf;
    QString constancy = QStringLiteral("const");
    QString permanency = QStringLiteral("perm");
    bool matched = false;
    if (rest.startsWith(QLatin1String("sc_node_meta_temp_")))
    {
        constancy = QStringLiteral("meta");
        permanency = QStringLiteral("temp");
        rest = rest.mid(int(QString("sc_node_meta_temp_").size()));
        matched = true;
    }
    else if (rest.startsWith(QLatin1String("sc_node_var_temp_")))
    {
        constancy = QStringLiteral("var");
        permanency = QStringLiteral("temp");
        rest = rest.mid(int(QString("sc_node_var_temp_").size()));
        matched = true;
    }
    else if (rest.startsWith(QLatin1String("sc_node_meta_")))
    {
        constancy = QStringLiteral("meta");
        permanency = QStringLiteral("perm");
        rest = rest.mid(int(QString("sc_node_meta_").size()));
        matched = true;
    }
    else if (rest.startsWith(QLatin1String("sc_node_var_")))
    {
        constancy = QStringLiteral("var");
        permanency = QStringLiteral("perm");
        rest = rest.mid(int(QString("sc_node_var_").size()));
        matched = true;
    }
    else if (rest.startsWith(QLatin1String("sc_node_temp_")))
    {
        constancy = QStringLiteral("const");
        permanency = QStringLiteral("temp");
        rest = rest.mid(int(QString("sc_node_temp_").size()));
        matched = true;
    }

    if (!matched)
        return QString();

    const QString kind = structuralKindFromToken(rest);
    if (kind.isEmpty())
        return QString();
    return canonicalNodeTypeAlias(constancy, permanency, kind);
}

QStringList nodeTypeParts(const QString &alias)
{
    return alias.split(QLatin1Char('/'));
}

int nodeTypeKindIndex(const QStringList &parts)
{
    if (parts.size() < 3 || parts.at(0) != QLatin1String("node"))
        return -1;
    int index = 2;
    if (parts.size() > 3 &&
        (parts.at(2) == QLatin1String("perm") ||
         parts.at(2) == QLatin1String("temp") ||
         parts.at(2) == QLatin1String("any")))
        index = 3;
    return index < parts.size() ? index : -1;
}

QString nodeTypeKind(const QString &alias)
{
    const QStringList parts = nodeTypeParts(alias);
    const int index = nodeTypeKindIndex(parts);
    return index >= 0 ? parts.at(index) : QString();
}

bool equivalentNodeType(const QString &left, const QString &right)
{
    if (left == right)
        return true;
    const QStringList a = nodeTypeParts(left);
    const QStringList b = nodeTypeParts(right);
    if (a.size() < 3 || b.size() < 3)
        return false;
    if (a.at(0) != b.at(0) || a.at(1) != b.at(1))
        return false;
    return nodeTypeKind(left) == nodeTypeKind(right);
}

QString typeToKeynode(const QString &alias)
{
    const QStringList parts = nodeTypeParts(alias);
    if (parts.size() < 3 || parts.at(0) != QLatin1String("node"))
        return QString();

    QString constancy = parts.at(1);
    QString permanency = QStringLiteral("perm");
    QString structural = parts.at(2);
    if (parts.size() >= 4 &&
        (parts.at(2) == QLatin1String("perm") ||
         parts.at(2) == QLatin1String("temp") ||
         parts.at(2) == QLatin1String("any")))
    {
        permanency = parts.at(2);
        structural = parts.at(3);
    }
    else if (parts.size() >= 3)
    {
        // Legacy three-part aliases such as node/const/group are treated as
        // the equivalent canonical four-part alias.
        permanency = QStringLiteral("perm");
        structural = parts.at(2);
    }

    if (structural == QLatin1String("not_define"))
        return QStringLiteral("sc_node_not_define");

    const QString token = tokenForStructuralKind(structural);
    if (token.isEmpty())
        return QString();

    if (constancy == QLatin1String("const") && permanency == QLatin1String("perm"))
        return structural == QLatin1String("general")
                ? QStringLiteral("sc_node") : QStringLiteral("sc_node_%1").arg(token);

    QString prefix;
    if (constancy == QLatin1String("var"))
        prefix = permanency == QLatin1String("temp")
                ? QStringLiteral("sc_node_var_temp_") : QStringLiteral("sc_node_var_");
    else if (constancy == QLatin1String("meta"))
        prefix = permanency == QLatin1String("temp")
                ? QStringLiteral("sc_node_meta_temp_") : QStringLiteral("sc_node_meta_");
    else
        prefix = permanency == QLatin1String("temp")
                ? QStringLiteral("sc_node_temp_") : QStringLiteral("sc_node_");
    return prefix + token;
}

QString pairTypeFromLevel1(const QString &predicate)
{
    const QString p = predicate.section(QLatin1Char('#'), 0, 0).trimmed();
    if (p == QLatin1String("sc_edge_main") || p == QLatin1String("sc_arc_main"))
        return QString::fromLatin1(kDefaultPairType);
    if (p == QLatin1String("sc_edge_dcommon") || p == QLatin1String("sc_arc_common"))
        return QStringLiteral("pair/const/-/perm/orient");
    if (p == QLatin1String("sc_edge_ucommon") || p == QLatin1String("sc_edge"))
        return QStringLiteral("pair/const/-/perm/noorien");
    return QString::fromLatin1(kDefaultPairType);
}

QString pairTypeForOp(const QString &op, bool variable)
{
    QString base = op;
    if (base.startsWith(QLatin1Char('_')))
        base.remove(0, 1);
    if (base.endsWith(QLatin1Char('_')))
        base.chop(1);

    const QString prefix = variable ? QStringLiteral("pair/var/") : QStringLiteral("pair/const/");
    if (base == QLatin1String("<>") || base == QLatin1String("<=>"))
        return prefix + QStringLiteral("-/perm/noorien");
    // `=>`/`<=` is a common arc, while `->`/`<-` is a membership arc.
    if (base == QLatin1String("=>") || base == QLatin1String("<="))
        return prefix + QStringLiteral("-/perm/orient");
    if (base == QLatin1String("->") || base == QLatin1String("<-"))
        return prefix + QStringLiteral("pos/perm/orient/membership");
    if (base == QLatin1String("-|>") || base == QLatin1String("<|-"))
        return prefix + QStringLiteral("neg/perm/orient/membership");
    if (base == QLatin1String("/>") || base == QLatin1String("</") ||
        base == QLatin1String("-/>") || base == QLatin1String("</-"))
        return prefix + QStringLiteral("fuz/perm/orient/membership");
    if (base == QLatin1String("..>") || base == QLatin1String("<..") ||
        base == QLatin1String("~>") || base == QLatin1String("<~") ||
        base == QLatin1String("%>") || base == QLatin1String("<%"))
        return prefix + QStringLiteral("pos/temp/orient/membership");
    if (base == QLatin1String("..|>") || base == QLatin1String("<|..") ||
        base == QLatin1String("~|>") || base == QLatin1String("<|~") ||
        base == QLatin1String("%|>") || base == QLatin1String("<|%"))
        return prefix + QStringLiteral("neg/temp/orient/membership");
    if (base == QLatin1String("../>") || base == QLatin1String("</.."))
        return prefix + QStringLiteral("fuz/temp/orient/membership");
    return prefix + QStringLiteral("pos/perm/orient/membership");
}

PairOp pairOpForType(const QString &typeAlias)
{
    const QStringList parts = typeAlias.split(QLatin1Char('/'));
    const bool variable = parts.size() > 1 && parts.at(1) == QLatin1String("var");
    const QString pos = parts.size() > 2 ? parts.at(2) : QString();
    const QString perm = parts.size() > 3 ? parts.at(3) : QString();
    const QString orient = parts.size() > 4 ? parts.at(4) : QString();

    PairOp result;
    result.variable = variable;
    result.op = QStringLiteral("=>");

    if (orient == QLatin1String("noorien"))
        result.op = QStringLiteral("<=>");
    else if (pos == QLatin1String("pos") && perm == QLatin1String("perm"))
        result.op = QStringLiteral("->");
    else if (pos == QLatin1String("neg") && perm == QLatin1String("perm"))
        result.op = QStringLiteral("-|>");
    else if (pos == QLatin1String("fuz") && perm == QLatin1String("perm"))
        result.op = QStringLiteral("/>");
    else if (pos == QLatin1String("pos") && perm == QLatin1String("temp"))
        result.op = QStringLiteral("..>");
    else if (pos == QLatin1String("neg") && perm == QLatin1String("temp"))
        result.op = QStringLiteral("..|>");
    else if (pos == QLatin1String("fuz") && perm == QLatin1String("temp"))
        result.op = QStringLiteral("../>");
    else if (pos == QLatin1String("pos"))
        result.op = QStringLiteral("->");
    else if (pos == QLatin1String("neg"))
        result.op = QStringLiteral("-|>");
    else if (pos == QLatin1String("fuz"))
        result.op = QStringLiteral("/>");

    if (variable)
        result.op.prepend(QLatin1Char('_'));
    return result;
}

bool pairTypeNeedsMeta(const QString &typeAlias)
{
    const PairOp op = pairOpForType(typeAlias);
    return pairTypeForOp(op.op, op.variable) != typeAlias;
}

struct NodeMeta
{
    QString token;
    QString uid;
    QString idtf;
    QString typeAlias;
    bool hasContent;
    bool contentVisible;
    int contentType;
    QString mimeType;
    QString fileName;
    QString contentData;
    bool hasPosition;
    QPointF position;
    bool hasIdtfPos;
    int idtfPos;

    NodeMeta()
        : hasContent(false)
        , contentVisible(false)
        , contentType(0)
        , hasPosition(false)
        , hasIdtfPos(false)
        , idtfPos(0)
    {
    }
};

QString encodeMetaValue(const QString &value)
{
    return QString::fromLatin1(QUrl::toPercentEncoding(value));
}

QString decodeMetaValue(const QString &value)
{
    return QUrl::fromPercentEncoding(value.toUtf8());
}

QString encodeNodeContentMeta(SCgNode *node)
{
    if (!node)
        return QString();
    SCgContent::ContInfo info;
    node->contentInfo(info);
    if (info.type == SCgContent::Empty)
        return QString();

    QJsonObject content;
    content["type"] = int(info.type);
    content["mime"] = info.mimeType;
    content["file"] = info.fileName;
    content["visible"] = node->isContentVisible();
    if (info.type == SCgContent::Data)
        content["data"] = QString::fromLatin1(info.data.toByteArray().toBase64());
    else
        content["data"] = info.data.toString();
    return QString::fromLatin1(QJsonDocument(content).toJson(QJsonDocument::Compact).toBase64());
}

void decodeNodeContentMeta(const QString &encoded, NodeMeta &meta)
{
    const QByteArray bytes = QByteArray::fromBase64(encoded.toLatin1());
    const QJsonDocument document = QJsonDocument::fromJson(bytes);
    if (!document.isObject())
        return;
    const QJsonObject content = document.object();
    meta.hasContent = true;
    meta.contentType = content.value("type").toInt();
    meta.mimeType = content.value("mime").toString();
    meta.fileName = content.value("file").toString();
    meta.contentVisible = content.value("visible").toBool();
    meta.contentData = content.value("data").toString();
}

struct LineCoordinate
{
    QString code;
    QVector<QPointF> coordinates;
};

struct ArrowGeometry
{
    QVector<QPointF> points;
    bool hasBeginDot = false;
    bool hasEndDot = false;
    float beginDot = 0.0f;
    float endDot = 0.0f;
};

struct LineArrows
{
    QString code;
    QVector<ArrowGeometry> arrows;
    QStringList typeAliases;
};

class Parser
{
public:
    explicit Parser(const QString &text) : mAnon(0), mPairCounter(0)
    {
        parseMetadata(text);
        parseText(stripComments(text));
        normalizeContours();
        resolveCoordinateComments();
        resolveArrowComments();
    }

    Document document() const { return mDocument; }

private:
    Document mDocument;
    QHash<QString, Element> mAliases;
    QHash<QString, NodeMeta> mNodeMeta;
    QVector<LineCoordinate> mLineCoordinates;
    QVector<LineArrows> mLineArrows;
    int mAnon;
    int mPairCounter;

    void removeNodeSpec(const QString &key)
    {
        if (!mDocument.nodeIndex.contains(key))
            return;
        const int index = mDocument.nodeIndex.take(key);
        mDocument.nodes.removeAt(index);
        mDocument.nodeIndex.clear();
        for (int i = 0; i < mDocument.nodes.size(); ++i)
            mDocument.nodeIndex[mDocument.nodes.at(i).key] = i;
    }

    ContourSpec &ensureContourSpec(const QString &key)
    {
        if (!mDocument.contourIndex.contains(key))
        {
            ContourSpec spec;
            spec.key = key;
            spec.hasPoints = false;
            mDocument.contourIndex[key] = mDocument.contours.size();
            mDocument.contours.append(spec);
        }
        return mDocument.contours[mDocument.contourIndex[key]];
    }

    void markContour(const Element &element)
    {
        if (element.key.isEmpty())
            return;
        mDocument.contourManaged = true;
        ContourSpec &spec = ensureContourSpec(element.key);
        spec.idtf = element.key.startsWith(QLatin1String("kbe_contour_"))
                ? QString() : element.idtf;
        mDocument.contourKeys.insert(element.key);
        removeNodeSpec(element.key);
    }

    void addContourChild(const QString &contourKey, const QString &childKey)
    {
        if (contourKey.isEmpty() || childKey.isEmpty() || contourKey == childKey)
            return;
        ContourSpec &spec = ensureContourSpec(contourKey);
        if (!spec.children.contains(childKey))
            spec.children.append(childKey);
    }

    QString firstCodeToken(const QString &code) const
    {
        const QString trimmed = code.trimmed();
        if (trimmed.isEmpty())
            return QString();
        const QStringList parts = trimmed.split(
                    QRegExp(QStringLiteral("\\s+")), QString::SkipEmptyParts);
        return parts.isEmpty() ? QString() : parts.first();
    }

    static QStringList markerFields(const QString &comment, const QString &marker)
    {
        const int pos = comment.indexOf(marker);
        if (pos < 0)
            return QStringList();
        const QString rest = comment.mid(pos + marker.size()).trimmed();
        if (rest.isEmpty())
            return QStringList();
        return rest.split(QRegExp(QStringLiteral("\\s+")), QString::SkipEmptyParts);
    }

    void parseNodeMetaLine(const QString &comment, const QString &code)
    {
        QStringList fields = markerFields(comment, QStringLiteral("kbe-node "));
        if (fields.isEmpty())
            return;
        NodeMeta meta;
        int fieldStart = 0;
        if (!fields.first().contains(QLatin1Char('=')))
        {
            meta.token = decodeMetaValue(fields.first());
            fieldStart = 1;
        }
        else
            meta.token = firstCodeToken(code);
        if (meta.token.isEmpty())
            return;

        bool hasX = false, hasY = false;
        double x = 0.0, y = 0.0;
        for (int i = fieldStart; i < fields.size(); ++i)
        {
            const QString token = fields.at(i);
            if (token.startsWith(QLatin1String("uid=")))
                meta.uid = token.mid(4);
            else if (token.startsWith(QLatin1String("idtf=")))
                meta.idtf = decodeMetaValue(token.mid(5));
            else if (token.startsWith(QLatin1String("type=")))
                meta.typeAlias = decodeMetaValue(token.mid(5));
            else if (token.startsWith(QLatin1String("content=")))
                decodeNodeContentMeta(token.mid(8), meta);
            else if (token.startsWith(QLatin1String("x=")))
            {
                x = token.mid(2).toDouble();
                hasX = true;
            }
            else if (token.startsWith(QLatin1String("y=")))
            {
                y = token.mid(2).toDouble();
                hasY = true;
            }
            else if (token.startsWith(QLatin1String("idtf_pos=")))
            {
                bool ok = false;
                const int pos = token.mid(9).toInt(&ok);
                if (ok)
                {
                    meta.hasIdtfPos = true;
                    meta.idtfPos = pos;
                }
            }
        }
        if (hasX && hasY)
        {
            meta.hasPosition = true;
            meta.position = QPointF(x, y);
        }
        mNodeMeta.insert(meta.token, meta);
        addMetaNode(meta.token, meta);
    }

    void parseContourMetaLine(const QString &comment, const QString &code)
    {
        QStringList fields = markerFields(comment, QStringLiteral("kbe-contour "));
        if (fields.isEmpty())
            return;
        QString id;
        int fieldStart = 0;
        if (!fields.first().contains(QLatin1Char('=')))
        {
            id = fields.first();
            fieldStart = 1;
        }
        else
            id = firstCodeToken(code);
        if (id.isEmpty())
            return;

        ContourSpec &spec = ensureContourSpec(nodeKeyForIdtf(id));
        mDocument.contourManaged = true;
        for (int i = fieldStart; i < fields.size(); ++i)
        {
            const QString token = fields.at(i);
            if (token.startsWith(QLatin1String("points=")))
            {
                const QString value = token.mid(7);
                spec.points.clear();
                for (const QString &pair : value.split(QLatin1Char(';'),
                                                       QString::SkipEmptyParts))
                {
                    const QStringList xy = pair.split(QLatin1Char(','));
                    if (xy.size() == 2)
                        spec.points.append(QPointF(xy.at(0).toDouble(),
                                                   xy.at(1).toDouble()));
                }
                spec.hasPoints = !spec.points.isEmpty();
            }
            else if (token.startsWith(QLatin1String("color=")))
                spec.color = token.mid(6);
            else if (token.startsWith(QLatin1String("back=")))
                spec.colorBack = token.mid(5);
            else if (token.startsWith(QLatin1String("uid=")))
                spec.uid = token.mid(4);
        }
    }

    static QVector<QPointF> parsePointList(const QString &value)
    {
        QVector<QPointF> points;
        const QStringList pairs = value.split(QLatin1Char(';'), QString::SkipEmptyParts);
        for (const QString &pair : pairs)
        {
            const QStringList xy = pair.split(QLatin1Char(','));
            if (xy.size() == 2)
                points.append(QPointF(xy.at(0).toDouble(), xy.at(1).toDouble()));
        }
        return points;
    }

    void parseArrowMetaLine(const QString &comment, const QString &code)
    {
        const bool plural = comment.contains(QLatin1String("kbe-arrows "));
        const QString marker = plural ? QStringLiteral("kbe-arrows ")
                                      : QStringLiteral("kbe-arrow ");
        const int pos = comment.indexOf(marker);
        if (pos < 0)
            return;
        const QString rest = comment.mid(pos + marker.size()).trimmed();
        if (rest.isEmpty())
            return;
        QVector<ArrowGeometry> arrows;
        QString typeAlias;
        QStringList typeAliases;
        const QRegExp typeFieldRx(QStringLiteral("^type=(.*)$"));
        const QRegExp typesFieldRx(QStringLiteral("^types=(.*)$"));
        if (!plural)
        {
            const QStringList fields = rest.split(QRegExp(QStringLiteral("\\s+")),
                                                  QString::SkipEmptyParts);
            if (fields.isEmpty())
                return;
            ArrowGeometry geometry;
            geometry.points = parsePointList(fields.first());
            for (int i = 1; i < fields.size(); ++i)
            {
                if (typeFieldRx.exactMatch(fields.at(i)))
                    typeAlias = decodeMetaValue(typeFieldRx.cap(1));
                else if (fields.at(i).startsWith(QLatin1String("bdot=")))
                {
                    bool ok = false;
                    const float value = fields.at(i).mid(5).toFloat(&ok);
                    if (ok) { geometry.hasBeginDot = true; geometry.beginDot = value; }
                }
                else if (fields.at(i).startsWith(QLatin1String("edot=")))
                {
                    bool ok = false;
                    const float value = fields.at(i).mid(5).toFloat(&ok);
                    if (ok) { geometry.hasEndDot = true; geometry.endDot = value; }
                }
            }
            if (geometry.points.size() >= 2)
            {
                arrows.append(geometry);
                if (!typeAlias.isEmpty())
                    typeAliases.append(typeAlias);
            }
        }
        else
        {
            QStringList bdots;
            QStringList edots;
            QStringList kept;
            const QStringList fields = rest.split(QRegExp(QStringLiteral("\\s+")),
                                                  QString::SkipEmptyParts);
            QStringList pluralTypes;
            for (const QString &field : fields)
            {
                if (typeFieldRx.exactMatch(field))
                    typeAlias = decodeMetaValue(typeFieldRx.cap(1));
                else if (typesFieldRx.exactMatch(field))
                {
                    const QString value = decodeMetaValue(typesFieldRx.cap(1));
                    pluralTypes = value.split(QLatin1Char(','),
                                              QString::SkipEmptyParts);
                }
                else if (field.startsWith(QLatin1String("bdots=")))
                    bdots = field.mid(6).split(QLatin1Char(','), QString::SkipEmptyParts);
                else if (field.startsWith(QLatin1String("edots=")))
                    edots = field.mid(6).split(QLatin1Char(','), QString::SkipEmptyParts);
                else
                    kept.append(field);
            }
            const QStringList parts = kept.join(QLatin1Char(' ')).split(QLatin1Char('|'));
            for (int i = 0; i < parts.size(); ++i)
            {
                const QString token = parts.at(i).trimmed();
                if (token.isEmpty())
                    continue;
                ArrowGeometry geometry;
                geometry.points = parsePointList(token);
                if (i < bdots.size())
                {
                    bool ok = false;
                    const float value = bdots.at(i).toFloat(&ok);
                    if (ok) { geometry.hasBeginDot = true; geometry.beginDot = value; }
                }
                if (i < edots.size())
                {
                    bool ok = false;
                    const float value = edots.at(i).toFloat(&ok);
                    if (ok) { geometry.hasEndDot = true; geometry.endDot = value; }
                }
                if (geometry.points.size() >= 2)
                {
                    arrows.append(geometry);
                    if (i < pluralTypes.size())
                        typeAliases.append(decodeMetaValue(pluralTypes.at(i)));
                    else if (!typeAlias.isEmpty())
                        typeAliases.append(typeAlias);
                }
            }
        }
        if (!arrows.isEmpty())
        {
            LineArrows line;
            line.code = code;
            line.arrows = arrows;
            line.typeAliases = typeAliases;
            mLineArrows.append(line);
        }
    }

    void parseMetadata(const QString &text)
    {
        const QStringList lines = text.split(QLatin1Char('\n'));
        for (const QString &raw : lines)
        {
            const int commentIndex = raw.indexOf(QLatin1String("//"));
            if (commentIndex < 0)
                continue;
            const QString code = raw.left(commentIndex).trimmed();
            const QString comment = raw.mid(commentIndex);
            if (comment.contains(QLatin1String("kbe-contours-managed")))
            {
                mDocument.contourManaged = true;
                continue;
            }
            const bool hasNode = comment.contains(QLatin1String("kbe-node "));
            const bool hasContour = comment.contains(QLatin1String("kbe-contour "));
            const bool hasCoords = comment.contains(QLatin1String("kbe-coords "));
            const bool hasArrow = comment.contains(QLatin1String("kbe-arrow "));
            const bool hasArrows = comment.contains(QLatin1String("kbe-arrows "));
            if (!hasNode && !hasContour && !hasCoords && !hasArrow && !hasArrows)
                continue;

            if (hasCoords)
            {
                const QStringList coordsFields =
                        markerFields(comment, QStringLiteral("kbe-coords "));
                if (!coordsFields.isEmpty())
                {
                    QVector<QPointF> points;
                    const QStringList pairs = coordsFields.first().split(
                                QLatin1Char(';'), QString::SkipEmptyParts);
                    for (const QString &pair : pairs)
                    {
                        const QStringList xy = pair.split(QLatin1Char(','));
                        if (xy.size() == 2)
                            points.append(QPointF(xy.at(0).toDouble(),
                                                  xy.at(1).toDouble()));
                    }
                    if (!points.isEmpty())
                    {
                        LineCoordinate line;
                        line.code = code;
                        line.coordinates = points;
                        mLineCoordinates.append(line);
                    }
                }
            }
            if (hasNode)
                parseNodeMetaLine(comment, code);
            if (hasContour)
                parseContourMetaLine(comment, code);
            if (hasArrow || hasArrows)
                parseArrowMetaLine(comment, code);
        }
    }

    static void appendCodeTokens(const QString &code, QStringList &out)
    {
        for (int i = 0; i < code.size(); ++i)
        {
            const QChar c = code.at(i);
            if (!(c.isLetterOrNumber() || c == QLatin1Char('_')))
                continue;
            const int start = i;
            while (i < code.size() &&
                   (code.at(i).isLetterOrNumber() ||
                    code.at(i) == QLatin1Char('_')))
                ++i;
            if (i < code.size())
            {
                const QChar suffix = code.at(i);
                if (suffix == QLatin1Char('*') || suffix == QLatin1Char('\'') ||
                    suffix == QLatin1Char('^'))
                    ++i;
            }
            out.append(code.mid(start, i - start));
        }
    }

    void resolveCoordinateComments()
    {
        QVector<QString> contentKeys;
        for (const NodeSpec &spec : mDocument.nodes)
            if (spec.idtf.isEmpty() && spec.hasContent && !contentKeys.contains(spec.key))
                contentKeys.append(spec.key);
        int contentIndex = 0;
        for (const LineCoordinate &line : mLineCoordinates)
        {
            const QString &code = line.code;
            QVector<QString> objectKeys;
            for (int i = 0; i < code.size(); ++i)
            {
                const QChar c = code.at(i);
                if (c == QLatin1Char('['))
                {
                    int end = code.indexOf(QLatin1Char(']'), i + 1);
                    if (end < 0)
                        end = code.size();
                    i = end;
                    if (contentIndex < contentKeys.size())
                        objectKeys.append(contentKeys.at(contentIndex++));
                    continue;
                }
                if (!(c.isLetterOrNumber() || c == QLatin1Char('_')))
                    continue;
                const int start = i;
                while (i < code.size() &&
                       (code.at(i).isLetterOrNumber() ||
                        code.at(i) == QLatin1Char('_')))
                    ++i;
                if (i < code.size())
                {
                    const QChar suffix = code.at(i);
                    if (suffix == QLatin1Char('*') || suffix == QLatin1Char('\'') ||
                        suffix == QLatin1Char('^'))
                        ++i;
                }
                const QString token = code.mid(start, i - start);
                const QString key = nodeKeyForIdtf(token);
                if (mDocument.nodeIndex.contains(key) ||
                    mDocument.contourKeys.contains(key))
                    objectKeys.append(key);
            }
            const int count = qMin(line.coordinates.size(), objectKeys.size());
            for (int i = 0; i < count; ++i)
            {
                const QString key = objectKeys.at(i);
                if (mDocument.nodeIndex.contains(key))
                {
                    NodeSpec &spec = mDocument.nodes[mDocument.nodeIndex.value(key)];
                    spec.coordinateOccurrences.append(line.coordinates.at(i));
                }
                else if (mDocument.contourKeys.contains(key) &&
                         mDocument.contourIndex.contains(key))
                {
                    ContourSpec &spec = mDocument.contours[
                            mDocument.contourIndex.value(key)];
                    spec.coordinateOccurrences.append(line.coordinates.at(i));
                }
            }
        }
    }

    void resolveArrowComments()
    {
        int pairCursor = 0;
        for (const LineArrows &line : mLineArrows)
        {
            int arrowIndex = 0;
            for (const ArrowGeometry &geometry : line.arrows)
            {
                if (pairCursor >= mDocument.pairs.size())
                    return;
                PairSpec &spec = mDocument.pairs[pairCursor++];
                if (geometry.points.size() >= 2)
                {
                    spec.arrowPoints = geometry.points;
                    spec.hasArrowPoints = true;
                }
                if (geometry.hasBeginDot)
                {
                    spec.hasBeginDot = true;
                    spec.beginDot = geometry.beginDot;
                }
                if (geometry.hasEndDot)
                {
                    spec.hasEndDot = true;
                    spec.endDot = geometry.endDot;
                }
                if (arrowIndex < line.typeAliases.size() &&
                    !line.typeAliases.at(arrowIndex).isEmpty())
                {
                    spec.hasMeta = true;
                    spec.metaTypeAlias = line.typeAliases.at(arrowIndex);
                }
                ++arrowIndex;
            }
        }
    }

    void normalizeContours()
    {
        QVector<PairSpec> filtered;
        for (const PairSpec &pair : mDocument.pairs)
        {
            if (mDocument.contourKeys.contains(pair.beginKey))
            {
                addContourChild(pair.beginKey, pair.endKey);
                continue;
            }
            filtered.append(pair);
        }
        mDocument.pairs = filtered;
        mDocument.pairIndex.clear();
        for (int i = 0; i < mDocument.pairs.size(); ++i)
            mDocument.pairIndex[mDocument.pairs.at(i).key] = i;
    }

    QString addNode(const QString &idtf, const QString &typeAlias,
                    const QString &content = QString(),
                    const QString &mime = QString(), int contentType = 0)
    {
        const QString key = idtf.isEmpty()
                ? QStringLiteral("n:@%1").arg(mAnon++)
                : nodeKeyForIdtf(idtf);
        if (!mDocument.nodeIndex.contains(key))
        {
            NodeSpec spec;
            spec.key = key;
            spec.idtf = idtf;
            spec.typeAlias = typeAlias.isEmpty()
                    ? QString::fromLatin1(kDefaultNodeType) : typeAlias;
            spec.typeSpecified = !typeAlias.isEmpty();
            spec.content = content;
            spec.mimeType = mime;
            spec.contentType = contentType;
            spec.hasContent = !content.isEmpty() || contentType != 0;
            mDocument.nodeIndex[key] = mDocument.nodes.size();
            mDocument.nodes.append(spec);
        }
        else if (!typeAlias.isEmpty())
        {
            NodeSpec &spec = mDocument.nodes[mDocument.nodeIndex[key]];
            if (spec.typeAlias == QLatin1String(kDefaultNodeType))
            {
                spec.typeAlias = typeAlias;
                spec.typeSpecified = true;
            }
        }
        return key;
    }

    Element addMetaNode(const QString &token, const NodeMeta &meta)
    {
        const QString key = nodeKeyForIdtf(token);
        if (!mDocument.nodeIndex.contains(key))
        {
            NodeSpec spec;
            spec.key = key;
            spec.idtf = meta.idtf;
            spec.typeAlias = QString::fromLatin1(kDefaultNodeType);
            spec.uid = meta.uid;
            spec.hasMeta = true;
            spec.metaTypeAlias = meta.typeAlias;
            spec.hasPosition = meta.hasPosition;
            spec.position = meta.position;
            spec.hasIdtfPos = meta.hasIdtfPos;
            spec.idtfPos = meta.idtfPos;
            if (meta.hasContent)
            {
                spec.metaHasContent = true;
                spec.metaContentVisible = meta.contentVisible;
                spec.metaMimeType = meta.mimeType;
                spec.metaFileName = meta.fileName;
                spec.metaContentData = meta.contentData;
                spec.metaContentType = meta.contentType;
            }
            mDocument.nodeIndex[key] = mDocument.nodes.size();
            mDocument.nodes.append(spec);
        }
        return Element(Element::Node, key, token);
    }

    Element addPair(const Element &begin, const Element &end,
                    const QString &typeAlias)
    {
        PairSpec spec;
        spec.key = QStringLiteral("p:%1").arg(mPairCounter++);
        spec.beginKey = begin.key;
        spec.endKey = end.key;
        spec.typeAlias = typeAlias.isEmpty()
                ? QString::fromLatin1(kDefaultPairType) : typeAlias;
        mDocument.pairIndex[spec.key] = mDocument.pairs.size();
        mDocument.pairs.append(spec);
        return Element(Element::Pair, spec.key);
    }

    Element ensureNode(const QString &raw)
    {
        QString text = raw.trimmed();
        if (text.isEmpty())
            return Element();

        const auto metaIt = mNodeMeta.constFind(text);
        if (metaIt != mNodeMeta.constEnd())
            return addMetaNode(text, metaIt.value());

        if (text.startsWith(QLatin1Char('@')))
        {
            const QString alias = text.mid(1).trimmed();
            return mAliases.value(alias, Element());
        }

        if (text.startsWith(QLatin1Char('"')) && text.endsWith(QLatin1Char('"')))
        {
            const QString path = text.mid(1, text.size() - 2);
            const QString key = addNode(QString(), QString::fromLatin1(kDefaultNodeType),
                                        path, QStringLiteral("text/uri-list"),
                                        int(SCgContent::String));
            return Element(Element::Node, key);
        }

        if (text.startsWith(QLatin1Char('[')) && text.endsWith(QLatin1Char(']')))
        {
            QString content = text.mid(1, text.size() - 2).trimmed();
            int contentType = int(SCgContent::String);
            if (content.startsWith(QLatin1String("[*")))
                content = content.mid(2).trimmed();
            if (content.startsWith(QLatin1String("^")))
            {
                content.remove(0, 1);
                if (content.startsWith(QLatin1Char('"')))
                    content.remove(0, 1);
                if (content.endsWith(QLatin1Char('"')))
                    content.chop(1);
                if (content.startsWith(QLatin1String("int")))
                    contentType = int(SCgContent::Int);
                else if (content.startsWith(QLatin1String("double")) ||
                         content.startsWith(QLatin1String("float")))
                    contentType = int(SCgContent::Real);
                const int colon = content.indexOf(QLatin1Char(':'));
                if (colon >= 0)
                    content = content.mid(colon + 1).trimmed();
            }
            const QString key = addNode(QString(), QString::fromLatin1(kDefaultNodeType),
                                        content, QStringLiteral("text/plain"), contentType);
            return Element(Element::Node, key);
        }

        QString typeAlias;
        QString idtf = text;
        const int hash = text.indexOf(QLatin1Char('#'));
        if (hash > 0)
        {
            const QString typeToken = text.left(hash).trimmed();
            idtf = text.mid(hash + 1).trimmed();
            typeAlias = keynodeType(typeToken);
        }

        if (idtf == QLatin1String("..."))
            idtf.clear();

        if (idtf.startsWith(QLatin1Char('_')))
            typeAlias = typeAlias.isEmpty()
                    ? QStringLiteral("node/var/perm/general") : typeAlias;
        else
            idtf = normalizeIdtf(idtf);

        // OSTIS simple-identifier suffixes: * non-role relation, ' role
        // relation, ^ parameter (class of classes).
        if (!idtf.isEmpty() &&
            (typeAlias.isEmpty() || typeAlias == QLatin1String("node/const/general")))
        {
            const QChar last = idtf.at(idtf.size() - 1);
            QString suffixType;
            if (last == QLatin1Char('*'))
                suffixType = QStringLiteral("node/const/perm/relation");
            else if (last == QLatin1Char('\'') || last == QChar(0x2019))
                suffixType = QStringLiteral("node/const/perm/role");
            else if (last == QLatin1Char('^'))
                suffixType = QStringLiteral("node/const/perm/group");

            if (!suffixType.isEmpty())
            {
                if (idtf.startsWith(QLatin1Char('_')))
                    suffixType.replace(QLatin1String("node/const/"),
                                       QLatin1String("node/var/"));
                typeAlias = suffixType;
            }
        }

        // Type keynodes describe the type of another node; they are not
        // ordinary graph nodes and must not appear in the resulting scene.
        if (typeAlias.isEmpty() &&
            (idtf == QLatin1String("kbe_contour") || !keynodeType(idtf).isEmpty()))
            return Element(Element::Node, QStringLiteral("type:") + idtf, idtf);

        // A contour identifier may already be known from its declaration.
        if (mDocument.contourKeys.contains(nodeKeyForIdtf(idtf)))
            return Element(Element::Node, nodeKeyForIdtf(idtf), idtf);

        const QString key = addNode(idtf, typeAlias);
        return Element(Element::Node, key, idtf);
    }

    bool findOperator(const QString &text, int &position, QString &op) const
    {
        static const QStringList operators = {
            "_<=>", "_..|>", "_<|..", "_%|>", "_<|%", "_..>", "_<..",
            "_~>", "_<~", "_%>", "_<%", "_/>", "_</", "_../>", "_</..",
            "_-|>", "_<|-", "_->", "_<-", "_=>", "_<=", "_<>",
            "<|-_", "<|.._", "<.._", "<|~_", "<~_", "<|%_", "<%_", "<-_",
            "<=>", "..|>", "<|..", "%|>", "<|%", "<|-", "-|>",
            "</-", "-/>", "</~", "~/>", "../>", "</..", "..>", "<..",
            "~>", "<~", "%>", "<%", "/>", "</", "=>", "<=", "->", "<-",
            "<>", "<", ">"
        };

        int square = 0, round = 0, brace = 0;
        bool inString = false;
        for (int i = 0; i < text.size(); ++i)
        {
            const QChar c = text.at(i);
            if (inString)
            {
                if (c == QLatin1Char('"') && (i == 0 || text.at(i - 1) != QLatin1Char('\\')))
                    inString = false;
                continue;
            }
            if (c == QLatin1Char('"')) { inString = true; continue; }
            if (c == QLatin1Char('[')) ++square;
            else if (c == QLatin1Char(']') && square > 0) --square;
            else if (c == QLatin1Char('(')) ++round;
            else if (c == QLatin1Char(')') && round > 0) --round;
            else if (c == QLatin1Char('{')) ++brace;
            else if (c == QLatin1Char('}') && brace > 0) --brace;
            if (square || round || brace)
                continue;

            for (const QString &candidate : operators)
            {
                if (text.mid(i, candidate.size()) == candidate)
                {
                    // Avoid consuming the edge part of a longer operator.
                    position = i;
                    op = candidate;
                    return true;
                }
            }
        }
        return false;
    }

    Element parseElement(const QString &raw)
    {
        QString text = raw.trimmed();
        if (text.startsWith(QLatin1Char('(')) && text.endsWith(QLatin1Char(')')))
        {
            const QString inner = text.mid(1, text.size() - 2);
            int opPos = -1;
            QString op;
            if (findOperator(inner, opPos, op))
                return parseTriple(inner.left(opPos), op, inner.mid(opPos + op.size()));
        }
        return ensureNode(text);
    }

    Element parseTriple(const QString &subjectText, const QString &op,
                        const QString &objectAndAttrs)
    {
        return parseTripleWithSubject(ensureNode(subjectText), op,
                                      objectAndAttrs);
    }

    Element parseTripleWithSubject(const Element &subject, const QString &op,
                                   const QString &objectAndAttrs)
    {
        QString opBase = op;
        if (opBase.startsWith(QLatin1Char('_')))
            opBase.remove(0, 1);
        if (opBase.endsWith(QLatin1Char('_')))
            opBase.chop(1);

        const bool reverse = opBase.startsWith(QLatin1Char('<')) &&
                opBase != QLatin1String("<=>");
        const bool variable = op.startsWith(QLatin1Char('_')) ||
                op.endsWith(QLatin1Char('_'));

        QString objectText = objectAndAttrs.trimmed();
        QVector<QString> attributes;
        // Level 3: object: attr / object:: attr
        int square = 0, round = 0, brace = 0;
        bool inString = false;
        int colon = -1;
        bool doubleColon = false;
        for (int i = 0; i < objectText.size(); ++i)
        {
            const QChar c = objectText.at(i);
            if (inString)
            {
                if (c == QLatin1Char('"') && (i == 0 || objectText.at(i - 1) != QLatin1Char('\\')))
                    inString = false;
                continue;
            }
            if (c == QLatin1Char('"')) { inString = true; continue; }
            if (c == QLatin1Char('[')) ++square;
            else if (c == QLatin1Char(']') && square > 0) --square;
            else if (c == QLatin1Char('(')) ++round;
            else if (c == QLatin1Char(')') && round > 0) --round;
            else if (c == QLatin1Char('{')) ++brace;
            else if (c == QLatin1Char('}') && brace > 0) --brace;
            if (c == QLatin1Char(':') && square == 0 && round == 0 && brace == 0)
            {
                colon = i;
                doubleColon = (i + 1 < objectText.size() &&
                               objectText.at(i + 1) == QLatin1Char(':'));
                break;
            }
        }
        QString attrs;
        if (colon >= 0)
        {
            attrs = objectText.mid(colon + (doubleColon ? 2 : 1));
            objectText = objectText.left(colon);
        }

        Element object = parseElement(objectText);
        if (subject.key.isEmpty() || object.key.isEmpty())
        {
            mDocument.errors.append(QStringLiteral("Malformed sentence: %1 %2 %3")
                                    .arg(subject.idtf, op, objectText));
            return Element();
        }

        const QString subjectIdtf = subject.idtf;
        const QString objectIdtf = object.idtf;

        // `contour <- kbe_contour` declares a contour; following membership
        // edges (`contour -> child`) describe its children.
        if (objectIdtf == QLatin1String("kbe_contour") && subject.kind == Element::Node)
        {
            markContour(subject);
            return subject;
        }
        if (subjectIdtf == QLatin1String("kbe_contour") && object.kind == Element::Node)
        {
            markContour(object);
            return object;
        }
        if (mDocument.contourKeys.contains(subject.key))
        {
            addContourChild(subject.key, object.key);
            return subject;
        }

        // A triple to a type keynode describes a node type, not an edge.
        const QString subjectType = keynodeType(subjectIdtf);
        const QString objectType = keynodeType(objectIdtf);
        if (!subjectType.isEmpty() && object.kind == Element::Node &&
            mDocument.nodeIndex.contains(object.key))
        {
            NodeSpec &spec = mDocument.nodes[mDocument.nodeIndex[object.key]];
            QString type = subjectType;
            if (spec.idtf.startsWith(QLatin1Char('_')))
                type.replace(QLatin1String("node/const/"),
                             QLatin1String("node/var/"));
            spec.typeAlias = type;
            spec.typeSpecified = true;
            return object;
        }
        if (!objectType.isEmpty() && subject.kind == Element::Node &&
            mDocument.nodeIndex.contains(subject.key))
        {
            NodeSpec &spec = mDocument.nodes[mDocument.nodeIndex[subject.key]];
            QString type = objectType;
            if (spec.idtf.startsWith(QLatin1Char('_')))
                type.replace(QLatin1String("node/const/"),
                             QLatin1String("node/var/"));
            spec.typeAlias = type;
            spec.typeSpecified = true;
            return subject;
        }

        const Element begin = reverse ? object : subject;
        const Element end = reverse ? subject : object;
        Element pair = addPair(begin, end, pairTypeForOp(op, variable));

        if (!attrs.trimmed().isEmpty())
        {
            const QVector<QString> parts = splitTopLevel(attrs, QLatin1Char(':'));
            for (const QString &part : parts)
            {
                if (part.trimmed().isEmpty())
                    continue;
                const Element attribute = parseElement(part);
                if (!attribute.key.isEmpty())
                    addPair(attribute, pair,
                            pairTypeForOp(doubleColon ? QStringLiteral("_->")
                                                      : QStringLiteral("->"),
                                          doubleColon));
            }
        }
        return pair;
    }

    void parsePart(const QString &part, Element &implicitSubject)
    {
        QString text = part.trimmed();
        if (text.isEmpty())
            return;
        if (text.startsWith(QLatin1Char(':')))
            return;

        int opPos = -1;
        QString op;
        if (!findOperator(text, opPos, op))
            return;

        QString subjectText = text.left(opPos).trimmed();
        Element subject;
        if (subjectText.isEmpty())
            subject = implicitSubject;
        else
            subject = parseElement(subjectText);

        if (subject.key.isEmpty())
            return;
        implicitSubject = subject;
        parseTripleWithSubject(subject, op, text.mid(opPos + op.size()));
    }

    void parseSentence(const QString &sentence)
    {
        QString text = sentence.trimmed();
        if (text.isEmpty())
            return;

        // Alias: @name = expression
        if (text.startsWith(QLatin1Char('@')))
        {
            const int eq = text.indexOf(QLatin1Char('='));
            if (eq > 1)
            {
                const QString name = text.mid(1, eq - 1).trimmed();
                const QString value = text.mid(eq + 1).trimmed();
                Element element;
                int opPos = -1;
                QString op;
                if (value.startsWith(QLatin1Char('(')) && value.endsWith(QLatin1Char(')')))
                {
                    element = parseElement(value);
                }
                else if (findOperator(value, opPos, op))
                {
                    element = parseTriple(value.left(opPos), op,
                                          value.mid(opPos + op.size()));
                }
                else
                {
                    element = parseElement(value);
                }
                if (!name.isEmpty() && !element.key.isEmpty())
                    mAliases[name] = element;
                return;
            }
        }

        // Level 1: subject | predicate | object
        const QVector<QString> level1 = splitTopLevel(text, QLatin1Char('|'));
        if (level1.size() >= 3)
        {
            const Element subject = parseElement(level1.at(0));
            const Element object = parseElement(level1.at(2));
            if (subject.key.isEmpty() || object.key.isEmpty())
                return;
            const QString subjectType = keynodeType(subject.idtf);
            const QString objectType = keynodeType(object.idtf);
            if (!subjectType.isEmpty() && object.kind == Element::Node &&
                mDocument.nodeIndex.contains(object.key))
            {
                mDocument.nodes[mDocument.nodeIndex[object.key]].typeAlias = subjectType;
                mDocument.nodes[mDocument.nodeIndex[object.key]].typeSpecified = true;
                return;
            }
            if (!objectType.isEmpty() && subject.kind == Element::Node &&
                mDocument.nodeIndex.contains(subject.key))
            {
                mDocument.nodes[mDocument.nodeIndex[subject.key]].typeAlias = objectType;
                mDocument.nodes[mDocument.nodeIndex[subject.key]].typeSpecified = true;
                return;
            }
            addPair(subject, object, pairTypeFromLevel1(level1.at(1)));
            return;
        }

        // Level 2-4: split continuation sentences by ';'.
        const QVector<QString> parts = splitTopLevel(text, QLatin1Char(';'), true);
        Element implicitSubject;
        for (const QString &part : parts)
            parsePart(part, implicitSubject);
    }

    void parseText(const QString &text)
    {
        for (const QString &sentence : splitSentences(text))
            parseSentence(sentence);
    }
};

bool isPlainScsNodeToken(SCgNode *node)
{
    if (!node)
        return false;
    const QString idtf = node->idtfValue();
    if (idtf.isEmpty() || idtf != idtf.trimmed())
        return false;
    if (idtf == QLatin1String("...") || idtf == QLatin1String("kbe_contour"))
        return false;
    if (!keynodeType(idtf).isEmpty())
        return false;

    QString body = idtf;
    QChar suffix;
    const QChar last = body.at(body.size() - 1);
    if (last == QLatin1Char('*') || last == QLatin1Char('\'') ||
        last == QLatin1Char('^'))
    {
        suffix = last;
        body.chop(1);
    }
    if (body.isEmpty())
        return false;
    const QChar first = body.at(0);
    if (!first.isLetter())
        return false;
    for (const QChar c : body)
        if (!(c.isLetterOrNumber() || c == QLatin1Char('_')))
            return false;

    const QString type = node->typeAlias();
    const bool defaultType = type.isEmpty() ||
            type == QLatin1String(kDefaultNodeType);
    if (!defaultType && typeToKeynode(type).isEmpty())
        return false;

    if (!suffix.isNull())
    {
        const QString kind = nodeTypeKind(type);
        if (suffix == QLatin1Char('*') && kind != QLatin1String("relation"))
            return false;
        if (suffix == QLatin1Char('\'') && kind != QLatin1String("role"))
            return false;
        if (suffix == QLatin1Char('^') && kind != QLatin1String("group"))
            return false;
    }
    return true;
}

QString sanitizedNodeToken(SCgNode *node, QSet<QString> &usedTokens)
{
    QString idtf = node->idtfValue().trimmed();
    QChar suffix;
    if (!idtf.isEmpty())
    {
        const QChar last = idtf.at(idtf.size() - 1);
        if (last == QLatin1Char('*') || last == QLatin1Char('\'') ||
            last == QLatin1Char('^'))
        {
            suffix = last;
            idtf.chop(1);
        }
    }

    QString body;
    bool lastUnderscore = false;
    for (const QChar c : idtf)
    {
        if (c.isLetterOrNumber() || c == QLatin1Char('_'))
        {
            body.append(c);
            lastUnderscore = c == QLatin1Char('_');
        }
        else if (!lastUnderscore && !body.isEmpty())
        {
            body.append(QLatin1Char('_'));
            lastUnderscore = true;
        }
    }
    while (body.endsWith(QLatin1Char('_')))
        body.chop(1);
    if (body.size() > 64)
    {
        body = body.left(64);
        while (body.endsWith(QLatin1Char('_')))
            body.chop(1);
    }
    if (body.isEmpty())
        body = QStringLiteral("kbe_node_%1")
                .arg(node->uid().toString(QUuid::WithoutBraces).left(8));
    if (body.at(0).isDigit())
        body.prepend(QStringLiteral("kbe_"));
    if (body == QLatin1String("...") || body == QLatin1String("kbe_contour") ||
        !keynodeType(body).isEmpty())
        body.prepend(QStringLiteral("kbe_"));

    if (!suffix.isNull())
    {
        const QString kind = nodeTypeKind(node->typeAlias());
        if ((suffix == QLatin1Char('*') && kind == QLatin1String("relation")) ||
            (suffix == QLatin1Char('\'') && kind == QLatin1String("role")) ||
            (suffix == QLatin1Char('^') && kind == QLatin1String("group")))
        {
        }
        else
            suffix = QChar();
    }

    const QString suffixText = suffix.isNull() ? QString() : QString(suffix);
    QString candidate = body + suffixText;
    int counter = 2;
    while (usedTokens.contains(candidate))
        candidate = body + QStringLiteral("_%1").arg(counter++) + suffixText;
    usedTokens.insert(candidate);
    return candidate;
}

QString expressionFor(SCgObject *object, QSet<SCgObject*> &visiting,
                      QSet<SCgObject*> *referenced,
                      const QHash<SCgNode*, QString> &nodeKeys,
                      const QHash<SCgContour*, QString> &contourIds,
                      const QHash<SCgPair*, QString> &pairAliases,
                      int depth = 0,
                      QList<SCgObject*> *coordinates = 0,
                      QList<SCgPair*> *arrows = 0);

QString pairExpression(SCgPair *pair, QSet<SCgObject*> &visiting,
                       QSet<SCgObject*> *referenced,
                       const QHash<SCgNode*, QString> &nodeKeys,
                       const QHash<SCgContour*, QString> &contourIds,
                       const QHash<SCgPair*, QString> &pairAliases,
                       int depth, QList<SCgObject*> *coordinates,
                       QList<SCgPair*> *arrows)
{
    if (!pair || depth > 32)
        return QStringLiteral("...");
    if (visiting.contains(pair))
        return QStringLiteral("...");
    visiting.insert(pair);

    const PairOp op = pairOpForType(pair->typeAlias());
    const QString begin = expressionFor(pair->beginObject(), visiting,
                                        referenced, nodeKeys, contourIds,
                                        pairAliases, depth + 1, coordinates, arrows);
    const QString end = expressionFor(pair->endObject(), visiting,
                                      referenced, nodeKeys, contourIds,
                                      pairAliases, depth + 1, coordinates, arrows);
    if (arrows)
        arrows->append(pair);
    visiting.remove(pair);
    return QStringLiteral("(%1 %2 %3)").arg(begin, op.op, end);
}

QString expressionFor(SCgObject *object, QSet<SCgObject*> &visiting,
                      QSet<SCgObject*> *referenced,
                      const QHash<SCgNode*, QString> &nodeKeys,
                      const QHash<SCgContour*, QString> &contourIds,
                      const QHash<SCgPair*, QString> &pairAliases,
                      int depth, QList<SCgObject*> *coordinates,
                      QList<SCgPair*> *arrows)
{
    if (!object)
        return QStringLiteral("...");
    if (object->type() == SCgBus::Type)
    {
        SCgBus *bus = static_cast<SCgBus*>(object);
        return expressionFor(bus->owner(), visiting, referenced, nodeKeys,
                             contourIds, pairAliases, depth + 1, coordinates, arrows);
    }
    if (object->type() == SCgNode::Type)
    {
        SCgNode *node = static_cast<SCgNode*>(object);
        const QString key = nodeKeys.value(node);
        if (!key.isEmpty())
        {
            if (coordinates)
                coordinates->append(node);
            return key;
        }

        if (node->idtfValue().trimmed().isEmpty())
        {
            if (coordinates)
                coordinates->append(node);
            SCgContent::ContInfo info;
            node->contentInfo(info);
            if (info.type != SCgContent::Empty)
            {
                if (info.type == SCgContent::String || info.type == SCgContent::Int ||
                    info.type == SCgContent::Real)
                    return QStringLiteral("[%1]").arg(info.data.toString());
                if (!info.fileName.isEmpty())
                    return QStringLiteral("\"file://%1\"").arg(info.fileName);
                return QStringLiteral("[%1]").arg(
                    QString::fromUtf8(info.data.toByteArray()));
            }
            return QStringLiteral("...");
        }
        if (coordinates)
            coordinates->append(node);
        return node->idtfValue().trimmed();
    }
    if (object->type() == SCgPair::Type)
    {
        SCgPair *pair = static_cast<SCgPair*>(object);
        if (referenced)
            referenced->insert(pair);
        const QString alias = pairAliases.value(pair);
        if (!alias.isEmpty())
            return QLatin1Char('@') + alias;
        return pairExpression(pair, visiting, referenced, nodeKeys,
                              contourIds, pairAliases, depth, coordinates, arrows);
    }
    if (object->type() == SCgContour::Type)
    {
        SCgContour *contour = static_cast<SCgContour*>(object);
        const QString id = contourIds.value(contour);
        if (!id.isEmpty())
        {
            if (coordinates)
                coordinates->append(contour);
            return id;
        }
    }
    return QStringLiteral("...");
}

QSet<SCgNode*> contentNodesNeedingToken(const QList<SCgNode*> &nodes,
                                          const QList<SCgPair*> &pairs,
                                          const QList<SCgContour*> &contours)
{
    QSet<SCgNode*> result;
    QHash<QString, QList<SCgNode*>> groups;
    QHash<SCgNode*, QString> signature;
    for (SCgNode *node : nodes)
    {
        if (!node->idtfValue().trimmed().isEmpty())
            continue;
        SCgContent::ContInfo info;
        node->contentInfo(info);
        if (info.type == SCgContent::Empty)
            continue;
        const QString key = QString::number(int(info.type)) + QLatin1Char('|') +
                info.mimeType + QLatin1Char('|') + info.fileName + QLatin1Char('|') +
                QString::number(info.data.type()) + QLatin1Char('|') + info.data.toString();
        groups[key].append(node);
        signature.insert(node, key);
    }
    for (auto it = groups.constBegin(); it != groups.constEnd(); ++it)
        if (it.value().size() > 1)
            for (SCgNode *node : it.value())
                result.insert(node);

    std::function<int(SCgObject*, SCgNode*)> countLeaf =
            [&](SCgObject *object, SCgNode *target) -> int {
        if (!object)
            return 0;
        if (object->type() == SCgBus::Type)
            return countLeaf(static_cast<SCgBus*>(object)->owner(), target);
        if (object->type() == SCgPair::Type)
        {
            SCgPair *pair = static_cast<SCgPair*>(object);
            return countLeaf(pair->beginObject(), target) +
                   countLeaf(pair->endObject(), target);
        }
        return object == target ? 1 : 0;
    };
    for (SCgNode *node : nodes)
    {
        if (!signature.contains(node))
            continue;
        int count = 0;
        for (SCgPair *pair : pairs)
            count += countLeaf(pair, node);
        for (SCgContour *contour : contours)
            if (contour->childItems().contains(node))
                ++count;
        if (count > 1)
            result.insert(node);
    }
    return result;
}

QHash<SCgNode*, QString> buildNodeKeys(const QList<SCgNode*> &nodes,
                                       const QHash<QString, QString> &labelTokens,
                                       const QSet<SCgNode*> &contentTokens,
                                       QSet<SCgNode*> *preferredOut)
{
    QHash<SCgNode*, QString> nodeKeys;
    QSet<QString> usedTokens;
    for (SCgNode *node : nodes)
    {
        if (isPlainScsNodeToken(node))
        {
            const QString idtf = node->idtfValue();
            if (!usedTokens.contains(idtf))
            {
                usedTokens.insert(idtf);
                nodeKeys.insert(node, idtf);
            }
        }
    }
    const auto isSimplePreferredToken = [](const QString &token) {
        if (token.isEmpty() || token == QLatin1String("...") ||
            token == QLatin1String("kbe_contour") ||
            !keynodeType(token).isEmpty())
            return false;
        QString body = token;
        const QChar last = body.at(body.size() - 1);
        if (last == QLatin1Char('*') || last == QLatin1Char('\'') ||
            last == QLatin1Char('^'))
            body.chop(1);
        if (body.isEmpty() || !body.at(0).isLetter())
            return false;
        for (const QChar c : body)
            if (!(c.isLetterOrNumber() || c == QLatin1Char('_')))
                return false;
        return true;
    };
    for (SCgNode *node : nodes)
    {
        if (nodeKeys.contains(node))
            continue;
        if (node->idtfValue().trimmed().isEmpty() && !contentTokens.contains(node))
        {
            SCgContent::ContInfo info;
            node->contentInfo(info);
            if (info.type != SCgContent::Empty)
                continue; // emitted inline as [content] / "file://..."
        }
        const auto preferred = labelTokens.constFind(node->idtfValue());
        if (preferred != labelTokens.constEnd() &&
            isSimplePreferredToken(preferred.value()) &&
            !usedTokens.contains(preferred.value()))
        {
            usedTokens.insert(preferred.value());
            if (preferredOut)
                preferredOut->insert(node);
            nodeKeys.insert(node, preferred.value());
            continue;
        }
        nodeKeys.insert(node, sanitizedNodeToken(node, usedTokens));
    }
    return nodeKeys;
}

QString formatCoordinateNumber(qreal value)
{
    return QString::number(value, 'g', 12);
}

QString formatCoordinate(const QPointF &point)
{
    return QStringLiteral("%1,%2")
            .arg(formatCoordinateNumber(point.x()),
                 formatCoordinateNumber(point.y()));
}

void appendCoordinateObjects(const QList<SCgObject*> &objects,
                             QList<SCgObject*> &expanded)
{
    for (SCgObject *object : objects)
    {
        if (!object)
            continue;
        if (object->type() == SCgBus::Type)
        {
            appendCoordinateObjects(QList<SCgObject*>()
                                    << static_cast<SCgBus*>(object)->owner(),
                                    expanded);
        }
        else if (object->type() == SCgPair::Type)
        {
            SCgPair *pair = static_cast<SCgPair*>(object);
            appendCoordinateObjects(QList<SCgObject*>()
                                    << pair->beginObject() << pair->endObject(),
                                    expanded);
        }
        else if (object->type() == SCgNode::Type ||
                 object->type() == SCgContour::Type)
            expanded.append(object);
    }
}

QString arrowPointsText(SCgPair *pair)
{
    if (!pair)
        return QString();
    QStringList points;
    QVector<QPointF> scene = pair->scenePoints();
    if (scene.size() < 2)
    {
        if (pair->beginObject())
            scene.append(pair->beginObject()->scenePos());
        if (pair->endObject())
            scene.append(pair->endObject()->scenePos());
    }
    for (const QPointF &point : scene)
        points.append(formatCoordinate(point));
    return points.join(QLatin1Char(';'));
}

bool pairEndpointIsEdge(SCgObject *object)
{
    return object && (object->type() == SCgPair::Type ||
                      object->type() == SCgBus::Type);
}

QString arrowGeometryComment(const QList<SCgPair*> &arrows)
{
    if (arrows.isEmpty())
        return QString();
    if (arrows.size() == 1)
    {
        SCgPair *pair = arrows.first();
        QString text = QStringLiteral("kbe-arrow ") + arrowPointsText(pair);
        if (pairEndpointIsEdge(pair->beginObject()))
            text += QStringLiteral(" bdot=") +
                    formatCoordinateNumber(pair->beginDot());
        if (pairEndpointIsEdge(pair->endObject()))
            text += QStringLiteral(" edot=") +
                    formatCoordinateNumber(pair->endDot());
        if (pairTypeNeedsMeta(pair->typeAlias()))
            text += QStringLiteral(" type=") +
                    encodeMetaValue(pair->typeAlias());
        return text;
    }

    QStringList geometries;
    QStringList bdots;
    QStringList edots;
    QStringList types;
    bool anyBeginDot = false;
    bool anyEndDot = false;
    bool anyType = false;
    for (SCgPair *pair : arrows)
    {
        geometries.append(arrowPointsText(pair));
        const bool beginEdge = pairEndpointIsEdge(pair->beginObject());
        const bool endEdge = pairEndpointIsEdge(pair->endObject());
        anyBeginDot = anyBeginDot || beginEdge;
        anyEndDot = anyEndDot || endEdge;
        bdots.append(formatCoordinateNumber(pair->beginDot()));
        edots.append(formatCoordinateNumber(pair->endDot()));
        if (pairTypeNeedsMeta(pair->typeAlias()))
        {
            types.append(encodeMetaValue(pair->typeAlias()));
            anyType = true;
        }
        else
            types.append(QString());
    }
    QString text = QStringLiteral("kbe-arrows ") + geometries.join(QStringLiteral(" | "));
    if (anyBeginDot)
        text += QStringLiteral(" bdots=") + bdots.join(QLatin1Char(','));
    if (anyEndDot)
        text += QStringLiteral(" edots=") + edots.join(QLatin1Char(','));
    if (anyType)
        text += QStringLiteral(" types=") + types.join(QLatin1Char(','));
    return text;
}

QString coordinateComment(const QList<SCgObject*> &objects,
                          const QString &extra = QString(),
                          const QList<SCgPair*> &arrows = QList<SCgPair*>())
{
    QList<SCgObject*> expanded;
    appendCoordinateObjects(objects, expanded);
    QStringList coordinates;
    for (SCgObject *object : expanded)
        coordinates.append(formatCoordinate(object->scenePos()));
    const QString arrowText = arrowGeometryComment(arrows);
    if (coordinates.isEmpty() && extra.isEmpty() && arrowText.isEmpty())
        return QString();
    QString comment = QStringLiteral(" // kbe-coords ");
    comment += coordinates.join(QLatin1Char(';'));
    if (!extra.isEmpty())
    {
        if (!coordinates.isEmpty())
            comment += QLatin1Char(' ');
        comment += extra;
    }
    if (!arrowText.isEmpty())
    {
        if (!comment.endsWith(QLatin1Char(' ')))
            comment += QLatin1Char(' ');
        comment += arrowText;
    }
    return comment;
}

} // namespace

namespace Scs {

QString Converter::keynodeToTypeAlias(const QString &keynode)
{
    return keynodeType(keynode);
}

QString Converter::typeAliasToKeynode(const QString &typeAlias)
{
    return typeToKeynode(typeAlias);
}

QHash<QString, QString> Converter::labelTokensFromScs(const QString &text)
{
    QHash<QString, QString> result;
    const QStringList chunks = text.split(QStringLiteral(";;"));
    const QRegExp tokenRx(QStringLiteral("^\\s*(?:@[A-Za-z_][A-Za-z0-9_]*\\s*=\\s*)?"
                                         "([A-Za-z_][A-Za-z0-9_*'^]*)"));
    const QRegExp mainRx(QStringLiteral("nrel_main_idtf\\s*:\\s*\\[([^\\]]*)\\]"));
    for (QString chunk : chunks)
    {
        // Remove leading line comments from the chunk without touching the
        // bracketed labels.
        QStringList lines = chunk.split(QLatin1Char('\n'));
        for (QString &line : lines)
        {
            const QString trimmed = line.trimmed();
            if (trimmed.startsWith(QLatin1String("//")))
                line.clear();
        }
        chunk = lines.join(QLatin1Char('\n'));
        if (tokenRx.indexIn(chunk) < 0)
            continue;
        const QString token = tokenRx.cap(1);
        int from = 0;
        while ((from = mainRx.indexIn(chunk, from)) >= 0)
        {
            const QString label = mainRx.cap(1).trimmed();
            if (!label.isEmpty() && !result.contains(label))
                result.insert(label, token);
            from += mainRx.matchedLength();
        }
    }
    return result;
}

Document Converter::parse(const QString &text)
{
    return Parser(text).document();
}

QHash<QString, QString> Converter::tokenIdtfMap(
        SCgScene *scene, const QHash<QString, QString> &labelTokens)
{
    QHash<QString, QString> result;
    if (!scene)
        return result;
    QList<SCgNode*> nodes;
    QList<SCgPair*> pairs;
    QList<SCgContour*> contours;
    for (QGraphicsItem *item : scene->items())
    {
        if (!item) continue;
        if (item->type() == SCgNode::Type)
        {
            SCgNode *node = static_cast<SCgNode*>(item);
            if (!node->isDead()) nodes.append(node);
        }
        else if (item->type() == SCgPair::Type)
        {
            SCgPair *pair = static_cast<SCgPair*>(item);
            if (!pair->isDead()) pairs.append(pair);
        }
        else if (item->type() == SCgContour::Type)
        {
            SCgContour *contour = static_cast<SCgContour*>(item);
            if (!contour->isDead()) contours.append(contour);
        }
    }
    const QSet<SCgNode*> contentTokens = contentNodesNeedingToken(nodes, pairs, contours);
    const QHash<SCgNode*, QString> keys = buildNodeKeys(nodes, labelTokens, contentTokens, 0);
    for (auto it = keys.constBegin(); it != keys.constEnd(); ++it)
        if (!result.contains(it.value()))
            result.insert(it.value(), it.key()->idtfValue());
    return result;
}

QString Converter::generate(SCgScene *scene)
{
    return generate(scene, QHash<QString, QString>());
}

QString Converter::generate(SCgScene *scene,
                            const QHash<QString, QString> &labelTokens)
{
    if (!scene)
        return QString();

    QList<SCgNode*> nodes;
    QList<SCgPair*> pairs;
    QList<SCgContour*> contours;
    for (QGraphicsItem *item : scene->items())
    {
        if (!item || !SCgObject::isSCgObjectType(item->type()))
            continue;
        SCgObject *object = static_cast<SCgObject*>(item);
        if (object->isDead())
            continue;
        if (object->type() == SCgNode::Type)
            nodes.append(static_cast<SCgNode*>(object));
        else if (object->type() == SCgPair::Type)
            pairs.append(static_cast<SCgPair*>(object));
        else if (object->type() == SCgContour::Type)
            contours.append(static_cast<SCgContour*>(object));
    }

    // Give every graph node a stable SCS token.  Identifiers that SCS would
    // merge or misparse (duplicates, empty/content nodes, leading/trailing
    // whitespace, punctuation) get a synthetic token plus a metadata comment.
    QSet<SCgNode*> preferredKeys;
    const QSet<SCgNode*> contentTokens = contentNodesNeedingToken(nodes, pairs, contours);
    const QHash<SCgNode*, QString> nodeKeys = buildNodeKeys(nodes, labelTokens,
                                                             contentTokens,
                                                             &preferredKeys);
    Q_UNUSED(preferredKeys);

    QHash<SCgContour*, QString> contourIds;
    QSet<QString> usedContourIds;
    for (SCgContour *contour : contours)
    {
        QString id = contour->idtfValue().trimmed();
        if (id.isEmpty() || id.contains(QRegExp(QStringLiteral("[\\s;|\\[\\]\\(\\)]"))))
            id = QStringLiteral("kbe_contour_%1")
                    .arg(contour->uid().toString(QUuid::WithoutBraces).left(8));
        QString candidate = id;
        int suffix = 1;
        while (usedContourIds.contains(candidate))
            candidate = QStringLiteral("%1_%2").arg(id).arg(suffix++);
        usedContourIds.insert(candidate);
        contourIds.insert(contour, candidate);
    }

    QSet<SCgObject*> referencedPairs;
    QHash<SCgPair*, int> pairRefCounts;
    for (SCgPair *pair : pairs)
    {
        if (pair->beginObject() && pair->beginObject()->type() == SCgPair::Type)
        {
            SCgPair *inner = static_cast<SCgPair*>(pair->beginObject());
            referencedPairs.insert(inner);
            pairRefCounts[inner] += 1;
        }
        if (pair->endObject() && pair->endObject()->type() == SCgPair::Type)
        {
            SCgPair *inner = static_cast<SCgPair*>(pair->endObject());
            referencedPairs.insert(inner);
            pairRefCounts[inner] += 1;
        }
    }
    // A compound pair referenced from several sentences has to be emitted
    // once as an SCS alias; otherwise each occurrence would create a separate
    // copy of the same arrow on import.
    QHash<SCgPair*, QString> pairAliases;
    int pairAliasIndex = 1;
    for (SCgPair *pair : pairs)
    {
        if (pairRefCounts.value(pair) > 1)
            pairAliases.insert(pair, QStringLiteral("kbe_pair_%1").arg(pairAliasIndex++));
    }

    QSet<SCgObject*> visiting;
    QStringList lines;

    // Emit one definition line per node.  Metadata needed to preserve exact
    // identifiers/contents is attached inline to that line, never as a block
    // of comments at the top of the document.
    for (SCgNode *node : nodes)
    {
        const QString key = nodeKeys.value(node);
        if (key.isEmpty())
            continue;
        QString keynode = typeToKeynode(node->typeAlias());
        if (keynode.isEmpty())
            keynode = QStringLiteral("sc_node");

        QString meta;
        if (contentTokens.contains(node))
        {
            meta = QStringLiteral("kbe-node uid=") +
                    node->uid().toString(QUuid::WithoutBraces) +
                    QStringLiteral(" idtf= type=") +
                    encodeMetaValue(node->typeAlias());
            const QString content = encodeNodeContentMeta(node);
            if (!content.isEmpty())
                meta += QStringLiteral(" content=") + content;
        }
        lines.append(QStringLiteral("%1 <- %2;;").arg(key, keynode) +
                     coordinateComment(QList<SCgObject*>() << node, meta));
    }

    for (SCgContour *contour : contours)
    {
        const QString id = contourIds.value(contour);
        QStringList points;
        for (const QPointF &point : contour->scenePoints())
            points.append(formatCoordinate(point));

        const QString contourMeta = QStringLiteral("kbe-contour points=") +
                points.join(QLatin1Char(';')) +
                QStringLiteral(" color=") +
                contour->color().name(QColor::HexArgb) +
                QStringLiteral(" back=") +
                contour->colorBack().name(QColor::HexArgb) +
                QStringLiteral(" uid=") +
                contour->uid().toString(QUuid::WithoutBraces);
        lines.append(QStringLiteral("%1 <- kbe_contour;;").arg(id) +
                     coordinateComment(QList<SCgObject*>() << contour,
                                       contourMeta));

        for (QGraphicsItem *childItem : contour->childItems())
        {
            if (!childItem || !SCgObject::isSCgObjectType(childItem->type()))
                continue;
            SCgObject *child = static_cast<SCgObject*>(childItem);
            if (child->isDead() || child == contour)
                continue;
            if (child->type() == SCgBus::Type ||
                child->type() == SCgPair::Type)
                continue;

            QList<SCgObject*> membershipCoordinates;
            membershipCoordinates << contour;
            QString childExpression;
            if (child->type() == SCgContour::Type)
            {
                childExpression = contourIds.value(static_cast<SCgContour*>(child));
                membershipCoordinates << child;
            }
            else
            {
                visiting.clear();
                childExpression = expressionFor(child, visiting, &referencedPairs,
                                                nodeKeys, contourIds, pairAliases, 0,
                                                &membershipCoordinates);
            }
            if (!childExpression.isEmpty())
                lines.append(QStringLiteral("%1 -> %2;;").arg(id, childExpression) +
                             coordinateComment(membershipCoordinates));
        }
    }

    for (SCgPair *pair : pairs)
    {
        const QString alias = pairAliases.value(pair);
        if (alias.isEmpty())
            continue;
        QList<SCgObject*> aliasCoordinates;
        QList<SCgPair*> aliasArrows;
        visiting.clear();
        const QString expression = pairExpression(pair, visiting, &referencedPairs,
                                                  nodeKeys, contourIds, pairAliases,
                                                  0, &aliasCoordinates, &aliasArrows);
        lines.append(QStringLiteral("@%1 = %2;;").arg(alias, expression) +
                     coordinateComment(aliasCoordinates, QString(), aliasArrows));
    }

    const auto endpoint = [](SCgObject *object) -> SCgObject* {
        if (object && object->type() == SCgBus::Type)
            return static_cast<SCgBus*>(object)->owner();
        return object;
    };

    for (SCgPair *pair : pairs)
    {
        if (referencedPairs.contains(pair))
            continue;
        if (pairAliases.contains(pair))
            continue;
        SCgObject *beginObject = endpoint(pair->beginObject());
        SCgObject *endObject = endpoint(pair->endObject());
        if (!beginObject || !endObject || beginObject == endObject)
            continue;

        const PairOp op = pairOpForType(pair->typeAlias());
        QList<SCgObject*> pairCoordinates;
        QList<SCgPair*> lineArrows;
        visiting.clear();
        const QString begin = expressionFor(beginObject, visiting,
                                            &referencedPairs, nodeKeys, contourIds,
                                            pairAliases, 0, &pairCoordinates,
                                            &lineArrows);
        visiting.clear();
        const QString end = expressionFor(endObject, visiting,
                                          &referencedPairs, nodeKeys, contourIds,
                                          pairAliases, 0, &pairCoordinates,
                                          &lineArrows);
        lineArrows.append(pair);
        lines.append(QStringLiteral("%1 %2 %3;;").arg(begin, op.op, end) +
                     coordinateComment(pairCoordinates, QString(), lineArrows));
    }

    if (lines.isEmpty())
        return QString();
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

bool Converter::apply(SCgScene *scene, const Document &document, QString *error,
                      const QHash<QString, QString> *tokenToIdtf)
{
    if (!scene)
    {
        if (error) *error = QStringLiteral("scene is null");
        return false;
    }
    QHash<QString, QString> autoTokenMap;
    if (!tokenToIdtf)
    {
        autoTokenMap = Converter::tokenIdtfMap(scene, QHash<QString, QString>());
        tokenToIdtf = &autoTokenMap;
    }
    const auto effectiveIdtf = [tokenToIdtf](const QString &idtf) -> QString {
        if (tokenToIdtf && tokenToIdtf->contains(idtf))
            return tokenToIdtf->value(idtf);
        return idtf;
    };

    QHash<QString, SCgNode*> nodesByKey;
    QHash<QString, QList<SCgNode*> > oldNodesByIdtf;
    QHash<QString, SCgNode*> oldNodesByUid;
    QSet<SCgNode*> usedNodes;
    QList<SCgNode*> oldAnonymous;
    QHash<SCgNode*, QPointF> oldNodePositions;

    for (QGraphicsItem *item : scene->items())
    {
        if (!item || item->type() != SCgNode::Type)
            continue;
        SCgNode *node = static_cast<SCgNode*>(item);
        if (node->isDead())
            continue;
        oldNodePositions.insert(node, node->scenePos());
        if (!node->uid().isNull())
            oldNodesByUid.insert(node->uid().toString(QUuid::WithoutBraces), node);
        if (!node->idtfValue().trimmed().isEmpty())
            oldNodesByIdtf[node->idtfValue()].append(node);
        else
            oldAnonymous.append(node);
        usedNodes.insert(node); // will be pruned below
    }

    // Match nodes by stable UUID first (metadata), then by identifier in
    // document order (duplicates must not collapse onto one old node), then
    // anonymous placeholders.
    QVector<SCgNode*> assignedNodes(document.nodes.size(), 0);
    QSet<SCgNode*> claimedNodes;
    for (int i = 0; i < document.nodes.size(); ++i)
    {
        const NodeSpec &spec = document.nodes.at(i);
        if (spec.uid.isEmpty())
            continue;
        const QUuid uid(spec.uid);
        if (uid.isNull())
            continue;
        SCgNode *node = oldNodesByUid.value(uid.toString(QUuid::WithoutBraces), 0);
        if (node && !claimedNodes.contains(node))
        {
            assignedNodes[i] = node;
            claimedNodes.insert(node);
        }
    }
    for (int i = 0; i < document.nodes.size(); ++i)
    {
        if (assignedNodes.at(i))
            continue;
        const NodeSpec &spec = document.nodes.at(i);
        const QString wantedIdtf = effectiveIdtf(spec.idtf);
        if (wantedIdtf.isEmpty())
            continue;
        const QList<SCgNode*> candidates = oldNodesByIdtf.value(wantedIdtf);
        for (SCgNode *candidate : candidates)
        {
            if (!candidate || claimedNodes.contains(candidate))
                continue;
            assignedNodes[i] = candidate;
            claimedNodes.insert(candidate);
            break;
        }
    }
    int anonymousIndex = 0;
    for (int i = 0; i < document.nodes.size(); ++i)
    {
        if (assignedNodes.at(i))
            continue;
        const NodeSpec &spec = document.nodes.at(i);
        if (!effectiveIdtf(spec.idtf).isEmpty())
            continue;
        while (anonymousIndex < oldAnonymous.size() &&
               claimedNodes.contains(oldAnonymous.at(anonymousIndex)))
            ++anonymousIndex;
        if (anonymousIndex < oldAnonymous.size())
        {
            SCgNode *node = oldAnonymous.at(anonymousIndex++);
            assignedNodes[i] = node;
            claimedNodes.insert(node);
        }
    }

    int autoIndex = 0;
    for (int i = 0; i < document.nodes.size(); ++i)
    {
        const NodeSpec &spec = document.nodes.at(i);
        SCgNode *node = assignedNodes.at(i);
        const bool matchedOld = node != 0;
        if (!node)
        {
            // The SCS panel takes the right half of the window; a two-column
            // layout keeps imported nodes inside the visible canvas.
            const int column = autoIndex % 2;
            const int row = autoIndex / 2;
            const QPointF pos(160 + column * 190, 120 + row * 130);
            node = scene->createSCgNode(pos);
            ++autoIndex;
            if (!spec.uid.isEmpty())
            {
                const QUuid uid(spec.uid);
                if (!uid.isNull())
                    node->setUid(uid);
            }
        }

        const QString appliedIdtf = effectiveIdtf(spec.idtf);
        const bool hadIdtf = !appliedIdtf.trimmed().isEmpty() ||
                !node->idtfValue().trimmed().isEmpty();
        node->setIdtfValue(appliedIdtf);
        QString desiredType = spec.typeAlias.isEmpty()
                ? QString::fromLatin1(kDefaultNodeType) : spec.typeAlias;
        if (spec.hasMeta && !spec.metaTypeAlias.isEmpty())
        {
            const QString metaKeynode = typeToKeynode(spec.metaTypeAlias);
            const QString metaCanonical = metaKeynode.isEmpty()
                    ? QString() : keynodeType(metaKeynode);
            if (!spec.typeSpecified || metaCanonical.isEmpty() ||
                equivalentNodeType(spec.typeAlias, metaCanonical))
                desiredType = spec.metaTypeAlias;
        }
        if (matchedOld && spec.hasMeta && !spec.typeSpecified)
        {
            // Keep the existing type when no SCS type sentence was written.
        }
        else if (matchedOld && spec.typeSpecified &&
                 equivalentNodeType(node->typeAlias(), desiredType))
        {
            // Preserve the exact legacy alias (for example
            // node/const/perm/struct) when SCS cannot distinguish it from
            // the equivalent canonical keynode alias.
        }
        else
            node->setTypeAlias(desiredType);

        if (spec.hasContent)
        {
            node->setContent(spec.mimeType.isEmpty()
                                 ? QStringLiteral("text/plain") : spec.mimeType,
                             spec.contentType == int(SCgContent::Int)
                                 ? QVariant(spec.content.toInt())
                                 : spec.contentType == int(SCgContent::Real)
                                     ? QVariant(spec.content.toDouble())
                                     : QVariant(spec.content),
                             QString(),
                             SCgContent::ContType(spec.contentType));
        }
        else if (spec.hasMeta && spec.metaHasContent)
        {
            QVariant data;
            if (spec.metaContentType == int(SCgContent::Data))
                data = QVariant(QByteArray::fromBase64(spec.metaContentData.toLatin1()));
            else if (spec.metaContentType == int(SCgContent::Int))
                data = QVariant(spec.metaContentData.toInt());
            else if (spec.metaContentType == int(SCgContent::Real))
                data = QVariant(spec.metaContentData.toDouble());
            else
                data = QVariant(spec.metaContentData);
            node->setContent(spec.metaMimeType, data, spec.metaFileName,
                             SCgContent::ContType(spec.metaContentType));
            if (spec.metaContentVisible)
                node->showContent();
            else
                node->hideContent();
        }
        else if (matchedOld && !hadIdtf)
        {
            SCgContent::ContInfo info;
            node->contentInfo(info);
            if (info.type != SCgContent::Empty)
                node->setContent(QString(), QVariant(), QString(), SCgContent::Empty);
        }
        // Named nodes with content have no SCS syntax for their content;
        // keep the existing content when the node is matched.

        nodesByKey.insert(spec.key, node);
        usedNodes.remove(node);
    }

    // Contours are represented as structure-like nodes with membership
    // edges.  Reuse existing contours by UID/idtf so their geometry and
    // nesting survive an SCS edit; otherwise create them from the metadata.
    QHash<QString, SCgContour*> contoursByKey;
    QSet<SCgContour*> usedContours;
    QList<SCgContour*> oldContours;
    QHash<QString, SCgContour*> oldContoursByUid;
    QHash<QString, SCgContour*> oldContoursByIdtf;

    for (QGraphicsItem *item : scene->items())
    {
        if (!item || item->type() != SCgContour::Type)
            continue;
        SCgContour *contour = static_cast<SCgContour*>(item);
        if (contour->isDead())
            continue;
        oldContours.append(contour);
        oldContoursByUid.insert(contour->uid().toString(QUuid::WithoutBraces), contour);
        if (!contour->idtfValue().trimmed().isEmpty())
            oldContoursByIdtf.insert(contour->idtfValue(), contour);
    }

    for (const ContourSpec &spec : document.contours)
    {
        SCgContour *contour = 0;
        if (!spec.uid.isEmpty())
            contour = oldContoursByUid.value(spec.uid, 0);
        if (!contour && !spec.idtf.isEmpty())
            contour = oldContoursByIdtf.value(spec.idtf, 0);

        if (!contour)
        {
            QVector<QPointF> points = spec.points;
            if (points.size() < 3)
            {
                points << QPointF(-80, -60) << QPointF(80, -60)
                       << QPointF(80, 60) << QPointF(-80, 60);
            }
            contour = scene->createSCgContour(points);
        }
        else if (spec.hasPoints && spec.points.size() >= 3)
            contour->setPoints(spec.points);

        if (!spec.uid.isEmpty())
            contour->setUid(QUuid(spec.uid));
        contour->setIdtfValue(spec.idtf);
        const QColor color(spec.color);
        if (color.isValid())
            contour->setColor(color);
        const QColor colorBack(spec.colorBack);
        if (colorBack.isValid())
            contour->setColorBack(colorBack);

        contoursByKey.insert(spec.key, contour);
        usedContours.insert(contour);
    }

    QHash<QString, SCgPair*> pairsByKey;
    QSet<SCgPair*> usedPairs;
    for (QGraphicsItem *item : scene->items())
        if (item && item->type() == SCgPair::Type)
            if (!static_cast<SCgPair*>(item)->isDead())
                usedPairs.insert(static_cast<SCgPair*>(item));

    // Build a lookup of existing pairs by semantic signature so bend points
    // survive an SCS edit that only changes text/identifiers.
    const auto effectiveEndpoint = [](SCgObject *object) -> SCgObject* {
        if (object && object->type() == SCgBus::Type)
            return static_cast<SCgBus*>(object)->owner();
        return object;
    };

    QHash<QString, QList<SCgPair*> > oldPairsBySignature;
    for (SCgPair *pair : usedPairs)
    {
        SCgObject *begin = effectiveEndpoint(pair->beginObject());
        SCgObject *end = effectiveEndpoint(pair->endObject());
        if (!begin || !end)
            continue;
        const QString signature = QStringLiteral("%1|%2|%3")
                .arg(reinterpret_cast<quintptr>(begin))
                .arg(reinterpret_cast<quintptr>(end))
                .arg(pairOpForType(pair->typeAlias()).op);
        oldPairsBySignature[signature].append(pair);
    }

    QSet<QString> resolving;
    std::function<SCgObject*(const QString&, QString&)> resolve =
        [&](const QString &key, QString &why) -> SCgObject*
    {
        if (nodesByKey.contains(key))
            return nodesByKey.value(key);
        if (contoursByKey.contains(key))
            return contoursByKey.value(key);
        if (pairsByKey.contains(key))
            return pairsByKey.value(key);
        if (!document.pairIndex.contains(key))
        {
            why = QStringLiteral("unknown element %1").arg(key);
            return 0;
        }
        if (resolving.contains(key))
        {
            why = QStringLiteral("cyclic compound edge %1").arg(key);
            return 0;
        }
        resolving.insert(key);
        const PairSpec &spec = document.pairs.at(document.pairIndex.value(key));
        SCgObject *begin = resolve(spec.beginKey, why);
        SCgObject *end = resolve(spec.endKey, why);
        if (!begin || !end)
        {
            resolving.remove(key);
            return 0;
        }

        const QString signature = QStringLiteral("%1|%2|%3")
                .arg(reinterpret_cast<quintptr>(begin))
                .arg(reinterpret_cast<quintptr>(end))
                .arg(pairOpForType(spec.typeAlias).op);
        SCgPair *pair = 0;
        bool created = false;
        if (oldPairsBySignature.contains(signature) &&
            !oldPairsBySignature[signature].isEmpty())
        {
            pair = oldPairsBySignature[signature].takeFirst();
            usedPairs.remove(pair);
        }
        else
        {
            pair = scene->createSCgPair(
                begin, end,
                QVector<QPointF>() << begin->scenePos() << end->scenePos());
            created = true;
        }
        const QString desiredPairType = spec.hasMeta && !spec.metaTypeAlias.isEmpty()
                ? spec.metaTypeAlias : spec.typeAlias;
        if (created || pair->typeAlias() != desiredPairType)
            pair->setTypeAlias(desiredPairType);
        if (created)
        {
            const auto middleDot = [](SCgObject *object) -> float {
                if (!object || object->type() != SCgPair::Type)
                    return 0.f;
                const int segments = static_cast<SCgPair*>(object)->points().size() - 1;
                return segments > 0 ? float(segments) / 2.f : 0.5f;
            };
            if (begin->type() == SCgPair::Type)
                pair->setBeginDot(middleDot(begin));
            if (end->type() == SCgPair::Type)
                pair->setEndDot(middleDot(end));
        }
        pairsByKey.insert(key, pair);
        resolving.remove(key);
        return pair;
    };

    for (const PairSpec &spec : document.pairs)
    {
        QString why;
        if (!resolve(spec.key, why))
        {
            if (error)
                *error = why;
            return false;
        }
    }

    // Detach old children before rebuilding membership; otherwise a contour
    // would keep objects that the text has removed.
    for (SCgContour *contour : usedContours)
    {
        const QList<QGraphicsItem*> children = contour->childItems();
        for (QGraphicsItem *childItem : children)
        {
            if (!childItem || !SCgObject::isSCgObjectType(childItem->type()))
                continue;
            static_cast<SCgObject*>(childItem)->setParentItem(0);
        }
    }

    for (const ContourSpec &spec : document.contours)
    {
        SCgContour *contour = contoursByKey.value(spec.key, 0);
        if (!contour)
            continue;
        for (const QString &childKey : spec.children)
        {
            SCgObject *child = 0;
            if (nodesByKey.contains(childKey))
                child = nodesByKey.value(childKey);
            else if (pairsByKey.contains(childKey))
                child = pairsByKey.value(childKey);
            else if (contoursByKey.contains(childKey))
                child = contoursByKey.value(childKey);
            if (child && child != contour && !child->isDead())
                child->setParentItem(contour);
        }
    }

    // If no explicit geometry was available, fit the contour around its
    // children (the original 4.x behaviour).
    for (const ContourSpec &spec : document.contours)
    {
        if (spec.hasPoints)
            continue;
        SCgContour *contour = contoursByKey.value(spec.key, 0);
        if (contour)
            contour->minimize();
    }

    if (document.contourManaged)
    {
        scene->clearSelection();
        for (SCgContour *contour : oldContours)
        {
            if (!contour || usedContours.contains(contour))
                continue;
            const QList<QGraphicsItem*> children = contour->childItems();
            for (QGraphicsItem *childItem : children)
                if (childItem && SCgObject::isSCgObjectType(childItem->type()))
                    static_cast<SCgObject*>(childItem)->setParentItem(0);
            contour->setSelected(true);
        }
        if (!scene->selectedItems().isEmpty())
            scene->deleteSelObjectsCommand(0, false);
        scene->clearSelection();
    }

    // Remove objects that are no longer present in the SCS document.  Buses
    // are left intact; contour membership above decides which nodes remain.
    // Remove stale edges first, then stale nodes.  Deleting a node cascades
    // to incident arrows; doing it in one batch could make a later command
    // operate on an already deleted arrow.
    scene->clearSelection();
    for (SCgPair *pair : usedPairs)
        pair->setSelected(true);
    if (!scene->selectedItems().isEmpty())
        scene->deleteSelObjectsCommand(0, false);
    scene->clearSelection();

    for (SCgNode *node : usedNodes)
        node->setSelected(true);
    if (!scene->selectedItems().isEmpty())
        scene->deleteSelObjectsCommand(0, false);
    scene->clearSelection();

    scene->normalizeContourHierarchy();

    // Restore node coordinates.  Inline `// kbe-coords` comments are the
    // primary source of truth; legacy `// kbe-node ... x= y=` metadata is
    // still understood when present.  When the same node is listed on several
    // lines and the user edited one of them, prefer the occurrence that
    // differs from the current scene position so both edits and reverts work.
    for (const NodeSpec &spec : document.nodes)
    {
        SCgNode *node = nodesByKey.value(spec.key, 0);
        if (!node)
            continue;
        if (spec.hasIdtfPos && spec.idtfPos >= 0 && spec.idtfPos <= 5)
            node->setIdtfPos(SCgNode::IdentifierPosition(spec.idtfPos));

        bool hasTarget = false;
        QPointF target;
        if (!spec.coordinateOccurrences.isEmpty())
        {
            if (oldNodePositions.contains(node))
            {
                const QPointF current = oldNodePositions.value(node);
                for (const QPointF &point : spec.coordinateOccurrences)
                {
                    if (QLineF(point, current).length() > 0.01)
                    {
                        target = point;
                        hasTarget = true;
                        break;
                    }
                }
                if (!hasTarget)
                {
                    target = spec.coordinateOccurrences.first();
                    hasTarget = true;
                }
            }
            else
            {
                target = spec.coordinateOccurrences.first();
                hasTarget = true;
            }
        }
        else if (spec.hasPosition)
        {
            target = spec.position;
            hasTarget = true;
        }

        if (hasTarget)
        {
            QGraphicsItem *parent = node->parentItem();
            if (parent && parent->type() == SCgContour::Type)
                node->setPos(parent->mapFromScene(target));
            else
                node->setPos(target);
        }
    }

    QHash<SCgPair*, QVector<QPointF>> targetGeometry;
    for (const PairSpec &spec : document.pairs)
    {
        SCgPair *pair = pairsByKey.value(spec.key, 0);
        if (pair && spec.hasArrowPoints && spec.arrowPoints.size() >= 2)
            targetGeometry.insert(pair, spec.arrowPoints);
    }

    // Contour membership in SCS lists nodes and nested contours; pairs are
    // emitted once in their own sentence.  Re-attach pair children to the
    // smallest contour that geometrically contains them, preserving the
    // original grouping without duplicating arrow expressions in the text.
    QList<SCgContour*> liveContours;
    QHash<SCgContour*, QPolygonF> contourPolygons;
    for (QGraphicsItem *item : scene->items())
    {
        if (!item || item->type() != SCgContour::Type)
            continue;
        SCgContour *contour = static_cast<SCgContour*>(item);
        if (contour->isDead() || contour->scenePoints().size() < 3)
            continue;
        liveContours.append(contour);
        contourPolygons.insert(contour, QPolygonF(contour->scenePoints()));
    }
    if (!liveContours.isEmpty())
    {
        for (QGraphicsItem *item : scene->items())
        {
            if (!item || item->type() != SCgPair::Type)
                continue;
            SCgPair *pair = static_cast<SCgPair*>(item);
            if (pair->isDead())
                continue;
            QVector<QPointF> geometry = targetGeometry.value(pair);
            if (geometry.isEmpty())
                geometry = pair->scenePoints();
            if (geometry.isEmpty())
                geometry.append(pair->scenePos());
            SCgContour *best = 0;
            qreal bestArea = 0;
            for (SCgContour *contour : liveContours)
            {
                const QPolygonF polygon = contourPolygons.value(contour);
                bool inside = true;
                for (const QPointF &point : geometry)
                {
                    if (!polygon.containsPoint(point, Qt::OddEvenFill))
                    {
                        inside = false;
                        break;
                    }
                }
                if (!inside)
                    continue;
                const QRectF bounds = polygon.boundingRect();
                const qreal area = qAbs(bounds.width() * bounds.height());
                if (!best || area < bestArea)
                {
                    best = contour;
                    bestArea = area;
                }
            }
            if (best)
                pair->setParentItem(best);
        }
    }

    // Restore arrow geometry in scene coordinates after contour parenting, so
    // setPoints() maps points through the final parent transform and attached
    // arrows on buses/edges keep their dots.
    for (const PairSpec &spec : document.pairs)
    {
        SCgPair *pair = pairsByKey.value(spec.key, 0);
        if (!pair || pair->isDead())
            continue;
        if (spec.hasBeginDot)
            pair->setBeginDot(spec.beginDot);
        if (spec.hasEndDot)
            pair->setEndDot(spec.endDot);
        if (spec.hasArrowPoints && spec.arrowPoints.size() >= 2)
            pair->setPoints(spec.arrowPoints);
        else if (spec.hasBeginDot || spec.hasEndDot)
            pair->positionChanged();
    }

    scene->update();
    return true;
}

} // namespace Scs
