/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "discsource.h"
#include "services/constants.h"

#include <libsacd/sacd.h>

#include <QCoreApplication>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QSet>
#include <QSettings>

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(DiscSource)
};

const QString RECENT_KEY = QStringLiteral("extract/recent_sources");

struct Claims {
    QMutex mutex;
    QSet<QString> sources;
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
    QSettings().setValue(RECENT_KEY, sources.mid(0, Constants::getInteger("NumRecentPaths")));
}

/* === Claim === */

DiscSource::Claim::Claim(const QString &source)
    : m_refused(false)
{
    if (!isDisc(source))
        return;
    QMutexLocker locker(&claims().mutex);
    m_refused = claims().sources.contains(source);
    if (!m_refused) {
        claims().sources.insert(source);
        m_source = source;
    }
}

DiscSource::Claim::~Claim()
{
    QMutexLocker locker(&claims().mutex);
    claims().sources.remove(m_source);
}

QString DiscSource::Claim::refusal() const
{
    return m_refused ? Text::tr("The disc is in use by a conversion, a copy or another window. "
                                "Try again when that has ended.")
                     : QString();
}
