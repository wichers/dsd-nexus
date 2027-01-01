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
#include "ui/namefields.h"
#include "ui/outputdialog.h"

#include <libdsdpipe/dsdpipe.h>

#include <QDialogButtonBox>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>
#include <QToolButton>

using namespace Fixtures;

class TestNameFields : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        m_dir.reset(new QTemporaryDir);
        useSettings(*m_dir);
    }
    void insertsVariables();
    void offersVariablesThatTheFieldCanHave();
    void takesStandardForEmptyField();
    void showsNamesOfConversion();
    void showsNamesWithoutDisc();
    void showsFirstChosenTrack();
    void refusesMistakes();

private:
    QScopedPointer<QTemporaryDir> m_dir;

    static QLineEdit *field(const QWidget &parent, const char *name)
    {
        return parent.findChild<QLineEdit *>(name);
    }

    static QToolButton *button(const QWidget &parent, const QString &variable)
    {
        const QList<QToolButton *> buttons = parent.findChildren<QToolButton *>();
        for (QToolButton *each : buttons) {
            if (each->text() == variable)
                return each;
        }
        return nullptr;
    }

    static bool shows(const QWidget &parent, const QString &text)
    {
        const QList<QLabel *> labels = parent.findChildren<QLabel *>();
        return std::any_of(labels.cbegin(), labels.cend(), [&text](const QLabel *label) {
            return label->text() == text;
        });
    }

    static DsdPipeParameters masksOf(const NameFields &names)
    {
        DsdPipeParameters param;
        names.getMasks(&param);
        return param;
    }
};

void TestNameFields::insertsVariables()
{
    NameFields names;
    names.show();
    names.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&names));
    QLineEdit *track = field(names, "trackMask");
    track->setText("%track% - %title%");
    track->setFocus();
    track->setCursorPosition(10);
    QTest::mouseClick(button(names, "composer"), Qt::LeftButton);
    QTest::keyClicks(track, ", ");
    QCOMPARE(masksOf(names).trackMask, QString("%track% - %composer%, %title%"));
}

void TestNameFields::offersVariablesThatTheFieldCanHave()
{
    NameFields names;
    names.show();
    names.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&names));
    bool isTrackOnly = false;
    for (const char *name : {"trackMask", "albumMask", "editMasterMask"}) {
        field(names, name)->setFocus();
        for (size_t i = 0; const char *variable = dsdpipe_get_name_variable(i, &isTrackOnly); ++i) {
            QVERIFY(button(names, variable));
            QCOMPARE(button(names, variable)->isEnabled(), !isTrackOnly || qstrcmp(name, "trackMask") == 0);
        }
    }
}

void TestNameFields::takesStandardForEmptyField()
{
    NameFields names;
    DsdPipeParameters param;
    param.albumMask = "%album%";
    names.setMasks(param);
    QCOMPARE(masksOf(names).albumMask, QString("%album%"));
    field(names, "albumMask")->setText(" ");
    QCOMPARE(masksOf(names).albumMask, QString(DSDPIPE_DEFAULT_ALBUM_MASK));
    QVERIFY(names.problem().isEmpty());
}

/** The examples are the names of the files that the conversion makes */
void TestNameFields::showsNamesOfConversion()
{
    Disc disc;
    disc.number = 2;
    disc.count = 3;
    DsdPipeParameters param = task(*m_dir, writeDisc(*m_dir, "a.iso", disc),
                                   DSD_FORMAT_WAV | DSD_FORMAT_EDIT_MASTER);
    const QString all = "%albumartist%, %album%, %year%, %catalog%, %disc%, %genre%, %publisher%, %area%";
    param.albumMask = "%albumartist%/" + all;
    param.editMasterMask = all + "!";
    param.trackMask = all + ", %track%, %totaltracks%, %title%, %artist%, %composer%, %lyricist%, %isrc%";
    NameFields names;
    names.setMasks(param);
    names.setExample(param);
    names.setFormats(param.outputFormats);

    ConversionQueue queue;
    queue.add({param});
    QSignalSpy stopped(&queue, &ConversionQueue::stopped);
    queue.start();
    QVERIFY(stopped.count() == 1 || stopped.wait(60000));
    const QString folder = queue.at(0).outputPath;
    QCOMPARE(queue.at(0).status, ConversionTask::Finished);
    QVERIFY(shows(names, QDir::toNativeSeparators(QDir(param.outputDir).relativeFilePath(folder))));
    QVERIFY(shows(names, QFileInfo(filesIn(folder, "wav").first()).fileName()));
    QVERIFY(shows(names, QFileInfo(filesIn(folder, "dff").first()).fileName()));
}

void TestNameFields::showsNamesWithoutDisc()
{
    NameFields names;
    field(names, "albumMask")->setText("Files, %area%");
    QVERIFY(shows(names, "Files, Stereo"));
}

void TestNameFields::showsFirstChosenTrack()
{
    DsdPipeParameters param = task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF);
    param.trackSpec = "2";
    param.trackMask = "%track% %title%";
    NameFields names;
    names.setMasks(param);
    names.setExample(param);
    names.setFormats(param.outputFormats);
    QVERIFY(shows(names, "02 Track 2.dsf"));
}

void TestNameFields::refusesMistakes()
{
    OutputDialog dialog(DsdPipeParameters{});
    const QPushButton *ok = dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
    const auto *problem = dialog.findChild<QLabel *>("problem");
    QVERIFY(ok->isEnabled());
    const struct { const char *field, *mask, *reason; } mistakes[] = {
        {"albumMask", "%albun%", "%albun%"},
        {"albumMask", "%title%", "%title%"},
        {"trackMask", "%title%", "%track%"},
        {"editMasterMask", "%artist%", "%artist%"},
        {"editMasterMask", "%album%/%year%", "/"},
        {"albumMask", "/", ""},
    };
    for (const auto &mistake : mistakes) {
        QLineEdit *edit = field(dialog, mistake.field);
        edit->setText(mistake.mask);
        QVERIFY(!ok->isEnabled());
        QVERIFY(!problem->text().isEmpty());
        QVERIFY(problem->text().contains(mistake.reason));
        edit->clear();
        QVERIFY(ok->isEnabled());
        QVERIFY(problem->text().isEmpty());
    }
}

QTEST_MAIN(TestNameFields)
#include "test_namefields.moc"
