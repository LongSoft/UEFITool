/* hexoffsetbar.h

  Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
  This program and the accompanying materials
  are licensed and made available under the terms and conditions of the BSD License
  which accompanies this distribution.  The full text of the license may be found at
  http://opensource.org/licenses/bsd-license.php

  THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
  WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

  */

#ifndef HEXOFFSETBAR_H
#define HEXOFFSETBAR_H

#include <QObject>
#include <QString>

class QGridLayout;
class QHexView;
class QLabel;
class QLineEdit;

// The bar above a hex view that goes to an offset in its data. Its widgets are in a row of a grid
class HexOffsetBar : public QObject {
    Q_OBJECT

public:
    HexOffsetBar(QHexView* view, QGridLayout* rows, const int row, const int textIndent);

public slots:
    void activate();

protected:
    bool eventFilter(QObject* watched, QEvent* event);

private slots:
    void clearProblem();
    void goToOffset();

private:
    void showProblem(const QString & text);

    QHexView* hexView;
    QLineEdit* offset;
    QLabel* problem; // Why the cursor stays where it is
};

#endif // HEXOFFSETBAR_H
