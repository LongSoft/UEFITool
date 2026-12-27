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
#include <QMenu>
#include <QMimeData>
#include <QScrollBar>

HexViewDialog::HexViewDialog(QWidget* parent)
    : QDialog(parent, Qt::WindowTitleHint | Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint),
      ui(new Ui::HexViewDialog),
      hexView(NULL)
{
    // Create UI
    ui->setupUi(this);
    hexView = new QHexView(this);
    hexView->setReadOnly(true);
    hexView->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(hexView, SIGNAL(customContextMenuRequested(QPoint)), this, SLOT(showCopyMenu(QPoint)));
    ui->layout->addWidget(new HexBars(hexView, this));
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
    fitWidth();
}

// The lines of the hex view are as wide as the font makes them. The window gets the width at which they fit beside
// the vertical scroll bar, which can come and go, and keeps its height
void HexViewDialog::fitWidth()
{
    // With an automatic width, the view limits itself to that of its lines
    hexView->setAutoWidth(true);
    int width = hexView->maximumWidth();
    hexView->setAutoWidth(false);
    hexView->setMaximumWidth(QWIDGETSIZE_MAX);

    const QScrollBar* const scrollBar = hexView->verticalScrollBar();
    if (!scrollBar->isVisible())
        width += scrollBar->sizeHint().width();
    const QMargins margins = ui->layout->contentsMargins();
    width += margins.left() + margins.right();
    resize(qMax(width, minimumSizeHint().width()), height());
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
    QAction* const copyAsHex = menu.addAction(tr("Copy as &hex"));
    QAction* const copyAsBytes = menu.addAction(tr("Copy as &bytes"));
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
    setFont(QApplication::font());
}
