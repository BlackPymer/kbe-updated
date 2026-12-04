/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "scgcommandobjectdelete.h"
#include "scgobject.h"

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
    for (SCgObject *object : objects)
        if (object && !object->scene())
            delete object;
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

        if(object->scene() == mScene)
        {
            object->setParentItem(0);
            mScene->removeItem(object);
        }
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
}
