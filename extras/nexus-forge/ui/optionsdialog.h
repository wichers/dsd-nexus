/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef OPTIONSDIALOG_H
#define OPTIONSDIALOG_H

#include <QDialog>

class OutputOptionsWidget;
class QCheckBox;
class QComboBox;

/** @brief The options of the program; saves them when it is accepted */
class OptionsDialog : public QDialog
{
    Q_OBJECT
public:
    explicit OptionsDialog(QWidget *parent = nullptr);

    void accept() override;

    static constexpr int BOTH_AREAS = -1;
    /** @brief Channel type for new tasks if the disc has both areas, or BOTH_AREAS */
    static int preferredChannelType();

private:
    QCheckBox *m_chkAutoStart;
    QComboBox *m_cboArea;
    OutputOptionsWidget *m_options;
};

#endif // OPTIONSDIALOG_H
