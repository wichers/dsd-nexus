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

#include "player/asiodriver.h"
#include "player/comscope.h"
#include "player/dsddevice.h"

namespace {

constexpr int DSD64 = 2822400;
constexpr CLSID DRIVER_ID = {0x6b1c2c0e, 0x2f4b, 0x4d0a, {0x9c, 0x55, 0x0d, 0x5d, 0x3e, 0x11, 0x70, 0x01}};

/** Driver of a DAC that plays when the test says so. The test owns it, so it does not count its users. */
class FakeDriver : public Asio::IDriver, public IClassFactory
{
public:
    /* What the DAC can do */
    bool hasDsd = true;
    bool isPluggedIn = true;
    long type = Asio::DsdInt8Msb1;
    long channels = 2;

    bool isDsd = false;
    double rate = 44100.0;
    bool isPlaying = false;
    int users = 0;
    Asio::Callbacks *callbacks = nullptr;

    static constexpr long SAMPLES = 1024;

    /** @brief Let the DAC play the two buffers a number of times; returns what a channel gets */
    QByteArray play(int channel, int count)
    {
        QByteArray played;
        for (int i = 0; i < count; ++i) {
            for (const int index : {1, 0}) {
                callbacks->bufferSwitch(1 - index, 1);
                /* A copy, because the output goes on writing in the buffer */
                played.append(m_buffers[channel][index].constData(), m_buffers[channel][index].size());
            }
        }
        return played;
    }

    /* IUnknown */
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **object) override
    {
        if (IsEqualIID(id, IID_IClassFactory) || IsEqualIID(id, IID_IUnknown))
            *object = static_cast<IClassFactory *>(this);
        else if (IsEqualIID(id, DRIVER_ID))
            *object = static_cast<Asio::IDriver *>(this);
        else
            return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(++users); }
    ULONG STDMETHODCALLTYPE Release() override { return static_cast<ULONG>(--users); }

    /* IClassFactory */
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown *, REFIID id, void **object) override
    {
        return QueryInterface(id, object);
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL) override { return S_OK; }

    /* IDriver */
    long init(void *) override { return isPluggedIn; }
    void getDriverName(char *name) override { qstrcpy(name, "Fake"); }
    long getDriverVersion() override { return 1; }
    void getErrorMessage(char *text) override { qstrcpy(text, "no DAC"); }
    long start() override
    {
        isPlaying = true;
        return Asio::OK;
    }
    long stop() override
    {
        isPlaying = false;
        return Asio::OK;
    }
    long getChannels(long *inputs, long *outputs) override
    {
        *inputs = 0;
        *outputs = channels;
        return Asio::OK;
    }
    long getLatencies(long *input, long *output) override
    {
        *input = 0;
        *output = 2 * SAMPLES;
        return Asio::OK;
    }
    long getBufferSize(long *min, long *max, long *preferred, long *granularity) override
    {
        *min = *max = *preferred = SAMPLES;
        *granularity = 0;
        return Asio::OK;
    }
    long canSampleRate(double value) override
    {
        return (isDsd ? value == DSD64 : value == 44100.0 || value == DSD64 / 16) ? Asio::OK : -995;
    }
    long getSampleRate(double *value) override
    {
        *value = rate;
        return Asio::OK;
    }
    long setSampleRate(double value) override
    {
        rate = value;
        return Asio::OK;
    }
    long getClockSources(void *, long *count) override
    {
        *count = 0;
        return Asio::OK;
    }
    long setClockSource(long) override { return Asio::OK; }
    long getSamplePosition(void *, void *) override { return -1000; }
    long getChannelInfo(Asio::ChannelInfo *info) override
    {
        info->type = isDsd ? type : static_cast<long>(Asio::Int32Lsb);
        return Asio::OK;
    }
    long createBuffers(Asio::BufferInfo *infos, long count, long size, Asio::Callbacks *functions) override
    {
        callbacks = functions;
        for (long i = 0; i < count; ++i) {
            for (int j = 0; j < 2; ++j) {
                m_buffers[infos[i].channel][j] = QByteArray(isDsd ? size / 8 : size * 4, 'x');
                infos[i].buffers[j] = m_buffers[infos[i].channel][j].data();
            }
        }
        return Asio::OK;
    }
    long disposeBuffers() override
    {
        callbacks = nullptr;
        return Asio::OK;
    }
    long controlPanel() override { return -1000; }
    long future(long selector, void *option) override
    {
        if (selector != Asio::SET_IO_FORMAT || !hasDsd)
            return -1000;
        isDsd = static_cast<Asio::IoFormat *>(option)->type == Asio::IoFormat::Dsd;
        return Asio::FUTURE_OK;
    }
    long outputReady() override { return -1000; }

private:
    QByteArray m_buffers[8][2];
};

DsdOutputInfo outputOf(DsdTransport transport)
{
    wchar_t id[64];
    StringFromGUID2(DRIVER_ID, id, 64);
    return {&asioBackend, QString::fromWCharArray(id), QStringLiteral("Fake"), transport};
}

/** A stream with the left channel 01 03 05.. and the right one 02 04 06.. */
void fill(AudioQueue &queue, const StreamFormat &format, int frames)
{
    QByteArray dsd;
    for (int i = 0; i < frames; ++i) {
        dsd += static_cast<char>(2 * i + 1);
        dsd += static_cast<char>(2 * i + 2);
    }
    queue.restart(1);
    queue.play(1, format.silence());
    queue.push(1, {dsd, 2, 0, 0.0, 1.0});
}

} // namespace

class TestAsio : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();
    void support();
    void nativeDsd_data();
    void nativeDsd();
    void dop();
    void problems();

private:
    std::unique_ptr<ComScope> m_com;
    std::unique_ptr<FakeDriver> m_driver;
    DWORD m_registration = 0;
};

void TestAsio::init()
{
    m_com = std::make_unique<ComScope>();
    m_driver = std::make_unique<FakeDriver>();
    QCOMPARE(CoRegisterClassObject(DRIVER_ID, static_cast<IClassFactory *>(m_driver.get()),
                                   CLSCTX_INPROC_SERVER, REGCLS_MULTIPLEUSE, &m_registration), S_OK);
}

void TestAsio::cleanup()
{
    CoRevokeClassObject(m_registration);
    QCOMPARE(m_driver->users, 0);
    m_driver.reset();
    m_com.reset();
}

void TestAsio::support()
{
    const DsdSupport native = asioBackend.probe(outputOf(DsdTransport::Native));
    QCOMPARE(native.sampleRates, QList<int>{DSD64});
    QVERIFY(native.multichannelRates.isEmpty());
    QVERIFY(!m_driver->isDsd);      /* Other programs find it as it was */

    m_driver->hasDsd = false;
    QVERIFY(!asioBackend.probe(outputOf(DsdTransport::Native)).error.isEmpty());
    m_driver->channels = 8;
    const DsdSupport dop = asioBackend.probe(outputOf(DsdTransport::Dop));
    QCOMPARE(dop.sampleRates, QList<int>{DSD64});
    QCOMPARE(dop.multichannelRates, QList<int>{DSD64});
}

void TestAsio::nativeDsd_data()
{
    QTest::addColumn<int>("type");
    QTest::addColumn<QByteArray>("right");
    QTest::newRow("first bit highest") << int(Asio::DsdInt8Msb1) << QByteArray("02040608");
    QTest::newRow("first bit lowest") << int(Asio::DsdInt8Lsb1) << QByteArray("40206010");
}

void TestAsio::nativeDsd()
{
    QFETCH(int, type);
    QFETCH(QByteArray, right);
    m_driver->type = type;
    const StreamFormat format{StreamFormat::Type::Dsd, DSD64, 2};
    AudioQueue queue;
    fill(queue, format, 256);
    const std::unique_ptr<DsdDevice> device = asioBackend.create(outputOf(DsdTransport::Native));
    QString error;
    QVERIFY2(device->start(queue, format, &error), qPrintable(error));
    QVERIFY(m_driver->isPlaying && m_driver->isDsd);
    QCOMPARE(m_driver->rate, double(DSD64));

    const QByteArray played = m_driver->play(1, 2);
    const QByteArray silence(1, type == Asio::DsdInt8Msb1 ? 0x69 : char(0x96));
    QCOMPARE(played.size(), 4 * FakeDriver::SAMPLES / 8);
    QCOMPARE(played.left(4).toHex(), right);
    QCOMPARE(played.mid(256), silence.repeated(256));
    QCOMPARE(queue.audible().seconds, 1.0);
}

void TestAsio::dop()
{
    const StreamFormat format{StreamFormat::Type::Dsd, DSD64, 2};
    AudioQueue queue;
    fill(queue, format, 4);
    std::unique_ptr<DsdDevice> device = asioBackend.create(outputOf(DsdTransport::Dop));
    QString error;
    QVERIFY2(device->start(queue, format, &error), qPrintable(error));
    QVERIFY(!m_driver->isDsd);
    QCOMPARE(m_driver->rate, DSD64 / 16.0);
    QCOMPARE(m_driver->play(0, 1).left(16).toHex(), QByteArray("00030105000705fa00696905006969fa"));
    device.reset();
    QVERIFY(!m_driver->isPlaying);
}

void TestAsio::problems()
{
    const StreamFormat format{StreamFormat::Type::Dsd, DSD64, 2};
    AudioQueue queue;
    QString error;
    m_driver->isPluggedIn = false;
    QVERIFY(!asioBackend.create(outputOf(DsdTransport::Native))->start(queue, format, &error));
    QVERIFY(error.contains("no DAC"));

    /* The driver has other settings now, and has to be opened again */
    m_driver->isPluggedIn = true;
    const std::unique_ptr<DsdDevice> device = asioBackend.create(outputOf(DsdTransport::Native));
    int resets = 0;
    device->onReset = [&resets] { ++resets; };
    QVERIFY(device->start(queue, format, &error));
    m_driver->callbacks->message(Asio::RESET_REQUEST, 0, nullptr, nullptr);
    QCOMPARE(resets, 1);

    DsdOutputInfo missing = outputOf(DsdTransport::Dop);
    missing.id = "{00000000-1111-2222-3333-444444444444}";
    QVERIFY(!asioBackend.probe(missing).error.isEmpty());
}

QTEST_GUILESS_MAIN(TestAsio)
#include "test_asio.moc"
