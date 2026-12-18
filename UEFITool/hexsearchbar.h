/* hexsearchbar.h

  Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
  This program and the accompanying materials
  are licensed and made available under the terms and conditions of the BSD License
  which accompanies this distribution.  The full text of the license may be found at
  http://opensource.org/licenses/bsd-license.php

  THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
  WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

  */

#ifndef HEXSEARCHBAR_H
#define HEXSEARCHBAR_H

#include <QByteArray>
#include <QString>
#include <QVector>
#include <QWidget>

class QComboBox;
class QHexView;
class QLabel;
class QLineEdit;
class QToolButton;

// The bytes a search looks for. Only the bits of the mask are compared, so a byte can stand for any, or for a
// letter of any case
struct HexSearchByte {
    uchar value;
    uchar mask;
};
typedef QVector<HexSearchByte> HexSearchPattern;

// The bar on top of a hex view that finds text or bytes in its data
class HexSearchBar : public QWidget {
    Q_OBJECT

public:
    explicit HexSearchBar(QHexView* view, QWidget* parent = NULL);

public slots:
    void activate();

protected:
    bool eventFilter(QObject* watched, QEvent* event);

private slots:
    void findNext();
    void findPrevious();
    void updateState();

private:
    void find(const bool backward);
    void showProblem(const QString & text);
    QVector<HexSearchPattern> patterns() const;

    QHexView* hexView;
    QLineEdit* pattern;
    QComboBox* kind;
    QToolButton* matchCase;
    QLabel* problem;    // Why nothing was found
    qint64 foundOffset; // Of the last match, or -1. The view can't select a match of one byte
};

#endif // HEXSEARCHBAR_H
