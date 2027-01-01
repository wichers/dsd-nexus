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

#include "outputoptionswidget.h"
#include "fold.h"
#include "namefields.h"
#include "pipeline/outputsettings.h"

#include <libdsdpipe/dsdpipe.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>

namespace {

constexpr int FORMATS_PER_ROW = 4;
constexpr int HINT_GAP = 9;

void select(QComboBox *box, int value)
{
    const int index = box->findData(value);
    if (index >= 0)
        box->setCurrentIndex(index);
}

/** A field with a short explanation behind it */
QLayout *withHint(QWidget *field, const QString &hint)
{
    auto *label = new QLabel(hint, field->parentWidget());
    label->setForegroundRole(QPalette::PlaceholderText);
    auto *row = new QHBoxLayout();
    row->setSpacing(HINT_GAP);
    row->addWidget(field);
    row->addWidget(label, 1);
    return row;
}

QLayout *withButton(QLineEdit *field, QPushButton *button)
{
    auto *row = new QHBoxLayout();
    row->setSpacing(HINT_GAP);
    row->addWidget(field, 1);
    row->addWidget(button);
    return row;
}

/** Put the fields of all forms below each other */
void alignLabels(const QList<QFormLayout *> &forms)
{
    QList<QWidget *> labels;
    int width = 0;
    for (const QFormLayout *form : forms) {
        for (int row = 0; row < form->rowCount(); ++row) {
            const QLayoutItem *item = form->itemAt(row, QFormLayout::LabelRole);
            if (!item || !item->widget())
                continue;
            labels << item->widget();
            width = qMax(width, item->widget()->sizeHint().width());
        }
    }
    for (QWidget *label : std::as_const(labels))
        label->setMinimumWidth(width);
}

void setSpacing(QFormLayout *form)
{
    form->setHorizontalSpacing(14);
    form->setVerticalSpacing(9);
}

QFormLayout *createForm()
{
    auto *form = new QFormLayout();
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    setSpacing(form);
    return form;
}

} // namespace

OutputOptionsWidget::OutputOptionsWidget(QWidget *parent)
    : QWidget(parent)
{
    auto *more = new QWidget(this);
    QFormLayout *main = createMain();
    m_more = createMore(more);
    m_more->setRowVisible(0, false);
    m_more->setContentsMargins(0, 0, 0, 0);
    more->setLayout(m_more);
    m_names = new NameFields(this);
    setSpacing(m_names->form());
    alignLabels({main, m_names->form(), m_more});
    auto *fold = new Fold(tr("More options"), more, this);
    fold->setObjectName("more");
    connect(fold, &Fold::toggled, this, &OutputOptionsWidget::resized);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);
    layout->addLayout(main);
    layout->addWidget(m_names);
    layout->addWidget(fold);
    layout->addStretch();

    const QList<QCheckBox *> checks = findChildren<QCheckBox *>();
    for (QCheckBox *check : checks)
        connect(check, &QCheckBox::toggled, this, &OutputOptionsWidget::updateEnabled);
    connect(m_editOutputDir, &QLineEdit::textChanged, this, &OutputOptionsWidget::changed);
    connect(m_names, &NameFields::changed, this, &OutputOptionsWidget::changed);

    setParameters(DsdPipeParameters());
}

QFormLayout *OutputOptionsWidget::createMain()
{
    QFormLayout *form = createForm();
    form->addRow(tr("Formats"), createFormats());

    m_cboBitDepth = new QComboBox(this);
    m_cboBitDepth->setObjectName("bitDepth");
    m_cboBitDepth->addItem(tr("16-bit"), 16);
    m_cboBitDepth->addItem(tr("24-bit"), 24);
    m_cboBitDepth->addItem(tr("32-bit float (FLAC: 24-bit)"), 32);
    form->addRow(tr("Bit depth"), withHint(m_cboBitDepth, tr("WAV and FLAC")));

    m_cboSampleRate = new QComboBox(this);
    m_cboSampleRate->addItem(tr("Automatic"), 0);
    m_cboSampleRate->setObjectName("sampleRate");
    for (const int rate : {44100, 48000, 88200, 96000, 176400, 192000, 352800})
        m_cboSampleRate->addItem(tr("%1 kHz").arg(rate / 1000.0), rate);
    m_cboSampleRate->setItemData(0, tr("88.2 kHz for DSD64, twice that for DSD128, and so on"),
                                 Qt::ToolTipRole);
    form->addRow(tr("Sample rate"), withHint(m_cboSampleRate, tr("Automatic is 88.2 kHz for an SACD")));

    m_editOutputDir = new QLineEdit(this);
    m_editOutputDir->setObjectName("outputFolder");
    m_editOutputDir->setPlaceholderText(tr("Every album gets a folder of its own in here"));
    auto *browse = new QPushButton(tr("Browse..."), this);
    connect(browse, &QPushButton::clicked, this, &OutputOptionsWidget::browseOutputDir);
    form->addRow(tr("Output folder"), withButton(m_editOutputDir, browse));
    return form;
}

QLayout *OutputOptionsWidget::createFormats()
{
    auto *grid = new QGridLayout();
    grid->setHorizontalSpacing(18);
    grid->setColumnStretch(FORMATS_PER_ROW, 1);
    const auto add = [&](uint32_t format, const QString &name, const QString &toolTip) {
        auto *box = new QCheckBox(name, this);
        box->setToolTip(toolTip);
        const int index = static_cast<int>(m_formats.size());
        grid->addWidget(box, index / FORMATS_PER_ROW, index % FORMATS_PER_ROW);
        m_formats.append({format, box});
    };
    add(DSD_FORMAT_DSF, tr("DSF"), tr("DSD audio with tags, one file per track"));
    add(DSD_FORMAT_DSDIFF, tr("DSDIFF"), tr("DSD audio, one file per track"));
    add(DSD_FORMAT_EDIT_MASTER, tr("Edit Master"),
        tr("DSD audio, one DSDIFF file for the whole album with track markers"));
    add(DSD_FORMAT_WAV, tr("WAV"), tr("PCM audio, one file per track"));
    add(DSD_FORMAT_FLAC, tr("FLAC"), tr("Compressed PCM audio with tags, one file per track"));
    add(DSD_FORMAT_WAVPACK, tr("WavPack"),
        tr("DSD audio without loss in about half the space, with tags, one file per track"));
    add(DSD_FORMAT_XML, tr("XML"), tr("The texts and track list of the album"));
    add(DSD_FORMAT_CUE, tr("CUE"), tr("Cue sheet, for use with an edit master"));
    return grid;
}

QFormLayout *OutputOptionsWidget::createMore(QWidget *parent)
{
    QFormLayout *form = createForm();

    m_cboPreferredArea = new QComboBox(parent);
    m_cboPreferredArea->setObjectName("preferredArea");
    m_cboPreferredArea->addItem(tr("Stereo"), DSDPIPE_CHANNEL_STEREO);
    m_cboPreferredArea->addItem(tr("Multichannel"), DSDPIPE_CHANNEL_MULTICHANNEL);
    m_cboPreferredArea->addItem(tr("Both"), OutputSettings::BOTH_AREAS);
    form->addRow(tr("Discs with both areas"), withHint(m_cboPreferredArea, tr("What a disc starts with")));

    m_cboQuality = new QComboBox(parent);
    m_cboQuality->addItem(tr("Fast"), 0);
    m_cboQuality->addItem(tr("Normal"), 1);
    m_cboQuality->addItem(tr("High"), 2);
    m_cboQuality->setItemData(2, tr("Converts with double precision, which takes longer"),
                              Qt::ToolTipRole);
    form->addRow(tr("Quality"), withHint(m_cboQuality, tr("All PCM formats")));

    m_spinVolume = new QDoubleSpinBox(parent);
    m_spinVolume->setObjectName("volume");
    m_spinVolume->setRange(DSDPIPE_PCM_MIN_VOLUME, DSDPIPE_PCM_MAX_VOLUME);
    m_spinVolume->setDecimals(1);
    m_spinVolume->setSingleStep(0.5);
    m_spinVolume->setToolTip(tr("0 dB keeps the level of the source. The result of a task names the "
                                "tracks that become too loud."));
    form->addRow(tr("Volume"), withHint(m_spinVolume, tr("dB. +6 gives an SACD the level of a CD.")));

    m_spinLfeVolume = new QDoubleSpinBox(parent);
    m_spinLfeVolume->setObjectName("lfeVolume");
    m_spinLfeVolume->setRange(-DSDPIPE_PCM_MAX_LFE_VOLUME, DSDPIPE_PCM_MAX_LFE_VOLUME);
    m_spinLfeVolume->setDecimals(1);
    m_spinLfeVolume->setSingleStep(0.5);
    m_spinLfeVolume->setToolTip(tr("Extra change for the subwoofer channel of multichannel audio"));
    form->addRow(tr("Subwoofer (LFE)"), withHint(m_spinLfeVolume, tr("dB extra")));

    m_editFilter = new QLineEdit(parent);
    m_editFilter->setObjectName("filter");
    m_editFilter->setPlaceholderText(tr("Built-in"));
    m_editFilter->setClearButtonEnabled(true);
    m_editFilter->setToolTip(tr("A text file with your own low-pass filter, one FIR coefficient "
                                "per line"));
    m_btnBrowseFilter = new QPushButton(tr("Browse..."), parent);
    connect(m_btnBrowseFilter, &QPushButton::clicked, this, &OutputOptionsWidget::browseFilter);
    form->addRow(tr("Filter"), withButton(m_editFilter, m_btnBrowseFilter));

    m_spinFlacCompression = new QSpinBox(parent);
    m_spinFlacCompression->setRange(0, 8);
    m_spinFlacCompression->setToolTip(tr("The sound is the same."));
    form->addRow(tr("FLAC compression"),
                 withHint(m_spinFlacCompression, tr("Higher is smaller but slower")));

    m_cboWavpackAudio = new QComboBox(parent);
    m_cboWavpackAudio->setObjectName("wavpackAudio");
    m_cboWavpackAudio->addItem(tr("DSD"), DSDPIPE_WAVPACK_DSD);
    m_cboWavpackAudio->addItem(tr("DSD, faster"), DSDPIPE_WAVPACK_DSD_FAST);
    m_cboWavpackAudio->addItem(tr("32-bit float PCM"), DSDPIPE_WAVPACK_FLOAT);
    m_cboWavpackAudio->setItemData(1, tr("Larger files, for players with a slow processor"),
                                   Qt::ToolTipRole);
    connect(m_cboWavpackAudio, &QComboBox::currentIndexChanged, this,
            &OutputOptionsWidget::updateEnabled);
    form->addRow(tr("WavPack audio"),
                 withHint(m_cboWavpackAudio, tr("DSD stays as it is in the source")));

    form->addRow(tr("Files"), createFileOptions(parent));
    return form;
}

QLayout *OutputOptionsWidget::createFileOptions(QWidget *parent)
{
    const auto create = [parent](const QString &name, const QString &toolTip) {
        auto *box = new QCheckBox(name, parent);
        box->setToolTip(toolTip);
        return box;
    };
    m_chkReplayGain = create(tr("Write ReplayGain values into FLAC files"),
                             tr("Players use them to play all albums equally loud. The audio does not "
                                "change."));
    m_chkReplayGain->setObjectName("replayGain");
    m_chkWriteId3 = create(tr("Write ID3 tags"), tr("Into DSF and DSDIFF files"));
    m_chkWriteDst = create(tr("Keep DST compression"),
                           tr("Makes DSDIFF files and edit masters smaller, but not every player can play "
                              "them."));
    m_chkDsfNoPadding = create(tr("No padding between DSF tracks"),
                               tr("For players that click between tracks. The last milliseconds of a track "
                                  "move to the start of the next one."));
    m_chkKeepPauses = create(tr("Keep pauses between tracks"),
                             tr("Some discs have sound in the pauses, such as applause. A pause becomes the "
                                "end of the track before it."));
    m_chkDiscLog = create(tr("Write a disc log"),
                          tr("A text file in the album folder that names the tracks that are damaged or "
                             "missing"));
    m_chkDiscLog->setObjectName("discLog");

    m_cboId3Version = new QComboBox(parent);
    m_cboId3Version->setObjectName("id3Version");
    m_cboId3Version->addItem(tr("ID3v2.3"), 3);
    m_cboId3Version->addItem(tr("ID3v2.4"), 4);
    m_cboId3Version->setToolTip(tr("More players can read ID3v2.3. ID3v2.4 has a few more texts."));
    auto *id3 = new QHBoxLayout();
    id3->addWidget(m_chkWriteId3);
    id3->addWidget(m_cboId3Version);
    id3->addStretch();

    auto *layout = new QVBoxLayout();
    layout->addWidget(m_chkReplayGain);
    layout->addLayout(id3);
    for (QCheckBox *box : {m_chkWriteDst, m_chkDsfNoPadding, m_chkKeepPauses, m_chkDiscLog})
        layout->addWidget(box);
    return layout;
}

uint32_t OutputOptionsWidget::formats() const
{
    uint32_t formats = DSD_FORMAT_NONE;
    for (const FormatBox &entry : m_formats) {
        if (entry.box->isChecked())
            formats |= entry.format;
    }
    return formats;
}

void OutputOptionsWidget::setParameters(const DsdPipeParameters &param)
{
    for (const FormatBox &entry : m_formats)
        entry.box->setChecked(param.outputFormats & entry.format);
    select(m_cboBitDepth, param.pcmBitDepth);
    select(m_cboQuality, param.pcmQuality);
    select(m_cboSampleRate, param.pcmSampleRate);
    m_spinVolume->setValue(param.pcmVolume);
    m_spinLfeVolume->setValue(param.pcmLfeVolume);
    m_editFilter->setText(QDir::toNativeSeparators(param.pcmFilter));
    m_spinFlacCompression->setValue(param.flacCompression);
    select(m_cboWavpackAudio, param.wavpackAudio);
    m_chkReplayGain->setChecked(param.replayGain);
    m_chkWriteId3->setChecked(param.writeId3);
    select(m_cboId3Version, param.id3Version);
    m_chkWriteDst->setChecked(param.writeDst);
    m_chkKeepPauses->setChecked(param.keepPauses);
    m_chkDsfNoPadding->setChecked(param.dsfNoPadding);
    m_chkDiscLog->setChecked(param.discLog);
    m_names->setMasks(param);
    m_editOutputDir->setText(QDir::toNativeSeparators(param.outputDir));
    updateEnabled();
}

DsdPipeParameters OutputOptionsWidget::parameters() const
{
    DsdPipeParameters param;
    param.outputFormats = formats();
    param.pcmBitDepth = m_cboBitDepth->currentData().toInt();
    param.pcmQuality = m_cboQuality->currentData().toInt();
    param.pcmSampleRate = m_cboSampleRate->currentData().toInt();
    param.pcmVolume = m_spinVolume->value();
    param.pcmLfeVolume = m_spinLfeVolume->value();
    param.pcmFilter = QDir::fromNativeSeparators(m_editFilter->text().trimmed());
    param.flacCompression = m_spinFlacCompression->value();
    param.wavpackAudio = m_cboWavpackAudio->currentData().toInt();
    param.replayGain = m_chkReplayGain->isChecked();
    param.writeId3 = m_chkWriteId3->isChecked();
    param.id3Version = m_cboId3Version->currentData().toInt();
    param.writeDst = m_chkWriteDst->isChecked();
    param.keepPauses = m_chkKeepPauses->isChecked();
    param.dsfNoPadding = m_chkDsfNoPadding->isChecked();
    param.discLog = m_chkDiscLog->isChecked();
    m_names->getMasks(&param);
    param.outputDir = QDir::fromNativeSeparators(m_editOutputDir->text().trimmed());
    return param;
}

void OutputOptionsWidget::setExample(const DsdPipeParameters &task)
{
    m_names->setExample(task);
}

void OutputOptionsWidget::showPreferredArea(int area)
{
    select(m_cboPreferredArea, area);
    m_more->setRowVisible(0, true);
}

int OutputOptionsWidget::preferredArea() const
{
    return m_cboPreferredArea->currentData().toInt();
}

QString OutputOptionsWidget::problem() const
{
    if (formats() == DSD_FORMAT_NONE)
        return tr("Choose at least one output format.");
    if (m_editOutputDir->text().trimmed().isEmpty())
        return tr("Choose an output folder.");
    return m_names->problem();
}

void OutputOptionsWidget::updateEnabled()
{
    const uint32_t chosen = formats();
    const bool hasPcm = parameters().hasPcm();
    m_cboBitDepth->setEnabled(chosen & (DSD_FORMAT_WAV | DSD_FORMAT_FLAC));
    m_cboWavpackAudio->setEnabled(chosen & DSD_FORMAT_WAVPACK);
    for (QWidget *field : std::initializer_list<QWidget *>{m_cboSampleRate, m_cboQuality,
                                                           m_spinVolume, m_spinLfeVolume, m_editFilter,
                                                           m_btnBrowseFilter})
        field->setEnabled(hasPcm);
    m_spinFlacCompression->setEnabled(chosen & DSD_FORMAT_FLAC);
    m_chkReplayGain->setEnabled(chosen & DSD_FORMAT_FLAC);
    m_chkWriteDst->setEnabled(chosen & (DSD_FORMAT_DSDIFF | DSD_FORMAT_EDIT_MASTER));
    m_chkDsfNoPadding->setEnabled(chosen & DSD_FORMAT_DSF);
    m_chkWriteId3->setEnabled(chosen & (DSD_FORMAT_DSF | DSD_FORMAT_DSDIFF
                                        | DSD_FORMAT_EDIT_MASTER));
    m_cboId3Version->setEnabled(m_chkWriteId3->isEnabled() && m_chkWriteId3->isChecked());
    m_names->setFormats(chosen);
    emit changed();
}

void OutputOptionsWidget::browseOutputDir()
{
    const QString path = QFileDialog::getExistingDirectory(this, tr("Select Output Folder"),
                                                           m_editOutputDir->text());
    if (!path.isEmpty())
        m_editOutputDir->setText(QDir::toNativeSeparators(path));
}

void OutputOptionsWidget::browseFilter()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Select Filter"),
                                                      m_editFilter->text(),
                                                      tr("Filters (*.txt *.fir);;All files (*)"));
    if (!path.isEmpty())
        m_editFilter->setText(QDir::toNativeSeparators(path));
}
