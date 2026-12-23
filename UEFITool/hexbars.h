/* hexbars.h

  Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
  This program and the accompanying materials
  are licensed and made available under the terms and conditions of the BSD License
  which accompanies this distribution.  The full text of the license may be found at
  http://opensource.org/licenses/bsd-license.php

  THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
  WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

  */

#ifndef HEXBARS_H
#define HEXBARS_H

#include <QWidget>

class QHexView;

// The columns of the grid that the bars above a hex view share, so that their fields and buttons line up
enum HexBarColumns { HexBarKind, HexBarField, HexBarButtons, HexBarRest };

// The bars above a hex view: the search, and below it the way to an offset
class HexBars : public QWidget {
    Q_OBJECT

public:
    explicit HexBars(QHexView* view, QWidget* parent = NULL);
};

#endif // HEXBARS_H
