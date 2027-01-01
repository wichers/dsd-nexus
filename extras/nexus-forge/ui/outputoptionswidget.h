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

#ifndef OUTPUTOPTIONSWIDGET_H
#define OUTPUTOPTIONSWIDGET_H

#include <QWidget>

#include "pipeline/dsdpipeparameters.h"

QT_BEGIN_NAMESPACE
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLineEdit;
class QPushButton;
class QSpinBox;
QT_END_NAMESPACE
class Fold;
class NameFields;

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

    /** @brief Show what the masks for names give with this task, or with a made-up one if it has no disc */
    void setExample(const DsdPipeParameters &task);

    /** @brief Also offer what a disc with both areas starts with, which is not a setting of a task */
    void showPreferredArea(int area);
    int preferredArea() const;

    /** @brief What the user still has to fill in, or an empty string */
    QString problem() const;

signals:
    void changed();
    /** @brief There are more or fewer options to see */
    void resized();

private slots:
    void browseOutputDir();
    void browseFilter();
    void updateEnabled();

private:
    struct FormatBox { uint32_t format; QCheckBox *box; };
    QVector<FormatBox> m_formats;

    QComboBox *m_cboBitDepth;
    QComboBox *m_cboSampleRate;
    QLineEdit *m_editOutputDir;
    NameFields *m_names;

    QFormLayout *m_more;
    QComboBox *m_cboPreferredArea;
    QComboBox *m_cboQuality;
    QDoubleSpinBox *m_spinVolume;
    QDoubleSpinBox *m_spinLfeVolume;
    QLineEdit *m_editFilter;
    QPushButton *m_btnBrowseFilter;
    QSpinBox *m_spinFlacCompression;
    QComboBox *m_cboWavpackAudio;
    QCheckBox *m_chkReplayGain;
    QCheckBox *m_chkWriteId3;
    QComboBox *m_cboId3Version;
    QCheckBox *m_chkWriteDst;
    QCheckBox *m_chkDsfNoPadding;
    QCheckBox *m_chkKeepPauses;
    QCheckBox *m_chkDiscLog;

    QFormLayout *createMain();
    QFormLayout *createMore(QWidget *parent);
    QLayout *createFormats();
    QLayout *createFileOptions(QWidget *parent);
    uint32_t formats() const;
};

#endif // OUTPUTOPTIONSWIDGET_H
