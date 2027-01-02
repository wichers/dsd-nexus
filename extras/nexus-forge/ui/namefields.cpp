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

#include "namefields.h"

#include "textline.h"

extern "C" {
#include <libsautil/mem.h>
}

#include <QDir>
#include <QEvent>
#include <QFormLayout>
#include <QGridLayout>
#include <QLineEdit>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

constexpr int BUTTONS_PER_ROW = 5;

const struct { uint32_t format; const char *extension; } TRACK_FILES[] = {
    {DSD_FORMAT_DSF, ".dsf"}, {DSD_FORMAT_DSDIFF, ".dff"}, {DSD_FORMAT_WAV, ".wav"}, {DSD_FORMAT_FLAC, ".flac"},
    {DSD_FORMAT_WAVPACK, ".wv"},
};

/** Only for variables whose name does not tell enough */
QString explanationOf(const QString &variable)
{
    if (variable == QLatin1String("disc"))
        return NameFields::tr("Number of the disc in a set. Empty for an album of one disc.");
    if (variable == QLatin1String("area"))
        return NameFields::tr("Stereo or Multi-channel");
    if (variable == QLatin1String("artist"))
        return NameFields::tr("Performer of the track, or the artist of the album if there is none");
    return QString();
}

} // namespace

QString NameFields::Field::text() const
{
    const QString own = edit->text().trimmed();
    return own.isEmpty() ? standard : own;
}

NameFields::NameFields(QWidget *parent)
    : QWidget(parent)
    , m_form(new QFormLayout(this))
{
    m_form->setContentsMargins(0, 0, 0, 0);
    m_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    addField(DSDPIPE_NAME_ALBUM_FOLDER, tr("Album folder"), DSDPIPE_DEFAULT_ALBUM_MASK,
             &DsdPipeParameters::albumMask);
    addField(DSDPIPE_NAME_TRACK, tr("Track names"), DSDPIPE_DEFAULT_TRACK_MASK,
             &DsdPipeParameters::trackMask);
    addField(DSDPIPE_NAME_EDIT_MASTER, tr("Edit Master"), DSDPIPE_DEFAULT_EDIT_MASTER_MASK,
             &DsdPipeParameters::editMasterMask);
    m_fields.at(0).edit->setObjectName("albumMask");
    m_fields.at(0).edit->setToolTip(tr("/ makes a folder in a folder."));
    m_fields.at(1).edit->setObjectName("trackMask");
    m_fields.at(2).edit->setObjectName("editMasterMask");
    m_fields.at(2).edit->setToolTip(tr("Also names the CUE sheet, the XML file and the disc log."));
    m_form->addRow(tr("Variables"), createButtons());
    setActive(0);
    setExample(DsdPipeParameters());
}

void NameFields::addField(dsdpipe_name_type_t type, const QString &name, const char *standard,
                          QString DsdPipeParameters::*mask)
{
    auto *edit = new QLineEdit(this);
    edit->setPlaceholderText(QString::fromUtf8(standard));
    edit->setAccessibleName(name);
    edit->installEventFilter(this);
    auto *example = new TextLine(this, Tone::Muted);
    example->setMinimumHeight(example->fontMetrics().height());     /* Also while it is empty */
    auto *column = new QVBoxLayout();
    column->setSpacing(3);
    column->addWidget(edit);
    column->addWidget(example);
    m_form->addRow(name, column);
    m_fields.append({type, name, QString::fromUtf8(standard), mask, edit, example});
    connect(edit, &QLineEdit::textChanged, this, [this] {
        refresh();
        emit changed();
    });
}

QLayout *NameFields::createButtons()
{
    auto *grid = new QGridLayout();
    grid->setSpacing(4);
    bool isTrackOnly = false;
    for (size_t i = 0; const char *name = dsdpipe_get_name_variable(i, &isTrackOnly); ++i) {
        const QString variable = QString::fromLatin1(name);
        auto *button = new QToolButton(this);
        button->setText(variable);
        button->setToolTip(explanationOf(variable));
        button->setFocusPolicy(Qt::NoFocus);        /* The cursor stays in the field */
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(button, &QToolButton::clicked, this, [this, variable] { insertVariable(variable); });
        grid->addWidget(button, static_cast<int>(i) / BUTTONS_PER_ROW, static_cast<int>(i) % BUTTONS_PER_ROW);
        m_buttons.append({button, isTrackOnly});
    }
    return grid;
}

bool NameFields::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::FocusIn) {
        for (int i = 0; i < m_fields.size(); ++i) {
            if (m_fields.at(i).edit == watched)
                setActive(i);
        }
    }
    return QWidget::eventFilter(watched, event);
}

void NameFields::setActive(int field)
{
    m_active = field;
    for (const VariableButton &entry : std::as_const(m_buttons))
        entry.button->setEnabled(!entry.isTrackOnly || m_fields.at(field).type == DSDPIPE_NAME_TRACK);
}

void NameFields::insertVariable(const QString &name)
{
    QLineEdit *edit = m_fields.at(m_active).edit;
    edit->insert(QLatin1Char('%') + name + QLatin1Char('%'));
    edit->setFocus();
}

void NameFields::setMasks(const DsdPipeParameters &param)
{
    for (const Field &field : std::as_const(m_fields))
        field.edit->setText(param.*field.mask);
}

void NameFields::getMasks(DsdPipeParameters *param) const
{
    for (const Field &field : m_fields)
        param->*field.mask = field.text();
}

void NameFields::setExample(const DsdPipeParameters &task)
{
    m_disc = task.disc;
    m_track = TrackInfo();
    if (const AreaInfo *area = task.area()) {
        m_area = *area;
        for (const TrackInfo &track : area->tracks) {
            if (m_track.number == 0 && task.isTrackSelected(track.number))
                m_track = track;
        }
    } else {
        m_disc.title = tr("Album");
        m_disc.artist = tr("Artist");
        m_disc.label = tr("Label");
        m_disc.genre = tr("Classical");
        m_disc.catalogNumber = QStringLiteral("SACD-0001");
        m_disc.released = QStringLiteral("2004");
        m_track.number = 1;
        m_track.title = tr("Title");
        m_track.performer = m_disc.artist;
        m_area.channels = 2;
        m_area.tracks = {m_track};
    }
    refresh();
}

void NameFields::setFormats(uint32_t formats)
{
    m_trackExtension.clear();
    for (const auto &file : TRACK_FILES) {
        if (m_trackExtension.isEmpty() && (formats & file.format))
            m_trackExtension = QString::fromLatin1(file.extension);
    }
    refresh();
}

QString NameFields::exampleOf(const Field &field) const
{
    const auto copyOf = [](const QString &text) { return sa_strdup(text.toUtf8().constData()); };
    dsdpipe_metadata_t metadata;
    dsdpipe_metadata_init(&metadata);
    metadata.album_title = copyOf(m_disc.title);
    metadata.album_artist = copyOf(m_disc.artist);
    metadata.album_publisher = copyOf(m_disc.label);
    metadata.catalog_number = copyOf(m_disc.catalogNumber);
    metadata.genre = copyOf(m_disc.genre);
    metadata.year = static_cast<uint16_t>(m_disc.released.left(4).toUInt());
    metadata.disc_number = static_cast<uint16_t>(m_disc.discNumber);
    metadata.disc_total = static_cast<uint16_t>(m_disc.discTotal);
    if (field.type == DSDPIPE_NAME_TRACK) {
        metadata.track_title = copyOf(m_track.title);
        metadata.track_performer = copyOf(m_track.performer);
        metadata.track_composer = copyOf(m_track.composer);
        metadata.track_songwriter = copyOf(m_track.songwriter);
        qstrncpy(metadata.isrc, m_track.isrc.toLatin1().constData(), sizeof(metadata.isrc));
        metadata.track_number = static_cast<uint8_t>(m_track.number);
        metadata.track_total = static_cast<uint8_t>(m_area.tracks.size());
    }
    dsdpipe_format_t format = {};
    format.channel_count = static_cast<uint16_t>(m_area.channels);

    char *text = dsdpipe_make_name(field.type, field.text().toUtf8().constData(), &metadata,
                                   dsdpipe_get_area_name(&format));
    const QString name = QString::fromUtf8(text);
    sa_free(text);
    dsdpipe_metadata_free(&metadata);

    if (name.isEmpty())
        return name;
    switch (field.type) {
    case DSDPIPE_NAME_TRACK:       return name + m_trackExtension;
    case DSDPIPE_NAME_EDIT_MASTER: return name + QStringLiteral(".dff");
    default:                       return QDir::toNativeSeparators(name);
    }
}

QString NameFields::problemOf(const Field &field) const
{
    char name[64];
    const dsdpipe_mask_problem_t problem = dsdpipe_check_name_mask(
        field.type, field.text().toUtf8().constData(), name, sizeof(name));
    const QString variable = QLatin1Char('%') + QString::fromUtf8(name) + QLatin1Char('%');
    switch (problem) {
    case DSDPIPE_MASK_OK:
        return QString();
    case DSDPIPE_MASK_EMPTY:
        return tr("%1: nothing in it gives a name.").arg(field.name);
    case DSDPIPE_MASK_TOO_LONG:
        return tr("%1: this is too long.").arg(field.name);
    case DSDPIPE_MASK_UNKNOWN_VARIABLE:
        return tr("%1: %2 is not a variable.").arg(field.name, variable);
    case DSDPIPE_MASK_TRACK_VARIABLE:
        return tr("%1: %2 is only for the names of tracks.").arg(field.name, variable);
    case DSDPIPE_MASK_NO_TRACK:
        return tr("%1: %2 is missing, so tracks could get the same name.")
            .arg(field.name, QStringLiteral("%track%"));
    case DSDPIPE_MASK_HAS_FOLDER:
        return tr("%1: only the album folder can have / or \\.").arg(field.name);
    }
    return QString();
}

QString NameFields::problem() const
{
    for (const Field &field : m_fields) {
        const QString text = problemOf(field);
        if (!text.isEmpty())
            return text;
    }
    return QString();
}

void NameFields::refresh()
{
    for (const Field &field : std::as_const(m_fields))
        field.example->setText(exampleOf(field));
}
