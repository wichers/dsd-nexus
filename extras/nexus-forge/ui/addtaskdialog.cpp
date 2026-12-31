/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "addtaskdialog.h"
#include "discinfowidget.h"
#include "optionsdialog.h"
#include "outputoptionswidget.h"
#include "pipeline/discsource.h"
#include "services/extensions.h"
#include "services/formatting.h"

#include <QButtonGroup>
#include <QCollator>
#include <QDialogButtonBox>
#include <QDirIterator>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSplitter>
#include <QStandardPaths>
#include <QStyle>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace {

enum TrackColumns { COL_NUMBER, COL_AREA, COL_TITLE, COL_PERFORMER, COL_DURATION, COL_ISRC };

constexpr int CHANNEL_TYPE_ROLE = Qt::UserRole;

/** Files as they are, folders replaced by the DSD files inside */
QStringList findFiles(const QStringList &paths)
{
    const Extensions extensions;
    QStringList result;
    for (const QString &path : paths) {
        if (!QFileInfo(path).isDir()) {
            result << path;
            continue;
        }
        QStringList found;
        QDirIterator it(path, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            if (extensions.contains(it.fileInfo().suffix()))
                found << it.filePath();
        }
        /* "Disc 2" before "Disc 10" */
        QCollator collator;
        collator.setNumericMode(true);
        std::sort(found.begin(), found.end(), collator);
        result << found;
    }
    return result;
}

} // namespace

AddTaskDialog::AddTaskDialog(QWidget *parent)
    : QDialog(parent)
    , m_searches(0)
    , m_options(new OutputOptionsWidget(this))
    , m_lblSummary(new QLabel(this))
{
    setWindowTitle(tr("Add to Queue"));
    m_reader.setMaxThreadCount(1);

    auto *splitter = new QSplitter(Qt::Horizontal, this);
    splitter->addWidget(createFileList());
    splitter->addWidget(createDiscView());
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 3);
    splitter->setChildrenCollapsible(false);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_btnAdd = buttons->addButton(tr("Add to Queue"), QDialogButtonBox::AcceptRole);
    m_btnAdd->setDefault(true);
    m_btnAdd->setObjectName("add");
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    m_lblSummary->setWordWrap(true);
    auto *bottom = new QHBoxLayout();
    bottom->addWidget(m_lblSummary, 1);
    bottom->addWidget(buttons);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(splitter, 1);
    layout->addWidget(m_options);
    layout->addLayout(bottom);

    m_options->setParameters(OutputOptionsWidget::defaults());
    connect(m_options, &OutputOptionsWidget::changed, this, &AddTaskDialog::updateSummary);

    resize(980, 760);
    restoreGeometry(QSettings().value("addtask/geometry").toByteArray());
    showSelectedFile();
    updateSummary();
}

AddTaskDialog::~AddTaskDialog()
{
    QSettings().setValue("addtask/geometry", saveGeometry());
    m_reader.clear();
    m_reader.waitForDone();
}

void AddTaskDialog::deleteWhenRead()
{
    m_reader.clear();
    m_reader.start([this]() { deleteLater(); });
}

QWidget *AddTaskDialog::createFileList()
{
    auto *group = new QGroupBox(tr("Files"), this);
    m_fileList = new QListWidget(group);
    m_fileList->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_fileList->setTextElideMode(Qt::ElideMiddle);
    connect(m_fileList, &QListWidget::currentRowChanged, this, &AddTaskDialog::showSelectedFile);

    auto *add = new QPushButton(tr("Add Files..."), group);
    auto *remove = new QPushButton(tr("Remove"), group);
    connect(add, &QPushButton::clicked, this, [this]() { addPaths(chooseFiles(this)); });
    connect(remove, &QPushButton::clicked, this, &AddTaskDialog::removeSelectedFiles);

    auto *buttons = new QHBoxLayout();
    buttons->addWidget(add);
#ifndef SACD_NO_PS3DRIVE
    auto *disc = new QPushButton(tr("Add Disc..."), group);
    disc->setToolTip(tr("Convert the disc in a PS3 drive or network player, without copying it"));
    connect(disc, &QPushButton::clicked, this, [this]() {
        const QString source = chooseDisc(this);
        if (!source.isEmpty())
            addDisc(source);
    });
    buttons->addWidget(disc);
#endif
    buttons->addWidget(remove);
    auto *layout = new QVBoxLayout(group);
    layout->addWidget(m_fileList);
    layout->addLayout(buttons);
    return group;
}

QWidget *AddTaskDialog::createDiscView()
{
    auto *group = new QGroupBox(tr("Contents"), this);
    m_disc = new DiscInfoWidget(false, group);
    m_areaLayout = new QHBoxLayout();

    m_trackList = new QTreeWidget(group);
    m_trackList->setHeaderLabels({tr("#"), tr("Area"), tr("Title"), tr("Performer"),
                                  tr("Duration"), tr("ISRC")});
    m_trackList->setRootIsDecorated(false);
    m_trackList->setAlternatingRowColors(true);
    m_trackList->setUniformRowHeights(true);
    QHeaderView *header = m_trackList->header();
    header->setStretchLastSection(false);
    header->setSectionResizeMode(QHeaderView::ResizeToContents);
    header->setSectionResizeMode(COL_TITLE, QHeaderView::Stretch);
    header->setSectionResizeMode(COL_PERFORMER, QHeaderView::Stretch);
    connect(m_trackList, &QTreeWidget::itemChanged, this, &AddTaskDialog::updateTracks);

    m_lblTracks = new QLabel(group);
    m_btnSelectAll = new QPushButton(tr("Select All"), group);
    m_btnSelectNone = new QPushButton(tr("Select None"), group);
    connect(m_btnSelectAll, &QPushButton::clicked, this, [this]() { selectAllTracks(true); });
    connect(m_btnSelectNone, &QPushButton::clicked, this, [this]() { selectAllTracks(false); });

    auto *buttons = new QHBoxLayout();
    buttons->addWidget(m_lblTracks, 1);
    buttons->addWidget(m_btnSelectAll);
    buttons->addWidget(m_btnSelectNone);

    auto *layout = new QVBoxLayout(group);
    layout->addWidget(m_disc);
    layout->addLayout(m_areaLayout);
    layout->addWidget(m_trackList, 1);
    layout->addLayout(buttons);
    return group;
}

/* === Files === */

QStringList AddTaskDialog::chooseFiles(QWidget *parent)
{
    QSettings settings;
    const QStringList files = QFileDialog::getOpenFileNames(
        parent, tr("Select DSD Files"),
        settings.value("addtask/last_source_dir",
                       QStandardPaths::writableLocation(QStandardPaths::HomeLocation)).toString(),
        Extensions::fileDialogFilter());
    if (!files.isEmpty())
        settings.setValue("addtask/last_source_dir", QFileInfo(files.first()).absolutePath());
    return files;
}

QString AddTaskDialog::chooseDisc(QWidget *parent)
{
    const QString title = tr("Add Disc");
    QStringList choices;
    const QStringList recent = DiscSource::recent();
    for (const QString &source : recent) {
        if (DiscSource::isDisc(source))
            choices << source;
    }
    for (;;) {
        bool ok = false;
        const QString source = QInputDialog::getItem(
            parent, title,
            tr("Drive or network address of a player, such as %1 or 192.168.1.100:2002:")
                .arg(DiscSource::exampleDrive()),
            choices, 0, true, &ok).trimmed();
        if (!ok)
            return QString();
        if (DiscSource::isDisc(source))
            return source;
        QMessageBox::warning(parent, title,
                             tr("\"%1\" is not a drive or a network address with a port.")
                                 .arg(source));
        choices.prepend(source);
    }
}

void AddTaskDialog::addDisc(const QString &source)
{
    addFile(source);
    for (int i = 0; i < m_files.size(); ++i) {
        if (m_files.at(i).path == source)
            m_fileList->setCurrentRow(i);
    }
    updateSummary();
}

void AddTaskDialog::addPaths(const QStringList &paths)
{
    if (paths.isEmpty())
        return;
    ++m_searches;
    updateSummary();
    /* The destructor waits for the thread, so the dialog outlives this function */
    m_reader.start([this, paths]() {
        const QStringList files = findFiles(paths);
        QMetaObject::invokeMethod(this, [this, files]() {
            --m_searches;
            for (const QString &file : files)
                addFile(file);
            if (m_fileList->currentRow() < 0)
                m_fileList->setCurrentRow(0);
            updateSummary();
        }, Qt::QueuedConnection);
    });
}

void AddTaskDialog::addFile(const QString &path)
{
    int index = 0;
    while (index < m_files.size() && m_files.at(index).path != path)
        ++index;
    if (index < m_files.size()) {
        if (m_files.at(index).state != SourceFile::Unreadable)
            return;
        m_files[index] = SourceFile();
    } else {
        m_files.append(SourceFile());
        m_fileList->addItem(QString());
    }
    m_files[index].path = path;
    updateFileItem(index);
    if (index == m_fileList->currentRow())
        showSelectedFile();

    m_reader.start([this, path]() {
        QString error;
        const DiscInfo disc = DiscInfo::read(path, &error);
        QMetaObject::invokeMethod(this, [this, path, disc, error]() {
            fileRead(path, disc, error);
        }, Qt::QueuedConnection);
    });
}

void AddTaskDialog::addCopy(const QString &path, const DiscInfo &disc,
                            const std::shared_ptr<DiscCopy> &copy)
{
    SourceFile file;
    file.path = path;
    file.copy = copy;
    m_files.append(file);
    m_fileList->addItem(DiscSource::name(path));
    fileRead(path, disc, QString());
    if (m_fileList->currentRow() < 0)
        m_fileList->setCurrentRow(0);
}

void AddTaskDialog::fileRead(const QString &path, const DiscInfo &disc, const QString &error)
{
    for (int i = 0; i < m_files.size(); ++i) {
        SourceFile &file = m_files[i];
        if (file.path != path)
            continue;
        file.disc = disc;
        file.error = error;
        file.state = disc.isValid() ? SourceFile::Ready : SourceFile::Unreadable;
        if (disc.isValid()) {
            const int preferred = OptionsDialog::preferredChannelType();
            file.channelTypes.clear();
            for (const AreaInfo &area : disc.areas) {
                if (preferred == OptionsDialog::BOTH_AREAS || preferred == area.channelType)
                    file.channelTypes << area.channelType;
            }
            if (file.channelTypes.isEmpty())
                file.channelTypes << disc.areas.first().channelType;
            if (DiscSource::isDisc(path))
                DiscSource::remember(path);
        }
        updateFileItem(i);
        if (i == m_fileList->currentRow())
            showSelectedFile();
    }
    updateSummary();
}

void AddTaskDialog::updateFileItem(int index)
{
    const SourceFile &file = m_files.at(index);
    QListWidgetItem *item = m_fileList->item(index);
    const bool readable = (file.state == SourceFile::Ready);

    item->setText(readable && !file.disc.title.isEmpty() ? file.disc.title
                                                         : DiscSource::name(file.path));
    item->setToolTip(file.error.isEmpty() ? QDir::toNativeSeparators(file.path)
                                          : QDir::toNativeSeparators(file.path) + QLatin1Char('\n')
                                                + file.error);
    item->setIcon(file.state == SourceFile::Unreadable
                      ? style()->standardIcon(QStyle::SP_MessageBoxWarning) : QIcon());
}

void AddTaskDialog::removeSelectedFiles()
{
    const QList<QListWidgetItem *> items = m_fileList->selectedItems();
    for (QListWidgetItem *item : items) {
        const int index = m_fileList->row(item);
        m_files.removeAt(index);        /* first, the list then asks for its new current file */
        delete m_fileList->takeItem(index);
    }
    showSelectedFile();
    updateSummary();
}

AddTaskDialog::SourceFile *AddTaskDialog::selectedFile()
{
    const int row = m_fileList->currentRow();
    return row >= 0 && row < m_files.size() ? &m_files[row] : nullptr;
}

/* === Contents of the selected file === */

void AddTaskDialog::showSelectedFile()
{
    const SourceFile *file = selectedFile();
    if (!file)
        m_disc->setMessage(tr("Add files, or drop files and folders on the main window."));
    else if (file->state == SourceFile::Waiting)
        m_disc->setMessage(tr("Reading %1...").arg(DiscSource::name(file->path)));
    else if (file->state == SourceFile::Unreadable)
        m_disc->setMessage(tr("%1 is skipped: %2").arg(DiscSource::name(file->path),
                                                       file->error));
    else
        m_disc->setInfo(file->disc);

    if (file && file->state != SourceFile::Ready)
        file = nullptr;
    showAreas(file);
    showTracks(file);
}

void AddTaskDialog::showAreas(const SourceFile *file)
{
    while (QLayoutItem *item = m_areaLayout->takeAt(0)) {
        item->widget()->hide();
        item->widget()->deleteLater(); /* later, it can have the button that was clicked */
        delete item;
    }
    if (!file)
        return;

    auto *box = new QWidget(this);
    auto *layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(2);
    const auto addChoice = [this, file, box, layout](const QString &text,
                                                     const QList<int> &types) {
        auto *button = new QRadioButton(text, box);
        button->setChecked(types == file->channelTypes);
        connect(button, &QRadioButton::clicked, this, [this, types]() {
            if (SourceFile *current = selectedFile()) {
                current->channelTypes = types;
                showTracks(current);
                updateSummary();
            }
        });
        layout->addWidget(button);
    };
    QList<int> all;
    for (const AreaInfo &area : file->disc.areas) {
        const QString text = tr("%1: %2").arg(area.name(), area.summary());
        if (file->disc.areas.size() == 1)
            layout->addWidget(new QLabel(text, box));
        else
            addChoice(text, {area.channelType});
        all << area.channelType;
    }
    if (all.size() > 1)
        addChoice(tr("Both, each in its own folder"), all);
    m_areaLayout->addWidget(box);
}

void AddTaskDialog::showTracks(const SourceFile *file)
{
    const QSignalBlocker blocker(m_trackList);
    m_trackList->clear();
    m_btnSelectAll->setEnabled(file);
    m_btnSelectNone->setEnabled(file);
    updateTrackCount(file);

    m_trackList->setColumnHidden(COL_AREA, !file || file->channelTypes.size() < 2);
    if (!file)
        return;
    for (const int type : file->channelTypes) {
        const AreaInfo *area = file->disc.area(type);
        const QSet<int> skipped = file->skippedTracks.value(type);
        for (const TrackInfo &track : area->tracks) {
            auto *item = new QTreeWidgetItem(m_trackList);
            item->setData(COL_NUMBER, Qt::DisplayRole, track.number);
            item->setData(COL_NUMBER, CHANNEL_TYPE_ROLE, type);
            item->setCheckState(COL_NUMBER, skipped.contains(track.number) ? Qt::Unchecked
                                                                           : Qt::Checked);
            item->setText(COL_AREA, area->name());
            item->setText(COL_TITLE, track.title.isEmpty() ? tr("Track %1").arg(track.number)
                                                           : track.title);
            item->setText(COL_PERFORMER, track.performer);
            item->setText(COL_DURATION, Formatting::duration(track.seconds));
            item->setTextAlignment(COL_DURATION, Qt::AlignRight | Qt::AlignVCenter);
            item->setText(COL_ISRC, track.isrc);

            QStringList toolTip{track.title};
            if (!track.composer.isEmpty())
                toolTip << tr("Composer: %1").arg(track.composer);
            toolTip.removeAll(QString());
            item->setToolTip(COL_TITLE, toolTip.join(QLatin1Char('\n')).toHtmlEscaped());
        }
    }
}

void AddTaskDialog::updateTracks(QTreeWidgetItem *item)
{
    SourceFile *file = selectedFile();
    if (!file)
        return;
    const int number = item->data(COL_NUMBER, Qt::DisplayRole).toInt();
    QSet<int> &skipped = file->skippedTracks[item->data(COL_NUMBER, CHANNEL_TYPE_ROLE).toInt()];
    if (item->checkState(COL_NUMBER) == Qt::Checked)
        skipped.remove(number);
    else
        skipped.insert(number);
    updateTrackCount(file);
    updateSummary();
}

void AddTaskDialog::selectAllTracks(bool selected)
{
    SourceFile *file = selectedFile();
    if (!file)
        return;
    for (const int type : std::as_const(file->channelTypes)) {
        QSet<int> &skipped = file->skippedTracks[type];
        skipped.clear();
        if (!selected) {
            for (const TrackInfo &track : file->disc.area(type)->tracks)
                skipped.insert(track.number);
        }
    }
    showTracks(file);
    updateSummary();
}

void AddTaskDialog::updateTrackCount(const SourceFile *file)
{
    if (!file) {
        m_lblTracks->clear();
        return;
    }
    qsizetype total = 0;
    for (const int type : file->channelTypes)
        total += file->disc.area(type)->tracks.size();
    int selected = 0;
    double seconds = 0.0;
    const QList<DsdPipeParameters> list = parametersOf(*file, DsdPipeParameters());
    for (const DsdPipeParameters &param : list) {
        selected += param.selectedTrackCount();
        seconds += param.selectedSeconds();
    }
    m_lblTracks->setText(tr("%1 of %2 tracks selected, %3").arg(selected).arg(total)
                             .arg(Formatting::duration(seconds)));
}

/* === Result === */

/** One entry for each chosen area with selected tracks */
QList<DsdPipeParameters> AddTaskDialog::parametersOf(const SourceFile &file,
                                                     const DsdPipeParameters &settings) const
{
    QList<DsdPipeParameters> list;
    for (const int type : file.channelTypes) {
        DsdPipeParameters param = settings;
        param.source = file.path;
        param.copy = file.copy;
        param.sourceType = file.disc.sourceType;
        param.channelType = type;
        param.disc = file.disc;

        const QSet<int> skipped = file.skippedTracks.value(type);
        if (!skipped.isEmpty()) {
            QStringList numbers;
            for (const TrackInfo &track : param.area()->tracks) {
                if (!skipped.contains(track.number))
                    numbers << QString::number(track.number);
            }
            param.trackSpec = numbers.join(QLatin1Char(','));
        }
        if (param.selectedTrackCount() > 0)
            list << param;
    }
    if (list.size() > 1) {
        const auto folder = std::make_shared<AlbumFolder>();
        for (DsdPipeParameters &param : list)
            param.albumFolder = folder;
    }
    return list;
}

QList<DsdPipeParameters> AddTaskDialog::parameters() const
{
    const DsdPipeParameters settings = m_options->parameters();
    QList<DsdPipeParameters> list;
    for (const SourceFile &file : m_files) {
        if (file.state == SourceFile::Ready)
            list << parametersOf(file, settings);
    }
    return list;
}

/** What is in the way of adding the files, or an empty string */
QString AddTaskDialog::problem() const
{
    if (m_searches > 0)
        return tr("Searching for files...");
    if (m_files.isEmpty())
        return tr("No DSD files were found.");
    const auto waiting = std::count_if(m_files.begin(), m_files.end(), [](const SourceFile &file) {
        return file.state == SourceFile::Waiting;
    });
    if (waiting > 0)
        return tr("Reading files, %1 of %2 done...").arg(m_files.size() - waiting)
            .arg(m_files.size());
    if (std::none_of(m_files.begin(), m_files.end(), [](const SourceFile &file) {
            return file.state == SourceFile::Ready;
        }))
        return tr("Nothing could be read.");
    if (parameters().isEmpty())
        return tr("No tracks are selected.");
    return m_options->problem();
}

void AddTaskDialog::updateSummary()
{
    const QList<DsdPipeParameters> list = parameters();
    const QString missing = problem();
    m_btnAdd->setEnabled(missing.isEmpty());
    m_btnAdd->setText(list.size() > 1 ? tr("Add %1 to Queue").arg(list.size())
                                      : tr("Add to Queue"));
    if (!missing.isEmpty()) {
        m_lblSummary->setText(missing);
        return;
    }

    QSet<QString> converted;
    DsdPipeParameters::OutputSize total;
    for (const DsdPipeParameters &param : list) {
        const DsdPipeParameters::OutputSize size = param.outputSize();
        converted.insert(param.source);
        total.bytes += size.bytes;
        total.upperBound |= size.upperBound;
    }
    QString text;
    if (total.bytes > 0) {
        text = (total.upperBound ? tr("Expected output: at most %1") : tr("Expected output: %1"))
                   .arg(Formatting::size(total.bytes));
    }
    const qsizetype skipped = m_files.size() - converted.size();
    if (skipped > 0) {
        text += (text.isEmpty() ? QString() : QStringLiteral("   \u00b7   "))
                + tr("Skipped files: %1").arg(skipped);
    }
    m_lblSummary->setText(text);
}
