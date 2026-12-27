/* intel_fit.h

Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHWARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The firmware interface table (FIT), by which Intel's processors find what they need before the BIOS starts.
 */

#ifndef INTEL_FIT_H
#define INTEL_FIT_H

#include <vector>

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

class ByteReader;
struct ParserContext;
struct RawAreaSearch;

namespace FitMessages {
enum FitMessage {
    AreaEmpty = MessageFormats::Fit + 1,
    TableTooBig = MessageFormats::Fit + 2,
    HeaderSizeZero = MessageFormats::Fit + 3,
    ChecksumInvalidBitClear = MessageFormats::Fit + 4,
    ChecksumInvalid = MessageFormats::Fit + 5,
    HeaderTypeInvalid = MessageFormats::Fit + 6,
    SeveralKeyManifests = MessageFormats::Fit + 7,
    SeveralBootPolicies = MessageFormats::Fit + 8,
    SecondHeader = MessageFormats::Fit + 9,
    EntryMissing = MessageFormats::Fit + 10,
    EntryOutsideImage = MessageFormats::Fit + 11,
    CandidateTooSmall = MessageFormats::Fit + 12,
    CandidateNotReferenced = MessageFormats::Fit + 13,
    Found = MessageFormats::Fit + 14,
    AcmMissing = MessageFormats::Fit + 15,
    TooManyEntries = MessageFormats::Fit + 16,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

// The address of the FIT is this far below 4 GB
#define INTEL_FIT_POINTER_OFFSET 0x40

// https://cdrdv2-public.intel.com/599500/Firmware-Interface-Table-BIOS-Specification-r1p4.pdf
typedef struct INTEL_FIT_ENTRY_ {
    LE_UINT64 Address; // Of the component
    union {
        LittleEndianBits<UINT32, 0, 24>
            Size; // Of the component, which many entries leave out. The header's counts the entries
        LittleEndianBits<UINT32, 24, 8> Reserved;
    };
    LE_UINT16 Version; // Minor in the lower byte, major in the upper one
    union {
        LittleEndianBits<UINT8, 0, 7> Type;          // One of INTEL_FIT_TYPE_*
        LittleEndianBits<UINT8, 7, 1> ChecksumValid; // The checksum counts only if this is set
    };
    UINT8 Checksum; // All bytes of the component and this one add up to zero. The header's is of the table
} INTEL_FIT_ENTRY;

// The first entry is the header, with the signature in place of the address
#define INTEL_FIT_SIGNATURE      0x2020205F5449465FULL // "_FIT_   "
#define INTEL_FIT_HEADER_VERSION 0x0100
// Larger tables are damaged or made up. Each entry is followed, and would only fill the tree
#define INTEL_FIT_MAX_ENTRIES 0x100
// An entry that points here leads nowhere
#define INTEL_FIT_ADDRESS_PLACEHOLDER 0xFFFFFFFFULL
// The sizes of startup modules are counted in units of this many bytes
#define INTEL_FIT_STARTUP_MODULE_SIZE_UNIT 16
// The bit ChecksumValid in the byte it shares with the type
#define INTEL_FIT_CHECKSUM_VALID_BIT 0x80

#define INTEL_FIT_TYPE_HEADER                     0x00
#define INTEL_FIT_TYPE_MICROCODE                  0x01
#define INTEL_FIT_TYPE_STARTUP_AC_MODULE          0x02
#define INTEL_FIT_TYPE_DIAG_AC_MODULE             0x03
#define INTEL_FIT_TYPE_PLATFORM_BOOT_POLICY       0x04
#define INTEL_FIT_TYPE_FIT_RESET_STATE            0x06
#define INTEL_FIT_TYPE_BIOS_STARTUP_MODULE        0x07
#define INTEL_FIT_TYPE_TPM_POLICY                 0x08
#define INTEL_FIT_TYPE_BIOS_POLICY                0x09
#define INTEL_FIT_TYPE_TXT_POLICY                 0x0A
#define INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST    0x0B
#define INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY     0x0C
#define INTEL_FIT_TYPE_FSP_BOOT_MANIFEST          0x0D
#define INTEL_FIT_TYPE_CSE_SECURE_BOOT            0x10
#define INTEL_FIT_TYPE_VAB_PROVISIONING_TABLE     0x1A
#define INTEL_FIT_TYPE_VAB_KEY_MANIFEST           0x1B
#define INTEL_FIT_TYPE_VAB_IMAGE_MANIFEST         0x1C
#define INTEL_FIT_TYPE_VAB_IMAGE_HASH_DESCRIPTORS 0x1D
#define INTEL_FIT_TYPE_SACM_DEBUG_RECORD          0x2C
#define INTEL_FIT_TYPE_ACM_FEATURE_POLICY         0x2D
#define INTEL_FIT_TYPE_SCRTM_ERROR_RECORD         0x2E
#define INTEL_FIT_TYPE_JMP_DEBUG_POLICY           0x2F
#define INTEL_FIT_TYPE_OEM_RESERVED_30            0x30
#define INTEL_FIT_TYPE_OEM_RESERVED_70            0x70
#define INTEL_FIT_TYPE_EMPTY                      0x7F
// Types 30h to 70h are each platform manufacturer's own, so their number alone tells nothing
#define INTEL_FIT_TYPE_IS_OEM(type)                                                                               \
    ((type) >= INTEL_FIT_TYPE_OEM_RESERVED_30 && (type) <= INTEL_FIT_TYPE_OEM_RESERVED_70)

// What an entry for a TXT or TPM policy has in place of the address in this version: the policy is a bit behind an
// index register
#define INTEL_FIT_POLICY_VERSION_INDEX_IO 0
typedef struct INTEL_FIT_INDEX_IO_ADDRESS_ {
    LE_UINT16 IndexRegisterAddress;
    LE_UINT16 DataRegisterAddress;
    UINT8 AccessWidthInBytes;
    UINT8 BitPosition;
    LE_UINT16 Index;
} INTEL_FIT_INDEX_IO_ADDRESS;

// Restore previous packing rules
#pragma pack(pop)

UString intelFitEntryTypeName(const UINT8 type);

// The size of the table at the offset, or 0 if there is none
UINT32 intelFitSize(RawAreaSearch & search, const UINT32 offset);
// The items show what the table itself says. What the entries lead to needs the addresses of the image
USTATUS parseIntelFit(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                      const UModelIndex & parent);

// Finds the table that the FIT pointer leads to, once the addresses of the image are known, and adds to the items
// of its entries what they lead to. The modules and manifests there are verified and shown in the Security tab
void followIntelFit(ParserContext & context, const UModelIndex & image);

#endif // INTEL_FIT_H
