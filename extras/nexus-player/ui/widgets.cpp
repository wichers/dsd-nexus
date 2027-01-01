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

#include <QBuffer>
#include <QImageReader>
#include <QPainter>
#include <QPainterPath>
#include <QProxyStyle>
#include <QStyleOptionSlider>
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

/* === CoverView === */

namespace {

constexpr QSize LARGEST_COVER(1120, 1120);

} // namespace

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
    update();
}

void CoverView::paintEvent(QPaintEvent * /*event*/)
{
    QPainter painter(this);
    const QSize shape = m_image.isNull() ? QSize(1, 1) : m_image.size();
    QRect area(QPoint(0, 0), shape.scaled(size(), Qt::KeepAspectRatio));
    area.moveCenter(rect().center());
    if (!m_image.isNull()) {
        painter.drawImage(area, m_image.scaled(area.size() * devicePixelRatio(), Qt::IgnoreAspectRatio,
                                               Qt::SmoothTransformation));
        return;
    }
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Theme::PANEL);
    painter.drawRoundedRect(area, Theme::RADIUS, Theme::RADIUS);
    const int margin = area.width() * 35 / 100;
    QRectF speaker = area.adjusted(margin, margin, -margin, -margin);
    speaker.translate(speaker.width() / 6, 0);      /* It is in the left part of its square */
    Icons::draw(&painter, speaker, Icons::Shape::Speaker, Theme::FAINT);
}

/* === JumpSlider === */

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
    setFocusPolicy(Qt::NoFocus);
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
    painter.fillPath(path, Theme::LINE);
    if (sliderPosition() > minimum()) {
        painter.setClipRect(QRectF(0, 0, sliderPosition() == maximum() ? width() : center.x(), height()));
        painter.fillPath(path, Theme::ACCENT);
        painter.setClipping(false);
    }
    if (isEnabled() && (m_handle == Handle::Always || underMouse() || isSliderDown())) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(Theme::ACCENT);
        painter.drawEllipse(center, HANDLE_SIZE / 2.0, HANDLE_SIZE / 2.0);
    }
}
