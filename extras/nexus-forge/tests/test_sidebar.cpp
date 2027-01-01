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

#include "pipeline/disclibrary.h"
#include "ui/sidebar.h"

#include <QMenu>
#include <QTest>

/** Counts how often a widget is drawn on the screen */
class PaintCounter : public QObject
{
public:
    explicit PaintCounter(QWidget *widget) { widget->installEventFilter(this); }
    int count = 0;

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() == QEvent::Paint)
            ++count;
        return QObject::eventFilter(object, event);
    }
};

class TestSidebar : public QObject
{
    Q_OBJECT
private slots:
    void showsProgressOfQueue();
    void showsProgressOfCopy();

private:
    static EntryLook look(const QString &title, double percent)
    {
        EntryLook look;
        look.title = title;
        look.icon = "list-music";
        look.percent = percent;
        return look;
    }

    /** @param show Gives the sidebar a percentage */
    static void checkProgress(const std::function<void(Sidebar &, double percent)> &show)
    {
        DiscLibrary library;
        QMenu menu;
        Sidebar sidebar(library, &menu, [](int) { return EntryLook(); });
        show(sidebar, 10.0);
        sidebar.show();
        QVERIFY(QTest::qWaitForWindowExposed(&sidebar));
        PaintCounter painted(sidebar.findChild<EntryList *>("activity")->viewport());
        QTest::qWait(20);
        for (const double percent : {20.0, 30.0}) {
            painted.count = 0;
            show(sidebar, percent);
            QTRY_VERIFY(painted.count > 0);
        }
    }
};

/** The title stays the same, so the list does not see a change by itself */
void TestSidebar::showsProgressOfQueue()
{
    checkProgress([](Sidebar &sidebar, double percent) { sidebar.setQueue(look("Queue", percent)); });
}

void TestSidebar::showsProgressOfCopy()
{
    checkProgress([](Sidebar &sidebar, double percent) {
        const EntryLook copy = look("Copying", percent);
        sidebar.setCopy(&copy);
    });
}

QTEST_MAIN(TestSidebar)
#include "test_sidebar.moc"
