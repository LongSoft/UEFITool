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

#include <QAbstractProxyModel>
#include <QIcon>
#include <QPainter>
#include <QPixmapCache>
#include <QStyle>

#include "../common/records.h"
#include "../common/treemodel.h"
#include "../common/types.h"

static const int iconSize = 16;
static const int iconMargin = 6; // On both sides of the icon

// The icon of a result, as in the names of the files. Only a valid result has another one for a part of the item:
// a wrong hash matters more than how much it covers, which the tooltip tells
static QString iconName(const UINT8 coverage, const UINT8 result, const UINT8 kind)
{
    QString name = "not-verified";
    if (result == IntegrityResults::Invalid)
        name = "invalid";
    else if (result == IntegrityResults::Valid)
        name = coverage == ItemCoverage::Full ? "valid" : "partial";
    if (kind == CoverageKinds::Hash)
        name = "hash-" + name;
    return name;
}

// The pixels are those of the screen, so that the icon is sharp at any scale
static QPixmap scaledIcon(const QString & name, const qreal pixelRatio)
{
    const int pixels = qRound(iconSize * pixelRatio);
    const QString key = QString("coverage-%1-%2").arg(name, QString::number(pixels));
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
    painter.end();
    pixmap.setDevicePixelRatio(pixelRatio);
    QPixmapCache::insert(key, pixmap);
    return pixmap;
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
    // A view can show the tree through a model that adds lines of its own, which nothing covers
    const QAbstractProxyModel* shown = qobject_cast<const QAbstractProxyModel*>(index.model());
    const QModelIndex item = shown ? shown->mapToSource(index) : index;
    if (!item.isValid())
        return;
    const TreeModel* model = static_cast<const TreeModel*>(item.model());
    const UINT8 coverage = model->coverage(item);
    if (coverage == ItemCoverage::None)
        return;

    const QString name = iconName(coverage, model->coverageResult(item), model->coverageKind(item));
    drawInTheMiddle(painter, option.rect, option.direction,
                    scaledIcon(name, painter->device()->devicePixelRatioF()));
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

    drawInTheMiddle(painter, rect, layoutDirection(),
                    scaledIcon("column", painter->device()->devicePixelRatioF()));
}
