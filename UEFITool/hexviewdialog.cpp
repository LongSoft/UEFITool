/* hexviewdialog.cpp

 Copyright (c) 2016, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include "hexviewdialog.h"

#include <QClipboard>
#include <QHBoxLayout>
#include <QMenu>
#include <QMimeData>

HexViewDialog::HexViewDialog(QWidget* parent)
    : QDialog(parent, Qt::WindowTitleHint | Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint),
      ui(new Ui::HexViewDialog),
      hexView(NULL),
      searchBar(NULL)
{
    // Create UI
    ui->setupUi(this);
    hexView = new QHexView(this);
    hexView->setReadOnly(true);
    hexView->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(hexView, SIGNAL(customContextMenuRequested(QPoint)), this, SLOT(showCopyMenu(QPoint)));
    searchBar = new HexSearchBar(hexView, this);
    QHBoxLayout* const bars = new QHBoxLayout();
    bars->addWidget(searchBar, 1);
    bars->addWidget(new HexOffsetBar(hexView, this));
    ui->layout->addLayout(bars);
    ui->layout->addWidget(hexView);
    hexView->setFocus();
}

HexViewDialog::~HexViewDialog()
{
    delete hexView;
    delete ui;
}

void HexViewDialog::setFont(const QFont & font)
{
    hexView->setFont(font);
}

// Programs that know bytes on the clipboard get them as they are, the others a text with one character for each
static void copyBytes(const QByteArray & bytes)
{
    QMimeData* const data = new QMimeData();
    data->setData("application/octet-stream", bytes);
    data->setText(QString::fromLatin1(bytes.constData(), (int)bytes.size()));
    QApplication::clipboard()->setMimeData(data);
}

// Without a selection both entries are gray: a right click doesn't move the cursor, so nothing shows which byte
// would be copied
void HexViewDialog::showCopyMenu(const QPoint & position)
{
    const bool hasSelection = hexView->hexCursor()->hasSelection();
    QMenu menu(this);
    QAction* const copyAsHex = menu.addAction(tr("Copy as hex"));
    QAction* const copyAsBytes = menu.addAction(tr("Copy as bytes"));
    copyAsHex->setEnabled(hasSelection);
    copyAsBytes->setEnabled(hasSelection);
    const QAction* const chosen = menu.exec(hexView->viewport()->mapToGlobal(position));
    if (chosen == copyAsHex)
        hexView->copy(true);
    else if (chosen == copyAsBytes)
        copyBytes(hexView->selectedBytes());
}

void HexViewDialog::setItem(const UModelIndex & index, HexViewType type)
{
    const TreeModel* model = static_cast<const TreeModel*>(index.model());
    UString itemName = model->name(index);
    UString itemText = model->text(index);

    // Set hex data and dialog title
    QByteArray hexdata;
    UString dialogTitle;

    switch (type) {
        case fullHexView:
            dialogTitle = UString("Hex view: ");
            hexdata = model->full(index);
            break;
        case bodyHexView:
            dialogTitle = UString("Body hex view: ");
            hexdata = model->body(index);
            break;
        case uncompressedHexView:
            dialogTitle = UString("Uncompressed hex view: ");
            hexdata = model->uncompressedData(index);
            break;
    }

    dialogTitle += itemText.isEmpty() ? itemName : itemName + " | " + itemText;
    setWindowTitle(dialogTitle);
    hexView->setData(hexdata);
    hexView->setFont(QApplication::font());
}
