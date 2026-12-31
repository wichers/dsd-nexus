/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "outputoptionswidget.h"

#include <libdsdpipe/dsdpipe.h>

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>

namespace {

/** Setting that says whether a format is on for new tasks */
struct FormatSetting { uint32_t format; const char *key; };
const FormatSetting FORMAT_SETTINGS[] = {
    {DSD_FORMAT_DSF, "options/default_fmt_dsf"},
    {DSD_FORMAT_DSDIFF, "options/default_fmt_dsdiff"},
    {DSD_FORMAT_EDIT_MASTER, "options/default_fmt_editmaster"},
    {DSD_FORMAT_WAV, "options/default_fmt_wav"},
    {DSD_FORMAT_FLAC, "options/default_fmt_flac"},
    {DSD_FORMAT_XML, "options/default_fmt_xml"},
    {DSD_FORMAT_CUE, "options/default_fmt_cue"},
};

void select(QComboBox *box, int value)
{
    const int index = box->findData(value);
    if (index >= 0)
        box->setCurrentIndex(index);
}

} // namespace

OutputOptionsWidget::OutputOptionsWidget(QWidget *parent)
    : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(createFormats());

    auto *options = new QHBoxLayout();
    options->addWidget(createPcmOptions(), 1);
    options->addWidget(createDsdOptions(), 1);
    options->addWidget(createNaming(), 1);
    layout->addLayout(options);

    m_chkKeepPauses = new QCheckBox(tr("Keep pauses between tracks"), this);
    m_chkKeepPauses->setToolTip(tr("Some discs have sound in the pauses, such as applause. A pause "
                                   "becomes the end of the track before it."));
    m_chkDiscLog = new QCheckBox(tr("Write a disc log"), this);
    m_chkDiscLog->setObjectName("discLog");
    m_chkDiscLog->setToolTip(tr("A text file in the album folder that names the tracks that are "
                                "damaged or missing"));
    auto *album = new QHBoxLayout();
    album->addWidget(m_chkKeepPauses, 1);
    album->addWidget(m_chkDiscLog, 1);
    layout->addLayout(album);
    layout->addLayout(createOutputDir());

    const QList<QCheckBox *> checks = findChildren<QCheckBox *>();
    for (QCheckBox *check : checks)
        connect(check, &QCheckBox::toggled, this, &OutputOptionsWidget::updateEnabled);
    const QList<QComboBox *> boxes = findChildren<QComboBox *>();
    for (QComboBox *box : boxes) {
        connect(box, qOverload<int>(&QComboBox::currentIndexChanged),
                this, &OutputOptionsWidget::changed);
    }
    connect(m_editOutputDir, &QLineEdit::textChanged, this, &OutputOptionsWidget::changed);

    setParameters(DsdPipeParameters());
}

QWidget *OutputOptionsWidget::createFormats()
{
    auto *group = new QGroupBox(tr("Output Formats"), this);
    auto *row = new QHBoxLayout(group);

    const auto add = [&](uint32_t format, const QString &name, const QString &toolTip) {
        auto *box = new QCheckBox(name, group);
        box->setToolTip(toolTip);
        row->addWidget(box);
        m_formats.append({format, box});
    };
    add(DSD_FORMAT_DSF, tr("DSF"), tr("DSD audio with tags, one file per track"));
    add(DSD_FORMAT_DSDIFF, tr("DSDIFF"), tr("DSD audio, one file per track"));
    add(DSD_FORMAT_EDIT_MASTER, tr("Edit Master"),
        tr("DSD audio, one DSDIFF file for the whole album with track markers"));
    add(DSD_FORMAT_WAV, tr("WAV"), tr("PCM audio, one file per track"));
    add(DSD_FORMAT_FLAC, tr("FLAC"), tr("Compressed PCM audio with tags, one file per track"));
    add(DSD_FORMAT_XML, tr("XML"), tr("The texts and track list of the album"));
    add(DSD_FORMAT_CUE, tr("CUE"), tr("Cue sheet, for use with an edit master"));
    return group;
}

QWidget *OutputOptionsWidget::createPcmOptions()
{
    m_grpPcm = new QGroupBox(tr("PCM Options (WAV and FLAC)"), this);
    auto *form = new QFormLayout(m_grpPcm);

    m_cboBitDepth = new QComboBox(m_grpPcm);
    m_cboBitDepth->addItem(tr("16-bit"), 16);
    m_cboBitDepth->addItem(tr("24-bit"), 24);
    m_cboBitDepth->addItem(tr("32-bit float (FLAC: 24-bit)"), 32);
    form->addRow(tr("Bit Depth:"), m_cboBitDepth);

    m_cboQuality = new QComboBox(m_grpPcm);
    m_cboQuality->addItem(tr("Fast"), 0);
    m_cboQuality->addItem(tr("Normal"), 1);
    m_cboQuality->addItem(tr("High"), 2);
    m_cboQuality->setItemData(2, tr("Converts with double precision, which takes longer"),
                              Qt::ToolTipRole);
    form->addRow(tr("Quality:"), m_cboQuality);

    m_cboSampleRate = new QComboBox(m_grpPcm);
    m_cboSampleRate->addItem(tr("Automatic"), 0);
    m_cboSampleRate->setObjectName("sampleRate");
    for (const int rate : {44100, 48000, 88200, 96000, 176400, 192000, 352800})
        m_cboSampleRate->addItem(tr("%1 kHz").arg(rate / 1000.0), rate);
    m_cboSampleRate->setItemData(0, tr("88.2 kHz for DSD64, twice that for DSD128, and so on"),
                                 Qt::ToolTipRole);
    form->addRow(tr("Sample Rate:"), m_cboSampleRate);

    m_spinVolume = new QDoubleSpinBox(m_grpPcm);
    m_spinVolume->setObjectName("volume");
    m_spinVolume->setRange(DSDPIPE_PCM_MIN_VOLUME, DSDPIPE_PCM_MAX_VOLUME);
    m_spinVolume->setDecimals(1);
    m_spinVolume->setSingleStep(0.5);
    m_spinVolume->setSuffix(tr(" dB"));
    m_spinVolume->setToolTip(tr("+6 dB gives an SACD the level of a CD, 0 dB keeps the level of the "
                                "source. The disc log names the tracks that become too loud."));
    form->addRow(tr("Volume:"), m_spinVolume);

    m_spinLfeVolume = new QDoubleSpinBox(m_grpPcm);
    m_spinLfeVolume->setObjectName("lfeVolume");
    m_spinLfeVolume->setRange(-DSDPIPE_PCM_MAX_LFE_VOLUME, DSDPIPE_PCM_MAX_LFE_VOLUME);
    m_spinLfeVolume->setDecimals(1);
    m_spinLfeVolume->setSingleStep(0.5);
    m_spinLfeVolume->setSuffix(tr(" dB"));
    m_spinLfeVolume->setToolTip(tr("Extra change for the subwoofer channel of multichannel audio"));
    form->addRow(tr("Subwoofer (LFE):"), m_spinLfeVolume);

    m_editFilter = new QLineEdit(m_grpPcm);
    m_editFilter->setObjectName("filter");
    m_editFilter->setPlaceholderText(tr("Built-in"));
    m_editFilter->setClearButtonEnabled(true);
    m_editFilter->setToolTip(tr("A text file with your own low-pass filter, one FIR coefficient "
                                "per line"));
    auto *browseFilter = new QPushButton(tr("Browse..."), m_grpPcm);
    connect(browseFilter, &QPushButton::clicked, this, &OutputOptionsWidget::browseFilter);
    auto *filter = new QHBoxLayout();
    filter->addWidget(m_editFilter, 1);
    filter->addWidget(browseFilter);
    form->addRow(tr("Filter:"), filter);

    m_spinFlacCompression = new QSpinBox(m_grpPcm);
    m_spinFlacCompression->setRange(0, 8);
    m_spinFlacCompression->setToolTip(tr("Higher is smaller but slower. The sound is the same."));
    form->addRow(tr("FLAC Compression:"), m_spinFlacCompression);

    m_chkReplayGain = new QCheckBox(tr("Write ReplayGain values into FLAC files"), m_grpPcm);
    m_chkReplayGain->setObjectName("replayGain");
    m_chkReplayGain->setToolTip(tr("Players use them to play all albums equally loud. The audio "
                                   "does not change."));
    form->addRow(m_chkReplayGain);
    return m_grpPcm;
}

QWidget *OutputOptionsWidget::createDsdOptions()
{
    auto *group = new QGroupBox(tr("DSD Options"), this);
    auto *layout = new QVBoxLayout(group);
    m_chkWriteId3 = new QCheckBox(tr("Write ID3 tags"), group);
    m_chkWriteDst = new QCheckBox(tr("Keep DST compression"), group);
    m_chkWriteDst->setToolTip(tr("Makes DSDIFF files and edit masters smaller, but not every "
                                 "player can play them."));
    m_cboId3Version = new QComboBox(group);
    m_cboId3Version->setObjectName("id3Version");
    m_cboId3Version->addItem(tr("ID3v2.3"), 3);
    m_cboId3Version->addItem(tr("ID3v2.4"), 4);
    m_cboId3Version->setToolTip(tr("More players can read ID3v2.3. ID3v2.4 has a few more texts."));
    auto *id3 = new QHBoxLayout();
    id3->addWidget(m_chkWriteId3, 1);
    id3->addWidget(m_cboId3Version);
    layout->addLayout(id3);
    layout->addWidget(m_chkWriteDst);
    m_chkDsfNoPadding = new QCheckBox(tr("No padding between DSF tracks"), group);
    m_chkDsfNoPadding->setToolTip(tr("For players that click between tracks. The last milliseconds "
                                     "of a track move to the start of the next one."));
    layout->addWidget(m_chkDsfNoPadding);
    layout->addStretch();
    return group;
}

QWidget *OutputOptionsWidget::createNaming()
{
    auto *group = new QGroupBox(tr("Naming"), this);
    auto *form = new QFormLayout(group);

    m_cboTrackFormat = new QComboBox(group);
    m_cboTrackFormat->addItem(tr("Number only"), 0);
    m_cboTrackFormat->addItem(tr("Number - Title"), 1);
    m_cboTrackFormat->addItem(tr("Number - Artist - Title"), 2);
    form->addRow(tr("Track:"), m_cboTrackFormat);

    m_cboAlbumFormat = new QComboBox(group);
    m_cboAlbumFormat->addItem(tr("Title only"), 0);
    m_cboAlbumFormat->addItem(tr("Artist - Title"), 1);
    form->addRow(tr("Album folder:"), m_cboAlbumFormat);
    return group;
}

QLayout *OutputOptionsWidget::createOutputDir()
{
    auto *row = new QHBoxLayout();
    m_editOutputDir = new QLineEdit(this);
    m_editOutputDir->setPlaceholderText(tr("Every album gets a folder of its own in here"));
    auto *label = new QLabel(tr("&Output folder:"), this);
    label->setBuddy(m_editOutputDir);
    auto *browse = new QPushButton(tr("Browse..."), this);
    connect(browse, &QPushButton::clicked, this, &OutputOptionsWidget::browseOutputDir);
    row->addWidget(label);
    row->addWidget(m_editOutputDir, 1);
    row->addWidget(browse);
    return row;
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
    m_chkReplayGain->setChecked(param.replayGain);
    m_chkWriteId3->setChecked(param.writeId3);
    select(m_cboId3Version, param.id3Version);
    m_chkWriteDst->setChecked(param.writeDst);
    m_chkKeepPauses->setChecked(param.keepPauses);
    m_chkDsfNoPadding->setChecked(param.dsfNoPadding);
    m_chkDiscLog->setChecked(param.discLog);
    select(m_cboTrackFormat, param.trackFormat);
    select(m_cboAlbumFormat, param.albumFormat);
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
    param.replayGain = m_chkReplayGain->isChecked();
    param.writeId3 = m_chkWriteId3->isChecked();
    param.id3Version = m_cboId3Version->currentData().toInt();
    param.writeDst = m_chkWriteDst->isChecked();
    param.keepPauses = m_chkKeepPauses->isChecked();
    param.dsfNoPadding = m_chkDsfNoPadding->isChecked();
    param.discLog = m_chkDiscLog->isChecked();
    param.trackFormat = m_cboTrackFormat->currentData().toInt();
    param.albumFormat = m_cboAlbumFormat->currentData().toInt();
    param.outputDir = QDir::fromNativeSeparators(m_editOutputDir->text().trimmed());
    return param;
}

QString OutputOptionsWidget::problem() const
{
    if (formats() == DSD_FORMAT_NONE)
        return tr("Choose at least one output format.");
    if (m_editOutputDir->text().trimmed().isEmpty())
        return tr("Choose an output folder.");
    return QString();
}

void OutputOptionsWidget::updateEnabled()
{
    const uint32_t chosen = formats();
    m_grpPcm->setEnabled(chosen & (DSD_FORMAT_WAV | DSD_FORMAT_FLAC));
    m_spinFlacCompression->setEnabled(chosen & DSD_FORMAT_FLAC);
    m_chkReplayGain->setEnabled(chosen & DSD_FORMAT_FLAC);
    m_chkWriteDst->setEnabled(chosen & (DSD_FORMAT_DSDIFF | DSD_FORMAT_EDIT_MASTER));
    m_chkDsfNoPadding->setEnabled(chosen & DSD_FORMAT_DSF);
    m_chkWriteId3->setEnabled(chosen & (DSD_FORMAT_DSF | DSD_FORMAT_DSDIFF
                                        | DSD_FORMAT_EDIT_MASTER));
    m_cboId3Version->setEnabled(m_chkWriteId3->isEnabled() && m_chkWriteId3->isChecked());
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

/* === Options of the program === */

DsdPipeParameters OutputOptionsWidget::defaults()
{
    QSettings settings;
    DsdPipeParameters param;

    for (const FormatSetting &entry : FORMAT_SETTINGS) {
        if (settings.value(entry.key, entry.format == DSD_FORMAT_DSF).toBool())
            param.outputFormats |= entry.format;
    }
    param.pcmBitDepth = settings.value("options/default_pcm_bitdepth", param.pcmBitDepth).toInt();
    param.pcmQuality = settings.value("options/default_pcm_quality", param.pcmQuality).toInt();
    param.pcmSampleRate = settings.value("options/default_pcm_samplerate",
                                         param.pcmSampleRate).toInt();
    param.pcmVolume = settings.value("options/default_pcm_volume", param.pcmVolume).toDouble();
    param.pcmLfeVolume = settings.value("options/default_pcm_lfe_volume",
                                        param.pcmLfeVolume).toDouble();
    param.pcmFilter = settings.value("options/default_pcm_filter", param.pcmFilter).toString();
    param.replayGain = settings.value("options/default_replaygain", param.replayGain).toBool();
    param.flacCompression = settings.value("options/default_flac_compression",
                                           param.flacCompression).toInt();
    param.writeId3 = settings.value("options/default_write_id3", param.writeId3).toBool();
    param.id3Version = settings.value("options/default_id3_version", param.id3Version).toInt();
    param.writeDst = settings.value("options/default_write_dst", param.writeDst).toBool();
    param.keepPauses = settings.value("options/default_keep_pauses", param.keepPauses).toBool();
    param.dsfNoPadding = settings.value("options/default_dsf_no_padding",
                                        param.dsfNoPadding).toBool();
    param.discLog = settings.value("options/default_disc_log", param.discLog).toBool();
    param.trackFormat = settings.value("options/default_track_format", param.trackFormat).toInt();
    param.albumFormat = settings.value("options/default_album_format", param.albumFormat).toInt();
    param.outputDir = settings.value("options/default_output_dir",
                                     QStandardPaths::writableLocation(
                                         QStandardPaths::MusicLocation)).toString();
    return param;
}

void OutputOptionsWidget::saveDefaults(const DsdPipeParameters &param)
{
    QSettings settings;
    for (const FormatSetting &entry : FORMAT_SETTINGS)
        settings.setValue(entry.key, (param.outputFormats & entry.format) != 0);
    settings.setValue("options/default_pcm_bitdepth", param.pcmBitDepth);
    settings.setValue("options/default_pcm_quality", param.pcmQuality);
    settings.setValue("options/default_pcm_samplerate", param.pcmSampleRate);
    settings.setValue("options/default_pcm_volume", param.pcmVolume);
    settings.setValue("options/default_pcm_lfe_volume", param.pcmLfeVolume);
    settings.setValue("options/default_pcm_filter", param.pcmFilter);
    settings.setValue("options/default_replaygain", param.replayGain);
    settings.setValue("options/default_flac_compression", param.flacCompression);
    settings.setValue("options/default_write_id3", param.writeId3);
    settings.setValue("options/default_id3_version", param.id3Version);
    settings.setValue("options/default_write_dst", param.writeDst);
    settings.setValue("options/default_keep_pauses", param.keepPauses);
    settings.setValue("options/default_dsf_no_padding", param.dsfNoPadding);
    settings.setValue("options/default_disc_log", param.discLog);
    settings.setValue("options/default_track_format", param.trackFormat);
    settings.setValue("options/default_album_format", param.albumFormat);
    settings.setValue("options/default_output_dir", param.outputDir);
}
