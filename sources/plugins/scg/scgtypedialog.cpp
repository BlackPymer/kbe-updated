/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "scgtypedialog.h"
#include "scgnode.h"
#include "scgpair.h"
#include "scgcontour.h"
#include "scgalphabet.h"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QDialogButtonBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QPalette>
#include <QPushButton>
#include <QShortcut>
#include <QVBoxLayout>

#include <algorithm>

SCgTypeSelectionDialog::SCgTypeSelectionDialog(int objectType,
                                               const QString &currentType,
                                               QWidget* parent)
    : QDialog(parent)
    , mObjectType(objectType)
{
    setWindowTitle(tr("Select type"));
    setModal(true);

    buildUi();
    displayTypes();

    const QString normalized = normalizeCurrentAlias(currentType);
    if (!normalized.isEmpty())
        mSelectedAlias = normalized;

    int modeIndex = modeIndexForAlias(mSelectedAlias);
    if (modeIndex < 0)
        modeIndex = 0;

    if (!mModes.isEmpty())
        setCurrentModeIndex(modeIndex);
    else
        rebuildTypeGrid();

    // If the current type belongs to the "other/unknown" group, focus it.
    if (!mSelectedAlias.isEmpty())
    {
        for (QPushButton *button : mUnknownButtons)
        {
            if (button->property("typeAlias").toString() == mSelectedAlias)
            {
                button->setFocus(Qt::OtherFocusReason);
                break;
            }
        }
    }
}

void SCgTypeSelectionDialog::buildUi()
{
    QVBoxLayout *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(10, 10, 10, 10);
    mainLayout->setSpacing(8);

    if (mObjectType == SCgNode::Type)
    {
        mModes = {
            { QStringLiteral("const/perm"), tr("Constants"), QStringLiteral("C"), false },
            { QStringLiteral("var/perm"),   tr("Variables"), QStringLiteral("V"), false },
            { QStringLiteral("meta/perm"),  tr("Meta"),      QStringLiteral("M"), false },
            { QStringLiteral("const/temp"), tr("Constants"), QStringLiteral("Q"), true  },
            { QStringLiteral("var/temp"),   tr("Variables"), QStringLiteral("W"), true  },
            { QStringLiteral("meta/temp"),  tr("Meta"),      QStringLiteral("N"), true  }
        };
    }
    else if (mObjectType == SCgPair::Type)
    {
        mModes = {
            { QStringLiteral("const"), tr("Constants"), QStringLiteral("C"), false },
            { QStringLiteral("var"),   tr("Variables"), QStringLiteral("V"), false },
            { QStringLiteral("meta"),  tr("Meta"),      QStringLiteral("M"), false }
        };
    }
    else if (mObjectType == SCgContour::Type)
    {
        mModes = {
            { QStringLiteral("const"), tr("Constants"), QStringLiteral("C"), false },
            { QStringLiteral("var"),   tr("Variables"), QStringLiteral("V"), false }
        };
    }

    if (!mModes.isEmpty())
    {
        mModePanel = new QWidget(this);
        QVBoxLayout *modePanelLayout = new QVBoxLayout(mModePanel);
        modePanelLayout->setContentsMargins(0, 0, 0, 0);
        modePanelLayout->setSpacing(6);

        mModeGroup = new QButtonGroup(this);
        mModeGroup->setExclusive(true);

        if (mObjectType == SCgNode::Type)
        {
            QLabel *permLabel = new QLabel(tr("Permanent"), mModePanel);
            permLabel->setStyleSheet(QStringLiteral("font-weight:600;"));
            modePanelLayout->addWidget(permLabel);

            QWidget *permRow = new QWidget(mModePanel);
            QHBoxLayout *permLayout = new QHBoxLayout(permRow);
            permLayout->setContentsMargins(0, 0, 0, 0);
            permLayout->setSpacing(4);
            for (int i = 0; i < 3 && i < mModes.size(); ++i)
                addModeButton(mModes[i], permRow, mModeGroup, i);
            modePanelLayout->addWidget(permRow);

            QLabel *tempLabel = new QLabel(tr("Temporary"), mModePanel);
            tempLabel->setStyleSheet(QStringLiteral("font-weight:600; margin-top:2px;"));
            modePanelLayout->addWidget(tempLabel);

            QWidget *tempRow = new QWidget(mModePanel);
            QHBoxLayout *tempLayout = new QHBoxLayout(tempRow);
            tempLayout->setContentsMargins(0, 0, 0, 0);
            tempLayout->setSpacing(4);
            for (int i = 3; i < mModes.size(); ++i)
                addModeButton(mModes[i], tempRow, mModeGroup, i);
            modePanelLayout->addWidget(tempRow);
        }
        else
        {
            QWidget *row = new QWidget(mModePanel);
            QHBoxLayout *rowLayout = new QHBoxLayout(row);
            rowLayout->setContentsMargins(0, 0, 0, 0);
            rowLayout->setSpacing(4);
            for (int i = 0; i < mModes.size(); ++i)
                addModeButton(mModes[i], row, mModeGroup, i);
            modePanelLayout->addWidget(row);
        }

        mainLayout->addWidget(mModePanel);
    }

    QFrame *line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);
    mainLayout->addWidget(line);

    mGridHost = new QWidget(this);
    mGridHost->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    mGridLayout = new QGridLayout(mGridHost);
    mGridLayout->setContentsMargins(0, 0, 0, 0);
    mGridLayout->setHorizontalSpacing(6);
    mGridLayout->setVerticalSpacing(6);
    mainLayout->addWidget(mGridHost);

    mUnknownHost = new QWidget(this);
    mUnknownLayout = new QHBoxLayout(mUnknownHost);
    mUnknownLayout->setContentsMargins(0, 4, 0, 0);
    mUnknownLayout->setSpacing(6);
    mUnknownLayout->addStretch(1);
    mainLayout->addWidget(mUnknownHost);

    QFrame *line2 = new QFrame(this);
    line2->setFrameShape(QFrame::HLine);
    line2->setFrameShadow(QFrame::Sunken);
    mainLayout->addWidget(line2);

    QWidget *previewRow = new QWidget(this);
    QHBoxLayout *previewLayout = new QHBoxLayout(previewRow);
    previewLayout->setContentsMargins(0, 0, 0, 0);
    previewLayout->setSpacing(8);
    mPreviewIcon = new QLabel(previewRow);
    mPreviewIcon->setFixedSize(72, 24);
    mPreviewIcon->setAlignment(Qt::AlignCenter);
    previewLayout->addWidget(mPreviewIcon);
    mPreviewAlias = new QLabel(previewRow);
    mPreviewAlias->setTextInteractionFlags(Qt::TextSelectableByMouse);
    previewLayout->addWidget(mPreviewAlias, 1);

    QDialogButtonBox *box = new QDialogButtonBox(QDialogButtonBox::Cancel, previewRow);
    connect(box, SIGNAL(rejected()), this, SLOT(reject()));
    previewLayout->addWidget(box);
    mainLayout->addWidget(previewRow);

    setLayout(mainLayout);
}

void SCgTypeSelectionDialog::addModeButton(const ModeDef &mode, QWidget *parent,
                                           QButtonGroup *group, int index)
{
    QPushButton *btn = new QPushButton(QStringLiteral("%1 (%2)").arg(mode.title, mode.key), parent);
    btn->setCheckable(true);
    btn->setMinimumHeight(30);
    btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    btn->setToolTip(mode.key);
    btn->setFocusPolicy(Qt::StrongFocus);
    // Checked/focused buttons use a light accent background; force dark text
    // explicitly so it stays readable in both light and dark application themes.
    btn->setStyleSheet(QStringLiteral(
        "QPushButton { text-align: left; padding: 4px 8px; }"
        "QPushButton:checked { border: 1px solid #4a90d9; background: #eaf2ff; color: #111827; }"
        "QPushButton:checked:hover { border-color: #4a90d9; background: #dbe9ff; color: #111827; }"
        "QPushButton:focus { border: 1px solid #4a90d9; }"));

    // Use a representative original icon for the mode (general node / orient pair / contour).
    SCgAlphabet &alphabet = SCgAlphabet::getInstance();
    if (mObjectType == SCgNode::Type)
    {
        const QStringList parts = mode.id.split(QLatin1Char('/'));
        if (parts.size() == 2)
        {
            const SCgAlphabet::SCgConstType c = alphabet.aliasToConstCode(parts.at(0));
            const SCgAlphabet::SCgPermType p = alphabet.aliasToPermanencyCode(parts.at(1));
            SCgAlphabet::SCgObjectTypesMap types;
            alphabet.getNodeTypes(c, p, types);
            const QString key = QStringLiteral("node/%1/%2/general").arg(parts.at(0), parts.at(1));
            if (types.contains(key))
                btn->setIcon(types.value(key));
        }
    }
    else if (mObjectType == SCgPair::Type)
    {
        SCgAlphabet::SCgObjectTypesMap types;
        alphabet.getPairTypes(alphabet.aliasToConstCode(mode.id), types);
        const QString key = QStringLiteral("pair/%1/-/perm/orient").arg(mode.id);
        if (types.contains(key))
            btn->setIcon(types.value(key));
        else if (!types.isEmpty())
            btn->setIcon(types.begin().value());
    }
    else if (mObjectType == SCgContour::Type)
    {
        SCgAlphabet::SCgObjectTypesMap types;
        alphabet.getContourTypes(alphabet.aliasToConstCode(mode.id), types);
        const QString key = QStringLiteral("contour/%1/perm").arg(mode.id);
        if (types.contains(key))
            btn->setIcon(types.value(key));
    }

    btn->setIcon(themedIcon(btn->icon(), QSize(48, 20)));
    btn->setIconSize(QSize(48, 20));

    QHBoxLayout *layout = qobject_cast<QHBoxLayout*>(parent->layout());
    if (layout)
        layout->addWidget(btn);

    group->addButton(btn, index);
    connect(btn, &QPushButton::clicked, this, [this, index]() { setCurrentModeIndex(index); });

    QShortcut *shortcut = new QShortcut(QKeySequence(mode.key), this);
    shortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(shortcut, &QShortcut::activated, this, [this, index, btn]() {
        setCurrentModeIndex(index);
        btn->setFocus(Qt::ShortcutFocusReason);
    });
}

void SCgTypeSelectionDialog::onChooseType()
{
    QPushButton* typeButton = qobject_cast<QPushButton*>(sender());
    if (!typeButton)
        return;

    mChosenType = typeButton->property("typeAlias").toString();
    if (mChosenType.isEmpty())
        mChosenType = typeButton->property("alias").toString();
    if (!mChosenType.isEmpty())
        accept();
}

void SCgTypeSelectionDialog::displayTypes()
{
    SCgAlphabet& alphabet = SCgAlphabet::getInstance();
    mTypesByMode.clear();
    mUnknownTypes.clear();
    mUnknownButtons.clear();

    if (mObjectType == SCgNode::Type)
    {
        for (const ModeDef &mode : mModes)
        {
            const QStringList parts = mode.id.split(QLatin1Char('/'));
            if (parts.size() != 2)
                continue;
            SCgAlphabet::SCgObjectTypesMap types;
            alphabet.getNodeTypes(alphabet.aliasToConstCode(parts.at(0)),
                                  alphabet.aliasToPermanencyCode(parts.at(1)),
                                  types);
            QList<QPair<QString, QIcon> > list;
            for (auto it = types.cbegin(); it != types.cend(); ++it)
                list.append(qMakePair(it.key(), it.value()));
            std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) {
                return a.first < b.first;
            });
            mTypesByMode.insert(mode.id, list);
        }

        SCgAlphabet::SCgObjectTypesMap unknown;
        alphabet.getNodeTypes(SCgAlphabet::ConstUnknown, unknown);
        for (auto it = unknown.cbegin(); it != unknown.cend(); ++it)
            mUnknownTypes.append(qMakePair(it.key(), it.value()));
        std::sort(mUnknownTypes.begin(), mUnknownTypes.end(), [](const auto &a, const auto &b) {
            return a.first < b.first;
        });
    }
    else if (mObjectType == SCgPair::Type)
    {
        for (const ModeDef &mode : mModes)
        {
            SCgAlphabet::SCgObjectTypesMap types;
            alphabet.getPairTypes(alphabet.aliasToConstCode(mode.id), types);
            QList<QPair<QString, QIcon> > list;
            for (auto it = types.cbegin(); it != types.cend(); ++it)
                list.append(qMakePair(it.key(), it.value()));
            std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) {
                return a.first < b.first;
            });
            mTypesByMode.insert(mode.id, list);
        }

        SCgAlphabet::SCgObjectTypesMap unknown;
        alphabet.getPairTypes(SCgAlphabet::ConstUnknown, unknown);
        for (auto it = unknown.cbegin(); it != unknown.cend(); ++it)
            mUnknownTypes.append(qMakePair(it.key(), it.value()));
        std::sort(mUnknownTypes.begin(), mUnknownTypes.end(), [](const auto &a, const auto &b) {
            return a.first < b.first;
        });
    }
    else if (mObjectType == SCgContour::Type)
    {
        for (const ModeDef &mode : mModes)
        {
            SCgAlphabet::SCgObjectTypesMap types;
            alphabet.getContourTypes(alphabet.aliasToConstCode(mode.id), types);
            QList<QPair<QString, QIcon> > list;
            for (auto it = types.cbegin(); it != types.cend(); ++it)
                list.append(qMakePair(it.key(), it.value()));
            std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) {
                return a.first < b.first;
            });
            mTypesByMode.insert(mode.id, list);
        }
    }

    // Build unknown/other type buttons (for example node/-/-/not_define).
    if (mUnknownHost && mUnknownLayout)
    {
        while (mUnknownLayout->count() > 1)
        {
            QLayoutItem *item = mUnknownLayout->takeAt(0);
            if (!item)
                break;
            if (QWidget *w = item->widget())
                w->deleteLater();
            delete item;
        }

        if (mUnknownTypes.isEmpty())
        {
            mUnknownHost->hide();
        }
        else
        {
            mUnknownHost->show();
            QLabel *label = new QLabel(tr("Other:"), mUnknownHost);
            label->setStyleSheet(QStringLiteral("font-weight:600; margin-right:2px;"));
            mUnknownLayout->insertWidget(0, label);

            int pos = 1;
            int keyIndex = 0;
            const QStringList keys = { QStringLiteral("X"), QStringLiteral("Z") };
            for (const auto &entry : mUnknownTypes)
            {
                const QString key = keys.value(keyIndex, QString());
                QString text = displayNameForAlias(entry.first);
                if (!key.isEmpty())
                    text = key + QStringLiteral("  ") + text;
                QPushButton *button = new QPushButton(entry.second, text, mUnknownHost);
                button->setProperty("typeAlias", entry.first);
                button->setCheckable(true);
                button->setChecked(entry.first == mSelectedAlias);
                button->setIcon(themedIcon(entry.second, typeIconSize()));
                button->setIconSize(typeIconSize());
                button->setToolTip(key.isEmpty() ? entry.first
                                                 : QStringLiteral("%1  (%2)").arg(key, entry.first));
                button->setMinimumHeight(32);
                button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
                button->setStyleSheet(QStringLiteral(
                    "QPushButton { text-align: left; padding: 5px 8px; min-width: 132px; }"
                    "QPushButton:checked { border: 1px solid #4a90d9;"
                    " background: #eaf2ff; color: #111827; }"
                    "QPushButton:checked:hover { border-color: #4a90d9;"
                    " background: #dbe9ff; color: #111827; }"
                    "QPushButton:focus { border: 1px solid #4a90d9; }"));
                connect(button, SIGNAL(clicked(bool)), this, SLOT(onChooseType()));
                mUnknownLayout->insertWidget(pos++, button, 1);
                mUnknownButtons.append(button);

                if (!key.isEmpty())
                {
                    QShortcut *shortcut = new QShortcut(QKeySequence(key), this);
                    shortcut->setContext(Qt::WidgetWithChildrenShortcut);
                    connect(shortcut, &QShortcut::activated, button, &QPushButton::click);
                }
                ++keyIndex;
            }
        }
    }
}

void SCgTypeSelectionDialog::rebuildTypeGrid()
{
    if (!mGridLayout)
        return;

    for (QShortcut *sc : mTypeShortcuts)
        delete sc;
    mTypeShortcuts.clear();

    while (QLayoutItem *item = mGridLayout->takeAt(0))
    {
        if (QWidget *w = item->widget())
            w->deleteLater();
        delete item;
    }

    const QList<QPair<QString, QIcon> > list = mTypesByMode.value(mCurrentModeId);
    const int columns = 4;
    int row = 0;
    int col = 0;
    int hotkey = 1;
    QPushButton *selectedButton = nullptr;
    for (const auto &entry : list)
    {
        const bool selected = !mSelectedAlias.isEmpty() && entry.first == mSelectedAlias;
        QPushButton *button = addTypeButton(entry.second, entry.first,
                                            displayNameForAlias(entry.first),
                                            hotkey++, mGridLayout, row, col, selected);
        if (selected)
            selectedButton = button;
        ++col;
        if (col >= columns)
        {
            col = 0;
            ++row;
        }
    }

    if (selectedButton)
        selectedButton->setFocus(Qt::OtherFocusReason);

    updatePreview();
}

QPushButton *SCgTypeSelectionDialog::addTypeButton(const QIcon& icon, const QString& alias,
                                                   const QString &label,
                                                   int hotkey, QGridLayout *layout,
                                                   int row, int col, bool selected)
{
    const QSize iconSize = typeIconSize();
    QPushButton *button = new QPushButton(themedIcon(icon, iconSize),
                                          QStringLiteral("%1  %2").arg(QString::number(hotkey), label),
                                          mGridHost);
    button->setProperty("typeAlias", alias);
    button->setCheckable(true);
    button->setChecked(selected);
    button->setIconSize(iconSize);
    button->setToolTip(QStringLiteral("%1  (%2)").arg(QString::number(hotkey), alias));
    button->setMinimumHeight(38);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    button->setStyleSheet(QStringLiteral(
        "QPushButton { text-align: left; padding: 6px 8px; min-width: 132px; }"
        "QPushButton:checked { border: 1px solid #4a90d9;"
        " background: #eef5ff; color: #111827; }"
        "QPushButton:checked:hover { border-color: #4a90d9;"
        " background: #e1ecff; color: #111827; }"
        "QPushButton:focus { border: 1px solid #4a90d9; }"));
    connect(button, SIGNAL(clicked(bool)), this, SLOT(onChooseType()));
    layout->addWidget(button, row, col);

    QShortcut *shortcut = new QShortcut(QKeySequence(QString::number(hotkey)), this);
    shortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(shortcut, &QShortcut::activated, button, &QPushButton::click);
    mTypeShortcuts.append(shortcut);
    return button;
}

QString SCgTypeSelectionDialog::displayNameForAlias(const QString &alias) const
{
    const QStringList parts = alias.split(QLatin1Char('/'));
    if (parts.isEmpty())
        return alias;

    // node/const/perm/general
    if (parts.value(0) == QLatin1String("node"))
    {
        const QString s = parts.value(3);
        if (s == QLatin1String("general")) return tr("General");
        if (s == QLatin1String("group")) return tr("Class");
        if (s == QLatin1String("super_group")) return tr("Superclass");
        if (s == QLatin1String("relation")) return tr("Relation");
        if (s == QLatin1String("role")) return tr("Role relation");
        if (s == QLatin1String("struct")) return tr("Struct");
        if (s == QLatin1String("tuple")) return tr("Tuple");
        if (s == QLatin1String("terminal")) return tr("Terminal");
        if (s == QLatin1String("not_define")) return tr("Not defined");
    }

    // pair/-/-/-/orient  pair/const/-/perm/noorien  pair/const/pos/perm/orient/membership
    if (parts.value(0) == QLatin1String("pair"))
    {
        const QString orient = parts.value(4);
        const QString perm = parts.value(3);
        if (orient == QLatin1String("noorient") || orient == QLatin1String("noorien"))
        {
            if (perm == QLatin1String("temp")) return tr("Common, undirected (temp)");
            return tr("Common, undirected");
        }
        if (orient == QLatin1String("orient"))
        {
            if (perm == QLatin1String("temp")) return tr("Common, directed (temp)");
            return tr("Common, directed");
        }

        if (parts.size() == 6 && parts.value(5) == QLatin1String("membership"))
        {
            const QString pos = parts.value(2);
            QString name;
            if (pos == QLatin1String("pos")) name = tr("Membership, positive");
            else if (pos == QLatin1String("neg")) name = tr("Membership, negative");
            else if (pos == QLatin1String("fuz")) name = tr("Membership, fuzzy");
            else name = tr("Membership");
            if (perm == QLatin1String("temp"))
                name += tr(" (temp)");
            return name;
        }
    }

    if (parts.value(0) == QLatin1String("contour"))
    {
        const QString perm = parts.value(2);
        if (perm == QLatin1String("temp")) return tr("Contour (temp)");
        return tr("Contour");
    }

    return alias;
}

QString SCgTypeSelectionDialog::canonicalNodeAlias(const QString &alias) const
{
    const QStringList parts = alias.split(QLatin1Char('/'));
    if (parts.size() < 3 || parts.value(0) != QLatin1String("node"))
        return QString();

    if (parts.value(1) == QLatin1String("-") ||
        parts.contains(QStringLiteral("not_define")))
        return QStringLiteral("node/-/-/not_define");

    const QString constPart = parts.value(1);
    QString permPart;
    QString structPart;
    if (parts.size() >= 4 &&
        (parts.value(2) == QLatin1String("perm") ||
         parts.value(2) == QLatin1String("temp") ||
         parts.value(2) == QLatin1String("any")))
    {
        permPart = parts.value(2) == QLatin1String("temp") ? QStringLiteral("temp")
                                                           : QStringLiteral("perm");
        structPart = parts.value(3);
    }
    else
    {
        permPart = QStringLiteral("perm");
        structPart = parts.value(2);
    }

    if (structPart == QLatin1String("abstract"))
        structPart = QStringLiteral("general");
    else if (structPart == QLatin1String("material"))
        structPart = QStringLiteral("terminal");

    return QStringLiteral("node/%1/%2/%3").arg(constPart, permPart, structPart);
}

bool SCgTypeSelectionDialog::hasAlias(const QString &alias) const
{
    if (alias.isEmpty())
        return false;
    for (auto it = mTypesByMode.constBegin(); it != mTypesByMode.constEnd(); ++it)
    {
        for (const auto &entry : it.value())
        {
            if (entry.first == alias)
                return true;
        }
    }
    for (const auto &entry : mUnknownTypes)
    {
        if (entry.first == alias)
            return true;
    }
    return false;
}

bool SCgTypeSelectionDialog::isDarkTheme() const
{
    return palette().color(QPalette::Window).lightness() < 128;
}

QPixmap SCgTypeSelectionDialog::invertPixmap(const QPixmap &source) const
{
    if (source.isNull())
        return source;

    QImage image = source.toImage().convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < image.height(); ++y)
    {
        QRgb *line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x)
        {
            const QRgb pixel = line[x];
            line[x] = qRgba(255 - qRed(pixel), 255 - qGreen(pixel),
                            255 - qBlue(pixel), qAlpha(pixel));
        }
    }
    return QPixmap::fromImage(image);
}

QIcon SCgTypeSelectionDialog::themedIcon(const QIcon &source, const QSize &size) const
{
    if (source.isNull() || !isDarkTheme())
        return source;

    // Unchecked buttons in the dark theme have a dark background: invert the
    // original black-on-white glyph so its strokes become light.  Checked
    // buttons use the light accent background and keep the original glyph.
    const QPixmap offPixmap = invertPixmap(source.pixmap(size));
    const QPixmap onPixmap = source.pixmap(size);

    QIcon result;
    for (int mode = QIcon::Normal; mode <= QIcon::Selected; ++mode)
    {
        for (int state = QIcon::On; state <= QIcon::Off; ++state)
        {
            result.addPixmap(state == QIcon::On ? onPixmap : offPixmap,
                             static_cast<QIcon::Mode>(mode),
                             static_cast<QIcon::State>(state));
        }
    }
    return result;
}

QSize SCgTypeSelectionDialog::typeIconSize() const
{
    if (mObjectType == SCgNode::Type)
        return QSize(24, 24);
    return QSize(72, 24);
}

bool SCgTypeSelectionDialog::aliasInCurrentMode(const QString &alias) const
{
    if (alias.isEmpty())
        return false;
    const auto &list = mTypesByMode[mCurrentModeId];
    for (const auto &entry : list)
    {
        if (entry.first == alias)
            return true;
    }
    return false;
}

bool SCgTypeSelectionDialog::aliasIsUnknown(const QString &alias) const
{
    for (const auto &entry : mUnknownTypes)
    {
        if (entry.first == alias)
            return true;
    }
    return false;
}

QString SCgTypeSelectionDialog::normalizeCurrentAlias(const QString &alias) const
{
    if (alias.isEmpty())
        return QString();

    if (hasAlias(alias))
        return alias;

    if (mObjectType == SCgNode::Type)
    {
        const QString candidate = canonicalNodeAlias(alias);
        if (!candidate.isEmpty() && hasAlias(candidate))
            return candidate;
    }
    else if (mObjectType == SCgPair::Type)
    {
        QString candidate = alias;
        candidate.replace(QStringLiteral("/noorient"), QStringLiteral("/noorien"));
        if (hasAlias(candidate))
            return candidate;
    }

    return alias;
}

QIcon SCgTypeSelectionDialog::iconForAlias(const QString &alias) const
{
    for (auto it = mTypesByMode.constBegin(); it != mTypesByMode.constEnd(); ++it)
    {
        for (const auto &entry : it.value())
        {
            if (entry.first == alias)
                return entry.second;
        }
    }
    for (const auto &entry : mUnknownTypes)
    {
        if (entry.first == alias)
            return entry.second;
    }
    return QIcon();
}

int SCgTypeSelectionDialog::modeIndexForAlias(const QString &alias) const
{
    if (alias.isEmpty())
        return -1;

    const QStringList parts = alias.split(QLatin1Char('/'));
    if (parts.isEmpty())
        return -1;

    QString modeId;
    if (mObjectType == SCgNode::Type && parts.value(0) == QLatin1String("node"))
    {
        const QString perm = parts.value(2) == QLatin1String("temp") ? QStringLiteral("temp")
                                                                    : QStringLiteral("perm");
        modeId = QStringLiteral("%1/%2").arg(parts.value(1), perm);
    }
    else if (mObjectType == SCgPair::Type && parts.value(0) == QLatin1String("pair"))
    {
        modeId = parts.value(1);
    }
    else if (mObjectType == SCgContour::Type && parts.value(0) == QLatin1String("contour"))
    {
        modeId = parts.value(1);
    }

    for (int i = 0; i < mModes.size(); ++i)
    {
        if (mModes.at(i).id == modeId)
            return i;
    }
    return -1;
}

void SCgTypeSelectionDialog::setCurrentModeIndex(int index)
{
    if (index < 0 || index >= mModes.size())
        return;

    mCurrentModeId = mModes.at(index).id;
    if (mModeGroup)
    {
        QAbstractButton *btn = mModeGroup->button(index);
        if (btn && !btn->isChecked())
            btn->setChecked(true);
    }
    rebuildTypeGrid();
}

void SCgTypeSelectionDialog::updatePreview()
{
    if (!mPreviewAlias || !mPreviewIcon)
        return;

    const bool showSelected = !mSelectedAlias.isEmpty() &&
            (aliasInCurrentMode(mSelectedAlias) || aliasIsUnknown(mSelectedAlias));
    if (showSelected)
    {
        const QIcon icon = iconForAlias(mSelectedAlias);
        if (!icon.isNull())
        {
            QPixmap pixmap = icon.pixmap(typeIconSize());
            if (isDarkTheme())
                pixmap = invertPixmap(pixmap);
            mPreviewIcon->setPixmap(pixmap);
        }
        else
        {
            mPreviewIcon->clear();
        }
        mPreviewAlias->setText(tr("Selected: %1").arg(mSelectedAlias));
        return;
    }

    mPreviewIcon->clear();
    mPreviewAlias->setText(tr("Mode: %1 — click a type or press 1..8").arg(mCurrentModeId));
}

QString SCgTypeSelectionDialog::getChosenType() const
{
    return mChosenType;
}
