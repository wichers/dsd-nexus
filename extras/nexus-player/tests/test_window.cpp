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

#include <QBuffer>
#include <QLabel>
#include <QListView>
#include <QMenu>
#include <QSettings>
#include <QSlider>
#include <QtTest>

#include "fakeoutput.h"
#include "fixtures.h"
#include "ui/playercontroller.h"
#include "ui/playerwindow.h"
#include "ui/widgets.h"

/** The window with a player whose output is not a sound device */
class Window
{
public:
    /** @param settingsFile Those of an earlier start; others begin without */
    explicit Window(const QString &settingsFile = QString())
        : settings(settingsFile.isEmpty() ? dir.filePath("settings.ini") : settingsFile, QSettings::IniFormat)
        , player(output)
        , controller(player, settings)
        , window(controller)
    {
        window.show();
        window.activateWindow();
        isReady = QTest::qWaitForWindowActive(&window);
    }

    QListView *tracks() const { return window.findChild<QListView *>("tracks"); }
    QSlider *slider(const char *name) const { return window.findChild<QSlider *>(name); }
    QLabel *error() const { return window.findChild<QLabel *>("error"); }
    void press(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        QTest::keyClick(&window, key, modifiers);
    }
    bool hasAreaChoice() const { return window.findChild<QWidget *>("areaChoice")->isVisible(); }
    /** An entry of a menu or a button */
    QAction *action(const QString &text) const
    {
        for (QAction *action : window.findChildren<QAction *>()) {
            if (action->text() == text)
                return action;
        }
        return nullptr;
    }
    void open(const QString &path) { controller.openFiles({QUrl::fromLocalFile(path)}); }

    QTemporaryDir dir;
    QSettings settings;
    FakeOutput output;
    Player player;
    PlayerController controller;
    PlayerWindow window;
    bool isReady = false;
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
    void cover();
    void seekBar();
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
    QVERIFY(window.isReady);
    QVERIFY(!window.controller.hasMedia());
    window.press(Qt::Key_Space);
    window.press(Qt::Key_Right);
    QVERIFY(!window.controller.isPlaying());
}

void TestWindow::discIsPlayed()
{
    QTemporaryDir dir;
    Window window;
    QVERIFY(window.isReady);
    window.open(Fixtures::writeDisc(dir, "disc.iso"));
    QTRY_VERIFY(window.controller.isPlaying());
    QCOMPARE(window.tracks()->model()->rowCount(), 2);
    QCOMPARE(window.controller.album().title, QString("Test album"));
    QVERIFY(window.window.windowTitle().contains("Test album"));
    QVERIFY(!window.hasAreaChoice());

    window.press(Qt::Key_Space);
    QVERIFY(!window.controller.isPlaying());
    window.press(Qt::Key_Right, Qt::ControlModifier);
    QCOMPARE(window.controller.currentTrack(), 1);
    QCOMPARE(window.tracks()->currentIndex().row(), 1);
    QCOMPARE(window.tracks()->currentIndex().data(TrackModel::NumberRole).toInt(), 2);
    QCOMPARE(window.tracks()->currentIndex().data(TrackModel::StateRole).toInt(), int(TrackModel::Paused));
    QVERIFY(!window.action("Next Track")->isEnabled());

    /* A double click plays a track */
    const QPoint row = window.tracks()->visualRect(window.tracks()->model()->index(0, 0)).center();
    QTest::mouseClick(window.tracks()->viewport(), Qt::LeftButton, Qt::NoModifier, row);
    QCOMPARE(window.controller.currentTrack(), 1);
    QTest::mouseDClick(window.tracks()->viewport(), Qt::LeftButton, Qt::NoModifier, row);
    QCOMPARE(window.controller.currentTrack(), 0);
    QVERIFY(window.controller.isPlaying());
}

void TestWindow::stereoOrMultichannel()
{
    QTemporaryDir dir;
    Fixtures::Disc disc;
    disc.stereoTracks = 3;
    disc.multichannelTracks = 2;
    Window window;
    QVERIFY(window.isReady);
    window.open(Fixtures::writeDisc(dir, "disc.iso", disc));
    QTRY_VERIFY(window.controller.hasMedia());
    QVERIFY(window.hasAreaChoice());
    QVERIFY(window.action("Stereo")->isChecked());
    QCOMPARE(window.tracks()->model()->rowCount(), 3);

    /* The same track goes on at the same place */
    window.controller.pause();
    window.controller.playTrack(1);
    window.controller.pause();
    window.controller.seek(400);
    window.action("Multichannel")->trigger();
    QCOMPARE(window.tracks()->model()->rowCount(), 2);
    QCOMPARE(window.controller.currentTrack(), 1);
    QCOMPARE(window.controller.position(), 400);

    /* A track that the other area does not have starts the disc again */
    window.controller.setMultichannel(false);
    window.controller.playTrack(2);
    window.controller.setMultichannel(true);
    QCOMPARE(window.controller.currentTrack(), 0);
    QVERIFY(window.controller.isPlaying());
}

/** The files of a folder are one list, in the order of their numbers */
void TestWindow::folder()
{
    QTemporaryDir dir;
    for (const char *name : {"10 Last.dsf", "2 Second.dsf", "1 First.dsf"})
        Fixtures::writeDsf(dir, name, 0.5);
    Fixtures::writeGarbage(dir, "notes.txt");
    Window window;
    QVERIFY(window.isReady);
    window.open(dir.path());
    QTRY_VERIFY(window.controller.hasMedia());

    QStringList titles;
    const QAbstractItemModel *tracks = window.tracks()->model();
    for (int i = 0; i < tracks->rowCount(); ++i)
        titles << tracks->index(i, 0).data().toString();
    QCOMPARE(titles, QStringList({"1 First", "2 Second", "10 Last"}));
    /* Each file is an album with its name above it */
    QCOMPARE(tracks->index(1, 0).data(TrackModel::HeadingRole).toString(), tracks->index(1, 0).data().toString());
}

void TestWindow::unreadableFile()
{
    QTemporaryDir dir;
    Window window;
    QVERIFY(window.isReady);
    window.open(Fixtures::writeDisc(dir, "disc.iso"));
    QTRY_VERIFY(window.controller.isPlaying());

    QSignalSpy errors(&window.controller, &PlayerController::errorOccurred);
    window.open(Fixtures::writeGarbage(dir, "garbage.iso"));
    QTRY_COMPARE(errors.size(), 1);
    QVERIFY(errors.first().first().toString().contains("garbage.iso"));
    QVERIFY(window.error()->isVisible());
    /* What was playing goes on */
    QVERIFY(window.controller.isPlaying());
    QCOMPARE(window.tracks()->model()->rowCount(), 2);
}

/** The picture keeps its shape, and a file that is not a picture takes it away */
void TestWindow::cover()
{
    QImage image(40, 20, QImage::Format_RGB32);
    image.fill(Qt::red);
    QByteArray file;
    QBuffer buffer(&file);
    QVERIFY(buffer.open(QIODevice::WriteOnly) && image.save(&buffer, "PNG"));

    SpeakerCover view;
    view.resize(200, 200);
    view.setCover(file);
    const QImage picture = view.grab().toImage();
    QCOMPARE(picture.pixelColor(picture.rect().center()), QColor(Qt::red));
    QVERIFY(picture.pixelColor(picture.width() / 2, 2) != QColor(Qt::red));
    view.setCover("not an image");
    const QImage empty = view.grab().toImage();
    QVERIFY(empty.pixelColor(empty.rect().center()) != QColor(Qt::red));
}

/** A click goes to that place, and not one step in its direction */
void TestWindow::seekBar()
{
    QTemporaryDir dir;
    Window window;
    QVERIFY(window.isReady);
    window.open(Fixtures::writeDsf(dir, "long.dsf", 20.0));
    QTRY_VERIFY(window.controller.isPlaying());
    window.press(Qt::Key_Space);
    window.press(Qt::Key_Right);
    QCOMPARE(window.controller.position(), 5000);

    QSlider *bar = window.slider("seekBar");
    QCOMPARE(bar->value(), 5000);
    QTest::mouseClick(bar, Qt::LeftButton, Qt::NoModifier, QPoint(bar->width() * 3 / 4, bar->height() / 2));
    QVERIFY(qAbs(window.controller.position() - 15000) < 500);
    QCOMPARE(bar->value(), window.controller.position());
}

void TestWindow::volume()
{
    Window window;
    QVERIFY(window.isReady);
    window.controller.setVolume(0.5);
    QVERIFY(window.output.volume > 0.0 && window.output.volume < 1.0);
    for (int i = 0; i < 6; ++i)
        window.press(Qt::Key_Down);
    QCOMPARE(window.controller.volume(), 0.0);
    QCOMPARE(window.output.volume, 0.0);
}

void TestWindow::dsdOutput()
{
    QTemporaryDir dir;
    Window window;
    QVERIFY(window.isReady);
    window.output.device.dsd = {{2822400}, {}, QString()};
    const DsdOutputInfo native = Fixtures::dsdOutput("DAC", DsdTransport::Native);
    const DsdOutputInfo dop = Fixtures::dsdOutput("DAC", DsdTransport::Dop);
    window.output.dsdDevices = {native, dop};

    /* The outputs are looked up each time the menu opens */
    auto *menu = window.window.findChild<QMenu *>("dsdMenu");
    const auto click = [menu](int index) {
        menu->popup(QPoint(0, 0));
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
                          menu->actionGeometry(menu->actions().at(index)).center());
    };
    click(0);
    QCOMPARE(menu->actions().size(), 4);        /* With a separator */
    QCOMPARE(window.controller.soundDevices().dsdOutputIndex(), -1);
    click(3);
    QCOMPARE(window.output.dsdOutput, dop);

    window.open(Fixtures::writeDisc(dir, "disc.iso"));
    QTRY_VERIFY(window.output.isPlaying);
    QVERIFY(window.output.format.isDsd());
    QVERIFY(!window.slider("volume")->isEnabled());

    /* The choice stays while the device is away */
    window.output.dsdDevices.clear();
    window.controller.soundDevices().updateDsdOutputs();
    QCOMPARE(window.controller.soundDevices().dsdOutputs().size(), 1);
    QCOMPARE(window.controller.soundDevices().dsdOutputIndex(), 0);

    /* The tick stays when the item that is chosen already is clicked */
    for (int i = 0; i < 2; ++i) {
        click(0);
        QVERIFY(!menu->isVisible());
        QCOMPARE(window.controller.soundDevices().dsdOutputIndex(), -1);
        QVERIFY(menu->actions().first()->isChecked());
    }
    QTRY_VERIFY(window.output.isPlaying);
    QVERIFY(!window.output.format.isDsd());
    QVERIFY(window.slider("volume")->isEnabled());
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
        window.controller.soundDevices().updateDsdOutputs();
        window.controller.soundDevices().setDsdOutput(0);
    }
    {
        Window window(file);
        QCOMPARE(window.output.dsdOutput, dac);
        QCOMPARE(window.controller.soundDevices().dsdOutputIndex(), 0);
        QVERIFY(window.controller.soundDevices().dsdOutputs().first().contains("My DAC"));
        window.controller.soundDevices().setDsdOutput(-1);
    }
    Window window(file);
    QVERIFY(window.output.dsdOutput.isNull());
    QCOMPARE(window.controller.soundDevices().dsdOutputIndex(), -1);
}

QTEST_MAIN(TestWindow)
#include "test_window.moc"
