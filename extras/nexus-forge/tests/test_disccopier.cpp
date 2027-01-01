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
#include "pipeline/disccopier.h"
#include "pipeline/discsource.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QSignalSpy>
#include <QTest>

#include <optional>

using namespace Fixtures;

class TestDiscCopier : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        m_dir.reset(new QTemporaryDir);
        useSettings(*m_dir);
        QDir(m_dir->path()).mkdir("copies");
        m_source = writeDisc(*m_dir, "disc.iso");
        m_copy = m_dir->filePath("copies/copy.iso");
    }
    void suggestsName();
    void copies();
    void canBeReadWhileItCopies();
    void cancels();
    void cancelsTooLate();
    void reportsFailure();
    void replacesFile();

private:
    QScopedPointer<QTemporaryDir> m_dir;
    QString m_source;
    QString m_copy;

    QStringList copiesDir() const
    {
        return QDir(m_dir->filePath("copies")).entryList(QDir::Files | QDir::Hidden);
    }
    /** The result, or nothing if there is none in time */
    static std::optional<ExtractWorker::Result> resultOf(DiscCopier &copier, const QString &source,
                                                         const QString &path)
    {
        std::optional<ExtractWorker::Result> result;
        QObject context;
        connect(&copier, &DiscCopier::finished, &context,
                [&](ExtractWorker::Result value) { result = value; });
        copier.start(source, path);
        (void)QTest::qWaitFor([&] { return result.has_value(); }, 60000);
        return result;
    }
};

void TestDiscCopier::suggestsName()
{
    QString error;
    const DiscInfo disc = DiscInfo::read(m_source, &error);
    DiscCopier copier;
    QCOMPARE(resultOf(copier, m_source, m_copy), ExtractWorker::Succeeded);

    /* In the folder of the last copy */
    const QFileInfo suggested(DiscCopier::suggestedPath(disc));
    QCOMPARE(suggested.path(), m_dir->filePath("copies"));
    QVERIFY(suggested.fileName().contains("Test album"));
    QCOMPARE(suggested.suffix(), QString("iso"));
}

void TestDiscCopier::copies()
{
    DiscCopier copier;
    QSignalSpy progress(&copier, &DiscCopier::progressChanged);
    QVERIFY(!copier.isCopying());
    copier.start(m_source, m_copy);
    QVERIFY(copier.isCopying());
    QCOMPARE(copier.path(), m_copy);
    QTRY_VERIFY(!copier.isCopying());
    QVERIFY(progress.count() > 0);
    QCOMPARE(copier.progress().percent(), 100.0);
    QCOMPARE(copier.progress().bytesDone, quint64(QFileInfo(m_source).size()));
    QVERIFY(contentsOf(m_copy) == contentsOf(m_source));
}

void TestDiscCopier::canBeReadWhileItCopies()
{
    DiscCopier copier;
    bool isCopying = false;
    std::shared_ptr<DiscCopy> copy;
    connect(&copier, &DiscCopier::started, this, [&](const std::shared_ptr<DiscCopy> &started) {
        copy = started;
        isCopying = copier.isCopying();
    });
    QCOMPARE(resultOf(copier, m_source, m_copy), ExtractWorker::Succeeded);
    QVERIFY(copy);
    QVERIFY(isCopying);
    QCOMPARE(copy->wait(0), SACD_COPY_COMPLETE);
    QVERIFY(copy->failure().isEmpty());
}

void TestDiscCopier::cancels()
{
    DiscCopier copier;
    QSignalSpy started(&copier, &DiscCopier::started);
    QSignalSpy finished(&copier, &DiscCopier::finished);
    copier.start(m_source, m_copy);
    copier.cancel();
    QVERIFY(copier.isCancelling());
    QTRY_COMPARE(finished.count(), 1);
    QCOMPARE(finished.first().first().value<ExtractWorker::Result>(), ExtractWorker::Cancelled);
    QVERIFY(finished.first().at(1).toString().isEmpty());
    QCOMPARE(started.count(), 0);
    QVERIFY(copiesDir().isEmpty());

    /* Closing the program during a copy */
    copier.start(m_source, m_copy);
}

void TestDiscCopier::cancelsTooLate()
{
    ExtractWorker worker;
    bool wasComplete = false;
    QList<ExtractWorker::Result> results;
    connect(&worker, &ExtractWorker::progressUpdated, this, [&](quint64 bytesDone, quint64 bytesTotal) {
        if (bytesDone == bytesTotal) {
            wasComplete = true;
            worker.cancel();
        }
    });
    connect(&worker, &ExtractWorker::finished, this,
            [&](ExtractWorker::Result result) { results << result; });
    worker.run(m_source, m_copy);
    QVERIFY(wasComplete);
    QCOMPARE(results, QList<ExtractWorker::Result>{ExtractWorker::Succeeded});
    QVERIFY(contentsOf(m_copy) == contentsOf(m_source));
}

void TestDiscCopier::reportsFailure()
{
    DiscCopier copier;
    QSignalSpy finished(&copier, &DiscCopier::finished);
    QCOMPARE(resultOf(copier, writeGarbage(*m_dir, "bad.iso"), m_copy), ExtractWorker::Failed);
    QVERIFY(!finished.first().at(1).toString().isEmpty());
    QVERIFY(copiesDir().isEmpty());

    /* The source is never replaced by its own copy */
    const QByteArray before = contentsOf(m_source);
    QCOMPARE(resultOf(copier, m_source, m_source), ExtractWorker::Failed);
    QVERIFY(contentsOf(m_source) == before);
}

void TestDiscCopier::replacesFile()
{
    writeGarbage(*m_dir, "copies/copy.iso");
    DiscCopier copier;
    QCOMPARE(resultOf(copier, m_source, m_copy), ExtractWorker::Succeeded);
    QVERIFY(contentsOf(m_copy) == contentsOf(m_source));
    QCOMPARE(copiesDir(), QStringList{"copy.iso"});
}

QTEST_MAIN(TestDiscCopier)
#include "test_disccopier.moc"
