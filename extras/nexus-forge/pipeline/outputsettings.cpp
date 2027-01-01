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

#include "outputsettings.h"

#include <libdsdpipe/dsdpipe.h>

#include <QSettings>
#include <QStandardPaths>

namespace {

/** Setting that says whether a format is on */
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

const QString AREA_KEY = QStringLiteral("options/default_channel_type");

/** Calls visit(key, value) for every setting except the formats */
template<typename Parameters, typename Visitor>
void visitSettings(Parameters &param, Visitor visit)
{
    visit("options/default_pcm_bitdepth", param.pcmBitDepth);
    visit("options/default_pcm_quality", param.pcmQuality);
    visit("options/default_pcm_samplerate", param.pcmSampleRate);
    visit("options/default_pcm_volume", param.pcmVolume);
    visit("options/default_pcm_lfe_volume", param.pcmLfeVolume);
    visit("options/default_pcm_filter", param.pcmFilter);
    visit("options/default_replaygain", param.replayGain);
    visit("options/default_flac_compression", param.flacCompression);
    visit("options/default_write_id3", param.writeId3);
    visit("options/default_id3_version", param.id3Version);
    visit("options/default_write_dst", param.writeDst);
    visit("options/default_keep_pauses", param.keepPauses);
    visit("options/default_dsf_no_padding", param.dsfNoPadding);
    visit("options/default_disc_log", param.discLog);
    visit("options/default_track_format", param.trackFormat);
    visit("options/default_album_format", param.albumFormat);
    visit("options/default_output_dir", param.outputDir);
}

} // namespace

DsdPipeParameters OutputSettings::load()
{
    const QSettings settings;
    DsdPipeParameters param;
    param.outputDir = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    for (const FormatSetting &entry : FORMAT_SETTINGS) {
        if (settings.value(entry.key, entry.format == DSD_FORMAT_DSF).toBool())
            param.outputFormats |= entry.format;
    }
    visitSettings(param, [&settings](const char *key, auto &value) {
        value = settings.value(key, value).template value<std::decay_t<decltype(value)>>();
    });
    return param;
}

void OutputSettings::save(const DsdPipeParameters &param)
{
    QSettings settings;
    for (const FormatSetting &entry : FORMAT_SETTINGS)
        settings.setValue(entry.key, (param.outputFormats & entry.format) != 0);
    visitSettings(param, [&settings](const char *key, const auto &value) {
        settings.setValue(key, value);
    });
}

int OutputSettings::preferredArea()
{
    return QSettings().value(AREA_KEY, int(DSDPIPE_CHANNEL_STEREO)).toInt();
}

void OutputSettings::setPreferredArea(int channelType)
{
    QSettings().setValue(AREA_KEY, channelType);
}
