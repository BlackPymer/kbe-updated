/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "mainwindow.h"
#include "scgview.h"
#include "scgnode.h"
#include "scgpair.h"
#include "scgcontour.h"
#include "scgbus.h"
#include "scgcontentchangedialog.h"
#include "scgwindow.h"
#include "scgtypedialog.h"

#include <cmath>
#include <math.h>
#include <QUrl>
#include <QContextMenuEvent>
#include <QMenu>
#include <QKeyEvent>
#include <QScrollBar>
#include <QDialog>
#include <QLabel>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QLayout>
#include <QUndoStack>
#include <QCompleter>
#include <QFileInfo>
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>

namespace {

QPointF edgeIntersection(const QPointF &center, const QPointF &target,
                         const QRectF &rect)
{
    const QPointF delta = target - center;
    if (qFuzzyIsNull(delta.x()) && qFuzzyIsNull(delta.y()))
        return center;

    qreal tx = 1e12;
    qreal ty = 1e12;
    if (delta.x() > 0)
        tx = (rect.right() - center.x()) / delta.x();
    else if (delta.x() < 0)
        tx = (rect.left() - center.x()) / delta.x();
    if (delta.y() > 0)
        ty = (rect.bottom() - center.y()) / delta.y();
    else if (delta.y() < 0)
        ty = (rect.top() - center.y()) / delta.y();

    const qreal t = qMin(tx, ty);
    if (!qIsFinite(t) || t < 0)
        return center;
    return center + delta * t;
}

void paintBadge(QPainter *painter, const QRectF &badge,
                const QString &name, const QColor &color,
                const QColor &outline)
{
    painter->setPen(QPen(outline, 1.0));
    painter->setBrush(color);
    painter->drawRoundedRect(badge, 4, 4);
    painter->setPen(collaborationCursorTextColor(color));
    painter->drawText(badge, Qt::AlignCenter, name);
}

} // namespace

SCgView::SCgView(QWidget *parent, SCgWindow *window) :
    QGraphicsView(parent),
    mActionChangeContent(0),
    mActionShowContent(0),
    mActionShowAllContent(0),
    mActionHideAllContent(0),
    mActionDeleteContent(0),
    mActionChangeIdtf(0),
    mActionDelete(0),
    mActionContourDelete(0),
    mActionSwapPairOrient(0),
    mActionAddPoint(0),
    mActionRemovePoints(0),
    mActionCopy(0),
    mActionCut(0),
    mActionPaste(0),
    mActionSelectAll(0),
    mContextMenu(0),
    mContextObject(0),
    mContextUid(),
    mWindow(window),
    isSceneRectControlled(false)
{
    setCacheMode(CacheNone);//CacheBackground);
    setViewportUpdateMode(BoundingRectViewportUpdate);
    setRenderHint(QPainter::Antialiasing);
    setTransformationAnchor(AnchorUnderMouse);
    setResizeAnchor(AnchorViewCenter);
    setDragMode(QGraphicsView::RubberBandDrag);
    setAcceptDrops(true);
    viewport()->setMouseTracking(true);
    connect(mWindow->undoStack(), SIGNAL(indexChanged(int)), this, SLOT(updateActionsState(int)) );
    createActions();
}

SCgView::~SCgView()
{
    if (mContextMenu)   delete mContextMenu;
    mContextObject = 0;
}

void SCgView::setCollaborationCursors(const QVector<CollaborationCursor> &cursors)
{
    if (mCollaborationCursors == cursors)
        return;
    mCollaborationCursors = cursors;
    viewport()->update();
}

QVector<CollaborationCursor> SCgView::collaborationCursors() const
{
    return mCollaborationCursors;
}

int SCgView::remoteCursorCount() const
{
    int count = 0;
    for (const CollaborationCursor &cursor : mCollaborationCursors)
        if (cursor.visible && !cursor.inText)
            ++count;
    return count;
}

void SCgView::drawForeground(QPainter *painter, const QRectF &rect)
{
    QGraphicsView::drawForeground(painter, rect);
    if (mCollaborationCursors.isEmpty() || !painter)
        return;

    const QRect viewportRect = viewport()->rect();
    const QPointF center = viewportRect.center();
    const QRectF edgeRect = viewportRect.adjusted(28, 28, -28, -28);
    const QColor outline = viewport()->palette().color(QPalette::Window).lightnessF() < 0.5
            ? QColor(255, 255, 255, 210) : QColor(10, 15, 25, 220);
    painter->save();
    // Draw in viewport pixels so cursor names stay readable at every zoom.
    painter->resetTransform();
    painter->setRenderHint(QPainter::Antialiasing, true);

    QFont font = painter->font();
    font.setBold(true);
    font.setPointSizeF(9.0);
    painter->setFont(font);
    const QFontMetrics metrics(font);

    for (const CollaborationCursor &cursor : mCollaborationCursors)
    {
        if (!cursor.visible || cursor.inText)
            continue;

        const QPointF point = mapFromScene(cursor.scenePosition);
        const bool onScreen = viewportRect.adjusted(-12, -12, 12, 12)
                .contains(point.toPoint());
        const QString name = metrics.elidedText(cursor.name, Qt::ElideRight, 180);
        const int width = metrics.horizontalAdvance(name) + 12;
        const int height = metrics.height() + 4;

        if (onScreen)
        {
            painter->save();
            painter->translate(point);

            QPainterPath pointer;
            pointer.moveTo(0, 0);
            pointer.lineTo(0, 18);
            pointer.lineTo(4.5, 13.5);
            pointer.lineTo(7.5, 20);
            pointer.lineTo(10.5, 18.5);
            pointer.lineTo(7.5, 12);
            pointer.lineTo(13, 12);
            pointer.closeSubpath();
            painter->setBrush(cursor.color);
            painter->setPen(QPen(outline, 1.6));
            painter->drawPath(pointer);
            painter->restore();

            QPointF label(point.x() + 2, point.y() + 21);
            if (label.x() + width > viewportRect.right() - 2)
                label.setX(viewportRect.right() - width - 2);
            if (label.y() + height > viewportRect.bottom() - 2)
                label.setY(point.y() - height - 4);
            label.setX(qMax<qreal>(2, label.x()));
            label.setY(qMax<qreal>(2, label.y()));
            paintBadge(painter, QRectF(label, QSizeF(width, height)),
                       name, cursor.color, outline);
            continue;
        }

        // The participant is outside the visible area: draw an arrow on the
        // matching edge and a name badge pointing towards them.
        QPointF direction = point - center;
        const qreal length = std::sqrt(direction.x() * direction.x() +
                                       direction.y() * direction.y());
        if (length < 1.0)
            continue;
        direction /= length;

        const QPointF tip = edgeIntersection(center, point, edgeRect);
        const QPointF base = tip - direction * 16.0;
        const QPointF perpendicular(-direction.y(), direction.x());

        QPolygonF arrow;
        arrow << tip
              << base + perpendicular * 8.0
              << base - perpendicular * 8.0;
        painter->setBrush(cursor.color);
        painter->setPen(QPen(outline, 1.6));
        painter->drawPolygon(arrow);

        const QPointF labelCenter = tip - direction * (22.0 + height / 2.0);
        QRectF badge(labelCenter.x() - width / 2.0,
                     labelCenter.y() - height / 2.0,
                     width, height);
        if (badge.left() < 2)
            badge.moveLeft(2);
        if (badge.right() > viewportRect.right() - 2)
            badge.moveRight(viewportRect.right() - 2);
        if (badge.top() < 2)
            badge.moveTop(2);
        if (badge.bottom() > viewportRect.bottom() - 2)
            badge.moveBottom(viewportRect.bottom() - 2);
        paintBadge(painter, badge, name, cursor.color, outline);
    }
    painter->restore();
}

void SCgView::createActions()
{
    QAction* sep = new QAction(this);
    sep->setSeparator(true);
    mActionsList.append(sep);

    mActionChangeType = new QAction(tr("Select type"), mWindow);
    mActionChangeType->setShortcut(QKeySequence( tr("T") ));
    mWindow->addAction(mActionChangeType);
    connect(mActionChangeType, SIGNAL(triggered(bool)), this, SLOT(showTypeDialog()));

    mActionChangeContent = new QAction(mWindow->findIcon("edit-content-change.png"),tr("Set content"),mWindow);
    mActionChangeContent->setShortcut(QKeySequence( tr("C") ));
    mWindow->addAction(mActionChangeContent);
    connect(mActionChangeContent, SIGNAL(triggered()), this, SLOT(changeContent()));

    mActionShowContent = new QAction(tr("Show content"),mWindow);
    mActionShowContent->setCheckable(true);
    mActionShowContent->setShortcut(QKeySequence( tr("H") ));
    mWindow->addAction(mActionShowContent);
    connect(mActionShowContent, SIGNAL(triggered(bool)), this, SLOT(setContentVisible(bool)));

    mActionShowAllContent = new QAction(tr("Show all content"), mWindow);
    connect(mActionShowAllContent, SIGNAL(triggered(bool)), this, SLOT(setContentVisible(bool)));

    mActionHideAllContent = new QAction(tr("Hide all content"), mWindow);
    connect(mActionHideAllContent, SIGNAL(triggered(bool)), this, SLOT(setContentVisible(bool)));

    mActionDeleteContent = new QAction(mWindow->findIcon("edit-content-delete.png"), tr("Delete content"), mWindow);
    mActionDeleteContent->setShortcut(QKeySequence( tr("D") ));
    mWindow->addAction(mActionDeleteContent);
    connect(mActionDeleteContent, SIGNAL(triggered()), this, SLOT(deleteContent()));

    mActionChangeIdtf = new QAction(mWindow->findIcon("edit-change-idtf.png"), tr("Change identifier"), mWindow);
    mActionChangeIdtf->setShortcut(QKeySequence( tr("I") ));
    mWindow->addAction(mActionChangeIdtf);
    connect(mActionChangeIdtf, SIGNAL(triggered()), this, SLOT(changeIdentifier()));

    mActionDelete = new QAction(QIcon::fromTheme("edit-delete", mWindow->findIcon("edit-delete.png")), tr("Delete"), mWindow);
    mActionDelete->setShortcut(QKeySequence::Delete);
    mWindow->addAction(mActionDelete);
    connect(mActionDelete, SIGNAL(triggered()), this, SLOT(deleteSelected()));

    mActionContourDelete = new QAction(mWindow->findIcon("edit-delete.png"), tr("Delete contour"), mWindow);
    mActionContourDelete->setShortcut( QKeySequence(tr("Backspace")) );
    mWindow->addAction(mActionContourDelete);
    connect(mActionContourDelete, SIGNAL(triggered()), this, SLOT(deleteJustContour()));

    mActionSwapPairOrient = new QAction(mWindow->findIcon("edit-swap-pair.png"), tr("Swap orientation"), mWindow);
    mActionSwapPairOrient->setShortcut( QKeySequence(tr("S")));
    mWindow->addAction(mActionSwapPairOrient);
    connect(mActionSwapPairOrient, SIGNAL(triggered()), this, SLOT(swapPairOrient()));

    mActionAddPoint = new QAction(tr("Add bend point"), mWindow);
    mActionAddPoint->setShortcut(QKeySequence(tr("Insert")));
    mWindow->addAction(mActionAddPoint);
    connect(mActionAddPoint, SIGNAL(triggered()), this, SLOT(addBendPoint()));

    mActionRemovePoints = new QAction(tr("Remove bend points"), mWindow);
    mActionRemovePoints->setShortcut(QKeySequence(tr("Shift+Delete")));
    mWindow->addAction(mActionRemovePoints);
    connect(mActionRemovePoints, SIGNAL(triggered()), this, SLOT(removeBendPoints()));

    mActionCopy = new QAction(QIcon::fromTheme("edit-copy", mWindow->findIcon("edit-copy.png")), tr("Copy"),this);
    mActionCopy->setShortcut(QKeySequence::Copy);
    mWindow->addAction(mActionCopy);
    connect(mActionCopy, SIGNAL(triggered()), mWindow, SLOT(copy()));

    mActionCut = new QAction(QIcon::fromTheme("edit-cut", mWindow->findIcon("edit-cut.png")), tr("Cut"),this);
    mActionCut->setShortcut(QKeySequence::Cut);
    mWindow->addAction(mActionCut);
    connect(mActionCut, SIGNAL(triggered()), mWindow, SLOT(cut()));

    mActionPaste = new QAction(QIcon::fromTheme("edit-paste", mWindow->findIcon("edit-paste.png")), tr("Paste"),this);
    mActionPaste->setShortcut(QKeySequence::Paste);
    mWindow->addAction(mActionPaste);
    connect(mActionPaste, SIGNAL(triggered()), mWindow, SLOT(paste()));

    mActionSelectAll = new QAction(QIcon::fromTheme("edit-select-all", mWindow->findIcon("edit-select-all.png")), tr("Select All"),this);
    mActionSelectAll->setShortcut(QKeySequence::SelectAll);
    mWindow->addAction(mActionSelectAll);
    connect(mActionSelectAll, SIGNAL(triggered()), this, SLOT(selectAllCommand()));

    mActionsList.append(mActionChangeType);
    mActionsList.append(mActionChangeContent);
    mActionsList.append(mActionShowContent);
    mActionsList.append(mActionShowAllContent);
    mActionsList.append(mActionHideAllContent);
    mActionsList.append(mActionDeleteContent);

    sep = new QAction(this);
    sep->setSeparator(true);
    mActionsList.append(sep);

    mActionsList.append(mActionChangeIdtf);
    mActionsList.append(mActionAddPoint);
    mActionsList.append(mActionRemovePoints);
    mActionsList.append(mActionSwapPairOrient);

    sep = new QAction(this);
    sep->setSeparator(true);
    mActionsList.append(sep);

    mActionsList.append(mActionCopy);
    mActionsList.append(mActionCut);
    mActionsList.append(mActionPaste);

    sep = new QAction(this);
    sep->setSeparator(true);
    mActionsList.append(sep);

    mActionsList.append(mActionSelectAll);

    sep = new QAction(this);
    sep->setSeparator(true);
    mActionsList.append(sep);

    mActionsList.append(mActionContourDelete);
    mActionsList.append(mActionDelete);
}

void SCgView::updateActionsState(int idx)
{
    Q_UNUSED(idx);

    mContextObject = 0;
    mContextUid = QUuid();

    if (!scene())
        return;

    QList <QGraphicsItem*> items = scene()->selectedItems();
    if(items.size() == 1)
        if(SCgObject::isSCgObjectType(items.first()->type()))
        {
            mContextObject = static_cast<SCgObject*>(items.first());
            mContextUid = mContextObject->uid();
        }

    bool const nodeType = (mContextObject) && (mContextObject->type() == SCgNode::Type);

    if(nodeType)
    {
        mActionChangeContent->setEnabled(true);
        mActionChangeContent->setVisible(true);
        SCgNode *node = static_cast<SCgNode*>(mContextObject);

        bool isContentData = node->isContentData();
        if(isContentData)
        {
            mActionChangeContent->setText(tr("Change content"));

            mActionShowContent->setChecked(node->isContentVisible());
        }
        else
            mActionChangeContent->setText(tr("Set content"));

        mActionDeleteContent->setEnabled(isContentData);
        mActionDeleteContent->setVisible(isContentData);

        mActionShowContent->setEnabled(isContentData);
        mActionShowContent->setVisible(isContentData);

    }else
    {
        mActionChangeContent->setEnabled(false);
        mActionChangeContent->setVisible(false);
        mActionShowContent->setEnabled(false);
        mActionShowContent->setVisible(false);
        mActionDeleteContent->setEnabled(false);
        mActionDeleteContent->setVisible(false);
    }

    bool const pairType = (mContextObject) && (mContextObject->type() == SCgPair::Type);
    bool const contourType = (mContextObject) && (mContextObject->type() == SCgContour::Type);

    mActionSwapPairOrient->setEnabled(pairType);
    mActionSwapPairOrient->setVisible(pairType);

    const bool pointObject = mContextObject &&
            (mContextObject->type() == SCgPair::Type ||
             mContextObject->type() == SCgBus::Type ||
             mContextObject->type() == SCgContour::Type);
    mActionAddPoint->setEnabled(pointObject);
    mActionAddPoint->setVisible(pointObject);

    const bool canRemovePoints = pairType &&
            static_cast<SCgPair*>(mContextObject)->points().size() > 2;
    mActionRemovePoints->setEnabled(canRemovePoints);
    mActionRemovePoints->setVisible(pairType);

    mActionChangeType->setEnabled(nodeType || pairType || contourType);
    mActionChangeType->setVisible(nodeType || pairType || contourType);

    mActionChangeIdtf->setEnabled(mContextObject);
    mActionChangeIdtf->setVisible(mContextObject);

    mActionContourDelete->setEnabled(contourType);
    mActionContourDelete->setVisible(contourType);

    bool isAnySelected = !scene()->selectedItems().isEmpty();
    mActionDelete->setEnabled(isAnySelected);
    mActionCut->setEnabled(isAnySelected);
    mActionCopy->setEnabled(isAnySelected);

    //check for showed/hidden contents
    items = scene()->items();
    SCgNode *node = 0;
    bool oneContentShowed = false, oneContentHidden = false;
    for(int i = 0; i < items.size(); ++i)
    {
        node = qgraphicsitem_cast<SCgNode*>(items.at(i));
        if (node && node->isContentVisible())
            oneContentShowed = true;
        else if (node && !node->isContentVisible() && node->isContentData())
            oneContentHidden = true;
    }
    mActionShowAllContent->setEnabled(oneContentHidden);
    mActionHideAllContent->setEnabled(oneContentShowed);
}

QList<QAction*> SCgView::actions() const
{
    return mActionsList;
}

void SCgView::contextMenuEvent(QContextMenuEvent *event)
{
    if (event->reason() == QContextMenuEvent::Keyboard || event->reason() == QContextMenuEvent::Other)
        return;
    // get scg-object under mouse
    QPointF mousePos = mapToScene(event->pos());
    mContextScenePos = mousePos;/* +
                                QPointF(horizontalScrollBar()->value(), verticalScrollBar()->value()) -
                                scene()->sceneRect().topLeft();*/

    SCgObject *object = static_cast<SCgScene*>(scene())->objectAt(mousePos);

    // create context menu
    if (mContextMenu)
    {
        delete mContextMenu;
        mContextMenu = 0;
    }

    // selection by right mouse click
    if(object && !object->isSelected())
    {
        scene()->clearSelection();
        object->setSelected(true);
    }

    // create new context menu
    mContextMenu = new QMenu;
    mContextMenu->addActions(mActionsList);

    mContextMenu->exec(event->globalPos());
}

void SCgView::selectAllCommand() const
{
    QList<QGraphicsItem*> list = items();
    QList<QGraphicsItem*>::iterator it = list.begin();
    for(; it != list.end(); ++it)
        (*it)->setSelected(true);
}

void SCgView::keyPressEvent(QKeyEvent *event)
{
    QGraphicsView::keyPressEvent(event);
}

void SCgView::keyReleaseEvent(QKeyEvent *event)
{
    QGraphicsView::keyReleaseEvent(event);
}

void SCgView::mouseMoveEvent (QMouseEvent * event)
{
    if(event->buttons() & Qt::MidButton)
    {
        viewport()->setCursor(Qt::ClosedHandCursor);
        QScrollBar *hBar = horizontalScrollBar();
        QScrollBar *vBar = verticalScrollBar();
        QPoint delta = event->pos() - mPrevMousePos;
        hBar->setValue(hBar->value() + (isRightToLeft() ? delta.x() : -delta.x()));
        vBar->setValue(vBar->value() - delta.y());
        mPrevMousePos = event->pos();
    }

    QGraphicsView::mouseMoveEvent(event);
}


void SCgView::mousePressEvent (QMouseEvent * event)
{
    if(event->button() == Qt::MidButton)
    {
        viewport()->setCursor(Qt::OpenHandCursor);
        mPrevMousePos = event->pos();
    }
    else
        QGraphicsView::mousePressEvent(event);
}

void SCgView::mouseReleaseEvent (QMouseEvent * event)
{
    if(event->button() == Qt::MidButton)
    {
        viewport()->setCursor(Qt::ArrowCursor);
        mPrevMousePos = event->pos();
    }
    else
        QGraphicsView::mouseReleaseEvent(event);
}


void SCgView::dragEnterEvent(QDragEnterEvent *evt)
{
    evt->acceptProposedAction();
}

void SCgView::dragLeaveEvent(QDragLeaveEvent *evt)
{
    evt->accept();
}

void SCgView::dragMoveEvent(QDragMoveEvent *evt)
{
    evt->acceptProposedAction();
}

void SCgView::dropEvent(QDropEvent *event)
{
    QGraphicsView::dropEvent(event);
    event->acceptProposedAction();
}

void SCgView::wheelEvent(QWheelEvent *event)
{
    if(event->modifiers() & Qt::ControlModifier)
        setScale(pow(2.0, event->angleDelta().y() / 280.0));
    else
        QGraphicsView::wheelEvent(event);
}

void SCgView::deleteSelected()
{
    static_cast<SCgScene*>(scene())->deleteSelObjectsCommand();
}

SCgObject *SCgView::resolveContextObject()
{
    if (!scene() || mContextUid.isNull())
    {
        mContextObject = 0;
        return 0;
    }
    for (QGraphicsItem *item : scene()->items())
    {
        if (!item || !SCgObject::isSCgObjectType(item->type()))
            continue;
        SCgObject *object = static_cast<SCgObject*>(item);
        if (object->uid() == mContextUid)
        {
            mContextObject = object;
            return object;
        }
    }
    mContextObject = 0;
    return 0;
}

void SCgView::deleteJustContour()
{
    SCgObject *context = resolveContextObject();
    if (!context || context->type() != SCgContour::Type || !scene())
        return;

    SCgContour *contour = static_cast<SCgContour*>(context);
    static_cast<SCgScene*>(scene())->deleteContourCommand(contour);
}

void SCgView::swapPairOrient()
{
    SCgObject *context = resolveContextObject();
    if (!context || context->type() != SCgPair::Type || !scene())
        return;

    SCgPair *pair = static_cast<SCgPair*>(context);
    static_cast<SCgScene*>(scene())->swapPairOrientCommand(pair);
}

void SCgView::addBendPoint()
{
    SCgObject *context = resolveContextObject();
    if (!context || !scene())
        return;

    if (context->type() != SCgPair::Type &&
        context->type() != SCgBus::Type &&
        context->type() != SCgContour::Type)
        return;

    static_cast<SCgScene*>(scene())->addPointCommand(
                static_cast<SCgPointObject*>(context), mContextScenePos);
}

void SCgView::removeBendPoints()
{
    SCgObject *context = resolveContextObject();
    if (!context || context->type() != SCgPair::Type || !scene())
        return;

    static_cast<SCgScene*>(scene())->removeBreakPointsCommand(
                static_cast<SCgPair*>(context));
}

void SCgView::changeIdentifier()
{
    SCgObject *context = resolveContextObject();
    if (!context || !scene())
        return;

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Change identifier"));

    QLabel* label = new QLabel(tr("New identifier:"),&dialog);
    QLineEdit* lineEdit = new QLineEdit(&dialog);

    QDialogButtonBox* buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok
                                                       | QDialogButtonBox::Cancel);
    buttonBox->setParent(&dialog);

    connect(buttonBox, SIGNAL(accepted()), &dialog, SLOT(accept()));
    connect(buttonBox, SIGNAL(rejected()), &dialog, SLOT(reject()));

    QVBoxLayout *layout = new QVBoxLayout;
    layout->addWidget(label);
    layout->addWidget(lineEdit);
    layout->addWidget(buttonBox);

    QCompleter *completer = new QCompleter(static_cast<SCgScene*>(scene())->idtfList(), &dialog);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    lineEdit->setCompleter(completer);
    QString oldIdtf = context->idtfValue();

    lineEdit->setText(oldIdtf);
    lineEdit->selectAll();

    dialog.setLayout(layout);
    lineEdit->setFocus();

    if (dialog.exec())
    {
        QString newIdtf = lineEdit->text();
        SCgObject *target = resolveContextObject();
        if (target && oldIdtf != newIdtf && target->idtfValue() != newIdtf)
            static_cast<SCgScene*>(scene())->changeIdtfCommand(target, newIdtf);
    }
}

void SCgView::showTypeDialog()
{
    SCgObject *context = resolveContextObject();
    if (!context)
        return;

    SCgTypeSelectionDialog typeDialog(context->type(), context->typeAlias());

    if (typeDialog.exec() == QDialog::Accepted)
        changeType(typeDialog.getChosenType());
}

void SCgView::changeType(const QString& newType)
{
    SCgObject *context = resolveContextObject();
    if (!context || !scene())
        return;

    static_cast<SCgScene*>(scene())->changeObjectTypeCommand(context, newType);
}

void SCgView::changeContent()
{
    SCgObject *context = resolveContextObject();
    if (!context || context->type() != SCgNode::Type || !scene())
        return;

    SCgNode *node = static_cast<SCgNode*>(context);
    SCgContentChangeDialog dlg(node, this);

    if (dlg.exec() == QDialog::Accepted)
    {
        SCgContent::ContInfo info;
        dlg.contentInfo(info);
        SCgNode *target = qgraphicsitem_cast<SCgNode*>(resolveContextObject());
        if (target && (target->contentType() != SCgContent::Empty ||
                       info.type != SCgContent::Empty))
            static_cast<SCgScene*>(scene())->changeContentDataCommand(target, info);
    }
}

void SCgView::setContentVisible(bool visibility)
{
    QAction* _sender = static_cast<QAction*>(sender());
    if (_sender == mActionShowContent)
    {
        SCgObject *context = resolveContextObject();
        if (!context || context->type() != SCgNode::Type || !scene())
            return;

        SCgNode *node = static_cast<SCgNode*>(context);

        if(visibility != node->isContentVisible())
            static_cast<SCgScene*>(scene())->changeContentVisibilityCommand(node, visibility);
    }
    else if (_sender == mActionShowAllContent)
    {
        static_cast<SCgScene*>(scene())->changeContentVisibilityCommand(0, true, true);
    }
    else if(_sender == mActionHideAllContent)
    {
        static_cast<SCgScene*>(scene())->changeContentVisibilityCommand(0, false, true);
    }
}

void SCgView::deleteContent()
{
    SCgObject *context = resolveContextObject();
    if (!context || context->type() != SCgNode::Type || !scene())
        return;

    SCgNode* node = static_cast<SCgNode*> (context);
    SCgContent::ContInfo empty;
    static_cast<SCgScene*>(scene())->changeContentDataCommand(node, empty);
}

void SCgView::setScale(const QString& sc)
{
    QTransform t = transform();
    //Default transform
    t.reset();

    //Getting percent value
    QString str = sc;
    str.remove("%");
    double d = str.toDouble()/100.0;

    //Checking if value d in proper range
    if (d < SCgWindow::minScale)
        d = SCgWindow::minScale;
    else
        if (d > SCgWindow::maxScale)
            d = SCgWindow::maxScale;

    //Setting transformation
    setTransform(t.scale(d,d),false);

    emit(scaleChanged(transform().mapRect(QRectF(0, 0, 1, 1)).width()));
}

void SCgView::setScale(qreal scaleFactor)
{
    // Factor, that will be set.
    qreal factor = transform().scale(scaleFactor, scaleFactor).mapRect(QRectF(0, 0, 1, 1)).width();

    if (factor < SCgWindow::minScale || factor > SCgWindow::maxScale)
    {
        // current zoom factor.
        qreal currFacror = transform().mapRect(QRectF(0, 0, 1, 1)).width();

        if (factor < SCgWindow::minScale)
            factor = SCgWindow::minScale;
        else
            factor = SCgWindow::maxScale;
        // calculates factor, that fit in proper range(0.2 .. 9.99)
        scaleFactor = factor / currFacror;
    }

    scale(scaleFactor, scaleFactor);

    emit(scaleChanged(factor));
}

void SCgView::setScene(SCgScene* scene)
{
    QGraphicsView::setScene(scene);
    connect(scene, SIGNAL(sceneRectChanged(const QRectF&)), this, SLOT(updateSceneRect(const QRectF&)) );
    connect(scene, SIGNAL(selectionChanged()), this, SLOT(updateActionsState()) );
    connect(scene, SIGNAL(editModeChanged(int)), this, SLOT(editModeChanged(int)));
    updateActionsState();
}

void SCgView::updateSceneRect(const QRectF& rect)
{
    if(!isSceneRectControlled && !sceneRect().contains(rect))
        isSceneRectControlled = true;

    if(isSceneRectControlled)
    {
        QPointF topLeft = mapToScene(0,0);
        QPointF bottomRight = mapToScene(viewport()->width(), viewport()->height());
        QRectF vis(topLeft, bottomRight);
        QRectF result = rect.adjusted(-100, -100, 100, 100).united(vis).united(sceneRect());
        setSceneRect(result);

        emit sceneRectChanged(result);
    }
}

void SCgView::editModeChanged(int mode)
{
    setContextMenuPolicy(mode == SCgScene::Mode_Select ? Qt::DefaultContextMenu : Qt::NoContextMenu);
}
