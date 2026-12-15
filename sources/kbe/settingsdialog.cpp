/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "settingsdialog.h"
#include "apptheme.h"
#include "config.h"
#include "pluginmanager.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QSettings>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

SettingsDialog::SettingsDialog(QWidget * parent)
    : QDialog(parent)
    , mGeneralTab(0)
{
    setWindowTitle(tr("Settings"));

    mTabWidget = new QTabWidget();
    mTabWidget->setMinimumWidth(800);
    mTabWidget->setMinimumHeight(450);

    mButtonBox = new QDialogButtonBox(QDialogButtonBox::Ok);
    connect(mButtonBox, SIGNAL(accepted()), this, SLOT(accept()));
    connect(mButtonBox, SIGNAL(rejected()), this, SLOT(reject()));

    QVBoxLayout * mainLayout = new QVBoxLayout();
    mainLayout->addWidget(mTabWidget);
    mainLayout->addWidget(mButtonBox);

    setLayout(mainLayout);
}

SettingsDialog::~SettingsDialog()
{

}

void SettingsDialog::createGeneralTab()
{
    mGeneralTab = new QWidget(this);
    QVBoxLayout *layout = new QVBoxLayout(mGeneralTab);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(12);

    QGroupBox *appearance = new QGroupBox(tr("Appearance"), mGeneralTab);
    QFormLayout *form = new QFormLayout(appearance);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    QComboBox *theme = new QComboBox(appearance);
    theme->addItem(tr("Light"), int(AppTheme::Light));
    theme->addItem(tr("Dark"), int(AppTheme::Dark));
    theme->setCurrentIndex(theme->findData(int(AppTheme::currentTheme())));
    form->addRow(tr("Color theme"), theme);

    QCheckBox *grid = new QCheckBox(tr("Show canvas grid"), appearance);
    QSettings settings;
    grid->setChecked(settings.value(Config::settingsGridVisible, true).toBool());
    form->addRow(QString(), grid);

    QCheckBox *updates = new QCheckBox(tr("Notify me about new versions"), appearance);
    updates->setChecked(!settings.value("/kbe/Updates/DontNotify", false).toBool());
    form->addRow(QString(), updates);

    layout->addWidget(appearance);

    QGroupBox *identity = new QGroupBox(tr("Live sessions"), mGeneralTab);
    QFormLayout *identityForm = new QFormLayout(identity);
    identityForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    QLineEdit *name = new QLineEdit(identity);
    name->setText(settings.value(Config::settingsUserName).toString());
    name->setPlaceholderText(tr("Your display name"));
    identityForm->addRow(tr("Display name"), name);

    QSpinBox *port = new QSpinBox(identity);
    port->setRange(0, 65535);
    port->setSpecialValueText(tr("Automatic"));
    port->setValue(settings.value("/kbe/Collaboration/Port", 47654).toInt());
    identityForm->addRow(tr("Preferred TCP port"), port);
    connect(port, QOverload<int>::of(&QSpinBox::valueChanged), this, [](int value) {
        QSettings s;
        s.setValue("/kbe/Collaboration/Port", value);
    });

    QLabel *note = new QLabel(
        tr("Sessions are hosted directly by KBE. No account or cloud service is used. "
           "For internet play, forward this TCP port on your router or use a VPN."),
        identity);
    note->setWordWrap(true);
    note->setStyleSheet("color: palette(mid);");
    identityForm->addRow(note);

    layout->addWidget(identity);
    layout->addStretch(1);

    connect(theme, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, theme](int) {
        const AppTheme::Theme value = AppTheme::Theme(theme->currentData().toInt());
        AppTheme::setTheme(value);
        emit themeChanged(value == AppTheme::Dark);
    });

    connect(grid, &QCheckBox::toggled, this, [this](bool visible) {
        QSettings s;
        s.setValue(Config::settingsGridVisible, visible);
        emit gridVisibilityChanged(visible);
    });
    connect(updates, &QCheckBox::toggled, this, [](bool enabled) {
        QSettings s;
        s.setValue("/kbe/Updates/DontNotify", !enabled);
    });

    connect(name, &QLineEdit::textChanged, this, [](const QString &value) {
        QSettings s;
        s.setValue(Config::settingsUserName, value);
    });
}

void SettingsDialog::initialize()
{
    createGeneralTab();
    mTabWidget->addTab(mGeneralTab, tr("General"));

    PluginManager::tSettingWidgetsMap const & widgets = PluginManager::instance()->getSettingWidgets();
    PluginManager::tSettingWidgetsMap::const_iterator it = widgets.begin();
    for (; it != widgets.end(); ++it)
        mTabWidget->addTab(it.value(), it.key());
}
