/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef OUTPUTOPTIONSWIDGET_H
#define OUTPUTOPTIONSWIDGET_H

#include <QWidget>

#include "pipeline/dsdpipeparameters.h"

QT_BEGIN_NAMESPACE
class QCheckBox;
class QComboBox;
class QGroupBox;
class QLineEdit;
class QDoubleSpinBox;
class QSpinBox;
QT_END_NAMESPACE

/** @brief The output formats, their options, file naming and output folder */
class OutputOptionsWidget : public QWidget
{
    Q_OBJECT
public:
    explicit OutputOptionsWidget(QWidget *parent = nullptr);

    /** @brief Show the output settings of a task */
    void setParameters(const DsdPipeParameters &param);

    /** @brief The settings shown; everything about the source is empty */
    DsdPipeParameters parameters() const;

    /** @brief What the user still has to fill in, or an empty string */
    QString problem() const;

    /** @brief The settings for new tasks, from the options of the program */
    static DsdPipeParameters defaults();
    static void saveDefaults(const DsdPipeParameters &param);

signals:
    void changed();

private slots:
    void browseOutputDir();
    void browseFilter();
    void updateEnabled();

private:
    struct FormatBox { uint32_t format; QCheckBox *box; };
    QVector<FormatBox> m_formats;

    QGroupBox *m_grpPcm;
    QComboBox *m_cboBitDepth;
    QComboBox *m_cboQuality;
    QComboBox *m_cboSampleRate;
    QDoubleSpinBox *m_spinVolume;
    QDoubleSpinBox *m_spinLfeVolume;
    QLineEdit *m_editFilter;
    QCheckBox *m_chkReplayGain;
    QSpinBox *m_spinFlacCompression;
    QCheckBox *m_chkWriteId3;
    QComboBox *m_cboId3Version;
    QCheckBox *m_chkWriteDst;
    QCheckBox *m_chkKeepPauses;
    QCheckBox *m_chkDsfNoPadding;
    QCheckBox *m_chkDiscLog;
    QComboBox *m_cboTrackFormat;
    QComboBox *m_cboAlbumFormat;
    QLineEdit *m_editOutputDir;

    QWidget *createFormats();
    QWidget *createPcmOptions();
    QWidget *createDsdOptions();
    QWidget *createNaming();
    QLayout *createOutputDir();
    uint32_t formats() const;
};

#endif // OUTPUTOPTIONSWIDGET_H
