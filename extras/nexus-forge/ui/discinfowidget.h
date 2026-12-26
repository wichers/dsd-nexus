/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef DISCINFOWIDGET_H
#define DISCINFOWIDGET_H

#include <QWidget>

#include "pipeline/discinfo.h"

class QGridLayout;
class QLabel;

/** @brief Shows the album information of a disc; leaves out what the disc does not have */
class DiscInfoWidget : public QWidget
{
    Q_OBJECT
public:
    /** @param showAreas Also list the areas, for when nothing else shows them */
    explicit DiscInfoWidget(bool showAreas, QWidget *parent = nullptr);

    void setInfo(const DiscInfo &info);
    /** @brief Show a message instead, such as why there is no information */
    void setMessage(const QString &message);

private:
    bool m_showAreas;
    QLabel *m_lblTitle;
    QLabel *m_lblArtist;
    QGridLayout *m_fields;
    int m_fieldCount;

    void clearFields();
    /** @param wide Take a whole row, for long texts */
    void addField(const QString &name, const QString &value, bool wide = false);
};

#endif // DISCINFOWIDGET_H
