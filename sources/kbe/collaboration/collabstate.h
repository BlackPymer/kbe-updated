/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QMap>
#include <QString>

/*!
 * Document snapshot and patch helpers shared by the embedded host, the HTTP
 * client and the tests.
 *
 * A snapshot is `{format:"kbe-state", version:2, objects:[...]}` with objects
 * keyed by `uid`.  A patch is
 * `{format:"kbe-patch", version:1, added:[...], updated:[{uid,set,unset}], deleted:[...]}`.
 * Patches contain only fields that actually changed, so concurrent edits of
 * different objects or different fields of one object can be merged without
 * overwriting each other.  On the same field the patch applied last wins.
 */
namespace CollabState
{
QByteArray emptySnapshot();

bool parseSnapshot(const QByteArray &bytes, QJsonObject *root,
                   QString *error = 0);
QMap<QString, QJsonObject> objectsByUid(const QJsonObject &root);
QByteArray serializeSnapshot(const QJsonObject &root);

bool parsePatch(const QByteArray &bytes, QJsonObject *patch,
                QString *error = 0);
bool diffSnapshots(const QByteArray &baseBytes, const QByteArray &targetBytes,
                   QJsonObject *patch, QString *error = 0,
                   bool includeDeletions = true);
bool patchIsEmpty(const QJsonObject &patch);
bool applyPatch(const QByteArray &targetBytes, const QJsonObject &patch,
                QByteArray *result, QString *error = 0);
bool applyPatchBytes(const QByteArray &targetBytes, const QByteArray &patchBytes,
                     QByteArray *result, QString *error = 0);

//! Apply only the fields changed from baseline to incoming onto target.
QByteArray mergeSnapshots(const QByteArray &baselineBytes,
                          const QByteArray &incomingBytes,
                          const QByteArray &targetBytes,
                          QString *error = 0);

//! First publish from a peer without a baseline: add/overwrite its objects
//! but never delete objects that exist only in target.
QByteArray mergeFirstPublish(const QByteArray &targetBytes,
                             const QByteArray &incomingBytes,
                             QString *error = 0);
}
