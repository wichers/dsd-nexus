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

#include "discsource.h"

#include <libsacd/sacd.h>

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QSettings>
#include <QWaitCondition>

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(DiscSource)
};

const QString RECENT_KEY = QStringLiteral("extract/recent_sources");

/** For a player to notice that it has to close its source */
constexpr int LISTENING_WAIT_MS = 5000;

struct Claims {
    QMutex mutex;
    QWaitCondition released;
    QHash<QString, DiscSource::Use> sources;
};

Claims &claims()
{
    static Claims instance;
    return instance;
}

} // namespace

void DiscSource::ReaderCloser::operator()(sacd_t *reader) const
{
    sacd_destroy(reader);
}

bool DiscSource::isDisc(const QString &source)
{
    return sacd_get_source_type(source.toUtf8().constData()) != SACD_SOURCE_FILE;
}

QString DiscSource::name(const QString &source)
{
    return isDisc(source) ? source : QFileInfo(source).fileName();
}

QString DiscSource::exampleDrive()
{
#ifdef Q_OS_WIN
    return QStringLiteral("D:");
#else
    return QStringLiteral("/dev/sr0");
#endif
}

QString DiscSource::open(const QString &source, Reader &reader)
{
    reader.reset(sacd_create());
    if (!reader)
        return Text::tr("Not enough memory.");
    if (sacd_init(reader.get(), source.toUtf8().constData(), 1, 1) != SACD_OK) {
        return Text::tr("No SACD could be opened at \"%1\".\n"
                        "Check that the device path or network address is correct.")
            .arg(source);
    }
    return QString();
}

QStringList DiscSource::recent()
{
    return QSettings().value(RECENT_KEY).toStringList();
}

void DiscSource::remember(const QString &source)
{
    QStringList sources = recent();
    sources.removeAll(source);
    sources.prepend(source);
    QSettings().setValue(RECENT_KEY, sources.mid(0, MAX_RECENT));
}

bool DiscSource::isAtWork(const QString &source)
{
    const QMutexLocker locker(&claims().mutex);
    return claims().sources.value(source, Use::Listening) == Use::Work;
}

/* === Claim === */

DiscSource::Claim::Claim(const QString &source, Use use)
    : m_refused(false)
{
    if (!isDisc(source))
        return;
    Claims &all = claims();
    const QMutexLocker locker(&all.mutex);
    QDeadlineTimer deadline(LISTENING_WAIT_MS);
    while (use == Use::Work && all.sources.value(source, Use::Work) == Use::Listening) {
        if (!all.released.wait(&all.mutex, deadline))
            break;
    }
    m_refused = all.sources.contains(source);
    if (!m_refused) {
        all.sources.insert(source, use);
        m_source = source;
    }
}

DiscSource::Claim::~Claim()
{
    const QMutexLocker locker(&claims().mutex);
    if (claims().sources.remove(m_source) > 0)
        claims().released.wakeAll();
}

QString DiscSource::Claim::refusal() const
{
    return m_refused ? Text::tr("The disc is in use by a conversion or a copy. "
                                "Try again when that has ended.")
                     : QString();
}
