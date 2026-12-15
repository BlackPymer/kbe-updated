/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#pragma once

#include <QObject>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;

/*! Checks the rolling GitHub release at startup and offers an in-app update. */
class UpdateChecker : public QObject
{
    Q_OBJECT
public:
    explicit UpdateChecker(QObject *parent = 0);

    //! Run a check. Automatic checks respect the "do not notify" setting.
    void check(bool manual);

private slots:
    void onReplyFinished();

private:
    struct ReleaseInfo
    {
        QString version;
        QString commit;
        QString assetName;
        QUrl assetUrl;
        QString platform;
        bool valid = false;
    };

    void requestRelease(const QUrl &url, bool fallback = true);
    void handleRelease(const QByteArray &data);
    ReleaseInfo parseRelease(const QByteArray &data) const;
    void handleResult(const ReleaseInfo &release, const QString &error);
    void showUpdateDialog(const ReleaseInfo &release);
    void launchUpdater(const ReleaseInfo &release);
    void showManualError(const QString &message);

    QNetworkAccessManager *mNetwork;
    QNetworkReply *mReply;
    bool mManual;
    bool mUsingFallback;
};

QString kbeInstallRoot();
QString kbeLocalVersion();
QString kbeLocalCommit();
