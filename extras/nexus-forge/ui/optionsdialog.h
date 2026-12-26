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

/** @brief The options of the program; saves them when it is accepted */
class OptionsDialog : public QDialog
{
    Q_OBJECT
public:
    explicit OptionsDialog(QWidget *parent = nullptr);

    void accept() override;

private:
    QCheckBox *m_chkAutoStart;
    OutputOptionsWidget *m_options;
};

#endif // OPTIONSDIALOG_H
