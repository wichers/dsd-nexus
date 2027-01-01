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

#ifndef DISCSOURCE_H
#define DISCSOURCE_H

#include <QString>
#include <QStringList>

#include <memory>

struct sacd_s;

/** @brief Sources of an SACD: drives and servers, which hold one disc, and image files */
namespace DiscSource {

/** @brief Closes the input too */
struct ReaderCloser {
    void operator()(struct sacd_s *reader) const;
};
using Reader = std::unique_ptr<struct sacd_s, ReaderCloser>;

/** @brief Whether this is a drive or the address of a server, not a file */
bool isDisc(const QString &source);

/** @brief Short name for lists and messages */
QString name(const QString &source);

/** @brief A drive of this system, as an example for the user */
QString exampleDrive();

/** @brief Open a drive, server or image; returns an error message, empty on success */
QString open(const QString &source, Reader &reader);

/** @brief Length of the list that recent() returns */
constexpr int MAX_RECENT = 5;

/** @brief The last sources that worked, newest first */
QStringList recent();
void remember(const QString &source);

/** @brief What a drive or server is used for */
enum class Use { Work, Listening };

/** @brief Whether something reads, converts or copies the disc now */
bool isAtWork(const QString &source);

/**
 * @brief The right to use a drive or server until the end of the scope
 *
 * They cannot handle two readers: the second one unlocks the drive again while
 * the first one reads. Declare the claim before the reader, so that the reader
 * is closed first. Files are always granted.
 *
 * Work goes before listening. It waits a moment for a player to close the source, so it belongs on
 * a worker thread; the player has to be told before. Listening never waits.
 */
class Claim
{
public:
    explicit Claim(const QString &source, Use use = Use::Work);
    ~Claim();

    /** @brief Why the source cannot be used now, or empty */
    QString refusal() const;

private:
    Q_DISABLE_COPY(Claim)

    QString m_source;       ///< Empty if there is nothing to release
    bool m_refused;
};

} // namespace DiscSource

#endif // DISCSOURCE_H
