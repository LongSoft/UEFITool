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
#include "../../messages.h"
#include "../../treemodel.h"

struct ParserContext;

namespace MicrochipMessages {
enum MicrochipMessage {
    RangeSignatureInvalid = MessageFormats::Microchip + 1,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

// The directory leads to the copies of the controller's firmware and to its manifest. A copy of the directory can
// stand in front of the manifest, with the same offsets. All numbers are big-endian ones
// of 4 bytes
#define CONTROLLER_DIRECTORY_SIGNATURE 0x4D48464EUL // NFHM
#define CONTROLLER_DIRECTORY_VERSION   1
#define CONTROLLER_DIRECTORY_ENTRIES   3

typedef struct CONTROLLER_DIRECTORY_HEADER_ {
    UINT32 Signature;
    UINT8 Version[4];
    UINT8 FirmwareMajorVersion[4]; // The firmware shows both parts of its version as hexadecimal numbers
    UINT8 FirmwareMinorVersion[4];
} CONTROLLER_DIRECTORY_HEADER;

typedef struct CONTROLLER_DIRECTORY_ENTRY_ {
    UINT8 Offset[4]; // From the start of the first directory
    UINT8 Size[4];
    UINT8 PfrHeaderOffset[4]; // Of the Intel PFR block the data lies in, or 0
    UINT8 PfrHeaderSize[4];
} CONTROLLER_DIRECTORY_ENTRY;

// The manifest has lists of flash ranges for the controller to verify. All numbers are little-endian
#define CONTROLLER_MANIFEST_SIGNATURE 0x4E46504FUL // OPFN

typedef struct CONTROLLER_MANIFEST_HEADER_ {
    UINT32 Signature;
    UINT16 Revision;
    UINT8 Unknown1[18];
    UINT32 Size;
    UINT32 Unknown2;
} CONTROLLER_MANIFEST_HEADER;

// The first bytes of the ranges follow, then their last bytes, and then the key if the list has one
#define CONTROLLER_RANGE_LIST_MARKER     0xF701
#define CONTROLLER_RANGE_LIST_END_OFFSET 0x22 // Where the ends of all lists count from in the manifest

// The ends of the lists have 16 bits, so a manifest can't be larger than they allow
#define CONTROLLER_MANIFEST_MAX_SIZE (CONTROLLER_RANGE_LIST_END_OFFSET + 0xFFFFUL)

typedef struct CONTROLLER_RANGE_LIST_HEADER_ {
    UINT16 Marker;
    UINT16 End;
    UINT8 SignatureMethod; // CONTROLLER_SIGNATURE_...
    UINT8 Unknown1[2];
    UINT8 RangeCount;
    UINT32 Unknown2;
    UINT32 SignatureStart; // The first and the last byte of the signature in the flash
    UINT32 SignatureEnd;
} CONTROLLER_RANGE_LIST_HEADER;

// The bits of a signature method. The hash and the padding are 0 for SHA-256 and PKCS#1, which the controller
// takes for every other value too
#define CONTROLLER_SIGNATURE_KIND    0x0F
#define CONTROLLER_SIGNATURE_HASH    0x70
#define CONTROLLER_SIGNATURE_PADDING 0x80

// The kinds
#define CONTROLLER_SIGNATURE_NONE 0
#define CONTROLLER_SIGNATURE_RSA  2

#define CONTROLLER_RSA_EXPONENT 0x10001

// A page with the version of the BIOS, for the controller to compare with the one it keeps. Zeros fill the rest of
// the page
#define CONTROLLER_BIOS_VERSION_SIGNATURE 0x49564753UL // SGVI
#define CONTROLLER_BIOS_VERSION_PAGE_SIZE 0x1000
#define CONTROLLER_ROLLBACK_VERSION_DOT   17 // Where the dot in front of the two digits stands in the version

typedef struct CONTROLLER_BIOS_VERSION_HEADER_ {
    UINT32 Signature;
    char Version[21];  // Ends with a zero
    char BuildTime[7]; // Six digits and a zero
} CONTROLLER_BIOS_VERSION_HEADER;

// Restore previous packing rules
#pragma pack(pop)

#define MAX_VERIFIED_CONTROLLER_MANIFESTS    16
#define MAX_CONTROLLER_MANIFEST_HASHED_SIZES 4 // How often the size of the image is hashed at most

// The sizes of the data at an offset, or 0 if there is none
UINT32 controllerDirectorySize(const ByteReader & reader, const UINT32 offset);
UINT32 controllerManifestSize(const ByteReader & reader, const UINT32 offset);
UINT32 controllerBiosVersionSize(const ByteReader & reader, const UINT32 offset);

USTATUS parseControllerDirectory(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                 const UModelIndex & parent);
USTATUS parseControllerManifest(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                const UModelIndex & parent);
USTATUS parseControllerBiosVersion(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                   const UModelIndex & parent);

// Verifies the signatures of the flash ranges, once the address of the image is known
void verifyControllerManifests(ParserContext & context, const UModelIndex & root);

#endif // MICROCHIP_MANIFEST_H
