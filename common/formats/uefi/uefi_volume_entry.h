/* uefi_volume_entry.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The entries in the extended header of firmware volumes.
 */

#ifndef UEFI_VOLUME_ENTRY_H
#define UEFI_VOLUME_ENTRY_H

#include "../../basetypes.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

class ItemInfo;

// What the entries say about their volume
struct VolumeEntries {
    UString name;         // Empty without an entry for it
    UINT32 invalidOffset; // Of the first entry with a wrong size, or 0
};

// Reads the entries between the offsets, which are in the volume's data, and adds their lines to its info
VolumeEntries readVolumeEntries(const UByteArray & volume, const UINT32 offset, const UINT32 end, ItemInfo & info);

#endif // UEFI_VOLUME_ENTRY_H
