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

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QSettings>
#include <QVBoxLayout>

OptionsDialog::OptionsDialog(QWidget *parent)
    : QDialog(parent)
    , m_chkAutoStart(new QCheckBox(tr("Start conversion automatically after adding files"), this))
    , m_options(new OutputOptionsWidget(this))
{
    setWindowTitle(tr("Options"));

    m_chkAutoStart->setChecked(
        QSettings().value("options/auto_start_conversion",
                          Constants::getBool("AutoStartConversion")).toBool());
    m_options->setParameters(OutputOptionsWidget::defaults());

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_chkAutoStart);
    layout->addWidget(new QLabel(tr("Settings for new tasks:"), this));
    layout->addWidget(m_options);
    layout->addWidget(buttons);
}

void OptionsDialog::accept()
{
    QSettings().setValue("options/auto_start_conversion", m_chkAutoStart->isChecked());
    OutputOptionsWidget::saveDefaults(m_options->parameters());
    QDialog::accept();
}
