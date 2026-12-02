/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "scgcommandchangeincedentobject.h"

SCgCommandChangeIncedentObject::SCgCommandChangeIncedentObject(SCgScene* scene,
                                                                SCgPointObject* obj,
                                                                SCgPointObject::IncidentRole role,
                                                                SCgObject* newObj,
                                                                const QPointF& newPoint,
                                                                QUndoCommand* parent):
                                            SCgBaseCommand(scene, obj, parent),
                                            mRole(role),
                                            mOldObject(obj->objectWithRole(role)),
                                            mNewObject(newObj),
                                            mNewPoint(newPoint)
{
    setText(QObject::tr("Change incident object"));
    Q_ASSERT(obj);
    const int pointCount = obj->points().size();
    const int i = role == SCgPointObject::IncidentBegin ? 1 : pointCount - 1;
    if (i >= 0 && i < pointCount)
    {
        if (mOldObject && !mOldObject->isDead())
            mOldPoint = obj->mapFromScene(mOldObject->cross(obj->mapToScene(obj->pointAt(i)), obj->dotAtRole(role)));
        else
            mOldPoint = obj->pointAt(role == SCgPointObject::IncidentBegin ? 0 : i);
    }
    else
        mOldPoint = obj->pointAt(0);
}

SCgCommandChangeIncedentObject::~SCgCommandChangeIncedentObject()
{

}

void SCgCommandChangeIncedentObject::redo()
{
    static_cast<SCgPointObject*>(mObject)->changeIncidentObject(mNewObject, mNewPoint, mRole);
    SCgBaseCommand::redo();
}

void SCgCommandChangeIncedentObject::undo()
{
    SCgBaseCommand::undo();
    static_cast<SCgPointObject*>(mObject)->changeIncidentObject(mOldObject, mOldPoint, mRole);
}

