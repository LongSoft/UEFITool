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
    UINT32 Type;
    UINT32 Length;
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
// What type 43 means is unknown, so it keeps no name. OSSE key manifests end with it
#define CPD_EXT_TYPE_DWORD_LIST      43
#define CPD_EXT_TYPE_SPS_PLATFORM_ID 50
#define CPD_EXT_TYPE_SE_SVN          51

typedef struct CPD_EXT_SIGNED_PACKAGE_INFO_MODULE_ {
    UINT8 Name[12];
    UINT8 Type;
    UINT8 HashAlgorithm;
    UINT16 HashSize;
    UINT32 MetadataSize;
    // UINT8  MetadataHash[]; with the actual hash size is 32 or 48 bytes
} CPD_EXT_SIGNED_PACKAGE_INFO_MODULE;

static const size_t CpdExtSignedPkgMetadataHashOffset = sizeof(CPD_EXT_SIGNED_PACKAGE_INFO_MODULE);

typedef struct CPD_EXT_SIGNED_PACKAGE_INFO_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT8 PackageName[4];
    UINT32 Vcn;
    UINT8 UsageBitmap[16];
    UINT32 Svn;
    UINT8 FwType;
    UINT8 FwSubType;
    UINT8 NvmCompatibility;
    UINT8 Reserved[13];
    // EXT_SIGNED_PACKAGE_INFO_MODULE Modules[];
} CPD_EXT_SIGNED_PACKAGE_INFO;

// Only the low two bits of NvmCompatibility are a value
#define CPD_EXT_NVM_COMPATIBILITY_MASK 0x03

// The size of the usage bitmap of signed package infos and key manifest entries
#define CPD_EXT_USAGE_BITMAP_SIZE 16

typedef struct CPD_EXT_MODULE_ATTRIBUTES_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT8 CompressionType;
    UINT8 Encryption;
    UINT16 Reserved;
    UINT32 UncompressedSize;
    UINT32 CompressedSize;
    UINT32 GlobalModuleId;
    // UINT8  ImageHash[]; with the actual hash size is 32 or 48 bytes
} CPD_EXT_MODULE_ATTRIBUTES;

static const size_t CpdExtModuleImageHashOffset = sizeof(CPD_EXT_MODULE_ATTRIBUTES);

#define CPD_EXT_MODULE_COMPRESSION_TYPE_UNCOMPRESSED 0
#define CPD_EXT_MODULE_COMPRESSION_TYPE_HUFFMAN      1
#define CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA         2

typedef struct CPD_EXT_IFWI_PARTITION_MANIFEST_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT8 PartitionName[4];
    UINT32 CompletePartitionLength;
    UINT16 PartitionVersionMinor;
    UINT16 PartitionVersionMajor;
    UINT32 DataFormatVersion;
    UINT32 InstanceId;
    UINT32 SupportMultipleInstances : 1;
    UINT32 SupportApiVersionBasedUpdate : 1;
    UINT32 ActionOnUpdate : 2;
    UINT32 ObeyFullUpdateRules : 1;
    UINT32 IfrEnableOnly : 1;
    UINT32 AllowCrossPointUpdate : 1;
    UINT32 AllowCrossHotfixUpdate : 1;
    UINT32 PartialUpdateOnly : 1;
    UINT32 NotMeasured : 1;
    UINT32 ReservedFlags : 22;
    UINT32 HashAlgorithm : 8;
    UINT32 HashSize : 24;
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

// Entries follow the fixed part of an extension; their count is in the fixed part or follows from the length
typedef struct CPD_EXT_SYSTEM_INFO_ENTRY_ {
    UINT8 Name[4];
    UINT16 VersionMinor;
    UINT16 VersionMajor;
    UINT16 UserId;
    UINT8 KeyUsage;
    UINT8 Flags;
} CPD_EXT_SYSTEM_INFO_ENTRY;

typedef struct CPD_EXT_INIT_SCRIPT_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT32 Reserved;
    UINT32 EntryCount;
} CPD_EXT_INIT_SCRIPT;

// Newer firmware adds a dword to each entry
typedef struct CPD_EXT_INIT_SCRIPT_ENTRY_ {
    UINT8 PartitionName[4];
    UINT8 ModuleName[12];
    UINT32 InitFlowFlags;
    UINT32 BootTypeFlags;
} CPD_EXT_INIT_SCRIPT_ENTRY;

typedef struct CPD_EXT_FEATURE_PERMISSIONS_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT32 EntryCount;
} CPD_EXT_FEATURE_PERMISSIONS;

typedef struct CPD_EXT_FEATURE_PERMISSIONS_ENTRY_ {
    UINT16 UserId;
    UINT16 Reserved;
} CPD_EXT_FEATURE_PERMISSIONS_ENTRY;

typedef struct CPD_EXT_PARTITION_INFO_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT8 PartitionName[4];
    UINT32 PartitionLength;
    UINT8 PartitionHash[32];
    UINT32 Vcn;
    UINT16 PartitionVersionMinor;
    UINT16 PartitionVersionMajor;
    UINT32 DataFormatVersion;
    UINT32 InstanceId;
    UINT32 Flags;
    UINT8 Reserved[20];
} CPD_EXT_PARTITION_INFO;

typedef struct CPD_EXT_PARTITION_INFO_MODULE_ {
    UINT8 Name[12];
    UINT8 Type;
    UINT8 Compression;
    UINT16 Reserved;
    UINT32 MetadataSize;
    UINT8 MetadataHash[32];
} CPD_EXT_PARTITION_INFO_MODULE;

#define CPD_EXT_MODULE_TYPE_PROCESS        0
#define CPD_EXT_MODULE_TYPE_SHARED_LIBRARY 1
#define CPD_EXT_MODULE_TYPE_DATA           2

typedef struct CPD_EXT_SHARED_LIB_ATTRIBUTES_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT32 ContextSize;
    UINT32 TotalAllocVirtualSpace;
    UINT32 CodeBaseAddress;
    UINT32 TlsSize;
    UINT32 Reserved;
} CPD_EXT_SHARED_LIB_ATTRIBUTES;

// Group IDs, 16 bits each, follow
typedef struct CPD_EXT_PROCESS_ATTRIBUTES_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT32 Flags;
    UINT32 MainThreadId;
    UINT32 CodeBaseAddress;
    UINT32 UncompressedCodeSize;
    UINT32 Cm0HeapSize;
    UINT32 BssSize;
    UINT32 DefaultHeapSize;
    UINT32 MainThreadEntry;
    UINT32 AllowedSysCalls[3];
    UINT16 UserId;
    UINT32 Reserved0;
    UINT16 Reserved1;
    UINT64 Reserved2;
} CPD_EXT_PROCESS_ATTRIBUTES;

typedef struct CPD_EXT_THREAD_ENTRY_ {
    UINT32 StackSize;
    UINT32 Flags;
    UINT32 SchedulingPolicy;
    UINT32 Reserved;
} CPD_EXT_THREAD_ENTRY;

typedef struct CPD_EXT_DEVICE_ENTRY_ {
    UINT32 DeviceId;
    UINT32 Reserved;
} CPD_EXT_DEVICE_ENTRY;

typedef struct CPD_EXT_MMIO_RANGE_ENTRY_ {
    UINT32 BaseAddress;
    UINT32 SizeLimit;
    UINT32 Flags;
} CPD_EXT_MMIO_RANGE_ENTRY;

typedef struct CPD_EXT_SPEC_FILE_PRODUCER_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT16 MajorNumber;
    UINT16 Flags;
} CPD_EXT_SPEC_FILE_PRODUCER;

typedef struct CPD_EXT_SPEC_FILE_PRODUCER_ENTRY_ {
    UINT8 Name[12];
    UINT16 AccessMode;
    UINT16 UserId;
    UINT16 GroupId;
    UINT8 MinorNumber;
    UINT8 Reserved0;
    UINT32 Reserved1;
} CPD_EXT_SPEC_FILE_PRODUCER_ENTRY;

typedef struct CPD_EXT_LOCKED_RANGE_ENTRY_ {
    UINT32 RangeBase;
    UINT32 RangeSize;
} CPD_EXT_LOCKED_RANGE_ENTRY;

typedef struct CPD_EXT_CLIENT_SYSTEM_INFO_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT32 FwSkuCapabilities;
    UINT32 FwSkuCapabilitiesReserved[7];
    UINT32 FwSkuAttributes;
    UINT32 FwSkuAttributesReserved;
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
    UINT16 UserId;
    UINT16 Reserved;
    UINT32 NvStorageQuota;
    UINT32 RamStorageQuota;
    UINT32 WopQuota;
} CPD_EXT_USER_INFO_ENTRY;

static const UINT32 CpdExtUserInfoWorkingDirSize = 36;

typedef struct CPD_EXT_KEY_MANIFEST_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT32 KeyManifestType;
    UINT32 KeyManifestSvn;
    UINT16 OemId;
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
    UINT16 HashSize;
} CPD_EXT_KEY_MANIFEST_ENTRY;

typedef struct CPD_EXT_ANTI_CLONING_SKU_ID_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT32 SkuType;
    UINT8 Reserved[16];
} CPD_EXT_ANTI_CLONING_SKU_ID;

// A 32- or 48-byte hash, two dwords and 16 reserved bytes follow
typedef struct CPD_EXT_ANTI_CLONING_SKU_ID_ENTRY_ {
    UINT32 Chunk;
    UINT32 Size;
    UINT8 Day;
    UINT8 Month;
    UINT16 Year;
} CPD_EXT_ANTI_CLONING_SKU_ID_ENTRY;

static const UINT32 CpdExtAntiCloningSkuIdEntryTailSize = 24;

typedef struct CPD_EXT_IMR_INFO_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT32 EntryCount;
    UINT8 Reserved[16];
} CPD_EXT_IMR_INFO;

// No source names the fields of an IMR Info entry
static const UINT32 CpdExtImrInfoEntrySize = 56;

typedef struct CPD_EXT_BOOT_POLICY_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT32 NemDataPages;
    UINT32 IbblHashAlgorithm;
    UINT32 IbblHashSize;
    UINT8 IbblHash[32];
    UINT32 IbbHashAlgorithm;
    UINT32 IbbHashSize;
    UINT8 IbbHash[32];
    UINT32 ObbHashAlgorithm;
    UINT32 ObbHashSize;
    UINT8 ObbHash[32];
    UINT32 IbbFlags;
    UINT64 IbbMchBar;
    UINT64 IbbVtdBar;
    UINT32 PmrlBase;
    UINT32 PmrlLimit;
    UINT32 PmrhBase;
    UINT32 PmrhLimit;
    UINT32 IbbEntryPoint;
    UINT32 IbbSegmentCount;
    UINT32 VendorAttributesSize;
} CPD_EXT_BOOT_POLICY;

// IOM, MGP and TBT metadata hold hashes; the hash, HashSize bytes, follows each entry
typedef struct CPD_EXT_TCSS_METADATA_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT32 Reserved;
} CPD_EXT_TCSS_METADATA;

typedef struct CPD_EXT_TCSS_HASH_ENTRY_ {
    UINT32 HashType;
    UINT32 HashAlgorithm;
    UINT32 HashSize;
} CPD_EXT_TCSS_HASH_ENTRY;

// Types 1Bh and 1Ch mean one thing in a metadata partition and another in a manifest
typedef struct CPD_EXT_IV_METADATA_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT8 Iv[16];
    UINT8 ImageHash[48];
} CPD_EXT_IV_METADATA;

// Extension 43: a count, then that many dwords
typedef struct CPD_EXT_DWORD_LIST_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT32 EntryCount;
} CPD_EXT_DWORD_LIST;

typedef struct CPD_EXT_SUB_BINARY_INFO_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT32 EntryCount;
    UINT8 Reserved[8];
} CPD_EXT_SUB_BINARY_INFO;

typedef struct CPD_EXT_SUB_BINARY_INFO_ENTRY_ {
    UINT8 Name[12];
    UINT16 VersionMajor;
    UINT16 VersionMinor;
    UINT16 VersionHotfix;
    UINT16 VersionBuild;
    UINT32 Metadata;
} CPD_EXT_SUB_BINARY_INFO_ENTRY;

typedef struct CPD_EXT_IPL_METADATA_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT32 Parameters[4];
    UINT64 Reserved;
} CPD_EXT_IPL_METADATA;

typedef struct CPD_EXT_RID_METADATA_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT32 Reserved;
    UINT16 Rids[16];
} CPD_EXT_RID_METADATA;

typedef struct CPD_EXT_GMF_CERTIFICATE_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT32 CertificateSize;
} CPD_EXT_GMF_CERTIFICATE;

typedef struct CPD_EXT_KEY_MANIFEST_V2_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT32 KeyManifestType;
    UINT16 OemId;
    UINT8 KeyManifestId;
    UINT8 KeyInfoType;
    UINT32 EpsKeyType;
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
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT8 PackageName[4];
    UINT32 Vcn;
    UINT32 Svn;
    UINT8 Usage;
    UINT8 Reserved0;
    UINT8 FwType;
    UINT8 FwSubType;
    UINT8 ModuleCount;
    UINT8 Reserved[15];
} CPD_EXT_SIGNED_PACKAGE_INFO_V2;

typedef struct CPD_EXT_PARTITION_ENCRYPTION_INFO_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT8 TestVector[16];
    UINT8 TestVectorIv[16];
    UINT8 Reserved[7];
    UINT8 WrapKeySvn;
    UINT8 WrappedCekIv[16];
    UINT8 WrappedCek[32];
} CPD_EXT_PARTITION_ENCRYPTION_INFO;

typedef struct CPD_EXT_SPS_PLATFORM_ID_ {
    UINT32 ExtensionType;
    UINT32 ExtensionLength;
    UINT8 FwType[2];
    UINT8 Platform[2];
    UINT32 Reserved;
} CPD_EXT_SPS_PLATFORM_ID;

// Restore previous packing rules
#pragma pack(pop)

// The name of an extension type, which for two types depends on whether the extension is in a metadata entry;
// an empty name means the type is unknown
UString cpdExtensionTypeToUstring(const UINT32 type, const bool inMetadata);

// Adds the extensions in the body of a manifest or metadata entry, from the local offset of the body on, and the
// entries of those that have them
USTATUS parseCpdExtensionsArea(ParserContext & context, const UModelIndex & index, const UINT32 localOffset);

#endif // INTEL_CSE_EXTENSION_H
