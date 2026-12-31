/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * Based on MystiQ by Maikel Llamaret Heredia (GPLv3)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>

class AddTaskDialog;
class ConvertList;
class DetailsPanel;
class ExtractDialog;

namespace Ui {
    class MainWindow;
}

QT_BEGIN_NAMESPACE
class QLabel;
class QProgressBar;
class QSplitter;
class QTimer;
QT_END_NAMESPACE

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    /*! Construct the main window
     *  @param parent the parent of the QObject
     *  @param fileList the input files from argv
     */
    explicit MainWindow(QWidget *parent = nullptr, const QStringList& fileList = QStringList());
    ~MainWindow();

private slots:
    void conversion_started();
    void conversion_stopped(bool by_user);

    // Menu Events
    void slotExtractSacd();
    void slotStartConversion();
    void slotOpenSettingFolder();
    void slotListContextMenu();

    void refresh();
    void refresh_action_states();

protected:
    void closeEvent(QCloseEvent *) override;

private:
    Ui::MainWindow *ui;
    ConvertList *m_list;
    DetailsPanel *m_details;
    QSplitter *m_splitter;
    QLabel *m_queueLabel;
    QProgressBar *m_queueProgress;
    QTimer *m_timer;                    //!< Keeps the elapsed time going
    ExtractDialog *m_extractDialog;     //!< Created when first used

    void add_files(const QStringList& files);
    void add_disc();
    void add_tasks_of(AddTaskDialog* dialog);
    void setup_widgets();
    void setup_menus();
    void setup_toolbar(const QStringList& entries);
    void setup_statusbar();
    void setup_appicon();
    void load_settings();
    void save_settings();
    QString queue_summary() const;
    void refresh_statusbar();
    void refresh_titlebar();
};

#endif // MAINWINDOW_H
