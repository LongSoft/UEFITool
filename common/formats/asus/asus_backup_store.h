/* asus_backup_store.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The store in which ASUS keeps serial numbers and network addresses of a board.
 */

#ifndef ASUS_BACKUP_STORE_H
#define ASUS_BACKUP_STORE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

#define ASUS_BACKUP_SIGNATURE  0x53555341UL // ASUS
#define ASUS_BACKUP_SIGNATURE2 0x24504B42UL // BKP$
#define ASUS_BACKUP_SIZE       0x1000       // One block of the flash, as the store doesn't state its size

// The size of the store at the offset, or 0 if there is none
UINT32 asusBackupStoreSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseAsusBackupStore(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent);

#endif // ASUS_BACKUP_STORE_H
