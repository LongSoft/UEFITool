/* hashesdialog.h

  Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
  This program and the accompanying materials
  are licensed and made available under the terms and conditions of the BSD License
  which accompanies this distribution.  The full text of the license may be found at
  http://opensource.org/licenses/bsd-license.php

  THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
  WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

  */

#ifndef HASHESDIALOG_H
#define HASHESDIALOG_H

#include <QByteArray>
#include <QDialog>

#include "../common/treemodel.h"

class QComboBox;
class QPushButton;
class QTableWidget;

// The window with all hashes of an item, its body or its unpacked data
class HashesDialog : public QDialog {
    Q_OBJECT

public:
    explicit HashesDialog(QWidget* parent = NULL);
    void setItem(const UModelIndex & index);

private slots:
    void showHashes();
    void copyHash();

private:
    void addData(const QString & name, const QByteArray & bytes);

    QComboBox* data;
    QTableWidget* hashes;
    QPushButton* copy;
    QList<QByteArray> contents; // In the order of the list
};

#endif // HASHESDIALOG_H
