/* amd_microcode.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 AMD microcode updates.
 */

#ifndef AMD_MICROCODE_H
#define AMD_MICROCODE_H

#include "../../basetypes.h"
#include "../../bytereader.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// Some firmware has this tag right in front of each microcode
#define AMD_MICROCODE_TAG      "$UCODEVS"
#define AMD_MICROCODE_TAG_SIZE 8

// The high byte of every loader ID. From the second ID on, the data size counts 10h bytes, and the initialization
// flag holds its high byte
#define AMD_MICROCODE_LOADER_ID_HIGH_BYTE  0x80
#define AMD_MICROCODE_LOADER_ID_LARGE_DATA 0x8005
#define AMD_MICROCODE_DATA_SIZE_UNIT       0x10

// Updates of older loaders with one of these data sizes have a size of their own, whatever the family
#define AMD_MICROCODE_DATA_SIZE_SMALL 0x10
#define AMD_MICROCODE_SIZE_SMALL      0x200
#define AMD_MICROCODE_DATA_SIZE_LARGE 0x20
#define AMD_MICROCODE_SIZE_LARGE      0x3C0

// The dates in a header are BCD, and no update was dated outside these years
#define AMD_MICROCODE_FIRST_YEAR 0x2001
#define AMD_MICROCODE_LAST_YEAR  0x2029
#define AMD_MICROCODE_LAST_MONTH 0x12
#define AMD_MICROCODE_LAST_DAY   0x31

// The vendor ID that the chipset fields hold when they aren't zero
#define AMD_PCI_VENDOR_ID 0x1022

// The load control of an update, up to this value, or AAh, which some updates have; what it means isn't known
#define AMD_MICROCODE_LOAD_CONTROL_MAX   0x0F
#define AMD_MICROCODE_LOAD_CONTROL_OTHER 0xAA
// The reserved bytes are 00h, or AAh in the same updates
#define AMD_MICROCODE_RESERVED_OTHER 0xAA

// The family in the middle of every processor signature the short form in a header stands for
#define AMD_CPUID_BASE_FAMILY 0xF

// Make sure we use right packing rules
#pragma pack(push, 1)

typedef struct AMD_MICROCODE_HEADER_ {
    LE_UINT16 DateYear;
    UINT8 DateDay;
    UINT8 DateMonth;
    LE_UINT32 UpdateRevision;
    LE_UINT16 LoaderID;
    UINT8 DataSize;
    UINT8 InitializationFlag;
    LE_UINT32 DataChecksum;
    LE_UINT16 NorthBridgeVEN_ID;
    LE_UINT16 NorthBridgeDEV_ID;
    LE_UINT16 SouthBridgeVEN_ID;
    LE_UINT16 SouthBridgeDEV_ID;
    LE_UINT16 ProcessorSignature;
    UINT8 NorthBridgeREV_ID;
    UINT8 SouthBridgeREV_ID;
    UINT8 BiosApiRevision;
    UINT8 LoadControl;
    UINT8 Reserved_1E;
    UINT8 Reserved_1F;
} AMD_MICROCODE_HEADER;

// The size of the data the header gives, 0 if it gives none
UINT32 amdMicrocodeGetDataSize(const AMD_MICROCODE_HEADER* ucodeHeader);
// The size of the update, without its tag: from the header, or else from the family it is for
UINT32 amdMicrocodeGetSize(const AMD_MICROCODE_HEADER* ucodeHeader);
// The processor signature of CPUID that the short form in the header stands for
UINT32 amdMicrocodeGetCpuId(const AMD_MICROCODE_HEADER* ucodeHeader);
// The date of the update, with the known wrong dates of some headers corrected
UINT16 amdMicrocodeGetYear(const AMD_MICROCODE_HEADER* ucodeHeader);
UINT8 amdMicrocodeGetMonth(const AMD_MICROCODE_HEADER* ucodeHeader);
UINT8 amdMicrocodeGetDay(const AMD_MICROCODE_HEADER* ucodeHeader);
// The size of the tag at the offset, 0 if there is none
UINT32 amdMicrocodeTagSize(const ByteReader & reader, const UINT64 offset);

#pragma pack(pop)

// Whether the header has the values of a microcode update
bool amdMicrocodeHeaderValid(const AMD_MICROCODE_HEADER* ucodeHeader);
// Adds the updates in the body of an image section of the AMD microcode file
USTATUS searchForAmdMicrocode(ParserContext & context, const UModelIndex & index);
// Adds a microcode update, with the tag in front of it if it has one
USTATUS parseAmdMicrocodeHeader(ParserContext & context, const UByteArray & microcode, const UINT32 localOffset,
                                const UModelIndex & parent, UModelIndex & index);

#endif // AMD_MICROCODE_H
