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

#include "hexoffsetbar.h"
#include "hexsearchbar.h"

HexBars::HexBars(QHexView* view, QWidget* parent) : QWidget(parent)
{
    QGridLayout* rows = new QGridLayout(this);
    rows->setContentsMargins(0, 2, 0, 2);
    rows->setSpacing(4);
    rows->setColumnStretch(HexBarField, 1);
    const HexSearchBar* search = new HexSearchBar(view, rows, 0);
    new HexOffsetBar(view, rows, 1, search->textIndent());
}
