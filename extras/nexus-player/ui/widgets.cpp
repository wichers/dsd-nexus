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

#include <QApplication>
#include <QBuffer>
#include <QImageReader>
#include <QPainter>
#include <QProxyStyle>
#include <QResizeEvent>

/* === ElidedLabel === */

ElidedLabel::ElidedLabel(QWidget *parent)
    : QLabel(parent)
{
    setTextFormat(Qt::PlainText);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
}

void ElidedLabel::paintEvent(QPaintEvent * /*event*/)
{
    QPainter painter(this);
    const QRect area = contentsRect();
    style()->drawItemText(&painter, area, static_cast<int>(alignment()) | Qt::TextSingleLine, palette(), isEnabled(),
                          fontMetrics().elidedText(text(), Qt::ElideRight, area.width()), foregroundRole());
}

/* === CoverView === */

namespace {

constexpr QSize LARGEST_COVER(1120, 1120);

} // namespace

CoverView::CoverView(QWidget *parent)
    : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    hide();
}

void CoverView::setCover(const QByteArray &file)
{
    if (file == m_file)
        return;                 /* The tracks of an album have the same cover */
    m_file = file;
    QBuffer buffer(&m_file);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    /* Scans of booklets can be much larger than the window */
    const QSize size = reader.size();
    if (size.width() > LARGEST_COVER.width() || size.height() > LARGEST_COVER.height())
        reader.setScaledSize(size.scaled(LARGEST_COVER, Qt::KeepAspectRatio));
    m_image = reader.read();
    setVisible(!m_image.isNull());
    update();
}

void CoverView::paintEvent(QPaintEvent * /*event*/)
{
    QRect area(QPoint(0, 0), m_image.size().scaled(size(), Qt::KeepAspectRatio));
    area.moveCenter(rect().center());
    const QImage image = m_image.scaled(area.size() * devicePixelRatio(), Qt::IgnoreAspectRatio,
                                        Qt::SmoothTransformation);
    QPainter(this).drawImage(area, image);
}

void CoverView::resizeEvent(QResizeEvent *event)
{
    setFixedWidth(event->size().height());
}

/* === JumpSlider === */

namespace {

class JumpStyle : public QProxyStyle
{
public:
    /* Without a name it takes the style of the system instead of that of the program */
    JumpStyle() : QProxyStyle(QApplication::style()->name()) {}

    int styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget,
                  QStyleHintReturn *data) const override
    {
        if (hint == SH_Slider_AbsoluteSetButtons)
            return Qt::LeftButton;
        return QProxyStyle::styleHint(hint, option, widget, data);
    }
};

} // namespace

JumpSlider::JumpSlider(QWidget *parent)
    : QSlider(Qt::Horizontal, parent)
{
    auto *jumpStyle = new JumpStyle;
    jumpStyle->setParent(this);
    setStyle(jumpStyle);
    setFocusPolicy(Qt::NoFocus);
    connect(this, &QSlider::actionTriggered, this, [this] { emit moved(sliderPosition()); });
}
