/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "welcomewidget.h"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSizePolicy>
#include <QVBoxLayout>

WelcomeWidget::WelcomeWidget(QWidget *parent)
    : QWidget(parent)
    , mRecentList(0)
    , mVersionLabel(0)
{
    setObjectName("welcomeWidget");

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(56, 30, 56, 24);
    root->setSpacing(12);

    QLabel *badge = new QLabel(tr("OSTIS · semantic knowledge base"), this);
    badge->setStyleSheet("color: palette(mid); font-size: 9pt; letter-spacing: 1px;");

    QLabel *title = new QLabel(tr("KBE Studio"), this);
    title->setObjectName("welcomeTitle");

    QLabel *subtitle = new QLabel(
        tr("Build, explore and share semantic graphs — together, in real time."), this);
    subtitle->setObjectName("welcomeSubtitle");
    subtitle->setWordWrap(true);

    root->addWidget(badge);
    root->addWidget(title);
    root->addWidget(subtitle);
    root->addSpacing(4);

    QHBoxLayout *buttons = new QHBoxLayout;
    buttons->setSpacing(10);

    QPushButton *newButton = new QPushButton(tr("New ontology"), this);
    newButton->setObjectName("welcomePrimary");
    newButton->setCursor(Qt::PointingHandCursor);

    QPushButton *openButton = new QPushButton(tr("Open .gwf…"), this);
    openButton->setObjectName("welcomeSecondary");
    openButton->setCursor(Qt::PointingHandCursor);

    QPushButton *partyButton = new QPushButton(tr("Live session…"), this);
    partyButton->setObjectName("welcomeSecondary");
    partyButton->setCursor(Qt::PointingHandCursor);

    buttons->addWidget(newButton);
    buttons->addWidget(openButton);
    buttons->addWidget(partyButton);
    buttons->addStretch(1);
    root->addLayout(buttons);

    connect(newButton, SIGNAL(clicked()), this, SIGNAL(newDocumentRequested()));
    connect(openButton, SIGNAL(clicked()), this, SIGNAL(openDocumentRequested()));
    connect(partyButton, SIGNAL(clicked()), this, SIGNAL(collaborationRequested()));

    root->addSpacing(20);

    QLabel *recentTitle = new QLabel(tr("Recent documents"), this);
    recentTitle->setObjectName("welcomeSection");
    root->addWidget(recentTitle);

    // A few compact feature cards fill the empty space and explain what the
    // application can do without opening the manual.
    QHBoxLayout *features = new QHBoxLayout;
    features->setSpacing(10);
    const QStringList featureTitles = {
        tr("Live sessions"),
        tr("Semantic graph"),
        tr("Safe editing")
    };
    const QStringList featureTexts = {
        tr("Share a link and edit the same ontology together."),
        tr("Nodes, arrows, buses and contours with a modern canvas."),
        tr("Unlimited undo/redo and autosave-friendly documents.")
    };
    for (int i = 0; i < featureTitles.size(); ++i)
    {
        QLabel *card = new QLabel(
            QString("<b>%1</b><br><span style='font-size:9pt'>%2</span>")
                .arg(featureTitles.at(i), featureTexts.at(i)), this);
        card->setWordWrap(true);
        card->setObjectName("featureCard");
        card->setMinimumHeight(78);
        card->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        features->addWidget(card, 1);
    }
    root->addLayout(features);

    mRecentList = new QListWidget(this);
    mRecentList->setObjectName("recentList");
    mRecentList->setFrameShape(QFrame::NoFrame);
    mRecentList->setMaximumHeight(126);
    mRecentList->setMinimumHeight(92);
    mRecentList->setAlternatingRowColors(false);
    mRecentList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    mRecentList->setWordWrap(true);
    mRecentList->setTextElideMode(Qt::ElideMiddle);
    root->addWidget(mRecentList);

    connect(mRecentList, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        if (item)
            emit recentDocumentRequested(item->data(Qt::UserRole).toString());
    });
    connect(mRecentList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (item)
            emit recentDocumentRequested(item->data(Qt::UserRole).toString());
    });

    root->addStretch(1);

    QHBoxLayout *footer = new QHBoxLayout;
    QLabel *hint = new QLabel(
        tr("Tip: double-click empty canvas to create a node · Ctrl + wheel to zoom"), this);
    hint->setStyleSheet("color: palette(mid); font-size: 9pt;");
    mVersionLabel = new QLabel(this);
    mVersionLabel->setStyleSheet("color: palette(mid); font-size: 9pt;");
    footer->addWidget(hint);
    footer->addStretch(1);
    footer->addWidget(mVersionLabel);
    root->addLayout(footer);
}

void WelcomeWidget::setRecentFiles(const QStringList &files)
{
    if (!mRecentList)
        return;

    const QString clicked = mRecentList->currentItem()
            ? mRecentList->currentItem()->data(Qt::UserRole).toString()
            : QString();

    mRecentList->clear();
    for (const QString &file : files)
    {
        QFileInfo info(file);
        QListWidgetItem *item = new QListWidgetItem(
            QString("%1\n%2").arg(info.fileName(), info.absolutePath()), mRecentList);
        item->setData(Qt::UserRole, file);
        item->setToolTip(file);
        item->setSizeHint(QSize(0, 42));
        if (file == clicked)
            mRecentList->setCurrentItem(item);
    }

    if (files.isEmpty())
    {
        QListWidgetItem *item = new QListWidgetItem(
            tr("No recent files yet. Open an existing .gwf ontology or create a new one."),
            mRecentList);
        item->setFlags(Qt::NoItemFlags);
        item->setForeground(palette().brush(QPalette::Mid));
    }
}

void WelcomeWidget::setVersion(const QString &version)
{
    if (mVersionLabel)
        mVersionLabel->setText(tr("KBE %1").arg(version));
}
