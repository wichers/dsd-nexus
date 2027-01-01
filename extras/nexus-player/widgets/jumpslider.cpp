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

#include "jumpslider.h"

#include <QPainter>
#include <QPainterPath>
#include <QProxyStyle>
#include <QStyleOptionSlider>

namespace {

constexpr int GROOVE_HEIGHT = 4;
constexpr int HANDLE_SIZE = 14;

/** Where the handle is and what a click does; the slider draws itself */
class JumpStyle : public QProxyStyle
{
public:
    JumpStyle() : QProxyStyle(QStringLiteral("fusion")) {}

    int styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget,
                  QStyleHintReturn *data) const override
    {
        if (hint == SH_Slider_AbsoluteSetButtons)
            return Qt::LeftButton;
        return QProxyStyle::styleHint(hint, option, widget, data);
    }
};

} // namespace

JumpSlider::JumpSlider(Handle handle, QWidget *parent)
    : QSlider(Qt::Horizontal, parent)
    , m_handle(handle)
{
    auto *jumpStyle = new JumpStyle;
    jumpStyle->setParent(this);
    setStyle(jumpStyle);
    setAttribute(Qt::WA_Hover);
    connect(this, &QSlider::actionTriggered, this, [this] { emit moved(sliderPosition()); });
}

void JumpSlider::paintEvent(QPaintEvent * /*event*/)
{
    QStyleOptionSlider option;
    initStyleOption(&option);
    const QRectF handle = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, this);
    const QPointF center(handle.center().x(), height() / 2.0);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setOpacity(isEnabled() ? 1.0 : 0.4);
    const QRectF groove(0, center.y() - GROOVE_HEIGHT / 2.0, width(), GROOVE_HEIGHT);
    QPainterPath path;
    path.addRoundedRect(groove, GROOVE_HEIGHT / 2.0, GROOVE_HEIGHT / 2.0);
    painter.fillPath(path, palette().color(QPalette::Mid));
    if (sliderPosition() > minimum()) {
        painter.setClipRect(QRectF(0, 0, sliderPosition() == maximum() ? width() : center.x(), height()));
        painter.fillPath(path, palette().color(QPalette::Highlight));
        painter.setClipping(false);
    }
    if (isEnabled() && (m_handle == Handle::Always || underMouse() || isSliderDown())) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(palette().color(QPalette::Highlight));
        painter.drawEllipse(center, HANDLE_SIZE / 2.0, HANDLE_SIZE / 2.0);
    }
}
