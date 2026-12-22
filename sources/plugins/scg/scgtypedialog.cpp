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
#include <QLabel>
#include <QPushButton>
#include <QShortcut>
#include <QVBoxLayout>

#include <algorithm>


SCgTypeSelectionDialog::SCgTypeSelectionDialog(int objectType, QWidget* parent)
    : QDialog(parent)
    , mObjectType(objectType)
{
    setWindowTitle(tr("Select type"));
    setModal(true);

    buildUi();
    displayTypes();
    if (!mModes.isEmpty())
        setCurrentModeIndex(0);
    else
        rebuildTypeGrid();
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
            permLabel->setStyleSheet(QStringLiteral("color:#555; font-weight:600;"));
            modePanelLayout->addWidget(permLabel);

            QWidget *permRow = new QWidget(mModePanel);
            QHBoxLayout *permLayout = new QHBoxLayout(permRow);
            permLayout->setContentsMargins(0, 0, 0, 0);
            permLayout->setSpacing(4);
            for (int i = 0; i < 3 && i < mModes.size(); ++i)
                addModeButton(mModes[i], permRow, mModeGroup, i);
            modePanelLayout->addWidget(permRow);

            QLabel *tempLabel = new QLabel(tr("Temporary"), mModePanel);
            tempLabel->setStyleSheet(QStringLiteral("color:#555; font-weight:600; margin-top:2px;"));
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

    QWidget *unknownHost = new QWidget(this);
    QHBoxLayout *unknownLayout = new QHBoxLayout(unknownHost);
    unknownLayout->setContentsMargins(0, 4, 0, 0);
    unknownLayout->setSpacing(6);
    unknownLayout->addStretch(1);
    mainLayout->addWidget(unknownHost);
    // unknown button will be added in displayTypes() if present
    unknownHost->setObjectName(QStringLiteral("unknownHost"));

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
    mPreviewAlias->setStyleSheet(QStringLiteral("color:#333;"));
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
    btn->setStyleSheet(QStringLiteral(
        "QPushButton { text-align: left; padding: 4px 8px; }"
        "QPushButton:checked { border: 1px solid #4a90d9; background: #eaf2ff; }"));

    // Use a representative original icon for the mode (general node / orient pair / contour).
    SCgAlphabet &alphabet = SCgAlphabet::getInstance();
    SCgAlphabet::SCgObjectTypesMap sample;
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
        std::sort(mUnknownTypes.begin(), mUnknownTypes.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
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
        std::sort(mUnknownTypes.begin(), mUnknownTypes.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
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

    // Build unknown buttons (pairs/nodes may expose an "unknown" entry).
    if (mUnknownHost && mUnknownLayout)
    {
        while (mUnknownLayout->count() > 1)
        {
            QLayoutItem *item = mUnknownLayout->takeAt(0);
            if (!item) break;
            if (QWidget *w = item->widget()) w->deleteLater();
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
            label->setStyleSheet(QStringLiteral("color:#555;"));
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
                button->setIconSize(QSize(72, 24));
                button->setToolTip(key.isEmpty() ? entry.first : QStringLiteral("%1  (%2)").arg(key, entry.first));
                button->setMinimumHeight(30);
                button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
                connect(button, SIGNAL(clicked(bool)), this, SLOT(onChooseType()));
                mUnknownLayout->insertWidget(pos++, button, 1);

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
    for (const auto &entry : list)
    {
        addTypeButton(entry.second, entry.first, displayNameForAlias(entry.first),
                      hotkey++, mGridLayout, row, col);
        ++col;
        if (col >= columns)
        {
            col = 0;
            ++row;
        }
    }

    updatePreview();
}

void SCgTypeSelectionDialog::addTypeButton(const QIcon& icon, const QString& alias,
                                           const QString &label,
                                           int hotkey, QGridLayout *layout, int row, int col)
{
    QPushButton *button = new QPushButton(icon, QStringLiteral("%1  %2").arg(QString::number(hotkey), label), mGridHost);
    button->setProperty("typeAlias", alias);
    button->setIconSize(mObjectType == SCgContour::Type ? QSize(90, 24) : QSize(72, 24));
    button->setToolTip(QStringLiteral("%1  (%2)").arg(QString::number(hotkey), alias));
    button->setMinimumHeight(38);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    button->setStyleSheet(QStringLiteral(
        "QPushButton { text-align: left; padding: 6px 8px; }"
        "QPushButton:focus { border: 1px solid #4a90d9; background: #eef5ff; }"));
    connect(button, SIGNAL(clicked(bool)), this, SLOT(onChooseType()));
    layout->addWidget(button, row, col);

    QShortcut *shortcut = new QShortcut(QKeySequence(QString::number(hotkey)), this);
    shortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(shortcut, &QShortcut::activated, button, &QPushButton::click);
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
            const QString perm = parts.value(3);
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

    // Show a neutral hint; actual chosen type is set on click.
    const QString modeName = mCurrentModeId.isEmpty() ? QString() : mCurrentModeId;
    mPreviewAlias->setText(modeName.isEmpty()
                           ? tr("Select a type")
                           : tr("Mode: %1 — click a type or press 1..8").arg(modeName));

    // Preview icon: use mode representative.
    if (!mCurrentModeId.isEmpty() && mModeGroup)
    {
        const QAbstractButton *btn = mModeGroup->checkedButton();
        if (btn && !btn->icon().isNull())
            mPreviewIcon->setPixmap(btn->icon().pixmap(72, 24));
    }
}

QString SCgTypeSelectionDialog::getChosenType() const
{
    return mChosenType;
}
