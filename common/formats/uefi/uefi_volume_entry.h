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

#pragma pack(push, 1)

// Extended header entry
// The extended header entries follow each other and are
// terminated by ExtHeaderType EFI_FV_EXT_TYPE_END
#define EFI_FV_EXT_TYPE_END 0x0000
typedef struct EFI_FIRMWARE_VOLUME_EXT_ENTRY_ {
    LE_UINT16 ExtEntrySize;
    LE_UINT16 ExtEntryType;
} EFI_FIRMWARE_VOLUME_EXT_ENTRY;

// GUID that maps OEM file types to GUIDs
#define EFI_FV_EXT_TYPE_OEM_TYPE 0x0001
typedef struct EFI_FIRMWARE_VOLUME_EXT_HEADER_OEM_TYPE_ {
    EFI_FIRMWARE_VOLUME_EXT_ENTRY Header;
    LE_UINT32 TypeMask;
    //EFI_GUID                    Types[];
} EFI_FIRMWARE_VOLUME_EXT_HEADER_OEM_TYPE;

#define EFI_FV_EXT_TYPE_GUID_TYPE 0x0002
typedef struct EFI_FIRMWARE_VOLUME_EXT_ENTRY_GUID_TYPE_ {
    EFI_FIRMWARE_VOLUME_EXT_ENTRY Header;
    EFI_GUID FormatType;
    //UINT8 Data[];
} EFI_FIRMWARE_VOLUME_EXT_ENTRY_GUID_TYPE;

// The bytes in use, from the start of the volume on
#define EFI_FV_EXT_TYPE_USED_SIZE_TYPE 0x0003
typedef struct EFI_FIRMWARE_VOLUME_EXT_ENTRY_USED_SIZE_TYPE_ {
    EFI_FIRMWARE_VOLUME_EXT_ENTRY Header;
    LE_UINT32 UsedSize;
} EFI_FIRMWARE_VOLUME_EXT_ENTRY_USED_SIZE_TYPE;

#pragma pack(pop)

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
