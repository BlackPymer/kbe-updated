/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "mainwindow.h"
#include "ui_mainwindow.h"

#include "apptheme.h"
#include "config.h"
#include "welcomewidget.h"

#include "interfaces/editorinterface.h"
#include "pluginmanager.h"
#include "guidedialog.h"
#include "newfiledialog.h"
#include "settingsdialog.h"

#include "collaboration/collabclient.h"
#include "collaboration/collabdialog.h"
#include "collaboration/collabserver.h"
#include "updatechecker.h"
#include "interfaces/iconpainter.h"

#include "version.h"

#include <QMdiSubWindow>
#include <QToolBar>
#include <QStyleFactory>
#include <QSignalMapper>
#include <QFileDialog>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QListWidget>
#include <QLabel>
#include <QPushButton>
#include <QUndoGroup>
#include <QMessageBox>
#include <QUrl>
#include <QCloseEvent>
#include <QSettings>
#include <QDockWidget>
#include <QMimeData>
#include <QInputDialog>
#include <QStackedWidget>
#include <QStatusBar>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QUrlQuery>
#include <QScreen>
#include <QSignalBlocker>
#include <QTimer>

MainWindow* MainWindow::mInstance = 0;

MainWindow* MainWindow::getInstance()
{
    if(!mInstance)
        mInstance = new MainWindow();

    return mInstance;
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , mWindowCounter(0)
    , mLastActiveWindow(0)
    , mToolBarFile(0)
    , mToolBarEdit(0)
    , mCollabServer(0)
    , mCollabClient(0)
    , mCollabDialog(0)
    , mCollabEditor(0)
    , mUpdateChecker(new UpdateChecker(this))
    , mStatusTheme(0)
    , mStatusCollab(0)
    , mThemeAction(0)
    , mScsPanelAction(0)
{
    ui->setupUi(this);

    mLastDir = QDir(QCoreApplication::applicationDirPath());

    /* creating tab widget */
    mTabWidget = new ExtendedTabWidget();
    connect(mTabWidget, SIGNAL(tabsUpdate()), this, SLOT(onUpdateMenu()));
    connect(mTabWidget, SIGNAL(currentChanged(int)), this, SLOT(onUpdateMenu()));

    mWelcome = new WelcomeWidget(this);
    mWelcome->setVersion(VERSION.toString());
    connect(mWelcome, &WelcomeWidget::newDocumentRequested, this, &MainWindow::onFileNew);
    connect(mWelcome, &WelcomeWidget::openDocumentRequested, this, [this]() { onFileOpen(); });
    connect(mWelcome, &WelcomeWidget::collaborationRequested, this, &MainWindow::onCollaboration);
    connect(mWelcome, &WelcomeWidget::recentDocumentRequested, this, [this](const QString &file) {
        if (!file.isEmpty())
            load(file);
    });

    mCentralStack = new QStackedWidget(this);
    mCentralStack->addWidget(mWelcome);
    mCentralStack->addWidget(mTabWidget);
    setCentralWidget(mCentralStack);

    connect(mTabWidget, SIGNAL(currentChanged(int)),
            SLOT(subWindowHasChanged(int)), Qt::AutoConnection);
    connect(mTabWidget, SIGNAL(tabBeforeClose(QWidget*)),
            this, SLOT(windowWillBeClosed(QWidget*)));

    // creating actions
    createActions();
    createToolBars();
    createModernMenus();

    QTimer::singleShot(1500, this, [this]() { checkForUpdates(false); });

    mStatusTheme = new QLabel(this);
    mStatusCollab = new QLabel(this);
    statusBar()->addPermanentWidget(mStatusCollab);
    statusBar()->addPermanentWidget(mStatusTheme);
    mStatusTheme->setText(AppTheme::name(AppTheme::currentTheme()));
    mStatusCollab->setText(tr("Offline"));
    statusBar()->showMessage(tr("Ready"), 3000);

    connect(mTabWidget, &ExtendedTabWidget::tabsUpdate, this, &MainWindow::updateWelcomePage);
    updateWelcomePage();

    // Keep collaboration state in sync with document changes.
    connect(mTabWidget, SIGNAL(currentChanged(int)), this, SLOT(onUpdateMenu()));

    onUpdateMenu();
    updateRecentFileActions();
    updateWindowTitle();

    new PluginManager();
    PluginManager::instance()->initialize(Config::pathPlugins.absolutePath());

    // Use the native window frame.  A QGraphicsEffect installed on a
    // top-level window forces Qt to render it off-screen on Windows and can
    // leave the caption buttons invisible, so the old blur effect is gone.
    setWindowFlags((windowFlags() & ~Qt::FramelessWindowHint)
                   | Qt::WindowTitleHint
                   | Qt::WindowSystemMenuHint
                   | Qt::WindowMinimizeButtonHint
                   | Qt::WindowMaximizeButtonHint
                   | Qt::WindowCloseButtonHint);

    // restore geometry from settings; keep a comfortable minimum size
    QSettings settings;
    restoreGeometry(settings.value(Config::settingsMainWindowGeometry).toByteArray());
    setMinimumSize(960, 640);
    if (width() < 1000 || height() < 660)
        resize(1120, 720);

    // A saved full-screen state, a monitor that is no longer attached, or a
    // window larger than the current screen can leave the title bar (and its
    // minimize/maximize/close buttons) outside the visible area.  Restore a
    // normal, fully visible window in that case.
    if (windowState() & Qt::WindowFullScreen)
        setWindowState(windowState() & ~Qt::WindowFullScreen);
    if (!(windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen)))
    {
        if (QScreen *screen = QGuiApplication::primaryScreen())
        {
            const QRect available = screen->availableGeometry();
            QRect frame = frameGeometry();
            if (frame.width() > available.width()
                    || frame.height() > available.height())
            {
                resize(qMin(width(), available.width() - 60),
                       qMin(height(), available.height() - 60));
                frame = frameGeometry();
            }

            QPoint pos = frame.topLeft();
            if (!available.intersects(frame))
                pos = available.center() - rect().center();
            else
            {
                pos.setX(qBound(available.left(), pos.x(),
                                available.right() - frame.width()));
                pos.setY(qBound(available.top(), pos.y(),
                                available.bottom() - frame.height()));
            }
            move(pos);
        }
    }

    setAcceptDrops(true);

    mSettingsDialog = new SettingsDialog(this);
    mSettingsDialog->initialize();
    connect(mSettingsDialog, &SettingsDialog::gridVisibilityChanged, this, [this](bool visible) {
        for (QWidget *widget : mTabWidget->subWindowList())
            if (EditorInterface *editor = mWidget2EditorInterface.value(widget))
                editor->setGridVisible(visible);
    });
    connect(mSettingsDialog, &SettingsDialog::themeChanged, this, [this](bool dark) {
        if (mThemeAction && mThemeAction->isChecked() != dark)
            mThemeAction->setChecked(dark);
        if (mStatusTheme)
            mStatusTheme->setText(AppTheme::name(AppTheme::currentTheme()));
        if (mToolBarFile)
        {
            for (QAction *action : mToolBarFile->actions())
            {
                const QString iconName = action->property("iconName").toString();
                if (!iconName.isEmpty())
                    action->setIcon(getIcon(iconName));
            }
        }
        for (QWidget *widget : mTabWidget->subWindowList())
            if (EditorInterface *editor = mWidget2EditorInterface.value(widget))
                editor->applyTheme();
    });
}


MainWindow::~MainWindow()
{
    if (mCollabServer)
        mCollabServer->stop();
    delete mCollabDialog;
    mCollabDialog = 0;

    if (mCollabClient)
        mCollabClient->leave();

    // mTabWidget and mWelcome are owned by mCentralStack, which is the
    // central widget of this window and is destroyed by QMainWindow.
    delete mToolBarFile;
    delete mToolBarEdit;
    delete ui;

    if (PluginManager::instance())
    {
        PluginManager::instance()->shutdown();
        delete PluginManager::instance();
    }
}

void MainWindow::createToolBars()
{
    mToolBarFile = new QToolBar;
    mToolBarFile->addAction(ui->actionNew);
    mToolBarFile->addAction(ui->actionOpen);
    mToolBarFile->addAction(ui->actionSave);
    mToolBarFile->addAction(ui->actionSave_as);

    mToolBarFile->addSeparator();
    mToolBarFile->addAction(ui->actionClose);

    mToolBarFile->setObjectName("Main Tools");
    mToolBarFile->setWindowTitle(tr("Main Tools"));

    addToolBar(mToolBarFile);

    //! @bug State of toolbars is not saved for now.
    mToolBarFile->setMovable(false);
}

void MainWindow::createActions()
{
    ui->actionNew->setIcon(getIcon("document-new.png"));
    ui->actionNew->setProperty("iconName", "document-new.png");
    ui->actionNew_Project->setIcon(getIcon("document-new.png"));
    ui->actionOpen->setIcon(getIcon("document-open.png"));
    ui->actionOpen->setProperty("iconName", "document-open.png");
    ui->actionOpen_Project->setIcon(getIcon("document-open.png"));
    ui->actionSave->setIcon(getIcon("document-save.png"));
    ui->actionSave->setProperty("iconName", "document-save.png");
    ui->actionSave_as->setIcon(getIcon("document-save-as.png"));
    ui->actionSave_as->setProperty("iconName", "document-save-as.png");
    ui->actionSave_Project->setIcon(getIcon("document-save-as.png"));
    ui->actionClose->setIcon(getIcon("window-close.png"));
    ui->actionClose->setProperty("iconName", "window-close.png");
    ui->actionExit->setIcon(getIcon("application-exit.png"));

    ui->actionAbout->setIcon(QIcon::fromTheme("help-browser", getIcon("help-browser.png")));
    ui->actionFeedback->setIcon(QIcon::fromTheme("mail", getIcon("mail.png")));

    connect(ui->actionNew, SIGNAL(triggered()), this, SLOT(onFileNew()));
    connect(ui->actionOpen, SIGNAL(triggered()), this, SLOT(onFileOpen()));
    connect(ui->actionSave, SIGNAL(triggered()), this, SLOT(onFileSave()));
    connect(ui->actionSave_as, SIGNAL(triggered()), this, SLOT(onFileSaveAs()));
    connect(ui->actionSave_all, SIGNAL(triggered()), this, SLOT(onFileSaveAll()));
    connect(ui->actionTo_image, SIGNAL(triggered()), this, SLOT(onFileExportToImage()));

    connect(ui->actionClose_All, SIGNAL(triggered()), mTabWidget, SLOT(onCloseAllDocuments()) );
    connect(ui->actionClose, SIGNAL(triggered()), mTabWidget, SLOT(onClose()));
    connect(ui->actionClose_Others, SIGNAL(triggered()), mTabWidget, SLOT(onCloseOtherDocuments()));
    connect(ui->actionClose, SIGNAL(triggered()), this, SLOT(onUpdateMenu()));
    connect(ui->actionClose_Others, SIGNAL(triggered()), this, SLOT(onUpdateMenu()));
    connect(ui->actionExit, SIGNAL(triggered()), this, SLOT(onFileExit()));

    connect(ui->actionSettings, SIGNAL(triggered()), this, SLOT(onViewSettings()));

    for (int i = 0; i < MaxRecentFiles; ++i)
    {
        recentFileActs[i] = new QAction(this);
        recentFileActs[i]->setVisible(false);
        ui->menuFile->insertAction(ui->actionExit, recentFileActs[i]);
        connect(recentFileActs[i], SIGNAL(triggered()), this, SLOT(onOpenRecentFile()));
    }
    separatorAct = ui->menuFile->insertSeparator(ui->actionExit);

    connect(ui->actionAbout, SIGNAL(triggered()), this, SLOT(onHelpAbout()));
    connect(ui->actionAbout_Qt, SIGNAL(triggered()), this, SLOT(onHelpAboutQt()));
    connect(ui->actionFeedback, SIGNAL(triggered()), this, SLOT(onFeedback()));
    connect(ui->actionGuide, SIGNAL(triggered()), this, SLOT(onGuide()));

    this->addAction(ui->actionExit);
    this->addAction(ui->actionAbout);
}

void MainWindow::updateEvent(EditorInterface *editor, EditEvents event)
{
    Q_UNUSED(editor);

    switch(event)
    {
    case ContentChanged:
    case ContentLoaded:
    case ContentSaved:
        onUpdateMenu();
        updateWindowTitle();
        updateWelcomePage();
        if (event != ContentSaved)
        {
            if (mCollabServer)
                mCollabServer->notifyLocalChange();
            if (mCollabClient)
                mCollabClient->notifyLocalChange();
        }
        break;
    }
}

void MainWindow::createModernMenus()
{
    QMenu *liveMenu = menuBar()->addMenu(tr("&Live"));
    QAction *startLive = liveMenu->addAction(tr("Start / join live session…"));
    startLive->setIcon(getIcon("live"));
    startLive->setShortcut(QKeySequence("Ctrl+Shift+L"));
    connect(startLive, &QAction::triggered, this, &MainWindow::onCollaboration);

    QAction *copyLink = liveMenu->addAction(tr("Copy invite link"));
    connect(copyLink, &QAction::triggered, this, &MainWindow::onCopyInviteLink);

    QAction *stopLive = liveMenu->addAction(tr("Stop live session"));
    connect(stopLive, &QAction::triggered, this, &MainWindow::onStopCollaboration);

    QMenu *viewMenu = menuBar()->addMenu(tr("&View"));
    QAction *themeAction = viewMenu->addAction(tr("Dark theme"));
    themeAction->setCheckable(true);
    themeAction->setChecked(AppTheme::isDark());
    mThemeAction = themeAction;
    connect(themeAction, &QAction::toggled, this, [this](bool dark) {
        AppTheme::setTheme(dark ? AppTheme::Dark : AppTheme::Light);
        if (mStatusTheme)
            mStatusTheme->setText(AppTheme::name(AppTheme::currentTheme()));

        // Let every editor refresh its palette-dependent scene styling.
        for (QWidget *widget : mTabWidget->subWindowList())
            if (EditorInterface *editor = mWidget2EditorInterface.value(widget))
                editor->applyTheme();

        if (mToolBarFile)
        {
            for (QAction *action : mToolBarFile->actions())
            {
                const QString iconName = action->property("iconName").toString();
                if (!iconName.isEmpty())
                    action->setIcon(getIcon(iconName));
            }
        }
    });

    QAction *gridAction = viewMenu->addAction(tr("Show grid"));
    gridAction->setCheckable(true);
    gridAction->setChecked(QSettings().value("/kbe/Appearance/Grid", true).toBool());
    connect(gridAction, &QAction::toggled, this, [this](bool visible) {
        QSettings().setValue("/kbe/Appearance/Grid", visible);
        for (QWidget *widget : mTabWidget->subWindowList())
            if (EditorInterface *editor = mWidget2EditorInterface.value(widget))
                editor->setGridVisible(visible);
        statusBar()->showMessage(visible ? tr("Canvas grid enabled")
                                         : tr("Canvas grid disabled"), 2500);
    });

    mScsPanelAction = viewMenu->addAction(tr("SCS code panel"));
    mScsPanelAction->setCheckable(true);
    mScsPanelAction->setChecked(true);
    connect(mScsPanelAction, &QAction::toggled, this, [this](bool visible) {
        if (EditorInterface *editor = activeChild())
            editor->setScsPanelVisible(visible);
    });

    viewMenu->addSeparator();
    QAction *settingsAction = viewMenu->addAction(tr("Appearance & settings…"));
    connect(settingsAction, &QAction::triggered, this, &MainWindow::onViewSettings);

    // Keep the familiar File/Tools/Help order but place Live and View before
    // Help, where users expect them.
    QAction *helpAction = ui->menuHelp->menuAction();
    menuBar()->removeAction(liveMenu->menuAction());
    menuBar()->removeAction(viewMenu->menuAction());
    menuBar()->insertMenu(helpAction, liveMenu);
    menuBar()->insertMenu(helpAction, viewMenu);

    QAction *checkUpdates = new QAction(tr("Check for updates…"), this);
    connect(checkUpdates, &QAction::triggered, this, [this]() { checkForUpdates(true); });
    ui->menuHelp->insertAction(ui->actionAbout, checkUpdates);
}

void MainWindow::updateWelcomePage()
{
    if (!mWelcome || !mCentralStack)
        return;

    QSettings settings;
    mWelcome->setRecentFiles(settings.value(Config::settingsRecentFileList).toStringList());
    mCentralStack->setCurrentWidget(mTabWidget->count() == 0 ? static_cast<QWidget*>(mWelcome)
                                                            : static_cast<QWidget*>(mTabWidget));
}

void MainWindow::ensureCollaborationObjects()
{
    if (!mCollabServer)
    {
        mCollabServer = new CollabServer(this);
        connect(mCollabServer, &CollabServer::participantsChanged,
                this, &MainWindow::updateCollabStatus);
        connect(mCollabServer, &CollabServer::stateApplied, this, [this](bool ok) {
            if (!ok)
                statusBar()->showMessage(tr("Could not apply a remote change"), 5000);
            updateCollabStatus();
        });
        connect(mCollabServer, &CollabServer::cursorsChanged, this,
                [this](const QVector<CollaborationCursor> &cursors) {
            applyCollaborationCursors(cursors, mCollabServer->localName());
        });
    }

    if (!mCollabClient)
    {
        mCollabClient = new CollabClient(this);
        connect(mCollabClient, &CollabClient::connected, this, &MainWindow::updateCollabStatus);
        connect(mCollabClient, &CollabClient::disconnected, this, &MainWindow::updateCollabStatus);
        connect(mCollabClient, &CollabClient::participantsChanged,
                this, &MainWindow::updateCollabStatus);
        connect(mCollabClient, &CollabClient::cursorsChanged, this,
                [this](const QVector<CollaborationCursor> &cursors) {
            applyCollaborationCursors(cursors, mCollabClient->userName());
        });
        connect(mCollabClient, &CollabClient::stateApplied, this, [this](bool ok) {
            if (!ok)
                statusBar()->showMessage(tr("Could not apply the remote document"), 5000);
        });
        connect(mCollabClient, &CollabClient::errorOccurred, this, [this](const QString &message) {
            statusBar()->showMessage(tr("Live session: %1").arg(message), 6000);
        });
    }
}

void MainWindow::applyCollaborationCursors(
        const QVector<CollaborationCursor> &cursors, const QString &localName)
{
    if (!mCollabEditor)
        return;

    QVector<CollaborationCursor> remote;
    for (const CollaborationCursor &cursor : cursors)
    {
        if (!localName.isEmpty() && cursor.name == localName)
            continue;
        remote.append(cursor);
    }
    mCollabEditor->setCollaborationCursors(remote);
}

void MainWindow::clearCollaborationCursors()
{
    if (mCollabEditor)
        mCollabEditor->setCollaborationCursors(QVector<CollaborationCursor>());
}

void MainWindow::checkForUpdates(bool manual)
{
    if (mUpdateChecker)
        mUpdateChecker->check(manual);
}

void MainWindow::updateCollabStatus()
{
    if (!mStatusCollab)
        return;

    if (mCollabServer && mCollabServer->isRunning())
    {
        mStatusCollab->setText(tr("Hosting · %1").arg(mCollabServer->code()));
        mStatusCollab->setStyleSheet(QString("color:%1;font-weight:600;").arg(AppTheme::accent().name()));
    }
    else if (mCollabClient && mCollabClient->isConnected())
    {
        mStatusCollab->setText(tr("Live · %1").arg(mCollabClient->code()));
        mStatusCollab->setStyleSheet(QString("color:%1;font-weight:600;").arg(AppTheme::accent().name()));
    }
    else if (mCollabClient && mCollabClient->isJoined())
    {
        mStatusCollab->setText(tr("Connecting…"));
        mStatusCollab->setStyleSheet("color: palette(mid);");
    }
    else
    {
        mStatusCollab->setText(tr("Offline"));
        mStatusCollab->setStyleSheet("color: palette(mid);");
    }
}

void MainWindow::joinFromCommandLine(const QString &link)
{
    QUrl url = QUrl::fromUserInput(link);
    QString target = link;
    QString code;

    if (url.scheme().compare("kbe", Qt::CaseInsensitive) == 0)
    {
        const QUrlQuery query(url);
        target = QUrl::fromPercentEncoding(query.queryItemValue("url").toUtf8());
        code = query.queryItemValue("code").toUpper();
        if (target.isEmpty())
        {
            const QString host = query.queryItemValue("host");
            const QString port = query.queryItemValue("port");
            if (!host.isEmpty())
                target = QString("http://%1:%2").arg(host, port.isEmpty() ? "8765" : port);
        }
    }
    else
    {
        const QUrlQuery query(url);
        code = query.queryItemValue("code");
        target = url.toString();
    }

    if (target.isEmpty())
    {
        statusBar()->showMessage(tr("Invalid live-session link"), 5000);
        return;
    }

    onCollaboration();

    if (mCollabDialog)
    {
        mCollabDialog->prepareJoin(QUrl(target), code);
        mCollabDialog->show();
        mCollabDialog->raise();
        mCollabDialog->activateWindow();
    }
}

void MainWindow::onCollaboration()
{
    EditorInterface *editor = activeChild();
    if (!editor)
    {
        // The welcome page's "Live session" button should just start a blank
        // graph instead of forcing the user through the New-file dialog.
        if (PluginManager::instance()->getEditorFactoriesByType().contains("scg"))
            editor = createSubWindowByType("scg");
    }

    if (!editor)
    {
        QMessageBox::information(this, tr("Live session"),
                                 tr("Create or open a document first."));
        return;
    }

    ensureCollaborationObjects();

    if (mCollabDialog && mCollabEditor != editor)
    {
        const bool active = (mCollabServer && mCollabServer->isRunning()) ||
                            (mCollabClient && mCollabClient->isJoined());
        if (active)
        {
            statusBar()->showMessage(
                tr("Stop the current live session before switching documents."), 5000);
            mCollabDialog->show();
            mCollabDialog->raise();
            mCollabDialog->activateWindow();
            return;
        }

        delete mCollabDialog;
        mCollabDialog = 0;
    }

    if (mCollabEditor && mCollabEditor != editor)
        mCollabEditor->setCollaborationCursors(QVector<CollaborationCursor>());
    mCollabEditor = editor;
    if (!mCollabDialog)
    {
        mCollabDialog = new CollabDialog(mCollabServer, mCollabClient, editor, this);
        connect(mCollabDialog, &CollabDialog::sessionChanged,
                this, &MainWindow::updateCollabStatus);
    }

    mCollabDialog->refresh();
    mCollabDialog->show();
    mCollabDialog->raise();
    mCollabDialog->activateWindow();
    updateCollabStatus();
}

void MainWindow::onStopCollaboration()
{
    if (mCollabServer)
        mCollabServer->stop();
    if (mCollabClient)
        mCollabClient->leave();
    clearCollaborationCursors();
    if (mCollabDialog)
        mCollabDialog->refresh();
    updateCollabStatus();
    statusBar()->showMessage(tr("Live session stopped"), 3000);
}

void MainWindow::onCopyInviteLink()
{
    if (!mCollabServer || !mCollabServer->isRunning())
    {
        statusBar()->showMessage(tr("No live session is running"), 3000);
        return;
    }

    const QString link = mCollabDialog && mCollabDialog->isVisible()
            ? mCollabDialog->currentLink()
            : mCollabServer->joinUrl();
    if (link.isEmpty())
    {
        statusBar()->showMessage(tr("No network address is available"), 3000);
        return;
    }

    QApplication::clipboard()->setText(link);
    statusBar()->showMessage(tr("Invite link copied to the clipboard"), 3000);
}

QIcon MainWindow::getIcon(const QString &name) const
{
    QString base = name;
    base.remove(".png");
    if (base == "document-new")
        base = "new";
    else if (base == "document-open")
        base = "open";
    else if (base == "document-save")
        base = "save";
    else if (base == "document-save-as")
        base = "save-as";
    else if (base == "window-close" || base == "application-exit")
        base = "close";
    else if (base == "help-browser")
        base = "live";
    else if (base == "mail" || base == "live")
        base = "live";
    else
        return QIcon(QString(":/media/icons/") + name);

    return IconPainter::icon(base, IconPainter::foreground(), 26);
}

bool MainWindow::checkSubWindowSavedState()
{
    QList<QWidget*> list = mTabWidget->subWindowList();
    QList<QWidget*>::iterator it = list.begin();
    for(; it != list.end(); it++)
        if (!qobject_cast<EditorInterface*>(*it)->isSaved())
            return false;
    return true;
}

EditorInterface *MainWindow::activeChild()
{
    if (QWidget *activeSubWindow = mTabWidget->currentWidget())
    {
        Widget2EditorInterfaceMap::iterator it = mWidget2EditorInterface.find(activeSubWindow);
        if (it != mWidget2EditorInterface.end())
            return *it;
    }
    return 0;
}

void MainWindow::onUpdateMenu()
{
    EditorInterface *subWindow = activeChild();

    ui->actionSave->setEnabled(subWindow && !subWindow->isSaved());
    ui->actionSave_as->setEnabled(subWindow != 0);
    ui->actionSave_all->setEnabled(subWindow != 0 && !checkSubWindowSavedState());

    ui->actionClose->setEnabled(subWindow != 0);
    ui->actionClose_All->setEnabled(subWindow != 0);
    ui->actionClose_Others->setEnabled(mTabWidget->subWindowList().size() > 1);

    if (mScsPanelAction)
    {
        const QSignalBlocker blocker(mScsPanelAction);
        mScsPanelAction->setEnabled(subWindow != 0);
        mScsPanelAction->setChecked(subWindow && subWindow->isScsPanelVisible());
    }
}

void MainWindow::updateRecentFileActions()
{
    QSettings settings;
    QStringList files = settings.value(Config::settingsRecentFileList).toStringList();

    int numRecentFiles = qMin(files.size(), (int)MaxRecentFiles);

    for (int i = 0; i < numRecentFiles; ++i)
    {
        QString text = tr("&%1 %2").arg(i + 1).arg(QFileInfo(files[i]).fileName());
        recentFileActs[i]->setText(text);
        recentFileActs[i]->setData(files[i]);
        recentFileActs[i]->setVisible(true);
    }
    for (int j = numRecentFiles; j < MaxRecentFiles; ++j)
        recentFileActs[j]->setVisible(false);

    separatorAct->setVisible(numRecentFiles > 0);
    updateWelcomePage();
}

void MainWindow::updateWindowTitle()
{
    QWidget *window = mTabWidget->currentWidget();

    if (window != 0)
    {
        setWindowTitle(tr("%1 — KBE Studio %2")
                       .arg(mTabWidget->tabTextFor(window), VERSION_STR));
    }else
    {
        setWindowTitle(tr("KBE Studio %1 — knowledge base editor")
                       .arg(VERSION_STR));
    }
}

void MainWindow::onOpenRecentFile()
{
    QAction *action = qobject_cast<QAction *>(sender());
    if (action)
    {
        QString fn = action->data().toString();
        if(QFile::exists(fn))
            load(fn);
        else
        {
            QSettings settings;

            QStringList files = settings.value(Config::settingsRecentFileList).toStringList();
            files.removeAll(fn);
            settings.setValue(Config::settingsRecentFileList, files);

            updateRecentFileActions();

            QMessageBox::warning(this, qAppName(), tr("Can't load file.\nFile \"%1\" not found. ").arg(fn));
        }
    }
}

EditorInterface* MainWindow::createSubWindowByType(const QString& type)
{
    EditorInterface* childWindow = 0;

    if (PluginManager::instance()->getEditorFactoriesByType().contains(type))
        childWindow = PluginManager::instance()->createWindowByType(type);
    else
        return 0;

    mWidget2EditorInterface[childWindow->widget()] = childWindow;
    mTabWidget->addSubWindow(childWindow);
    childWindow->_setObserver(this);

    return childWindow;
}

EditorInterface* MainWindow::createSubWindowByExt(const QString& ext)
{
    EditorInterface* childWindow = 0;

    if (PluginManager::instance()->getEditorFactoriesByExt().contains(ext))
        childWindow = PluginManager::instance()->createWindowByExt(ext);
    else
        return 0;
    mWidget2EditorInterface[childWindow->widget()] = childWindow;
    mTabWidget->addSubWindow(childWindow);
    childWindow->_setObserver(this);

    return childWindow;
}

QString MainWindow::getSettingKeyValueForWindow(const QString& editorType) const
{
    return Config::settingsDocksGeometry + "/" + editorType;
}

void MainWindow::onFileNew()
{
    if (PluginManager::instance()->getEditorFactoriesByType().size() > 0)
    {
        NewFileDialog *fileNewDlg = new NewFileDialog(this);

        int dlgResult = fileNewDlg->exec();
        if (dlgResult == QDialog::Accepted)
        {
            if (!createSubWindowByType(fileNewDlg->selectedEditor()))
                QMessageBox::warning(this, tr("New document"),
                                     tr("Could not create an editor for this format."));
        }
    }
}

void MainWindow::onFileOpen(QString fileName)
{
    if (fileName.isNull())
    {
        QFileDialog::Options options;
        
        QString selectedFilter;
        QFileDialog dlg;

        dlg.setDirectory(mLastDir);
        fileName = dlg.getOpenFileName(this,
                                       tr("Open file"),
                                       "",
                                       PluginManager::instance()->openFilters(),
                                       &selectedFilter,
                                       options);
        if (!fileName.isEmpty())
            mLastDir = QFileInfo(fileName).absoluteDir();
    }

    if (!fileName.isEmpty() && QFile::exists(fileName))
    {
        if (!mTabWidget->activateTab(fileName))
            load(fileName);
        return;
    }
}

void MainWindow::load(QString fileName)
{
    QFileInfo fi(fileName);
    const QString ext = fi.suffix().toLower();
    if(PluginManager::instance()->getSupportedFilesExt().contains(ext))
    {
        // A .scs file is a project source paired with a .gwf graph: open it in
        // the SCg editor (which imports SCS), not in the standalone SCS text
        // editor.  The latter remains available through New -> SCS text.
        EditorInterface* childWindow = 0;
        if (ext == QLatin1String("scs") &&
            PluginManager::instance()->getEditorFactoriesByType().contains("scg"))
            childWindow = createSubWindowByType("scg");
        else
            childWindow = createSubWindowByExt(ext);

        if (!childWindow)
        {
            QMessageBox::warning(this, qAppName(), tr("Can't create editor for \"%1\"").arg(ext));
            return;
        }

        if (childWindow->loadFromFile(fileName))
        {
            QSettings settings;

            QStringList files = settings.value(Config::settingsRecentFileList).toStringList();
            files.removeAll(fileName);
            files.prepend(fileName);
            while (files.size() > MaxRecentFiles)
                files.removeLast();

            settings.setValue(Config::settingsRecentFileList, files);

            updateRecentFileActions();
        }

    } else
        QMessageBox::warning(this, qAppName(), tr("Can't load file.\nUnsupported file format \"%1\"").arg(ext));
}

bool MainWindow::saveWindow(EditorInterface* window, QString& name, const QString& ext)
{
    if(!name.isEmpty() && window)
    {
        bool retVal = false;

        if(PluginManager::instance()->getSupportedFilesExt().contains(ext))
        {
            const QFileInfo info(name);
            if (info.suffix().compare(ext, Qt::CaseInsensitive) != 0)
            {
                // Selecting the SCS filter for "project.gwf" should produce
                // "project.scs", not "project.gwf.scs".
                if (info.suffix().compare("gwf", Qt::CaseInsensitive) == 0 ||
                    info.suffix().compare("scs", Qt::CaseInsensitive) == 0)
                    name = info.dir().filePath(info.completeBaseName() + "." + ext);
                else
                    name += "." + ext;
            }

            retVal = window->saveToFile(name);
        } else
            QMessageBox::warning(this, qAppName(), tr("Can't save file.\nUnsupported file format \"%1\"").arg(ext));

        return retVal;
    }

    return false;
}

void MainWindow::onFileSave(QWidget* window)
{
    EditorInterface* childWindow = 0;

    Widget2EditorInterfaceMap::iterator it = mWidget2EditorInterface.find(window);
    if (it != mWidget2EditorInterface.end())
        childWindow = *it;

    if(!childWindow)
        childWindow = activeChild();

    if (!childWindow)
        return;

    if (!childWindow->isSaved())
    {
        QString fileName = childWindow->currentFileName();
        if(QFile::exists(fileName))
        {
            int dPos = fileName.lastIndexOf(".") + 1;
            QString ext = dPos > 0 ? fileName.mid(dPos).toLower() : QString();
            if (ext.isEmpty())
                onFileSaveAs(childWindow->widget());
            else
                saveWindow(childWindow, fileName, ext);
        }else
            onFileSaveAs(childWindow->widget());
    }
}

void MainWindow::onFileSaveAs(QWidget* window)
{
    EditorInterface* childWindow = 0;
    Widget2EditorInterfaceMap::iterator it = mWidget2EditorInterface.find(window);
    if (it != mWidget2EditorInterface.end())
        childWindow = *it;

    if(!childWindow)
        childWindow = activeChild();

    if (!childWindow)
        return;

    QString formatsStr = PluginManager::instance()->saveFilters(childWindow->supportedFormatsExt());
    QFileDialog::Options options;
    


    QString selectedFilter;
    QString suggested = childWindow->currentFileName();
    if (suggested.isEmpty())
        suggested = tr("untitled.gwf");
    QString fileName = mLastDir.absoluteFilePath(suggested);
    fileName = QFileDialog::getSaveFileName(this,
                                            tr("Save file to .."),
                                            fileName,
                                            formatsStr,
                                            &selectedFilter,
                                            options);
    if(fileName.isEmpty())
        return;

    mLastDir = QFileInfo(fileName).absoluteDir();
    int pos = selectedFilter.indexOf("*.");
    if (pos < 0)
    {
        QMessageBox::warning(this, tr("Save file"),
                             tr("Please choose a supported file format."));
        return;
    }
    pos += 2;
    int pos2 = selectedFilter.indexOf(")", pos);
    if (pos2 < 0)
        pos2 = selectedFilter.size();
    saveWindow(childWindow, fileName, selectedFilter.mid(pos, pos2 - pos).trimmed());

}

void MainWindow::onFileSaveAll()
{
    for (QWidget *widget : mTabWidget->subWindowList())
    {
        EditorInterface *editor = mWidget2EditorInterface.value(widget);
        if (editor && !editor->isSaved())
            onFileSave(widget);
    }
}

void MainWindow::onFileExportToImage()
{
    EditorInterface *editor = activeChild();
    if (!editor)
        return;

    const QString fileName = QFileDialog::getSaveFileName(
        this, tr("Export image"),
        mLastDir.absoluteFilePath(editor->currentFileName() + ".png"),
        tr("PNG image (*.png);;JPEG image (*.jpg)"),
        nullptr);

    if (fileName.isEmpty())
        return;

    QString target = fileName;
    if (QFileInfo(target).suffix().isEmpty())
        target += ".png";

    mLastDir = QFileInfo(target).absoluteDir();
    if (!editor->exportToImage(target))
        QMessageBox::warning(this, tr("Export image"),
                             tr("Could not export the document to \"%1\".").arg(fileName));
}

void MainWindow::onFileExit()
{
    close();
}

void MainWindow::onViewSettings()
{
    Q_ASSERT(mSettingsDialog);
    mSettingsDialog->show();
}

void MainWindow::onHelpAbout()
{
    QMessageBox::about(this, tr("About KBE"),
                       tr("<table><tr valign=\"middle\"><td align=\"left\"><img src=\"%1\"></td>"
                          "<td>%2 %3: %4 <br> <br> Site: "
                          "<STYLE type=\"text/css\">"
                          "a:link {text-decoration: none}"
                          "</STYLE>"
                          "<a href=\"http://www.ostis.net\">http://www.ostis.net</a>"
                          "<br> <br>Copyright  OSTIS.net</td></tr><tr>"
                          "<td></td><td>%5:<ul>"
                          "<li>Denis Koronchik</li>"
                          "<li>Gumbar Ilya (zooner)</li>"
                          "<li>Harkunov Evgeny (filosov)</li>"
                          "<li>BlackPymer (KBE Studio fork)</li>"
                          "</ul>%6:<ul>"
                          "<li>Witkowsky Dmitry (wagos)</li>"
                          "<li>Aliaksei Palkanau (lifus)</li>"
                          "<li>Nikita Grishko (Gr1N)</li>"
                          "<li>Denis Klimenko</li>"
                          "<li>Konstantin Savon (Konstantsin)</li>"
                          "<li>Sergei Yakimchik (Gudini)</li>"
                          "<li>Lapitsky Artem</li>"
                          "<li>Eugen Zakharich</li>"
                          "<li>Pavel Karpan (pioneer)</li>"
                          "<li>Dmitry Kolb (skif-sarmat)</li>"
                          "</ul>"
                          "</td></tr></table>")
                       .arg(QString(":/media/icons/help-about-logo.png"))
                       .arg(tr("Knowledge Base source Editor "))
                       .arg(tr("version"))
                       .arg(VERSION.toString())
                       .arg(tr("Authors"))
                       .arg(tr("Contributors")));
}

void MainWindow::onHelpAboutQt()
{
    QMessageBox::aboutQt(this, "About Qt");
}

void MainWindow::onFeedback()
{
    QMessageBox::about(this, tr("Feedback"),
                       QString("%1 <a href=\"http://forum.ostis.net/viewtopic.php?f=7&t=3\">%2</a>."
                               "<br/>%3 <a href=\"%4\">%5</a>.")
                       .arg(tr("Founded errors and new ideas you can write in"))
                       .arg(tr("forum"))
                       .arg(tr("Also you can find our contact information on "))
                       .arg("http://www.ostis.net/feedback.html")
                       .arg(tr("site")));
}

void MainWindow::onGuide()
{
    GuideDialog dlg;
    dlg.exec();
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    switch (event->type())
    {
    case QEvent::LanguageChange:
        ui->retranslateUi(this);
        break;
    default:
        break;
    }
}

void MainWindow::showEvent(QShowEvent *event)
{
    Q_UNUSED(event);
}

void MainWindow::updateDockWidgets(bool visible)
{
    Q_ASSERT_X(mLastActiveWindow,
               "void MainWindow::updateDockWidgets(bool hide)",
               "window must be activated first!");

    QString windowClassName = mLastActiveWindow->widget()->metaObject()->className();
    if(!visible)
    {
        mStates[windowClassName] = saveState();
        QMap<QString, QDockWidget*>::const_iterator it = mDockWidgets.begin();
        while(it != mDockWidgets.end())
        {
            it.value()->close();
            ++it;
        }
    }else
    {
        if(!mStates.contains(windowClassName))
        {
            // Read window state from settings.
            QSettings settings;
            mStates[windowClassName] = settings.value(getSettingKeyValueForWindow(windowClassName)).toByteArray();
        }

        QByteArray b = mStates[windowClassName];

        foreach(QWidget* w, mLastActiveWindow->widgetsForDocks())
        {
            if(!mDockWidgets.contains(w->objectName()))
            {
                QDockWidget* d = new QDockWidget(w->windowTitle(), this);
                mDockWidgets[w->objectName()] = d;
                d->setObjectName(w->objectName());
            }
            mDockWidgets[w->objectName()]->setWidget(w);

            if(b.isEmpty())
                addDockWidget(Qt::RightDockWidgetArea, mDockWidgets[w->objectName()]);
        }

        if(!b.isEmpty())
            restoreState(b);
    }
}

void MainWindow::subWindowHasChanged(int index)
{
    if (mLastActiveWindow)
    {
        mLastActiveWindow->deactivate(this);
        updateDockWidgets(false);
    }

    mLastActiveWindow = 0;

    QWidget* window = mTabWidget->widget(index);
    if (window)
    {
        Q_ASSERT(mWidget2EditorInterface.contains(window));

        mLastActiveWindow = mWidget2EditorInterface[window];

        Q_ASSERT(mLastActiveWindow);
        mLastActiveWindow->activate(this);

        updateDockWidgets(true);
    }

    updateWindowTitle();
}

bool MainWindow::windowWillBeClosed(QWidget* w)
{
    QMap<QWidget*, EditorInterface*>::iterator it = mWidget2EditorInterface.find(w);


    Q_ASSERT_X( it != mWidget2EditorInterface.end(),
               "void MainWindow::windowWillBeClosed(QWidget *w)",
               "There are no conversion to editor interface for a given window");

    // Automated screenshots must not block on a save prompt.
    if (qApp->property("kbe-screenshot-mode").toBool())
    {
        it.value()->_setObserver(0);
        mWidget2EditorInterface.erase(it);
        return true;
    }

    // check if it saved
    EditorInterface *editor = it.value();
    if (!editor->isSaved())
    {
        QString fileName = editor->currentFileName();

        if(fileName.isEmpty())
            //: Appers after 'Do you want to save changes in '
            fileName = tr("newly created document");

        int question = QMessageBox::question(this, tr("Save changes"),
                                             tr("Do you want to save changes in %1 ?").arg(fileName),
                                             QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::Yes);

        if (question == QMessageBox::Yes)
        {
            onFileSave(w);
            // Save As can be cancelled, and either project file can fail.
            // Leave the tab and its observer intact in both cases.
            if (!editor->isSaved())
                return false;
        }
        else if (question != QMessageBox::No)
            return false;
    }

    editor->_setObserver(0);

    // Never leave a collaboration session (or the dialog) pointing at a
    // document that is about to be destroyed.  This must happen even after
    // the session was already stopped, otherwise a later Live-menu action or
    // application shutdown dereferences the destroyed editor.
    if (mCollabEditor == editor)
    {
        const bool active = (mCollabServer && mCollabServer->isRunning()) ||
                            (mCollabClient && mCollabClient->isJoined());
        if (active)
            onStopCollaboration();
        else
            clearCollaborationCursors();

        if (mCollabDialog)
        {
            delete mCollabDialog;
            mCollabDialog = 0;
        }
        mCollabEditor = 0;
    }

    mWidget2EditorInterface.remove(w);
    return true;
}

void MainWindow::saveLayout() const
{
    QSettings settings;

    // Save window geometry (width, height) and layout
    settings.setValue(Config::settingsMainWindowGeometry, saveGeometry());

    // Save layouts for all used editor types.
    QMap<QString, QByteArray>::const_iterator i;
    for(i = mStates.constBegin(); i != mStates.constEnd() ; i++)
    {
        settings.setValue(getSettingKeyValueForWindow(i.key()), i.value());
    }
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    // close all child windows
    QList<QWidget*> widgets = mWidget2EditorInterface.keys();
    QWidget *widget = 0;
    foreach (widget, widgets)
    {
        if(!mTabWidget->onCloseWindow(widget))
        {
            event->ignore();
            return;
        }
    }

    if (mCollabClient)
        mCollabClient->leave();
    if (mCollabServer)
        mCollabServer->stop();

    saveLayout();
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    event->acceptProposedAction();
}

void MainWindow::dragMoveEvent(QDragMoveEvent *event)
{
    event->acceptProposedAction();
}

void MainWindow::dragLeaveEvent(QDragLeaveEvent *event)
{
    event->accept();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    QList<QUrl> urls = event->mimeData()->urls();
    QList<QUrl>::iterator it = urls.begin();
    for(; it != urls.end(); it++)
    {
        QString fileName = it->toLocalFile();
        if(QFile::exists(fileName))
            load(fileName);
    }
    event->acceptProposedAction();
}


