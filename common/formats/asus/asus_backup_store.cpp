/* asus_backup_store.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of ASUS's backup store, called through the table of formats.
 */

#include "asus_backup_store.h"

#include "../../bytereader.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

UINT32 asusBackupStoreSize(RawAreaSearch & search, const UINT32 offset)
{
    UINT32 signature = 0;
    if (!search.reader.read((UINT64)offset + sizeof(signature), signature)
        || signature != ASUS_BACKUP_SIGNATURE2
        || !search.reader.fits(offset, ASUS_BACKUP_SIZE))
        return 0;
    return ASUS_BACKUP_SIZE;
}

// What is in the store belongs to one board and its owner, so nothing of it is ever shown
USTATUS parseAsusBackupStore(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent)
{
    context.model->addItem(localOffset, Types::VendorData, Subtypes::AsusVendorData, UString("ASUS backup store"),
                           UString(), UString(), UByteArray(), data, UByteArray(),
                           fixedStateInRawArea(context.model, parent), parent);
    return U_SUCCESS;
}
