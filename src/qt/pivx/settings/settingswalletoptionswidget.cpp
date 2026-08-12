// Copyright (c) 2019 The PIVX developers
// Copyright (c) 2021-2022 The DECENOMY Core Developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "qt/pivx/settings/settingswalletoptionswidget.h"
#include "qt/pivx/settings/forms/ui_settingswalletoptionswidget.h"
#include <QCheckBox>
#include <QFrame>
#include <QListView>
#include <QScrollArea>
#include <QSizePolicy>
#include <QVBoxLayout>
#include "optionsmodel.h"
#include "clientmodel.h"
#include "qt/pivx/qtutils.h"

SettingsWalletOptionsWidget::SettingsWalletOptionsWidget(PIVXGUI* _window, QWidget *parent) :
    PWidget(_window, parent),
    ui(new Ui::SettingsWalletOptionsWidget)
{
    ui->setupUi(this);

    this->setStyleSheet(parent->styleSheet());

    // Parent settings stack has no per-page scroll. Wrap content so Network row 3
    // (SOCKS5) cannot be clipped off a fixed-height page after checkbox min-height CSS.
    {
        QVBoxLayout* root = qobject_cast<QVBoxLayout*>(layout());
        if (root && ui->left && root->indexOf(ui->left) >= 0) {
            root->removeWidget(ui->left);
            QScrollArea* scroll = new QScrollArea(this);
            scroll->setObjectName(QStringLiteral("walletOptionsScroll"));
            scroll->setWidgetResizable(true);
            scroll->setFrameShape(QFrame::NoFrame);
            scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
            scroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
            scroll->setFocusPolicy(Qt::NoFocus);
            // Minimum (not Expanding) so sizeHint drives scroll range; Expanding
            // spacers inside the form were eating height and clipping SOCKS5.
            ui->left->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
            scroll->setWidget(ui->left);
            root->addWidget(scroll, /*stretch=*/1);
        }
    }

    // Containers
    ui->left->setProperty("cssClass", "container");
    ui->left->setContentsMargins(8, 6, 8, 6);
    ui->labelDivider->setProperty("cssClass", "container-divider");

    // Title
    setCssTitleScreen(ui->labelTitle);
    setCssSubtitleScreen(ui->labelSubtitle1);

    // Combobox
    ui->labelTitleStake->setProperty("cssClass", "text-main-settings");
    ui->spinBoxStakeSplitThreshold->setProperty("cssClass", "btn-spin-box");
    ui->spinBoxStakeSplitThreshold->setAttribute(Qt::WA_MacShowFocusRect, 0);
    connect(ui->spinBoxStakeSplitThreshold, static_cast<void (QDoubleSpinBox::*)(double)>(&QDoubleSpinBox::valueChanged),
            this, &SettingsWalletOptionsWidget::onSpinBoxStakeSplitThresholdChanged);
    setShadow(ui->spinBoxStakeSplitThreshold);

    // Checkbox+spinbox
    ui->spinBoxAutoCombineThreshold->setProperty("cssClass", "btn-spin-box");
    ui->spinBoxAutoCombineThreshold->setAttribute(Qt::WA_MacShowFocusRect, 0);
    ui->spinBoxAutoCombineThreshold->setVisible(false);
    connect(ui->checkBoxAutoCombine, &QCheckBox::stateChanged, this, &SettingsWalletOptionsWidget::onAutoCombineCheckboxStateChanged);
    connect(ui->spinBoxAutoCombineThreshold, static_cast<void (QDoubleSpinBox::*)(double)>(&QDoubleSpinBox::valueChanged),
            this, &SettingsWalletOptionsWidget::onSpinBoxAutoCombineThresholdChanged);
    setShadow(ui->spinBoxAutoCombineThreshold);

    // Combobox
    ui->labelTitleLoadRecords->setProperty("cssClass", "text-main-settings");
    ui->spinBoxLoadedRecordsMaxCount->setProperty("cssClass", "btn-spin-box");
    ui->spinBoxLoadedRecordsMaxCount->setAttribute(Qt::WA_MacShowFocusRect, 0);
    setShadow(ui->spinBoxLoadedRecordsMaxCount);

    // Radio buttons

    // Title
    ui->labelTitleNetwork->setText(tr("Network"));
    setCssTitleScreen(ui->labelTitleNetwork);
    setCssSubtitleScreen(ui->labelSubtitleNetwork);

    // Network: restore all 3 options. CSS checkbox-network (16px + min-height 32)
    // fixes the original "text too large" clip without the per-widget setStyleSheet
    // loop that previously made SOCKS5 disappear. Scroll wrap keeps row 3 reachable.
    if (ui->groupBox_1->layout()) {
        ui->groupBox_1->layout()->setSpacing(4);
        ui->groupBox_1->layout()->setContentsMargins(0, 0, 0, 0);
    }
    ui->groupBox_1->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    ui->groupBox_1->setMinimumHeight(0);
    ui->groupBox_1->setMaximumHeight(QWIDGETSIZE_MAX);

    ui->checkBoxMap->setText(tr("Map port using UPnP"));
    ui->checkBoxAllow->setText(tr("Allow incoming connections"));
    ui->checkBoxConnect->setText(tr("Connect through SOCKS5 proxy (default proxy)"));

    for (QCheckBox* box : {ui->checkBoxMap, ui->checkBoxAllow, ui->checkBoxConnect}) {
        setCssProperty(box, "checkbox-network", true);
        box->setVisible(true);
        box->setEnabled(true);
        box->setMinimumHeight(32);
        box->setMaximumHeight(QWIDGETSIZE_MAX);
        box->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        box->setToolTip(box->text());
    }

    // Proxy / Port — shorter fields so Wallet Options fits without a scrollbar
    ui->labelSubtitleProxy->setProperty("cssClass", "text-main-settings");
    initCssEditLine(ui->lineEditProxy);
    ui->lineEditProxy->setMinimumHeight(36);
    ui->lineEditProxy->setMaximumHeight(36);
    ui->lineEditProxy->setFixedHeight(36);

    ui->labelSubtitlePort->setProperty("cssClass", "text-main-settings");
    initCssEditLine(ui->lineEditPort);
    ui->lineEditPort->setMinimumHeight(36);
    ui->lineEditPort->setMaximumHeight(36);
    ui->lineEditPort->setFixedHeight(36);

    if (ui->verticalLayout_3)
        ui->verticalLayout_3->setSpacing(8);

    // Buttons
    setCssBtnPrimary(ui->pushButtonSave);
    setCssBtnSecondary(ui->pushButtonReset);
    setCssBtnSecondary(ui->pushButtonClean);

    connect(ui->pushButtonSave, &QPushButton::clicked, [this] { Q_EMIT saveSettings(); });
    connect(ui->pushButtonReset, &QPushButton::clicked, this, &SettingsWalletOptionsWidget::onResetClicked);
    connect(ui->pushButtonClean, &QPushButton::clicked, [this] { Q_EMIT discardSettings(); });

    // Final content height after all shrinks. ScrollBarAsNeeded hides the bar when
    // sizeHint fits the viewport; keep min height so setWidgetResizable cannot collapse rows.
    if (ui->left && ui->left->layout()) {
        ui->left->setMinimumHeight(0);
        ui->left->adjustSize();
        const int h = ui->left->sizeHint().height();
        if (h > 0)
            ui->left->setMinimumHeight(h);
    }
}


void SettingsWalletOptionsWidget::onResetClicked(){
    if (clientModel) {
        OptionsModel *optionsModel = clientModel->getOptionsModel();
        QSettings settings;
        optionsModel->setWalletDefaultOptions(settings, true);
        optionsModel->setNetworkDefaultOptions(settings, true);
        inform(tr("Options reset succeed"));
    }
}

void SettingsWalletOptionsWidget::setMapper(QDataWidgetMapper *mapper){
    mapper->addMapping(ui->radioButtonSpend, OptionsModel::SpendZeroConfChange);
    mapper->addMapping(ui->spinBoxStakeSplitThreshold, OptionsModel::StakeSplitThreshold);
    mapper->addMapping(ui->checkBoxAutoCombine, OptionsModel::CombineDust);
    mapper->addMapping(ui->spinBoxAutoCombineThreshold, OptionsModel::AutoCombineThreshold);
    mapper->addMapping(ui->spinBoxLoadedRecordsMaxCount, OptionsModel::LoadedRecordsMaxCount);

    // Network
    mapper->addMapping(ui->checkBoxMap, OptionsModel::MapPortUPnP);
    mapper->addMapping(ui->checkBoxAllow, OptionsModel::Listen);
    mapper->addMapping(ui->checkBoxConnect, OptionsModel::ProxyUse);
    mapper->addMapping(ui->lineEditProxy, OptionsModel::ProxyIP);
    mapper->addMapping(ui->lineEditPort, OptionsModel::ProxyPort);
}

void SettingsWalletOptionsWidget::setSpinBoxStakeSplitThreshold(double val)
{
    ui->spinBoxStakeSplitThreshold->setValue(val);
}

void SettingsWalletOptionsWidget::onSpinBoxStakeSplitThresholdChanged()
{
    if (ui->spinBoxStakeSplitThreshold->value() > 1) {
        if (ui->spinBoxAutoCombineThreshold->value() >= ui->spinBoxStakeSplitThreshold->value() * 2 - 1) {
            ui->spinBoxAutoCombineThreshold->setValue(floor(ui->spinBoxStakeSplitThreshold->value() * 2 - 1));
        }
    } else {
        ui->spinBoxAutoCombineThreshold->setValue(1);
    }
}

void SettingsWalletOptionsWidget::onSpinBoxAutoCombineThresholdChanged()
{
    if (ui->spinBoxStakeSplitThreshold->value() > 1) {
        if (ui->spinBoxAutoCombineThreshold->value() >= ui->spinBoxStakeSplitThreshold->value() * 2 - 1) {
            ui->spinBoxAutoCombineThreshold->setValue(floor(ui->spinBoxStakeSplitThreshold->value() * 2 - 1));
        }
    } else {
        ui->spinBoxAutoCombineThreshold->setValue(1);
    }

    // Enforce only integers.
    ui->spinBoxAutoCombineThreshold->setValue(floor(ui->spinBoxAutoCombineThreshold->value()));
}

void SettingsWalletOptionsWidget::onAutoCombineCheckboxStateChanged()
{
    ui->spinBoxAutoCombineThreshold->setVisible(ui->checkBoxAutoCombine->isChecked());
}

SettingsWalletOptionsWidget::~SettingsWalletOptionsWidget()
{
    delete ui;
}
