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

#define VOLUME_SIGNATURE_EXPONENT 0x10001 // Of the keys of signed volumes, which store none
#define MAX_VERIFIED_VOLUMES      32      // Of one image: each signature takes an RSA operation and a hash of all

// What the entries say about their volume
struct VolumeEntries {
    UString name;          // Empty without an entry for it
    UINT32 invalidOffset;  // Of the first entry with a wrong size, or 0
    UINT8 signature;       // What verifying the volume's signature found (IntegrityResults), or 0 without one
    UINT16 hashAlgorithm;  // Of the signature, or 0 for an unknown kind
    bool signatureChecked; // An RSA operation was done
};

// Reads the entries between the offsets, which are in the volume's data, and adds their lines to its info. A
// signature covers the volume from the end, and is verified only when verify is set
VolumeEntries readVolumeEntries(const UByteArray & volume, const UINT32 offset, const UINT32 end,
                                const bool verify, ItemInfo & info);

#endif // UEFI_VOLUME_ENTRY_H
