/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#pragma once

#include <QColor>
#include <QPointF>
#include <QString>

/*! A participant's pointer in a live-session document.
 *
 * Graph cursors travel in scene coordinates, so every participant sees the
 * same point regardless of zoom or scroll.  SCS cursors travel as a text
 * position because an SCS document has no geometry of its own.
 */
struct CollaborationCursor
{
    QString name;
    QColor color;
    QPointF scenePosition;
    int textPosition = -1;
    bool inText = false;
    bool visible = true;

    bool operator==(const CollaborationCursor &other) const
    {
        return name == other.name &&
               color == other.color &&
               scenePosition == other.scenePosition &&
               textPosition == other.textPosition &&
               inText == other.inText &&
               visible == other.visible;
    }
    bool operator!=(const CollaborationCursor &other) const
    {
        return !(*this == other);
    }
};
