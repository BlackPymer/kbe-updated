/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#pragma once

#include <QColor>
#include <QDialog>
#include <QIcon>
#include <QMap>
#include <QPair>
#include <QPixmap>

class QButtonGroup;
class QGridLayout;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QShortcut;
class QWidget;

/*! \brief Dialog for selecting type of SCg-object
 *
 *  This dialog shows user all available combinations of properties (constancy, permanency, etc.)
 *  and allows to choose one by clicking on one of buttons.
 */
class SCgTypeSelectionDialog : public QDialog
{
    Q_OBJECT
public:
    /*!
     * \param objectType @see SCgObject::type()
     * \param currentType current object type alias; when available it is
     *        preselected in the dialog.
     * \warning Object type should be valid (SCgNode::Type, SCgPair::Type or
     *          SCgContour::Type), otherwise no available types will be displayed.
    */
    SCgTypeSelectionDialog(int objectType, const QString &currentType = QString(),
                           QWidget* parent = 0);

    //! \return SCg-object type; @see SCgAlphabet::initialize().
    QString getChosenType() const;

public slots:
    void onChooseType();

private:
    struct ModeDef {
        QString id;
        QString title;
        QString key;
        bool temporary;
    };

    void buildUi();
    void displayTypes();
    void rebuildTypeGrid();
    void addModeButton(const ModeDef &mode, QWidget *parent, QButtonGroup *group, int index);
    QPushButton *addTypeButton(const QIcon& icon, const QString& alias, const QString &label,
                               int hotkey, QGridLayout *layout, int row, int col,
                               bool selected);
    QString displayNameForAlias(const QString &alias) const;
    QString normalizeCurrentAlias(const QString &alias) const;
    QString canonicalNodeAlias(const QString &alias) const;
    bool hasAlias(const QString &alias) const;
    bool isDarkTheme() const;
    QPixmap invertPixmap(const QPixmap &source) const;
    QIcon themedIcon(const QIcon &source, const QSize &size) const;
    QSize typeIconSize() const;
    bool aliasInCurrentMode(const QString &alias) const;
    bool aliasIsUnknown(const QString &alias) const;
    QIcon iconForAlias(const QString &alias) const;
    int modeIndexForAlias(const QString &alias) const;
    void setCurrentModeIndex(int index);
    void updatePreview();

    const int mObjectType;
    QString mChosenType;
    QString mCurrentModeId;
    QString mSelectedAlias;
    QList<ModeDef> mModes;
    QMap<QString, QList<QPair<QString, QIcon> > > mTypesByMode;
    QList<QPair<QString, QIcon> > mUnknownTypes;
    QList<QShortcut*> mTypeShortcuts;

    QWidget *mModePanel = nullptr;
    QWidget *mGridHost = nullptr;
    QGridLayout *mGridLayout = nullptr;
    QWidget *mUnknownHost = nullptr;
    QHBoxLayout *mUnknownLayout = nullptr;
    QList<QPushButton*> mUnknownButtons;
    QLabel *mPreviewIcon = nullptr;
    QLabel *mPreviewAlias = nullptr;
    QButtonGroup *mModeGroup = nullptr;
};
