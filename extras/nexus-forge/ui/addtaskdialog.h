/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef ADDTASKDIALOG_H
#define ADDTASKDIALOG_H

#include <QDialog>
#include <QHash>
#include <QList>
#include <QSet>
#include <QThreadPool>

#include "pipeline/dsdpipeparameters.h"

class DiscInfoWidget;
class OutputOptionsWidget;
class QHBoxLayout;
class QLabel;
class QListWidget;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

/**
 * @brief Adds files, and discs in drives and on servers, to the queue
 *
 * The output settings apply to all files; the areas and the tracks are chosen
 * for each file. Files are read on a worker thread.
 */
class AddTaskDialog : public QDialog
{
    Q_OBJECT
public:
    explicit AddTaskDialog(QWidget *parent = nullptr);
    /** @brief Waits until the file that is being read is closed, see deleteWhenRead() */
    ~AddTaskDialog();

    /** @brief Delete a closed dialog without waiting for a server that does not answer */
    void deleteWhenRead();

    /** @brief Let the user choose files; empty if cancelled */
    static QStringList chooseFiles(QWidget *parent);

    /** @brief Let the user choose a drive or the address of a server; empty if cancelled */
    static QString chooseDisc(QWidget *parent);

    /** @brief Add files, and the DSD files inside of folders */
    void addPaths(const QStringList &paths);

    /** @brief Add the disc in a drive or on a server; reads it again if that failed before */
    void addDisc(const QString &source);

    /** @brief Add a disc that is still being copied, without reading it again */
    void addCopy(const QString &path, const DiscInfo &disc, const std::shared_ptr<DiscCopy> &copy);

    /** @brief One entry for each chosen area with selected tracks of each readable file */
    QList<DsdPipeParameters> parameters() const;

private slots:
    void removeSelectedFiles();
    void showSelectedFile();
    void updateTracks(QTreeWidgetItem *item);
    void updateSummary();

private:
    struct SourceFile {
        enum State { Waiting, Ready, Unreadable };
        QString path;
        State state = Waiting;
        QString error;
        DiscInfo disc;
        std::shared_ptr<DiscCopy> copy;
        QList<int> channelTypes;                ///< Of the chosen areas
        QHash<int, QSet<int>> skippedTracks;    ///< By channel type
    };

    QList<SourceFile> m_files;          ///< In the order of m_fileList
    int m_searches;                     ///< Calls of addPaths() that are not done
    QThreadPool m_reader;               ///< One thread, so that files are read in order

    QListWidget *m_fileList;
    DiscInfoWidget *m_disc;
    QHBoxLayout *m_areaLayout;
    QTreeWidget *m_trackList;
    QLabel *m_lblTracks;
    QPushButton *m_btnSelectAll;
    QPushButton *m_btnSelectNone;
    OutputOptionsWidget *m_options;
    QLabel *m_lblSummary;
    QPushButton *m_btnAdd;

    QWidget *createFileList();
    QWidget *createDiscView();
    void addFile(const QString &path);
    void fileRead(const QString &path, const DiscInfo &disc, const QString &error);
    void updateFileItem(int index);
    SourceFile *selectedFile();
    void showAreas(const SourceFile *file);
    void showTracks(const SourceFile *file);
    void updateTrackCount(const SourceFile *file);
    void selectAllTracks(bool selected);
    QList<DsdPipeParameters> parametersOf(const SourceFile &file,
                                          const DsdPipeParameters &settings) const;
    QString problem() const;
};

#endif // ADDTASKDIALOG_H
