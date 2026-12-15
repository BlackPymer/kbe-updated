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

const char *const kDefaultPairType = "pair/const/pos/perm/orient/accessory";
const char *const kDefaultNodeType = "node/const/general";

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

QString keynodeType(const QString &idtf)
{
    static const QHash<QString, QString> map = {
        {"sc_node", "node/const/general"},
        {"sc_node_class", "node/const/group"},
        {"sc_node_material", "node/const/material"},
        {"sc_node_struct", "node/const/struct"},
        {"sc_node_tuple", "node/const/tuple"},
        {"sc_node_role_relation", "node/const/role"},
        {"sc_node_norole_relation", "node/const/relation"},
        {"sc_node_non_role_relation", "node/const/relation"},
        {"sc_node_abstract", "node/const/abstract"},
        {"sc_node_structure", "node/const/struct"},
        {"sc_node_superclass", "node/const/group"},
        {"sc_node_not_relation", "node/const/group"},
        {"sc_node_not_binary_tuple", "node/const/tuple"},
        {"sc_link", "node/const/general"}
    };
    return map.value(idtf);
}

QString typeToKeynode(const QString &alias)
{
    static const QHash<QString, QString> map = {
        {"node/const/general", "sc_node"},
        {"node/const/group", "sc_node_class"},
        {"node/const/material", "sc_node_material"},
        {"node/const/struct", "sc_node_struct"},
        {"node/const/tuple", "sc_node_tuple"},
        {"node/const/role", "sc_node_role_relation"},
        {"node/const/relation", "sc_node_non_role_relation"},
        {"node/const/abstract", "sc_node_abstract"}
    };
    return map.value(alias);
}

QString pairTypeFromLevel1(const QString &predicate)
{
    const QString p = predicate.section(QLatin1Char('#'), 0, 0).trimmed();
    if (p == QLatin1String("sc_edge_main") || p == QLatin1String("sc_arc_main"))
        return QString::fromLatin1(kDefaultPairType);
    if (p == QLatin1String("sc_edge_dcommon") || p == QLatin1String("sc_arc_common"))
        return QStringLiteral("pair/const/-/-/orient");
    if (p == QLatin1String("sc_edge_ucommon") || p == QLatin1String("sc_edge"))
        return QStringLiteral("pair/const/-/-/noorien");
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
        return prefix + QStringLiteral("-/-/noorien");
    // `=>`/`<=` is a common arc, while `->`/`<-` is a membership arc.
    if (base == QLatin1String("=>") || base == QLatin1String("<="))
        return prefix + QStringLiteral("-/-/orient");
    if (base == QLatin1String("->") || base == QLatin1String("<-"))
        return prefix + QStringLiteral("pos/perm/orient/accessory");
    if (base == QLatin1String("-|>") || base == QLatin1String("<|-"))
        return prefix + QStringLiteral("neg/perm/orient/accessory");
    if (base == QLatin1String("/>") || base == QLatin1String("</") ||
        base == QLatin1String("-/>") || base == QLatin1String("</-"))
        return prefix + QStringLiteral("fuz/perm/orient/accessory");
    if (base == QLatin1String("..>") || base == QLatin1String("<..") ||
        base == QLatin1String("~>") || base == QLatin1String("<~") ||
        base == QLatin1String("%>") || base == QLatin1String("<%"))
        return prefix + QStringLiteral("pos/temp/orient/accessory");
    if (base == QLatin1String("..|>") || base == QLatin1String("<|..") ||
        base == QLatin1String("~|>") || base == QLatin1String("<|~") ||
        base == QLatin1String("%|>") || base == QLatin1String("<|%"))
        return prefix + QStringLiteral("neg/temp/orient/accessory");
    if (base == QLatin1String("../>") || base == QLatin1String("</.."))
        return prefix + QStringLiteral("fuz/temp/orient/accessory");
    return prefix + QStringLiteral("pos/perm/orient/accessory");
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

class Parser
{
public:
    explicit Parser(const QString &text) : mAnon(0), mPairCounter(0)
    {
        parseMetadata(text);
        parseText(stripComments(text));
        normalizeContours();
    }

    Document document() const { return mDocument; }

private:
    Document mDocument;
    QHash<QString, Element> mAliases;
    QHash<QString, NodeMeta> mNodeMeta;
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

    void parseMetadata(const QString &text)
    {
        const QStringList lines = text.split(QLatin1Char('\n'));
        for (const QString &raw : lines)
        {
            const QString line = raw.trimmed();
            if (!line.startsWith(QLatin1String("//")))
                continue;
            if (line.contains(QLatin1String("kbe-contours-managed")))
            {
                mDocument.contourManaged = true;
                continue;
            }
            if (!line.contains(QLatin1String("kbe-contour ")) &&
                !line.contains(QLatin1String("kbe-node ")))
                continue;

            const QStringList tokens = line.mid(2).trimmed()
                    .split(QRegExp(QStringLiteral("\\s+")), QString::SkipEmptyParts);
            if (tokens.size() < 2)
                continue;

            if (tokens.at(0) == QLatin1String("kbe-node"))
            {
                NodeMeta meta;
                meta.token = decodeMetaValue(tokens.at(1));
                bool hasX = false, hasY = false;
                double x = 0.0, y = 0.0;
                for (int i = 2; i < tokens.size(); ++i)
                {
                    const QString token = tokens.at(i);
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
                if (!meta.token.isEmpty())
                {
                    mNodeMeta.insert(meta.token, meta);
                    addMetaNode(meta.token, meta);
                }
                continue;
            }

            if (tokens.at(0) != QLatin1String("kbe-contour"))
                continue;

            ContourSpec &spec = ensureContourSpec(nodeKeyForIdtf(tokens.at(1)));
            for (int i = 2; i < tokens.size(); ++i)
            {
                const QString token = tokens.at(i);
                if (token.startsWith(QLatin1String("points=")))
                {
                    const QString value = token.mid(7);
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
                    ? QStringLiteral("node/var/general") : typeAlias;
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
                suffixType = QStringLiteral("node/const/relation");
            else if (last == QLatin1Char('\'') || last == QChar(0x2019))
                suffixType = QStringLiteral("node/const/role");
            else if (last == QLatin1Char('^'))
                suffixType = QStringLiteral("node/const/group");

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

QString expressionFor(SCgObject *object, QSet<SCgObject*> &visiting,
                      QSet<SCgObject*> *referenced,
                      const QHash<SCgNode*, QString> &nodeKeys, int depth = 0);

QString pairExpression(SCgPair *pair, QSet<SCgObject*> &visiting,
                       QSet<SCgObject*> *referenced,
                       const QHash<SCgNode*, QString> &nodeKeys, int depth)
{
    if (!pair || depth > 32)
        return QStringLiteral("...");
    if (visiting.contains(pair))
        return QStringLiteral("...");
    visiting.insert(pair);

    const PairOp op = pairOpForType(pair->typeAlias());
    const QString begin = expressionFor(pair->beginObject(), visiting,
                                        referenced, nodeKeys, depth + 1);
    const QString end = expressionFor(pair->endObject(), visiting,
                                      referenced, nodeKeys, depth + 1);
    visiting.remove(pair);
    return QStringLiteral("(%1 %2 %3)").arg(begin, op.op, end);
}

QString expressionFor(SCgObject *object, QSet<SCgObject*> &visiting,
                      QSet<SCgObject*> *referenced,
                      const QHash<SCgNode*, QString> &nodeKeys, int depth)
{
    if (!object)
        return QStringLiteral("...");
    if (object->type() == SCgNode::Type)
    {
        SCgNode *node = static_cast<SCgNode*>(object);
        const QString key = nodeKeys.value(node);
        if (!key.isEmpty())
            return key;

        if (node->idtfValue().trimmed().isEmpty())
        {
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
        return node->idtfValue().trimmed();
    }
    if (object->type() == SCgPair::Type)
    {
        SCgPair *pair = static_cast<SCgPair*>(object);
        if (referenced)
            referenced->insert(pair);
        return pairExpression(pair, visiting, referenced, nodeKeys, depth);
    }
    return QStringLiteral("...");
}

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

    const QChar first = idtf.at(0);
    if (first == QLatin1Char('@') || first == QLatin1Char('_') ||
        first == QLatin1Char('.') || first == QLatin1Char('"') ||
        first == QLatin1Char('[') || first == QLatin1Char('('))
        return false;

    static const QString forbidden = QStringLiteral(";|:()[]{}<>=/\\@#\"\n\r\t");
    for (const QChar c : idtf)
        if (forbidden.contains(c))
            return false;

    const QString type = node->typeAlias();
    const bool defaultType = type.isEmpty() || type == QLatin1String(kDefaultNodeType);
    if (!defaultType && typeToKeynode(type).isEmpty())
        return false;

    const QChar last = idtf.at(idtf.size() - 1);
    if (last == QLatin1Char('*'))
    {
        if (type != QLatin1String("node/const/relation") &&
            type != QLatin1String("node/var/relation"))
            return false;
    }
    else if (last == QLatin1Char('\'') || last == QChar(0x2019))
    {
        if (type != QLatin1String("node/const/role") &&
            type != QLatin1String("node/var/role"))
            return false;
    }
    else if (last == QLatin1Char('^'))
    {
        if (type != QLatin1String("node/const/group") &&
            type != QLatin1String("node/var/group"))
            return false;
    }
    return true;
}

QString syntheticNodeToken(SCgNode *node, QSet<QString> &usedTokens)
{
    const QString base = QStringLiteral("kbe_node_%1")
            .arg(node->uid().toString(QUuid::WithoutBraces).left(8));
    QString candidate = base;
    int suffix = 2;
    while (usedTokens.contains(candidate))
        candidate = QStringLiteral("%1_%2").arg(base).arg(suffix++);
    usedTokens.insert(candidate);
    return candidate;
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

void collectCoordinateNodes(SCgObject *object, QSet<SCgObject*> &seen,
                            QStringList &coordinates)
{
    if (!object || seen.contains(object))
        return;
    seen.insert(object);

    if (object->type() == SCgNode::Type)
        coordinates.append(formatCoordinate(object->scenePos()));
    else if (object->type() == SCgPair::Type)
    {
        SCgPair *pair = static_cast<SCgPair*>(object);
        collectCoordinateNodes(pair->beginObject(), seen, coordinates);
        collectCoordinateNodes(pair->endObject(), seen, coordinates);
    }
    else if (object->type() == SCgContour::Type)
        coordinates.append(formatCoordinate(object->scenePos()));
}

QString coordinateComment(const QList<SCgObject*> &objects)
{
    QStringList coordinates;
    QSet<SCgObject*> seen;
    for (SCgObject *object : objects)
        collectCoordinateNodes(object, seen, coordinates);
    if (coordinates.isEmpty())
        return QString();
    return QStringLiteral(" // kbe-coords ") + coordinates.join(QLatin1Char(';'));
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

Document Converter::parse(const QString &text)
{
    return Parser(text).document();
}

QString Converter::generate(SCgScene *scene)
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
    QSet<QString> usedTokens;
    for (SCgNode *node : nodes)
        usedTokens.insert(node->idtfValue().trimmed());

    QHash<SCgNode*, QString> nodeKeys;
    QSet<QString> plainUsed;
    for (SCgNode *node : nodes)
    {
        if (isPlainScsNodeToken(node))
        {
            const QString idtf = node->idtfValue();
            if (!plainUsed.contains(idtf))
            {
                plainUsed.insert(idtf);
                nodeKeys.insert(node, idtf);
                continue;
            }
        }
        nodeKeys.insert(node, syntheticNodeToken(node, usedTokens));
    }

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
    for (SCgPair *pair : pairs)
    {
        if (pair->beginObject() && pair->beginObject()->type() == SCgPair::Type)
            referencedPairs.insert(pair->beginObject());
        if (pair->endObject() && pair->endObject()->type() == SCgPair::Type)
            referencedPairs.insert(pair->endObject());
    }

    QSet<SCgObject*> visiting;
    QStringList lines;
    lines.append(QStringLiteral("// kbe-contours-managed"));

    // Emit one metadata comment for every node.  Besides preserving UIDs and
    // unusual identifiers, the comment carries the scene position so a SCS
    // edit never sends vertices to default grid coordinates.
    for (SCgNode *node : nodes)
    {
        const QString key = nodeKeys.value(node);
        if (key.isEmpty())
            continue;

        const QPointF pos = node->scenePos();
        // Build by concatenation: percent-encoded identifiers contain %XX,
        // which QString::arg would misinterpret as placeholders.
        QString line = QStringLiteral("// kbe-node ") +
                encodeMetaValue(key) +
                QStringLiteral(" uid=") +
                node->uid().toString(QUuid::WithoutBraces) +
                QStringLiteral(" idtf=") +
                encodeMetaValue(node->idtfValue()) +
                QStringLiteral(" type=") +
                encodeMetaValue(node->typeAlias()) +
                QStringLiteral(" x=") +
                formatCoordinateNumber(pos.x()) +
                QStringLiteral(" y=") +
                formatCoordinateNumber(pos.y()) +
                QStringLiteral(" idtf_pos=") +
                QString::number(int(node->idtfPos()));
        const QString content = encodeNodeContentMeta(node);
        if (!content.isEmpty())
            line += QStringLiteral(" content=") + content;
        lines.append(line);
    }

    for (SCgContour *contour : contours)
    {
        const QString id = contourIds.value(contour);
        QStringList points;
        for (const QPointF &point : contour->scenePoints())
            points.append(QStringLiteral("%1,%2")
                          .arg(point.x(), 0, 'g', 12)
                          .arg(point.y(), 0, 'g', 12));

        const QPointF contourPos = contour->scenePos();
        lines.append(QStringLiteral("// kbe-contour %1 points=%2 color=%3 back=%4 uid=%5 x=%6 y=%7")
                     .arg(id,
                          points.join(QLatin1Char(';')),
                          contour->color().name(QColor::HexArgb),
                          contour->colorBack().name(QColor::HexArgb),
                          contour->uid().toString(QUuid::WithoutBraces),
                          formatCoordinateNumber(contourPos.x()),
                          formatCoordinateNumber(contourPos.y())));
        lines.append(QStringLiteral("%1 <- kbe_contour;;").arg(id) +
                     coordinateComment(QList<SCgObject*>() << contour));

        for (QGraphicsItem *childItem : contour->childItems())
        {
            if (!childItem || !SCgObject::isSCgObjectType(childItem->type()))
                continue;
            SCgObject *child = static_cast<SCgObject*>(childItem);
            if (child->isDead() || child == contour)
                continue;
            if (child->type() == SCgBus::Type)
                continue;

            QString childExpression;
            if (child->type() == SCgContour::Type)
                childExpression = contourIds.value(static_cast<SCgContour*>(child));
            else
                childExpression = expressionFor(child, visiting, &referencedPairs,
                                                nodeKeys);
            if (!childExpression.isEmpty())
                lines.append(QStringLiteral("%1 -> %2;;").arg(id, childExpression) +
                             coordinateComment(QList<SCgObject*>() << child));
        }
    }

    for (SCgNode *node : nodes)
    {
        const QString keynode = typeToKeynode(node->typeAlias());
        if (!keynode.isEmpty())
            lines.append(QStringLiteral("%1 <- %2;;")
                         .arg(nodeKeys.value(node), keynode) +
                         coordinateComment(QList<SCgObject*>() << node));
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
        SCgObject *beginObject = endpoint(pair->beginObject());
        SCgObject *endObject = endpoint(pair->endObject());
        if (!beginObject || !endObject || beginObject == endObject)
            continue;
        if (beginObject->type() == SCgContour::Type ||
            endObject->type() == SCgContour::Type)
            continue;

        const PairOp op = pairOpForType(pair->typeAlias());
        visiting.clear();
        const QString begin = expressionFor(beginObject, visiting,
                                            &referencedPairs, nodeKeys);
        const QString end = expressionFor(endObject, visiting,
                                          &referencedPairs, nodeKeys);
        lines.append(QStringLiteral("%1 %2 %3;;").arg(begin, op.op, end) +
                     coordinateComment(QList<SCgObject*>() << beginObject << endObject));
    }

    // Pairs referenced as compound endpoints are emitted in the sentence that
    // uses them; nothing else to do here.

    if (lines.isEmpty())
        return QString();
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

bool Converter::apply(SCgScene *scene, const Document &document, QString *error)
{
    if (!scene)
    {
        if (error) *error = QStringLiteral("scene is null");
        return false;
    }

    QHash<QString, SCgNode*> nodesByKey;
    QHash<QString, QList<SCgNode*> > oldNodesByIdtf;
    QHash<QString, SCgNode*> oldNodesByUid;
    QSet<SCgNode*> usedNodes;
    QList<SCgNode*> oldAnonymous;

    for (QGraphicsItem *item : scene->items())
    {
        if (!item || item->type() != SCgNode::Type)
            continue;
        SCgNode *node = static_cast<SCgNode*>(item);
        if (node->isDead())
            continue;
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
        if (spec.idtf.isEmpty())
            continue;
        const QList<SCgNode*> candidates = oldNodesByIdtf.value(spec.idtf);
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
        if (!spec.idtf.isEmpty())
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

        const bool hadIdtf = !node->idtfValue().trimmed().isEmpty();
        node->setIdtfValue(spec.idtf);
        if (matchedOld && spec.hasMeta && !spec.typeSpecified)
        {
            // Keep the existing type; unrepresentable legacy aliases are
            // not encoded as SCS keynodes.
        }
        else if (!matchedOld && spec.hasMeta && !spec.typeSpecified &&
                 !spec.metaTypeAlias.isEmpty())
        {
            node->setTypeAlias(spec.metaTypeAlias);
        }
        else
        {
            node->setTypeAlias(spec.typeAlias.isEmpty()
                               ? QString::fromLatin1(kDefaultNodeType)
                               : spec.typeAlias);
        }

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
                .arg(pair->typeAlias());
        oldPairsBySignature[signature].append(pair);
    }

    QSet<QString> resolving;
    std::function<SCgObject*(const QString&, QString&)> resolve =
        [&](const QString &key, QString &why) -> SCgObject*
    {
        if (nodesByKey.contains(key))
            return nodesByKey.value(key);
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
                .arg(spec.typeAlias);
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
        pair->setTypeAlias(spec.typeAlias);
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

    // Restore node coordinates from the per-node metadata comments.  This is
    // what makes ordinary SCS edits layout-safe; documents without these
    // comments still keep positions for nodes that can be matched by UID/idtf.
    for (const NodeSpec &spec : document.nodes)
    {
        SCgNode *node = nodesByKey.value(spec.key, 0);
        if (!node)
            continue;
        if (spec.hasIdtfPos && spec.idtfPos >= 0 && spec.idtfPos <= 5)
            node->setIdtfPos(SCgNode::IdentifierPosition(spec.idtfPos));
        if (spec.hasPosition)
        {
            QGraphicsItem *parent = node->parentItem();
            if (parent && parent->type() == SCgContour::Type)
                node->setPos(parent->mapFromScene(spec.position));
            else
                node->setPos(spec.position);
        }
    }

    scene->update();
    return true;
}

} // namespace Scs
