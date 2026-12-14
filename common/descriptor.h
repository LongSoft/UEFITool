/* descriptor.h

Copyright (c) 2016, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHWARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
*/

#ifndef DESCRIPTOR_H
#define DESCRIPTOR_H

#include "basetypes.h"
#include "ustring.h"
#include "ubytearray.h"

// Make sure we use right packing rules
#pragma pack(push, 1)

// Flash descriptor header
typedef struct FLASH_DESCRIPTOR_HEADER_ {
    UINT8 ReservedVector[16]; // Reserved for ARM ResetVector, 0xFFs on x86/x86-64 machines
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
    // FLMAP 1
    union {
        LittleEndianBits<UINT32, 0, 8> MasterBase;
        // Zero-based number of flash masters, three bits wide
        LittleEndianBits<UINT32, 8, 3> NumberOfMasters;
        LittleEndianBits<UINT32, 16, 8> PchStrapsBase;
        // One-based number of UINT32s to read as PCH straps, min=0, max=255 (1 Kb)
        LittleEndianBits<UINT32, 24, 8> NumberOfPchStraps;
    };
    // FLMAP 2
    union {
        LittleEndianBits<UINT32, 0, 8> ProcStrapsBase;
        // One-based number of UINT32s to read as processor straps, min=0, max=255 (1 Kb)
        LittleEndianBits<UINT32, 8, 8> NumberOfProcStraps;
    };
    // FLMAP 3
    LE_UINT32 DescriptorVersion; // Reserved prior to Coffee Lake
} FLASH_DESCRIPTOR_MAP;

// Component section structure
// Flash parameters DWORD structure
typedef struct FLASH_PARAMETERS_ {
    LittleEndianBits<UINT32, 17, 3> ReadClockFrequency; // Hardcoded value of 20 Mhz (000b) in v1 descriptors
} FLASH_PARAMETERS;

typedef struct FLASH_DESCRIPTOR_COMPONENT_SECTION_ {
    // Bit field with SPI flash parameters, changes almost every CPU generation, so will remain mostly undefined for now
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

// Masters 6 and 7 of the 16 KB layout, by their index in the section
#define FLASH_DESCRIPTOR_MASTER_6_INDEX 5
#define FLASH_DESCRIPTOR_MASTER_7_INDEX 6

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

// FLMAP2 from Tiger Lake on: the CPU straps follow the MIP table, at an offset in bits [11:2]
#define FLASH_DESCRIPTOR_CPU_STRAPS_OFFSET_MASK 0x00000FFC
#define FLASH_DESCRIPTOR_CPU_STRAPS_COUNT_SHIFT 16
// Bits reserved in that form, set in the older one by the strap count and register-init fields
#define FLASH_DESCRIPTOR_CPU_STRAPS_RESERVED 0xFF00F003

// VSCC table entry structure
typedef struct VSCC_TABLE_ENTRY_ {
    UINT8 VendorId;           // JEDEC VendorID byte
    UINT8 DeviceId0;          // JEDEC DeviceID first byte
    UINT8 DeviceId1;          // JEDEC DeviceID second byte
    UINT8 ReservedZero;       // Reserved, must be zero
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

// The image directory that region 2 holds instead of ME firmware on server flash without a PCH. It names the parts
// the image was built from and their versions, with no offsets or sizes
#define IMD_SIGNATURE 0x444D4924 // "$IMD"

typedef struct IMD_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Size; // The header and every record
    LE_UINT32 Unknown;
    LE_UINT32 Crc32; // CRC-32 of Size bytes, this field left out
} IMD_HEADER;

// Records follow the header up to Size, one after another. Properties fill a record past this fixed part up to its
// length: a key and a value, each a length byte and that many bytes
typedef struct IMD_RECORD_ {
    UINT8 Type;
    LE_UINT16 Length; // The whole record
    CHAR8 Name[32];
    LE_UINT16 Version[4];
    LE_UINT16 Unknown;
    LE_UINT16 Value;
} IMD_RECORD;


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
    LE_UINT32 Signature;        // 0x55AA55AA
    LE_UINT32 IMC_Firmware;     // Pointer to IMC blob
    LE_UINT32 GEC_Firmware;     // Pointer to GEC blob
    LE_UINT32 xHCI_Firmware;    // Pointer to xHCI blob
    LE_UINT32 PSP_Directory;    // Use NewPSP_Directory when 0 or AMD_INVALID_SIZE
    LE_UINT32 NewPSP_Directory; // Could be upper 32-bit of PSP_Directory
    LE_UINT32 BIOS0_Entry;      // Unused?
    LE_UINT32 BIOS1_Entry;      // Used by EFS1.0
    // Might be a BIOS directory or Combo directory table
    LE_UINT32 BIOS2_Entry;    // Unused?
    LE_UINT32 EFS_Generation; // only used after RAVEN/PICASSO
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
    LE_UINT32 BIOS3_Entry; // only used when not using A/B recovery
    // Might be a BIOS directory or Combo directory table
    LE_UINT32 BackupPSP_Directory;
    LE_UINT32 Promontory_Firmware;
    LE_UINT32 Reserved_1[7];
} AMD_EMBEDDED_FIRMWARE;

// The bit fields of these definitions share one integer, so they are the members of a union
// clang-format off
#define AMD_ADDITIONAL_INFO_V0_DEF                  \
    LittleEndianBits<UINT32, 0, 10> DirSize;        \
    LittleEndianBits<UINT32, 10, 4> SpiBlockSize;   \
    LittleEndianBits<UINT32, 14, 15> BaseAddress;   \
    LittleEndianBits<UINT32, 29, 2> AddrMode;       \
    LittleEndianBits<UINT32, 31, 1> Version
// clang-format on

// clang-format off
#define AMD_ADDITIONAL_INFO_V1_DEF                  \
    LittleEndianBits<UINT32, 0, 16> DirSize;        \
    LittleEndianBits<UINT32, 16, 4> SpiBlockSize;   \
    LittleEndianBits<UINT32, 20, 4> DirHeaderSize;  \
    LittleEndianBits<UINT32, 24, 2> AddrMode;       \
    LittleEndianBits<UINT32, 26, 5> Reserved;       \
    LittleEndianBits<UINT32, 31, 1> Version
// clang-format on

#define AMD_ADDITIONAL_INFO_DEF                                                                                   \
    AMD_ADDITIONAL_INFO_V0_DEF;                                                                                   \
    union {                                                                                                       \
        AMD_ADDITIONAL_INFO_V1_DEF;                                                                               \
    } v1

typedef struct AMD_ADDITIONAL_INFO_ {
    union {
        LE_UINT32 raw;
        AMD_ADDITIONAL_INFO_DEF;
    };
} AMD_ADDITIONAL_INFO;

#define AMD_COMMON_HEADER_DEF                                                                                     \
    LE_UINT32 Cookie;                                                                                             \
    LE_UINT32 Checksum;                                                                                           \
    LE_UINT32 NumEntries

// Common part of PSP/BIOS/Combo headers
typedef struct AMD_COMMON_HEADER_ {
    AMD_COMMON_HEADER_DEF;
} AMD_COMMON_HEADER;

#define AMD_PSPBIOS_COMMON_HEADER_DEF                                                                             \
    AMD_COMMON_HEADER_DEF;                                                                                        \
    union {                                                                                                       \
        AMD_ADDITIONAL_INFO AdditionalInfo;                                                                       \
        AMD_ADDITIONAL_INFO_DEF;                                                                                  \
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
    LittleEndianBits<UINT64, 0, 62> Address;                                                                      \
    LittleEndianBits<UINT64, 62, 2> AddrMode

typedef struct AMD_ADDRESS_ADDRESSMODE_ {
    union {
        LE_UINT64 raw;
        AMD_ADDRESS_ADDRESSMODE_DEF;
    };
} AMD_ADDRESS_ADDRESSMODE;

#define AMD_PSP_DIRECTORY_ENTRY_FLAGS_DEF                                                                         \
    LittleEndianBits<UINT16, 0, 2> RomId;                                                                         \
    LittleEndianBits<UINT16, 2, 1> Writable;                                                                      \
    LittleEndianBits<UINT16, 3, 4> Instance;                                                                      \
    LittleEndianBits<UINT16, 7, 9> Reserved

typedef struct AMD_PSP_DIRECTORY_ENTRY_FLAGS_ {
    union {
        LE_UINT16 raw;
        AMD_PSP_DIRECTORY_ENTRY_FLAGS_DEF;
    };
} AMD_PSP_DIRECTORY_ENTRY_FLAGS;

typedef struct AMD_PSP_DIRECTORY_ENTRY_ {
    UINT8 Type;
    UINT8 SubProgram;
    union {
        AMD_PSP_DIRECTORY_ENTRY_FLAGS Flags;
        AMD_PSP_DIRECTORY_ENTRY_FLAGS_DEF;
    };
    LE_UINT32 Size;
    union {
        AMD_ADDRESS_ADDRESSMODE AddressMode;
        AMD_ADDRESS_ADDRESSMODE_DEF;
    };
} AMD_PSP_DIRECTORY_ENTRY;

// The known fields of the header of a PSP file. The signed size counts from the end of the header
typedef struct AMD_PSP_FILE_HEADER_ {
    UINT8 Unknown[16];
    LE_UINT32 Signature;
    LE_UINT32 SignedSize;
    UINT8 Unknown2[24];
    LE_UINT32 Signed;
    LE_UINT32 SignatureType;
    UINT8 KeyId[16];
    LE_UINT32 Compressed;
    LE_UINT32 Unknown3;
    LE_UINT32 UncompressedSize;
    UINT8 Unknown4[24];
    LE_UINT32 SizeInFlash;
} AMD_PSP_FILE_HEADER;

// The header of a compressed BIOS binary, a zlib stream follows it. The rest of it is zeros
typedef struct AMD_COMPRESSED_BIOS_HEADER_ {
    UINT8 Reserved[20];
    LE_UINT32 CompressedSize;
    UINT8 Reserved2[232];
} AMD_COMPRESSED_BIOS_HEADER;

// The signed data of some PSP files is a table of their parts, ended by a zero offset or the end of the data. Each
// part is a signed file of its own, and the offsets count from the start of the first file
#define AMD_PSP_FILE_MAX_PARTS 64 // Real tables have up to 24

typedef struct AMD_PSP_FILE_PART_ {
    LE_UINT32 Number;
    LE_UINT32 Offset;
} AMD_PSP_FILE_PART;

// PSP combo directory header
typedef struct AMD_PSP_COMBO_DIRECTORY_HEADER_ {
    AMD_COMMON_HEADER_DEF; // cookie = 0x50535032
    LE_UINT32 Lookup;      // 0 - by PSP Id, 1 - by Family Id
    LE_UINT64 Reserved[2];
} AMD_PSP_COMBO_DIRECTORY_HEADER;

typedef struct AMD_PSP_COMBO_ENTRY_ {
    LE_UINT32 IdSel; // 0 - Id is PSP Id, 1 - Id is Family Id
    LE_UINT32 Id;
    LE_UINT32 L2Address;
    LE_UINT32 Reserved; // ???
} AMD_PSP_COMBO_ENTRY;

// BIOS directory header
typedef struct AMD_BIOS_DIRECTORY_HEADER_ {
    AMD_PSPBIOS_COMMON_HEADER_DEF; // cookie = 0x44484224
} AMD_BIOS_DIRECTORY_HEADER;

#define AMD_BIOS_DIRECTORY_ENTRY_FLAGS_DEF                                                                        \
    LittleEndianBits<UINT16, 0, 1> ResetImage;                                                                    \
    LittleEndianBits<UINT16, 1, 1> CopyImage;                                                                     \
    LittleEndianBits<UINT16, 2, 1> ReadOnly;                                                                      \
    LittleEndianBits<UINT16, 3, 1> Compressed;                                                                    \
    LittleEndianBits<UINT16, 4, 4> Instance;                                                                      \
    LittleEndianBits<UINT16, 8, 3> SubProgram;                                                                    \
    LittleEndianBits<UINT16, 11, 2> RomId;                                                                        \
    LittleEndianBits<UINT16, 13, 1> Writable;                                                                     \
    LittleEndianBits<UINT16, 14, 2> Reserved

typedef struct AMD_BIOS_DIRECTORY_ENTRY_FLAGS_ {
    union {
        LE_UINT16 raw;
        AMD_BIOS_DIRECTORY_ENTRY_FLAGS_DEF;
    };
} AMD_BIOS_DIRECTORY_ENTRY_FLAGS;

typedef struct AMD_BIOS_DIRECTORY_ENTRY_ {
    UINT8 Type;
    UINT8 RegionType;
    union {
        AMD_BIOS_DIRECTORY_ENTRY_FLAGS Flags;
        AMD_BIOS_DIRECTORY_ENTRY_FLAGS_DEF;
    };
    LE_UINT32 Size;
    union {
        AMD_ADDRESS_ADDRESSMODE AddressMode;
        AMD_ADDRESS_ADDRESSMODE_DEF;
    };
    LE_UINT64 Destination;
} AMD_BIOS_DIRECTORY_ENTRY;

typedef struct AMD_ISH_DIRECTORY_TABLE_ {
    LE_UINT32 Checksum;
    LE_UINT32 BootPriority; // 0xFFFFFFFF: A/B, 1: B/A
    LE_UINT32 UpdateRetryCount;
    UINT8 GlitchRetryCount;
    UINT8 Reserved_1[3];
    LE_UINT32 L2Address;
    LE_UINT32 PspId;
    LE_UINT32 SlotMaxSize;
    LE_UINT32 Reserved_2;
} AMD_ISH_DIRECTORY_TABLE;

// Restore previous packing rules
#pragma pack(pop)

// Calculate address of data structure addressed by descriptor address format
// 8 bit base or limit
extern const UINT8* calculateAddress8(const UINT8* baseAddress, const UINT8 baseOrLimit);
// 16 bit base or limit
extern const UINT8* calculateAddress16(const UINT8* baseAddress, const UINT16 baseOrLimit);

// Calculate offset of region using it's base
extern UINT32 calculateRegionOffset(const UINT16 base);
// Calculate size of region using it's base and limit
extern UINT32 calculateRegionSize(const UINT16 base, const UINT16 limit);

// Return human-readable chip name for given JEDEC ID
extern UString jedecIdToUString(UINT8 vendorId, UINT8 deviceId0, UINT8 deviceId1);

#endif // DESCRIPTOR_H
