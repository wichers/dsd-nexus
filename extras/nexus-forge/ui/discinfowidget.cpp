/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "discinfowidget.h"
#include "services/formatting.h"

#include <QFileInfo>
#include <QGridLayout>
#include <QLabel>
#include <QVBoxLayout>

namespace {

/** Fields next to each other in one row, each with a name and a value */
constexpr int FIELDS_PER_ROW = 2;

QLabel *createLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText); /* texts come from the disc */
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setWordWrap(true);
    return label;
}

} // namespace

DiscInfoWidget::DiscInfoWidget(bool showAreas, QWidget *parent)
    : QWidget(parent)
    , m_showAreas(showAreas)
    , m_lblTitle(createLabel(QString(), this))
    , m_lblArtist(createLabel(QString(), this))
    , m_fields(new QGridLayout())
    , m_fieldCount(0)
{
    QFont font = m_lblTitle->font();
    font.setBold(true);
    font.setPointSizeF(font.pointSizeF() * 1.25);
    m_lblTitle->setFont(font);

    m_fields->setHorizontalSpacing(12);
    m_fields->setVerticalSpacing(2);
    for (int i = 0; i < FIELDS_PER_ROW; ++i)
        m_fields->setColumnStretch(2 * i + 1, 1);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    layout->addWidget(m_lblTitle);
    layout->addWidget(m_lblArtist);
    layout->addSpacing(4);
    layout->addLayout(m_fields);
}

void DiscInfoWidget::clearFields()
{
    while (QLayoutItem *item = m_fields->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    m_fieldCount = 0;
}

void DiscInfoWidget::addField(const QString &name, const QString &value, bool wide)
{
    if (value.isEmpty())
        return;
    if (wide) /* start on a new row */
        m_fieldCount = (m_fieldCount + FIELDS_PER_ROW - 1) / FIELDS_PER_ROW * FIELDS_PER_ROW;

    const int row = m_fieldCount / FIELDS_PER_ROW;
    const int column = m_fieldCount % FIELDS_PER_ROW * 2;
    QLabel *nameLabel = createLabel(name, this);
    nameLabel->setWordWrap(false);
    nameLabel->setForegroundRole(QPalette::PlaceholderText);
    m_fields->addWidget(nameLabel, row, column, Qt::AlignTop);
    m_fields->addWidget(createLabel(value, this), row, column + 1, 1,
                        wide ? 2 * FIELDS_PER_ROW - 1 : 1);
    m_fieldCount += wide ? FIELDS_PER_ROW : 1;
}

void DiscInfoWidget::setMessage(const QString &message)
{
    clearFields();
    m_lblTitle->hide();
    m_lblArtist->setText(message);
    m_lblArtist->show();
}

void DiscInfoWidget::setInfo(const DiscInfo &info)
{
    clearFields();
    m_lblTitle->setText(info.title.isEmpty() ? tr("No title") : info.title);
    m_lblTitle->show();
    m_lblArtist->setText(info.artist);
    m_lblArtist->setVisible(!info.artist.isEmpty());

    QString disc;
    if (info.discTotal > 1)
        disc = tr("%1 of %2").arg(info.discNumber).arg(info.discTotal);

    addField(tr("Label"), info.label);
    addField(tr("Released"), info.released);
    addField(tr("Catalogue"), info.catalogNumber);
    addField(tr("Genre"), info.genre);
    addField(tr("Disc"), disc);
    addField(tr("Source"), tr("%1, %2").arg(info.hybrid ? tr("Hybrid SACD") : info.sourceName(),
                                            Formatting::size(info.size)));
    addField(tr("Copyright"), info.copyright, true);
    if (m_showAreas) {
        for (const AreaInfo &area : info.areas)
            addField(area.name(), area.summary(), true);
    }
}
