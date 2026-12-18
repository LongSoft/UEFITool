/* coveragedelegate.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include "coveragedelegate.h"

#include <QIcon>
#include <QPainter>
#include <QPixmapCache>
#include <QStyle>

#include "../common/records.h"
#include "../common/treemodel.h"
#include "../common/types.h"

static const int iconSize = 16;
static const int iconMargin = 6;         // On both sides of the icon
static const int darkestLightBase = 128; // A darker background has light text on it

// The colors are told apart by color-blind people too
struct ResultColors {
    const char* name; // In the names of the icon files
    QRgb onLight;
    QRgb onDark;
};
static const ResultColors validColors = { "valid", 0xFF0067B8, 0xFF62B4F7 };
static const ResultColors invalidColors = { "invalid", 0xFFC23A12, 0xFFFF8B5E };
static const ResultColors notVerifiedColors = { "not-verified", 0xFF68707C, 0xFFAAB2BD };

static const ResultColors & colorsOf(const UINT8 result)
{
    switch (result) {
        case IntegrityResults::Valid:   return validColors;
        case IntegrityResults::Invalid: return invalidColors;
    }
    return notVerifiedColors;
}

// The files hold the shape only, which takes the color here. The pixels are those of the screen, so that the icon
// is sharp at any scale
static QPixmap tintedIcon(const QString & name, const QColor & color, const qreal pixelRatio)
{
    const int pixels = qRound(iconSize * pixelRatio);
    const QString key = QString("coverage-%1-%2-%3").arg(name, color.name(), QString::number(pixels));
    QPixmap pixmap;
    if (QPixmapCache::find(key, &pixmap))
        return pixmap;

    QIcon icon;
    icon.addFile(QString(":/coverage/%1-16.png").arg(name));
    icon.addFile(QString(":/coverage/%1-32.png").arg(name));
    icon.addFile(QString(":/coverage/%1-48.png").arg(name));
    pixmap = QPixmap(pixels, pixels);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    icon.paint(&painter, pixmap.rect());
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(pixmap.rect(), color);
    painter.end();
    pixmap.setDevicePixelRatio(pixelRatio);
    QPixmapCache::insert(key, pixmap);
    return pixmap;
}

// A selected row has its icon in the color of its text, as the background can be any color
static QColor iconColor(const QStyleOptionViewItem & option, const ResultColors & colors)
{
    if (option.state & QStyle::State_Selected) {
        const bool isActive = option.state & QStyle::State_Active;
        const QPalette::ColorGroup group = isActive ? QPalette::Active : QPalette::Inactive;
        return option.palette.color(group, QPalette::HighlightedText);
    }
    const bool isDark = option.palette.color(QPalette::Base).lightness() < darkestLightBase;
    const QRgb color = isDark ? colors.onDark : colors.onLight;
    return QColor(color);
}

static void drawInTheMiddle(QPainter* painter, const QRect & rect, const Qt::LayoutDirection direction,
                            const QPixmap & icon)
{
    const QRect place = QStyle::alignedRect(direction, Qt::AlignCenter, QSize(iconSize, iconSize), rect);
    painter->drawPixmap(place.topLeft(), icon);
}

int CoverageDelegate::columnWidth()
{
    return iconSize + 2 * iconMargin;
}

void CoverageDelegate::paint(QPainter* painter, const QStyleOptionViewItem & option,
                             const QModelIndex & index) const
{
    QStyledItemDelegate::paint(painter, option, index);
    const TreeModel* model = static_cast<const TreeModel*>(index.model());
    const UINT8 coverage = model->coverage(index);
    if (coverage == ItemCoverage::None)
        return;

    const ResultColors & colors = colorsOf(model->coverageResult(index));
    QString shape = coverage == ItemCoverage::Full ? "full-" : "partial-";
    if (model->coverageKind(index) == CoverageKinds::Hash)
        shape = "hash-" + shape;
    const QPixmap icon =
        tintedIcon(shape + colors.name, iconColor(option, colors), painter->device()->devicePixelRatioF());
    drawInTheMiddle(painter, option.rect, option.direction, icon);
}

QSize CoverageDelegate::sizeHint(const QStyleOptionViewItem & option, const QModelIndex & index) const
{
    return QStyledItemDelegate::sizeHint(option, index).expandedTo(QSize(columnWidth(), iconSize));
}

CoverageHeader::CoverageHeader(const QHeaderView & replaced, QWidget* parent)
    : QHeaderView(replaced.orientation(), parent)
{
    setSectionsMovable(replaced.sectionsMovable());
    setSectionsClickable(replaced.sectionsClickable());
    setCascadingSectionResizes(replaced.cascadingSectionResizes());
    setDefaultSectionSize(replaced.defaultSectionSize());
    setStretchLastSection(replaced.stretchLastSection());
    setDefaultAlignment(replaced.defaultAlignment());
}

void CoverageHeader::paintSection(QPainter* painter, const QRect & rect, int logicalIndex) const
{
    // The style can leave the painter with a clip or a pen of its own
    painter->save();
    QHeaderView::paintSection(painter, rect, logicalIndex);
    painter->restore();
    if (logicalIndex != TreeColumns::Coverage || !rect.isValid())
        return;

    const QColor color = palette().color(QPalette::ButtonText);
    drawInTheMiddle(painter, rect, layoutDirection(),
                    tintedIcon("column", color, painter->device()->devicePixelRatioF()));
}
