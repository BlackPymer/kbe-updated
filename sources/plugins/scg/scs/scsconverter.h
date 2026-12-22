/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#pragma once

#include <QHash>
#include <QPointF>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

class SCgScene;

namespace Scs {

/*! A node in the text representation. */
struct NodeSpec
{
    QString key;         //!< unique key inside the document (idtf or generated)
    QString idtf;        //!< identifier written to SCg (may be empty)
    QString typeAlias;   //!< SCg node type alias
    QString content;     //!< link/string content written in the SCS text
    QString mimeType;
    int contentType;     //!< SCgContent::ContType
    bool hasContent;
    bool typeSpecified;  //!< type came from the SCS text

    // Metadata stored in a `// kbe-node ...` comment for nodes whose
    // identifier cannot be used verbatim (duplicates, empty, punctuation,
    // surrounding whitespace).
    bool hasMeta;
    QString uid;
    QString metaTypeAlias;
    bool metaHasContent;
    bool metaContentVisible;
    QString metaMimeType;
    QString metaFileName;
    QString metaContentData;
    int metaContentType;

    //! Layout stored in the `// kbe-node ... x= y= idtf_pos=` comment.
    bool hasPosition;
    QPointF position;
    bool hasIdtfPos;
    int idtfPos;
    //! Coordinates collected from inline `// kbe-coords` comments, in order
    //! of appearance.  They are the source of truth for layout edits.
    QVector<QPointF> coordinateOccurrences;

    NodeSpec()
        : contentType(0)
        , hasContent(false)
        , typeSpecified(false)
        , hasMeta(false)
        , metaHasContent(false)
        , metaContentVisible(false)
        , metaContentType(0)
        , hasPosition(false)
        , hasIdtfPos(false)
        , idtfPos(0)
    {
    }
};

/*! An edge in the text representation. */
struct PairSpec
{
    QString key;
    QString beginKey;
    QString endKey;
    QString typeAlias;
    QVector<QPointF> arrowPoints;
    bool hasArrowPoints = false;
    bool hasBeginDot = false;
    bool hasEndDot = false;
    float beginDot = 0.0f;
    float endDot = 0.0f;

    //! Exact type from a `// kbe-pair type=...` comment.  Used when the SCS
    //! operator alone cannot express the full type (meta/temp/unknown).
    bool hasMeta = false;
    QString metaTypeAlias;
};

/*! A contour represented as a structure node with membership edges. */
struct ContourSpec
{
    QString key;
    QString idtf;
    QString uid;
    QStringList children;
    QVector<QPointF> points;
    QString color;
    QString colorBack;
    bool hasPoints;
    QVector<QPointF> coordinateOccurrences;
};

/*! Parsed SCS document. */
struct Document
{
    QVector<NodeSpec> nodes;
    QVector<PairSpec> pairs;
    QVector<ContourSpec> contours;
    QStringList errors;

    QHash<QString, int> nodeIndex;
    QHash<QString, int> pairIndex;
    QHash<QString, int> contourIndex;
    QSet<QString> contourKeys;
    bool contourManaged;
};

/*! SCS <-> SCg conversion. */
class Converter
{
public:
    /*! Parse SCS level 1-4 (a practical subset of the language). */
    static Document parse(const QString &text);

    /*! Generate SCS text for the graph. */
    static QString generate(SCgScene *scene);
    /*! Generate using preferred readable tokens (label -> token) from an
     *  existing project so original identifiers survive regeneration. */
    static QString generate(SCgScene *scene,
                            const QHash<QString, QString> &labelTokens);

    /*! Merge a parsed document into an existing scene.
     *
     * Nodes are matched by identifier (positions are preserved); pairs are
     * matched by endpoints and type (bend points are preserved).  Objects
     * that cannot be represented in SCS (contours, buses) are left intact.
     */
    static bool apply(SCgScene *scene, const Document &document,
                      QString *error = 0,
                      const QHash<QString, QString> *tokenToIdtf = 0);

    /*! Extract label -> SCS identifier pairs from existing SCS text
     *  (`token => nrel_main_idtf: [label];;`). */
    static QHash<QString, QString> labelTokensFromScs(const QString &text);

    /*! Return generated SCS token -> graph identifier map for scene. */
    static QHash<QString, QString> tokenIdtfMap(
            SCgScene *scene, const QHash<QString, QString> &labelTokens);

    /*! Map an SCS type keynode (sc_node_class, ...) to an SCg type alias. */
    static QString keynodeToTypeAlias(const QString &keynode);

    /*! Map an SCg node type alias to an SCS type keynode (empty if default). */
    static QString typeAliasToKeynode(const QString &typeAlias);
};

} // namespace Scs
