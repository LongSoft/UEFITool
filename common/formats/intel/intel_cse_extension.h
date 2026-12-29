/* intel_cse_extension.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The extensions of CSE manifests and module metadata.
 */

#ifndef INTEL_CSE_EXTENSION_H
#define INTEL_CSE_EXTENSION_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ustring.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

typedef struct CPD_EXTENTION_HEADER_ {
    LE_UINT32 Type;
    LE_UINT32 Length;
} CPD_EXTENTION_HEADER;

#define CPD_EXT_TYPE_SYSTEM_INFO             0
#define CPD_EXT_TYPE_INIT_SCRIPT             1
#define CPD_EXT_TYPE_FEATURE_PERMISSIONS     2
#define CPD_EXT_TYPE_PARTITION_INFO          3
#define CPD_EXT_TYPE_SHARED_LIB_ATTRIBUTES   4
#define CPD_EXT_TYPE_PROCESS_ATTRIBUTES      5
#define CPD_EXT_TYPE_THREAD_ATTRIBUTES       6
#define CPD_EXT_TYPE_DEVICE_TYPE             7
#define CPD_EXT_TYPE_MMIO_RANGE              8
#define CPD_EXT_TYPE_SPEC_FILE_PRODUCER      9
#define CPD_EXT_TYPE_MODULE_ATTRIBUTES       10
#define CPD_EXT_TYPE_LOCKED_RANGES           11
#define CPD_EXT_TYPE_CLIENT_SYSTEM_INFO      12
#define CPD_EXT_TYPE_USER_INFO               13
#define CPD_EXT_TYPE_KEY_MANIFEST            14
#define CPD_EXT_TYPE_SIGNED_PACKAGE_INFO     15
#define CPD_EXT_TYPE_ANTI_CLONING_SKU_ID     16
#define CPD_EXT_TYPE_CAVS                    17
#define CPD_EXT_TYPE_IMR_INFO                18
#define CPD_EXT_TYPE_BOOT_POLICY             19
#define CPD_EXT_TYPE_RCIP_INFO               20
#define CPD_EXT_TYPE_SECURE_TOKEN            21
#define CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST 22
#define CPD_EXT_TYPE_FD_HASH                 23
#define CPD_EXT_TYPE_IOM_METADATA            24
#define CPD_EXT_TYPE_MGP_METADATA            25
#define CPD_EXT_TYPE_TBT_METADATA            26
#define CPD_EXT_TYPE_IV_METADATA             27 // In a metadata partition
#define CPD_EXT_TYPE_KEY_REVOCATION          27 // In a manifest
#define CPD_EXT_TYPE_IPL_METADATA            28 // In a metadata partition
#define CPD_EXT_TYPE_SUB_BINARY_INFO         28 // In a manifest
#define CPD_EXT_TYPE_RID_METADATA            29
#define CPD_EXT_TYPE_GMF_CERTIFICATE         30
#define CPD_EXT_TYPE_GMF_BODY                31
#define CPD_EXT_TYPE_KEY_MANIFEST_EXT        34
#define CPD_EXT_TYPE_SIGNED_PACKAGE_INFO_EXT 35
#define CPD_EXT_TYPE_PID_BINDING             36
#define CPD_EXT_TYPE_TARGET_PLATFORM_LIST    39
#define CPD_EXT_TYPE_PARTITION_ENCRYPTION    40
#define CPD_EXT_TYPE_ENCRYPTION_KEYS_LIST    42
// Named by the form of its numbers, which is that of port IDs. OSSE key manifests end with it
#define CPD_EXT_TYPE_PORT_ID_LIST    43
#define CPD_EXT_TYPE_SPS_PLATFORM_ID 50
#define CPD_EXT_TYPE_SE_SVN          51

typedef struct CPD_EXT_SIGNED_PACKAGE_INFO_MODULE_ {
    UINT8 Name[12];
    UINT8 Type;
    UINT8 HashAlgorithm;
    LE_UINT16 HashSize;
    LE_UINT32 MetadataSize;
    // UINT8  MetadataHash[]; with the actual hash size is 32 or 48 bytes
} CPD_EXT_SIGNED_PACKAGE_INFO_MODULE;

static const size_t CpdExtSignedPkgMetadataHashOffset = sizeof(CPD_EXT_SIGNED_PACKAGE_INFO_MODULE);

typedef struct CPD_EXT_SIGNED_PACKAGE_INFO_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    UINT8 PackageName[4];
    LE_UINT32 Vcn;
    UINT8 UsageBitmap[16];
    LE_UINT32 Svn;
    UINT8 FwType;
    UINT8 FwSubType;
    UINT8 NvmCompatibility;
    UINT8 Reserved[13];
    // CPD_EXT_SIGNED_PACKAGE_INFO_MODULE Modules[];
} CPD_EXT_SIGNED_PACKAGE_INFO;

// Only the low two bits of NvmCompatibility are a value
#define CPD_EXT_NVM_COMPATIBILITY_MASK 0x03

// The size of the usage bitmap of signed package infos and key manifest entries
#define CPD_EXT_USAGE_BITMAP_SIZE 16

typedef struct CPD_EXT_MODULE_ATTRIBUTES_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    UINT8 CompressionType;
    UINT8 Encryption;
    LE_UINT16 Reserved;
    LE_UINT32 UncompressedSize;
    LE_UINT32 CompressedSize;
    LE_UINT32 GlobalModuleId;
    // UINT8  ImageHash[]; with the actual hash size is 32 or 48 bytes
} CPD_EXT_MODULE_ATTRIBUTES;

static const size_t CpdExtModuleImageHashOffset = sizeof(CPD_EXT_MODULE_ATTRIBUTES);

#define CPD_EXT_MODULE_COMPRESSION_TYPE_UNCOMPRESSED 0
#define CPD_EXT_MODULE_COMPRESSION_TYPE_HUFFMAN      1
#define CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA         2

typedef struct CPD_EXT_IFWI_PARTITION_MANIFEST_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    UINT8 PartitionName[4];
    LE_UINT32 CompletePartitionLength;
    LE_UINT16 PartitionVersionMinor;
    LE_UINT16 PartitionVersionMajor;
    LE_UINT32 DataFormatVersion;
    LE_UINT32 InstanceId;
    union {
        LittleEndianBits<UINT32, 0, 1> SupportMultipleInstances;
        LittleEndianBits<UINT32, 1, 1> SupportApiVersionBasedUpdate;
        LittleEndianBits<UINT32, 2, 2> ActionOnUpdate;
        LittleEndianBits<UINT32, 4, 1> ObeyFullUpdateRules;
        LittleEndianBits<UINT32, 5, 1> IfrEnableOnly;
        LittleEndianBits<UINT32, 6, 1> AllowCrossPointUpdate;
        LittleEndianBits<UINT32, 7, 1> AllowCrossHotfixUpdate;
        LittleEndianBits<UINT32, 8, 1> PartialUpdateOnly;
        LittleEndianBits<UINT32, 9, 1> NotMeasured;
        LittleEndianBits<UINT32, 10, 22> ReservedFlags;
    };
    union {
        LittleEndianBits<UINT32, 0, 8> HashAlgorithm;
        LittleEndianBits<UINT32, 8, 24> HashSize;
    };
    UINT8 CompletePartitionHash[48];
    UINT8 Reserved[4];
} CPD_EXT_IFWI_PARTITION_MANIFEST;

// The private flags of an IFWI Partition Manifest extension follow its hash
#define CPD_EXT_IFWI_PARTITION_FLAG_PRIVATE_IGNORE_FWU_DISABLE_POLICY 0x00000001

// The fixed part of a system info extension: its type and length, the UMA size, the chipset version, the hash of
// the default configuration, 32 or 48 bytes long, the pageable UMA size and 12 bytes more
static const UINT32 CpdExtSystemInfoUmaSizeOffset = 8;
static const UINT32 CpdExtSystemInfoChipsetVersionOffset = 12;
static const UINT32 CpdExtSystemInfoHashOffset = 16;
static const UINT32 CpdExtSystemInfoSizeWithoutHash = 32;
// The size of its hash, which its length tells
UINT32 cpdSystemInfoHashSize(const UINT32 length);

// Entries follow the fixed part of an extension; their count is in the fixed part or follows from the length
typedef struct CPD_EXT_SYSTEM_INFO_ENTRY_ {
    UINT8 Name[4];
    LE_UINT16 VersionMinor;
    LE_UINT16 VersionMajor;
    LE_UINT16 UserId;
    UINT8 KeyUsage;
    UINT8 Flags;
} CPD_EXT_SYSTEM_INFO_ENTRY;

typedef struct CPD_EXT_INIT_SCRIPT_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 Reserved;
    LE_UINT32 EntryCount;
} CPD_EXT_INIT_SCRIPT;

// Newer firmware adds a dword to each entry
typedef struct CPD_EXT_INIT_SCRIPT_ENTRY_ {
    UINT8 PartitionName[4];
    UINT8 ModuleName[12];
    LE_UINT32 InitFlowFlags;
    LE_UINT32 BootTypeFlags;
} CPD_EXT_INIT_SCRIPT_ENTRY;

typedef struct CPD_EXT_FEATURE_PERMISSIONS_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 EntryCount;
} CPD_EXT_FEATURE_PERMISSIONS;

typedef struct CPD_EXT_FEATURE_PERMISSIONS_ENTRY_ {
    LE_UINT16 UserId;
    LE_UINT16 Reserved;
} CPD_EXT_FEATURE_PERMISSIONS_ENTRY;

typedef struct CPD_EXT_PARTITION_INFO_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    UINT8 PartitionName[4];
    LE_UINT32 PartitionLength;
    UINT8 PartitionHash[32];
    LE_UINT32 Vcn;
    LE_UINT16 PartitionVersionMinor;
    LE_UINT16 PartitionVersionMajor;
    LE_UINT32 DataFormatVersion;
    LE_UINT32 InstanceId;
    LE_UINT32 Flags;
    UINT8 Reserved[20];
} CPD_EXT_PARTITION_INFO;

typedef struct CPD_EXT_PARTITION_INFO_MODULE_ {
    UINT8 Name[12];
    UINT8 Type;
    UINT8 Compression;
    LE_UINT16 Reserved;
    LE_UINT32 MetadataSize;
    UINT8 MetadataHash[32];
} CPD_EXT_PARTITION_INFO_MODULE;

#define CPD_EXT_MODULE_TYPE_PROCESS        0
#define CPD_EXT_MODULE_TYPE_SHARED_LIBRARY 1
#define CPD_EXT_MODULE_TYPE_DATA           2

typedef struct CPD_EXT_SHARED_LIB_ATTRIBUTES_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 ContextSize;
    LE_UINT32 TotalAllocVirtualSpace;
    LE_UINT32 CodeBaseAddress;
    LE_UINT32 TlsSize;
    LE_UINT32 Reserved;
} CPD_EXT_SHARED_LIB_ATTRIBUTES;

// Group IDs, 16 bits each, follow
typedef struct CPD_EXT_PROCESS_ATTRIBUTES_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 Flags;
    LE_UINT32 MainThreadId;
    LE_UINT32 CodeBaseAddress;
    LE_UINT32 UncompressedCodeSize;
    LE_UINT32 Cm0HeapSize;
    LE_UINT32 BssSize;
    LE_UINT32 DefaultHeapSize;
    LE_UINT32 MainThreadEntry;
    LE_UINT32 AllowedSysCalls[3];
    LE_UINT16 UserId;
    LE_UINT32 Reserved0;
    LE_UINT16 Reserved1;
    LE_UINT64 Reserved2;
} CPD_EXT_PROCESS_ATTRIBUTES;

typedef struct CPD_EXT_THREAD_ENTRY_ {
    LE_UINT32 StackSize;
    LE_UINT32 Flags;
    LE_UINT32 SchedulingPolicy;
    LE_UINT32 Reserved;
} CPD_EXT_THREAD_ENTRY;

typedef struct CPD_EXT_DEVICE_ENTRY_ {
    LE_UINT32 DeviceId;
    LE_UINT32 Reserved;
} CPD_EXT_DEVICE_ENTRY;

typedef struct CPD_EXT_MMIO_RANGE_ENTRY_ {
    LE_UINT32 BaseAddress;
    LE_UINT32 SizeLimit;
    LE_UINT32 Flags;
} CPD_EXT_MMIO_RANGE_ENTRY;

typedef struct CPD_EXT_SPEC_FILE_PRODUCER_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT16 MajorNumber;
    LE_UINT16 Flags;
} CPD_EXT_SPEC_FILE_PRODUCER;

typedef struct CPD_EXT_SPEC_FILE_PRODUCER_ENTRY_ {
    UINT8 Name[12];
    LE_UINT16 AccessMode;
    LE_UINT16 UserId;
    LE_UINT16 GroupId;
    UINT8 MinorNumber;
    UINT8 Reserved0;
    LE_UINT32 Reserved1;
} CPD_EXT_SPEC_FILE_PRODUCER_ENTRY;

typedef struct CPD_EXT_LOCKED_RANGE_ENTRY_ {
    LE_UINT32 RangeBase;
    LE_UINT32 RangeSize;
} CPD_EXT_LOCKED_RANGE_ENTRY;

typedef struct CPD_EXT_CLIENT_SYSTEM_INFO_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 FwSkuCapabilities;
    LE_UINT32 FwSkuCapabilitiesReserved[7];
    LE_UINT32 FwSkuAttributes;
    LE_UINT32 FwSkuAttributesReserved;
} CPD_EXT_CLIENT_SYSTEM_INFO;

// Bits 4 to 6 of the SKU attributes are the firmware SKU, bits 12 to 15 the silicon class
#define CPD_EXT_FW_SKU_SHIFT        4
#define CPD_EXT_FW_SKU_MASK         0x07
#define CPD_EXT_SILICON_CLASS_SHIFT 12
#define CPD_EXT_SILICON_CLASS_MASK  0x0F

#define CPD_EXT_FW_SKU_CORPORATE 0
#define CPD_EXT_FW_SKU_CONSUMER  1
#define CPD_EXT_FW_SKU_SLIM      2
#define CPD_EXT_FW_SKU_CHROME    5

// Most firmware adds a working directory, CpdExtUserInfoWorkingDirSize bytes, to each entry
typedef struct CPD_EXT_USER_INFO_ENTRY_ {
    LE_UINT16 UserId;
    LE_UINT16 Reserved;
    LE_UINT32 NvStorageQuota;
    LE_UINT32 RamStorageQuota;
    LE_UINT32 WopQuota;
} CPD_EXT_USER_INFO_ENTRY;

static const UINT32 CpdExtUserInfoWorkingDirSize = 36;

typedef struct CPD_EXT_KEY_MANIFEST_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 KeyManifestType;
    LE_UINT32 KeyManifestSvn;
    LE_UINT16 OemId;
    UINT8 KeyManifestId;
    UINT8 Reserved[17];
} CPD_EXT_KEY_MANIFEST;

#define CPD_EXT_KEY_MANIFEST_TYPE_CSE_ROT 1
#define CPD_EXT_KEY_MANIFEST_TYPE_OEM     2
#define CPD_EXT_KEY_MANIFEST_TYPE_OSSE    3

// The key hash, HashSize bytes, follows
typedef struct CPD_EXT_KEY_MANIFEST_ENTRY_ {
    UINT8 UsageBitmap[16];
    UINT8 Reserved[16];
    UINT8 Policy;
    UINT8 HashAlgorithm;
    LE_UINT16 HashSize;
} CPD_EXT_KEY_MANIFEST_ENTRY;

typedef struct CPD_EXT_ANTI_CLONING_SKU_ID_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 SkuType;
    UINT8 Reserved[16];
} CPD_EXT_ANTI_CLONING_SKU_ID;

// A 32- or 48-byte hash, two dwords and 16 reserved bytes follow
typedef struct CPD_EXT_ANTI_CLONING_SKU_ID_ENTRY_ {
    LE_UINT32 Chunk;
    LE_UINT32 Size;
    UINT8 Day;
    UINT8 Month;
    LE_UINT16 Year;
} CPD_EXT_ANTI_CLONING_SKU_ID_ENTRY;

static const UINT32 CpdExtAntiCloningSkuIdEntryTailSize = 24;

typedef struct CPD_EXT_IMR_INFO_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 EntryCount;
    UINT8 Reserved[16];
} CPD_EXT_IMR_INFO;

// The fields of an IMR Info entry have no known names
static const UINT32 CpdExtImrInfoEntrySize = 56;

#define CPD_EXT_BOOT_POLICY_SHA256 2 // The only algorithm real policies have
typedef struct CPD_EXT_BOOT_POLICY_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 NemDataPages;
    LE_UINT32 IbblHashAlgorithm;
    LE_UINT32 IbblHashSize;
    UINT8 IbblHash[32];
    LE_UINT32 IbbHashAlgorithm;
    LE_UINT32 IbbHashSize;
    UINT8 IbbHash[32];
    LE_UINT32 ObbHashAlgorithm;
    LE_UINT32 ObbHashSize;
    UINT8 ObbHash[32];
    LE_UINT32 IbbFlags;
    LE_UINT64 IbbMchBar;
    LE_UINT64 IbbVtdBar;
    LE_UINT32 PmrlBase;
    LE_UINT32 PmrlLimit;
    LE_UINT32 PmrhBase;
    LE_UINT32 PmrhLimit;
    LE_UINT32 IbbEntryPoint;
    LE_UINT32 IbbSegmentCount;
    LE_UINT32 VendorAttributesSize;
} CPD_EXT_BOOT_POLICY;

// IOM, MGP and TBT metadata hold hashes; the hash, HashSize bytes, follows each entry
typedef struct CPD_EXT_TCSS_METADATA_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 Reserved;
} CPD_EXT_TCSS_METADATA;

typedef struct CPD_EXT_TCSS_HASH_ENTRY_ {
    LE_UINT32 HashType;
    LE_UINT32 HashAlgorithm;
    LE_UINT32 HashSize;
} CPD_EXT_TCSS_HASH_ENTRY;

// Types 1Bh and 1Ch mean one thing in a metadata partition and another in a manifest
typedef struct CPD_EXT_IV_METADATA_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    UINT8 Iv[16];
    UINT8 ImageHash[48];
} CPD_EXT_IV_METADATA;

// The entries, EntryCount of them, follow
typedef struct CPD_EXT_PORT_ID_LIST_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 EntryCount;
} CPD_EXT_PORT_ID_LIST;

// A port ID is the number of a unit on the internal bus of the chip. What the flag means is unknown
typedef union CPD_EXT_PORT_ID_LIST_ENTRY_ {
    LE_UINT32 Value;
    LittleEndianBits<UINT32, 0, 16> PortId;
    LittleEndianBits<UINT32, 16, 15> Reserved;
    LittleEndianBits<UINT32, 31, 1> Flag;
} CPD_EXT_PORT_ID_LIST_ENTRY;

static const UINT32 CpdExtPortIdCsme = 0xF240; // The only one whose unit is known

typedef struct CPD_EXT_SUB_BINARY_INFO_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 EntryCount;
    UINT8 Reserved[8];
} CPD_EXT_SUB_BINARY_INFO;

typedef struct CPD_EXT_SUB_BINARY_INFO_ENTRY_ {
    UINT8 Name[12];
    LE_UINT16 VersionMajor;
    LE_UINT16 VersionMinor;
    LE_UINT16 VersionHotfix;
    LE_UINT16 VersionBuild;
    LE_UINT32 Metadata;
} CPD_EXT_SUB_BINARY_INFO_ENTRY;

typedef struct CPD_EXT_IPL_METADATA_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 Parameters[4];
    LE_UINT64 Reserved;
} CPD_EXT_IPL_METADATA;

typedef struct CPD_EXT_RID_METADATA_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 Reserved;
    LE_UINT16 Rids[16];
} CPD_EXT_RID_METADATA;

typedef struct CPD_EXT_GMF_CERTIFICATE_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 CertificateSize;
} CPD_EXT_GMF_CERTIFICATE;

typedef struct CPD_EXT_KEY_MANIFEST_V2_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    LE_UINT32 KeyManifestType;
    LE_UINT16 OemId;
    UINT8 KeyManifestId;
    UINT8 KeyInfoType;
    LE_UINT32 EpsKeyType;
    UINT8 Reserved[7];
    UINT8 KeyCount;
} CPD_EXT_KEY_MANIFEST_V2;

// Older firmware keeps the usage in 16 bits, with the key type's byte zero
typedef struct CPD_EXT_KEY_MANIFEST_V2_ENTRY_ {
    UINT8 Usage;
    UINT8 KeyType;
    UINT8 Flags;
    UINT8 HashAlgorithm;
    UINT8 MinimalSvn;
    UINT8 Reserved[3];
    UINT8 Hash[48];
} CPD_EXT_KEY_MANIFEST_V2_ENTRY;

typedef struct CPD_EXT_SIGNED_PACKAGE_INFO_V2_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    UINT8 PackageName[4];
    LE_UINT32 Vcn;
    LE_UINT32 Svn;
    UINT8 Usage;
    UINT8 Reserved0;
    UINT8 FwType;
    UINT8 FwSubType;
    UINT8 ModuleCount;
    UINT8 Reserved[15];
} CPD_EXT_SIGNED_PACKAGE_INFO_V2;

typedef struct CPD_EXT_PARTITION_ENCRYPTION_INFO_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    UINT8 TestVector[16];
    UINT8 TestVectorIv[16];
    UINT8 Reserved[7];
    UINT8 WrapKeySvn;
    UINT8 WrappedCekIv[16];
    UINT8 WrappedCek[32];
} CPD_EXT_PARTITION_ENCRYPTION_INFO;

typedef struct CPD_EXT_SPS_PLATFORM_ID_ {
    LE_UINT32 ExtensionType;
    LE_UINT32 ExtensionLength;
    UINT8 FwType[2];
    UINT8 Platform[2];
    LE_UINT32 Reserved;
} CPD_EXT_SPS_PLATFORM_ID;

// Restore previous packing rules
#pragma pack(pop)

// Real extensions have up to about a hundred. The smallest ones have 2 bytes, and an item for each takes much more
#define MAX_CPD_EXTENSION_ENTRIES 4096

// The name of an extension type, which for two types depends on whether the extension is in a metadata entry;
// an empty name means the type is unknown
UString cpdExtensionTypeToUstring(const UINT32 type, const bool inMetadata);

// Adds the extensions in the body of a manifest or metadata entry, from the local offset of the body on, and the
// entries of those that have them
USTATUS parseCpdExtensionsArea(ParserContext & context, const UModelIndex & index, const UINT32 localOffset);

#endif // INTEL_CSE_EXTENSION_H
