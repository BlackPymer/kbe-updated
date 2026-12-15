/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "updatechecker.h"
#include "version.h"

#include <QApplication>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTimer>
#include <QUrlQuery>
#include <QVBoxLayout>

namespace {

const char kDontNotifyKey[] = "/kbe/Updates/DontNotify";

QString versionString()
{
    return QStringLiteral("%1.%2.%3").arg(MAJOR).arg(MINOR).arg(PATCH);
}

QVector<int> versionTuple(const QString &version)
{
    QVector<int> result;
    const QStringList parts = version.split(QLatin1Char('.'));
    for (int i = 0; i < 3; ++i)
    {
        int value = 0;
        if (i < parts.size())
            value = parts.at(i).toInt();
        result.append(value);
    }
    return result;
}

bool commitMatches(const QString &local, const QString &remote)
{
    const QString a = local.trimmed().toLower();
    const QString b = remote.trimmed().toLower();
    if (a.isEmpty() || b.isEmpty() || a == QLatin1String("unknown"))
        return true;
    const int length = qMin(a.size(), b.size());
    return a.left(length) == b.left(length);
}

QString currentPlatform()
{
    const QString infoPlatform = []() -> QString {
        const QString root = kbeInstallRoot();
        QFile file(QDir(root).filePath(QStringLiteral("build-info.json")));
        if (!file.open(QIODevice::ReadOnly))
            return QString();
        return QJsonDocument::fromJson(file.readAll()).object()
                .value("platform").toString();
    }();
    if (!infoPlatform.isEmpty())
        return infoPlatform;

#if defined(Q_OS_WIN)
    return QStringLiteral("windows-x86_64");
#elif defined(Q_OS_MAC)
    const QString arch = QSysInfo::currentCpuArchitecture();
    return arch.contains(QLatin1String("arm"), Qt::CaseInsensitive)
            ? QStringLiteral("macos-arm64") : QStringLiteral("macos-x86_64");
#else
    return QStringLiteral("linux-x86_64");
#endif
}

QString updaterPython(QString *prefixArg)
{
    if (prefixArg)
        prefixArg->clear();
#ifdef Q_OS_WIN
    QString pythonw = QStandardPaths::findExecutable(QStringLiteral("pythonw"));
    if (!pythonw.isEmpty())
        return pythonw;
    if (QStandardPaths::findExecutable(QStringLiteral("py")).size())
    {
        if (prefixArg)
            *prefixArg = QStringLiteral("-3");
        return QStandardPaths::findExecutable(QStringLiteral("py"));
    }
    QString python = QStandardPaths::findExecutable(QStringLiteral("python"));
    if (!python.isEmpty())
        return python;
#endif
    const QStringList names = {
        QStringLiteral("python3"), QStringLiteral("python")
    };
    for (const QString &name : names)
    {
        const QString path = QStandardPaths::findExecutable(name);
        if (!path.isEmpty())
            return path;
    }
    return QString();
}

QString readLastLogLine(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    const QStringList lines = QString::fromUtf8(file.readAll())
            .split(QLatin1Char('\n'), QString::SkipEmptyParts);
    if (lines.isEmpty())
        return QString();
    return lines.last().trimmed();
}

QString formatBytes(qint64 bytes)
{
    const double value = double(qMax<qint64>(0, bytes));
    if (bytes >= 1024 * 1024)
        return QStringLiteral("%1 MB").arg(value / (1024.0 * 1024.0), 0, 'f', 1);
    if (bytes >= 1024)
        return QStringLiteral("%1 KB").arg(value / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 B").arg(bytes);
}

struct UpdateProgress
{
    QString state;
    QString detail;
    int percent = -1;
    qint64 done = 0;
    qint64 total = 0;
};

UpdateProgress parseProgressState(const QString &line)
{
    UpdateProgress result;
    const QString trimmed = line.trimmed();
    if (trimmed.isEmpty())
        return result;
    const int space = trimmed.indexOf(QRegExp(QStringLiteral("\\s")));
    result.state = space < 0 ? trimmed : trimmed.left(space);
    result.detail = space < 0 ? QString() : trimmed.mid(space).trimmed();

    if (result.state == QLatin1String("downloading") ||
        result.state == QLatin1String("verifying"))
    {
        const QStringList fields = result.detail.split(
                    QRegExp(QStringLiteral("\\s+")), QString::SkipEmptyParts);
        // downloading <asset> <percent> <done> <total>
        if (result.state == QLatin1String("downloading") && fields.size() >= 4)
        {
            bool okPercent = false, okDone = false, okTotal = false;
            const int percent = fields.at(1).toInt(&okPercent);
            const qint64 done = fields.at(2).toLongLong(&okDone);
            const qint64 total = fields.at(3).toLongLong(&okTotal);
            if (okPercent)
                result.percent = qBound(0, percent, 100);
            if (okDone)
                result.done = qMax<qint64>(0, done);
            if (okTotal)
                result.total = qMax<qint64>(0, total);
        }
    }
    return result;
}

} // namespace

QString kbeInstallRoot()
{
    QDir dir(QCoreApplication::applicationDirPath());
#ifdef Q_OS_MAC
    if (dir.dirName() == QLatin1String("MacOS"))
    {
        QDir parent = dir;
        if (parent.cdUp() && parent.dirName() == QLatin1String("Contents"))
        {
            parent.cdUp(); // KBE Studio.app
            if (parent.dirName().endsWith(QLatin1String(".app")))
            {
                parent.cdUp();
                return parent.absolutePath();
            }
        }
    }
#endif
    return dir.absolutePath();
}

QString kbeLocalVersion()
{
    QFile file(QDir(kbeInstallRoot()).filePath(QStringLiteral("build-info.json")));
    if (file.open(QIODevice::ReadOnly))
    {
        const QString version = QJsonDocument::fromJson(file.readAll()).object()
                .value("version").toString();
        if (!version.isEmpty())
            return version;
    }
    return versionString();
}

QString kbeLocalCommit()
{
    QFile file(QDir(kbeInstallRoot()).filePath(QStringLiteral("build-info.json")));
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    return QJsonDocument::fromJson(file.readAll()).object()
            .value("commit").toString();
}

UpdateChecker::UpdateChecker(QObject *parent)
    : QObject(parent)
    , mNetwork(new QNetworkAccessManager(this))
    , mReply(0)
    , mManual(false)
    , mUsingFallback(false)
{
}

void UpdateChecker::check(bool manual)
{
    mManual = manual;
    mUsingFallback = false;

    if (!manual)
    {
        QSettings settings;
        if (settings.value(QLatin1String(kDontNotifyKey), false).toBool())
            return;
        if (qApp && (qApp->property("kbe-screenshot-mode").toBool() ||
                     qApp->property("kbe-no-update-check").toBool()))
            return;
    }

    if (mReply)
        return;
    requestRelease(QUrl(QStringLiteral(
            "https://api.github.com/repos/BlackPymer/kbe-updated/releases/tags/latest")));
}

void UpdateChecker::requestRelease(const QUrl &url, bool fallback)
{
    Q_UNUSED(fallback);
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("KBE-Studio/") + versionString());
    request.setRawHeader("Accept", "application/vnd.github+json");
    mReply = mNetwork->get(request);
    connect(mReply, &QNetworkReply::finished, this, &UpdateChecker::onReplyFinished);
}

void UpdateChecker::onReplyFinished()
{
    QNetworkReply *reply = mReply;
    mReply = 0;
    if (!reply)
        return;

    const int status = reply->attribute(
                QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray data = reply->readAll();
    const bool networkError = reply->error() != QNetworkReply::NoError;
    const QString errorString = reply->errorString();
    reply->deleteLater();

    if (!mUsingFallback && status == 404)
    {
        mUsingFallback = true;
        requestRelease(QUrl(QStringLiteral(
                "https://api.github.com/repos/BlackPymer/kbe-updated/releases/latest")),
                       false);
        return;
    }

    if (networkError || status != 200)
    {
        if (mManual)
            showManualError(tr("Could not check for updates: %1").arg(errorString));
        return;
    }

    handleRelease(data);
}

UpdateChecker::ReleaseInfo UpdateChecker::parseRelease(const QByteArray &data) const
{
    ReleaseInfo info;
    const QJsonObject root = QJsonDocument::fromJson(data).object();
    if (root.isEmpty())
        return info;

    const QString body = root.value("body").toString();
    const QRegularExpression commitRx(QStringLiteral("Commit:\\s*([0-9a-fA-F]{7,40})"));
    const QRegularExpressionMatch commitMatch = commitRx.match(body);
    if (commitMatch.hasMatch())
        info.commit = commitMatch.captured(1);

    const QString platform = currentPlatform();
    const QJsonArray assets = root.value("assets").toArray();
    QVector<int> bestVersion;
    for (const QJsonValue &value : assets)
    {
        const QJsonObject asset = value.toObject();
        const QString name = asset.value("name").toString();
        if (!name.startsWith(QLatin1String("KBE-Studio-")) ||
            !name.endsWith(QStringLiteral("-") + platform + QStringLiteral(".zip")))
            continue;
        if (QRegularExpression(QStringLiteral("-r\\d+-")).match(name).hasMatch())
            continue; // legacy updater bridge copies

        const QRegularExpression versionRx(
                    QStringLiteral("^KBE-Studio-(\\d+\\.\\d+\\.\\d+)-"));
        const QRegularExpressionMatch versionMatch = versionRx.match(name);
        if (!versionMatch.hasMatch())
            continue;
        const QString version = versionMatch.captured(1);
        const QVector<int> tuple = versionTuple(version);
        if (!info.valid || tuple > bestVersion)
        {
            bestVersion = tuple;
            info.version = version;
            info.assetName = name;
            info.assetUrl = QUrl(asset.value("browser_download_url").toString());
            info.platform = platform;
            info.valid = true;
        }
    }
    return info;
}

void UpdateChecker::handleRelease(const QByteArray &data)
{
    const ReleaseInfo release = parseRelease(data);
    if (!release.valid)
    {
        if (mManual)
            showManualError(tr("The latest release has no build for this platform."));
        return;
    }

    const QString localVersion = kbeLocalVersion();
    const QString localCommit = kbeLocalCommit();
    const QVector<int> local = versionTuple(localVersion);
    const QVector<int> remote = versionTuple(release.version);
    const bool sameVersion = local == remote;
    const bool newer = remote > local;
    const bool sameVersionNewBuild =
            sameVersion && !localCommit.isEmpty() && !release.commit.isEmpty() &&
            !commitMatches(localCommit, release.commit);

    if (!newer && !sameVersionNewBuild)
    {
        if (mManual)
            QMessageBox::information(qApp ? qApp->activeWindow() : 0,
                                     tr("Updates"),
                                     tr("You are running the latest version of KBE Studio %1.")
                                     .arg(localVersion));
        return;
    }

    showUpdateDialog(release);
}

void UpdateChecker::showManualError(const QString &message)
{
    QMessageBox::warning(qApp ? qApp->activeWindow() : 0,
                         tr("Check for updates"), message);
}

void UpdateChecker::showUpdateDialog(const ReleaseInfo &release)
{
    QSettings settings;
    QMessageBox box(qApp ? qApp->activeWindow() : 0);
    box.setIcon(QMessageBox::Information);
    box.setWindowTitle(tr("Update available"));
    box.setText(tr("KBE Studio <b>%1</b> is available.<br>"
                   "You are running version %2.")
                .arg(release.version, kbeLocalVersion()));
    box.setInformativeText(tr("The update will be downloaded and installed "
                              "automatically, then KBE will restart."));
    QPushButton *update = box.addButton(tr("Update"), QMessageBox::AcceptRole);
    update->setDefault(true);
    box.addButton(tr("Later"), QMessageBox::RejectRole);

    QCheckBox *dontNotify = new QCheckBox(tr("Don't notify me about updates"), &box);
    dontNotify->setChecked(settings.value(QLatin1String(kDontNotifyKey), false).toBool());
    box.setCheckBox(dontNotify);

    box.exec();
    settings.setValue(QLatin1String(kDontNotifyKey), dontNotify->isChecked());

    if (box.clickedButton() == update)
        launchUpdater(release);
}

void UpdateChecker::launchUpdater(const ReleaseInfo &release)
{
    const QString root = kbeInstallRoot();
    const QString script = QDir(root).filePath(QStringLiteral("tools/kbe_update.py"));
    QString prefix;
    const QString python = updaterPython(&prefix);
    if (!QFileInfo::exists(script) || python.isEmpty())
    {
        const QMessageBox::StandardButton answer =
                QMessageBox::question(qApp ? qApp->activeWindow() : 0,
                                      tr("Update"),
                                      tr("Automatic updates are not available in this build. "
                                         "Open the release page in the browser?"),
                                      QMessageBox::Yes | QMessageBox::No);
        if (answer == QMessageBox::Yes)
            QDesktopServices::openUrl(QUrl(QStringLiteral(
                    "https://github.com/BlackPymer/kbe-updated/releases/latest")));
        return;
    }

    const QString suffix = QString::number(QCoreApplication::applicationPid());
    const QString progressFile = QDir::temp().filePath(
                QStringLiteral("kbe-update-progress-%1.txt").arg(suffix));
    const QString logFile = QDir::temp().filePath(
                QStringLiteral("kbe-update-log-%1.txt").arg(suffix));
    QFile::remove(progressFile);
    QFile::remove(logFile);

    QStringList args;
    if (!prefix.isEmpty())
        args << prefix;
    args << script
         << QStringLiteral("--install-dir") << root
         << QStringLiteral("--yes")
         << QStringLiteral("--wait-pid") << suffix
         << QStringLiteral("--progress-file") << progressFile
         << QStringLiteral("--log-file") << logFile;

    qint64 pid = 0;
    if (!QProcess::startDetached(python, args, root, &pid))
    {
        QMessageBox::warning(qApp ? qApp->activeWindow() : 0,
                             tr("Update"),
                             tr("Could not start the update installer."));
        return;
    }

    QDialog progress(qApp ? qApp->activeWindow() : 0);
    progress.setWindowTitle(tr("Update KBE Studio"));
    progress.setModal(true);
    progress.setMinimumWidth(420);
    QVBoxLayout *layout = new QVBoxLayout(&progress);
    QLabel *status = new QLabel(tr("Preparing update…"), &progress);
    status->setWordWrap(true);
    QProgressBar *bar = new QProgressBar(&progress);
    bar->setRange(0, 0);
    bar->setAlignment(Qt::AlignCenter);
    bar->setTextVisible(true);
    layout->addWidget(status);
    layout->addWidget(bar);

    QTimer poll;
    poll.setInterval(150);
    QElapsedTimer elapsed;
    elapsed.start();
    QString lastState;
    bool ready = false;
    bool failed = false;
    connect(&poll, &QTimer::timeout, &progress, [&]() {
        QFile file(progressFile);
        if (file.open(QIODevice::ReadOnly))
        {
            const QString raw = QString::fromUtf8(file.readAll()).trimmed();
            if (raw.isEmpty())
                return;
            const UpdateProgress state = parseProgressState(raw);
            if (state.state == QLatin1String("error"))
            {
                failed = true;
                poll.stop();
                QMessageBox::warning(&progress, tr("Update"),
                                     state.detail.isEmpty()
                                     ? tr("Could not install the update.")
                                     : state.detail);
                progress.reject();
            }
            else if (state.state == QLatin1String("ready"))
            {
                ready = true;
                poll.stop();
                bar->setRange(0, 100);
                bar->setValue(100);
                bar->setFormat(QStringLiteral("100%"));
                status->setText(tr("Installing the update… KBE will restart now."));
                progress.accept();
            }
            else if (state.state == QLatin1String("downloading"))
            {
                const int percent = qMax(0, state.percent);
                bar->setRange(0, 100);
                bar->setValue(percent);
                bar->setFormat(QStringLiteral("%1%").arg(percent));
                QString text = tr("Downloading update %1… %2%")
                        .arg(release.version).arg(percent);
                if (state.total > 0)
                    text += tr(" (%1 of %2)")
                            .arg(formatBytes(state.done), formatBytes(state.total));
                else if (state.done > 0)
                    text += tr(" (%1 downloaded)").arg(formatBytes(state.done));
                status->setText(text);
                lastState = state.state;
            }
            else if (state.state == QLatin1String("verifying"))
            {
                bar->setRange(0, 100);
                bar->setValue(100);
                bar->setFormat(QStringLiteral("100%"));
                status->setText(tr("Verifying update checksum…"));
                lastState = state.state;
            }
            else if (state.state == QLatin1String("extracting"))
            {
                if (lastState != state.state)
                    status->setText(tr("Extracting update…"));
                bar->setRange(0, 0);
                bar->setFormat(QString());
                lastState = state.state;
            }
            else if (state.state == QLatin1String("starting") && lastState.isEmpty())
            {
                status->setText(tr("Preparing update…"));
                lastState = state.state;
            }
        }
        else if (elapsed.elapsed() > 120000)
        {
            failed = true;
            poll.stop();
            QMessageBox::warning(&progress, tr("Update"),
                                 tr("The update installer did not respond. "
                                    "Details: %1").arg(logFile));
            progress.reject();
        }
    });
    poll.start();
    const int result = progress.exec();
    poll.stop();

    if (ready && result == QDialog::Accepted)
    {
        // The updater is detached and waits for this PID; leave KBE now.
        QTimer::singleShot(0, qApp, &QCoreApplication::quit);
    }
    else if (!failed && !ready)
    {
        // Closing the progress window cancels the detached updater.
        if (pid > 0)
        {
#ifdef Q_OS_WIN
            QProcess::execute(QStringLiteral("taskkill"),
                              QStringList() << QStringLiteral("/PID")
                                            << QString::number(pid)
                                            << QStringLiteral("/F"));
#else
            QProcess::execute(QStringLiteral("kill"),
                              QStringList() << QString::number(pid));
#endif
        }
        QFile::remove(progressFile);
    }
}
