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

#include <QMenu>
#include <QSettings>
#include <QtTest>

#include "fakeoutput.h"
#include "fixtures.h"
#include "player/player.h"
#include "player/sounddevices.h"
#include "ui/soundmenus.h"

/** The choice of the user, in the settings of one start of the program */
class Devices
{
public:
    Devices() : player(output), devices(player, settings) {}

    QSettings settings;
    FakeOutput output;
    Player player;
    SoundDevices devices;
};

class TestSoundMenus : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void chooseDsdOutput();
    void dsdOutputIsKept();
    void audioDevices();

private:
    QTemporaryDir m_dir;
};

void TestSoundMenus::init()
{
    Fixtures::useSettings(m_dir);
}

void TestSoundMenus::chooseDsdOutput()
{
    Devices start;
    SoundDevices &devices = start.devices;
    start.output.dsdDevices = {Fixtures::dsdOutput("Black & Gold DAC", DsdTransport::Native),
                               Fixtures::dsdOutput("Black & Gold DAC", DsdTransport::Dop)};
    QMenu menu;
    SoundMenus::addDsdOutputs(&menu, devices);
    /* The first choice, a separator, and the outputs */
    QCOMPARE(menu.actions().size(), 4);
    QVERIFY(menu.actions().first()->isChecked());
    QVERIFY(menu.actions().at(3)->text().contains("Black && Gold DAC"));

    menu.actions().at(3)->trigger();
    QCOMPARE(devices.dsdOutputIndex(), 1);
    QCOMPARE(start.output.dsdOutput, start.output.dsdDevices.at(1));

    /* As it is when the menu opens again */
    menu.clear();
    SoundMenus::addDsdOutputs(&menu, devices);
    QCOMPARE(menu.actions().size(), 4);
    QVERIFY(menu.actions().at(3)->isChecked());
    menu.actions().first()->trigger();
    QCOMPARE(devices.dsdOutputIndex(), -1);
    QVERIFY(start.output.dsdOutput.isNull());
}

/** Also when the DAC is switched off at the next start */
void TestSoundMenus::dsdOutputIsKept()
{
    if (DsdBackend::all().isEmpty())
        QSKIP("This system has no outputs for DSD");
    const DsdOutputInfo dac{DsdBackend::all().first(), "hw:CARD=DAC,DEV=0", "My DAC", DsdTransport::Dop};
    {
        Devices start;
        start.output.dsdDevices = {dac};
        start.devices.updateDsdOutputs();
        start.devices.setDsdOutput(0);
    }
    {
        Devices start;
        QCOMPARE(start.output.dsdOutput, dac);
        QCOMPARE(start.devices.dsdOutputIndex(), 0);
        QVERIFY(start.devices.dsdOutputs().first().contains("My DAC"));
        start.devices.setDsdOutput(-1);
    }
    Devices start;
    QVERIFY(start.output.dsdOutput.isNull());
    QCOMPARE(start.devices.dsdOutputIndex(), -1);
}

void TestSoundMenus::audioDevices()
{
    Devices start;
    QMenu menu;
    SoundMenus::addAudioDevices(&menu, start.devices);
    /* Which devices there are depends on the computer */
    QVERIFY(menu.actions().first()->isChecked());
    QCOMPARE(start.devices.audioDeviceIndex(), -1);
}

QTEST_MAIN(TestSoundMenus)
#include "test_soundmenus.moc"
