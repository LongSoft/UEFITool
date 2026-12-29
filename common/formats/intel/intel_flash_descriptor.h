/* intel_flash_descriptor.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The flash descriptor at the start of an Intel image: its map, the sections of components, regions and
 masters, the straps and the VSCC table.
 */

#ifndef INTEL_FLASH_DESCRIPTOR_H
#define INTEL_FLASH_DESCRIPTOR_H

#include <vector>

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

class ItemInfo;
struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

// Flash descriptor header
typedef struct FLASH_DESCRIPTOR_HEADER_ {
    UINT8 ReservedVector[16]; // Reserved for ARM ResetVector, the EC region pointer from Skylake on
    LE_UINT32 Signature;      // 0x0FF0A55A
} FLASH_DESCRIPTOR_HEADER;

// Flash descriptor signature
#define FLASH_DESCRIPTOR_SIGNATURE 0x0FF0A55A

// Descriptor region size
#define FLASH_DESCRIPTOR_SIZE 0x1000

// Maximum base value in descriptor map
#define FLASH_DESCRIPTOR_MAX_BASE 0xE0

// A map dword left erased, as descriptors leave the maps of tables they don't have
#define FLASH_DESCRIPTOR_MAP_ERASED 0xFFFFFFFF

// Descriptor version was reserved in older firmware
#define FLASH_DESCRIPTOR_VERSION_INVALID 0xFFFFFFFF
// The only known version found in Coffee Lake
#define FLASH_DESCRIPTOR_VERSION_MAJOR 1
#define FLASH_DESCRIPTOR_VERSION_MINOR 0

// Descriptor version present in Coffee Lake and newer
typedef struct _FLASH_DESCRIPTOR_VERSION {
    union {
        LittleEndianBits<UINT32, 0, 14> Reserved;
        LittleEndianBits<UINT32, 14, 7> Minor;
        LittleEndianBits<UINT32, 21, 11> Major;
    };
} FLASH_DESCRIPTOR_VERSION;

// Descriptor map
// Base fields are storing bits [11:4] of actual base addresses, all other bits are 0
typedef struct FLASH_DESCRIPTOR_MAP_ {
    // FLMAP0
    union {
        LittleEndianBits<UINT32, 0, 8> ComponentBase;
        LittleEndianBits<UINT32, 8, 2> NumberOfFlashChips; // Zero-based number of flash chips installed on board
        LittleEndianBits<UINT32, 16, 8> RegionBase;
        LittleEndianBits<UINT32, 24, 3> NumberOfRegions; // Reserved in v2 descriptor
    };
    union {
        // FLMAP 1
        LittleEndianBits<UINT32, 0, 8> MasterBase;
        // Zero-based number of flash masters, three bits wide
        LittleEndianBits<UINT32, 8, 3> NumberOfMasters;
        LittleEndianBits<UINT32, 16, 8> PchStrapsBase;
        LittleEndianBits<UINT32, 24, 8>
            NumberOfPchStraps; // One-based number of UINT32s to read as PCH straps, min=0, max=255 (1 Kb)
    };
    union {
        // FLMAP 2
        LittleEndianBits<UINT32, 0, 8> ProcStrapsBase;
        LittleEndianBits<UINT32, 8, 8>
            NumberOfProcStraps; // One-based number of UINT32s to read as processor straps, min=0, max=255 (1 Kb)
    };
    // FLMAP 3
    LE_UINT32 DescriptorVersion; // Reserved prior to Coffee Lake
} FLASH_DESCRIPTOR_MAP;

// Component section structure
// Flash parameters DWORD structure
typedef struct FLASH_PARAMETERS_ {
    UINT16 : 16;
    union {
        LittleEndianBits<UINT8, 1, 3> ReadClockFrequency; // Hardcoded value of 20 Mhz (000b) in v1 descriptors
    };
    UINT8 : 8;
} FLASH_PARAMETERS;

typedef struct FLASH_DESCRIPTOR_COMPONENT_SECTION_ {
    // Bit field with SPI flash parameters, changes almost every CPU generation, so will remain mostly
    // undefined for now
    FLASH_PARAMETERS FlashParameters;
    UINT8 InvalidInstruction0; // Instructions for SPI chip, that must not be executed, like FLASH ERASE
    UINT8 InvalidInstruction1; //
    UINT8 InvalidInstruction2; //
    UINT8 InvalidInstruction3; //
    // Upper 16 bit of partition boundary address. Default is 0x0000, which makes the boundary to be 0x00001000
    LE_UINT16 PartitionBoundary;
    UINT16 : 16;
} FLASH_DESCRIPTOR_COMPONENT_SECTION;

// Region section
// All base and limit register are storing upper part of actual UINT32 base and limit
// If limit is zero - region is not present
typedef struct FLASH_DESCRIPTOR_REGION_SECTION_ {
    LE_UINT16 DescriptorBase;  // Descriptor
    LE_UINT16 DescriptorLimit; //
    LE_UINT16 BiosBase;        // BIOS
    LE_UINT16 BiosLimit;       //
    LE_UINT16 MeBase;          // Management Engine
    LE_UINT16 MeLimit;         //
    LE_UINT16 GbeBase;         // Gigabit Ethernet
    LE_UINT16 GbeLimit;        //
    LE_UINT16 PdrBase;         // Platform Data
    LE_UINT16 PdrLimit;        //
    LE_UINT16 DevExp1Base;     // Device Expansion 1
    LE_UINT16 DevExp1Limit;    //
    LE_UINT16 Bios2Base;       // Secondary BIOS
    LE_UINT16 Bios2Limit;      //
    LE_UINT16 MicrocodeBase;   // CPU microcode
    LE_UINT16 MicrocodeLimit;  //
    LE_UINT16 EcBase;          // Embedded Controller
    LE_UINT16 EcLimit;         //
    LE_UINT16 DevExp2Base;     // Device Expansion 2
    LE_UINT16 DevExp2Limit;    //
    LE_UINT16 IeBase;          // Innovation Engine
    LE_UINT16 IeLimit;         //
    LE_UINT16 Tgbe1Base;       // 10 Gigabit Ethernet 1
    LE_UINT16 Tgbe1Limit;      //
    LE_UINT16 Tgbe2Base;       // 10 Gigabit Ethernet 2
    LE_UINT16 Tgbe2Limit;      //
    LE_UINT16 Reserved1Base;   // Reserved 1
    LE_UINT16 Reserved1Limit;  //
    LE_UINT16 Reserved2Base;   // Reserved 2
    LE_UINT16 Reserved2Limit;  //
    LE_UINT16 PttBase;         // Platform Trust Technology
    LE_UINT16 PttLimit;        //
} FLASH_DESCRIPTOR_REGION_SECTION;

// A base and a limit both left erased mark an unused region entry
#define FLASH_DESCRIPTOR_REGION_ENTRY_ERASED 0xFFFF

// Master section
typedef struct FLASH_DESCRIPTOR_MASTER_SECTION_ {
    LE_UINT16 BiosId;
    UINT8 BiosRead;
    UINT8 BiosWrite;
    LE_UINT16 MeId;
    UINT8 MeRead;
    UINT8 MeWrite;
    LE_UINT16 GbeId;
    UINT8 GbeRead;
    UINT8 GbeWrite;
} FLASH_DESCRIPTOR_MASTER_SECTION;

// Master section v2 (Skylake+)
typedef struct FLASH_DESCRIPTOR_MASTER_SECTION_V2_ {
    union {
        LittleEndianBits<UINT32, 8, 12> BiosRead;
        LittleEndianBits<UINT32, 20, 12> BiosWrite;
    };
    union {
        LittleEndianBits<UINT32, 8, 12> MeRead;
        LittleEndianBits<UINT32, 20, 12> MeWrite;
    };
    union {
        LittleEndianBits<UINT32, 8, 12> GbeRead;
        LittleEndianBits<UINT32, 20, 12> GbeWrite;
    };
    UINT32 : 32;
    union {
        LittleEndianBits<UINT32, 8, 12> EcRead;
        LittleEndianBits<UINT32, 20, 12> EcWrite;
    };
} FLASH_DESCRIPTOR_MASTER_SECTION_V2;

// The masters of legacy descriptors are BIOS, ME and GbE; later ones add a reserved one and EC
#define FLASH_DESCRIPTOR_MASTERS_V1      3
#define FLASH_DESCRIPTOR_MASTERS_V2      5
#define FLASH_DESCRIPTOR_MASTER_EC_INDEX 4
// Masters 6 and 7 of the 16 KB layout, by their index in the section
#define FLASH_DESCRIPTOR_MASTER_6_INDEX 5
#define FLASH_DESCRIPTOR_MASTER_7_INDEX 6

// A master's access bits as one 32-bit word: legacy descriptors keep read and write in bytes 2 and 3, later
// ones in 12 bits each from bit 8 and from bit 20
#define FLASH_DESCRIPTOR_MASTER_V1_READ_SHIFT  16
#define FLASH_DESCRIPTOR_MASTER_V1_WRITE_SHIFT 24
#define FLASH_DESCRIPTOR_MASTER_V2_READ_SHIFT  8
#define FLASH_DESCRIPTOR_MASTER_V2_WRITE_SHIFT 20
#define FLASH_DESCRIPTOR_MASTER_V2_ACCESS_MASK 0xFFF

// Region access bits in master section, one per region number
#define FLASH_DESCRIPTOR_REGION_ACCESS_DESC 0x01
#define FLASH_DESCRIPTOR_REGION_ACCESS_BIOS 0x02
#define FLASH_DESCRIPTOR_REGION_ACCESS_ME   0x04
#define FLASH_DESCRIPTOR_REGION_ACCESS_GBE  0x08
#define FLASH_DESCRIPTOR_REGION_ACCESS_PDR  0x10
#define FLASH_DESCRIPTOR_REGION_ACCESS_EC   0x100
#define FLASH_DESCRIPTOR_REGION_ACCESS_ESE  0x400 // Region 10, ESE or OSSE

// Base address of descriptor upper map
#define FLASH_DESCRIPTOR_UPPER_MAP_BASE 0x0EFC

// Descriptor upper map structure
typedef struct FLASH_DESCRIPTOR_UPPER_MAP_ {
    UINT8 VsccTableBase; // Base address of VSCC Table for ME, bits [11:4]
    UINT8 VsccTableSize; // Counted in UINT32s
    UINT8 Reserved;
    UINT8 MipTableBase; // Cannon Lake and later, bits [11:4]
} FLASH_DESCRIPTOR_UPPER_MAP;

// A base of the upper map left erased
#define FLASH_DESCRIPTOR_BASE_ERASED 0xFF

// FLMAP2, the third dword of the map, read as a dword: its layout differs between platforms, and some leave
// it erased
#define FLASH_DESCRIPTOR_FLMAP2_OFFSET 8
// FLMAP2 from Tiger Lake on: the CPU straps follow the MIP table, at an offset in bits [11:2]
#define FLASH_DESCRIPTOR_CPU_STRAPS_OFFSET_MASK 0x00000FFC
#define FLASH_DESCRIPTOR_CPU_STRAPS_COUNT_SHIFT 16
// Bits reserved in that form, set in the older one by the strap count and register-init fields
#define FLASH_DESCRIPTOR_CPU_STRAPS_RESERVED 0xFF00F003

// Bits 9:8 of the second PCH strap, which tell the two strap layouts with 90 straps apart
#define FLASH_DESCRIPTOR_STRAP_FAMILY_MASK 0x300

// VSCC table entry structure
typedef struct VSCC_TABLE_ENTRY_ {
    UINT8 VendorId;              // JEDEC VendorID byte
    UINT8 DeviceId0;             // JEDEC DeviceID first byte
    UINT8 DeviceId1;             // JEDEC DeviceID second byte
    UINT8 ReservedZero;          // Reserved, must be zero
    LE_UINT32 VsccRegisterValue; // VSCC register value
} VSCC_TABLE_ENTRY;

// The 16 KB descriptor region of Meteor Lake and later: the descriptor, its backup copy, a second backup slot and
// spare space, 4 KB each. The descriptor keeps a SHA-256 hash of itself, a recovery policy and a signed manifest
#define FLASH_DESCRIPTOR_RESILIENT_REGION_SIZE  (4 * FLASH_DESCRIPTOR_SIZE)
#define FLASH_DESCRIPTOR_HASH_OFFSET            0x320
#define FLASH_DESCRIPTOR_HASH_SIZE              0x20
#define FLASH_DESCRIPTOR_RECOVERY_POLICY_OFFSET 0x340
#define FLASH_DESCRIPTOR_FDV_MANIFEST_OFFSET    0x800

// Base address and size of OEM section
#define FLASH_DESCRIPTOR_OEM_SECTION_BASE 0x0F00
#define FLASH_DESCRIPTOR_OEM_SECTION_SIZE 0x100

// Restore previous packing rules
#pragma pack(pop)

// A region of an Intel image as the descriptor places it, or a padding between regions
struct IntelRegion {
    UINT32 offset = 0;
    UINT32 length = 0;
    UINT32 missing = 0; // bytes past the end of the image
    UINT8 type = 0;
    UByteArray data;
    friend bool operator<(const IntelRegion & lhs, const IntelRegion & rhs) { return lhs.offset < rhs.offset; }
};

// A flash descriptor as read from the start of an Intel image, with the sections its map leads to
struct IntelDescriptor {
    FLASH_DESCRIPTOR_HEADER header;
    UINT32 mapOffset; // 14h, or 4h in ICH8 to ICH10, which have no reserved vector
    FLASH_DESCRIPTOR_MAP map;
    UINT32 flmap2;
    FLASH_DESCRIPTOR_UPPER_MAP upperMap;
    UINT32 upperMapDword; // FFFFFFFFh in descriptors without a VSCC table
    UINT32 regionSectionOffset;
    FLASH_DESCRIPTOR_REGION_SECTION regionSection;
    FLASH_DESCRIPTOR_COMPONENT_SECTION componentSection;
    UINT8 version; // 1 for legacy descriptors, 2 from Skylake on
};

// The offset and size of a region from its base and limit, in 4 KB units
UINT32 calculateRegionOffset(const UINT16 base);
UINT32 calculateRegionSize(const UINT16 base, const UINT16 limit);

// The name of a flash chip by its JEDEC ID, or "Unknown" with its vendor where the first byte names one
UString jedecIdToUString(UINT8 vendorId, UINT8 deviceId0, UINT8 deviceId1);

// Reads the descriptor at the start of an image and checks its map. U_ITEM_NOT_FOUND when there is none
USTATUS readIntelDescriptor(ParserContext & context, const UByteArray & image, IntelDescriptor & descriptor);

// The size of the descriptor region: 4 KB, or what its own entry says when that fits before the first region
UINT32 intelDescriptorRegionSize(const IntelDescriptor & descriptor, const UINT32 firstRegionOffset);
// Whether the descriptor region has the 16 KB layout of Meteor Lake and later
bool isResilientDescriptor(const IntelDescriptor & descriptor, const UINT32 regionSize);

// The counts of the descriptor's map, for the info of the Intel image. The CPU straps of Tiger Lake and later
// are told by the ME region
void addIntelDescriptorCounts(ItemInfo & info, const IntelDescriptor & descriptor, const UByteArray & meRegion,
                              const UINT32 localOffset);
// The info of the descriptor region, with its checks, which report on the image's item
USTATUS addIntelDescriptorInfo(ParserContext & context, const UByteArray & image,
                               const IntelDescriptor & descriptor, const std::vector<IntelRegion> & regions,
                               const UINT32 regionSize, const UINT32 localOffset, const UModelIndex & imageIndex,
                               ItemInfo & info);
// The hash that the 16 KB layout stores for the descriptor at the start of an image. Empty if that isn't all there
UByteArray calculateDescriptorHash(const UByteArray & image);
// Whether the bytes in the place of the hash are one. Zeros mean that the descriptor isn't hashed
bool isDescriptorHashSet(const UByteArray & storedHash);

// The descriptor and its two backup slots in the 16 KB layout, in front of 4 KB of spare space
static const UINT32 FlashDescriptorSlots = 3;
// The descriptor in one of them, or nothing for a backup slot without one
UByteArray descriptorInSlot(const UByteArray & region, const UINT32 slot);
// The slots and the spare space of the 16 KB layout as items of the region, and the records of what the hash in
// each descriptor covers and where it is stored. The details are the info of the descriptor in each slot, or
// nothing where that of the region is enough
void addResilientDescriptorParts(ParserContext & context, const UByteArray & region, const UINT32 localOffset,
                                 const std::vector<ItemInfo> & details, const UModelIndex & regionIndex);

#endif // INTEL_FLASH_DESCRIPTOR_H
