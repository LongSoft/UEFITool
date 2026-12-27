/* hashesdialog.cpp

  Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
  This program and the accompanying materials
  are licensed and made available under the terms and conditions of the BSD License
  which accompanies this distribution.  The full text of the license may be found at
  http://opensource.org/licenses/bsd-license.php

  THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
  WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

  */

#include "hashesdialog.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QHeaderView>
#include <QPushButton>
#include <QStandardItemModel>
#include <QTableWidget>
#include <QVBoxLayout>

#include "../common/crypto/sha1.h"
#include "../common/crypto/sha2.h"
#include "../common/crypto/sm3.h"
#include "../common/utility.h"
#include "../common/third-party/zlib/zlib.h"

typedef void (*HashFunction)(const void* data, unsigned long size, void* hash);

// The table shows a checksum as a number, with its highest byte first
static void putChecksum(const UINT32 checksum, void* hash)
{
    UINT8* const digest = static_cast<UINT8*>(hash);
    for (int i = 0; i < (int)sizeof(UINT32); i++)
        digest[i] = (UINT8)(checksum >> (8 * (sizeof(UINT32) - 1 - i)));
}

static void crc32Digest(const void* data, unsigned long size, void* hash)
{
    putChecksum((UINT32)crc32(0, static_cast<const Bytef*>(data), (uInt)size), hash);
}

// AMD's directories have this one
static void fletcher32Digest(const void* data, unsigned long size, void* hash)
{
    putChecksum(fletcher32(QByteArray::fromRawData(static_cast<const char*>(data), (int)size)), hash);
}

static const struct {
    const char* name;
    HashFunction function;
    int size;
} algorithms[] = {
    { "CRC32", crc32Digest, (int)sizeof(UINT32) },
    { "Fletcher32", fletcher32Digest, (int)sizeof(UINT32) },
    { "SHA1", sha1, SHA1_HASH_SIZE },
    { "SHA2-256", sha256, SHA256_HASH_SIZE },
    { "SHA2-384", sha384, SHA384_HASH_SIZE },
    { "SHA2-512", sha512, SHA512_HASH_SIZE },
    { "SM3", sm3, SM3_HASH_SIZE },
};
static const int algorithmCount = sizeof(algorithms) / sizeof(algorithms[0]);

enum HashColumns { AlgorithmColumn, HashColumn, HashColumnCount };

HashesDialog::HashesDialog(QWidget* parent)
    : QDialog(parent, Qt::WindowTitleHint | Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint),
      data(new QComboBox(this)),
      hashes(new QTableWidget(algorithmCount, HashColumnCount, this)),
      copy(NULL)
{
    data->setObjectName("data");
    hashes->setObjectName("hashes");
    hashes->setHorizontalHeaderLabels(QStringList() << tr("Algorithm") << tr("Hash"));
    hashes->verticalHeader()->hide();
    hashes->setEditTriggers(QAbstractItemView::NoEditTriggers);
    hashes->setSelectionBehavior(QAbstractItemView::SelectRows);
    hashes->setSelectionMode(QAbstractItemView::SingleSelection);
    hashes->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
    for (int i = 0; i < algorithmCount; i++) {
        QTableWidgetItem* const hash = new QTableWidgetItem();
        hash->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        hashes->setItem(i, AlgorithmColumn, new QTableWidgetItem(algorithms[i].name));
        hashes->setItem(i, HashColumn, hash);
    }
    hashes->selectRow(0);

    QDialogButtonBox* const buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    copy = buttons->addButton(tr("&Copy hash"), QDialogButtonBox::ActionRole);
    copy->setShortcut(QKeySequence::Copy);

    QVBoxLayout* const layout = new QVBoxLayout(this);
    layout->addWidget(data);
    layout->addWidget(hashes);
    layout->addWidget(buttons);

    connect(data, SIGNAL(currentIndexChanged(int)), this, SLOT(showHashes()));
    connect(hashes, SIGNAL(cellDoubleClicked(int, int)), this, SLOT(copyHash()));
    connect(copy, SIGNAL(clicked()), this, SLOT(copyHash()));
    connect(buttons, SIGNAL(rejected()), this, SLOT(reject()));
}

// What an item doesn't have stays in the list in gray
void HashesDialog::addData(const QString & name, const QByteArray & bytes)
{
    contents.append(bytes);
    data->addItem(tr("%1, %2h bytes").arg(name, QString::number(bytes.size(), 16).toUpper()));
    QStandardItemModel* const entries = qobject_cast<QStandardItemModel*>(data->model());
    if (bytes.isEmpty() && entries)
        entries->item(data->count() - 1)->setEnabled(false);
}

void HashesDialog::setItem(const UModelIndex & index)
{
    const TreeModel* const model = static_cast<const TreeModel*>(index.model());
    const QString text = model->text(index);
    const QString name = model->name(index);
    const QString title = text.isEmpty() ? name : name + " | " + text;
    setWindowTitle(tr("Hashes: %1").arg(title));
    data->blockSignals(true);
    data->clear();
    contents.clear();
    addData(tr("Whole item"), model->full(index));
    addData(tr("Body"), model->body(index));
    addData(tr("Uncompressed data"), model->uncompressedData(index));
    data->setCurrentIndex(0);
    data->blockSignals(false);
    showHashes();
    adjustSize();
}

void HashesDialog::showHashes()
{
    if (data->currentIndex() < 0)
        return;
    const QByteArray & bytes = contents[data->currentIndex()];
    QApplication::setOverrideCursor(Qt::WaitCursor);
    for (int i = 0; i < algorithmCount; i++) {
        QByteArray hash(algorithms[i].size, 0);
        algorithms[i].function(bytes.constData(), (unsigned long)bytes.size(), hash.data());
        hashes->item(i, HashColumn)->setText(QString::fromLatin1(hash.toHex().toUpper()));
    }
    QApplication::restoreOverrideCursor();
    hashes->resizeColumnsToContents();
}

void HashesDialog::copyHash()
{
    const int row = hashes->currentRow();
    if (row >= 0)
        QApplication::clipboard()->setText(hashes->item(row, HashColumn)->text());
}
