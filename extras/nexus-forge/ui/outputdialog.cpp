/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * DSD-Nexus is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * DSD-Nexus is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with DSD-Nexus; if not, see <https://www.gnu.org/licenses/>.
 */

#include "outputdialog.h"
#include "outputoptionswidget.h"
#include "pipeline/outputsettings.h"
#include "textline.h"

#include <QDialogButtonBox>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>

namespace {

constexpr int WIDTH = 640;

} // namespace

OutputDialog::OutputDialog(const DsdPipeParameters &example, QWidget *parent)
    : QDialog(parent)
    , m_options(new OutputOptionsWidget(this))
{
    setWindowTitle(tr("Output Settings"));
    m_options->setParameters(OutputSettings::load());
    m_options->setExample(example);
    m_options->showPreferredArea(OutputSettings::preferredArea());
    setUp(tr("For the albums that you convert from now on. Tasks in the queue keep theirs."));
    connect(this, &QDialog::accepted, this, [this] {
        OutputSettings::save(parameters());
        OutputSettings::setPreferredArea(m_options->preferredArea());
    });
}

OutputDialog::OutputDialog(const QString &name, const DsdPipeParameters &task, QWidget *parent)
    : QDialog(parent)
    , m_options(new OutputOptionsWidget(this))
{
    setWindowTitle(tr("Output Settings of %1").arg(name));
    m_options->setParameters(task);
    m_options->setExample(task);
    setUp(tr("Not for other tasks in the queue, or for albums that you convert from now on."));
}

void OutputDialog::setUp(const QString &explanation)
{
    auto *content = new QWidget(this);
    auto *intro = new QLabel(explanation, content);
    intro->setForegroundRole(QPalette::PlaceholderText);
    intro->setWordWrap(true);
    auto *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(18, 14, 18, 14);
    contentLayout->setSpacing(12);
    contentLayout->addWidget(intro);
    contentLayout->addWidget(m_options, 1);

    /* So that the buttons can be seen on a small screen too */
    auto *scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("scroll"));
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->viewport()->setAutoFillBackground(false);
    content->setAutoFillBackground(false);

    m_problem = new TextLine(this, Tone::Bad);
    m_problem->setObjectName(QStringLiteral("problem"));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *foot = new QHBoxLayout();
    foot->setContentsMargins(18, 0, 18, 14);
    foot->addWidget(m_problem, 1);
    foot->addWidget(buttons);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(scroll, 1);
    layout->addLayout(foot);

    connect(m_options, &OutputOptionsWidget::changed, this, &OutputDialog::showProblem);
    connect(m_options, &OutputOptionsWidget::resized, this, &OutputDialog::fitHeight);
    showProblem();
    fitHeight();
}

DsdPipeParameters OutputDialog::parameters() const
{
    return m_options->parameters();
}

void OutputDialog::showProblem()
{
    const QString problem = m_options->problem();
    m_problem->setText(problem);
    m_ok->setEnabled(problem.isEmpty());
}

/** As high as the content, as far as the screen allows */
void OutputDialog::fitHeight()
{
    const auto *scroll = findChild<QScrollArea *>(QStringLiteral("scroll"));
    QWidget *content = scroll->widget();
    content->layout()->activate();
    const int width = qMax(WIDTH, content->minimumSizeHint().width() + scroll->verticalScrollBar()->sizeHint().width());
    const int contentHeight = content->layout()->hasHeightForWidth()
        ? content->layout()->totalHeightForWidth(width) : content->sizeHint().height();
    const int rest = layout()->sizeHint().height() - scroll->sizeHint().height();
    setMinimumWidth(qMin(width, WIDTH));
    resize(width, qMin(contentHeight + rest, screen()->availableGeometry().height() * 9 / 10));
}
