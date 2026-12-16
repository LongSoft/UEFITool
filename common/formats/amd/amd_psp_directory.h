/* amd_psp_directory.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The PSP, BIOS, combo and ISH directories of AMD flash images.
 */

#ifndef AMD_PSP_DIRECTORY_H
#define AMD_PSP_DIRECTORY_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

struct ParserContext;


// Make sure we use right packing rules
#pragma pack(push, 1)

// AMD signatures
#define AMD_EMBEDDED_FIRMWARE_SIGNATURE          0x55AA55AA
#define AMD_PSP_DIRECTORY_HEADER_SIGNATURE       0x50535024 // "$PSP"
#define AMD_PSPL2_DIRECTORY_HEADER_SIGNATURE     0x324C5024 // "$PL2"
#define AMD_BIOS_HEADER_SIGNATURE                0x44484224 // "$BHD"
#define AMD_BHDL2_HEADER_SIGNATURE               0x324C4224 // "$BL2"
#define AMD_PSP_COMBO_DIRECTORY_HEADER_SIGNATURE 0x50535032 // "2PSP"
#define AMD_PSP_BHD2_DIRECTORY_HEADER_SIGNATURE  0x44484232 // "2BHD"

// A PSP file can have a header of 100h bytes with this signature
#define AMD_PSP_FILE_HEADER_SIGNATURE 0x31535024 // "$PS1"
#define AMD_PSP_FILE_HEADER_SIZE      0x100

// The types of the signature behind the signed data of a PSP file, and their sizes
#define AMD_PSP_SIGNATURE_TYPE_RSA2048 0
#define AMD_PSP_SIGNATURE_TYPE_RSA4096 2
#define AMD_PSP_SIGNATURE_SIZE_RSA2048 0x100
#define AMD_PSP_SIGNATURE_SIZE_RSA4096 0x200

#define AMD_EMBEDDED_FIRMWARE_OFFSET    0x20000
#define AMD_EMBEDDED_FIRMWARE_COPY_SIZE 0x1000
#define AMD_DIRECTORY_ALIGNMENT         0x1000

typedef enum AMD_ADDR_MODE_ {
    AMD_ADDR_PHYSICAL = 0, // Physical address
    AMD_ADDR_REL_BIOS,     // Relative to beginning of image
    AMD_ADDR_REL_TABLE,    // Relative to table
    AMD_ADDR_REL_SLOT,     // Relative to table entry
} AMD_ADDR_MODE;
#define AMD_ADDRESS_MASK      0x3FFFFFFFFFFFFFFFULL // The two bits above it are the address mode
#define AMD_FLASH_WINDOW_SIZE 0x1000000             // The flash is mapped below 4 GB in windows of 16 MB

// The size of an AMD ROM holding this many bytes, a power of two up to 32 MB. Physical addresses are masked by it.
inline UINT32 amdRomSize(const UINT32 size)
{
    UINT32 romSize = 0x10000;
    while (romSize < size && romSize < 0x2000000)
        romSize <<= 1;
    return romSize;
}

// The size of the AMD flash in an image. A flash over 16 MB has 32 MB or more, so in a shorter image the bytes
// past 16 MB lie behind the flash, such as a footer of the file
inline UINT32 amdFlashSize(const UINT32 imageSize)
{
    return imageSize > 0x1000000 && imageSize < 0x2000000 ? 0x1000000 : imageSize;
}

// Tables of larger AMD flashes also give addresses in a window that maps the whole flash from FD00000000h, so the
// low 32 bits of such an address are an offset in the flash
#define AMD_FLASH_WINDOW_BASE 0xFD00000000ULL

// The offset in an AMD ROM of a physical address the PSP reads it at: masked to the ROM size, or to 16 MB above
// FF000000h in a bigger ROM, mapped in 16 MB windows. The window is the one at windowOffset. An address past 4 GB
// that is in a bigger ROM starting at FF000000h is in its upper half, others have data above their low 32 bits
inline UINT64 amdPhysicalOffset(const UINT64 address, const UINT32 romSize, const UINT32 windowOffset = 0)
{
    if (address > 0xFFFFFFFFULL && address < 0xFF000000ULL + romSize)
        return address - 0xFF000000ULL;
    const UINT32 low = (UINT32)address;
    return (low > 0xFF000000 && romSize > 0x1000000) ? (UINT64)windowOffset + (low & 0xFFFFFF)
                                                     : (low & (romSize - 1));
}

typedef enum AMD_FW_TYPE_ {
    AMD_FW_PSP_PUBKEY = 0x00,
    AMD_FW_PSP_BOOTLOADER = 0x01,
    AMD_FW_PSP_SECURED_OS = 0x02,
    AMD_FW_PSP_RECOVERY = 0x03,
    AMD_FW_PSP_NVRAM = 0x04,
    AMD_FW_RTM_PUBKEY = 0x05,
    AMD_FW_BIOS_RTM = 0x06,
    AMD_FW_BIOS_RTM_SIG = 0x07,
    AMD_FW_PSP_SMU_FIRMWARE = 0x08,
    AMD_FW_PSP_SECURED_DEBUG = 0x09,
    AMD_FW_ABL_PUBKEY = 0x0a,
    AMD_PSP_FUSE_CHAIN = 0x0b,
    AMD_FW_PSP_TRUSTLETS = 0x0c,
    AMD_FW_PSP_TRUSTLETKEY = 0x0d,
    AMD_FW_AGESA_RESUME = 0x10,
    AMD_FW_PSP_SMU_FIRMWARE2 = 0x12,
    AMD_DEBUG_UNLOCK = 0x13,
    AMD_PSP_MCLF_TRUSTLETS = 0x14, // ???
    AMD_FW_PSP_TEEIPKEY = 0x15,
    AMD_SEV_DRIVER = 0x1a,
    AMD_BOOT_DRIVER = 0x1b,
    AMD_SOC_DRIVER = 0x1c,
    AMD_DEBUG_DRIVER = 0x1d,
    AMD_INTERFACE_DRIVER = 0x1f,
    AMD_HW_IPCFG = 0x20,
    AMD_WRAPPED_IKEK = 0x21,
    AMD_TOKEN_UNLOCK = 0x22,
    AMD_FW_PSP_DIAG_BL = 0x23,
    AMD_FW_REG_ACCESS_POLICY = 0x24,
    AMD_MP2_FW = 0x25,
    AMD_FW_MP2_FW2 = 0x26,
    AMD_FW_USER_MODE_UNIT_TEST = 0x27,
    AMD_DRIVER_ENTRIES = 0x28,
    AMD_FW_KVM_IMAGE = 0x29,
    AMD_FW_MP5 = 0x2a,
    AMD_FW_EMBEDDED_FW_STRUCT = 0x2b,
    AMD_FW_TEE_WRITE_ONCE_NVRAM = 0x2c,
    AMD_S0I3_DRIVER = 0x2d,
    AMD_FW_PREMIUM_MP0_DXIO = 0x2e,
    AMD_FW_PREMIUM_MP1 = 0x2f,
    AMD_ABL0 = 0x30,
    AMD_ABL1 = 0x31,
    AMD_ABL2 = 0x32,
    AMD_ABL3 = 0x33,
    AMD_ABL4 = 0x34,
    AMD_ABL5 = 0x35,
    AMD_ABL6 = 0x36,
    AMD_ABL7 = 0x37,
    AMD_SEV_DATA = 0x38,
    AMD_SEV_CODE = 0x39,
    AMD_FW_PSP_WHITELIST = 0x3a,
    AMD_VBIOS_BTLOADER = 0x3c,
    AMD_FW_WLAN_UMAC = 0x3d,
    AMD_FW_WLAN_IMAC = 0x3e,
    AMD_FW_WLAN_BT = 0x3f,
    AMD_FW_L2_PTR = 0x40,
    AMD_FW_IMC = 0x41,
    AMD_FW_DXIO = 0x42,
    AMD_FW_DXIO_PHY_SRAM_PUBKEY = 0x43,
    AMD_FW_USB_PHY = 0x44,
    AMD_FW_TOS_SEC_POLICY = 0x45,
    AMD_EFS_BACKUP = 0x46,
    AMD_FW_DRTM_TA = 0x47,
    AMD_FW_RECOVERYAB_A = 0x48,
    AMD_FW_RECOVERYAB_B = 0x4A,
    AMD_FW_BIOS_TABLE = 0x49,
    AMD_FW_PREMIUM_SEC_POLICY = 0x4c,
    AMD_FW_PREMIUM_DEBUG_UNLOCK = 0x4d,
    AMD_FW_PMU_PUBKEY = 0x4e,
    AMD_FW_UMC = 0x4f,
    AMD_FW_KEYDB_BL = 0x50,
    AMD_FW_KEYDB_TOS = 0x51,
    AMD_FW_PSP_VERSTAGE = 0x52,
    AMD_FW_VERSTAGE_SIG = 0x53,
    AMD_RPMC_NVRAM = 0x54,
    AMD_FW_SPL = 0x55,
    AMD_FW_TOS_SPL = 0x56,
    AMD_FW_BL_CVIP_TABLE = 0x57,
    AMD_FW_DMCU_ERAM = 0x58,
    AMD_FW_DMCU_ISR = 0x59,
    AMD_FW_MSMU = 0x5a,
    AMD_FW_MSMU2 = 0x5b,
    AMD_FW_SPIROM_CFG = 0x5c,
    AMD_FW_MPIO = 0x5d,
    AMD_FW_DF_TOPOLOGY = 0x5e,
    AMD_FW_TPMLITE = 0x5f,    /* family 17h & 19h */
    AMD_FW_PSP_SMUSCS = 0x5f, /* family 15h & 16h */
    AMD_FW_PSP_RAS_DRIVER = 0x64,
    AMD_FW_PSP_RAS_TA = 0x65,
    AMD_FW_PSP_FHP_DRIVER = 0x67,
    AMD_FW_PSP_SPDM_DRIVER = 0x68,
    AMD_FW_PSP_DPE_DRIVER = 0x69,
    AMD_FW_PSP_PRE_MEM_DRIVER = 0x6a,
    AMD_FW_PSP_MP_RAS_DRIVER = 0x6b,
    AMD_FW_PSP_POST_MEM_DRIVER = 0x6c,
    AMD_FW_DMCUB = 0x71,
    AMD_FW_DMCUB_DATA = 0x72,
    AMD_FW_PSP_BOOTLOADER_AB = 0x73,
    AMD_FW_PSP_PLATFORM_DRIVER = 0x74,
    AMD_FW_SOFT_FUSING = 0x75,
    AMD_RIB = 0x76,
    AMD_FW_OEM_SYS_TA = 0x80,
    AMD_FW_OEM_SYS_TA_KEY = 0x81,
    AMD_FW_OEM_IKEK = 0x82,
    AMD_FW_OEM_TKEK = 0x84,
    AMD_FW_AMF_SRAM = 0x85,
    AMD_FW_AMF_DRAM = 0x86,
    AMD_FW_MFD_MPM = 0x87,
    AMD_FW_AMF_WLAN = 0x88,
    AMD_FW_AMF_MFD = 0x89,
    AMD_FW_USB4_PHY = 0x8a,
    AMD_FW_FIPS_MODULE = 0x8b,
    AMD_FW_MPDMA_TF = 0x8c,
    AMD_TA_IKEK = 0x8d,
    AMD_FW_PSP_SFDR = 0x8e,
    AMD_FW_OFFCHIP_USB4 = 0x8f,
    AMD_FW_MPCCX = 0x90,
    AMD_FW_GMI3_PHY = 0x91,
    AMD_FW_MPDMA_PM = 0x92,
    AMD_FW_PROM21 = 0x93,
    AMD_FW_LSDMA = 0x94,
    AMD_FW_C20_MP = 0x95,
    AMD_FW_NPU = 0x96,
    AMD_FW_SFFS_PUBKEY = 0x97,
    AMD_FW_FCFG_TABLE = 0x98,
    AMD_FW_PMF = 0x99,
    AMD_FW_MINIMSMU = 0x9a,
    AMD_FW_GFXIMU_0 = 0x9b,
    AMD_FW_GFXIMU_1 = 0x9c,
    AMD_FW_SRAM_FW_EXT = 0x9d,
    AMD_FW_SFDR_DATA = 0x9e,
    AMD_FW_TOS_WL_BIN = 0x9f,
    AMD_FW_UMSMU = 0xa2,
    AMD_FW_S3IMG = 0xa0,
    AMD_FW_USB_NATIVE_DP = 0xa3,
    AMD_FW_USBDP = 0xa4,
    AMD_FW_USBSS = 0xa5,
    AMD_FW_USB4 = 0xa6,
    AMD_FW_OFFCHIP_XHCI_SATA_PCIE = 0xa7,
    AMD_FW_ASP_LIBSEC = 0xaa,
    AMD_FW_ART_FMC = 0xab,
    AMD_FW_ART_RUNTIME = 0xac,
    AMD_FW_ART_KEYDB = 0xad,
    AMD_FW_ASP_LIBROM_OVERLAY = 0xae,
    AMD_FW_MPM_CONTEXT = 0xb0,
} AMD_FW_TYPE;

typedef enum AMD_BIOS_TYPE_ {
    AMD_BIOS_RTM_PUBKEY = 0x05,
    AMD_BIOS_RTM_PUBKEY2 = 0x06,
    AMD_BIOS_SIG = 0x07,
    // The PSP directory's HW IP configuration, kept in the BIOS directory by some platforms
    AMD_BIOS_HW_IPCFG = 0x20,
    AMD_BIOS_APCB = 0x60,
    AMD_BIOS_APOB = 0x61,
    AMD_BIOS_BIN = 0x62,
    AMD_BIOS_APOB_NV = 0x63,
    AMD_BIOS_PMUI = 0x64,
    AMD_BIOS_PMUD = 0x65,
    AMD_BIOS_UCODE = 0x66,
    AMD_BIOS_CORE_MCE_DATA = 0x67,
    AMD_BIOS_APCB_BK = 0x68,
    AMD_BIOS_EARLY_VGA = 0x69,
    AMD_BIOS_MP2_CFG = 0x6a,
    AMD_BIOS_PSP_SHARED_MEM = 0x6b,
    AMD_BIOS_NV_ST = 0x6d,
    AMD_BIOS_DEBUG_UNIT = 0x6e,
    AMD_BIOS_OEM_LOGO = 0x6f,
    AMD_BIOS_L2_PTR = 0x70,
    AMD_BIOS_DDRPHY_PCU = 0x77,
    AMD_BIOS_MP_RAS_TA = 0x7b,
    AMD_BIOS_OC_PROFILE = 0x7c,
    // No name is known for this type; an entry holding a video BIOS is named after it
    AMD_BIOS_TYPE_99 = 0x99,
} AMD_BIOS_TYPE;

// Embedded firmware descriptor
typedef struct AMD_EMBEDDED_FIRMWARE_ {
    UINT32 Signature;        // 0x55AA55AA
    UINT32 IMC_Firmware;     // Pointer to IMC blob
    UINT32 GEC_Firmware;     // Pointer to GEC blob
    UINT32 xHCI_Firmware;    // Pointer to xHCI blob
    UINT32 PSP_Directory;    // Use NewPSP_Directory when 0 or AMD_INVALID_SIZE
    UINT32 NewPSP_Directory; // Could be upper 32-bit of PSP_Directory
    UINT32 BIOS0_Entry;      // Unused?
    UINT32 BIOS1_Entry;      // Used by EFS1.0
    // Might be a BIOS directory or Combo directory table
    UINT32 BIOS2_Entry;    // Unused?
    UINT32 EFS_Generation; // only used after RAVEN/PICASSO
    // EFS 1.0
    //  PLATFORM_CARRIZO      15h (60-6fh)  10220B00h
    //  PLATFORM_STONEYRIDGE  15h (60-6fh)  10220B00h
    //  PLATFORM_RAVEN        17h (00-0fh)  BC0A0000h
    //  PLATFORM_PICASSO      17h (10-2fh)  BC0A0000h
    // EFS 2.0
    //  PLATFORM_RENOIR       17h (10-1fh)  BC0C0000h
    //  PLATFORM_LUCIENNE     17h (60-6fh)  BC0C0000h
    //  PLATFORM_CEZANNE      19h (50-5fh)  BC0C0140h
    //  PLATFORM_MENDOCINO    17h (A0-Afh)  BC0D0900h
    //  PLATFORM_PHOENIX      19h (70-7fh)  BC0D0400h
    //  PLATFORM_GLINDA       17h
    //  PLATFORM_GENOA        19h           BC0C0111h
    //  PLATFORM_FAEGAN       19h           BC0E1000h
    UINT32 BIOS3_Entry; // only used when not using A/B recovery
    // Might be a BIOS directory or Combo directory table
    UINT32 BackupPSP_Directory;
    UINT32 Promontory_Firmware;
    UINT32 Reserved_1[7];
} AMD_EMBEDDED_FIRMWARE;

// clang-format off
#define AMD_ADDITIONAL_INFO_V0_DEF \
    UINT32               \
        DirSize     : 10,\
        SpiBlockSize: 4, \
        BaseAddress : 15,\
        AddrMode    : 2, \
        Version     : 1
// clang-format on

// clang-format off
#define AMD_ADDITIONAL_INFO_V1_DEF \
    UINT32                \
        DirSize      : 16,\
        SpiBlockSize : 4, \
        DirHeaderSize: 4, \
        AddrMode     : 2, \
        Reserved     : 5, \
        Version      : 1
// clang-format on

#define AMD_ADDITIONAL_INFO_DEF                                                                                   \
    union {                                                                                                       \
        struct {                                                                                                  \
            AMD_ADDITIONAL_INFO_V0_DEF;                                                                           \
        };                                                                                                        \
        struct {                                                                                                  \
            AMD_ADDITIONAL_INFO_V1_DEF;                                                                           \
        } v1;                                                                                                     \
    }

typedef struct AMD_ADDITIONAL_INFO_ {
    union {
        UINT32 raw;
        struct {
            AMD_ADDITIONAL_INFO_DEF;
        };
    };
} AMD_ADDITIONAL_INFO;

#define AMD_COMMON_HEADER_DEF                                                                                     \
    UINT32 Cookie;                                                                                                \
    UINT32 Checksum;                                                                                              \
    UINT32 NumEntries

// Common part of PSP/BIOS/Combo headers
typedef struct AMD_COMMON_HEADER_ {
    AMD_COMMON_HEADER_DEF;
} AMD_COMMON_HEADER;

#define AMD_PSPBIOS_COMMON_HEADER_DEF                                                                             \
    AMD_COMMON_HEADER_DEF;                                                                                        \
    union {                                                                                                       \
        AMD_ADDITIONAL_INFO AdditionalInfo;                                                                       \
        struct {                                                                                                  \
            AMD_ADDITIONAL_INFO_DEF;                                                                              \
        };                                                                                                        \
    }

// Common part of PSP/BIOS headers
typedef struct AMD_PSPBIOS_COMMON_HEADER_ {
    AMD_PSPBIOS_COMMON_HEADER_DEF;
} AMD_PSPBIOS_COMMON_HEADER;

// PSP directory header
typedef struct AMD_PSP_DIRECTORY_HEADER_ {
    AMD_PSPBIOS_COMMON_HEADER_DEF; // cookie = 0x50535024
} AMD_PSP_DIRECTORY_HEADER;

#define AMD_ADDRESS_ADDRESSMODE_DEF                                                                               \
    UINT64                                                                                                        \
    Address:                                                                                                      \
    62, AddrMode : 2

typedef struct AMD_ADDRESS_ADDRESSMODE_ {
    union {
        UINT64 raw;
        struct {
            AMD_ADDRESS_ADDRESSMODE_DEF;
        };
    };
} AMD_ADDRESS_ADDRESSMODE;

#define AMD_PSP_DIRECTORY_ENTRY_FLAGS_DEF                                                                         \
    UINT16                                                                                                        \
    RomId:                                                                                                        \
    2, Writable : 1, Instance : 4, Reserved : 9

typedef struct AMD_PSP_DIRECTORY_ENTRY_FLAGS_ {
    union {
        UINT16 raw;
        struct {
            AMD_PSP_DIRECTORY_ENTRY_FLAGS_DEF;
        };
    };
} AMD_PSP_DIRECTORY_ENTRY_FLAGS;

typedef struct AMD_PSP_DIRECTORY_ENTRY_ {
    UINT8 Type;
    UINT8 SubProgram;
    union {
        AMD_PSP_DIRECTORY_ENTRY_FLAGS Flags;
        struct {
            AMD_PSP_DIRECTORY_ENTRY_FLAGS_DEF;
        };
    };
    UINT32 Size;
    union {
        AMD_ADDRESS_ADDRESSMODE AddressMode;
        struct {
            AMD_ADDRESS_ADDRESSMODE_DEF;
        };
    };
} AMD_PSP_DIRECTORY_ENTRY;

// The known fields of the header of a PSP file. The signed size counts from the end of the header
typedef struct AMD_PSP_FILE_HEADER_ {
    UINT8 Unknown[16];
    UINT32 Signature;
    UINT32 SignedSize;
    UINT8 Unknown2[24];
    UINT32 Signed;
    UINT32 SignatureType;
    UINT8 KeyId[16];
    UINT32 Compressed;
    UINT32 Unknown3;
    UINT32 UncompressedSize;
    UINT8 Unknown4[24];
    UINT32 SizeInFlash;
} AMD_PSP_FILE_HEADER;

// The header of a compressed BIOS binary, a zlib stream follows it. The rest of it is zeros
typedef struct AMD_COMPRESSED_BIOS_HEADER_ {
    UINT8 Reserved[20];
    UINT32 CompressedSize;
    UINT8 Reserved2[232];
} AMD_COMPRESSED_BIOS_HEADER;

// The signed data of some PSP files is a table of their parts, ended by a zero offset or the end of the data. Each
// part is a signed file of its own, and the offsets count from the start of the first file
#define AMD_PSP_FILE_MAX_PARTS 64 // Real tables have up to 24

typedef struct AMD_PSP_FILE_PART_ {
    UINT32 Number;
    UINT32 Offset;
} AMD_PSP_FILE_PART;

// PSP combo directory header
typedef struct AMD_PSP_COMBO_DIRECTORY_HEADER_ {
    AMD_COMMON_HEADER_DEF; // cookie = 0x50535032
    UINT32 Lookup;         // 0 - by PSP Id, 1 - by Family Id
    UINT64 Reserved[2];
} AMD_PSP_COMBO_DIRECTORY_HEADER;

typedef struct AMD_PSP_COMBO_ENTRY_ {
    UINT32 IdSel; // 0 - Id is PSP Id, 1 - Id is Family Id
    UINT32 Id;
    UINT32 L2Address;
    UINT32 Reserved; // ???
} AMD_PSP_COMBO_ENTRY;

// BIOS directory header
typedef struct AMD_BIOS_DIRECTORY_HEADER_ {
    AMD_PSPBIOS_COMMON_HEADER_DEF; // cookie = 0x44484224
} AMD_BIOS_DIRECTORY_HEADER;

#define AMD_BIOS_DIRECTORY_ENTRY_FLAGS_DEF                                                                        \
    UINT16                                                                                                        \
    ResetImage:                                                                                                   \
    1, CopyImage : 1, ReadOnly : 1, Compressed : 1, Instance : 4, SubProgram : 3, RomId : 2, Writable : 1,        \
        Reserved : 2

typedef struct AMD_BIOS_DIRECTORY_ENTRY_FLAGS_ {
    union {
        UINT16 raw;
        struct {
            AMD_BIOS_DIRECTORY_ENTRY_FLAGS_DEF;
        };
    };
} AMD_BIOS_DIRECTORY_ENTRY_FLAGS;

typedef struct AMD_BIOS_DIRECTORY_ENTRY_ {
    UINT8 Type;
    UINT8 RegionType;
    union {
        AMD_BIOS_DIRECTORY_ENTRY_FLAGS Flags;
        struct {
            AMD_BIOS_DIRECTORY_ENTRY_FLAGS_DEF;
        };
    };
    UINT32 Size;
    union {
        AMD_ADDRESS_ADDRESSMODE AddressMode;
        struct {
            AMD_ADDRESS_ADDRESSMODE_DEF;
        };
    };
    UINT64 Destination;
} AMD_BIOS_DIRECTORY_ENTRY;

typedef struct AMD_ISH_DIRECTORY_TABLE_ {
    UINT32 Checksum;
    UINT32 BootPriority; // 0xFFFFFFFF: A/B, 1: B/A
    UINT32 UpdateRetryCount;
    UINT8 GlitchRetryCount;
    UINT8 Reserved_1[3];
    UINT32 L2Address;
    UINT32 PspId;
    UINT32 SlotMaxSize;
    UINT32 Reserved_2;
} AMD_ISH_DIRECTORY_TABLE;

// Restore previous packing rules
#pragma pack(pop)


// AMD specific
UString pspFileName(const UINT8 type);
UString biosFileName(const UINT8 type);
UINT32 pspDirectoryOffset(ParserContext & context, const UByteArray & amdImage, const UINT32 address);
UINT32 pspFileOffset(ParserContext & context, const UByteArray & amdImage, const UINT32 dirOffset,
                     const UINT32 slotBase, const UINT8 dirMode, const UINT32 size,
                     const AMD_ADDRESS_ADDRESSMODE & location);
USTATUS pspParseISHDirectory(ParserContext & context, const UByteArray & amdImage, const UINT32 offset,
                             const UModelIndex & parent, UModelIndex & index, const bool probe = false);
USTATUS pspParseComboEntries(ParserContext & context, const UByteArray & amdImage, const UINT32 offset,
                             const UINT32 headerSize, const UINT32 numEntries, const UModelIndex & parent,
                             const bool probe = false);
USTATUS pspParseBIOSEntries(ParserContext & context, const UByteArray & amdImage, const UINT32 offset,
                            const UINT32 headerSize, const UINT32 numEntries, const UModelIndex & parent,
                            const bool probe = false);
USTATUS pspParsePSPEntries(ParserContext & context, const UByteArray & amdImage, const UINT32 offset,
                           const UINT32 headerSize, const UINT32 numEntries, const UModelIndex & parent,
                           const bool probe = false);
USTATUS pspParseDirectory(ParserContext & context, const UByteArray & amdImage, const UINT32 offset,
                          const Subtypes::DirectorySubtypes expected, const UModelIndex & parent,
                          UModelIndex & index, const bool probe = false);
void pspParseUnnamedDirectories(ParserContext & context, const UByteArray & amdImage, const UModelIndex & index);
void pspParseHpCopies(ParserContext & context, const UByteArray & amdImage,
                      const std::vector<std::pair<UINT32, UINT32>> & regions,
                      const std::vector<std::pair<UINT32, UString>> & fetDirectories, const UModelIndex & index);

// Whether a dword is the cookie of a PSP, BIOS or combo directory table, which image slot headers don't have
bool isAmdDirectoryCookie(const UINT32 cookie);
// A directory table at offset with a known cookie and a valid checksum, which proves one no pointer names
bool pspDirectoryChecksumValid(const UByteArray & amdImage, const UINT32 offset);

#endif // AMD_PSP_DIRECTORY_H
