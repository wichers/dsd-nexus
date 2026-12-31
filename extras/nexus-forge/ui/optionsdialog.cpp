/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "optionsdialog.h"
#include "outputoptionswidget.h"
#include "services/constants.h"

#include <libdsdpipe/dsdpipe.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QSettings>
#include <QVBoxLayout>

OptionsDialog::OptionsDialog(QWidget *parent)
    : QDialog(parent)
    , m_chkAutoStart(new QCheckBox(tr("Start conversion automatically after adding files"), this))
    , m_cboArea(new QComboBox(this))
    , m_options(new OutputOptionsWidget(this))
{
    setWindowTitle(tr("Options"));

    m_chkAutoStart->setChecked(
        QSettings().value("options/auto_start_conversion",
                          Constants::getBool("AutoStartConversion")).toBool());
    m_cboArea->setObjectName("area");
    m_cboArea->addItem(tr("Stereo"), int(DSDPIPE_CHANNEL_STEREO));
    m_cboArea->addItem(tr("Multichannel"), int(DSDPIPE_CHANNEL_MULTICHANNEL));
    m_cboArea->addItem(tr("Both"), BOTH_AREAS);
    m_cboArea->setToolTip(tr("For discs that have both"));
    m_cboArea->setCurrentIndex(qMax(0, m_cboArea->findData(preferredChannelType())));
    m_options->setParameters(OutputOptionsWidget::defaults());

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_chkAutoStart);
    layout->addWidget(new QLabel(tr("Settings for new tasks:"), this));
    auto *area = new QHBoxLayout();
    area->addWidget(new QLabel(tr("Preferred area:"), this));
    area->addWidget(m_cboArea);
    area->addStretch();
    layout->addLayout(area);
    layout->addWidget(m_options);
    layout->addWidget(buttons);
}

void OptionsDialog::accept()
{
    QSettings().setValue("options/auto_start_conversion", m_chkAutoStart->isChecked());
    QSettings().setValue("options/default_channel_type", m_cboArea->currentData());
    OutputOptionsWidget::saveDefaults(m_options->parameters());
    QDialog::accept();
}

int OptionsDialog::preferredChannelType()
{
    return QSettings().value("options/default_channel_type",
                             int(DSDPIPE_CHANNEL_STEREO)).toInt();
}
