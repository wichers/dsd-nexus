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

#include "source.h"

#include <QCoreApplication>
#include <QFileInfo>

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(Source)
};

dsdpipe_source_type_t typeOf(const QString &path)
{
    const QString extension = QFileInfo(path).suffix().toLower();
    if (extension == QLatin1String("iso"))
        return DSDPIPE_SOURCE_SACD;
    if (extension == QLatin1String("dsf"))
        return DSDPIPE_SOURCE_DSF;
    if (extension == QLatin1String("dff") || extension == QLatin1String("dsdiff"))
        return DSDPIPE_SOURCE_DSDIFF;
    return DSDPIPE_SOURCE_NONE;
}

} // namespace

QStringList Source::extensions()
{
    return {QStringLiteral("iso"), QStringLiteral("dsf"), QStringLiteral("dff"),
            QStringLiteral("dsdiff")};
}

bool Source::isSupported(const QString &path)
{
    return typeOf(path) != DSDPIPE_SOURCE_NONE;
}

Source::Pipe Source::create(QString *error)
{
    Pipe pipe(dsdpipe_create(), &dsdpipe_destroy);
    if (!pipe)
        *error = Text::tr("Not enough memory.");
    return pipe;
}

QString Source::setFile(dsdpipe_t *pipe, const QString &path, dsdpipe_channel_type_t area)
{
    const QByteArray name = path.toUtf8();
    int result = DSDPIPE_ERROR_UNSUPPORTED;
    switch (typeOf(path)) {
    case DSDPIPE_SOURCE_SACD:
        result = dsdpipe_set_source_sacd(pipe, name.constData(), area);
        break;
    case DSDPIPE_SOURCE_DSF:
        result = dsdpipe_set_source_dsf(pipe, name.constData());
        break;
    case DSDPIPE_SOURCE_DSDIFF:
        result = dsdpipe_set_source_dsdiff(pipe, name.constData());
        break;
    default:
        return Text::tr("This is not an SACD image, DSF or DSDIFF file.");
    }
    if (result == DSDPIPE_OK)
        result = dsdpipe_set_keep_pauses(pipe, true);
    return result == DSDPIPE_OK ? QString() : errorText(pipe, result);
}

Source::Pipe Source::open(const QString &path, dsdpipe_channel_type_t area, QString *error)
{
    Pipe pipe = create(error);
    if (pipe) {
        *error = setFile(pipe.get(), path, area);
        if (!error->isEmpty())
            pipe.reset();
    }
    return pipe;
}

QString Source::errorText(dsdpipe_t *pipe, int result)
{
    const QString message = QString::fromUtf8(dsdpipe_get_error_message(pipe));
    if (!message.isEmpty())
        return message;
    return QString::fromUtf8(dsdpipe_error_string(static_cast<dsdpipe_error_t>(result)));
}
