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

#include "sidebar.h"
#include "icons.h"
#include "pipeline/disclibrary.h"
#include "slimbar.h"

#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>

namespace {

constexpr int PICTURE_SIZE = 32;
constexpr int DETAIL_ICON_SIZE = 12;
constexpr int SIGN_SIZE = 16;
constexpr int MARGIN = 8;           /* Left and right of the content */
constexpr int PADDING = 5;          /* Above and below it */
constexpr int GAP = 9;
constexpr int BAR_HEIGHT = 5;
constexpr int BAR_GAP = 4;
constexpr int RADIUS = 6;

QFont smallFont(QFont font)
{
    font.setPointSizeF(font.pointSizeF() * 0.9);
    return font;
}

class EntryDelegate : public QStyledItemDelegate
{
public:
    explicit EntryDelegate(EntryList *list) : QStyledItemDelegate(list), m_list(list) {}

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const int text = QFontMetrics(option.font).height() + QFontMetrics(smallFont(option.font)).height();
        const bool hasBar = m_list->look(index.row()).percent >= 0.0;
        return {100, qMax(PICTURE_SIZE, text + (hasBar ? BAR_GAP + BAR_HEIGHT : 0)) + 2 * PADDING};
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const EntryLook look = m_list->look(index.row());
        const bool isSelected = option.state & QStyle::State_Selected;
        const QPalette &palette = option.palette;
        const QColor text = palette.color(isSelected ? QPalette::HighlightedText : QPalette::WindowText);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        QPainterPath frame;
        frame.addRoundedRect(option.rect.adjusted(0, 0, 0, -1), RADIUS, RADIUS);
        if (isSelected) {
            painter->fillPath(frame, palette.color(QPalette::Highlight));
        } else if (option.state & QStyle::State_MouseOver) {
            QColor hover = text;
            hover.setAlphaF(0.07f);
            painter->fillPath(frame, hover);
        }
        if ((option.state & QStyle::State_HasFocus) && (option.state & QStyle::State_KeyboardFocusChange)) {
            painter->setPen(toneColor(isSelected ? Tone::Normal : Tone::Accent, palette));
            painter->drawPath(frame);
        }

        QRect content = option.rect.adjusted(MARGIN, PADDING, -MARGIN, -PADDING);
        paintPicture(painter, QRect(content.left(), content.center().y() - PICTURE_SIZE / 2 + 1,
                                    PICTURE_SIZE, PICTURE_SIZE), look, isSelected ? text : pictureColor(look, palette));
        content.setLeft(content.left() + PICTURE_SIZE + GAP);
        if (!look.sign.isEmpty()) {
            const QRect sign(content.right() - SIGN_SIZE + 1, content.center().y() - SIGN_SIZE / 2 + 1,
                             SIGN_SIZE, SIGN_SIZE);
            Icons::paint(painter, sign, look.sign, text);
            content.setRight(sign.left() - GAP / 2);
        }
        paintWords(painter, content, option.font, look, text,
                   isSelected ? text : toneColor(look.tone, palette), isSelected, palette);
        painter->restore();
    }

private:
    static QColor pictureColor(const EntryLook &look, const QPalette &palette)
    {
        return toneColor(look.tone == Tone::Bad ? Tone::Bad : Tone::Muted, palette);
    }

    static void paintPicture(QPainter *painter, const QRect &area, const EntryLook &look, const QColor &color)
    {
        if (look.picture.isNull()) {
            Icons::paint(painter, area.adjusted(7, 7, -7, -7), look.icon, color);
            return;
        }
        QRect shape(QPoint(0, 0), look.picture.size().scaled(area.size(), Qt::KeepAspectRatio));
        shape.moveCenter(area.center());
        painter->drawImage(shape, look.picture);
    }

    static void paintWords(QPainter *painter, const QRect &area, const QFont &font, const EntryLook &look,
                           const QColor &text, const QColor &detail, bool isSelected, const QPalette &palette)
    {
        const QFont detailFont = smallFont(font);
        const QFontMetrics titleMetrics(font);
        const QFontMetrics detailMetrics(detailFont);
        const bool hasBar = look.percent >= 0.0;
        const int height = titleMetrics.height() + detailMetrics.height()
            + (hasBar ? BAR_GAP + BAR_HEIGHT : 0);
        int top = area.center().y() - height / 2 + 1;

        painter->setFont(font);
        painter->setPen(text);
        painter->drawText(QRect(area.left(), top, area.width(), titleMetrics.height()),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          titleMetrics.elidedText(look.title, Qt::ElideRight, area.width()));
        top += titleMetrics.height();

        QRect line(area.left(), top, area.width(), detailMetrics.height());
        if (!look.detailIcon.isEmpty()) {
            Icons::paint(painter, QRect(line.left(), line.center().y() - DETAIL_ICON_SIZE / 2 + 1,
                                        DETAIL_ICON_SIZE, DETAIL_ICON_SIZE), look.detailIcon, detail);
            line.setLeft(line.left() + DETAIL_ICON_SIZE + 5);
        }
        painter->setFont(detailFont);
        painter->setPen(detail);
        painter->drawText(line, Qt::AlignLeft | Qt::AlignVCenter,
                          detailMetrics.elidedText(look.detail, Qt::ElideRight, line.width()));
        if (hasBar) {
            const QRect bar(area.left(), line.bottom() + 1 + BAR_GAP, area.width(), BAR_HEIGHT);
            SlimBar::paint(painter, bar, look.percent, isSelected ? text : toneColor(Tone::Accent, palette), text);
        }
    }

    EntryList *m_list;
};

QLabel *createHeading(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    QFont font = smallFont(label->font());
    font.setBold(true);
    label->setFont(font);
    label->setForegroundRole(QPalette::PlaceholderText);
    label->setContentsMargins(MARGIN, 10, 0, 2);
    return label;
}

} // namespace

/* === EntryList === */

EntryList::EntryList(const Look &look, QWidget *parent)
    : QListView(parent)
    , m_look(look)
{
    setItemDelegate(new EntryDelegate(this));
    setFrameShape(QFrame::NoFrame);
    setMouseTracking(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setResizeMode(QListView::Adjust);
    viewport()->setBackgroundRole(QPalette::Window);
}

void EntryList::fitHeight()
{
    int height = 0;
    for (int row = 0; row < model()->rowCount(); ++row)
        height += sizeHintForRow(row);
    scheduleDelayedItemsLayout();
    setFixedHeight(height);
}

/* === Sidebar === */

Sidebar::Sidebar(DiscLibrary &library, QMenu *openMenu, const AlbumLook &look, QWidget *parent)
    : QWidget(parent)
    , m_library(library)
    , m_open(new QPushButton(Icons::icon(QStringLiteral("plus")), tr("Open"), this))
    , m_albums(new EntryList(look, this))
    , m_activity(new EntryList([this](int row) { return m_activityLooks.value(row); }, this))
    , m_activityModel(new QStandardItemModel(1, 1, this))
    , m_activityLooks{EntryLook()}
{
    m_open->setObjectName(QStringLiteral("open"));
    m_open->setMenu(openMenu);

    m_albums->setObjectName(QStringLiteral("albums"));
    m_albums->setAccessibleName(tr("Discs"));
    m_albums->setModel(&library);
    m_albums->setSelectionMode(QAbstractItemView::ExtendedSelection);

    m_activity->setObjectName(QStringLiteral("activity"));
    m_activity->setAccessibleName(tr("Activity"));
    m_activity->setModel(m_activityModel);
    m_activity->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 10, 8, 10);
    layout->setSpacing(2);
    layout->addWidget(m_open);
    layout->addWidget(createHeading(tr("Discs"), this));
    layout->addWidget(m_albums, 1);
    layout->addWidget(createHeading(tr("Activity"), this));
    layout->addWidget(m_activity);

    /* Only one of the two lists has a selection */
    const auto keepOne = [this](EntryList *other) {
        if (m_isSelecting)
            return;
        const QScopedValueRollback<bool> selecting(m_isSelecting, true);
        other->clearSelection();
        emit selectionChanged();
    };
    connect(m_albums->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this, keepOne] {
        if (!m_albums->selectionModel()->hasSelection() && m_activity->selectionModel()->hasSelection())
            return;     /* A selected album was closed while the queue is shown */
        keepOne(m_activity);
    });
    connect(m_activity->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this, keepOne] {
        if (m_activity->selectionModel()->isRowSelected(QueueRow))
            keepOne(m_albums);
    });
    /* What replaces an entry that goes away */
    connect(&m_library, &DiscLibrary::merged, this, [this](int id, int intoId) {
        QItemSelectionModel *selection = m_albums->selectionModel();
        const QModelIndex album = m_library.index(m_library.rowOf(intoId));
        if (selection->isRowSelected(m_library.rowOf(id)) && !selection->isSelected(album))
            selection->select(album, QItemSelectionModel::Select);
    });
    connect(&m_library, &QAbstractItemModel::rowsRemoved, this, [this](const QModelIndex &, int first) {
        if (m_library.count() > 0 && !m_albums->selectionModel()->hasSelection() && !isQueueSelected())
            selectAlbums({m_library.at(qMin(first, m_library.count() - 1)).id});
    });
    connect(m_activity, &QListView::clicked, this, [this](const QModelIndex &index) {
        if (index.row() == CopyRow)
            emit copyActivated();
    });
    m_activity->fitHeight();
}

QList<int> Sidebar::selectedAlbums() const
{
    QList<int> ids;
    QModelIndexList rows = m_albums->selectionModel()->selectedRows();
    std::sort(rows.begin(), rows.end());
    for (const QModelIndex &row : std::as_const(rows))
        ids << m_library.at(row.row()).id;
    return ids;
}

void Sidebar::selectAlbums(const QList<int> &ids)
{
    QList<int> rows;
    for (const int id : ids) {
        if (m_library.rowOf(id) >= 0)
            rows << m_library.rowOf(id);
    }
    const QModelIndex first = rows.isEmpty() ? QModelIndex() : m_library.index(rows.first());
    /* A selection of thousands of single rows is very slow, one of a few ranges is not */
    std::sort(rows.begin(), rows.end());
    QItemSelection selection;
    for (qsizetype from = 0, to = 0; from < rows.size(); from = to) {
        while (to < rows.size() && rows.at(to) - rows.at(from) == to - from)
            ++to;
        selection.select(m_library.index(rows.at(from)), m_library.index(rows.at(to - 1)));
    }
    {
        const QScopedValueRollback<bool> selecting(m_isSelecting, true);
        m_activity->clearSelection();
        m_albums->selectionModel()->setCurrentIndex(first, QItemSelectionModel::NoUpdate);
        m_albums->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);
        m_albums->scrollTo(first);
    }
    emit selectionChanged();
}

void Sidebar::selectAllAlbums()
{
    QList<int> ids;
    for (int row = 0; row < m_library.count(); ++row)
        ids << m_library.at(row).id;
    selectAlbums(ids);
}

void Sidebar::selectQueue()
{
    m_activity->setCurrentIndex(m_activityModel->index(QueueRow, 0));
}

bool Sidebar::isQueueSelected() const
{
    return m_activity->selectionModel()->isRowSelected(QueueRow);
}

void Sidebar::updateAlbums()
{
    m_albums->viewport()->update();
}

void Sidebar::setQueue(const EntryLook &look)
{
    const bool hadBar = m_activityLooks.at(QueueRow).percent >= 0.0;
    m_activityLooks[QueueRow] = look;
    m_activityModel->setData(m_activityModel->index(QueueRow, 0), look.title);
    m_activity->viewport()->update();       /* The model has only the title, which stays the same */
    if (hadBar != (look.percent >= 0.0))
        m_activity->fitHeight();
}

void Sidebar::setCopy(const EntryLook *look)
{
    const bool wasShown = m_activityModel->rowCount() > CopyRow;
    if (!look) {
        m_activityModel->setRowCount(CopyRow);
        m_activityLooks.resize(CopyRow);
    } else {
        m_activityLooks.resize(CopyRow + 1);
        m_activityLooks[CopyRow] = *look;
        m_activityModel->setRowCount(CopyRow + 1);
        m_activityModel->setData(m_activityModel->index(CopyRow, 0), look->title);
        m_activity->viewport()->update();
    }
    if (wasShown != (look != nullptr))
        m_activity->fitHeight();
}
