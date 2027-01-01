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

#ifndef UI_MAINWINDOW_H
#define UI_MAINWINDOW_H

#include <QMainWindow>

class DiscsPage;
class EmptyPage;
class PlayerBar;
class QSplitter;
class QStackedWidget;
class QueuePage;
class Session;
class Sidebar;

/** @brief Shows the selected albums, or the queue, next to a list of all of them */
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(Session &session, QWidget *parent = nullptr);
    /** @brief The parts of the window go before the session */
    ~MainWindow() override;

    void openPaths(const QStringList &paths);

signals:
    /** @brief Something that takes long has ended */
    void notified(const QString &message, bool isWarning);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    void createActions();
    void createMenus();
    void connectSession();
    void restoreLayout();
    void saveLayout();

    void openFiles();
    void openFolder();
    void openDisc();
    void showPage();
    void showQueue();
    void showCopy();
    void endConversion(bool byUser);
    void endCopy(bool hasFailed, bool isCancelled, const QString &error);
    void showError(const QString &message);

    Session &m_session;
    QAction *m_openFiles;
    QAction *m_openFolder;
    QAction *m_openDisc;
    QAction *m_selectAll;
    QAction *m_showQueue;

    QSplitter *m_splitter;
    Sidebar *m_sidebar;
    QStackedWidget *m_pages;
    EmptyPage *m_emptyPage;
    DiscsPage *m_discsPage;
    QueuePage *m_queuePage;
    PlayerBar *m_playerBar;
};

#endif // UI_MAINWINDOW_H
