/* intel_fit.h

Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHWARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
*/

#ifndef INTEL_FIT_H
#define INTEL_FIT_H

#include "basetypes.h"
#include "ubytearray.h"

// Make sure we use right packing rules
#pragma pack(push, 1)

// Memory address of a pointer to FIT, 40h back from the end of flash chip
#define INTEL_FIT_POINTER_OFFSET 0x40

// Entry types
// https://cdrdv2-public.intel.com/599500/Firmware-Interface-Table-BIOS-Specification-r1p4.pdf
#define INTEL_FIT_TYPE_HEADER               0x00
#define INTEL_FIT_TYPE_MICROCODE            0x01
#define INTEL_FIT_TYPE_STARTUP_AC_MODULE    0x02
#define INTEL_FIT_TYPE_DIAG_AC_MODULE       0x03
#define INTEL_FIT_TYPE_PLATFORM_BOOT_POLICY 0x04
//#define INTEL_FIT_TYPE_INTEL_RESERVED_05        0x05
#define INTEL_FIT_TYPE_FIT_RESET_STATE         0x06
#define INTEL_FIT_TYPE_BIOS_STARTUP_MODULE     0x07
#define INTEL_FIT_TYPE_TPM_POLICY              0x08
#define INTEL_FIT_TYPE_BIOS_POLICY             0x09
#define INTEL_FIT_TYPE_TXT_POLICY              0x0A
#define INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST 0x0B
#define INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY  0x0C
//#define INTEL_FIT_TYPE_INTEL_RESERVED_0D        0x0D
//#define INTEL_FIT_TYPE_INTEL_RESERVED_0E        0x0E
//#define INTEL_FIT_TYPE_INTEL_RESERVED_0F        0x0F
#define INTEL_FIT_TYPE_CSE_SECURE_BOOT 0x10
//#define INTEL_FIT_TYPE_INTEL_RESERVED_11        0x11
//...
//#define INTEL_FIT_TYPE_INTEL_RESERVED_19        0x19
#define INTEL_FIT_TYPE_VAB_PROVISIONING_TABLE     0x1A
#define INTEL_FIT_TYPE_VAB_KEY_MANIFEST           0x1B
#define INTEL_FIT_TYPE_VAB_IMAGE_MANIFEST         0x1C
#define INTEL_FIT_TYPE_VAB_IMAGE_HASH_DESCRIPTORS 0x1D
//#define INTEL_FIT_TYPE_INTEL_RESERVED_1E        0x1E
//...
//#define INTEL_FIT_TYPE_INTEL_RESERVED_2B        0x2B
#define INTEL_FIT_TYPE_SACM_DEBUG_RECORD  0x2C
#define INTEL_FIT_TYPE_ACM_FEATURE_POLICY 0x2D
#define INTEL_FIT_TYPE_SCRTM_ERROR_RECORD 0x2E
#define INTEL_FIT_TYPE_JMP_DEBUG_POLICY   0x2F
#define INTEL_FIT_TYPE_OEM_RESERVED_30    0x30
//...
#define INTEL_FIT_TYPE_OEM_RESERVED_70 0x70
// Types 30h to 70h are each platform manufacturer's own, so their number alone tells nothing
#define INTEL_FIT_TYPE_IS_OEM(type)                                                                               \
    ((type) >= INTEL_FIT_TYPE_OEM_RESERVED_30 && (type) <= INTEL_FIT_TYPE_OEM_RESERVED_70)
//#define INTEL_FIT_TYPE_INTEL_RESERVED_71        0x71
//...
//#define INTEL_FIT_TYPE_INTEL_RESERVED_7E        0x7E
#define INTEL_FIT_TYPE_EMPTY 0x7F

typedef struct INTEL_FIT_ENTRY_ {
    UINT64 Address;          // Base address of the component, must be 16-byte aligned
    UINT32 Size : 24;        // Size of the component, of a startup module in units of 16 bytes
    UINT32 Reserved : 8;     // Reserved, must be set to zero
    UINT16 Version;          // BCD, minor in lower byte, major in upper byte
    UINT8 Type : 7;          // FIT entries must be arranged in ascending order of Type
    UINT8 ChecksumValid : 1; // Checksum must be ignored if this bit is not set
    UINT8 Checksum;          // checksum8 of all the bytes in the component and this field must add to zero
} INTEL_FIT_ENTRY;

//
// FIT Header (0x00)
//
// Can be exactly one entry of this type, the first one.
// If ChecksumValid bit is set, the whole FIT table must checksum8 to zero.
// Version must be 0x0100
#define INTEL_FIT_SIGNATURE 0x2020205F5449465FULL // '_FIT_   '
#define INTEL_FIT_HEADER_VERSION 0x0100
// Larger tables are damaged or made up, and an item for each entry would only fill the tree
#define INTEL_FIT_MAX_ITEM_ENTRIES 0x100
// An entry that points here leads nowhere
#define INTEL_FIT_ADDRESS_PLACEHOLDER 0xFFFFFFFFULL
// The sizes of startup modules are counted in units of this many bytes
#define INTEL_FIT_STARTUP_MODULE_SIZE_UNIT 16
// The bit ChecksumValid in the byte it shares with the type
#define INTEL_FIT_CHECKSUM_VALID_BIT 0x80

//
// Microcode (0x01)
//
// At least one entry is required, more is optional
// Each entry must point to a valid base address
// Microcode slots can be empty (first 4 bytes at the base address are FF FF FF FF)
// Base address must be aligned to 16 bytes
// The item at the base address must not be compressed/encoded/encrypted
// ChecksumValid bit must be 0
// Size is not used, should be set to 0

//
// Startup Authenticated Code Module (0x02)
//
// Optional, required for AC boot and BootGuard
// Address must point to a valid base address
// Points to the first byte of ACM header
// One MTRR base/limit pair is used to map Startup ACM, so
// MTRR_Base must be a multiple of MTRR_Size, the can be found by the following formula
// MTTR_Size = 2^(ceil(log2(Startup_ACM_Size))), i.e. the next integer that's a full power of 2 to Startup_ACM_Size
// The whole area of [MTRR_Base; MTRR_Base + MTRR_Size) is named
// Authenticated Code Execution Area (ACEA) and should not contain any code or data that is not the Startup ACM itself
// ChecksumValid bit must be 0
// Size is not used, should be set to 0
// Version must be 0x0100
#define INTEL_ACM_HARDCODED_RSA_EXPONENT 0x10001
#define INTEL_ACM_OLD_RSA_EXPONENT       0x11
// The offset of the module's size, in dwords, in its header
#define INTEL_ACM_MODULE_SIZE_OFFSET 0x18

#define INTEL_ACM_MODULE_TYPE        0x0002
#define INTEL_ACM_SUBTYPE_TXT        0x0000
#define INTEL_ACM_SUBTYPE_STARTUP    0x0001
#define INTEL_ACM_SUBTYPE_BOOT_GUARD 0x0003
#define INTEL_ACM_VENDOR             0x8086
#define INTEL_ACM_HEADER_VERSION_0_0 0x00000000
#define INTEL_ACM_HEADER_VERSION_3_0 0x00030000
#define INTEL_ACM_HEADER_VERSION_4_0 0x00040000
#define INTEL_ACM_HEADER_VERSION_5_4 0x00050004

// The start of an ACM header, the RSA key and signature follow it, each of KeySize. All sizes count dwords
typedef struct INTEL_ACM_HEADER_ {
    UINT16 ModuleType;
    UINT16 ModuleSubtype;
    UINT32 HeaderSize;
    UINT32 HeaderVersion;
    UINT16 ChipsetId;
    UINT16 Flags;
    UINT32 ModuleVendor;
    UINT8 DateDay;   // BCD
    UINT8 DateMonth; // BCD
    UINT16 DateYear; // BCD
    UINT32 ModuleSize;
    UINT16 AcmSvn;
    UINT16 SeSvn;
    UINT32 CodeControlFlags;
    UINT32 ErrorEntryPoint;
    UINT32 GdtMax;
    UINT32 GdtBase;
    UINT32 SegmentSel;
    UINT32 EntryPoint;
    UINT8 Reserved[64];
    UINT32 KeySize;
    UINT32 ScratchSpaceSize;
} INTEL_ACM_HEADER;

//
// Boot Guard Key Manifest (0x0B) and Boot Policy (0x0C)
//
// Each is a header, its data and a key signature. Version 1.0 says nowhere where the key signature is
#define INTEL_KEY_MANIFEST_SIGNATURE        0x5F5F4D59454B5F5FULL // "__KEYM__"
#define INTEL_BOOT_POLICY_SIGNATURE         0x5F5F504243415F5FULL // "__ACBP__"
#define INTEL_FSP_MANIFEST_SIGNATURE        0x5F5F534D42465F5FULL // "__FBMS__"
#define INTEL_BOOT_POLICY_IBBS_SIGNATURE    0x5F5F534242495F5FULL // "__IBBS__"
#define INTEL_BOOT_POLICY_TXTS_SIGNATURE    0x5F5F535458545F5FULL // "__TXTS__"
#define INTEL_BOOT_POLICY_PCDS_SIGNATURE    0x5F5F534443505F5FULL // "__PCDS__"
#define INTEL_BOOT_POLICY_PFRS_SIGNATURE    0x5F5F535246505F5FULL // "__PFRS__"
#define INTEL_BOOT_POLICY_PMDA_SIGNATURE    0x5F5F41444D505F5FULL // "__PMDA__"
#define INTEL_BOOT_POLICY_PMSG_SIGNATURE    0x5F5F47534D505F5FULL // "__PMSG__"
#define INTEL_BOOT_GUARD_MANIFEST_VERSION_2 0x20
#define INTEL_BOOT_GUARD_KEY_VERSION        0x10
#define INTEL_BOOT_GUARD_KEY_ALGORITHM_RSA  0x0001
#define INTEL_BOOT_GUARD_KEY_ALGORITHM_ECC  0x0023

typedef struct INTEL_BOOT_GUARD_MANIFEST_HEADER_ {
    UINT64 Signature;
    UINT8 Version;
    UINT8 HeaderSpecific;
    UINT16 TotalSize;          // 0 in a Key Manifest, the size of the header in a Boot Policy
    UINT16 KeySignatureOffset; // From the start of the manifest
} INTEL_BOOT_GUARD_MANIFEST_HEADER;

typedef struct INTEL_KEY_MANIFEST_V1_HEADER_ {
    UINT64 Signature;
    UINT8 Version;
    UINT8 KmVersion;
    UINT8 KmSvn;
    UINT8 KmId;
    UINT16 HashAlgorithm;
    UINT16 HashSize;
} INTEL_KEY_MANIFEST_V1_HEADER;

typedef struct INTEL_KEY_MANIFEST_V2_HEADER_ {
    INTEL_BOOT_GUARD_MANIFEST_HEADER Header;
    UINT8 Reserved[3];
    UINT8 KmVersion;
    UINT8 KmSvn;
    UINT8 KmId;
    UINT16 FpfHashAlgorithm;
    UINT16 HashCount;
} INTEL_KEY_MANIFEST_V2_HEADER;

typedef struct INTEL_BOOT_POLICY_V1_HEADER_ {
    UINT64 Signature;
    UINT8 Version;
    UINT8 Reserved0;
    UINT8 BpmRevision;
    UINT8 BpSvn;
    UINT8 AcmSvn;
    UINT8 Reserved1;
    UINT16 NemDataSize;
} INTEL_BOOT_POLICY_V1_HEADER;

typedef struct INTEL_BOOT_POLICY_V2_HEADER_ {
    INTEL_BOOT_GUARD_MANIFEST_HEADER Header;
    UINT8 BpmRevision;
    UINT8 BpSvn;
    UINT8 AcmSvn;
    UINT8 Reserved;
    UINT16 NemDataSize;
} INTEL_BOOT_POLICY_V2_HEADER;

// The elements of a Boot Policy of version 1.0 start with a signature and a version. An IBBS element ends with its
// number of segments and a segment of 12 bytes each, and a PMDA element holds a count of entries
#define INTEL_BOOT_POLICY_V1_ELEMENT_HEADER_SIZE 9
#define INTEL_BOOT_POLICY_MAX_ELEMENTS           8 // In both versions
#define INTEL_BOOT_POLICY_V1_IBBS_FLAGS          12
#define INTEL_BOOT_POLICY_V1_SEGMENT_COUNT       132
#define INTEL_BOOT_POLICY_V1_SEGMENT_SIZE        12
#define INTEL_BOOT_POLICY_V1_PMDA_VERSION        11
#define INTEL_BOOT_POLICY_V1_PMDA_COUNT          15
#define INTEL_BOOT_POLICY_V1_PMDA_ENTRIES        19
#define INTEL_BOOT_POLICY_V1_PMDA_ENTRY_SIZE_1   40
#define INTEL_BOOT_POLICY_V1_PMDA_ENTRY_SIZE_2   44

// The elements of version 2.0 and later have their sizes. The PMSG element, whose size can be 0, is this header
// only, and the key signature follows it
typedef struct INTEL_BOOT_POLICY_V2_ELEMENT_HEADER_ {
    UINT64 Signature;
    UINT8 Version;
    UINT8 HeaderSpecific;
    UINT16 TotalSize;
} INTEL_BOOT_POLICY_V2_ELEMENT_HEADER;

// The start of an IBBS element of version 2.0 and later
typedef struct INTEL_BOOT_POLICY_V2_IBBS_ {
    INTEL_BOOT_POLICY_V2_ELEMENT_HEADER Header;
    UINT8 Reserved0;
    UINT8 SetNumber;
    UINT8 Reserved1;
    UINT8 PbetValue;
    UINT32 Flags;
} INTEL_BOOT_POLICY_V2_IBBS;

// A key signature is this, the key, the header of the signature and the signature. An RSA key is an exponent of 4
// bytes and a modulus of KeySize bits. An ECC key is two numbers of KeySize bits, and so is its signature
typedef struct INTEL_BOOT_GUARD_KEY_HEADER_ {
    UINT8 Version;
    UINT16 KeyAlgorithm;
    UINT8 KeyVersion;
    UINT16 KeySize;
} INTEL_BOOT_GUARD_KEY_HEADER;

typedef struct INTEL_BOOT_GUARD_SIGNATURE_HEADER_ {
    UINT16 Scheme;
    UINT8 Version;
    UINT16 KeySize;
    UINT16 HashAlgorithm;
} INTEL_BOOT_GUARD_SIGNATURE_HEADER;

//
// Boot manifest of Intel's FSP
//
// No FIT entry names it. The header is followed by a list of hashes of something that isn't known, bytes that
// aren't known either with the number of components last, a list of hashes of each component, a list of ranges of
// each component, and a key signature like those of the manifests above
#define INTEL_FSP_MANIFEST_VERSION 0x10
#define INTEL_FSP_COMPONENT_COUNT  5 // Where the number of components is, from the end of the first list
#define INTEL_FSP_RANGE_NOT_HASHED 0x00010000

typedef struct INTEL_FSP_MANIFEST_HEADER_ {
    INTEL_BOOT_GUARD_MANIFEST_HEADER Header;
    UINT16 Build; // The numbers of the FSP version are BCD
    UINT16 Revision;
    UINT8 Minor;
    UINT8 Major;
} INTEL_FSP_MANIFEST_HEADER;

typedef struct INTEL_FSP_HASH_LIST_ {
    UINT8 Component;
    UINT16 Size; // Of the whole list
    UINT16 Count;
} INTEL_FSP_HASH_LIST;

typedef struct INTEL_BOOT_GUARD_HASH_HEADER_ {
    UINT16 Algorithm;
    UINT16 Size;
} INTEL_BOOT_GUARD_HASH_HEADER;

typedef struct INTEL_FSP_RANGE_LIST_ {
    UINT8 Component;
    UINT8 Count;
} INTEL_FSP_RANGE_LIST;

typedef struct INTEL_FSP_RANGE_ {
    UINT32 Flags;
    UINT32 Base; // An address for the component that runs in place, an offset in the component for the others
    UINT32 Size;
} INTEL_FSP_RANGE;

//
// Platform Boot Policy (0x04)
//
// Its layout isn't published. Images hold a total size, 16 zero bytes, then elements, each a signature and the
// size of the data that follows it
typedef struct INTEL_PLATFORM_BOOT_POLICY_HEADER_ {
    UINT32 TotalSize;
    UINT8 Reserved[16];
} INTEL_PLATFORM_BOOT_POLICY_HEADER;

typedef struct INTEL_PLATFORM_BOOT_POLICY_ELEMENT_ {
    UINT32 Signature;
    UINT32 Size;
} INTEL_PLATFORM_BOOT_POLICY_ELEMENT;

#define INTEL_PLATFORM_BOOT_POLICY_BTGC_SIGNATURE 0x43475442 // "BTGC"

// The BTGC element's data: 12 bytes of unknown meaning, then the SHA-384 hash of the public key (modulus, then
// exponent) the Key Manifest is signed with, which Boot Guard fuses otherwise hold
typedef struct INTEL_PLATFORM_BOOT_POLICY_BTGC_ {
    UINT8 Unknown[12];
    UINT8 KeyHash[48];
} INTEL_PLATFORM_BOOT_POLICY_BTGC;

//
// TPM Boot Policy (0x08)
//
// Optional, used for legacy TXT FIT boot, if used, can be only one
// Address entry is INTEL_FIT_POLICY_PTR.IndexIo if Version is 0,
// or INTEL_FIT_INDEX_IO_ADDRESS.FlatMemoryAddress if Version is 1
// Bit 0 at the pointed address holds the TPM policy, 0 - TPM disabled, 1 - TPM enabled
// ChecksumValid bit must be 0
// Size is not used, should be set to 0
typedef struct INTEL_FIT_INDEX_IO_ADDRESS_ {
    UINT16 IndexRegisterAddress;
    UINT16 DataRegisterAddress;
    UINT8 AccessWidthInBytes; // 1 => 1-byte accesses, 2 => 2-byte
    UINT8 BitPosition;        // Bit number, 15 => Bit15
    UINT16 Index;
} INTEL_FIT_INDEX_IO_ADDRESS;

typedef union INTEL_FIT_POLICY_PTR_ {
    UINT64 FlatMemoryAddress;
    INTEL_FIT_INDEX_IO_ADDRESS IndexIo;
} INTEL_FIT_POLICY_PTR;

#define INTEL_FIT_POLICY_VERSION_INDEX_IO            0
#define INTEL_FIT_POLICY_VERSION_FLAT_MEMORY_ADDRESS 1

#define INTEL_FIT_POLICY_DISABLED 1
#define INTEL_FIT_POLICY_ENABLED  1

//
// CSE SecureBoot (0x10)
//
// Optional, can be multiple, order is not important
// If present, BootGuardKeyManifest and BootGuardBootPolicy should also be present
// Reserved field further determines the subtype of this entry
// ChecksumValid bit must be 0
// Version must be 0x0100

#define INTEL_FIT_CSE_SECURE_BOOT_RESERVED              0
#define INTEL_FIT_CSE_SECURE_BOOT_KEY_HASH              1
#define INTEL_FIT_CSE_SECURE_BOOT_CSE_MEASUREMENT_HASH  2
#define INTEL_FIT_CSE_SECURE_BOOT_BOOT_POLICY           3
#define INTEL_FIT_CSE_SECURE_BOOT_OTHER_BOOT_POLICY     4
#define INTEL_FIT_CSE_SECURE_BOOT_OEM_SMIP              5
#define INTEL_FIT_CSE_SECURE_BOOT_MRC_TRAINING_DATA     6
#define INTEL_FIT_CSE_SECURE_BOOT_IBBL_HASH             7
#define INTEL_FIT_CSE_SECURE_BOOT_IBB_HASH              8
#define INTEL_FIT_CSE_SECURE_BOOT_OEM_ID                9
#define INTEL_FIT_CSE_SECURE_BOOT_OEM_SKU_ID            10
#define INTEL_FIT_CSE_SECURE_BOOT_BOOT_DEVICE_INDICATOR 11 // 1 => SPI, 2 => eMMC, 3 => UFS, rest => reserved
#define INTEL_FIT_CSE_SECURE_BOOT_FIT_PATCH_MANIFEST    12
#define INTEL_FIT_CSE_SECURE_BOOT_AC_MODULE_MANIFEST    13

//
// FASR manifest, which some platform manufacturers' firmware points at with an OEM FIT entry
//
#define FASR_MANIFEST_SIGNATURE 0x5F5452435253465FULL // _FSRCRT_

// The PCR values the firmware's measured boot gives, the TCG_PCR_EVENT2 events that give them, and a signature,
// a UINT32 size followed by that many bytes. The offsets count from the manifest's start, and two manifests can
// follow each other
typedef struct FASR_MANIFEST_HEADER_ {
    UINT64 Signature;
    UINT32 Version;
    EFI_TIME BuildTime;
    UINT32 SignatureOffset;
    UINT32 PcrCount;
    UINT32 PcrOffset; // PcrCount of a UINT32 PCR index followed by a TPML_DIGEST_VALUES
    UINT32 EventCount;
    UINT32 EventOffset;
} FASR_MANIFEST_HEADER;

// The TCG PC Client event types FASR manifests use
#define TCG_EV_NO_ACTION                  0x00000003
#define TCG_EV_SEPARATOR                  0x00000004
#define TCG_EV_S_CRTM_CONTENTS            0x00000007
#define TCG_EV_S_CRTM_VERSION             0x00000008
#define TCG_EV_EFI_PLATFORM_FIRMWARE_BLOB 0x80000008

#pragma pack(pop)

#endif // INTEL_FIT_H
