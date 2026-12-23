/* hexbars.cpp

  Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
  This program and the accompanying materials
  are licensed and made available under the terms and conditions of the BSD License
  which accompanies this distribution.  The full text of the license may be found at
  http://opensource.org/licenses/bsd-license.php

  THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
  WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

  */

#include "hexbars.h"

#include <QGridLayout>
#include <QStyleOptionToolButton>

#include "hexoffsetbar.h"
#include "hexsearchbar.h"

// The style is asked for a button with an arrow, as it gives one with a text other margins
QSize HexBarButton::sizeHint() const
{
    QStyleOptionToolButton option;
    initStyleOption(&option);
    option.text.clear();
    option.features = QStyleOptionToolButton::Arrow;
    option.toolButtonStyle = Qt::ToolButtonIconOnly;
    const QSize contents = iconSize().expandedTo(fontMetrics().size(Qt::TextSingleLine, "Aa"));
    return style()->sizeFromContents(QStyle::CT_ToolButton, &option, contents, this);
}

HexBars::HexBars(QHexView* view, QWidget* parent) : QWidget(parent)
{
    QGridLayout* rows = new QGridLayout(this);
    rows->setContentsMargins(0, 2, 0, 2);
    rows->setSpacing(4);
    rows->setColumnStretch(HexBarField, 1);
    const HexSearchBar* search = new HexSearchBar(view, rows, 0);
    new HexOffsetBar(view, rows, 1, search->textIndent());
}
