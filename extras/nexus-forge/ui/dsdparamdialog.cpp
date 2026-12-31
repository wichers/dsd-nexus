/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "dsdparamdialog.h"
#include "outputoptionswidget.h"
#include "pipeline/discsource.h"

#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

DsdParamDialog::DsdParamDialog(QWidget *parent)
    : QDialog(parent)
    , m_lblSource(new QLabel(this))
    , m_options(new OutputOptionsWidget(this))
{
    setWindowTitle(tr("Edit Conversion Parameters"));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_options, &OutputOptionsWidget::changed, this, [this, buttons]() {
        const QString problem = m_options->problem();
        buttons->button(QDialogButtonBox::Ok)->setEnabled(problem.isEmpty());
        buttons->button(QDialogButtonBox::Ok)->setToolTip(problem);
    });

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_lblSource);
    layout->addWidget(m_options);
    layout->addWidget(buttons);
}

void DsdParamDialog::setParameters(const DsdPipeParameters &param, int taskCount)
{
    m_lblSource->setText(taskCount == 1
                             ? tr("Settings for %1").arg(DiscSource::name(param.source))
                             : tr("Settings for %n tasks", nullptr, taskCount));
    m_options->setParameters(param);
}

DsdPipeParameters DsdParamDialog::parameters() const
{
    return m_options->parameters();
}
