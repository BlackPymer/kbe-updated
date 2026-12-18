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
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QNetworkAccessManager>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QSettings>
#include <QShowEvent>
#include <QTabWidget>
#include <QTimer>
#include <QUdpSocket>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

namespace {

QString normalizedBase(const QString &value)
{
    QString base = value.trimmed();
    while (base.endsWith(QLatin1Char('/')))
        base.chop(1);
    return base;
}

} // namespace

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
    , mHostLocked(0)
    , mHostPassword(0)
    , mParticipants(0)
    , mHostButton(0)
    , mCopyButton(0)
    , mDisplayName(0)
    , mCloudPassword(0)
    , mHostMode(0)
    , mHostModeHint(0)
    , mCloudRoomsList(0)
    , mCloudStatus(0)
    , mCloudRefreshButton(0)
    , mCloudJoinButton(0)
    , mCloudNetwork(new QNetworkAccessManager(this))
    , mCloudRoomsTimer(new QTimer(this))
    , mCloudRoomsReply(0)
    , mCloudAvailable(false)
    , mCloudHosted(false)
    , mCloudJoinedAsGuest(false)
    , mJoinAddress(0)
    , mJoinCode(0)
    , mJoinPassword(0)
    , mJoinButton(0)
    , mJoinStatus(0)
    , mDiscoveryList(0)
    , mDiscoverySocket(0)
    , mDiscoveryTimer(0)
{
    setWindowTitle(tr("Live session"));
    setMinimumSize(700, 700);
    resize(760, 760);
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
        tr("Start a cloud room, join a room on this network, or use a direct "
           "invite link. Share the same ontology in real time."), this);
    subtitle->setWordWrap(true);
    subtitle->setStyleSheet("color: palette(mid);");

    root->addWidget(title);
    root->addWidget(subtitle);

    QHBoxLayout *nameRow = new QHBoxLayout;
    QLabel *nameLabel = new QLabel(tr("Display name:"), this);
    mDisplayName = new QLineEdit(this);
    QSettings nameSettings;
    QString defaultName = nameSettings.value(Config::settingsUserName).toString();
    if (defaultName.isEmpty())
        defaultName = QString::fromLocal8Bit(qgetenv("USER"));
    mDisplayName->setText(defaultName);
    mDisplayName->setPlaceholderText(tr("Your name"));
    nameRow->addWidget(nameLabel);
    nameRow->addWidget(mDisplayName, 1);
    root->addLayout(nameRow);

    mTabs = new QTabWidget(this);
    mTabs->addTab(createHostTab(), tr("Host a session"));
    mTabs->addTab(createCloudTab(), tr("Join cloud room"));
    mTabs->addTab(createJoinTab(), tr("Local sessions"));
    root->addWidget(mTabs, 1);

    mCloudRoomsTimer->setInterval(4000);
    connect(mCloudRoomsTimer, &QTimer::timeout,
            this, &CollabDialog::refreshCloudRooms);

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
        if (mCloudJoinedAsGuest)
            setCloudStatus(message, true);
    });
    connect(mClient, &CollabClient::authFailed, this, [this](const QString &) {
        mJoinButton->setText(tr("Join"));
        if (mCloudJoinedAsGuest)
        {
            mCloudJoinedAsGuest = false;
            mCloudRoomCode.clear();
            mCloudJoinButton->setText(tr("Join selected room"));
        }
    });
    connect(mClient, &CollabClient::connected, this, [this]() {
        mJoinStatus->setText(tr("Connected. Changes are synced automatically."));
        mJoinStatus->setStyleSheet("color:#22c55e;");
        mJoinButton->setText(tr("Leave"));
        if (mCloudJoinedAsGuest)
        {
            setCloudStatus(tr("Connected to cloud room %1.").arg(mCloudRoomCode), false);
            mCloudJoinButton->setText(tr("Leave"));
        }
        updateParticipants();
    });
    connect(mClient, &CollabClient::disconnected, this, [this]() {
        mJoinStatus->setStyleSheet("color: palette(mid);");
        mJoinStatus->setText(tr("Session left."));
        mJoinButton->setText(tr("Join"));
        if (mCloudJoinedAsGuest)
        {
            mCloudJoinedAsGuest = false;
            mCloudRoomCode.clear();
            mCloudJoinButton->setText(tr("Join selected room"));
            setCloudStatus(tr("Cloud room left."), false);
        }
        if (mCloudHosted)
        {
            mCloudHosted = false;
            if (!mCloudRoomCode.isEmpty())
            {
                const QString code = mCloudRoomCode;
                QNetworkRequest request(QUrl(cloudRelayUrl() +
                        QStringLiteral("/rooms?code=") +
                        QString::fromLatin1(QUrl::toPercentEncoding(code))));
                request.setHeader(QNetworkRequest::UserAgentHeader,
                                  QStringLiteral("KBE-Studio"));
                QNetworkReply *deleteReply =
                        mCloudNetwork->sendCustomRequest(request, "DELETE");
                connect(deleteReply, &QNetworkReply::finished,
                        deleteReply, &QNetworkReply::deleteLater);
            }
            mCloudRoomCode.clear();
            mCloudRoomName.clear();
            mCloudHostPassword.clear();
            setStatus(tr("Cloud room stopped."), false);
            if (mHostButton)
                mHostButton->setText(tr("Start hosting"));
            if (mHostMode)
                mHostMode->setEnabled(true);
        }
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

    mHostModeHint = new QLabel(
        tr("The room is stored on the free KBE Cloud relay. Guests only need "
           "the invite link — no VPN or port forwarding."), page);
    mHostModeHint->setWordWrap(true);
    mHostModeHint->setStyleSheet("color: palette(mid);");
    layout->addWidget(mHostModeHint);

    QGroupBox *sessionBox = new QGroupBox(tr("Session"), page);
    QFormLayout *form = new QFormLayout(sessionBox);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    mHostMode = new QComboBox(sessionBox);
    mHostMode->addItem(tr("KBE Cloud relay (works everywhere)"), QStringLiteral("cloud"));
    mHostMode->addItem(tr("Local network / Tailscale"), QStringLiteral("local"));
    form->addRow(tr("Hosting mode"), mHostMode);
    mCodeEdit = new QLineEdit(sessionBox);
    mCodeEdit->setReadOnly(true);
    QFont codeFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    codeFont.setBold(true);
    codeFont.setPointSize(14);
    mCodeEdit->setFont(codeFont);
    mCodeEdit->setAlignment(Qt::AlignCenter);
    mCodeEdit->setMinimumHeight(42);
    mCodeEdit->setStyleSheet("letter-spacing: 6px; padding: 6px;");
    form->addRow(tr("Party code"), mCodeEdit);

    mAddressEdit = new QLineEdit(sessionBox);
    // Editable: on a LAN the first address is fine, but for Tailscale / VPN /
    // router port-forwarding the host must be able to paste its reachable IP.
    mAddressEdit->setReadOnly(false);
    mAddressEdit->setPlaceholderText("http://100.x.x.x:47654");
    mAddressEdit->setToolTip(tr("Use the address that guests can actually reach "
                                "(LAN IP, Tailscale 100.x address, or public IP)."));
    form->addRow(tr("Address"), mAddressEdit);

    mHostLocked = new QCheckBox(tr("Locked (require password to join)"), sessionBox);
    mHostLocked->setToolTip(tr("When enabled, guests must enter the password below."));
    form->addRow(QString(), mHostLocked);
    mHostPassword = new QLineEdit(sessionBox);
    mHostPassword->setEchoMode(QLineEdit::Password);
    mHostPassword->setPlaceholderText(tr("Room password"));
    mHostPassword->setToolTip(tr("Guests must enter this password to join the room."));
    mHostPassword->setEnabled(false);
    form->addRow(tr("Password"), mHostPassword);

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
        tr("Local mode: this device is the server; guests on the same network find it "
           "automatically, for the internet use Tailscale or a forwarded port. "
           "Cloud mode: guests connect through the KBE Cloud relay."),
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
    connect(mHostLocked, &QCheckBox::toggled, this, [this](bool checked) {
        if (mHostPassword)
            mHostPassword->setEnabled(checked);
        if (mServer->isRunning())
        {
            if (checked && mHostPassword->text().isEmpty())
            {
                setStatus(tr("Enter a password to lock the room."), true);
                return;
            }
            mServer->setPassword(checked ? mHostPassword->text() : QString());
            setStatus(checked ? tr("Room is now locked with a password.")
                              : tr("Room is now open (no password)."), false);
        }
        else if (mCloudHosted)
        {
            updateCloudHostPassword();
        }
    });
    connect(mHostPassword, &QLineEdit::editingFinished, this, [this]() {
        if (!mHostLocked || !mHostLocked->isChecked())
            return;
        if (mServer->isRunning())
            mServer->setPassword(mHostPassword->text());
        else if (mCloudHosted)
            updateCloudHostPassword();
    });
    connect(mAddressEdit, &QLineEdit::textChanged, this, [this](const QString &) {
        mLinkEdit->setText(currentLink());
        mLinkEdit->setCursorPosition(0);
    });
    connect(mHostMode, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) {
        const bool cloud = mHostMode->currentData().toString() == QLatin1String("cloud");
        mHostModeHint->setText(cloud
            ? tr("The room is stored on the free KBE Cloud relay. Guests only need "
                 "the invite link — no VPN or port forwarding.")
            : tr("This computer hosts the session directly. Guests on the same LAN "
                 "find it automatically; use Tailscale or a forwarded port for remote guests."));
        mAddressEdit->setPlaceholderText(cloud
            ? cloudRelayUrl()
            : QStringLiteral("http://100.x.x.x:47654"));
    });

    return page;
}

QWidget *CollabDialog::createCloudTab()
{
    QWidget *page = new QWidget(this);
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(4, 12, 4, 4);
    layout->setSpacing(10);

    QLabel *hint = new QLabel(
        tr("Rooms on KBE Cloud. Pick a room and press Join — the room is "
           "available from any network. Use Local sessions for LAN/Tailscale."),
        page);
    hint->setWordWrap(true);
    hint->setStyleSheet("color: palette(mid);");
    layout->addWidget(hint);

    QHBoxLayout *roomHeader = new QHBoxLayout;
    QLabel *roomsTitle = new QLabel(tr("Cloud rooms"), page);
    roomsTitle->setStyleSheet("font-weight:600;");
    mCloudRefreshButton = new QPushButton(tr("Refresh"), page);
    roomHeader->addWidget(roomsTitle, 1);
    roomHeader->addWidget(mCloudRefreshButton);
    layout->addLayout(roomHeader);

    mCloudRoomsList = new QListWidget(page);
    mCloudRoomsList->setMinimumHeight(180);
    layout->addWidget(mCloudRoomsList, 1);

    mCloudPassword = new QLineEdit(page);
    mCloudPassword->setEchoMode(QLineEdit::Password);
    mCloudPassword->setPlaceholderText(tr("Password (if the room is locked)"));
    layout->addWidget(mCloudPassword);

    mCloudJoinButton = new QPushButton(tr("Join selected room"), page);
    mCloudJoinButton->setObjectName("primaryButton");
    mCloudJoinButton->setMinimumHeight(34);
    layout->addWidget(mCloudJoinButton);

    mCloudStatus = new QLabel(page);
    mCloudStatus->setWordWrap(true);
    layout->addWidget(mCloudStatus);

    connect(mCloudRefreshButton, &QPushButton::clicked,
            this, &CollabDialog::refreshCloudRooms);
    connect(mCloudJoinButton, &QPushButton::clicked,
            this, &CollabDialog::joinCloudRoom);
    connect(mCloudRoomsList, &QListWidget::itemDoubleClicked,
            this, [this](QListWidgetItem *) { joinCloudRoom(); });
    return page;
}

QWidget *CollabDialog::createJoinTab()
{
    QWidget *page = new QWidget(this);
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(4, 12, 4, 4);
    layout->setSpacing(12);

    QLabel *hint = new QLabel(
        tr("Local network / Tailscale sessions. Sessions found on your LAN are "
           "listed below; you can also paste an invite link or enter an address."), page);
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

    mJoinPassword = new QLineEdit(joinBox);
    mJoinPassword->setEchoMode(QLineEdit::Password);
    mJoinPassword->setPlaceholderText(tr("Optional room password"));
    form->addRow(tr("Password"), mJoinPassword);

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
        mTabs->setCurrentIndex(2);

    if (mJoinAddress)
        mJoinAddress->setText(serverUrl.toString());
    if (mJoinCode)
        mJoinCode->setText(code);
    if (mJoinPassword)
    {
        const QUrlQuery query(serverUrl);
        if (query.hasQueryItem("password"))
            mJoinPassword->setText(query.queryItemValue("password"));
    }
    if (mDisplayName && mDisplayName->text().trimmed().isEmpty())
    {
        QSettings settings;
        mDisplayName->setText(settings.value(Config::settingsUserName).toString());
    }

    if (autoJoin)
        joinSession();
}

QString CollabDialog::cloudRelayUrl()
{
    QString base = qEnvironmentVariable("KBE_CLOUD_RELAY");
    if (base.trimmed().isEmpty())
    {
        QSettings settings;
        base = settings.value("/kbe/Collaboration/CloudRelay").toString();
    }
    if (base.trimmed().isEmpty())
        base = QStringLiteral("https://kbe-relay.g39palchevski.workers.dev");
    return normalizedBase(base);
}

QString CollabDialog::displayName() const
{
    QString name = mDisplayName ? mDisplayName->text().trimmed() : QString();
    if (name.isEmpty())
    {
        QSettings settings;
        name = settings.value(Config::settingsUserName).toString().trimmed();
    }
    if (name.isEmpty())
        name = QString::fromLocal8Bit(qgetenv("USER")).trimmed();
    if (name.isEmpty())
        name = tr("Host");
    return name;
}

void CollabDialog::refresh()
{
    const bool localHosting = mServer->isRunning();
    const bool hosting = localHosting || mCloudHosted;
    mHostButton->setEnabled(true);
    mHostButton->setText(hosting ? tr("Stop hosting") : tr("Start hosting"));
    if (mHostMode)
        mHostMode->setEnabled(!hosting);
    if (mHostLocked && mHostPassword)
        mHostPassword->setEnabled(mHostLocked->isChecked());

    if (mCloudHosted)
    {
        mCodeEdit->setText(mCloudRoomCode);
        mAddressEdit->setReadOnly(true);
        mAddressEdit->setText(cloudRelayUrl());
    }
    else
    {
        mCodeEdit->setText(mServer->code());
        mAddressEdit->setReadOnly(false);
        mAddressEdit->setText(mServer->localUrls().value(0));
    }
    mAddressEdit->setCursorPosition(0);

    QString link = currentLink();
    mLinkEdit->setText(link);
    mLinkEdit->setCursorPosition(0);
    mCopyButton->setEnabled(!link.isEmpty());

    if (hosting)
    {
        mHostStatus->setText(mCloudHosted
            ? tr("Cloud room is live. Share the invite link with your team.")
            : tr("Session is live. Share the link with your team."));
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

    if (mCloudJoinButton)
    {
        if (mCloudJoinedAsGuest && mClient->isJoined())
            mCloudJoinButton->setText(tr("Leave"));
        else
            mCloudJoinButton->setText(tr("Join selected room"));
    }

    updateParticipants();
}

void CollabDialog::startHosting()
{
    if (mServer->isRunning() || mCloudHosted)
    {
        stopHosting();
        return;
    }

    if (!mEditor || mEditor->serializeDocument().isEmpty())
    {
        setStatus(tr("Open a semantic graph document first."), true);
        return;
    }

    if (mClient->isJoined())
    {
        setStatus(tr("Leave the current session before starting a new one."), true);
        return;
    }

    const QString hostName = displayName();
    QSettings settings;
    if (!hostName.isEmpty())
        settings.setValue(Config::settingsUserName, hostName);

    QString sessionName = hostName;
    const QString documentName = QFileInfo(mEditor->currentFileName()).fileName();
    if (!documentName.isEmpty())
        sessionName = sessionName.isEmpty() ? documentName
                                            : tr("%1 · %2").arg(sessionName, documentName);

    const bool locked = mHostLocked && mHostLocked->isChecked();
    const QString password = locked && mHostPassword ? mHostPassword->text() : QString();
    if (locked && password.isEmpty())
    {
        setStatus(tr("Enter a room password or uncheck Locked."), true);
        return;
    }
    const bool cloudMode = mHostMode
            && mHostMode->currentData().toString() == QLatin1String("cloud");
    if (cloudMode)
    {
        mServer->setLocalName(hostName);
        if (!sessionName.isEmpty())
            mServer->setPartyName(sessionName);
        createCloudRoom(hostName, sessionName.isEmpty()
                        ? tr("KBE Live session") : sessionName, password);
        return;
    }

    mServer->setLocalName(hostName);
    mServer->setPassword(locked ? password : QString());
    if (!sessionName.isEmpty())
        mServer->setPartyName(sessionName);

    // Prefer a stable port so a router forwarding rule keeps working between
    // sessions.  Fall back to an ephemeral port if it is already in use.
    const quint16 preferredPort = quint16(
                settings.value("/kbe/Collaboration/Port", 47654).toUInt());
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

void CollabDialog::createCloudRoom(const QString &hostName, const QString &title,
                                   const QString &password)
{
    setStatus(tr("Creating cloud room…"), false);
    mHostButton->setEnabled(false);
    QNetworkRequest request(QUrl(cloudRelayUrl() + QStringLiteral("/rooms")));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("KBE-Studio"));
    QJsonObject body;
    body["title"] = title;
    body["host"] = hostName;
    if (!password.isEmpty())
        body["password"] = password;
    QNetworkReply *reply = mCloudNetwork->post(
                request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, hostName, password]() {
        reply->deleteLater();
        mHostButton->setEnabled(true);
        if (reply->error() != QNetworkReply::NoError)
        {
            setStatus(tr("Could not create a cloud room: %1. "
                         "Check the connection or use Local network mode.")
                      .arg(reply->errorString()), true);
            refresh();
            return;
        }
        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        QString code = root.value("code").toString();
        if (code.isEmpty())
            code = root.value("room").toObject().value("code").toString();
        if (code.isEmpty())
        {
            setStatus(tr("Cloud relay returned no room code."), true);
            refresh();
            return;
        }

        mCloudHosted = true;
        mCloudRoomCode = code;
        mCloudRoomName = mServer->partyName();
        mCloudHostPassword = password;
        QString error;
        if (!mClient->join(QUrl(cloudRelayUrl()), code, hostName, mEditor, &error, password))
        {
            mCloudHosted = false;
            mCloudRoomCode.clear();
            mCloudHostPassword.clear();
            setStatus(error, true);
            refresh();
            return;
        }
        // A freshly created room is empty: seed it with our document.
        mClient->publishCurrentState();
        refresh();
        emit sessionChanged();
    });
}

void CollabDialog::updateCloudHostPassword()
{
    if (!mCloudHosted || mCloudRoomCode.isEmpty())
        return;
    const bool locked = mHostLocked && mHostLocked->isChecked();
    const QString newPassword = locked && mHostPassword ? mHostPassword->text() : QString();
    if (locked && newPassword.isEmpty())
    {
        setStatus(tr("Enter a password to lock the room."), true);
        return;
    }
    QNetworkRequest request(QUrl(cloudRelayUrl() + QStringLiteral("/rooms/password")));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("KBE-Studio"));
    QJsonObject body;
    body["code"] = mCloudRoomCode;
    body["old_password"] = mCloudHostPassword;
    body["new_password"] = newPassword;
    QNetworkReply *reply = mCloudNetwork->post(
                request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, newPassword, locked]() {
        reply->deleteLater();
        const int status = reply->attribute(
                    QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError || status != 200)
        {
            const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
            const QString reason = root.value("error").toString();
            setStatus(reason == QLatin1String("invalid password")
                      ? tr("Could not update room password: wrong current password.")
                      : tr("Could not update room password: %1")
                        .arg(reply->errorString()), true);
            return;
        }
        mCloudHostPassword = newPassword;
        if (mClient)
            mClient->setPassword(newPassword);
        setStatus(locked ? tr("Room is now locked with a password.")
                         : tr("Room is now open (no password)."), false);
        refreshCloudRooms();
    });
}

void CollabDialog::stopCloudHosting()
{
    if (mCloudRoomCode.isEmpty())
        return;
    const QString code = mCloudRoomCode;
    QNetworkRequest request(QUrl(cloudRelayUrl() +
            QStringLiteral("/rooms?code=") + QString::fromLatin1(QUrl::toPercentEncoding(code))));
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("KBE-Studio"));
    QNetworkReply *reply = mCloudNetwork->sendCustomRequest(request, "DELETE");
    connect(reply, &QNetworkReply::finished, reply, &QNetworkReply::deleteLater);
    mClient->leave();
    mCloudHosted = false;
    mCloudRoomCode.clear();
    mCloudRoomName.clear();
    mCloudHostPassword.clear();
    setStatus(tr("Cloud room stopped."), false);
    refresh();
    emit sessionChanged();
}

void CollabDialog::stopHosting()
{
    if (mCloudHosted)
    {
        stopCloudHosting();
        return;
    }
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
    if (mCloudHosted)
    {
        mJoinStatus->setText(tr("Stop hosting the cloud room first."));
        mJoinStatus->setStyleSheet("color:#ef4444;");
        return;
    }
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
    const QString name = mDisplayName->text().trimmed();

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

    mCloudJoinedAsGuest = false;
    QString error;
    const QString password = mJoinPassword ? mJoinPassword->text() : QString();
    if (!mClient->join(url, code, name, mEditor, &error, password))
    {
        mJoinStatus->setStyleSheet("color:#ef4444;");
        mJoinStatus->setText(error);
        mJoinButton->setText(tr("Join"));
    }
}

void CollabDialog::leaveSession()
{
    if (mCloudHosted)
    {
        stopCloudHosting();
        return;
    }
    mCloudJoinedAsGuest = false;
    mCloudRoomCode.clear();
    mClient->leave();
    mJoinButton->setText(tr("Join"));
    mJoinStatus->setStyleSheet("color: palette(mid);");
    mJoinStatus->setText(tr("Session left."));
    refresh();
    emit sessionChanged();
}

void CollabDialog::updateParticipants()
{
    if (!mParticipants)
        return;

    QStringList names;
    if (mServer->isRunning() || mCloudHosted)
        names.append(tr("You (host)"));
    names.append(mServer->participants());
    for (const QString &peer : mClient->participants())
    {
        if (mCloudHosted && peer == mClient->userName())
            continue;
        names.append(peer);
    }

    if (mClient->isConnected() && !mCloudHosted)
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
    const bool cloud = mCloudHosted;
    if (!cloud && !mServer->isRunning())
        return QString();

    const QString code = cloud ? mCloudRoomCode : mServer->code();
    if (code.isEmpty())
        return QString();

    QString base = cloud ? cloudRelayUrl()
                         : (mAddressEdit ? mAddressEdit->text().trimmed() : QString());
    if (base.isEmpty() && !cloud)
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

    return QString("%1/join?code=%2").arg(base, code);
}

void CollabDialog::setCloudStatus(const QString &text, bool error)
{
    if (!mCloudStatus)
        return;
    mCloudStatus->setText(text);
    mCloudStatus->setStyleSheet(error ? "color:#ef4444;" : "color: palette(mid);");
}

void CollabDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    mCloudRoomsTimer->start();
    refreshCloudRooms();
}

void CollabDialog::hideEvent(QHideEvent *event)
{
    mCloudRoomsTimer->stop();
    QDialog::hideEvent(event);
}

void CollabDialog::refreshCloudRooms()
{
    if (mCloudRoomsReply)
        return;
    QNetworkRequest request(QUrl(cloudRelayUrl() + QStringLiteral("/rooms")));
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("KBE-Studio"));
    mCloudRoomsReply = mCloudNetwork->get(request);
    connect(mCloudRoomsReply, &QNetworkReply::finished, this, [this]() {
        QNetworkReply *reply = mCloudRoomsReply;
        mCloudRoomsReply = 0;
        if (!reply)
            return;
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError)
        {
            mCloudAvailable = false;
            setCloudStatus(tr("KBE Cloud is unavailable: %1. Use Local sessions.")
                           .arg(reply->errorString()), true);
            return;
        }
        mCloudAvailable = true;
        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        const QJsonArray rooms = root.value("rooms").toArray();
        const QString selectedCode = mCloudRoomsList->currentItem()
                ? mCloudRoomsList->currentItem()->data(Qt::UserRole).toString()
                : QString();

        mCloudRoomsList->clear();
        for (const QJsonValue &value : rooms)
        {
            const QJsonObject room = value.toObject();
            const QString code = room.value("code").toString();
            if (code.isEmpty())
                continue;
            const QString title = room.value("name").toString(tr("KBE Live room"));
            const QString host = room.value("host").toString();
            const int participants = room.value("participants").toArray().size();
            QString label = title;
            if (!host.isEmpty())
                label += QStringLiteral("  —  ") + host;
            const bool locked = room.value("locked").toBool();
            if (locked)
                label += QStringLiteral("  🔒");
            label += tr("  ·  %1 participant(s)  ·  ").arg(participants) + code;
            QListWidgetItem *item = new QListWidgetItem(label, mCloudRoomsList);
            item->setData(Qt::UserRole, code);
            item->setData(Qt::UserRole + 1, title);
            item->setData(Qt::UserRole + 2, locked);
            item->setToolTip(tr("Double-click to join %1").arg(title));
            if (code == selectedCode)
                mCloudRoomsList->setCurrentItem(item);
        }
        if (mCloudRoomsList->count() == 0)
        {
            QListWidgetItem *empty = new QListWidgetItem(
                tr("No cloud rooms yet. Start one from Host a session."),
                mCloudRoomsList);
            empty->setFlags(Qt::NoItemFlags);
            setCloudStatus(tr("KBE Cloud is online. No active rooms."), false);
        }
        else
        {
            setCloudStatus(tr("KBE Cloud is online · %1 active room(s).")
                           .arg(mCloudRoomsList->count()), false);
        }
    });
}

void CollabDialog::joinCloudRoom()
{
    if (mCloudJoinedAsGuest && mClient->isJoined())
    {
        leaveSession();
        return;
    }
    if (mCloudHosted || mServer->isRunning())
    {
        setCloudStatus(tr("Stop hosting the current room first."), true);
        return;
    }
    if (!mEditor)
    {
        setCloudStatus(tr("Open a semantic graph document first."), true);
        return;
    }
    QListWidgetItem *item = mCloudRoomsList->currentItem();
    if (!item || item->data(Qt::UserRole).toString().isEmpty())
    {
        setCloudStatus(tr("Select a cloud room to join."), true);
        return;
    }
    if (mClient->isJoined())
        mClient->leave();

    const QString code = item->data(Qt::UserRole).toString();
    const QString name = displayName();
    QSettings settings;
    settings.setValue(Config::settingsUserName, name);
    mCloudJoinedAsGuest = true;
    mCloudRoomCode = code;
    mCloudRoomName = item->data(Qt::UserRole + 1).toString();
    mCloudJoinButton->setText(tr("Cancel"));
    setCloudStatus(tr("Connecting to cloud room %1…").arg(code), false);
    emit sessionChanged();
    QString error;
    const QString password = mCloudPassword ? mCloudPassword->text() : QString();
    if (!mClient->join(QUrl(cloudRelayUrl()), code, name, mEditor, &error, password))
    {
        mCloudJoinedAsGuest = false;
        mCloudRoomCode.clear();
        mCloudJoinButton->setText(tr("Join selected room"));
        setCloudStatus(error, true);
    }
}
