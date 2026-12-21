/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "collabstate.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonValue>
#include <QSet>

namespace CollabState
{

namespace
{

bool fail(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}

bool readRoot(const QByteArray &bytes, QJsonObject *root, QString *error)
{
    if (bytes.trimmed().isEmpty())
    {
        if (root)
        {
            root->insert(QStringLiteral("format"), QStringLiteral("kbe-state"));
            root->insert(QStringLiteral("version"), 2);
            root->insert(QStringLiteral("objects"), QJsonArray());
        }
        return true;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return fail(error, QStringLiteral("Malformed snapshot: %1")
                    .arg(parseError.errorString()));

    const QJsonObject object = document.object();
    if (object.value(QStringLiteral("format")).toString() != QStringLiteral("kbe-state"))
        return fail(error, QStringLiteral("Unsupported snapshot format"));
    if (object.value(QStringLiteral("version")).toInt() != 2)
        return fail(error, QStringLiteral("Unsupported snapshot version"));
    if (!object.value(QStringLiteral("objects")).isArray())
        return fail(error, QStringLiteral("Unsupported collaboration snapshot"));

    for (const QJsonValue &value : object.value(QStringLiteral("objects")).toArray())
    {
        if (!value.isObject())
            return fail(error, QStringLiteral("Malformed snapshot: objects must be JSON objects"));
        const QJsonValue uid = value.toObject().value(QStringLiteral("uid"));
        if (!uid.isUndefined() && !uid.isString())
            return fail(error, QStringLiteral("Malformed snapshot: object uid must be a string"));
    }

    if (root)
        *root = object;
    return true;
}

bool validStringArray(const QJsonValue &value, const QString &field,
                      QJsonArray *result, QString *error)
{
    if (value.isUndefined())
    {
        if (result)
            *result = QJsonArray();
        return true;
    }
    if (!value.isArray())
        return fail(error, QStringLiteral("Invalid patch: %1 must be an array").arg(field));

    QJsonArray array;
    for (const QJsonValue &item : value.toArray())
    {
        if (!item.isString())
            return fail(error, QStringLiteral("Invalid patch: %1 entries must be strings").arg(field));
        array.append(item);
    }
    if (result)
        *result = array;
    return true;
}

} // namespace

QByteArray emptySnapshot()
{
    QJsonObject root;
    root.insert(QStringLiteral("format"), QStringLiteral("kbe-state"));
    root.insert(QStringLiteral("version"), 2);
    root.insert(QStringLiteral("objects"), QJsonArray());
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

bool parseSnapshot(const QByteArray &bytes, QJsonObject *root, QString *error)
{
    return readRoot(bytes, root, error);
}

QMap<QString, QJsonObject> objectsByUid(const QJsonObject &root)
{
    QMap<QString, QJsonObject> result;
    const QJsonArray objects = root.value(QStringLiteral("objects")).toArray();
    for (const QJsonValue &value : objects)
    {
        const QJsonObject object = value.toObject();
        const QString uid = object.value(QStringLiteral("uid")).toString();
        if (!uid.isEmpty())
            result.insert(uid, object);
    }
    return result;
}

QByteArray serializeSnapshot(const QJsonObject &root)
{
    const QMap<QString, QJsonObject> objects = objectsByUid(root);
    QJsonObject normalized = root;
    normalized.insert(QStringLiteral("format"), QStringLiteral("kbe-state"));
    normalized.insert(QStringLiteral("version"), 2);

    QJsonArray array;
    for (auto it = objects.constBegin(); it != objects.constEnd(); ++it)
        array.append(it.value());
    normalized.insert(QStringLiteral("objects"), array);
    return QJsonDocument(normalized).toJson(QJsonDocument::Compact);
}

bool parsePatch(const QByteArray &bytes, QJsonObject *patch, QString *error)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return fail(error, QStringLiteral("Invalid patch: %1").arg(parseError.errorString()));

    const QJsonObject object = document.object();
    if (object.contains(QStringLiteral("format")) &&
        object.value(QStringLiteral("format")).toString() != QStringLiteral("kbe-patch"))
        return fail(error, QStringLiteral("Unsupported patch format"));
    if (object.contains(QStringLiteral("version")) &&
        object.value(QStringLiteral("version")).toInt() != 1)
        return fail(error, QStringLiteral("Unsupported patch version"));

    QJsonArray array;
    if (!validStringArray(object.value(QStringLiteral("deleted")),
                          QStringLiteral("deleted"), &array, error))
        return false;

    const QJsonValue addedValue = object.value(QStringLiteral("added"));
    if (!addedValue.isUndefined() && !addedValue.isArray())
        return fail(error, QStringLiteral("Invalid patch: added must be an array"));
    for (const QJsonValue &value : addedValue.toArray())
    {
        if (!value.isObject())
            return fail(error, QStringLiteral("Invalid patch: added objects must be JSON objects"));
        const QString uid = value.toObject().value(QStringLiteral("uid")).toString();
        if (uid.isEmpty())
            return fail(error, QStringLiteral("Invalid patch: added object has no uid"));
    }

    const QJsonValue updatedValue = object.value(QStringLiteral("updated"));
    if (!updatedValue.isUndefined() && !updatedValue.isArray())
        return fail(error, QStringLiteral("Invalid patch: updated must be an array"));
    for (const QJsonValue &value : updatedValue.toArray())
    {
        if (!value.isObject())
            return fail(error, QStringLiteral("Invalid patch: update entries must be JSON objects"));
        const QJsonObject change = value.toObject();
        if (change.value(QStringLiteral("uid")).toString().isEmpty())
            return fail(error, QStringLiteral("Invalid patch: update entry has no uid"));
        if (change.contains(QStringLiteral("set")) &&
            !change.value(QStringLiteral("set")).isObject())
            return fail(error, QStringLiteral("Invalid patch: set must be a JSON object"));
        QJsonArray unset;
        if (!validStringArray(change.value(QStringLiteral("unset")),
                              QStringLiteral("unset"), &unset, error))
            return false;
    }

    if (patch)
        *patch = object;
    return true;
}

bool diffSnapshots(const QByteArray &baseBytes, const QByteArray &targetBytes,
                   QJsonObject *patch, QString *error, bool includeDeletions)
{
    QJsonObject baseRoot;
    QJsonObject targetRoot;
    if (!readRoot(baseBytes, &baseRoot, error))
        return false;
    if (!readRoot(targetBytes, &targetRoot, error))
        return false;

    const QMap<QString, QJsonObject> baseObjects = objectsByUid(baseRoot);
    const QMap<QString, QJsonObject> targetObjects = objectsByUid(targetRoot);

    QJsonArray added;
    QJsonArray updated;
    QJsonArray deleted;

    for (auto it = targetObjects.constBegin(); it != targetObjects.constEnd(); ++it)
    {
        const QString &uid = it.key();
        const QJsonObject &targetObject = it.value();
        if (!baseObjects.contains(uid))
        {
            added.append(targetObject);
            continue;
        }

        const QJsonObject baseObject = baseObjects.value(uid);
        QJsonObject set;
        QJsonArray unset;

        for (auto field = targetObject.constBegin(); field != targetObject.constEnd(); ++field)
        {
            if (field.key() == QStringLiteral("uid"))
                continue;
            if (!baseObject.contains(field.key()) ||
                baseObject.value(field.key()) != field.value())
                set.insert(field.key(), field.value());
        }
        for (auto field = baseObject.constBegin(); field != baseObject.constEnd(); ++field)
        {
            if (field.key() == QStringLiteral("uid"))
                continue;
            if (!targetObject.contains(field.key()))
                unset.append(field.key());
        }

        if (!set.isEmpty() || !unset.isEmpty())
        {
            QJsonObject change;
            change.insert(QStringLiteral("uid"), uid);
            if (!set.isEmpty())
                change.insert(QStringLiteral("set"), set);
            if (!unset.isEmpty())
                change.insert(QStringLiteral("unset"), unset);
            updated.append(change);
        }
    }

    if (includeDeletions)
    {
        for (auto it = baseObjects.constBegin(); it != baseObjects.constEnd(); ++it)
            if (!targetObjects.contains(it.key()))
                deleted.append(it.key());
    }

    QJsonObject result;
    result.insert(QStringLiteral("format"), QStringLiteral("kbe-patch"));
    result.insert(QStringLiteral("version"), 1);
    result.insert(QStringLiteral("added"), added);
    result.insert(QStringLiteral("updated"), updated);
    result.insert(QStringLiteral("deleted"), deleted);
    if (patch)
        *patch = result;
    return true;
}

bool patchIsEmpty(const QJsonObject &patch)
{
    return patch.value(QStringLiteral("added")).toArray().isEmpty() &&
           patch.value(QStringLiteral("updated")).toArray().isEmpty() &&
           patch.value(QStringLiteral("deleted")).toArray().isEmpty();
}

bool applyPatch(const QByteArray &targetBytes, const QJsonObject &patch,
                QByteArray *result, QString *error)
{
    if (patch.contains(QStringLiteral("format")) &&
        patch.value(QStringLiteral("format")).toString() != QStringLiteral("kbe-patch"))
        return fail(error, QStringLiteral("Unsupported patch format"));
    if (patch.contains(QStringLiteral("version")) &&
        patch.value(QStringLiteral("version")).toInt() != 1)
        return fail(error, QStringLiteral("Unsupported patch version"));

    QJsonObject targetRoot;
    if (!readRoot(targetBytes, &targetRoot, error))
        return false;

    QJsonArray deleted;
    QJsonArray added;
    QJsonArray updated;
    if (!validStringArray(patch.value(QStringLiteral("deleted")),
                          QStringLiteral("deleted"), &deleted, error))
        return false;

    const QJsonValue addedValue = patch.value(QStringLiteral("added"));
    if (!addedValue.isUndefined() && !addedValue.isArray())
        return fail(error, QStringLiteral("Invalid patch: added must be an array"));
    added = addedValue.toArray();

    const QJsonValue updatedValue = patch.value(QStringLiteral("updated"));
    if (!updatedValue.isUndefined() && !updatedValue.isArray())
        return fail(error, QStringLiteral("Invalid patch: updated must be an array"));
    updated = updatedValue.toArray();

    QMap<QString, QJsonObject> objects = objectsByUid(targetRoot);

    for (const QJsonValue &value : deleted)
    {
        const QString uid = value.toString();
        if (!uid.isEmpty())
            objects.remove(uid);
    }

    for (const QJsonValue &value : added)
    {
        if (!value.isObject())
            return fail(error, QStringLiteral("Invalid patch: added objects must be JSON objects"));
        const QJsonObject object = value.toObject();
        const QString uid = object.value(QStringLiteral("uid")).toString();
        if (uid.isEmpty())
            return fail(error, QStringLiteral("Invalid patch: added object has no uid"));
        objects.insert(uid, object);
    }

    for (const QJsonValue &value : updated)
    {
        if (!value.isObject())
            return fail(error, QStringLiteral("Invalid patch: update entries must be JSON objects"));
        const QJsonObject change = value.toObject();
        const QString uid = change.value(QStringLiteral("uid")).toString();
        if (uid.isEmpty())
            return fail(error, QStringLiteral("Invalid patch: update entry has no uid"));

        if (!objects.contains(uid))
            continue; // concurrently deleted: deletion wins

        QJsonObject merged = objects.value(uid);
        const QJsonValue setValue = change.value(QStringLiteral("set"));
        if (!setValue.isUndefined())
        {
            if (!setValue.isObject())
                return fail(error, QStringLiteral("Invalid patch: set must be a JSON object"));
            const QJsonObject fields = setValue.toObject();
            for (auto it = fields.constBegin(); it != fields.constEnd(); ++it)
            {
                if (it.key() == QStringLiteral("uid"))
                    continue;
                merged.insert(it.key(), it.value());
            }
        }
        const QJsonValue unsetValue = change.value(QStringLiteral("unset"));
        if (!unsetValue.isUndefined())
        {
            if (!unsetValue.isArray())
                return fail(error, QStringLiteral("Invalid patch: unset must be an array"));
            for (const QJsonValue &key : unsetValue.toArray())
            {
                if (!key.isString())
                    return fail(error, QStringLiteral("Invalid patch: unset entries must be strings"));
                if (key.toString() == QStringLiteral("uid"))
                    continue;
                merged.remove(key.toString());
            }
        }
        objects.insert(uid, merged);
    }

    QJsonObject root = targetRoot;
    root.insert(QStringLiteral("format"), QStringLiteral("kbe-state"));
    root.insert(QStringLiteral("version"), 2);
    QJsonArray array;
    for (auto it = objects.constBegin(); it != objects.constEnd(); ++it)
        array.append(it.value());
    root.insert(QStringLiteral("objects"), array);

    if (result)
        *result = QJsonDocument(root).toJson(QJsonDocument::Compact);
    return true;
}

bool applyPatchBytes(const QByteArray &targetBytes, const QByteArray &patchBytes,
                     QByteArray *result, QString *error)
{
    QJsonObject patch;
    if (!parsePatch(patchBytes, &patch, error))
        return false;
    return applyPatch(targetBytes, patch, result, error);
}

QByteArray mergeSnapshots(const QByteArray &baselineBytes,
                          const QByteArray &incomingBytes,
                          const QByteArray &targetBytes,
                          QString *error)
{
    QJsonObject patch;
    if (!diffSnapshots(baselineBytes, incomingBytes, &patch, error, true))
        return QByteArray();

    QByteArray merged;
    if (!applyPatch(targetBytes, patch, &merged, error))
        return QByteArray();
    return merged;
}

QByteArray mergeFirstPublish(const QByteArray &targetBytes,
                             const QByteArray &incomingBytes,
                             QString *error)
{
    QJsonObject patch;
    if (!diffSnapshots(emptySnapshot(), incomingBytes, &patch, error, false))
        return QByteArray();

    QByteArray merged;
    if (!applyPatch(targetBytes, patch, &merged, error))
        return QByteArray();
    return merged;
}

} // namespace CollabState
