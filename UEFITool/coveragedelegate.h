/* coveragedelegate.h

  Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
  This program and the accompanying materials
  are licensed and made available under the terms and conditions of the BSD License
  which accompanies this distribution.  The full text of the license may be found at
  http://opensource.org/licenses/bsd-license.php

  THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
  WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

  */

#ifndef COVERAGEDELEGATE_H
#define COVERAGEDELEGATE_H

#include <QHeaderView>
#include <QStyledItemDelegate>

// Shows with an icon how much of an item hashes and signatures cover, and their worst result. The shape of the
// icon tells both, so that nobody needs to see its color, and the model has the words for the tooltip
class CoverageDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    // The width of a column that shows nothing but the icon
    static int columnWidth();

    void paint(QPainter* painter, const QStyleOptionViewItem & option, const QModelIndex & index) const override;
    QSize sizeHint(const QStyleOptionViewItem & option, const QModelIndex & index) const override;
};

// The header of the tree, with an icon over the column of the icons, which is too narrow for a title
class CoverageHeader : public QHeaderView {
public:
    // Takes the settings of the header it replaces, as the window's form has them
    explicit CoverageHeader(const QHeaderView & replaced, QWidget* parent);

protected:
    void paintSection(QPainter* painter, const QRect & rect, int logicalIndex) const override;
};

#endif // COVERAGEDELEGATE_H
