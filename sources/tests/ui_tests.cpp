/*
 * UI-level regression tests for the SCg canvas.
 *
 * Simulates the exact gesture that used to crash: dragging an arrow endpoint
 * and releasing it over empty canvas.
 */

#include "scgwindow.h"
#include "scgview.h"
#include "scgscene.h"
#include "scgnode.h"
#include "scgpair.h"
#include "scgbus.h"
#include "scgcontour.h"
#include "scgtextitem.h"
#include "scgnodetextitem.h"
#include "scgpointgraphicsitem.h"
#include "scglayoutmanager.h"
#include "arrangers/scgarrangergrid.h"
#include "gwf/gwffilewriter.h"
#include "scs/scspanel.h"
#include "scs/scsconverter.h"
#include "scgconfig.h"
#include "scgtypedialog.h"

#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextEdit>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUndoStack>
#include <QTest>
#include <QTimer>

#include <cstdio>

static int failures = 0;

static bool pointsClose(const QPointF &a, const QPointF &b, qreal eps = 0.01)
{
    return qAbs(a.x() - b.x()) <= eps && qAbs(a.y() - b.y()) <= eps;
}

#define CHECK(condition, message)                                              \
    do {                                                                       \
        if (!(condition)) {                                                    \
            std::fprintf(stderr, "FAIL: %s (line %d)\n", message, __LINE__);   \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static QByteArray twoNodePairState()
{
    QJsonArray objects;

    QJsonObject a;
    a["uid"] = "aaaaaaaa-1111-1111-1111-111111111111";
    a["kind"] = "node";
    a["type_alias"] = "node/const/perm/general";
    a["idtf"] = "A";
    a["x"] = 120;
    a["y"] = 160;
    objects.append(a);

    QJsonObject b;
    b["uid"] = "bbbbbbbb-1111-1111-1111-111111111111";
    b["kind"] = "node";
    b["type_alias"] = "node/const/perm/general";
    b["idtf"] = "B";
    b["x"] = 420;
    b["y"] = 160;
    objects.append(b);

    QJsonObject pair;
    pair["uid"] = "cccccccc-1111-1111-1111-111111111111";
    pair["kind"] = "pair";
    pair["type_alias"] = "pair/const/pos/perm/orient/membership";
    pair["begin"] = a["uid"];
    pair["end"] = b["uid"];
    pair["begin_dot"] = 0;
    pair["end_dot"] = 0;
    QJsonArray points;
    points.append(QJsonArray() << 120 << 160);
    points.append(QJsonArray() << 420 << 160);
    pair["points"] = points;
    objects.append(pair);

    QJsonObject root;
    root["format"] = "kbe-state";
    root["version"] = 2;
    root["objects"] = objects;
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

class CountingObserver : public EditorObserverInterface
{
public:
    int changed = 0;
    void updateEvent(EditorInterface *, EditEvents event) override
    {
        if (event == ContentChanged)
            ++changed;
    }
};

static QByteArray oneNodeState()
{
    QJsonObject node;
    node["uid"] = "dddddddd-1111-1111-1111-111111111111";
    node["kind"] = "node";
    node["type_alias"] = "node/const/perm/general";
    node["idtf"] = "Drag me";
    node["x"] = 220;
    node["y"] = 220;

    QJsonObject root;
    root["format"] = "kbe-state";
    root["version"] = 2;
    root["objects"] = QJsonArray() << node;
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

static int countObjects(SCgScene *scene, int type)
{
    int count = 0;
    if (!scene)
        return 0;
    for (QGraphicsItem *item : scene->items())
        if (item->type() == type)
            ++count;
    return count;
}

static void testScsOldGwfImport()
{
    const QString source = QDir(QCoreApplication::applicationDirPath())
            .absoluteFilePath(QStringLiteral("../../example/ru/space/sun_system.gwf"));
    if (!QFile::exists(source))
        return; // portable test runs from a source checkout

    QTemporaryDir dir;
    SCgWindow window("scs-old-gwf");
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.resize(1100, 720);
    window.show();

    CHECK(window.loadFromFile(source), "legacy GWF must load");
    EditorInterface *legacyEditor = &window;
    CHECK(!legacyEditor->isSaved(),
          "legacy GWF without a sidecar must be marked for saving");
    const QString gwf = dir.filePath("legacy.gwf");
    const QString scs = dir.filePath("legacy.scs");
    CHECK(window.saveToFile(gwf), "legacy GWF must save as a project");
    CHECK(QFile::exists(scs), "legacy GWF must get a paired SCS file");
    CHECK(legacyEditor->isSaved(), "saving both files must clear the dirty state");
    window.close();

    SCgWindow reopened("scs-old-gwf-reopen");
    reopened.setAttribute(Qt::WA_DeleteOnClose, false);
    reopened.resize(1100, 720);
    reopened.show();
    CHECK(reopened.loadFromFile(scs), "the generated SCS must open as a project");
    SCgScene *scene = reopened.findChild<SCgScene*>();
    if (scene)
    {
        CHECK(countObjects(scene, SCgNode::Type) == 9,
              "legacy GWF nodes must survive the SCS round trip");
        CHECK(countObjects(scene, SCgPair::Type) == 8,
              "legacy GWF arrows must survive the SCS round trip");
        CHECK(countObjects(scene, SCgBus::Type) == 1,
              "legacy GWF buses must survive the SCS round trip");
    }
    reopened.close();
}

static void testScsAnonymousEndpoint()
{
    SCgWindow window("scs-anonymous");
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.resize(1000, 700);
    window.show();

    const QString source = QDir(QCoreApplication::applicationDirPath())
            .absoluteFilePath(QStringLiteral("../../example/ru/space/sun_system.gwf"));
    if (QFile::exists(source))
        CHECK(window.loadFromFile(source), "bus graph must load before SCS edit");
    else
        CHECK(window.deserializeDocument(twoNodePairState()),
              "existing graph must load before SCS edit");

    QPlainTextEdit *editor = window.findChild<QPlainTextEdit*>("scsEditor");
    CHECK(editor != 0, "SCS editor must exist");
    if (!editor)
        return;

    // Reproduce the crash report: typing a triple with an anonymous object
    // into a document that already contains graph objects and type lines.
    // Intermediate prefixes matter too: the panel applies the text after a
    // short pause, so `creation =>` and `creation => ...` are applied as well.
    const QString base = editor->toPlainText();
    const QString typed = QStringLiteral("creation => ...;;\n");
    const int risky[] = { 12, 13, 14, 15, 16, 17, 18 };
    for (int length : risky)
    {
        editor->setPlainText(base + typed.left(length));
        QTest::qWait(420);
    }

    SCgScene *scene = window.findChild<SCgScene*>();
    CHECK(scene != 0, "SCS editor must be connected to a scene");
    if (scene)
    {
        CHECK(countObjects(scene, SCgNode::Type) > 0,
              "SCS anonymous endpoint must leave a valid graph");
        CHECK(countObjects(scene, SCgPair::Type) >= 1,
              "SCS anonymous endpoint must leave a valid arrow");
    }
    window.close();
}

static void testScsContourProject()
{
    QTemporaryDir dir;
    CHECK(dir.isValid(), "contour project directory must be available");

    // Produce a real GWF file with nested contours and children.
    QUndoStack undo;
    SCgScene sourceScene(&undo);
    SCgContour *outer = sourceScene.createSCgContour(
        QVector<QPointF>() << QPointF(20, 20) << QPointF(520, 20)
                           << QPointF(520, 420) << QPointF(20, 420));
    SCgContour *inner = sourceScene.createSCgContour(
        QVector<QPointF>() << QPointF(160, 120) << QPointF(380, 120)
                           << QPointF(380, 320) << QPointF(160, 320));
    SCgNode *innerNode = sourceScene.createSCgNode(QPointF(250, 220));
    innerNode->setIdtfValue("inner_node");
    SCgNode *outerNode = sourceScene.createSCgNode(QPointF(80, 80));
    outerNode->setIdtfValue("outer_node");
    inner->setParentItem(outer);
    innerNode->setParentItem(inner);
    outerNode->setParentItem(outer);

    const QString sourceGwf = dir.filePath("contours.gwf");
    GWFFileWriter writer;
    CHECK(writer.save(sourceGwf, &sourceScene), "contour GWF must save");

    SCgWindow window("contour-project");
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.resize(1100, 720);
    window.show();
    CHECK(window.loadFromFile(sourceGwf), "contour GWF must load");
    CHECK(!static_cast<EditorInterface*>(&window)->isSaved(),
          "GWF without an SCS sidecar must be marked for saving");

    const QString projectGwf = dir.filePath("contours-project.gwf");
    const QString projectScs = dir.filePath("contours-project.scs");
    CHECK(window.saveToFile(projectGwf),
          "contour project must save both files");
    CHECK(QFile::exists(projectGwf) && QFile::exists(projectScs),
          "contour project must create GWF and SCS");

    QFile scs(projectScs);
    CHECK(scs.open(QIODevice::ReadOnly | QIODevice::Text),
          "contour SCS must be readable");
    const QString scsText = QString::fromUtf8(scs.readAll());
    CHECK(scsText.contains("kbe_contour") &&
          scsText.contains("inner_node") &&
          scsText.contains("outer_node"),
          "SCS must represent contours and their membership");
    window.close();

    SCgWindow reopened("contour-project-reopen");
    reopened.setAttribute(Qt::WA_DeleteOnClose, false);
    reopened.resize(1100, 720);
    reopened.show();
    CHECK(reopened.loadFromFile(projectScs),
          "contour SCS must import back into the graph");
    SCgScene *scene = reopened.findChild<SCgScene*>();
    if (scene)
    {
        CHECK(countObjects(scene, SCgContour::Type) == 2,
              "both contours must survive the project round trip");
        CHECK(countObjects(scene, SCgNode::Type) == 2,
              "both contour children must survive the project round trip");
    }
    reopened.close();
}

static void testScsCoordinateHighlight()
{
    SCgWindow window("scs-coordinate-highlight");
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.resize(1100, 720);
    window.show();
    SCgScene *scene = window.findChild<SCgScene*>();
    SCgScsPanel *panel = window.findChild<SCgScsPanel*>();
    CHECK(scene && panel, "coordinate highlight needs scene and SCS panel");
    if (!scene || !panel)
        return;

    SCgNode *a = scene->createSCgNode(QPointF(100, 100));
    a->setIdtfValue("a");
    SCgNode *b = scene->createSCgNode(QPointF(300, 100));
    b->setIdtfValue("b");
    SCgNode *c = scene->createSCgNode(QPointF(300, 300));
    c->setIdtfValue("c");
    SCgPair *ab = scene->createSCgPair(a, b, QVector<QPointF>());
    scene->createSCgPair(c, ab, QVector<QPointF>());

    const QString text = Scs::Converter::generate(scene);
    panel->setText(text);
    QPlainTextEdit *editor = panel->findChild<QPlainTextEdit*>("scsEditor");
    CHECK(editor != 0, "SCS editor must exist");
    if (!editor)
        return;

    int targetPosition = -1;
    QString targetToken;
    for (QTextBlock block = editor->document()->begin();
         block.isValid(); block = block.next())
    {
        const QString line = block.text();
        const QString marker = QStringLiteral("// kbe-coords ");
        const int markerPos = line.indexOf(marker);
        if (markerPos < 0)
            continue;
        const QString coords = line.mid(markerPos + marker.size()).trimmed();
        const QStringList parts = coords.split(QLatin1Char(';'));
        if (parts.size() < 3)
            continue;
        const QStringList xy = parts.at(1).trimmed().split(QLatin1Char(','));
        if (xy.size() != 2)
            continue;
        const QPointF wanted(xy.at(0).toDouble(), xy.at(1).toDouble());
        SCgNode *candidates[] = { a, b, c };
        for (SCgNode *node : candidates)
            if (pointsClose(node->scenePos(), wanted))
                targetToken = node->idtfValue();
        const int second = markerPos + marker.size() +
                parts.at(0).size() + 1;
        targetPosition = block.position() + second + 1;
        break;
    }
    CHECK(targetPosition >= 0, "a three-vertex statement must have three coordinates");
    if (targetPosition < 0)
        return;

    QTextCursor cursor(editor->document());
    cursor.setPosition(targetPosition);
    editor->setTextCursor(cursor);
    QTest::qWait(80);

    QGraphicsItem *selected = scene->selectedItems().isEmpty()
            ? 0 : scene->selectedItems().first();
    CHECK(selected != 0 && selected->type() == SCgNode::Type,
          "placing the cursor on a coordinate must highlight the graph node");
    if (selected && selected->type() == SCgNode::Type)
        CHECK(static_cast<SCgNode*>(selected)->idtfValue() == targetToken,
              "the highlighted graph node must match the coordinate token");
    const QList<QTextEdit::ExtraSelection> selections = editor->extraSelections();
    CHECK(!selections.isEmpty(), "the related SCS token must be highlighted");
    if (!selections.isEmpty())
        CHECK(selections.first().cursor.selectedText() == targetToken,
              "the highlighted code token must match the coordinate object");
}

static void testScsArrowCoordinateHighlight()
{
    SCgWindow window("scs-arrow-highlight");
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.resize(1100, 720);
    window.show();
    SCgScene *scene = window.findChild<SCgScene*>();
    SCgScsPanel *panel = window.findChild<SCgScsPanel*>();
    CHECK(scene && panel, "arrow highlight needs scene and SCS panel");
    if (!scene || !panel)
        return;

    SCgNode *a = scene->createSCgNode(QPointF(100, 100));
    a->setIdtfValue("ha");
    SCgNode *b = scene->createSCgNode(QPointF(400, 100));
    b->setIdtfValue("hb");
    QVector<QPointF> bent;
    bent << QPointF(100, 100) << QPointF(250, 40) << QPointF(400, 100);
    SCgPair *pair = scene->createSCgPair(a, b, bent);
    pair->setPoints(bent);

    const QString text = Scs::Converter::generate(scene);
    panel->setText(text);
    QPlainTextEdit *editor = panel->findChild<QPlainTextEdit*>("scsEditor");
    CHECK(editor != 0, "SCS editor must exist");
    if (!editor)
        return;

    int targetPosition = -1;
    for (QTextBlock block = editor->document()->begin();
         block.isValid(); block = block.next())
    {
        const QString line = block.text();
        const int marker = line.indexOf(QStringLiteral("kbe-arrow "));
        if (marker < 0)
            continue;
        const int firstPoint = marker + QStringLiteral("kbe-arrow ").size() + 2;
        targetPosition = block.position() + firstPoint;
        break;
    }
    CHECK(targetPosition >= 0, "arrow line must contain kbe-arrow comment");
    if (targetPosition < 0)
        return;

    QTextCursor cursor(editor->document());
    cursor.setPosition(targetPosition);
    editor->setTextCursor(cursor);
    QTest::qWait(80);

    QGraphicsItem *selected = scene->selectedItems().isEmpty()
            ? 0 : scene->selectedItems().first();
    CHECK(selected != 0 && selected->type() == SCgPair::Type,
          "hovering arrow coordinates must highlight the arrow on the canvas");
    if (selected && selected->type() == SCgPair::Type)
        CHECK(selected == pair, "highlighted arrow must be the one from the comment");

    QTextCursor codeCursor(editor->document());
    codeCursor.setPosition(0);
    editor->setTextCursor(codeCursor);
    QTest::qWait(50);
    CHECK(scene->selectedItems().isEmpty(),
          "leaving arrow coordinates must clear the canvas highlight");
}

static void testContourNodeCanBeSelected()
{
    SCgWindow window("contour-click");
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.resize(1100, 720);
    window.show();
    SCgScene *scene = window.findChild<SCgScene*>();
    SCgView *view = window.findChild<SCgView*>();
    CHECK(scene && view, "contour click test needs scene and view");
    if (!scene || !view)
        return;

    QVector<QPointF> points;
    points << QPointF(20, 20) << QPointF(420, 20)
           << QPointF(420, 320) << QPointF(20, 320);
    SCgContour *contour = scene->createSCgContour(points);
    SCgNode *node = scene->createSCgNode(QPointF(220, 170));
    node->setIdtfValue("inside_click");
    view->centerOn(QPointF(220, 170));
    QTest::qWait(120);

    CHECK(scene->itemAt(node->scenePos()) == node,
          "node inside a contour must be the hit target");
    const QPoint pos = view->mapFromScene(node->scenePos());
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, pos);
    QTest::qWait(100);
    CHECK(node->isSelected() && !contour->isSelected(),
          "clicking a node inside a contour must select the node, not the contour");
}

static void testSelectedIdentifierUsesSelectedColor()
{
    const QPalette oldPalette = QApplication::palette();
    QPalette dark = oldPalette;
    dark.setColor(QPalette::Window, QColor(24, 28, 38));
    dark.setColor(QPalette::Base, QColor(16, 20, 28));
    dark.setColor(QPalette::WindowText, QColor(220, 228, 240));
    QApplication::setPalette(dark);

    SCgWindow window("dark-idtf");
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.resize(900, 650);
    window.show();
    window.applyTheme();

    SCgScene *scene = window.findChild<SCgScene*>();
    CHECK(scene != 0, "dark identifier test needs a scene");
    if (!scene)
        return;

    SCgNode *node = scene->createSCgNode(QPointF(200, 180));
    node->setIdtfValue("selected_identifier");
    QTest::qWait(60);
    node->setSelected(true);
    QTest::qWait(60);

    SCgTextItem *text = 0;
    for (QGraphicsItem *child : node->childItems())
        if (child->type() == SCgNodeTextItem::Type)
            text = static_cast<SCgTextItem*>(child);
    CHECK(text != 0, "selected node must have an identifier item");
    if (text)
        CHECK(text->defaultTextColor() ==
              scg_cfg_get_value_color(scg_text_element_color_selected),
              "selected identifier must switch to the selection colour");

    window.close();
    QApplication::setPalette(oldPalette);
}

static void testScsBlankLineDoesNotReapply()
{
    SCgScsPanel panel;
    panel.setText(QStringLiteral("alpha -> beta;;\n"));
    QPlainTextEdit *editor = panel.findChild<QPlainTextEdit*>("scsEditor");
    CHECK(editor != 0, "SCS panel must expose its editor");
    if (!editor)
        return;

    QSignalSpy edits(&panel, SIGNAL(textEdited(QString)));
    editor->setPlainText(QStringLiteral("\n\nalpha -> beta;;\n\n"));
    QTest::qWait(420);
    CHECK(edits.count() == 0,
          "blank lines must not re-apply an unchanged SCS document");

    editor->setPlainText(QStringLiteral("alpha -> gamma;;\n"));
    QTest::qWait(420);
    CHECK(edits.count() == 1,
          "a real SCS change must still trigger conversion");
}

static void testGridAlignmentKeepsCanvasGrid()
{
    QSettings settings;
    const QVariant oldGrid = settings.value("/kbe/Appearance/Grid", true);
    settings.setValue("/kbe/Appearance/Grid", true);

    SCgWindow window("grid-align");
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.resize(1000, 700);
    window.show();

    SCgScene *scene = window.findChild<SCgScene*>();
    SCgView *view = window.findChild<SCgView*>();
    CHECK(scene && view, "grid test needs a scene and view");
    if (!scene || !view)
        return;

    SCgNode *a = scene->createSCgNode(QPointF(37, 44));
    a->setIdtfValue("grid_a");
    SCgNode *b = scene->createSCgNode(QPointF(83, 91));
    b->setIdtfValue("grid_b");
    scene->createSCgPair(a, b, QVector<QPointF>());
    QTest::qWait(100);

    // Accept the modal grid dialog without user interaction.
    SCgLayoutManager::instance().addArranger(new SCgGridArranger(0));
    QTimer::singleShot(150, []() {
        for (QWidget *widget : QApplication::allWidgets())
        {
            QDialog *dialog = qobject_cast<QDialog*>(widget);
            if (dialog && dialog->isVisible())
            {
                dialog->accept();
                return;
            }
        }
    });
    SCgLayoutManager::instance().arrange(view, SCgGridArranger::Type);

    CHECK(scene->isGridDrawn(), "grid alignment must not hide the canvas grid");
    CHECK(scene->gridXStep() == 24 && scene->gridYStep() == 24,
          "grid alignment must restore the settings grid step");
    CHECK(pointsClose(a->pos(), QPointF(30, 45)),
          "grid alignment must snap a node to the 15 px grid");
    CHECK(pointsClose(b->pos(), QPointF(90, 90)),
          "grid alignment must snap the second node");
    CHECK(scene->items().size() >= 3, "grid alignment must keep the edge");

    window.close();
    settings.setValue("/kbe/Appearance/Grid", oldGrid);
}

static void testImmediateScsSave()
{
    QTemporaryDir dir;
    CHECK(dir.isValid(), "temporary project directory must be available");
    if (!dir.isValid())
        return;
    SCgWindow window("immediate-save");
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    EditorInterface *document = &window;
    auto *editor = window.findChild<QPlainTextEdit*>("scsEditor");
    auto *panel = window.findChild<SCgScsPanel*>();
    CHECK(editor && panel, "SCS editor must be present");
    if (!editor || !panel)
        return;

    const QString gwf = dir.filePath("quick.gwf");
    const QString source = QStringLiteral("alpha -> beta;;\n");
    editor->setPlainText(source);
    CHECK(!document->isSaved(), "a pending source edit must prevent silent close");
    CHECK(window.saveToFile(gwf), "saving before the debounce must succeed");
    CHECK(document->isSaved() && !panel->hasPendingEdit(),
          "save must apply pending conversion exactly once");
    SCgWindow reopened("quick-reopen");
    reopened.setAttribute(Qt::WA_DeleteOnClose, false);
    CHECK(reopened.loadFromFile(gwf), "saved graph must reopen");
    CHECK(countObjects(reopened.findChild<SCgScene*>(), SCgPair::Type) == 1,
          "GWF must include the last edit without importing SCS again");

    const QString formatted = QStringLiteral("\n") + source;
    editor->setPlainText(formatted);
    panel->flushPendingEdit();
    CHECK(!document->isSaved(), "formatting edits must be saved even without conversion");
    CHECK(window.saveToFile(gwf), "source formatting must save");
    QFile sidecar(dir.filePath("quick.scs"));
    CHECK(sidecar.open(QIODevice::ReadOnly | QIODevice::Text) &&
          QString::fromUtf8(sidecar.readAll()) == formatted,
          "a short buffered source must be written in full");
    editor->setPlainText(QStringLiteral("alpha -> ;;"));
    panel->flushPendingEdit();
    CHECK(!document->isSaved(), "unfinished input must not bypass the close prompt");
}

static void testScsProject()
{
    QTemporaryDir dir;
    CHECK(dir.isValid(), "temporary project directory must be available");

    SCgWindow window("scs-project");
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.resize(1100, 720);
    window.show();

    CHECK(window.isScsPanelVisible(), "SCS panel must be visible by default");
    window.setScsPanelVisible(false);
    CHECK(!window.isScsPanelVisible(), "SCS panel must be hideable");
    window.setScsPanelVisible(true);
    CHECK(window.isScsPanelVisible(), "SCS panel must be showable again");

    QPlainTextEdit *editor = window.findChild<QPlainTextEdit*>("scsEditor");
    CHECK(editor != 0, "SCS panel must be present in the SCg editor");
    if (!editor)
        return;

    editor->setPlainText(QStringLiteral(
        "one -> two;;\n"
        "two -> [linked];;\n"
        "one <- sc_node_class;;\n"));
    QTest::qWait(650);

    SCgScene *scene = window.findChild<SCgScene*>();
    CHECK(scene != 0, "SCS panel must be connected to the scene");
    if (scene)
    {
        CHECK(countObjects(scene, SCgNode::Type) == 3,
              "SCS text must create three nodes");
        CHECK(countObjects(scene, SCgPair::Type) == 2,
              "SCS text must create two edges");
    }

    const QString gwfPath = dir.filePath("project.gwf");
    const QString scsPath = dir.filePath("project.scs");
    CHECK(window.saveToFile(gwfPath), "project must save");
    CHECK(QFile::exists(gwfPath), "project must create the GWF file");
    CHECK(QFile::exists(scsPath), "project must create the paired SCS file");

    QFile scs(scsPath);
    CHECK(scs.open(QIODevice::ReadOnly | QIODevice::Text),
          "saved SCS must be readable");
    const QString scsText = QString::fromUtf8(scs.readAll());
    CHECK(scsText.contains("one -> two;;"),
          "saved SCS must keep the graph source");

    SCgWindow loaded("scs-project-load");
    loaded.setAttribute(Qt::WA_DeleteOnClose, false);
    loaded.resize(1100, 720);
    loaded.show();
    CHECK(loaded.loadFromFile(scsPath),
          "opening the SCS side must import the project");
    SCgScene *loadedScene = loaded.findChild<SCgScene*>();
    if (loadedScene)
    {
        CHECK(countObjects(loadedScene, SCgNode::Type) == 3,
              "SCS import must restore all nodes");
        CHECK(countObjects(loadedScene, SCgPair::Type) == 2,
              "SCS import must restore all edges");
    }
    loaded.close();
    window.close();

    // A graph created/loaded without a sidecar must generate one on save.
    SCgWindow graphWindow("scs-graph");
    graphWindow.setAttribute(Qt::WA_DeleteOnClose, false);
    graphWindow.resize(1100, 720);
    graphWindow.show();
    CHECK(graphWindow.deserializeDocument(twoNodePairState()),
          "graph must load for SCS export");
    QTest::qWait(100);
    QPlainTextEdit *graphEditor =
            graphWindow.findChild<QPlainTextEdit*>("scsEditor");
    CHECK(graphEditor && graphEditor->toPlainText().contains("A -> B;;"),
          "graph edits must be converted to SCS");

    const QString graphGwf = dir.filePath("graph.gwf");
    const QString graphScs = dir.filePath("graph.scs");
    CHECK(graphWindow.saveToFile(graphGwf), "graph must save");
    CHECK(QFile::exists(graphScs),
          "saving a GWF must create its paired SCS file");
    graphWindow.close();
}

static QByteArray duplicateNodesState()
{
    QJsonArray objects;

    QJsonObject a;
    a["uid"] = "11111111-aaaa-4111-8111-111111111111";
    a["kind"] = "node";
    a["type_alias"] = "node/const/perm/general";
    a["idtf"] = "same_name";
    a["x"] = 120;
    a["y"] = 90;
    objects.append(a);

    QJsonObject b;
    b["uid"] = "22222222-bbbb-4222-8222-222222222222";
    b["kind"] = "node";
    b["type_alias"] = "node/const/perm/general";
    b["idtf"] = "same_name";
    b["x"] = 430;
    b["y"] = 140;
    objects.append(b);

    QJsonObject c;
    c["uid"] = "33333333-cccc-4333-8333-333333333333";
    c["kind"] = "node";
    c["type_alias"] = "node/const/perm/general";
    c["idtf"] = "  padded name  ";
    c["x"] = 260;
    c["y"] = 280;
    objects.append(c);

    QJsonObject pair;
    pair["uid"] = "44444444-dddd-4444-8444-444444444444";
    pair["kind"] = "pair";
    pair["type_alias"] = "pair/const/pos/perm/orient/membership";
    pair["begin"] = a["uid"];
    pair["end"] = c["uid"];
    pair["begin_dot"] = 0;
    pair["end_dot"] = 0;
    QJsonArray points;
    points.append(QJsonArray() << 120 << 90);
    points.append(QJsonArray() << 260 << 280);
    pair["points"] = points;
    objects.append(pair);

    QJsonObject root;
    root["format"] = "kbe-state";
    root["version"] = 2;
    root["objects"] = objects;
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

static void testScsEditPreservesDuplicateLayout()
{
    SCgWindow window("scs-duplicates");
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.resize(1100, 720);
    window.show();
    CHECK(window.deserializeDocument(duplicateNodesState()),
          "duplicate-node document must load");
    QTest::qWait(120);

    QPlainTextEdit *editor = window.findChild<QPlainTextEdit*>("scsEditor");
    SCgScene *scene = window.findChild<SCgScene*>();
    CHECK(editor && scene, "SCS panel and scene must exist");
    if (!editor || !scene)
        return;

    const QString base = editor->toPlainText();
    CHECK(!base.contains("kbe-node") && base.contains("same_name_2"),
          "SCS text for duplicate identifiers must use readable unique tokens");
    editor->setPlainText(base + QStringLiteral("new_node -> same_name;;\n"));
    QTest::qWait(700);

    CHECK(countObjects(scene, SCgNode::Type) == 4,
          "editing SCS must keep duplicate nodes and add the new one");
    CHECK(countObjects(scene, SCgPair::Type) == 2,
          "editing SCS must preserve old arrow and add the new one");

    auto nodeByUid = [scene](const QString &uid) -> SCgNode* {
        for (QGraphicsItem *item : scene->items())
        {
            if (item->type() != SCgNode::Type)
                continue;
            SCgNode *node = static_cast<SCgNode*>(item);
            if (node->uid().toString(QUuid::WithoutBraces) == uid)
                return node;
        }
        return 0;
    };

    SCgNode *a = nodeByUid("11111111-aaaa-4111-8111-111111111111");
    SCgNode *b = nodeByUid("22222222-bbbb-4222-8222-222222222222");
    SCgNode *c = nodeByUid("33333333-cccc-4333-8333-333333333333");
    CHECK(a && b && c, "all existing node UUIDs must survive an SCS edit");
    if (a && b && c)
    {
        CHECK(pointsClose(a->scenePos(), QPointF(120, 90)),
              "first duplicate node must not jump after an SCS edit");
        CHECK(pointsClose(b->scenePos(), QPointF(430, 140)),
              "second duplicate node must not jump after an SCS edit");
        CHECK(pointsClose(c->scenePos(), QPointF(260, 280)),
              "padded-identifier node must not jump after an SCS edit");
        CHECK(a->idtfValue() == "same_name" && b->idtfValue() == "same_name",
              "both duplicate nodes must keep their identifier");
        CHECK(c->idtfValue() == QStringLiteral("  padded name  "),
              "padded identifier must stay exact");
    }
    window.close();
}

static void testRemoteCursorAnimation()
{
    SCgWindow window("cursor-animation");
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.resize(900, 650);
    window.show();
    QTest::qWait(60);

    SCgView *view = window.findChild<SCgView*>();
    CHECK(view != 0, "cursor animation test needs a view");
    if (!view)
        return;

    CollaborationCursor cursor;
    cursor.name = "Remote";
    cursor.color = QColor("#ff3d71");
    cursor.scenePosition = QPointF(100, 100);
    cursor.visible = true;
    window.setCollaborationCursors(QVector<CollaborationCursor>() << cursor);

    auto remotePosition = [view]() -> QPointF {
        for (const CollaborationCursor &item : view->collaborationCursors())
            if (item.name == "Remote")
                return item.scenePosition;
        return QPointF(-1, -1);
    };

    CHECK(pointsClose(remotePosition(), QPointF(100, 100), 1.0),
          "new remote cursor must appear at its initial position");

    cursor.scenePosition = QPointF(500, 300);
    window.setCollaborationCursors(QVector<CollaborationCursor>() << cursor);
    CHECK(pointsClose(remotePosition(), QPointF(100, 100), 5.0),
          "cursor updates must not teleport between points");

    // Wait for the animation timer to produce an intermediate frame.  A
    // fixed sleep is flaky on slow CI runners (macOS arm64 can lag >60 ms).
    QPointF middle;
    QElapsedTimer animationTimer;
    animationTimer.start();
    while (animationTimer.elapsed() < 800)
    {
        QTest::qWait(10);
        middle = remotePosition();
        if (!pointsClose(middle, QPointF(100, 100), 10.0) &&
            !pointsClose(middle, QPointF(500, 300), 10.0))
            break;
    }
    CHECK(!pointsClose(middle, QPointF(100, 100), 10.0) &&
          !pointsClose(middle, QPointF(500, 300), 10.0),
          "cursor must be animated smoothly between old and new position");

    QTest::qWait(700);
    CHECK(pointsClose(remotePosition(), QPointF(500, 300), 0.5),
          "cursor animation must settle at the latest position");

    window.close();
}

static void testTypePickerPreselectsCurrentType()
{
    {
        SCgTypeSelectionDialog dialog(SCgNode::Type,
                                      QStringLiteral("node/const/perm/group"));
        QPushButton *selected = 0;
        for (QPushButton *button : dialog.findChildren<QPushButton*>())
        {
            if (button->property("typeAlias").toString() ==
                QStringLiteral("node/const/perm/group"))
                selected = button;
        }
        CHECK(selected != 0, "current node type button must exist");
        CHECK(selected && selected->isChecked(),
              "current node type must be preselected in the picker");
        CHECK(dialog.findChild<QLabel*>() != 0, "picker must expose preview");
        if (qEnvironmentVariableIsSet("KBE_PICKER_SHOT"))
        {
            dialog.show();
            QTest::qWait(80);
            dialog.grab().save(qEnvironmentVariable("KBE_PICKER_SHOT"));
        }
    }

    {
        // Legacy 3-part aliases are normalised to the canonical 4-part type.
        SCgTypeSelectionDialog dialog(SCgNode::Type,
                                      QStringLiteral("node/var/group"));
        QPushButton *selected = 0;
        for (QPushButton *button : dialog.findChildren<QPushButton*>())
        {
            if (button->property("typeAlias").toString() ==
                QStringLiteral("node/var/perm/group"))
                selected = button;
        }
        CHECK(selected != 0 && selected->isChecked(),
              "legacy node alias must preselect its canonical type");
    }

    {
        SCgTypeSelectionDialog dialog(SCgPair::Type,
                                      QStringLiteral("pair/const/pos/perm/orient/membership"));
        QPushButton *selected = 0;
        for (QPushButton *button : dialog.findChildren<QPushButton*>())
        {
            if (button->property("typeAlias").toString() ==
                QStringLiteral("pair/const/pos/perm/orient/membership"))
                selected = button;
        }
        CHECK(selected != 0 && selected->isChecked(),
              "current pair type must be preselected in the picker");
    }
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    SCgWindow window("ui-test");
    // MainWindow manages tab deletion; standalone test windows should not
    // self-delete on close (otherwise the stack object is destroyed twice).
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.resize(900, 650);
    window.show();

    CHECK(window.deserializeDocument(twoNodePairState()), "document must load");
    QTest::qWait(150);

    SCgView *view = window.findChild<SCgView*>();
    CHECK(view != 0, "canvas view must exist");
    if (!view)
        return 1;

    SCgScene *scene = qobject_cast<SCgScene*>(view->scene());
    CHECK(scene != 0, "canvas scene must exist");
    if (!scene)
        return 1;

    SCgPair *pair = 0;
    for (QGraphicsItem *item : scene->items())
        if (item->type() == SCgPair::Type)
            pair = static_cast<SCgPair*>(item);
    CHECK(pair != 0, "pair must exist");
    if (!pair)
        return 1;

    pair->createPointObjects();
    QTest::qWait(50);

    SCgIncidentPointGraphicsItem *endHandle = 0;
    for (QGraphicsItem *child : pair->childItems())
        if (child->type() == SCgIncidentPointGraphicsItem::Type)
        {
            SCgIncidentPointGraphicsItem *candidate =
                    static_cast<SCgIncidentPointGraphicsItem*>(child);
            if (candidate->pointIndex() == pair->points().size() - 1)
                endHandle = candidate;
        }

    CHECK(endHandle != 0, "end handle must exist");
    if (!endHandle)
        return 1;

    const QPoint from = view->mapFromScene(endHandle->scenePos());
    const QPoint to = view->mapFromScene(QPointF(760, 520));

    QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::NoModifier, from);
    QTest::mouseMove(view->viewport(), to, 40);
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::NoModifier, to);
    QTest::qWait(120);

    CHECK(pair->beginObject() != 0 && pair->endObject() != 0,
          "releasing an arrow over empty canvas must snap it back safely");
    CHECK(pair->scenePoints().size() >= 2, "pair geometry must stay valid");

    // Every undo-stack command must emit ContentChanged, not only the first
    // clean→dirty transition.  This is what live collaboration relies on.
    CountingObserver observer;
    window._setObserver(&observer);
    SCgScene *observerScene = window.findChild<SCgScene*>();
    if (observerScene)
    {
        observer.changed = 0;
        observerScene->createNodeCommand(QPointF(600, 200), 0);
        observerScene->createNodeCommand(QPointF(700, 200), 0);
        CHECK(observer.changed >= 2,
              "each edit must notify the collaboration observer");
    }
    window._setObserver(0);

    window.close();

    testTypePickerPreselectsCurrentType();
    testSelectedIdentifierUsesSelectedColor();
    testScsCoordinateHighlight();
    testScsArrowCoordinateHighlight();
    testContourNodeCanBeSelected();
    testRemoteCursorAnimation();
    testScsBlankLineDoesNotReapply();
    testGridAlignmentKeepsCanvasGrid();
    testImmediateScsSave();
    testScsProject();
    testScsEditPreservesDuplicateLayout();
    testScsOldGwfImport();
    testScsContourProject();
    testScsAnonymousEndpoint();

    // Visual regression helper: drag a node and capture the canvas when
    // KBE_UI_DRAG_SHOT is set (used to check for paint trails).
    if (qEnvironmentVariableIsSet("KBE_UI_DRAG_SHOT"))
    {
        SCgWindow dragWindow("drag-test");
        dragWindow.setAttribute(Qt::WA_DeleteOnClose, false);
        dragWindow.resize(900, 650);
        dragWindow.show();
        dragWindow.deserializeDocument(oneNodeState());
        QTest::qWait(150);

        SCgView *dragView = dragWindow.findChild<SCgView*>();
        SCgScene *dragScene = dragView ? qobject_cast<SCgScene*>(dragView->scene()) : 0;
        SCgNode *dragNode = 0;
        if (dragScene)
            for (QGraphicsItem *item : dragScene->items())
                if (item->type() == SCgNode::Type)
                    dragNode = static_cast<SCgNode*>(item);

        if (dragView && dragNode)
        {
            dragNode->setSelected(true);
            const QPoint from = dragView->mapFromScene(dragNode->scenePos());
            const QPoint delta(260, 120);
            QTest::mousePress(dragView->viewport(), Qt::LeftButton, Qt::NoModifier, from);
            for (int step = 1; step <= 12; ++step)
            {
                const QPoint to = from + delta * step / 12;
                QTest::mouseMove(dragView->viewport(), to, 18);
                QTest::qWait(18);
            }
            dragView->grab().save(qEnvironmentVariable("KBE_UI_DRAG_SHOT"));
            QTest::mouseRelease(dragView->viewport(), Qt::LeftButton, Qt::NoModifier,
                                from + delta);

            SCgTextItem *textItem = 0;
            for (QGraphicsItem *child : dragNode->childItems())
                if (child->type() == SCgNodeTextItem::Type)
                    textItem = static_cast<SCgTextItem*>(child);
            if (textItem)
            {
                const QPoint textFrom = dragView->mapFromScene(
                    textItem->sceneBoundingRect().center());
                const QPoint textDelta(160, -90);
                QTest::mousePress(dragView->viewport(), Qt::LeftButton,
                                  Qt::NoModifier, textFrom);
                for (int step = 1; step <= 10; ++step)
                    QTest::mouseMove(dragView->viewport(),
                                     textFrom + textDelta * step / 10, 20);
                QTest::mouseRelease(dragView->viewport(), Qt::LeftButton,
                                    Qt::NoModifier, textFrom + textDelta);
                QTest::qWait(120);
                dragView->grab().save(qEnvironmentVariable("KBE_UI_DRAG_SHOT") +
                                      QStringLiteral(".text.png"));
            }
        }
        dragWindow.close();
    }

    if (failures == 0)
    {
        std::printf("All UI tests passed.\n");
        return 0;
    }

    std::fprintf(stderr, "%d test(s) failed.\n", failures);
    return 1;
}
