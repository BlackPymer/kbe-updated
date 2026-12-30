/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "scgwindow.h"

#include <QToolBar>
#include <QApplication>
#include <QClipboard>
#include <QAction>
#include <QUndoStack>
#include <QComboBox>
#include <QLineEdit>
#include <QMimeData>
#include <QActionGroup>
#include <QBoxLayout>
#include <QMainWindow>
#include <QMenuBar>
#include <QMenu>
#include <QToolButton>
#include <QFileDialog>
#include <QSettings>
#include <QPalette>
#include <QEvent>
#include <QLabel>
#include <QHBoxLayout>
#include <QSet>
#include <QUuid>
#include <QImage>
#include <QPainter>
#include <QSplitter>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QSaveFile>
#include <QMessageBox>
#include <QTextStream>
#include <QSignalBlocker>
#include <QEvent>
#include <QMouseEvent>
#include <QTimer>
#include <QElapsedTimer>
#include <cmath>

#include "scs/scspanel.h"
#include "scs/scsconverter.h"

#include "scglayoutmanager.h"
#include "arrangers/scgarrangervertical.h"
#include "arrangers/scgarrangerhorizontal.h"
#include "arrangers/scgarrangergrid.h"
#include "arrangers/scgarrangertuple.h"

#include "select/scgselectinputoutput.h"
#include "select/scgselectsubgraph.h"

#include "scgplugin.h"
#include "scgconfig.h"
#include "scgexportimage.h"

#include "scgfindwidget.h"
#include "scgnode.h"
#include "scgpair.h"
#include "scgbus.h"
#include "scgcontour.h"
#include "scgview.h"
#include "scgminimap.h"
#include "gwf/gwffileloader.h"
#include "gwf/gwffilewriter.h"
#include "gwf/gwfobjectinforeader.h"
#include "scgtemplateobjectbuilder.h"
#include "config.h"
#include "scgundoview.h"
#include "interfaces/iconpainter.h"


const QString SCgWindow::SupportedPasteMimeType = "text/KBE-gwf";

const QStringList SCgWindow::mScales = QStringList()<< "25" << "50"
                                                    << "75" << "100"
                                                    << "125" << "150"
                                                    << "175" << "200";
const int SCgWindow::mScaleChangeStep = 25;
const qreal SCgWindow::minScale = 0.20;
const qreal SCgWindow::maxScale = 9.99;

namespace {

bool isLegacyKbeScsText(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.contains(QLatin1String("// kbe-contours-managed")))
        return true;
    const QString firstLine = trimmed.section(QLatin1Char('\n'), 0, 0).trimmed();
    return firstLine.startsWith(QLatin1String("// kbe-node "));
}

} // namespace

SCgWindow::SCgWindow(const QString& _windowTitle, QWidget *parent)
    : QWidget(parent)
    , mView(0)
    , mScene(0)
    , mZoomFactorLine(0)
    , mMinimap(0)
    , mUndoView(0)
    , mFindWidget(0)
    , mScsPanel(0)
    , mSplitter(0)
    , mActionScsPanel(0)
    , mUpdatingScs(false)
    , mScsDirty(false)
    , mLocalCursorVisible(false)
    , mLocalCursorInText(false)
    , mLocalCursorText(-1)
    , mCursorAnimationTimer(0)
    , mCursorAnimationLastMs(0)
    , mStatusBarWidget(0)
    , mStatusMode(0)
    , mStatusStats(0)
    , mStatusZoom(0)
    , mToolBar(0)
    , mUndoStack(0)
    , mEditMenu(0)
    , mActionUndo(0)
    , mActionRedo(0)
    , mActionFind(0)
{
    setWindowTitle(_windowTitle + QStringLiteral("[*]"));
    mCursorAnimationClock.start();
    mCursorAnimationTimer = new QTimer(this);
    mCursorAnimationTimer->setInterval(16);
    connect(mCursorAnimationTimer, &QTimer::timeout, this, [this]() {
        advanceCursorAnimations(mCursorAnimationClock.elapsed());
        pushAnimatedCursors();
        if (!cursorsAreAnimating())
            mCursorAnimationTimer->stop();
    });

    mUndoStack = new QUndoStack(this);
    /////////////////////////////////////////////////
    //Creating main environment
    mView = new SCgView(0, this);
    mScene = new SCgScene(mUndoStack, mView);
    mView->setScene(mScene);
    mView->setSceneRect(0, 0, 1000, 1000);

    mFindWidget = new SCgFindWidget(this);
    connect(mFindWidget, SIGNAL(findNext()), this, SLOT(findNext()));
    connect(mFindWidget, SIGNAL(findPrevious()), this, SLOT(findPrevious()));
    connect(mFindWidget, SIGNAL(find(QString)), this, SLOT(findTextChanged(QString)));

    // Bottom status strip: mode, number of objects, zoom.
    mStatusBarWidget = new QWidget(this);
    mStatusBarWidget->setObjectName("scgStatusBar");
    QHBoxLayout *statusLayout = new QHBoxLayout(mStatusBarWidget);
    statusLayout->setContentsMargins(6, 0, 8, 0);
    statusLayout->setSpacing(8);

    mStatusMode = new QLabel(mStatusBarWidget);
    mStatusMode->setObjectName("modeBadge");
    mStatusStats = new QLabel(mStatusBarWidget);
    mStatusZoom = new QLabel(mStatusBarWidget);

    statusLayout->addWidget(mStatusMode);
    statusLayout->addWidget(mStatusStats);
    statusLayout->addStretch(1);
    statusLayout->addWidget(mStatusZoom);

    mScsPanel = new SCgScsPanel(this);
    mSplitter = new QSplitter(Qt::Horizontal, this);
    mSplitter->setObjectName(QStringLiteral("scgScsSplitter"));
    mSplitter->setChildrenCollapsible(false);
    mSplitter->addWidget(mView);
    mSplitter->addWidget(mScsPanel);
    mSplitter->setStretchFactor(0, 3);
    mSplitter->setStretchFactor(1, 2);
    mSplitter->setSizes(QList<int>() << 760 << 420);
    connect(mScsPanel, &SCgScsPanel::sourceChanged, this, [this]() {
        if (mUpdatingScs || mScsDirty)
            return;
        mScsDirty = true;
        setWindowModified(true);
        emitEvent(EditorObserverInterface::ContentChanged);
    });
    connect(mScsPanel, &SCgScsPanel::textEdited,
            this, &SCgWindow::onScsTextEdited);
    connect(mScsPanel, &SCgScsPanel::sceneCoordinateHovered,
            this, &SCgWindow::highlightSceneCoordinate);
    connect(mScsPanel, &SCgScsPanel::sceneArrowHovered,
            this, &SCgWindow::highlightSceneArrow);
    connect(mScsPanel, &SCgScsPanel::sceneCoordinateCleared,
            this, &SCgWindow::clearSceneCoordinateHighlight);
    mView->viewport()->installEventFilter(this);
    if (mScsPanel->editorViewport())
    {
        mScsPanel->editorViewport()->setMouseTracking(true);
        mScsPanel->editorViewport()->installEventFilter(this);
    }

    QVBoxLayout *layout = new QVBoxLayout;
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(mSplitter, 1);
    layout->addWidget(mStatusBarWidget);
    layout->addWidget(mFindWidget);

    setLayout(layout);

    connect(mScene, &QGraphicsScene::changed, this, [this]() { updateStatusBar(); });
    connect(mScene, &SCgScene::drawingFinished, this, [this]() {
        // Collaboration may have deferred a remote snapshot while the user
        // was drawing.  Re-run the normal change notification so it can be
        // merged/applied now that the gesture is over.
        emitEvent(EditorObserverInterface::ContentChanged);
    });
    connect(mScene, &SCgScene::editModeChanged, this, [this](int) { updateStatusBar(); });
    updateStatusBar();

    setAttribute(Qt::WA_DeleteOnClose);
    connect(mUndoStack, SIGNAL(cleanChanged(bool)), this, SLOT(stackCleanStateChanged(bool)));

    // QUndoStack::cleanChanged() only fires when the saved/unsaved *state*
    // flips.  Collaboration needs an event for every edit, including the
    // second, third, ... command while the document is already dirty.
    connect(mUndoStack, &QUndoStack::indexChanged, this, [this](int) {
        updateStatusBar();
        if (!mUpdatingScs)
        {
            mScsDirty = true;
            regenerateScsFromGraph();
            emitEvent(EditorObserverInterface::ContentChanged);
        }
    });

    /////////////////////////////////////////////////

    // Create widgets, which will be added into dock area of main window.
    createWidgetsForDocks();

    createActions();

    createToolBar();

    applyTheme();
}

SCgWindow::~SCgWindow()
{
    // Destroy the undo stack first: commands may own detached scene objects.
    // The scene (and the minimap, which is a child of the view viewport) is
    // destroyed together with the view afterwards.  Deleting mMinimap here
    // used to double-free it on exit.
    delete mToolBar;
    mToolBar = 0;

    // Deleting the undo stack emits indexChanged(); do not fire collaboration
    // notifications while the window's other members are being destroyed.
    if (mUndoStack)
    {
        mUndoStack->blockSignals(true);
        mUndoStack->disconnect(this);
    }
    delete mUndoStack;
    mUndoStack = 0;

    delete mFindWidget;
    mFindWidget = 0;
    delete mUndoView;
    mUndoView = 0;

    delete mMinimap;
    mMinimap = 0;

    delete mView;
    mView = 0;
}

QUndoStack* SCgWindow::undoStack() const
{
    return mUndoStack;
}

void SCgWindow::createActions()
{
    mActionFind = new QAction(findIcon("edit-find.png"), tr("&Find by Identifier..."), this);
    mActionFind->setShortcuts(QKeySequence::Find);
    mActionFind->setIcon(QIcon::fromTheme("edit-find", findIcon("edit-find.png")));
    this->addAction(mActionFind);
    connect(mActionFind, SIGNAL(triggered()), this, SLOT(showTextSearch()));

    mActionScsPanel = new QAction(tr("SCS code panel"), this);
    mActionScsPanel->setCheckable(true);
    mActionScsPanel->setChecked(true);
    mActionScsPanel->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+S")));
    mActionScsPanel->setToolTip(tr("Show/hide the SCS source of this graph"));
    connect(mActionScsPanel, &QAction::toggled,
            this, &SCgWindow::onToggleScsPanel);
    this->addAction(mActionScsPanel);

    mActionUndo = mUndoStack->createUndoAction(this, tr("Undo"));//new QAction(tr("Undo"),this);
    mActionUndo->setEnabled(false);
    mActionUndo->setShortcut(QKeySequence::Undo);
    this->addAction(mActionUndo);
    mActionUndo->setIcon(QIcon::fromTheme("edit-undo", findIcon("edit-undo.png")));

    mActionRedo = mUndoStack->createRedoAction(this, tr("Redo"));//new QAction(tr("Redo"),this);
    mActionRedo->setEnabled(false);
    mActionRedo->setShortcut(QKeySequence::Redo);
    this->addAction(mActionRedo);
    mActionRedo->setIcon(QIcon::fromTheme("edit-redo", findIcon("edit-redo.png")));

//    mActionMinMap = new QAction(tr("Minimap"), this);
//    mActionMinMap->setCheckable(true);
//    mActionMinMap->setShortcuts();
//    fi.setFile();
//    mActionMinMap->setIcon(QIcon(fi.absoluteFilePath()));
//    connect(mActionMinMap, SIGNAL(triggered(bool)), this, SLOT(setVisibleMinMap(bool)));
}

void SCgWindow::createWidgetsForDocks()
{
    //Creating widgets for docks
    mMinimap = new SCgMinimap(mView, this);
    mMinimap->setWindowTitle(tr("Mini map"));
    mMinimap->setObjectName("Mini map");

    mUndoView = new SCgUndoView(this);
    mUndoView->setStack(mUndoStack);
    mUndoView->setWindowTitle(tr("History"));
    mUndoView->setObjectName("History");

    //Register this widgets
    mWidgetsForDocks.push_back(mUndoView);
    mWidgetsForDocks.push_back(mMinimap);
}


void SCgWindow::createToolBar()
{
    mToolBar = new QToolBar(this);

    mToolBar->setIconSize(QSize(26, 26));
    mToolBar->setToolButtonStyle(Qt::ToolButtonIconOnly);

    QActionGroup* group = new QActionGroup(mToolBar);

    // Select mode
    QAction *action = new QAction(findIcon("tool-select.png"), tr("Selection mode"), mToolBar);
    action->setProperty("iconName", "tool-select.png");
    action->setCheckable(true);
    action->setChecked(true);
    action->setShortcut(QKeySequence(tr("1", "Selection mode")));
    group->addAction(action);
    mToolBar->addAction(action);
    mMode2Action[SCgScene::Mode_Select] = action;
    connect(action, SIGNAL(triggered()), this, SLOT(onSelectMode()));

    //Pair creation mode
    action = new QAction(findIcon("tool-pair.png"), tr("Pair creation mode"), mToolBar);
    action->setProperty("iconName", "tool-pair.png");
    action->setCheckable(true);
    action->setShortcut(QKeySequence(tr("2", "Pair creation mode")));
    group->addAction(action);
    mToolBar->addAction(action);
    mMode2Action[SCgScene::Mode_Pair] = action;
    connect(action, SIGNAL(triggered()), this, SLOT(onPairMode()));

    //Bus creation mode
    action = new QAction(findIcon("tool-bus.png"), tr("Bus creation mode"), mToolBar);
    action->setProperty("iconName", "tool-bus.png");
    action->setCheckable(true);
    action->setShortcut(QKeySequence(tr("3", "Bus creation mode")));
    group->addAction(action);
    mToolBar->addAction(action);
    mMode2Action[SCgScene::Mode_Bus] = action;
    connect(action, SIGNAL(triggered()), this, SLOT(onBusMode()));

    //Contour creation mode
    action = new QAction(findIcon("tool-contour.png"), tr("Contour creation mode"), mToolBar);
    action->setProperty("iconName", "tool-contour.png");
    action->setCheckable(true);
    action->setShortcut(QKeySequence(tr("4", "Contour creation mode")));
    group->addAction(action);
    mToolBar->addAction(action);
    mMode2Action[SCgScene::Mode_Contour] = action;
    connect(action, SIGNAL(triggered()), this, SLOT(onContourMode()));
    //
    mToolBar->addSeparator();
    //

    // Align group.  Use a toolbar action with a menu instead of addWidget():
    // the toolbar then lays it out on exactly the same axis as mode actions.
    QAction *alignAction = new QAction(findIcon("tool-align.png"), tr("Alignment"), mToolBar);
    alignAction->setProperty("iconName", "tool-align.png");
    QMenu *alignMenu = new QMenu(mToolBar);
    alignAction->setMenu(alignMenu);
    alignAction->setToolTip(tr("Alignment"));
    mToolBar->addAction(alignAction);
    QToolButton *alignButton = qobject_cast<QToolButton*>(mToolBar->widgetForAction(alignAction));
    if (alignButton)
    {
        alignButton->setPopupMode(QToolButton::InstantPopup);
        alignButton->setFixedSize(34, 34);
    }

    //Grid alignment
    action = new QAction(findIcon("tool-align-grid.png"), tr("Grid alignment"), mToolBar);
    action->setProperty("iconName", "tool-align-grid.png");
    action->setCheckable(false);
    action->setShortcut(QKeySequence(tr("5", "Grid alignment")));
    alignMenu->addAction(action);
    connect(action, SIGNAL(triggered()), this, SLOT(onGridAlignment()));

    // tuple alignment
    action = new QAction(findIcon("tool-align-tuple.png"), tr("Tuple alignment"), mToolBar);
    action->setProperty("iconName", "tool-align-tuple.png");
    action->setCheckable(false);
    action->setShortcut(QKeySequence(tr("6", "Tuple alignment")));
    alignMenu->addAction(action);
    connect(action, SIGNAL(triggered()), this, SLOT(onTupleAlignment()));

    //Vertical alignment
    action = new QAction(findIcon("tool-align-vert.png"), tr("Vertical alignment"), mToolBar);
    action->setProperty("iconName", "tool-align-vert.png");
    action->setCheckable(false);
    action->setShortcut(QKeySequence(tr("7", "Vertical alignment")));
    alignMenu->addAction(action);
    connect(action, SIGNAL(triggered()), this, SLOT(onVerticalAlignment()));

    //Horizontal alignment
    action = new QAction(findIcon("tool-align-horz.png"), tr("Horizontal alignment"), mToolBar);
    action->setProperty("iconName", "tool-align-horz.png");
    action->setCheckable(false);
    action->setShortcut(QKeySequence(tr("8", "Horizontal alignment")));
    alignMenu->addAction(action);
    connect(action, SIGNAL(triggered()), this, SLOT(onHorizontalAlignment()));

    // Selection group, same toolbar-action layout as the align group.
    QAction *selectGroupAction = new QAction(findIcon("tool-select-group.png"),
                                             tr("Selection group"), mToolBar);
    selectGroupAction->setProperty("iconName", "tool-select-group.png");
    QMenu *selectMenu = new QMenu(mToolBar);
    selectGroupAction->setMenu(selectMenu);
    selectGroupAction->setToolTip(tr("Selection group"));
    mToolBar->addAction(selectGroupAction);
    QToolButton *selectButton = qobject_cast<QToolButton*>(mToolBar->widgetForAction(selectGroupAction));
    if (selectButton)
    {
        selectButton->setPopupMode(QToolButton::InstantPopup);
        selectButton->setFixedSize(34, 34);
    }

    // input/output selection
    action = new QAction(findIcon("tool-select-inout.png"), tr("Select input/output"), mToolBar);
    action->setProperty("iconName", "tool-select-inout.png");
    action->setCheckable(false);
    selectMenu->addAction(action);
    connect(action, SIGNAL(triggered()), this, SLOT(onSelectInputOutput()));

    // sbgraph selection
    action = new QAction(findIcon("tool-select-subgraph.png"), tr("Select subgraph"), mToolBar);
    action->setProperty("iconName", "tool-select-subgraph.png");
    action->setCheckable(false);
    selectMenu->addAction(action);
    connect(action, SIGNAL(triggered()), this, SLOT(onSelectSubgraph()));

    mToolBar->addSeparator();

    action = new QAction(findIcon("tool-export-image.png"), tr("Export image"), mToolBar);
    action->setProperty("iconName", "tool-export-image.png");
    action->setCheckable(false);
    action->setShortcut(QKeySequence(tr("0", "Export image")));
    mToolBar->addAction(action);
    connect(action, SIGNAL(triggered()), this, SLOT(onExportImage()));

    mToolBar->addAction(mActionScsPanel);

    //
    mToolBar->addSeparator();
    //
    //Zoom in
    action = new QAction(findIcon("tool-zoom-in.png"), tr("Zoom in"), mToolBar);
    action->setProperty("iconName", "tool-zoom-in.png");
    action->setCheckable(false);
    action->setShortcut(QKeySequence(tr("+", "Zoom in")));
    mToolBar->addAction(action);
    connect(action, SIGNAL(triggered()), this, SLOT(onZoomIn()));

    //Scale combobox
    QComboBox* b = new QComboBox(mToolBar);
    b->setEditable(true);
    b->setInsertPolicy(QComboBox::NoInsert);
    b->addItems(SCgWindow::mScales);
    b->setCurrentIndex(mScales.indexOf("100"));
    mZoomFactorLine = b->lineEdit();
    mZoomFactorLine->setInputMask("D90%");
    mToolBar->addWidget(b);
    connect(mZoomFactorLine, SIGNAL(textChanged(const QString&)), mView, SLOT(setScale(const QString&)));
    connect(mView, SIGNAL(scaleChanged(qreal)), this, SLOT(onViewScaleChanged(qreal)));

    //Zoom out
    action = new QAction(findIcon("tool-zoom-out.png"), tr("Zoom out"), mToolBar);
    action->setProperty("iconName", "tool-zoom-out.png");
    action->setCheckable(false);
    action->setShortcut(QKeySequence(tr("-", "Zoom out")));
    mToolBar->addAction(action);
    connect(action, SIGNAL(triggered()), this, SLOT(onZoomOut()));

    mToolBar->setWindowTitle(tr("SCg Tools"));
    mToolBar->setObjectName("SCgMainToolBar");

    //! @bug toolbar state is not saved
    mToolBar->setMovable(false);
}

QIcon SCgWindow::findIcon(const QString &iconName)
{
    static const QSet<QString> known = {
        "select", "pair", "bus", "contour",
        "align-grid", "align-tuple", "align-vert", "align-horz",
        "select-inout", "select-subgraph", "export-image",
        "zoom-in", "zoom-out", "undo", "redo",
        "find", "copy", "cut", "paste", "delete", "select-all"
    };

    QString base = iconName;
    base.remove(".png");
    if (base == "tool-align")
        base = "align-grid";
    else if (base == "tool-select-group")
        base = "select-subgraph";
    else if (base.startsWith("tool-"))
        base = base.mid(5);
    else if (base.startsWith("edit-"))
        base = base.mid(5);
    if (known.contains(base))
    {
        const QColor color = IconPainter::foreground();
        const QColor accent = qApp->palette().color(QPalette::Highlight);
        QIcon icon;
        icon.addPixmap(IconPainter::draw(base, color, 30), QIcon::Normal, QIcon::Off);
        icon.addPixmap(IconPainter::draw(base, accent, 30), QIcon::Normal, QIcon::On);
        icon.addPixmap(IconPainter::draw(base, color, 30), QIcon::Active, QIcon::Off);
        icon.addPixmap(IconPainter::draw(base, accent, 30), QIcon::Selected, QIcon::On);
        return icon;
    }

    return QIcon(":/scg/media/icons/" + iconName);
}

QIcon SCgWindow::icon() const
{
    return findIcon("mime_type.png");
}

bool SCgWindow::isScsPanelVisible() const
{
    return mScsPanel && !mScsPanel->isHidden();
}

void SCgWindow::highlightSceneCoordinate(const QPointF &position)
{
    if (!mScene || !mView)
        return;
    SCgObject *best = 0;
    qreal bestDistance = 3.0;
    for (QGraphicsItem *item : mScene->items())
    {
        if (!item || (item->type() != SCgNode::Type &&
                      item->type() != SCgContour::Type))
            continue;
        SCgObject *object = static_cast<SCgObject*>(item);
        if (object->isDead())
            continue;
        const qreal distance = QLineF(object->scenePos(), position).length();
        if (distance < bestDistance)
        {
            bestDistance = distance;
            best = object;
        }
    }
    mScene->clearSelection();
    if (best)
    {
        best->setSelected(true);
        mView->ensureVisible(best, 80, 80);
    }
}

void SCgWindow::highlightSceneArrow(const QVector<QPointF> &points)
{
    if (!mScene || !mView || points.size() < 2)
        return;
    SCgPair *best = 0;
    qreal bestError = 1e9;
    for (QGraphicsItem *item : mScene->items())
    {
        if (!item || item->type() != SCgPair::Type)
            continue;
        SCgPair *pair = static_cast<SCgPair*>(item);
        if (pair->isDead())
            continue;
        const QVector<QPointF> scene = pair->scenePoints();
        if (scene.size() != points.size())
            continue;
        qreal error = 0.0;
        for (int i = 0; i < points.size(); ++i)
            error += QLineF(scene.at(i), points.at(i)).length();
        if (error < bestError)
        {
            bestError = error;
            best = pair;
        }
    }
    mScene->clearSelection();
    if (best && bestError <= qMax(1.0, points.size() * 0.75))
    {
        best->setSelected(true);
        mView->ensureVisible(best, 80, 80);
    }
}

void SCgWindow::clearSceneCoordinateHighlight()
{
    if (mScene)
        mScene->clearSelection();
}

bool SCgWindow::localCollaborationCursor(CollaborationCursor *cursor) const
{
    if (!cursor)
        return false;

    cursor->visible = false;
    cursor->inText = false;
    cursor->textPosition = -1;
    cursor->scenePosition = QPointF();

    // While the SCS editor has focus, the text caret is the useful pointer.
    if (mScsPanel && mScsPanel->isVisible() && mScsPanel->editorHasFocus())
    {
        cursor->visible = true;
        cursor->inText = true;
        cursor->textPosition = mScsPanel->currentCursorPosition();
        return true;
    }

    if (!mLocalCursorVisible)
        return true;

    if (mLocalCursorInText && mScsPanel && mScsPanel->isVisible())
    {
        cursor->visible = true;
        cursor->inText = true;
        cursor->textPosition = mLocalCursorText;
    }
    else if (!mLocalCursorInText)
    {
        cursor->visible = true;
        cursor->scenePosition = mLocalCursorScene;
    }
    return true;
}

void SCgWindow::setCollaborationCursors(const QVector<CollaborationCursor> &cursors)
{
    const qint64 now = mCursorAnimationClock.elapsed();
    advanceCursorAnimations(now);

    mCursorTargets = cursors;
    QSet<QString> activeNames;
    for (const CollaborationCursor &target : cursors)
    {
        activeNames.insert(target.name);
        QHash<QString, CursorAnimationState>::iterator it =
                mCursorAnimations.find(target.name);
        if (it == mCursorAnimations.end())
        {
            CursorAnimationState state;
            state.cursor = target;
            state.position = target.scenePosition;
            state.sceneTarget = target.scenePosition;
            state.textPosition = target.textPosition;
            state.textTarget = target.textPosition;
            mCursorAnimations.insert(target.name, state);
            continue;
        }

        CursorAnimationState &state = it.value();
        const bool modeChanged = (state.cursor.inText != target.inText);
        const bool reappeared = (!state.cursor.visible && target.visible);

        state.cursor.name = target.name;
        state.cursor.color = target.color;
        state.cursor.inText = target.inText;
        state.cursor.visible = target.visible;
        state.sceneTarget = target.scenePosition;
        state.textTarget = target.textPosition;

        if (modeChanged || reappeared)
        {
            // Jumping between the graph and the SCS panel (or returning from
            // outside the viewport) should not fly across the whole window.
            state.position = target.scenePosition;
            state.velocity = QPointF();
            state.textPosition = target.textPosition;
            state.textVelocity = 0.0;
        }
    }

    for (auto it = mCursorAnimations.begin(); it != mCursorAnimations.end(); )
    {
        if (!activeNames.contains(it.key()))
            it = mCursorAnimations.erase(it);
        else
            ++it;
    }

    advanceCursorAnimations(now);
    pushAnimatedCursors();
    if (cursorsAreAnimating())
    {
        if (!mCursorAnimationTimer->isActive())
            mCursorAnimationTimer->start();
    }
    else
        mCursorAnimationTimer->stop();
}

void SCgWindow::advanceCursorAnimations(qint64 nowMs)
{
    qint64 elapsedMs = nowMs - mCursorAnimationLastMs;
    if (mCursorAnimationLastMs == 0 || elapsedMs < 0)
        elapsedMs = 0;
    mCursorAnimationLastMs = nowMs;
    if (elapsedMs <= 0 || mCursorAnimations.isEmpty())
        return;

    const qreal dt = qMin<qreal>(elapsedMs / 1000.0, 0.25);
    // Critically damped spring: smooth, non-linear easing with continuous
    // velocity, so retargeting mid-motion never looks like a teleport.
    const qreal omega = 24.0;
    const qreal decay = std::exp(-omega * dt);

    for (auto it = mCursorAnimations.begin(); it != mCursorAnimations.end(); ++it)
    {
        CursorAnimationState &state = it.value();
        if (!state.cursor.visible)
            continue;

        if (state.cursor.inText)
        {
            const qreal delta = state.textPosition - state.textTarget;
            const qreal temp = (state.textVelocity + omega * delta) * dt;
            state.textVelocity = (state.textVelocity - omega * temp) * decay;
            state.textPosition = state.textTarget + (delta + temp) * decay;
            if (qAbs(state.textPosition - state.textTarget) < 0.005 &&
                qAbs(state.textVelocity) < 0.05)
            {
                state.textPosition = state.textTarget;
                state.textVelocity = 0.0;
            }
        }
        else
        {
            const QPointF delta = state.position - state.sceneTarget;
            const QPointF temp = (state.velocity + omega * delta) * dt;
            state.velocity = (state.velocity - omega * temp) * decay;
            state.position = state.sceneTarget + (delta + temp) * decay;
            if (QLineF(state.position, state.sceneTarget).length() < 0.01 &&
                state.velocity.manhattanLength() < 0.05)
            {
                state.position = state.sceneTarget;
                state.velocity = QPointF();
            }
        }
    }
}

bool SCgWindow::cursorsAreAnimating() const
{
    for (auto it = mCursorAnimations.constBegin(); it != mCursorAnimations.constEnd(); ++it)
    {
        const CursorAnimationState &state = it.value();
        if (!state.cursor.visible)
            continue;
        if (state.cursor.inText)
        {
            if (qAbs(state.textPosition - state.textTarget) >= 0.005 ||
                qAbs(state.textVelocity) >= 0.05)
                return true;
        }
        else if (QLineF(state.position, state.sceneTarget).length() >= 0.01 ||
                 state.velocity.manhattanLength() >= 0.05)
            return true;
    }
    return false;
}

void SCgWindow::pushAnimatedCursors()
{
    QVector<CollaborationCursor> display;
    display.reserve(mCursorTargets.size());
    for (const CollaborationCursor &target : mCursorTargets)
    {
        auto it = mCursorAnimations.constFind(target.name);
        if (it == mCursorAnimations.constEnd())
            continue;
        CollaborationCursor cursor = target;
        cursor.scenePosition = it.value().position;
        cursor.textPosition = qRound(it.value().textPosition);
        display.append(cursor);
    }

    if (mView)
        mView->setCollaborationCursors(display);
    if (mScsPanel)
        mScsPanel->setCollaborationCursors(display);
    if (mMinimap)
        mMinimap->setCollaborationCursors(display);
}

bool SCgWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (mView && watched == mView->viewport())
    {
        if (event->type() == QEvent::MouseMove)
        {
            QMouseEvent *mouse = static_cast<QMouseEvent*>(event);
            if (mView->viewport()->rect().contains(mouse->pos()))
            {
                mLocalCursorVisible = true;
                mLocalCursorInText = false;
                mLocalCursorScene = mView->mapToScene(mouse->pos());
            }
        }
        else if (event->type() == QEvent::Leave && !mLocalCursorInText)
            mLocalCursorVisible = false;
    }
    else if (mScsPanel && watched == mScsPanel->editorViewport())
    {
        if (event->type() == QEvent::MouseMove)
        {
            QMouseEvent *mouse = static_cast<QMouseEvent*>(event);
            if (mScsPanel->editorViewport()->rect().contains(mouse->pos()))
            {
                mLocalCursorVisible = true;
                mLocalCursorInText = true;
                mLocalCursorText = mScsPanel->cursorPositionAt(mouse->pos());
            }
        }
        else if (event->type() == QEvent::Leave && mLocalCursorInText)
            mLocalCursorVisible = false;
    }

    return QWidget::eventFilter(watched, event);
}

void SCgWindow::setScsPanelVisible(bool visible)
{
    if (!mScsPanel)
        return;

    mScsPanel->setVisible(visible);
    if (mActionScsPanel && mActionScsPanel->isChecked() != visible)
    {
        const QSignalBlocker blocker(mActionScsPanel);
        mActionScsPanel->setChecked(visible);
    }

    if (visible && mSplitter)
    {
        QList<int> sizes = mSplitter->sizes();
        if (sizes.size() == 2 && sizes.at(1) == 0)
        {
            const int total = qMax(1, sizes.at(0));
            mSplitter->setSizes(QList<int>() << total * 3 / 5 << total * 2 / 5);
        }
    }
}

void SCgWindow::onToggleScsPanel(bool visible)
{
    setScsPanelVisible(visible);
}

void SCgWindow::regenerateScsFromGraph()
{
    if (!mScsPanel || mUpdatingScs)
        return;

    mUpdatingScs = true;
    mScsPanel->setText(Scs::Converter::generate(mScene, mScsLabelTokens));
    mScsPanel->setStatus(tr("generated from the graph"));
    mUpdatingScs = false;
}

void SCgWindow::onScsTextEdited(const QString &text)
{
    if (mUpdatingScs || !mScsPanel)
        return;

    const Scs::Document document = Scs::Converter::parse(text);
    if (!document.errors.isEmpty())
    {
        mScsPanel->setError(tr("SCS error: %1").arg(document.errors.first()));
        return;
    }

    mUpdatingScs = true;
    // Discard the graph undo history before apply() detaches/deletes scene
    // objects, so old delete commands cannot reference objects the converter
    // removes as stale.
    mUndoStack->clear();
    QString error;
    const QHash<QString, QString> tokenMap =
            Scs::Converter::tokenIdtfMap(mScene, mScsLabelTokens);
    const bool applied = Scs::Converter::apply(mScene, document, &error,
                                               tokenMap.isEmpty() ? 0 : &tokenMap);
    mUpdatingScs = false;

    if (!applied)
    {
        mScsPanel->setError(tr("SCS apply failed: %1").arg(error));
        return;
    }

    mScsDirty = true;
    setWindowModified(true);
    mScsPanel->setStatus(tr("synced from SCS"));
    emitEvent(EditorObserverInterface::ContentChanged);
}

bool SCgWindow::loadScsSidecar(const QString &scsPath, bool applyToGraph)
{
    QFile file(scsPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;

    const QString text = QString::fromUtf8(file.readAll());
    mScsFilePath = scsPath;
    mScsLabelTokens = Scs::Converter::labelTokensFromScs(text);
    mScsTokenLabels.clear();
    for (auto it = mScsLabelTokens.constBegin(); it != mScsLabelTokens.constEnd(); ++it)
        if (!mScsTokenLabels.contains(it.value()))
            mScsTokenLabels.insert(it.value(), it.key());

    if (applyToGraph)
    {
        const Scs::Document document = Scs::Converter::parse(text);
        if (!document.errors.isEmpty())
        {
            mScsPanel->setText(text);
            mScsPanel->setError(tr("SCS error: %1").arg(document.errors.first()));
            return false;
        }

        mUpdatingScs = true;
        mUndoStack->clear();
        QString error;
        const QHash<QString, QString> tokenMap =
                Scs::Converter::tokenIdtfMap(mScene, mScsLabelTokens);
        const bool applied = Scs::Converter::apply(mScene, document, &error,
                                                   tokenMap.isEmpty() ? 0 : &tokenMap);
        mUpdatingScs = false;
        if (!applied)
        {
            mScsPanel->setText(text);
            mScsPanel->setError(tr("SCS apply failed: %1").arg(error));
            return false;
        }
    }

    mScsPanel->setText(text);
    mScsPanel->setStatus(tr("paired with %1").arg(QFileInfo(scsPath).fileName()));
    return true;
}

bool SCgWindow::loadFromFile(const QString &fileName)
{
    const QFileInfo info(fileName);
    const QString ext = info.suffix().toLower();
    const QString base = info.completeBaseName();
    const QString gwfPath = ext == QLatin1String("scs")
            ? info.dir().filePath(base + QStringLiteral(".gwf")) : fileName;
    const QString scsPath = ext == QLatin1String("scs")
            ? fileName : info.dir().filePath(base + QStringLiteral(".scs"));

    GWFFileLoader loader;
    const bool haveGwf = QFile::exists(gwfPath);
    if (haveGwf)
    {
        if (!loader.load(gwfPath, mView->scene()))
            return false;
    }
    else if (ext != QLatin1String("scs"))
        return false;

    mFileName = fileName;
    mScsFilePath = scsPath;
    setWindowTitle(mFileName + QStringLiteral("[*]"));
    mScsLabelTokens.clear();
    mScsTokenLabels.clear();

    const bool haveScs = QFile::exists(scsPath);
    bool legacySidecar = false;
    if (haveScs && ext == QLatin1String("gwf"))
    {
        QFile sidecar(scsPath);
        if (sidecar.open(QIODevice::ReadOnly | QIODevice::Text))
            legacySidecar = isLegacyKbeScsText(QString::fromUtf8(sidecar.readAll()));
    }
    bool scsLoaded = false;
    if (haveScs && !legacySidecar)
        scsLoaded = loadScsSidecar(scsPath, ext == QLatin1String("scs"));

    if (!haveScs || legacySidecar)
    {
        regenerateScsFromGraph();
        if (ext == QLatin1String("gwf"))
        {
            mScsDirty = true;
            mScsPanel->setStatus(legacySidecar
                ? tr("legacy KBE metadata regenerated from the graph; Save updates the sidecar")
                : tr("generated from the graph; Save creates the sidecar"));
        }
    }
    else if (!scsLoaded && ext == QLatin1String("gwf"))
    {
        // Keep the user's text visible and report the parse error; the GWF
        // remains the source of truth until the SCS is fixed.
        mScsDirty = false;
    }

    mUndoStack->setClean();
    setWindowModified(mScsDirty);
    emitEvent(EditorObserverInterface::ContentLoaded);
    return true;
}

bool SCgWindow::saveToFile(const QString &fileName)
{
    const QFileInfo info(fileName);
    const QString ext = info.suffix().toLower();
    const QString base = info.completeBaseName();
    const QString gwfPath = ext == QLatin1String("scs")
            ? info.dir().filePath(base + QStringLiteral(".gwf")) : fileName;
    const QString scsPath = ext == QLatin1String("scs")
            ? fileName : info.dir().filePath(base + QStringLiteral(".scs"));

    // Save can run before the 300 ms conversion timer fires.
    if (mScsPanel && mScsPanel->hasPendingEdit())
        mScsPanel->flushPendingEdit();

    // Stage the source first so an unwritable sidecar leaves the GWF intact.
    // Each rename is atomic, but the pair cannot be committed in one rename.
    QSaveFile sidecar(scsPath);
    auto sourceError = [this, &scsPath, &sidecar]() {
        QMessageBox::warning(this, tr("Save project"),
                             tr("Could not save %1.\n%2").arg(scsPath, sidecar.errorString()));
        return false;
    };
    if (!sidecar.open(QIODevice::WriteOnly | QIODevice::Text))
        return sourceError();

    QString text = mScsPanel ? mScsPanel->text() : QString();
    if (text.trimmed().isEmpty() && mScene && !mScsDirty)
        text = Scs::Converter::generate(mScene, mScsLabelTokens);
    {
        QTextStream stream(&sidecar);
        stream.setCodec("UTF-8");
        stream << text;
        stream.flush();
        if (stream.status() != QTextStream::Ok || !sidecar.flush())
            return sourceError();
    }

    GWFFileWriter writer;
    if (!writer.save(gwfPath, mView->scene()))
        return false;
    if (!sidecar.commit())
        return sourceError();

    mFileName = fileName;
    mScsFilePath = scsPath;
    setWindowTitle(mFileName + QStringLiteral("[*]"));
    mUndoStack->setClean();
    mScsDirty = false;
    setWindowModified(false);
    emitEvent(EditorObserverInterface::ContentSaved);
    return true;
}

void SCgWindow::applyTheme()
{
    if (!mScene || !mView)
        return;

    const QPalette palette = qApp->palette();
    const QColor background = palette.color(QPalette::Base);
    const bool dark = palette.color(QPalette::Window).lightness() < 128;
    QColor grid = dark ? QColor(66, 85, 112) : QColor(180, 193, 210);
    grid.setAlpha(255);
    const QColor normalColor = dark ? QColor(205, 219, 240) : QColor(0, 0, 0);
    const QColor selectedColor = dark ? QColor(110, 230, 140) : QColor(0, 193, 43);
    const QColor highlightColor = dark ? QColor(255, 180, 90) : QColor(255, 124, 0);
    // Dark theme: use a pale blue instead of saturated blue, which was hard
    // to read against the dark canvas.
    const QColor textColor = dark ? QColor(205, 222, 255) : QColor(0, 64, 164);
    const QColor textSelectedColor = dark ? QColor(235, 150, 245) : QColor(234, 102, 244);
    const QColor textHighlightColor = dark ? QColor(210, 210, 120) : QColor(155, 157, 69);

    scg_cfg_set_value_color(scg_key_element_color_normal, normalColor);
    scg_cfg_set_value_color(scg_key_element_color_selected, selectedColor);
    scg_cfg_set_value_color(scg_key_element_color_highlight, highlightColor);
    scg_cfg_set_value_color(scg_text_element_color_normal, textColor);
    scg_cfg_set_value_color(scg_text_element_color_selected, textSelectedColor);
    scg_cfg_set_value_color(scg_text_element_color_highlight, textHighlightColor);

    mView->setRenderHint(QPainter::Antialiasing, true);
    mView->setRenderHint(QPainter::TextAntialiasing, true);
    mView->setRenderHint(QPainter::SmoothPixmapTransform, true);

    QSettings settings;
    const bool gridVisible = settings.value("/kbe/Appearance/Grid", true).toBool();
    mScene->setDrawGrid(gridVisible, grid, 24, 24);
    mScene->setBackgroundBrush(background);

    if (mToolBar)
    {
        for (QAction *action : mToolBar->actions())
        {
            const QString iconName = action->property("iconName").toString();
            if (!iconName.isEmpty())
                action->setIcon(findIcon(iconName));
        }
    }

    // Update identifier colours for already existing objects.
    for (QGraphicsItem *item : mScene->items())
    {
        if (!SCgObject::isSCgObjectType(item->type()))
            continue;
        SCgObject *object = static_cast<SCgObject*>(item);
        object->setColor(object->isSelected() ? selectedColor : normalColor);
        object->setTextColor(object->isSelected() ? textSelectedColor : textColor);
    }

    mScene->update();
}

void SCgWindow::setGridVisible(bool visible)
{
    QSettings settings;
    settings.setValue("/kbe/Appearance/Grid", visible);
    applyTheme();
}

bool SCgWindow::exportToImage(const QString &fileName)
{
    if (!mScene || fileName.isEmpty())
        return false;

    SCgExportImage exporter;
    return exporter.doExport(mScene, fileName);
}

void SCgWindow::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange)
        applyTheme();
    else if (event->type() == QEvent::ActivationChange && !isActiveWindow() && mScene)
    {
        if ((QApplication::mouseButtons() &
             (Qt::LeftButton | Qt::RightButton | Qt::MiddleButton)) == 0)
        {
            mScene->cancelUserInteraction();
            mScene->cancelDrawing();
        }
    }
}

QByteArray SCgWindow::serializeDocument() const
{
    return mScene ? mScene->serializeState() : QByteArray();
}

bool SCgWindow::canAcceptRemoteState() const
{
    if (!mScene)
        return true;
    if (mScene->isDrawing() || mScene->isUserInteracting())
        return false;
    // Keep a just-typed SCS edit alive: a remote snapshot arriving within the
    // conversion debounce window must not replace the panel text and drop the
    // local change.  Collaboration defers the snapshot until the edit applied.
    if (mScsPanel && mScsPanel->hasPendingEdit())
        return false;
    // Do not replace the scene while a modal dialog or context menu is open:
    // its actions hold pointers to the current objects.
    if (QApplication::activeModalWidget() || QApplication::activePopupWidget())
        return false;
    return true;
}

bool SCgWindow::deserializeDocument(const QByteArray &state)
{
    if (!mScene || state.isEmpty())
        return false;

    // A remote snapshot replaces the scene and would cancel a gesture or
    // invalidate an open dialog.  The collaboration layer checks
    // canAcceptRemoteState() and retries when the interaction is over.
    if (!canAcceptRemoteState())
        return false;

    const QTransform oldTransform = mView->transform();
    const QPointF oldCenter = mView->mapToScene(mView->viewport()->rect().center());

    QSet<QString> selectedUids;
    for (QGraphicsItem *item : mScene->selectedItems())
        if (SCgObject::isSCgObjectType(item->type()))
            selectedUids.insert(static_cast<SCgObject*>(item)->uid().toString(QUuid::WithoutBraces));

    QString error;
    if (!mScene->applyState(state, &error))
        return false;

    // Remote edits rebuild the document; keep the user's selection so the
    // canvas does not "jump" under their hands.
    if (!selectedUids.isEmpty())
    {
        for (QGraphicsItem *item : mScene->items())
        {
            if (!SCgObject::isSCgObjectType(item->type()))
                continue;
            SCgObject *object = static_cast<SCgObject*>(item);
            if (selectedUids.contains(object->uid().toString(QUuid::WithoutBraces)))
                object->setSelected(true);
        }
    }

    mView->setTransform(oldTransform);
    mView->centerOn(oldCenter);
    mUndoStack->setClean();
    mScsDirty = true;
    regenerateScsFromGraph();
    setWindowModified(true);
    emitEvent(EditorObserverInterface::ContentChanged);
    return true;
}

void SCgWindow::_update()
{
    if (mView->cacheMode() != QGraphicsView::CacheNone)
        mView->resetCachedContent();

    mView->repaint();
}

void SCgWindow::onSelectMode()
{
    static_cast<SCgScene*>(mView->scene())->setEditMode(SCgScene::Mode_Select);
    mView->viewport()->setCursor(Qt::ArrowCursor);
    mView->setDragMode(QGraphicsView::RubberBandDrag);
}

void SCgWindow::onPairMode()
{
    static_cast<SCgScene*>(mView->scene())->setEditMode(SCgScene::Mode_Pair);
    mView->viewport()->setCursor(Qt::UpArrowCursor);
    mView->setDragMode(QGraphicsView::NoDrag);
}

void SCgWindow::onBusMode()
{
    static_cast<SCgScene*>(mView->scene())->setEditMode(SCgScene::Mode_Bus);
    mView->viewport()->setCursor(Qt::CrossCursor);
    mView->setDragMode(QGraphicsView::NoDrag);
}

void SCgWindow::onContourMode()
{
    static_cast<SCgScene*>(mView->scene())->setEditMode(SCgScene::Mode_Contour);
    mView->viewport()->setCursor(Qt::CrossCursor);
    mView->setDragMode(QGraphicsView::NoDrag);
}

void SCgWindow::onGridAlignment()
{
    SCgLayoutManager::instance().arrange(mView, SCgGridArranger::Type);
}

void SCgWindow::onTupleAlignment()
{
    SCgLayoutManager::instance().arrange(mView, SCgTupleArranger::Type);
}

void SCgWindow::onVerticalAlignment()
{
    SCgLayoutManager::instance().arrange(mView, SCgVerticalArranger::Type);
}

void SCgWindow::onHorizontalAlignment()
{
    SCgLayoutManager::instance().arrange(mView, SCgHorizontalArranger::Type);
}

void SCgWindow::onSelectInputOutput()
{
    SCgSelectInputOutput select;
    select.doSelection(mScene);
}

void SCgWindow::onSelectSubgraph()
{
    SCgSelectSubGraph select;
    select.doSelection(mScene);
}

void SCgWindow::onExportImage()
{

    QFileDialog::Options options;
    
    QMap<QString, QString> filtersMap;

    SCgExportImage exportImage;
    QString selectedFilter;
    QString formatsStr, fmt;

    QStringList formats = exportImage.supportedFormats();
    foreach(fmt, formats)
    {
        QString filter = tr("%1 image (*.%1)").arg(fmt);
        formatsStr += filter + ";;";
        filtersMap[filter] = fmt;
    }
    formatsStr = formatsStr.left(formatsStr.length() - 2);

    QString fileName = QCoreApplication::applicationDirPath() + "/" + currentFileName();
    fileName = QFileDialog::getSaveFileName(this,
                                           tr("Export file to ..."),
                                           fileName,
                                           formatsStr,
                                           &selectedFilter,
                                           options);

    if (fileName.length() > 0)
    {
        QFileInfo info(fileName);

        if (info.suffix().isEmpty())
            fileName += "." + filtersMap[selectedFilter];
        else
        {
            // replace suffix if it not in selected filter
            if (info.suffix() != filtersMap[selectedFilter])
                fileName = fileName.left(fileName.size() - info.suffix().size()) + filtersMap[selectedFilter];
        }
        exportImage.doExport(mScene, fileName);
    }
}

void SCgWindow::onZoomIn()
{
    int oldScale = mZoomFactorLine->text().remove('%').toInt();
    int newScale = oldScale + mScaleChangeStep;

    if(newScale > int(maxScale*100))
        newScale = int(maxScale*100);

    mZoomFactorLine->setText(QString::number(newScale));
}

void SCgWindow::onZoomOut()
{
    int oldScale = mZoomFactorLine->text().remove('%').toInt();
    int newScale = oldScale - mScaleChangeStep;

    if(newScale < int(minScale*100))
        newScale = int(minScale*100);

    mZoomFactorLine->setText(QString::number(newScale));
}

void SCgWindow::onViewScaleChanged(qreal newScale)
{
    qreal oldScale = mZoomFactorLine->text().remove('%').toDouble() / 100;
    if (newScale != oldScale)
        mZoomFactorLine->setText(QString::number(int(newScale*100)));
    updateStatusBar();
}

void SCgWindow::cut() const
{
    copy();
    static_cast<SCgScene*>(mView->scene())->deleteSelObjectsCommand();
}

void SCgWindow::copy() const
{
    QByteArray copiedData;
    GwfStreamWriter writer(&copiedData);
    ////////////////////////////////////
    writer.startWriting();

    QList<QGraphicsItem *>  items = mView->scene()->selectedItems();
    if (items.isEmpty())
        return;

    foreach (QGraphicsItem *item, items)
        if(SCgObject::isSCgObjectType(item->type()) )
            writer.writeObject(static_cast<SCgObject*>(item));

    writer.finishWriting();
    ///////////////////////////////////
    QMimeData* d = new QMimeData();

    d->setData(SupportedPasteMimeType, copiedData);
    QApplication::clipboard()->setMimeData(d);

}

void SCgWindow::paste() const
{
    static_cast<SCgScene*>(mView->scene())->setEditMode(SCgScene::Mode_InsertTemplate);
}

void SCgWindow::deleteSelected()
{

}

void SCgWindow::showTextSearch()
{
    mFindWidget->show();
}

void SCgWindow::findNext()
{
    find(mFindWidget->text(), true);
}

void SCgWindow::findPrevious()
{
    find(mFindWidget->text(), false);
}

void SCgWindow::findTextChanged(const QString &ttf)
{
    find(ttf, true, true);
}

void SCgWindow::find(const QString &ttf, bool forward, bool checkCurrent)
{
    mFindWidget->setTextWrappedVisible(false);

    SCgScene *scene = dynamic_cast<SCgScene*>(mView->scene());

    Q_ASSERT(scene);

    SCgScene::FindFlags flg = 0;

    if(forward)
        flg |= SCgScene::FindForward;

    if(checkCurrent)
        flg |= SCgScene::CheckCurrent;

    if(mFindWidget->caseSensitive())
        flg |= SCgScene::CaseSensitive;

    SCgObject* found = scene->find(ttf, flg);
    if(!found)
    {
        if(forward)
            scene->setCursorPos(scene->sceneRect().topLeft());
        else
            scene->setCursorPos(scene->sceneRect().bottomRight());
        found = scene->find(ttf, flg);
        if(found)
            mFindWidget->setTextWrappedVisible(true);
    }

    if (!mFindWidget->isVisible())
        mFindWidget->show();

    if (!found && ttf.isEmpty())
        mFindWidget->setPalette(true);
    else
        mFindWidget->setPalette(found);

    if(found)
    {
        mView->ensureVisible(found, 300, 300);
        mView->scene()->clearSelection();
        found->setSelected(true);
        scene->setCursorPos(found->sceneBoundingRect().topLeft());
    }
}

void SCgWindow::activate(QMainWindow *window)
{
    EditorInterface::activate(window);

    createMenu();
    QList<QAction*> allMenus = window->menuBar()->actions();
    if (!allMenus.isEmpty())
        window->menuBar()->insertMenu(allMenus.at(qMin(1, allMenus.size() - 1)), mEditMenu);
    else
        window->menuBar()->addMenu(mEditMenu);

    QToolBar *tool_bar = toolBar();
    if (tool_bar != 0)
    {
        window->addToolBar(Qt::LeftToolBarArea, tool_bar);
        tool_bar->show();
    }
    mUndoStack->setActive(true);
}

void SCgWindow::deactivate(QMainWindow *window)
{
    EditorInterface::deactivate(window);
    deleteMenu();

    window->removeToolBar(toolBar());
    mUndoStack->setActive(false);
}

QWidget* SCgWindow::widget()
{
    return this;
}

QToolBar* SCgWindow::toolBar()
{
    return mToolBar;
}

QList<QWidget*> SCgWindow::widgetsForDocks()
{
    return mWidgetsForDocks;
}

bool SCgWindow::isSaved() const
{
    return mUndoStack->isClean() && !mScsDirty;
}

QStringList SCgWindow::supportedFormatsExt() const
{
    QStringList res;
    res << "gwf" << "scs";
    return res;
}

void SCgWindow::createMenu()
{
    Q_ASSERT(!mEditMenu);

    mEditMenu = new QMenu(tr("Edit"), this);
    mEditMenu->addAction(mActionUndo);
    mEditMenu->addAction(mActionRedo);
    mEditMenu->addSeparator()->setParent(mEditMenu);
    mEditMenu->addAction(mActionFind);
    mEditMenu->addSeparator()->setParent(mEditMenu);
    mEditMenu->addAction(mActionScsPanel);

    mEditMenu->addActions(mView->actions());


//
//    mViewMenu = new QMenu(tr("View"), this);
//    mViewMenu ->addAction(mActionMinMap);
}

void SCgWindow::deleteMenu()
{
    Q_ASSERT(mEditMenu);
    delete mEditMenu;
//    delete mViewMenu;
//    mViewMenu = 0;
    mEditMenu = 0;
}

void SCgWindow::stackCleanStateChanged(bool value)
{
    setWindowModified(!value || mScsDirty);
    updateStatusBar();
    emitEvent(EditorObserverInterface::ContentChanged);
}

void SCgWindow::updateStatusBar()
{
    if (!mScene || !mStatusMode || !mStatusStats || !mStatusZoom)
        return;

    static const char *modeNames[] = {
        QT_TR_NOOP("Select"), QT_TR_NOOP("Select"), QT_TR_NOOP("Arrow"),
        QT_TR_NOOP("Bus"), QT_TR_NOOP("Contour"), QT_TR_NOOP("Insert"),
        QT_TR_NOOP("Clone")
    };

    const int mode = mScene->editMode();
    const QString modeName = (mode >= 0 && mode < int(sizeof(modeNames) / sizeof(modeNames[0])))
            ? tr(modeNames[mode]) : tr("Select");

    int nodes = 0, pairs = 0, buses = 0, contours = 0;
    for (QGraphicsItem *item : mScene->items())
    {
        switch (item->type())
        {
        case SCgNode::Type: ++nodes; break;
        case SCgPair::Type: ++pairs; break;
        case SCgBus::Type: ++buses; break;
        case SCgContour::Type: ++contours; break;
        default: break;
        }
    }

    mStatusMode->setText(modeName);
    mStatusStats->setText(tr("%1 nodes · %2 arrows · %3 buses · %4 contours")
                          .arg(nodes).arg(pairs).arg(buses).arg(contours));
    mStatusZoom->setText(QString("%1%").arg(qRound(mView->transform().m11() * 100.0)));
}


// ---------------------
SCgWindowFactory::SCgWindowFactory(QObject *parent) :
    QObject(parent)
{

}

SCgWindowFactory::~SCgWindowFactory()
{
}

const QString& SCgWindowFactory::name() const
{
    static QString name = "scg";
    return name;
}

EditorInterface* SCgWindowFactory::createInstance()
{
    return new SCgWindow("");
}

QStringList SCgWindowFactory::supportedFormatsExt()
{
    QStringList res;
    res << "gwf";
    return res;
}

QIcon SCgWindowFactory::icon() const
{
    return SCgWindow::findIcon("mime_type.png");
}

SCgProjectWindowFactory::SCgProjectWindowFactory(QObject *parent)
    : QObject(parent)
{
}

SCgProjectWindowFactory::~SCgProjectWindowFactory()
{
}

const QString& SCgProjectWindowFactory::name() const
{
    static QString name = "scg+scs";
    return name;
}

EditorInterface* SCgProjectWindowFactory::createInstance()
{
    SCgWindow *window = new SCgWindow("");
    window->setScsPanelVisible(true);
    return window;
}

QStringList SCgProjectWindowFactory::supportedFormatsExt()
{
    QStringList res;
    res << "gwf" << "scs";
    return res;
}

QIcon SCgProjectWindowFactory::icon() const
{
    return SCgWindow::findIcon("mime_type.png");
}
