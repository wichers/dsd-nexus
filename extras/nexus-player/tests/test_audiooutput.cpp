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

#include <QtTest>

#include "player/audiooutput.h"

namespace {

const StreamFormat FORMAT{StreamFormat::Type::Dsd, 2822400, 2};

/** What the devices of the test do. They live on the thread of the output. */
struct Devices {
    QMutex mutex;
    int opened = 0;
    int open = 0;
    bool isNeverReady = false;      ///< Wants to be opened again as soon as it is open
    std::function<void()> reset;    ///< Of the last one

    int openedCount()
    {
        QMutexLocker locker(&mutex);
        return opened;
    }
    int openCount()
    {
        QMutexLocker locker(&mutex);
        return open;
    }
    std::function<void()> lastReset()
    {
        QMutexLocker locker(&mutex);
        return reset;
    }
} s_devices;

class FakeDevice : public DsdDevice
{
public:
    ~FakeDevice() override
    {
        QMutexLocker locker(&s_devices.mutex);
        --s_devices.open;
    }
    bool start(AudioQueue &, const StreamFormat &, QString *) override
    {
        QMutexLocker locker(&s_devices.mutex);
        ++s_devices.opened;
        s_devices.reset = onReset;
        if (s_devices.isNeverReady)
            onReset();
        return true;
    }
    void setSuspended(bool) override {}
};

std::unique_ptr<DsdDevice> create(const DsdOutputInfo &)
{
    QMutexLocker locker(&s_devices.mutex);
    ++s_devices.open;
    return std::make_unique<FakeDevice>();
}

const DsdBackend BACKEND{"fake", nullptr, nullptr, create};

} // namespace

class TestAudioOutput : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();
    void reset();
    void resetInPause();
    void resetWithoutEnd();

private:
    std::unique_ptr<DeviceOutput> m_output;
    QStringList m_failures;
};

/** One stream plays, with the bytes 1, 2, 3.. */
void TestAudioOutput::init()
{
    s_devices.opened = 0;
    s_devices.isNeverReady = false;
    m_failures.clear();
    m_output = std::make_unique<DeviceOutput>();
    connect(m_output.get(), &AudioOutput::failed, this,
            [this](quint64, const QString &message) { m_failures << message; });
    m_output->setDsdOutput({&BACKEND, "DAC", "DAC", DsdTransport::Native});
    m_output->queue().restart(1);
    m_output->queue().push(1, {QByteArray::fromHex("0102030405060708"), 2, 0, 0.0, 1.0});
}

void TestAudioOutput::cleanup()
{
    m_output.reset();
    QCOMPARE(s_devices.open, 0);
}

/** The next device goes on at the same place */
void TestAudioOutput::reset()
{
    m_output->start(1, FORMAT);
    QTRY_COMPARE(s_devices.openedCount(), 1);
    QByteArray played(4, 0);
    m_output->queue().take(played.data(), played.size());

    const std::function<void()> oldReset = s_devices.lastReset();
    oldReset();
    QTRY_COMPARE(s_devices.openedCount(), 2);
    QCOMPARE(s_devices.openCount(), 1);
    m_output->queue().take(played.data(), played.size());
    QCOMPARE(played.toHex(), QByteArray("05060708"));

    /* Drivers can ask more than once */
    oldReset();
    m_output->close();
    QTRY_COMPARE(s_devices.openCount(), 0);
    QCOMPARE(s_devices.openedCount(), 2);
    QCOMPARE(m_failures, QStringList());
}

/** Nothing is heard until the pause ends */
void TestAudioOutput::resetInPause()
{
    m_output->start(1, FORMAT);
    QTRY_COMPARE(s_devices.openedCount(), 1);
    m_output->suspend();
    s_devices.lastReset()();
    QTRY_COMPARE(s_devices.openCount(), 0);
    QCOMPARE(s_devices.openedCount(), 1);
    m_output->resume();
    QTRY_COMPARE(s_devices.openedCount(), 2);
    QCOMPARE(s_devices.openCount(), 1);
}

void TestAudioOutput::resetWithoutEnd()
{
    s_devices.isNeverReady = true;
    m_output->start(1, FORMAT);
    QTRY_COMPARE(m_failures.size(), 1);
    QCOMPARE(s_devices.openCount(), 0);
}

QTEST_GUILESS_MAIN(TestAudioOutput)
#include "test_audiooutput.moc"
