/* microchip_manifest.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The directory and the manifest next to the firmware of some Microchip embedded controllers.
 */

#ifndef MICROCHIP_MANIFEST_H
#define MICROCHIP_MANIFEST_H

#include "../../basetypes.h"
#include "../../bytereader.h"
#include "../../treemodel.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

// The directory leads to the copies of the controller's firmware and to its manifest. A copy of the directory can
// stand in front of the manifest, with the same offsets. All numbers are big-endian
#define CONTROLLER_DIRECTORY_SIGNATURE 0x4D48464EUL // NFHM
#define CONTROLLER_DIRECTORY_VERSION   1
#define CONTROLLER_DIRECTORY_ENTRIES   3

typedef struct CONTROLLER_DIRECTORY_HEADER_ {
    UINT32 Signature;
    UINT32 Version;
    UINT32 FirmwareVersion;
    UINT32 Unknown;
} CONTROLLER_DIRECTORY_HEADER;

typedef struct CONTROLLER_DIRECTORY_ENTRY_ {
    UINT32 Offset; // From the start of the first directory
    UINT32 Size;
    UINT32 PfrHeaderOffset; // Of the Intel PFR block the data lies in, or 0
    UINT32 PfrHeaderSize;
} CONTROLLER_DIRECTORY_ENTRY;

// The manifest has lists of flash ranges for the controller to verify. All numbers are little-endian
#define CONTROLLER_MANIFEST_SIGNATURE 0x4E46504FUL // OPFN

typedef struct CONTROLLER_MANIFEST_HEADER_ {
    UINT32 Signature;
    UINT8 Unknown1[20];
    UINT32 Size;
    UINT32 Unknown2;
} CONTROLLER_MANIFEST_HEADER;

// The first bytes of the ranges follow, then their last bytes, and then the key if the list has one
#define CONTROLLER_RANGE_LIST_MARKER     0xF701
#define CONTROLLER_RANGE_LIST_END_OFFSET 0x22 // Where the ends of all lists count from in the manifest

typedef struct CONTROLLER_RANGE_LIST_HEADER_ {
    UINT16 Marker;
    UINT16 End;
    UINT8 Unknown1[3];
    UINT8 RangeCount;
    UINT32 Unknown2;
    UINT32 SignatureStart; // The first and the last byte of the signature in the flash
    UINT32 SignatureEnd;
} CONTROLLER_RANGE_LIST_HEADER;

// Restore previous packing rules
#pragma pack(pop)

#define MAX_VERIFIED_CONTROLLER_MANIFESTS    16
#define MAX_CONTROLLER_MANIFEST_HASHED_SIZES 4 // How often the size of the image is hashed at most

// The sizes of both at an offset, or 0 if there is none
UINT32 controllerDirectorySize(const ByteReader & reader, const UINT32 offset);
UINT32 controllerManifestSize(const ByteReader & reader, const UINT32 offset);

USTATUS parseControllerDirectory(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                 const UModelIndex & parent);
USTATUS parseControllerManifest(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                const UModelIndex & parent);

// Verifies the signatures of the flash ranges, once the address of the image is known
void verifyControllerManifests(ParserContext & context, const UModelIndex & root);

#endif // MICROCHIP_MANIFEST_H
