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

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QProcess>
#include <QStandardPaths>
#include <QtTest>

#include <atomic>

#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fixtures.h"
#include "player/devicereservation.h"
#include "player/player.h"

namespace {

/**
 * Sound device of ALSA that writes to a pipe, which holds it up as a real one does. Everything
 * is accepted as it comes, so the bytes are those that a DAC would get.
 */
class PipeDevice
{
public:
    explicit PipeDevice(const QTemporaryDir &dir)
    {
        const QByteArray path = dir.filePath("audio").toUtf8();
        if (mkfifo(path.constData(), 0600) != 0)
            qFatal("The pipe cannot be made");
        m_file = open(path.constData(), O_RDWR | O_NONBLOCK);

        QFile config(dir.filePath("asound.conf"));
        if (!config.open(QIODevice::WriteOnly))
            qFatal("The configuration cannot be written");
        config.write("pcm.pipe { type file slave.pcm { type null } format raw file \"" + path + "\" }\n");
        qputenv("ALSA_CONFIG_PATH", config.fileName().toUtf8());

        m_thread.reset(QThread::create([this] { read(); }));
        m_thread->start();
    }

    ~PipeDevice()
    {
        m_isStopping = true;
        m_thread->wait();
        close(m_file);
    }

    static DsdOutputInfo output(DsdTransport transport)
    {
        return {DsdBackend::all().first(), QStringLiteral("pipe"), QStringLiteral("Pipe"), transport};
    }

    /** The recording has a limit, which a device without a clock reaches quickly */
    void restart()
    {
        QMutexLocker locker(&m_mutex);
        m_received.clear();
    }

    QByteArray received()
    {
        QMutexLocker locker(&m_mutex);
        return m_received;
    }

private:
    void read()
    {
        QByteArray buffer(4096, 0);
        while (!m_isStopping) {
            pollfd event{m_file, POLLIN, 0};
            if (poll(&event, 1, 20) <= 0)
                continue;
            const ssize_t size = ::read(m_file, buffer.data(), static_cast<size_t>(buffer.size()));
            QMutexLocker locker(&m_mutex);
            if (size > 0 && m_received.size() < (1 << 24))
                m_received.append(buffer.constData(), size);
        }
    }

    int m_file = -1;
    std::atomic<bool> m_isStopping{false};
    QMutex m_mutex;
    QByteArray m_received;
    std::unique_ptr<QThread> m_thread;
};

/** Program that has a sound card */
class Holder : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.ReserveDevice1")

public:
    explicit Holder(QDBusConnection connection) : bus(std::move(connection)) {}

    QDBusConnection bus;
    bool isGenerous = false;
    int requests = 0;

    static QString service() { return QStringLiteral("org.freedesktop.ReserveDevice1.Audio7"); }

public slots:
    Q_SCRIPTABLE bool RequestRelease(int priority)
    {
        requests += (priority > 0);
        if (isGenerous)
            QTimer::singleShot(50, this, [this] { bus.interface()->unregisterService(service()); });
        return isGenerous;
    }
};

} // namespace

class TestAlsa : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void support();
    void bytesOfTheFile_data();
    void bytesOfTheFile();
    void missingDevice();
    void cardOfAnotherProgram();
    void cleanupTestCase();

private:
    QTemporaryDir m_dir;
    std::unique_ptr<PipeDevice> m_device;
    QProcess m_bus;
    QString m_busAddress;
};

void TestAlsa::initTestCase()
{
    /* A session bus of its own, so that the sound of the computer goes on */
    qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent");
    const QString daemon = QStandardPaths::findExecutable("dbus-daemon");
    if (!daemon.isEmpty()) {
        m_bus.start(daemon, {"--session", "--nofork", "--print-address"});
        if (m_bus.waitForReadyRead())
            m_busAddress = QString::fromUtf8(m_bus.readLine()).trimmed();
        qputenv("DBUS_SESSION_BUS_ADDRESS", m_busAddress.toUtf8());
    }
    m_device = std::make_unique<PipeDevice>(m_dir);
}

void TestAlsa::cleanupTestCase()
{
    m_bus.kill();
    m_bus.waitForFinished();
}

void TestAlsa::support()
{
    for (const DsdTransport transport : {DsdTransport::Native, DsdTransport::Dop}) {
        const DsdOutputInfo output = PipeDevice::output(transport);
        const DsdSupport support = output.backend->probe(output);
        QCOMPARE(support.error, QString());
        QVERIFY(support.sampleRates.contains(2822400));
        QCOMPARE(support.multichannelRates, support.sampleRates);
    }
}

void TestAlsa::bytesOfTheFile_data()
{
    QTest::addColumn<DsdTransport>("transport");
    QTest::newRow("native") << DsdTransport::Native;
    QTest::newRow("DoP") << DsdTransport::Dop;
}

/** From the file through the player to the device. Silence follows, not the end of the signal. */
void TestAlsa::bytesOfTheFile()
{
    QFETCH(DsdTransport, transport);
    const char *audio = transport == DsdTransport::Dop ? "00b5b505 00b5b505 00b5b5fa 00b5b5fa" : "b5b5b5b5 b5b5b5b5";
    const char *silence = transport == DsdTransport::Dop ? "00696905 00696905 006969fa 006969fa" : "69696969 69696969";
    /* 0.4 seconds of 32 bits for each channel */
    const int groups = 2822400 * 4 / 10 / 32;
    const QByteArray expected = QByteArray::fromHex(audio).repeated(groups)
        + QByteArray::fromHex(silence).repeated(100);

    QTemporaryDir dir;
    DeviceOutput output;
    Player player(output);
    QSignalSpy failures(&player, &Player::failed);
    player.setDsdOutput(PipeDevice::output(transport));
    player.setItems({{Fixtures::writeDsf(dir, "1.dsf", 0.4), DSDPIPE_CHANNEL_STEREO, 1, 0.4, 30}}, 0, 0.0);
    m_device->restart();
    player.play();
    QTRY_VERIFY2(m_device->received().contains(expected),
                 qPrintable(failures.isEmpty() ? QString() : failures.first().last().toString()));
    QTRY_COMPARE(player.state(), Player::State::Stopped);
    QCOMPARE(failures.size(), 0);
}

void TestAlsa::missingDevice()
{
    QTemporaryDir dir;
    DeviceOutput output;
    Player player(output);
    QSignalSpy failures(&player, &Player::failed);
    DsdOutputInfo missing = PipeDevice::output(DsdTransport::Dop);
    missing.id = "unplugged";
    player.setDsdOutput(missing);
    player.setItems({{Fixtures::writeDsf(dir, "1.dsf", 0.4), DSDPIPE_CHANNEL_STEREO, 1, 0.4, 30}}, 0, 0.0);
    player.play();
    QCOMPARE(failures.size(), 1);
    QCOMPARE(player.state(), Player::State::Stopped);
}

/** A sound server is asked for the card, and gets it back */
void TestAlsa::cardOfAnotherProgram()
{
    if (m_busAddress.isEmpty())
        QSKIP("dbus-daemon is not installed");
    const QString service = Holder::service();
    QDBusConnection bus = QDBusConnection::connectToBus(m_busAddress, "holder");
    Holder holder(bus);
    QVERIFY(bus.registerObject("/org/freedesktop/ReserveDevice1/Audio7", &holder,
                               QDBusConnection::ExportScriptableSlots));
    QCOMPARE(bus.interface()->registerService(service, QDBusConnectionInterface::DontQueueService).value(),
             QDBusConnectionInterface::ServiceRegistered);

    for (const bool isGenerous : {false, true}) {
        holder.isGenerous = isGenerous;
        std::atomic<int> result{-1};
        std::atomic<bool> isDone{false};
        const std::unique_ptr<QThread> thread(QThread::create([&] {
            DeviceReservation reservation(7);
            result = reservation.acquire();
            while (!isDone)
                QThread::msleep(5);
        }));
        thread->start();
        QTRY_VERIFY(result != -1);
        const QString owner = bus.interface()->serviceOwner(service).value();
        isDone = true;
        thread->wait();
        QCOMPARE(result == 1, isGenerous);
        QCOMPARE(owner == bus.baseService(), !isGenerous);
    }
    QCOMPARE(holder.requests, 2);
    QVERIFY(!bus.interface()->isServiceRegistered(service));
}

QTEST_GUILESS_MAIN(TestAlsa)
#include "test_alsa.moc"
