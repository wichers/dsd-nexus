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

#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QtTest>

#include "fixtures.h"
#include "ui/coverprovider.h"
#include "ui/playercontroller.h"

/** The window with a player whose output is not a sound device */
class Window
{
public:
    /** @param settingsFile Those of an earlier start; others begin without */
    explicit Window(const QString &settingsFile = QString())
        : settings(settingsFile.isEmpty() ? dir.filePath("settings.ini") : settingsFile, QSettings::IniFormat)
        , player(output)
        , covers(new CoverProvider)
        , controller(player, *covers, settings)
    {
        engine.addImageProvider("cover", covers);
        engine.rootContext()->setContextProperty("playerController", &controller);
        QObject::connect(&engine, &QQmlEngine::warnings, [this](const QList<QQmlError> &errors) {
            for (const QQmlError &error : errors)
                warnings << error.toString();
        });
        engine.load(QUrl("qrc:/main.qml"));
    }

    QQuickWindow *window() { return qobject_cast<QQuickWindow *>(engine.rootObjects().value(0)); }
    QQuickItem *item(const char *name) { return window()->findChild<QQuickItem *>(name); }
    void open(const QString &path) { controller.openFiles({QUrl::fromLocalFile(path)}); }

    QTemporaryDir dir;
    QSettings settings;
    FakeOutput output;
    Player player;
    CoverProvider *covers;          ///< Owned by the engine
    PlayerController controller;
    QStringList warnings;
    QQmlApplicationEngine engine;
};

class TestWindow : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void opensWithoutFiles();
    void discIsPlayed();
    void stereoOrMultichannel();
    void folder();
    void unreadableFile();
    void volume();
    void dsdOutput();
    void dsdOutputIsKept();
};

void TestWindow::initTestCase()
{
    /* Files are sorted as in this language; the C locale of a build server has no such order */
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
}

void TestWindow::opensWithoutFiles()
{
    Window window;
    QVERIFY2(window.window(), qPrintable(window.warnings.join('\n')));
    QVERIFY(!window.controller.hasMedia());
    QTest::keyClick(window.window(), Qt::Key_Space);
    QTest::keyClick(window.window(), Qt::Key_Right);
    QVERIFY(!window.controller.isPlaying());
    QCOMPARE(window.warnings, QStringList());
}

void TestWindow::discIsPlayed()
{
    QTemporaryDir dir;
    Window window;
    QVERIFY(window.window());
    window.open(Fixtures::writeDisc(dir, "disc.iso"));
    QTRY_VERIFY(window.controller.isPlaying());
    QCOMPARE(window.item("trackList")->property("count").toInt(), 2);
    QCOMPARE(window.controller.album().value("title").toString(), QString("Test album"));
    QCOMPARE(window.item("trackList")->isVisible(), true);
    QCOMPARE(window.item("areaChoice")->isVisible(), false);

    QTest::keyClick(window.window(), Qt::Key_Space);
    QVERIFY(!window.controller.isPlaying());
    QTest::keyClick(window.window(), Qt::Key_Right, Qt::ControlModifier);
    QCOMPARE(window.controller.currentTrack(), 1);
    QCOMPARE(window.item("trackList")->property("currentIndex").toInt(), 1);
    QVERIFY(window.controller.trackText().contains("Track 2"));
    QVERIFY(!window.controller.hasNext());
    window.controller.playTrack(0);
    QVERIFY(window.controller.isPlaying());
    QCOMPARE(window.warnings, QStringList());
}

void TestWindow::stereoOrMultichannel()
{
    QTemporaryDir dir;
    Fixtures::Disc disc;
    disc.stereoTracks = 3;
    disc.multichannelTracks = 2;
    Window window;
    QVERIFY(window.window());
    window.open(Fixtures::writeDisc(dir, "disc.iso", disc));
    QTRY_VERIFY(window.controller.hasMedia());
    QVERIFY(window.item("areaChoice")->isVisible());
    QCOMPARE(window.item("trackList")->property("count").toInt(), 3);

    /* The same track goes on at the same place */
    window.controller.pause();
    window.controller.playTrack(1);
    window.controller.pause();
    window.controller.seek(400);
    window.controller.setMultichannel(true);
    QCOMPARE(window.item("trackList")->property("count").toInt(), 2);
    QCOMPARE(window.controller.currentTrack(), 1);
    QCOMPARE(window.controller.position(), 400);

    /* A track that the other area does not have starts the disc again */
    window.controller.setMultichannel(false);
    window.controller.playTrack(2);
    window.controller.setMultichannel(true);
    QCOMPARE(window.controller.currentTrack(), 0);
    QVERIFY(window.controller.isPlaying());
    QCOMPARE(window.warnings, QStringList());
}

/** The files of a folder are one list, in the order of their numbers */
void TestWindow::folder()
{
    QTemporaryDir dir;
    for (const char *name : {"10 Last.dsf", "2 Second.dsf", "1 First.dsf"})
        Fixtures::writeDsf(dir, name, 0.5);
    Fixtures::writeGarbage(dir, "notes.txt");
    Window window;
    QVERIFY(window.window());
    window.open(dir.path());
    QTRY_VERIFY(window.controller.hasMedia());

    QStringList titles;
    const QAbstractItemModel *tracks = window.controller.tracks();
    const int titleRole = tracks->roleNames().key("title");
    for (int i = 0; i < tracks->rowCount(); ++i)
        titles << tracks->index(i, 0).data(titleRole).toString();
    QCOMPARE(titles, QStringList({"1 First", "2 Second", "10 Last"}));
    QCOMPARE(window.warnings, QStringList());
}

void TestWindow::unreadableFile()
{
    QTemporaryDir dir;
    Window window;
    QVERIFY(window.window());
    window.open(Fixtures::writeDisc(dir, "disc.iso"));
    QTRY_VERIFY(window.controller.isPlaying());

    QSignalSpy errors(&window.controller, &PlayerController::errorOccurred);
    window.open(Fixtures::writeGarbage(dir, "garbage.iso"));
    QTRY_COMPARE(errors.size(), 1);
    QVERIFY(errors.first().first().toString().contains("garbage.iso"));
    QTRY_VERIFY(window.item("errorBar")->isVisible());
    /* What was playing goes on */
    QVERIFY(window.controller.isPlaying());
    QCOMPARE(window.item("trackList")->property("count").toInt(), 2);
}

void TestWindow::volume()
{
    Window window;
    QVERIFY(window.window());
    window.controller.setVolume(0.5);
    QVERIFY(window.output.volume > 0.0 && window.output.volume < 1.0);
    for (int i = 0; i < 6; ++i)
        QTest::keyClick(window.window(), Qt::Key_Down);
    QCOMPARE(window.controller.volume(), 0.0);
    QCOMPARE(window.output.volume, 0.0);
}

void TestWindow::dsdOutput()
{
    QTemporaryDir dir;
    Window window;
    QVERIFY(window.window());
    window.output.device.dsd = {{2822400}, {}, QString()};
    const DsdOutputInfo native = Fixtures::dsdOutput("DAC", DsdTransport::Native);
    const DsdOutputInfo dop = Fixtures::dsdOutput("DAC", DsdTransport::Dop);
    window.output.dsdDevices = {native, dop};

    /* The outputs are looked up each time the menu opens */
    QObject *menu = window.window()->findChild<QObject *>("dsdMenu");
    QVERIFY(QMetaObject::invokeMethod(menu, "open"));
    QTRY_COMPARE(menu->property("count").toInt(), 4);
    QCOMPARE(window.controller.dsdOutputIndex(), -1);
    window.controller.setDsdOutput(1);
    QCOMPARE(window.output.dsdOutput, dop);
    QMetaObject::invokeMethod(menu, "close");

    window.open(Fixtures::writeDisc(dir, "disc.iso"));
    QTRY_VERIFY(window.output.isPlaying);
    QVERIFY(window.output.format.isDsd());
    QVERIFY(!window.item("volumeSlider")->isEnabled());

    /* The choice stays while the device is away */
    window.output.dsdDevices.clear();
    window.controller.updateDsdOutputs();
    QCOMPARE(window.controller.dsdOutputs().size(), 1);
    QCOMPARE(window.controller.dsdOutputIndex(), 0);

    /* The tick stays when the item that is chosen already is clicked */
    QQuickItem *toPcm = nullptr;
    QVERIFY(QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, toPcm), Q_ARG(int, 0)));
    for (int i = 0; i < 2; ++i) {
        QVERIFY(QMetaObject::invokeMethod(menu, "open"));
        QTRY_VERIFY(menu->property("opened").toBool());
        QTest::mouseClick(toPcm->window(), Qt::LeftButton, Qt::NoModifier,
                          toPcm->mapToScene(QPointF(toPcm->width() / 2, toPcm->height() / 2)).toPoint());
        QTRY_VERIFY(!menu->property("visible").toBool());
        QCOMPARE(window.controller.dsdOutputIndex(), -1);
        QVERIFY(toPcm->property("checked").toBool());
    }
    QTRY_VERIFY(window.output.isPlaying);
    QVERIFY(!window.output.format.isDsd());
    QVERIFY(window.item("volumeSlider")->isEnabled());
    QCOMPARE(window.warnings, QStringList());
}

/** Also when the DAC is switched off at the next start */
void TestWindow::dsdOutputIsKept()
{
    if (DsdBackend::all().isEmpty())
        QSKIP("This system has no outputs for DSD");
    QTemporaryDir dir;
    const QString file = dir.filePath("settings.ini");
    const DsdOutputInfo dac{DsdBackend::all().first(), "hw:CARD=DAC,DEV=0", "My DAC", DsdTransport::Dop};
    {
        Window window(file);
        window.output.dsdDevices = {dac};
        window.controller.updateDsdOutputs();
        window.controller.setDsdOutput(0);
    }
    {
        Window window(file);
        QCOMPARE(window.output.dsdOutput, dac);
        QCOMPARE(window.controller.dsdOutputIndex(), 0);
        QVERIFY(window.controller.dsdOutputs().first().contains("My DAC"));
        window.controller.setDsdOutput(-1);
    }
    Window window(file);
    QVERIFY(window.output.dsdOutput.isNull());
    QCOMPARE(window.controller.dsdOutputIndex(), -1);
}

QTEST_MAIN(TestWindow)
#include "test_window.moc"
