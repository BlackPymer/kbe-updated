/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "scgcommandobjectdelete.h"
#include "scgobject.h"

#include <QSet>

SCgCommandObjectDelete::SCgCommandObjectDelete(SCgScene *scene,
                                               SCgObject *object,
                                               QUndoCommand *parent)
        : SCgBaseCommand(scene, object, parent)
{
    setText(QObject::tr("Delete object"));
}

SCgCommandObjectDelete::~SCgCommandObjectDelete()
{
    // Undo stack is being destroyed: objects removed from the scene are not
    // owned by anybody anymore.  Objects returned to the scene are owned by
    // the scene and must not be deleted here.
    const auto objects = mDelList;
    QSet<SCgObject*> destroyed;
    for (SCgObject *object : objects)
    {
        if (!object || destroyed.contains(object))
            continue;
        if (!object->scene())
        {
            destroyed.insert(object);
            delete object;
        }
    }
}

void SCgCommandObjectDelete::redo()
{
    // A node deletion cascades to incident arrows.  When several selected
    // objects are deleted as one batch, a later command may refer to an
    // object already removed by an earlier one.
    if (!mObject || mObject->isDead())
        return;

    mDelList.clear();
    mParents.clear();

    mObject->del(mDelList);

    QList<SCgObject*>::iterator it;
    for (it = mDelList.begin(); it != mDelList.end(); ++it)
    {
        SCgObject *object = *it;
        QGraphicsItem *parent = object->parentItem();

        mParents[object] = parent;

        // Always detach from a parent item (for example a contour), even if
        // the item's scene was already cleared.  Otherwise deleting the
        // parent later would delete the child as a QGraphicsItem child and
        // the command destructor would try to delete the same object again.
        if (parent)
            object->setParentItem(0);
        if (object->scene() == mScene)
            mScene->removeItem(object);
    }

    SCgBaseCommand::redo();
}
//back
void SCgCommandObjectDelete::undo()
{
    SCgBaseCommand::undo();

    QList<SCgObject*>::iterator it;
    for (it = mDelList.begin(); it != mDelList.end(); ++it)
    {
        SCgObject *object = *it;
        if(!object->parentItem())
        {
            QGraphicsItem *parent = mParents[object];

            object->undel(mScene);

            object->setParentItem(parent);
        }
    }

    // Re-fit lines after all endpoints have been restored.
    for (SCgObject *object : mDelList)
        if (object && !object->isDead())
            object->positionChanged();

    // The objects are back in the scene, which owns them again.  Forget the
    // detached-object list so a later delete command (or SCS re-apply) can
    // safely remove the same object without this command double-deleting it
    // when the undo stack is cleared.  redo() rebuilds both lists.
    mDelList.clear();
    mParents.clear();
}
