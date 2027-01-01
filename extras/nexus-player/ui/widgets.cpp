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

#include "widgets.h"
#include "icons.h"
#include "theme.h"

#include <QPainter>
#include <QTextLayout>

/* === ElidedLabel === */

ElidedLabel::ElidedLabel(int maximumLines, const QColor &color, QWidget *parent)
    : QLabel(parent)
    , m_maximumLines(maximumLines)
    , m_color(color)
{
    setTextFormat(Qt::PlainText);
    setWordWrap(true);          /* Makes layouts ask for heightForWidth() */
}

int ElidedLabel::heightForWidth(int width) const
{
    return static_cast<int>(linesFor(width).size()) * fontMetrics().lineSpacing();
}

QSize ElidedLabel::sizeHint() const
{
    return QSize(0, fontMetrics().lineSpacing());
}

QStringList ElidedLabel::linesFor(int width) const
{
    const QString line = text().simplified();
    QTextLayout layout(line, font());
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(option);
    QStringList lines;
    layout.beginLayout();
    for (QTextLine part = layout.createLine(); part.isValid(); part = layout.createLine()) {
        if (lines.size() == m_maximumLines - 1) {
            lines << fontMetrics().elidedText(line.mid(part.textStart()), Qt::ElideRight, width);
            break;
        }
        part.setLineWidth(width);
        lines << line.mid(part.textStart(), part.textLength()).trimmed();
    }
    layout.endLayout();
    return lines;
}

void ElidedLabel::paintEvent(QPaintEvent * /*event*/)
{
    QPainter painter(this);
    painter.setPen(m_color);
    QRect area(0, 0, width(), fontMetrics().lineSpacing());
    const QStringList lines = linesFor(width());
    for (const QString &line : lines) {
        painter.drawText(area, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, line);
        area.translate(0, area.height());
    }
}

/* === HintButton === */

HintButton::HintButton(QWidget *parent)
    : QAbstractButton(parent)
{
    setFocusPolicy(Qt::NoFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void HintButton::paintEvent(QPaintEvent * /*event*/)
{
    constexpr int ICON_SIZE = 72;
    constexpr int SPACING = 16;
    QPainter painter(this);
    QRect textArea(0, 0, width(), fontMetrics().height());
    textArea.moveTop((height() - ICON_SIZE - SPACING - textArea.height()) / 2 + ICON_SIZE + SPACING);
    Icons::draw(&painter, QRect((width() - ICON_SIZE) / 2, textArea.top() - SPACING - ICON_SIZE, ICON_SIZE, ICON_SIZE),
                Icons::Shape::Play, Theme::FAINT);
    painter.setPen(Theme::MUTED);
    painter.drawText(textArea, Qt::AlignCenter, fontMetrics().elidedText(text(), Qt::ElideRight, width()));
}

/* === SpeakerCover === */

void SpeakerCover::paintMissing(QPainter &painter, const QRect &area)
{
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Theme::PANEL);
    painter.drawRoundedRect(area, Theme::RADIUS, Theme::RADIUS);
    const int margin = area.width() * 35 / 100;
    QRectF speaker = area.adjusted(margin, margin, -margin, -margin);
    speaker.translate(speaker.width() / 6, 0);      /* It is in the left part of its square */
    Icons::draw(&painter, speaker, Icons::Shape::Speaker, Theme::FAINT);
}
