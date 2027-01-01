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


#include "fixtures.h"
#include "pipeline/conversionqueue.h"
#include "services/applog.h"

extern "C" {
#include <libsautil/log.h>
}

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalSpy>
#include <QTest>

using namespace Fixtures;

class TestAppLog : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        m_dir.reset(new QTemporaryDir);
        useSettings(*m_dir);
    }
    void cleanup() { AppLog::close(); }
    void receivesAllMessages();
    void keepsEarlierRuns();
    void renamesLargeFile();
    void hasFailedConversions();
    void worksWithoutFile();

private:
    QScopedPointer<QTemporaryDir> m_dir;

    static QByteArray contents(const QString &path)
    {
        QFile file(path);
        /* As text, because the lines end with a carriage return too on Windows */
        return file.open(QIODevice::ReadOnly | QIODevice::Text) ? file.readAll() : QByteArray();
    }

    static void write(const QString &path, const QByteArray &data)
    {
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(data), data.size());
    }

    static QString oldPath()
    {
        return QFileInfo(AppLog::path()).dir().filePath("nexus-forge.old.log");
    }
};

/** Also in a folder that does not exist yet, as at the first start */
void TestAppLog::receivesAllMessages()
{
    QCOMPARE(QFileInfo(AppLog::path()).path(), QFileInfo(QSettings().fileName()).path());
    AppLog::open();
    QTest::ignoreMessage(QtWarningMsg, "from Qt 100%s");
    qWarning("from Qt 100%%s");
    sa_log(nullptr, SA_LOG_VERBOSE, "from a library\n");
    AppLog::error(QStringLiteral("from a window"));

    const QByteArray log = contents(AppLog::path());
    QVERIFY(log.contains("Nexus Forge "));
    QVERIFY(log.contains("[warning] from Qt 100%s\n"));
    QVERIFY(log.contains("[verbose] from a library\n"));
    QVERIFY(log.contains("[error] from a window\n"));
}

void TestAppLog::keepsEarlierRuns()
{
    write(AppLog::path(), "earlier\n");
    AppLog::open();
    QVERIFY(contents(AppLog::path()).startsWith("earlier\n"));
    QVERIFY(!QFile::exists(oldPath()));
}

void TestAppLog::renamesLargeFile()
{
    const QByteArray large(1024 * 1024 + 1, 'x');
    write(AppLog::path(), large);
    write(oldPath(), "even older");
    AppLog::open();
    QVERIFY(contents(oldPath()) == large);
    QVERIFY(QFileInfo(AppLog::path()).size() < 1000);
}

void TestAppLog::hasFailedConversions()
{
    const DsdPipeParameters param = task(*m_dir, writeDisc(*m_dir, "gone.iso"), DSD_FORMAT_DSF);
    QVERIFY(QFile::remove(param.source));
    AppLog::open();
    ConversionQueue queue;
    queue.add({param});
    QSignalSpy stopped(&queue, &ConversionQueue::stopped);
    queue.start();
    QVERIFY(stopped.count() == 1 || stopped.wait(60000));
    QCOMPARE(queue.countOf(ConversionTask::Failed), 1);
    QVERIFY(contents(AppLog::path()).contains("gone.iso failed: "));
}

void TestAppLog::worksWithoutFile()
{
    QVERIFY(QDir().mkpath(AppLog::path())); /* a folder in the place of the file */
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("log file cannot be opened"));
    AppLog::open();
    AppLog::error(QStringLiteral("nowhere to go"));
}

QTEST_MAIN(TestAppLog)
#include "test_applog.moc"
