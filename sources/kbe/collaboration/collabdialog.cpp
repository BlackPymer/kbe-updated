/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "collabdialog.h"

#include "apptheme.h"
#include "config.h"
#include "interfaces/editorinterface.h"
#include "collabclient.h"
#include "collabserver.h"

#include <QApplication>
#include <QClipboard>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHostAddress>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QNetworkInterface>
#include <QPushButton>
#include <QSettings>
#include <QTabWidget>
#include <QTimer>
#include <QUdpSocket>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

CollabDialog::CollabDialog(CollabServer *server, CollabClient *client,
                           EditorInterface *editor, QWidget *parent)
    : QDialog(parent)
    , mServer(server)
    , mClient(client)
    , mEditor(editor)
    , mTabs(0)
    , mHostStatus(0)
    , mCodeEdit(0)
    , mLinkEdit(0)
    , mAddressEdit(0)
    , mParticipants(0)
    , mHostButton(0)
    , mCopyButton(0)
    , mJoinAddress(0)
    , mJoinCode(0)
    , mJoinName(0)
    , mJoinButton(0)
    , mJoinStatus(0)
    , mDiscoveryList(0)
    , mDiscoverySocket(0)
    , mDiscoveryTimer(0)
{
    setWindowTitle(tr("Live session"));
    setMinimumSize(660, 620);
    resize(700, 660);
    setSizeGripEnabled(true);
    // Some Wayland compositors do not decorate transient QDialogs.  Ask for
    // explicit window controls and always provide an in-dialog Hide button.
    setWindowFlags(Qt::Window | Qt::WindowTitleHint | Qt::WindowSystemMenuHint
                   | Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint);
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(12);

    QLabel *title = new QLabel(tr("Edit the same ontology together"), this);
    title->setStyleSheet("font-size:16pt;font-weight:600;");
    QLabel *subtitle = new QLabel(
        tr("Start a session on this computer and share the link, or join a session "
           "started by somebody else. Everything runs inside KBE — no account required."), this);
    subtitle->setWordWrap(true);
    subtitle->setStyleSheet("color: palette(mid);");

    root->addWidget(title);
    root->addWidget(subtitle);

    mTabs = new QTabWidget(this);
    mTabs->addTab(createHostTab(), tr("Host a session"));
    mTabs->addTab(createJoinTab(), tr("Join a session"));
    root->addWidget(mTabs, 1);

    QHBoxLayout *footer = new QHBoxLayout;
    QLabel *footerHint = new QLabel(
        tr("Closing this window does not stop the session. Use Live → … to reopen it."),
        this);
    footerHint->setStyleSheet("color: palette(mid);");
    footerHint->setWordWrap(true);
    QPushButton *minimizeButton = new QPushButton(tr("Minimize"), this);
    minimizeButton->setMinimumWidth(100);
    QPushButton *hideButton = new QPushButton(tr("Hide window"), this);
    hideButton->setMinimumWidth(120);
    footer->addWidget(footerHint, 1);
    footer->addWidget(minimizeButton);
    footer->addWidget(hideButton);
    root->addLayout(footer);
    connect(minimizeButton, &QPushButton::clicked, this, &QWidget::showMinimized);
    connect(hideButton, &QPushButton::clicked, this, &QWidget::hide);

    connect(mServer, &CollabServer::participantsChanged,
            this, &CollabDialog::updateParticipants);
    connect(mClient, &CollabClient::participantsChanged,
            this, &CollabDialog::updateParticipants);
    connect(mClient, &CollabClient::errorOccurred, this, [this](const QString &message) {
        mJoinStatus->setText(message);
        mJoinStatus->setStyleSheet("color:#ef4444;");
    });
    connect(mClient, &CollabClient::connected, this, [this]() {
        mJoinStatus->setText(tr("Connected. Changes are synced automatically."));
        mJoinStatus->setStyleSheet("color:#22c55e;");
        mJoinButton->setText(tr("Leave"));
        updateParticipants();
    });
    connect(mClient, &CollabClient::disconnected, this, [this]() {
        mJoinStatus->setStyleSheet("color: palette(mid);");
        mJoinStatus->setText(tr("Session left."));
        mJoinButton->setText(tr("Join"));
        updateParticipants();
    });

    // LAN discovery: listen on the shared UDP port.  This is a local
    // broadcast only; no packet is sent outside the network.
    mDiscoverySocket = new QUdpSocket(this);
    if (mDiscoverySocket->bind(QHostAddress::AnyIPv4, CollabServer::discoveryPort(),
                               QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint))
    {
        connect(mDiscoverySocket, &QUdpSocket::readyRead,
                this, &CollabDialog::readDiscovery);
        mDiscoveryTimer = new QTimer(this);
        mDiscoveryTimer->setInterval(2500);
        connect(mDiscoveryTimer, &QTimer::timeout, this, &CollabDialog::refreshDiscovery);
        mDiscoveryTimer->start();
    }
    else
    {
        mDiscoverySocket->deleteLater();
        mDiscoverySocket = 0;
    }

    refresh();
}

CollabDialog::~CollabDialog()
{
}

QWidget *CollabDialog::createHostTab()
{
    QWidget *page = new QWidget(this);
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(4, 12, 4, 4);
    layout->setSpacing(12);

    QLabel *hint = new QLabel(
        tr("Your document stays on this computer. Guests receive a live copy and can edit it "
           "together with you."), page);
    hint->setWordWrap(true);
    hint->setStyleSheet("color: palette(mid);");
    layout->addWidget(hint);

    QGroupBox *sessionBox = new QGroupBox(tr("Session"), page);
    QFormLayout *form = new QFormLayout(sessionBox);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    mCodeEdit = new QLineEdit(sessionBox);
    mCodeEdit->setReadOnly(true);
    mCodeEdit->setStyleSheet("font: 700 18pt 'DejaVu Sans Mono'; letter-spacing: 5px;");
    form->addRow(tr("Party code"), mCodeEdit);

    mAddressEdit = new QLineEdit(sessionBox);
    // Editable: on a LAN the first address is fine, but for Tailscale / VPN /
    // router port-forwarding the host must be able to paste its reachable IP.
    mAddressEdit->setReadOnly(false);
    mAddressEdit->setPlaceholderText("http://100.x.x.x:47654");
    mAddressEdit->setToolTip(tr("Use the address that guests can actually reach "
                                "(LAN IP, Tailscale 100.x address, or public IP)."));
    form->addRow(tr("Address"), mAddressEdit);

    QHBoxLayout *linkRow = new QHBoxLayout;
    mLinkEdit = new QLineEdit(sessionBox);
    mLinkEdit->setReadOnly(true);
    mLinkEdit->setToolTip(tr("Generated from Address + party code"));
    mCopyButton = new QPushButton(tr("Copy link"), sessionBox);
    mCopyButton->setMinimumWidth(96);
    linkRow->addWidget(mLinkEdit, 1);
    linkRow->addWidget(mCopyButton);
    form->addRow(tr("Invite link"), linkRow);

    mHostButton = new QPushButton(tr("Start hosting"), sessionBox);
    mHostButton->setObjectName("primaryButton");
    mHostButton->setMinimumHeight(34);
    mHostButton->setDefault(true);
    form->addRow(mHostButton);

    layout->addWidget(sessionBox);

    mHostStatus = new QLabel(page);
    mHostStatus->setWordWrap(true);
    layout->addWidget(mHostStatus);

    QLabel *directNote = new QLabel(
        tr("This device is the server. Guests on the same network find the session "
           "automatically. For the internet, forward the TCP port shown in Address on "
           "your router or use your own VPN — KBE never sends documents to a cloud."),
        page);
    directNote->setWordWrap(true);
    directNote->setStyleSheet("color: palette(mid);");
    layout->addWidget(directNote);

    QLabel *participantsTitle = new QLabel(tr("Participants"), page);
    participantsTitle->setStyleSheet("font-weight:600;");
    layout->addWidget(participantsTitle);

    mParticipants = new QListWidget(page);
    mParticipants->setMaximumHeight(140);
    layout->addWidget(mParticipants);

    connect(mHostButton, &QPushButton::clicked, this, &CollabDialog::startHosting);
    connect(mCopyButton, &QPushButton::clicked, this, &CollabDialog::copyLink);
    connect(mAddressEdit, &QLineEdit::textChanged, this, [this](const QString &) {
        mLinkEdit->setText(currentLink());
        mLinkEdit->setCursorPosition(0);
    });

    return page;
}

QWidget *CollabDialog::createJoinTab()
{
    QWidget *page = new QWidget(this);
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(4, 12, 4, 4);
    layout->setSpacing(12);

    QLabel *hint = new QLabel(
        tr("Sessions found on your local network are listed below. You can also paste "
           "an invite link or enter the host address manually."), page);
    hint->setWordWrap(true);
    hint->setStyleSheet("color: palette(mid);");
    layout->addWidget(hint);

    QLabel *discoveryTitle = new QLabel(tr("Sessions on this network"), page);
    discoveryTitle->setStyleSheet("font-weight:600;");
    layout->addWidget(discoveryTitle);

    mDiscoveryList = new QListWidget(page);
    mDiscoveryList->setMaximumHeight(92);
    mDiscoveryList->setMinimumHeight(64);
    layout->addWidget(mDiscoveryList);
    connect(mDiscoveryList, &QListWidget::itemDoubleClicked,
            this, &CollabDialog::useDiscoveredSession);

    QGroupBox *joinBox = new QGroupBox(tr("Connection"), page);
    QFormLayout *form = new QFormLayout(joinBox);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    mJoinAddress = new QLineEdit(joinBox);
    mJoinAddress->setPlaceholderText("http://192.168.1.20:8765");
    form->addRow(tr("Invite link / address"), mJoinAddress);

    mJoinCode = new QLineEdit(joinBox);
    mJoinCode->setPlaceholderText("ABC123");
    form->addRow(tr("Party code"), mJoinCode);

    mJoinName = new QLineEdit(joinBox);
    QSettings settings;
    QString displayName = settings.value(Config::settingsUserName).toString();
    if (displayName.isEmpty())
        displayName = QString::fromLocal8Bit(qgetenv("USER"));
    mJoinName->setText(displayName);
    mJoinName->setPlaceholderText(tr("Your name"));
    form->addRow(tr("Display name"), mJoinName);

    mJoinButton = new QPushButton(tr("Join"), joinBox);
    mJoinButton->setObjectName("primaryButton");
    mJoinButton->setMinimumHeight(34);
    mJoinButton->setDefault(true);
    form->addRow(QString(), mJoinButton);

    layout->addWidget(joinBox);

    mJoinStatus = new QLabel(page);
    mJoinStatus->setWordWrap(true);
    layout->addWidget(mJoinStatus);
    layout->addStretch(1);

    connect(mJoinButton, &QPushButton::clicked, this, &CollabDialog::joinSession);
    connect(mJoinAddress, &QLineEdit::returnPressed, this, &CollabDialog::joinSession);
    connect(mJoinCode, &QLineEdit::returnPressed, this, &CollabDialog::joinSession);

    return page;
}

void CollabDialog::prepareJoin(const QUrl &serverUrl, const QString &code, bool autoJoin)
{
    if (mTabs)
        mTabs->setCurrentIndex(1);

    if (mJoinAddress)
        mJoinAddress->setText(serverUrl.toString());
    if (mJoinCode)
        mJoinCode->setText(code);
    if (mJoinName && mJoinName->text().isEmpty())
    {
        QSettings settings;
        mJoinName->setText(settings.value(Config::settingsUserName).toString());
    }

    if (autoJoin)
        joinSession();
}

void CollabDialog::refresh()
{
    const bool hosting = mServer->isRunning();
    mHostButton->setText(hosting ? tr("Stop hosting") : tr("Start hosting"));
    mCodeEdit->setText(mServer->code());
    mAddressEdit->setText(mServer->localUrls().value(0));
    mAddressEdit->setCursorPosition(0);

    QString link = currentLink();
    mLinkEdit->setText(link);
    mLinkEdit->setCursorPosition(0);
    mCopyButton->setEnabled(!link.isEmpty());

    if (hosting)
    {
        mHostStatus->setText(tr("Session is live. Share the link with your team."));
        mHostStatus->setStyleSheet("color:#22c55e;");
        mLinkEdit->setEnabled(true);
    }
    else
    {
        mHostStatus->setText(tr("Session is not running."));
        mHostStatus->setStyleSheet("color: palette(mid);");
    }

    if (mClient->isConnected())
    {
        mJoinButton->setText(tr("Leave"));
        mJoinStatus->setText(tr("Connected to %1").arg(mClient->serverUrl().toString()));
    }
    else
        mJoinButton->setText(tr("Join"));

    updateParticipants();
}

void CollabDialog::startHosting()
{
    if (mServer->isRunning())
    {
        stopHosting();
        return;
    }

    if (!mEditor || mEditor->serializeDocument().isEmpty())
    {
        setStatus(tr("Open a semantic graph document first."), true);
        return;
    }

    QSettings settings;
    QString displayName = settings.value(Config::settingsUserName).toString().trimmed();
    if (displayName.isEmpty())
        displayName = QString::fromLocal8Bit(qgetenv("USER")).trimmed();
    if (displayName.isEmpty())
        displayName = tr("Host");
    mServer->setLocalName(displayName);

    QString sessionName = displayName;
    const QString documentName = QFileInfo(mEditor->currentFileName()).fileName();
    if (!documentName.isEmpty())
        sessionName = sessionName.isEmpty() ? documentName
                                            : tr("%1 · %2").arg(sessionName, documentName);
    if (!sessionName.isEmpty())
        mServer->setPartyName(sessionName);

    // Prefer a stable port so a router forwarding rule keeps working between
    // sessions.  Fall back to an ephemeral port if it is already in use.
    QSettings liveSettings;
    const quint16 preferredPort = quint16(
                liveSettings.value("/kbe/Collaboration/Port", 47654).toUInt());
    QString error;
    if (!mServer->start(preferredPort, &error) &&
        !mServer->start(0, &error))
    {
        setStatus(tr("Could not start the session: %1").arg(error), true);
        return;
    }

    mServer->setEditor(mEditor);
    refresh();
    emit sessionChanged();
}

void CollabDialog::stopHosting()
{
    mServer->stop();
    refresh();
    emit sessionChanged();
}

void CollabDialog::copyLink()
{
    const QString link = currentLink();
    if (link.isEmpty())
        return;

    QApplication::clipboard()->setText(link);
    mHostStatus->setText(tr("Invite link copied to the clipboard."));
    mHostStatus->setStyleSheet("color:#22c55e;");
}

void CollabDialog::joinSession()
{
    if (mClient->isJoined())
    {
        leaveSession();
        return;
    }

    if (!mEditor)
    {
        mJoinStatus->setText(tr("Open a semantic graph document first."));
        return;
    }

    QString address = mJoinAddress->text().trimmed();
    QString code = mJoinCode->text().trimmed().toUpper();
    const QString name = mJoinName->text().trimmed();

    if (address.isEmpty())
    {
        mJoinStatus->setText(tr("Enter the host address or invite link."));
        return;
    }

    // The invite link already contains the code.
    const QUrl url = QUrl::fromUserInput(address);
    if (code.isEmpty())
    {
        const QUrlQuery query(url);
        code = query.queryItemValue("code").trimmed().toUpper();
        mJoinCode->setText(code);
    }

    if (code.isEmpty())
    {
        mJoinStatus->setText(tr("Enter the party code."));
        return;
    }

    QSettings settings;
    if (!name.isEmpty())
        settings.setValue(Config::settingsUserName, name);

    mJoinStatus->setStyleSheet("color: palette(mid);");
    mJoinStatus->setText(tr("Connecting…"));
    mJoinButton->setText(tr("Cancel"));
    emit sessionChanged();

    QString error;
    if (!mClient->join(url, code, name, mEditor, &error))
    {
        mJoinStatus->setStyleSheet("color:#ef4444;");
        mJoinStatus->setText(error);
        mJoinButton->setText(tr("Join"));
    }
}

void CollabDialog::leaveSession()
{
    mClient->leave();
    mJoinButton->setText(tr("Join"));
    mJoinStatus->setStyleSheet("color: palette(mid);");
    mJoinStatus->setText(tr("Session left."));
    emit sessionChanged();
}

void CollabDialog::updateParticipants()
{
    if (!mParticipants)
        return;

    QStringList names;
    if (mServer->isRunning())
        names.append(tr("You (host)"));
    names.append(mServer->participants());
    names.append(mClient->participants());

    if (mClient->isConnected())
        names.prepend(tr("%1 (you)").arg(mClient->userName()));

    names.removeDuplicates();
    names.sort(Qt::CaseInsensitive);

    mParticipants->clear();
    for (const QString &name : names)
        mParticipants->addItem(name);

    if (names.isEmpty())
        mParticipants->addItem(tr("Nobody has joined yet."));
}

void CollabDialog::readDiscovery()
{
    if (!mDiscoverySocket)
        return;

    while (mDiscoverySocket->hasPendingDatagrams())
    {
        QByteArray datagram;
        datagram.resize(int(mDiscoverySocket->pendingDatagramSize()));
        QHostAddress sender;
        quint16 senderPort = 0;
        mDiscoverySocket->readDatagram(datagram.data(), datagram.size(), &sender, &senderPort);

        const QJsonObject beacon = QJsonDocument::fromJson(datagram).object();
        if (beacon.value("kbe").toInt() != 2)
            continue;

        const int serverPort = beacon.value("port").toInt();
        if (serverPort <= 0)
            continue;

        // Do not list our own hosted session (same port *and* a local
        // address).  Multiple hosts on a LAN may share the default port.
        if (mServer->isRunning() && serverPort == int(mServer->port()))
        {
            bool localSender = sender.isLoopback() ||
                    sender == QHostAddress::LocalHost ||
                    sender == QHostAddress::LocalHostIPv6;
            if (!localSender)
            {
                for (const QHostAddress &address : QNetworkInterface::allAddresses())
                {
                    if (address == sender)
                    {
                        localSender = true;
                        break;
                    }
                }
            }
            if (localSender)
                continue;
        }

        // The same host can be seen from several interfaces.  De-duplicate by
        // host name + port + code and trust the address chosen by the host.
        const QString advertised = beacon.value("address").toString();
        const QString key = QString("%1|%2|%3")
                .arg(beacon.value("host").toString(), QString::number(serverPort),
                     beacon.value("code").toString());
        QJsonObject stored = beacon;
        stored["_address"] = advertised.isEmpty() ? sender.toString() : advertised;
        mDiscovered[key] = stored;
        mDiscoverySeen[key] = QDateTime::currentDateTimeUtc();
    }

    refreshDiscovery();
}

void CollabDialog::refreshDiscovery()
{
    if (!mDiscoveryList)
        return;

    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (auto it = mDiscoverySeen.begin(); it != mDiscoverySeen.end(); )
    {
        if (it.value().secsTo(now) > 8)
        {
            mDiscovered.remove(it.key());
            it = mDiscoverySeen.erase(it);
        }
        else
            ++it;
    }

    const QString selectedKey = mDiscoveryList->currentItem()
            ? mDiscoveryList->currentItem()->data(Qt::UserRole + 2).toString()
            : QString();

    mDiscoveryList->clear();
    for (auto it = mDiscovered.constBegin(); it != mDiscovered.constEnd(); ++it)
    {
        const QJsonObject beacon = it.value();
        const int serverPort = beacon.value("port").toInt();
        const QString host = beacon.value("_address").toString(it.key().section(':', 0, -2));
        const QString urlHost = host.contains(':') ? QString("[%1]").arg(host) : host;
        const QString url = QString("http://%1:%2").arg(urlHost).arg(serverPort);
        const QString name = beacon.value("name").toString(tr("KBE session"));
        const QString code = beacon.value("code").toString();

        QListWidgetItem *item = new QListWidgetItem(
            QString("%1  —  %2:%3  ·  %4").arg(name, host).arg(serverPort).arg(code),
            mDiscoveryList);
        item->setData(Qt::UserRole, url);
        item->setData(Qt::UserRole + 1, code);
        item->setData(Qt::UserRole + 2, it.key());
        item->setToolTip(tr("Double-click to join %1").arg(name));
        if (it.key() == selectedKey)
            mDiscoveryList->setCurrentItem(item);
    }

    if (mDiscoveryList->count() == 0)
    {
        QListWidgetItem *item = new QListWidgetItem(
            tr("No sessions found yet. Ask the host to start one on the same network."),
            mDiscoveryList);
        item->setFlags(Qt::NoItemFlags);
    }
}

void CollabDialog::useDiscoveredSession(QListWidgetItem *item)
{
    if (!item)
        return;

    const QString url = item->data(Qt::UserRole).toString();
    const QString code = item->data(Qt::UserRole + 1).toString();
    if (url.isEmpty() || code.isEmpty())
        return;

    mJoinAddress->setText(url);
    mJoinCode->setText(code);
    joinSession();
}

void CollabDialog::setStatus(const QString &text, bool error)
{
    mHostStatus->setText(text);
    mHostStatus->setStyleSheet(error ? "color:#ef4444;" : "color: palette(mid);");
}

QString CollabDialog::currentLink() const
{
    if (!mServer->isRunning())
        return QString();

    QString base = mAddressEdit ? mAddressEdit->text().trimmed() : QString();
    if (base.isEmpty())
        base = mServer->localUrls().value(0);
    if (base.isEmpty())
        return QString();

    if (!base.contains("://"))
        base.prepend("http://");

    // Normalise a pasted join link down to its origin.
    const QUrl parsed(base);
    if (parsed.isValid() && !parsed.host().isEmpty())
    {
        QUrl origin = parsed;
        origin.setPath(QString());
        origin.setQuery(QString());
        origin.setFragment(QString());
        base = origin.toString(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment);
        if (!base.endsWith('/'))
            base += '/';
        base.chop(1);
    }

    return QString("%1/join?code=%2").arg(base, mServer->code());
}
