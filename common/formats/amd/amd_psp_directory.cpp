/* amd_psp_directory.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parsers of the directories of AMD flash images.
 */

#include "amd_psp_directory.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_option_rom.h"
#include "amd_efs.h"
#include "amd_image.h"
#include "amd_psp_file.h"
#include "amd_psp_signature.h"

static const char UNKNOWN_FILE_NAME[] = "unknown";

// Whether a dword is the cookie of a PSP, BIOS or combo directory table, which image slot headers don't have
bool isAmdDirectoryCookie(const UINT32 cookie)
{
    switch (cookie) {
        case AMD_PSP_DIRECTORY_HEADER_SIGNATURE:
        case AMD_PSPL2_DIRECTORY_HEADER_SIGNATURE:
        case AMD_BIOS_HEADER_SIGNATURE:
        case AMD_BHDL2_HEADER_SIGNATURE:
        case AMD_PSP_COMBO_DIRECTORY_HEADER_SIGNATURE:
        case AMD_PSP_BHD2_DIRECTORY_HEADER_SIGNATURE:  return true;
        default:                                       return false;
    }
}

// The processor starts at the last 16 bytes of the BIOS binary. They hold a jump after two NOPs or a cache flush,
// or a far jump to the last 64 KB. coreboot's near jump comes first, and its distance back is written in 32 bits,
// of which the processor reads 16. Any other jump is a byte that packed data has by chance as well
static bool endsInStartupJump(const UByteArray & data, const UINT32 offset, const UINT32 size)
{
    // A binary that isn't all there is reported when its file is added
    UINT8 vector[16] = { };
    if (size < sizeof(vector) || !ByteReader(data).read((UINT64)offset + size - sizeof(vector), vector))
        return true;
    const UINT8 topSegment[] = { 0x00, 0xF0 }; // F000h, behind the offset of a far jump
    const UINT8 backward[] = { 0xFF, 0xFF };   // The highest bytes of a negative distance
    const UINT8* const behindOffset = &vector[sizeof(UINT8) + sizeof(UINT16)];
    if (vector[0] == X86_JMP_FAR_OPCODE)
        return memcmp(behindOffset, topSegment, sizeof(topSegment)) == 0;
    if (vector[0] == X86_JMP_NEAR_OPCODE)
        return memcmp(behindOffset, backward, sizeof(backward)) == 0;
    const bool flushesCaches = vector[0] == X86_TWO_BYTE_OPCODE && vector[1] == X86_WBINVD_OPCODE;
    if (!flushesCaches && (vector[0] != X86_NOP_OPCODE || vector[1] != X86_NOP_OPCODE))
        return false;
    UINT32 jump = 2;
    while (jump < 4 && vector[jump] == X86_NOP_OPCODE)
        jump++;
    return vector[jump] == X86_JMP_NEAR_OPCODE
        || vector[jump] == X86_JMP_FAR_OPCODE
        || vector[jump] == X86_JMP_SHORT_OPCODE;
}

// A directory table at offset with a known cookie and a valid checksum, which proves one no pointer names
bool pspDirectoryChecksumValid(const UByteArray & amdImage, const UINT32 offset)
{
    const ByteReader reader(amdImage);
    AMD_COMMON_HEADER header;
    if (!reader.read(offset, header))
        return false;
    UINT32 headerSize = sizeof(AMD_PSPBIOS_COMMON_HEADER);
    UINT32 entrySize;
    switch (header.Cookie) {
        case AMD_PSP_DIRECTORY_HEADER_SIGNATURE:
        case AMD_PSPL2_DIRECTORY_HEADER_SIGNATURE:     entrySize = sizeof(AMD_PSP_DIRECTORY_ENTRY); break;
        case AMD_BIOS_HEADER_SIGNATURE:
        case AMD_BHDL2_HEADER_SIGNATURE:               entrySize = sizeof(AMD_BIOS_DIRECTORY_ENTRY); break;
        case AMD_PSP_COMBO_DIRECTORY_HEADER_SIGNATURE:
        case AMD_PSP_BHD2_DIRECTORY_HEADER_SIGNATURE:
            headerSize = sizeof(AMD_PSP_COMBO_DIRECTORY_HEADER);
            entrySize = sizeof(AMD_PSP_COMBO_ENTRY);
            break;
        default: return false;
    }
    const UINT32 checksumOffset = offsetof(AMD_COMMON_HEADER, Checksum) + sizeof(AMD_COMMON_HEADER::Checksum);
    const UINT64 tableSize = headerSize + (UINT64)header.NumEntries * entrySize;
    return header.NumEntries <= AMD_MAX_DIRECTORY_ENTRIES
        && reader.fits(offset, tableSize)
        && fletcher32(amdImage.mid(offset + checksumOffset, (int)(tableSize - checksumOffset))) == header.Checksum;
}

bool isBlankCookie(const UByteArray & amdImage, const UINT32 offset)
{
    UINT32 cookie = 0;
    return ByteReader(amdImage).read(offset, cookie) && (cookie == 0 || cookie == AMD_ERASED_DWORD);
}

// PSP and BIOS directories number their entry types separately, so the same value can name
// different files in each, and each directory has its own names
UString pspFileName(const UINT8 type)
{
    UString fileName;

    switch (type) {
        case AMD_FW_PSP_PUBKEY:           fileName = "AMD public key"; break;
        case AMD_FW_PSP_BOOTLOADER:       fileName = "PSP initial bootloader"; break;
        case AMD_FW_PSP_SECURED_OS:       fileName = "PSP secured OS"; break;
        case AMD_FW_PSP_RECOVERY:         fileName = "PSP recovery bootloader"; break;
        case AMD_FW_PSP_NVRAM:            fileName = "PSP NVRAM"; break;
        case AMD_FW_RTM_PUBKEY:           fileName = "BIOS RTM public key"; break;
        case AMD_FW_BIOS_RTM:             fileName = "BIOS RTM firmware"; break;
        case AMD_FW_BIOS_RTM_SIG:         fileName = "BIOS RTM signature"; break;
        case AMD_FW_PSP_SMU_FIRMWARE:     fileName = "SMU firmware"; break;
        case AMD_FW_PSP_SECURED_DEBUG:    fileName = "AMD secure debug key"; break;
        case AMD_FW_ABL_PUBKEY:           fileName = "OEM ABL public key"; break;
        case AMD_PSP_FUSE_CHAIN:          fileName = "PSP fuse chain"; break;
        case AMD_FW_PSP_TRUSTLETS:        fileName = "PSP trustlets"; break;
        case AMD_FW_PSP_TRUSTLETKEY:      fileName = "PSP trustlet key"; break;
        case AMD_FW_AGESA_RESUME:         fileName = "AGESA resume firmware"; break;
        case AMD_FW_PSP_SMU_FIRMWARE2:    fileName = "SMU firmware 2"; break;
        case AMD_DEBUG_UNLOCK:            fileName = "PSP debug unlock"; break;
        case AMD_PSP_MCLF_TRUSTLETS:      fileName = "PSP MCLF trustlets"; break;
        case AMD_FW_PSP_TEEIPKEY:         fileName = "PSP TEE IP key"; break;
        case AMD_SEV_DRIVER:              fileName = "SEV driver"; break;
        case AMD_BOOT_DRIVER:             fileName = "Boot driver"; break;
        case AMD_SOC_DRIVER:              fileName = "SoC driver"; break;
        case AMD_DEBUG_DRIVER:            fileName = "Debug driver"; break;
        case AMD_INTERFACE_DRIVER:        fileName = "Interface driver"; break;
        case AMD_HW_IPCFG:                fileName = "HW IP configuration"; break;
        case AMD_WRAPPED_IKEK:            fileName = "Wrapped iKEK"; break;
        case AMD_TOKEN_UNLOCK:            fileName = "Token unlock"; break;
        case AMD_FW_PSP_DIAG_BL:          fileName = "PSP diagnostic bootloader"; break;
        case AMD_FW_REG_ACCESS_POLICY:    fileName = "Register access policy"; break;
        case AMD_MP2_FW:                  fileName = "MP2 firmware"; break;
        case AMD_FW_MP2_FW2:              fileName = "MP2 firmware 2"; break;
        case AMD_FW_USER_MODE_UNIT_TEST:  fileName = "User mode unit test"; break;
        case AMD_DRIVER_ENTRIES:          fileName = "Driver entries"; break;
        case AMD_FW_KVM_IMAGE:            fileName = "KVM image"; break;
        case AMD_FW_MP5:                  fileName = "MP5 firmware"; break;
        case AMD_FW_EMBEDDED_FW_STRUCT:   fileName = "Embedded firmware structure"; break;
        case AMD_FW_TEE_WRITE_ONCE_NVRAM: fileName = "TEE write-once NVRAM"; break;
        case AMD_S0I3_DRIVER:             fileName = "S0i3 driver"; break;
        case AMD_FW_PREMIUM_MP0_DXIO:     fileName = "Premium chipset MP0 DXIO firmware"; break;
        case AMD_FW_PREMIUM_MP1:          fileName = "Premium chipset MP1 firmware"; break;
        case AMD_ABL0:                    fileName = "AGESA bootloader stage 0"; break;
        case AMD_ABL1:                    fileName = "AGESA bootloader stage 1"; break;
        case AMD_ABL2:                    fileName = "AGESA bootloader stage 2"; break;
        case AMD_ABL3:                    fileName = "AGESA bootloader stage 3"; break;
        case AMD_ABL4:                    fileName = "AGESA bootloader stage 4"; break;
        case AMD_ABL5:                    fileName = "AGESA bootloader stage 5"; break;
        case AMD_ABL6:                    fileName = "AGESA bootloader stage 6"; break;
        case AMD_ABL7:                    fileName = "AGESA bootloader stage 7"; break;
        case AMD_SEV_DATA:                fileName = "SEV data"; break;
        case AMD_SEV_CODE:                fileName = "SEV code"; break;
        case AMD_FW_PSP_WHITELIST:        fileName = "PSP whitelist"; break;
        case AMD_VBIOS_BTLOADER:          fileName = "Video BIOS bootloader"; break;
        case AMD_FW_WLAN_UMAC:            fileName = "WLAN UMAC firmware"; break;
        case AMD_FW_WLAN_IMAC:            fileName = "WLAN IMAC firmware"; break;
        case AMD_FW_WLAN_BT:              fileName = "WLAN Bluetooth firmware"; break;
        case AMD_FW_L2_PTR:               fileName = "PSP L2 directory"; break;
        case AMD_FW_IMC:                  fileName = "IMC firmware"; break;
        case AMD_FW_DXIO:                 fileName = "DXIO firmware"; break;
        case AMD_FW_DXIO_PHY_SRAM_PUBKEY: fileName = "DXIO PHY SRAM firmware public key"; break;
        case AMD_FW_USB_PHY:              fileName = "USB PHY firmware"; break;
        case AMD_FW_TOS_SEC_POLICY:       fileName = "TOS security policy"; break;
        case AMD_EFS_BACKUP:              fileName = "EFS backup"; break;
        case AMD_FW_DRTM_TA:              fileName = "DRTM trusted application"; break;
        case AMD_FW_RECOVERYAB_A:         fileName = "PSP L2A directory"; break;
        case AMD_FW_RECOVERYAB_B:         fileName = "PSP L2B directory"; break;
        case AMD_FW_BIOS_TABLE:           fileName = "BIOS L2 A/B directory"; break;
        case AMD_FW_PREMIUM_SEC_POLICY:   fileName = "Premium chipset security policy"; break;
        case AMD_FW_PREMIUM_DEBUG_UNLOCK: fileName = "Premium chipset debug unlock"; break;
        case AMD_FW_PMU_PUBKEY:           fileName = "PMU public key"; break;
        case AMD_FW_UMC:                  fileName = "UMC firmware"; break;
        case AMD_FW_KEYDB_BL:             fileName = "Bootloader key database"; break;
        case AMD_FW_KEYDB_TOS:            fileName = "TOS key database"; break;
        case AMD_FW_PSP_VERSTAGE:         fileName = "PSP verstage firmware"; break;
        case AMD_FW_VERSTAGE_SIG:         fileName = "Verstage signature"; break;
        case AMD_RPMC_NVRAM:              fileName = "Replay-protected NVRAM"; break;
        case AMD_FW_SPL:                  fileName = "Bootloader SPL table"; break;
        case AMD_FW_TOS_SPL:              fileName = "TOS SPL table"; break;
        case AMD_FW_BL_CVIP_TABLE:        fileName = "Bootloader CVIP table"; break;
        case AMD_FW_DMCU_ERAM:            fileName = "Embedded RAM display MCU"; break;
        case AMD_FW_DMCU_ISR:             fileName = "ISR display MCU"; break;
        case AMD_FW_MSMU:                 fileName = "Management SMU microcode"; break;
        case AMD_FW_MSMU2:                fileName = "Management SMU microcode 2"; break;
        case AMD_FW_SPIROM_CFG:           fileName = "SPI ROM configuration"; break;
        case AMD_FW_MPIO:                 fileName = "MPIO firmware"; break;
        case AMD_FW_DF_TOPOLOGY:          fileName = "Data fabric topology"; break;
        // TPM lite on families 17h and 19h, AMD_FW_PSP_SMUSCS "PSP SMU SCS" on families 15h and 16h
        case AMD_FW_TPMLITE:                fileName = "TPM lite"; break;
        case AMD_FW_PSP_RAS_DRIVER:         fileName = "RAS driver"; break;
        case AMD_FW_PSP_RAS_TA:             fileName = "RAS trusted application"; break;
        case AMD_FW_PSP_FHP_DRIVER:         fileName = "FHP driver"; break;
        case AMD_FW_PSP_SPDM_DRIVER:        fileName = "SPDM driver"; break;
        case AMD_FW_PSP_DPE_DRIVER:         fileName = "DPE driver"; break;
        case AMD_FW_PSP_PRE_MEM_DRIVER:     fileName = "Pre-memory driver"; break;
        case AMD_FW_PSP_MP_RAS_DRIVER:      fileName = "MP RAS driver"; break;
        case AMD_FW_PSP_POST_MEM_DRIVER:    fileName = "Post-memory driver"; break;
        case AMD_FW_DMCUB:                  fileName = "Display MCU-B firmware"; break;
        case AMD_FW_DMCUB_DATA:             fileName = "Display MCU-B data"; break;
        case AMD_FW_PSP_BOOTLOADER_AB:      fileName = "PSP recovery A/B bootloader"; break;
        case AMD_FW_PSP_PLATFORM_DRIVER:    fileName = "PSP platform driver"; break;
        case AMD_FW_SOFT_FUSING:            fileName = "Soft fusing binary"; break;
        case AMD_RIB:                       fileName = "Register initialization binary"; break;
        case AMD_FW_OEM_SYS_TA:             fileName = "OEM system trusted application"; break;
        case AMD_FW_OEM_SYS_TA_KEY:         fileName = "OEM system TA signing key"; break;
        case AMD_FW_OEM_IKEK:               fileName = "OEM iKEK"; break;
        case AMD_FW_OEM_TKEK:               fileName = "OEM tKEK"; break;
        case AMD_FW_AMF_SRAM:               fileName = "AMF SRAM"; break;
        case AMD_FW_AMF_DRAM:               fileName = "AMF DRAM"; break;
        case AMD_FW_MFD_MPM:                fileName = "MFD MPM"; break;
        case AMD_FW_AMF_WLAN:               fileName = "AMF WLAN"; break;
        case AMD_FW_AMF_MFD:                fileName = "AMF MFD"; break;
        case AMD_FW_USB4_PHY:               fileName = "USB4 PHY firmware"; break;
        case AMD_FW_FIPS_MODULE:            fileName = "FIPS certification module"; break;
        case AMD_FW_MPDMA_TF:               fileName = "MPDMA TF firmware"; break;
        case AMD_TA_IKEK:                   fileName = "TA iKEK"; break;
        case AMD_FW_PSP_SFDR:               fileName = "Security firmware data recorder"; break;
        case AMD_FW_OFFCHIP_USB4:           fileName = "Off-chip USB4 firmware"; break;
        case AMD_FW_MPCCX:                  fileName = "MPCCX"; break;
        case AMD_FW_GMI3_PHY:               fileName = "GMI3 PHY"; break;
        case AMD_FW_MPDMA_PM:               fileName = "MPDMA page migration firmware"; break;
        case AMD_FW_PROM21:                 fileName = "PROM21 firmware"; break;
        case AMD_FW_LSDMA:                  fileName = "LSDMA"; break;
        case AMD_FW_C20_MP:                 fileName = "C20 MP"; break;
        case AMD_FW_NPU:                    fileName = "NPU firmware"; break;
        case AMD_FW_SFFS_PUBKEY:            fileName = "AMD SFFS public key"; break;
        case AMD_FW_FCFG_TABLE:             fileName = "Factory configuration"; break;
        case AMD_FW_PMF:                    fileName = "PMF binary"; break;
        case AMD_FW_MINIMSMU:               fileName = "Mini-SMU"; break;
        case AMD_FW_GFXIMU_0:               fileName = "GFX IMU 0"; break;
        case AMD_FW_GFXIMU_1:               fileName = "GFX IMU 1"; break;
        case AMD_FW_SRAM_FW_EXT:            fileName = "SRAM firmware extension"; break;
        case AMD_FW_SFDR_DATA:              fileName = "Security firmware data recorder data"; break;
        case AMD_FW_TOS_WL_BIN:             fileName = "TOS whitelist"; break;
        case AMD_FW_S3IMG:                  fileName = "S3 image"; break;
        case AMD_FW_UMSMU:                  fileName = "Unified management SMU"; break;
        case AMD_FW_USB_NATIVE_DP:          fileName = "USB native DisplayPort"; break;
        case AMD_FW_USBDP:                  fileName = "USB DisplayPort"; break;
        case AMD_FW_USBSS:                  fileName = "USB SuperSpeed"; break;
        case AMD_FW_USB4:                   fileName = "USB4"; break;
        case AMD_FW_OFFCHIP_XHCI_SATA_PCIE: fileName = "Off-chip xHCI, SATA and PCIe firmware"; break;
        case AMD_FW_ASP_LIBSEC:             fileName = "ASP security library"; break;
        case AMD_FW_ART_FMC:                fileName = "ART FMC image"; break;
        case AMD_FW_ART_RUNTIME:            fileName = "ART runtime firmware"; break;
        case AMD_FW_ART_KEYDB:              fileName = "ART key database"; break;
        case AMD_FW_ASP_LIBROM_OVERLAY:     fileName = "ASP ROM library overlay firmware"; break;
        case AMD_FW_MPM_CONTEXT:            fileName = "MPM context"; break;
        // Unknown type
        default: fileName = UNKNOWN_FILE_NAME; break;
    }

    return fileName;
}

UString biosFileName(const UINT8 type)
{
    UString fileName;

    switch (type) {
        case AMD_BIOS_RTM_PUBKEY:     fileName = "BIOS RTM public key"; break;
        case AMD_BIOS_RTM_PUBKEY2:    fileName = "BIOS RTM public key 2"; break;
        case AMD_BIOS_SIG:            fileName = "BIOS signature"; break;
        case AMD_BIOS_HW_IPCFG:       fileName = "HW IP configuration"; break;
        case AMD_BIOS_APCB:           fileName = "AMD Platform Configuration Block"; break;
        case AMD_BIOS_APOB:           fileName = "AMD Platform Override Block"; break;
        case AMD_BIOS_BIN:            fileName = "BIOS binary"; break;
        case AMD_BIOS_APOB_NV:        fileName = "APOB non-volatile"; break;
        case AMD_BIOS_PMUI:           fileName = "PMU firmware"; break;
        case AMD_BIOS_PMUD:           fileName = "PMU data"; break;
        case AMD_BIOS_UCODE:          fileName = "CPU microcode patch"; break;
        case AMD_BIOS_CORE_MCE_DATA:  fileName = "Core MCE data"; break;
        case AMD_BIOS_APCB_BK:        fileName = "APCB backup"; break;
        case AMD_BIOS_EARLY_VGA:      fileName = "Early video BIOS"; break;
        case AMD_BIOS_MP2_CFG:        fileName = "MP2 configuration"; break;
        case AMD_BIOS_PSP_SHARED_MEM: fileName = "PSP shared memory descriptor"; break;
        case AMD_BIOS_NV_ST:          fileName = "BIOS NV storage"; break;
        case AMD_BIOS_DEBUG_UNIT:     fileName = "Debug unit"; break;
        case AMD_BIOS_OEM_LOGO:       fileName = "OEM logo image"; break;
        case AMD_BIOS_L2_PTR:         fileName = "BIOS L2 directory"; break;
        case AMD_BIOS_DDRPHY_PCU:     fileName = "DDR PHY PCU firmware"; break;
        case AMD_BIOS_MP_RAS_TA:      fileName = "MP RAS trusted application"; break;
        case AMD_BIOS_OC_PROFILE:     fileName = "Overclocking sweet spot profile"; break;
        // Unknown type
        default: fileName = UNKNOWN_FILE_NAME; break;
    }

    return fileName;
}

UINT32 pspDirectoryOffset(ParserContext & context, const UByteArray & amdImage, const UINT32 address)
{
    AMD_ADDRESS_ADDRESSMODE location;
    location.raw = address;
    return pspFileOffset(context, amdImage, 0, 0, AMD_ADDR_PHYSICAL, sizeof(UINT32), location);
}

// Resolves the location of a directory entry: the mode of its directory applies, unless it is relative to the
// directory or slot, then the entry's does. A flash offset of FF000000h or more is physical. Physical addresses
// are masked to the ROM size, or to 16 MB above FF000000h in a 32 MB ROM, in the half that holds the directory. A
// slot starts at the PSP directory of an A/B recovery partition, the AMD tool takes 0 outside of one.
UINT32 pspFileOffset(ParserContext & context, const UByteArray & amdImage, const UINT32 dirOffset,
                     const UINT32 slotBase, const UINT8 dirMode, const UINT32 size,
                     const AMD_ADDRESS_ADDRESSMODE & location)
{
    // Since we are operating on the BIOS/bank image, the result is an offset from its start.
    // The top 2 bits of the location are the address mode of the entry. The low 32 bits are the address, only a
    // physical one can be past 4 GB.
    // The size isn't checked here: pointers to ISH tables have none,
    // and files without one are skipped later
    const UINT32 address = (UINT32)location.raw;
    const UINT8 entryMode = (UINT8)(location.raw >> 62);
    UINT8 mode = dirMode;
    if (mode == AMD_ADDR_REL_TABLE || mode == AMD_ADDR_REL_SLOT)
        mode = entryMode;
    // No flash is large enough to hold an offset of FF000000h or more, so such an address is physical, whatever
    // mode the directory or the entry gives
    if (mode == AMD_ADDR_REL_BIOS && address >= AMD_FLASH_MAPPING_BASE)
        mode = AMD_ADDR_PHYSICAL;

    UINT64 addr;
    switch (mode) {
        case AMD_ADDR_PHYSICAL:
            // How a flash over 32 MB maps addresses past 4 GB or in its other 16 MB windows isn't known
            if (amdImage.size() <= 2 * AMD_FLASH_WINDOW_SIZE) {
                const UINT32 flashOffset = dirOffset + context.imageState.amd.missingStart;
                addr = amdPhysicalOffset(location.raw & AMD_ADDRESS_MASK, context.imageState.amd.romSize,
                                         flashOffset - flashOffset % AMD_FLASH_WINDOW_SIZE);
            }
            else {
                addr = amdPhysicalOffset(address, context.imageState.amd.romSize);
            }
            break;
        case AMD_ADDR_REL_BIOS:  addr = address; break;
        case AMD_ADDR_REL_TABLE: addr = (UINT64)dirOffset + address; break;
        default:                 // relative to the slot
            addr = (UINT64)slotBase + address;
            break;
    }
    // Both count from the start of the ROM, which isn't there in a copy of its end
    if (mode == AMD_ADDR_PHYSICAL || mode == AMD_ADDR_REL_BIOS) {
        if (addr < context.imageState.amd.missingStart)
            return UINT32_MAX;
        addr -= context.imageState.amd.missingStart;
    }

    if (size != UINT32_MAX && context.imageState.amd.maxOffset < addr + size)
        context.imageState.amd.maxOffset = addr + size;

    if (addr >= (UINT64)amdImage.size()) {
        context.imageState.amd.outOfRange++;
        return UINT32_MAX;
    }

    return (UINT32)addr;
}

static bool isPspDirectoryAt(const ByteReader & reader, const UINT32 offset)
{
    UINT32 cookie = 0;
    return offset < UINT32_MAX
        && reader.read(offset, cookie)
        && (cookie == AMD_PSP_DIRECTORY_HEADER_SIGNATURE || cookie == AMD_PSPL2_DIRECTORY_HEADER_SIGNATURE);
}

// Whether an ISH table is one without a checksum, which only the directory at its address tells
static bool isShortSlotHeader(ParserContext & context, const UByteArray & amdImage, const UINT32 offset,
                              AMD_ISH_SHORT_DIRECTORY_TABLE & header)
{
    const ByteReader reader(amdImage);
    return reader.read(offset, header)
        && isPspDirectoryAt(reader, pspDirectoryOffset(context, amdImage, header.L2Address));
}

static ItemInfo slotHeaderInfo(const AMD_ISH_DIRECTORY_TABLE & tbl, const UINT32 checksum,
                               const UString & location)
{
    ItemInfo info;
    info.checksum("Checksum", tbl.Checksum, checksum, 8);
    info.phrases("PSP L2 location", usprintf("%Xh, ", tbl.L2Address) + location);
    if (tbl.BootPriority == AMD_ISH_PRIORITY_PRIMARY)
        info.named("Boot priority", tbl.BootPriority, UString("primary"), 8);
    else if (tbl.BootPriority == AMD_ISH_PRIORITY_SECONDARY)
        info.named("Boot priority", tbl.BootPriority, UString("secondary"), 8);
    else
        info.hex("Boot priority", tbl.BootPriority, 8);
    info.size("Slot max size", tbl.SlotMaxSize);
    info.hex("PSP ID", tbl.PspId, 8);
    return info;
}

static ItemInfo slotHeaderInfo(const AMD_ISH_SHORT_DIRECTORY_TABLE & header, const UString & location)
{
    ItemInfo info;
    info.text("Checksum", "none");
    info.phrases("PSP L2 location", usprintf("%Xh, ", header.L2Address) + location);
    info.hex("Boot priority", header.BootPriority, 8);
    return info;
}

USTATUS pspParseISHDirectory(ParserContext & context, const UByteArray & amdImage, const UINT32 offset,
                             const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    TreeModel* model = context.model;
    // Parse ISH table
    const ByteReader reader(amdImage);
    AMD_ISH_DIRECTORY_TABLE tbl;
    if (!reader.read(offset, tbl))
        return U_BUFFER_TOO_SMALL;

    // Checksum starts right after checksum field
    const UINT32 checksumOffset = offsetof(AMD_ISH_DIRECTORY_TABLE, Checksum)
        + sizeof(AMD_ISH_DIRECTORY_TABLE::Checksum); // Start after checksum field
    const UINT32 checksum = fletcher32(amdImage.mid(offset + checksumOffset, sizeof(tbl) - checksumOffset));
    const bool isRight = checksum == tbl.Checksum;
    AMD_ISH_SHORT_DIRECTORY_TABLE shortTable = { };
    const bool isShort = !isRight && isShortSlotHeader(context, amdImage, offset, shortTable);
    const UINT32 length = isShort ? sizeof(shortTable) : sizeof(tbl);
    const UINT32 address = isShort ? shortTable.L2Address : tbl.L2Address;
    if (!isRight && !isShort && !probe)
        context.msgError(PspMessages::IshChecksumInvalid,
                         usprintf("ISH directory table at offset %Xh checksum is invalid", offset), parent);

    // A physical address always lands in the ROM, so with an invalid checksum only a PSP directory at the
    // L2 location shows that these bytes are an ISH table
    const UINT32 dirOffset = pspDirectoryOffset(context, amdImage, address);
    if (!isRight && !isPspDirectoryAt(reader, dirOffset)) {
        if (!probe)
            context.msgWarning(PspMessages::IshTargetUnknown,
                               usprintf("Unknown directory table at offset %Xh", offset), parent);
        return U_INVALID_PARAMETER;
    }

    // Add ISH directory image tree item
    USTATUS result;
    if (probe)
        context.imageState.amd.probedRanges.push_back(std::make_pair(offset, (UINT64)offset + length));
    if (!probe) {
        const UString dirName = "ISH directory table";
        const UString location = pspLocation(context, parent, dirOffset);
        const ItemInfo info =
            isShort ? slotHeaderInfo(shortTable, location) : slotHeaderInfo(tbl, checksum, location);
        const AmdItem item = {
            Types::DirectoryTable, Subtypes::ISHDirectory, dirName, UString(), info.toString(), 0, length
        };
        result = insertByRange(context, offset, item, parent, index);
        if (result != U_SUCCESS && result != U_DIR_ALREADY_EXIST)
            return result;
        // Once the table is in the tree the entry is named after it, the caller names it only on a failure
        if (model->type(parent) == Types::DirectoryTableEntry)
            model->setName(parent, model->name(parent) + dirName);
        if (result == U_DIR_ALREADY_EXIST)
            return U_SUCCESS;
    }

    if (dirOffset < UINT32_MAX) {
        // Add PSP L2 directory tree item, a failure is reported here and the ISH table stays as parsed
        UModelIndex childIndex;
        result = pspParseDirectory(context, amdImage, dirOffset, Subtypes::PSPDirectory, index, childIndex, probe);
        if (result != U_SUCCESS) {
            if (!probe)
                context.msgError(PspMessages::IshDirectoryFailed,
                                 UString("Failed to parse PSP directory table pointed to by ISH directory table"),
                                 index);
        }
    }
    else if (!probe && !context.imageState.amd.missingStart) {
        context.msgError(PspMessages::IshDirectoryOutsideImage,
                         usprintf("PSP directory table location (%Xh) is invalid", address), parent);
    }

    return U_SUCCESS;
}

USTATUS pspParseComboEntries(ParserContext & context, const UByteArray & amdImage, const UINT32 offset,
                             const UINT32 headerSize, const UINT32 numEntries, const UModelIndex & parent,
                             const bool probe)
{
    TreeModel* model = context.model;
    const Subtypes::DirectorySubtypes type = Subtypes::ComboDirectory;

    const ByteReader reader(amdImage);
    for (UINT32 i = 0; i < numEntries; i++) {
        USTATUS result = U_ELEMENTS_NOT_FOUND;
        const UINT32 entryOffset = offset + headerSize + i * sizeof(AMD_PSP_COMBO_ENTRY);
        AMD_PSP_COMBO_ENTRY e;
        if (!reader.read(entryOffset, e))
            break;

        // Add PSP table entry image tree item
        const char* idKind = e.IdSel ? "Family" : "Psp";
        const UString entryText = usprintf("%sId %08Xh", idKind, e.Id);
        const UINT32 dirOffset = pspDirectoryOffset(context, amdImage, e.L2Address);
        UModelIndex entryIndex;
        if (!probe) {
            ItemInfo info;
            info.named("ID select", e.IdSel, UString("by ") + UString(idKind) + UString("Id"), 8);
            info.hex("ID", e.Id, 8);
            info.phrases("L2 location", usprintf("%Xh, ", e.L2Address) + pspLocation(context, parent, dirOffset));
            entryIndex =
                model->addItem(entryOffset - offset, Types::DirectoryTableEntry, type, usprintf("%u - ", i + 1),
                               entryText, info.toString(), UByteArray(),
                               amdImage.mid(entryOffset, sizeof(AMD_PSP_COMBO_ENTRY)), UByteArray(), parent);
        }
        UModelIndex childIndex;
        if (dirOffset < UINT32_MAX)
            result = pspParseDirectory(context, amdImage, dirOffset, Subtypes::AnyDirectory, entryIndex,
                                       childIndex, probe);
        if (probe)
            continue;

        // The vendor can leave out the directory of a processor that the board doesn't take
        if (dirOffset < UINT32_MAX && result != U_SUCCESS && !isBlankCookie(amdImage, dirOffset)) {
            context.msgError(
                PspMessages::ComboDirectoryFailed,
                usprintf("Failed to parse directory table pointed to by Combo directory table (entry %u)", i + 1),
                entryIndex);
        }
        else if (dirOffset == UINT32_MAX && !context.imageState.amd.missingStart) {
            context.msgError(
                PspMessages::ComboDirectoryOutsideImage,
                usprintf(
                    "Directory table location (%Xh) pointed to by Combo directory table (entry %u) is invalid",
                    e.L2Address, i + 1),
                entryIndex);
        }
        if (result != U_SUCCESS) {
            model->setName(entryIndex, model->name(entryIndex) + ": unknown directory table");
            continue;
        }
        UString itemText = entryText;
        if (!model->text(childIndex).isEmpty())
            itemText = model->text(childIndex) + UString(", ") + entryText;
        model->setText(childIndex, itemText);
    }
    return U_SUCCESS;
}

// The text of a PSP or BIOS directory entry: its type, with its subprogram and instance when they are set
static UString entryText(const UINT8 type, const UINT32 subProgram, const UINT32 instance)
{
    UString text = usprintf("Type %02Xh", type);
    if (subProgram)
        text += usprintf(", Subprogram %Xh", subProgram);
    if (instance)
        text += usprintf(", Instance %01Xh", instance);
    return text;
}

// What the name of an entry ends with: the name of its file, with its subprogram and instance when they are set
static UString entryNameTail(const UString & fileName, const UINT32 subProgram, const UINT32 instance)
{
    UString tail = fileName;
    if (subProgram != 0 || instance != 0)
        tail += usprintf(" (%X:%01X)", subProgram, instance);
    return tail;
}

// The info of a BIOS directory entry, with where its file is
static UString biosEntryInfo(const AMD_BIOS_DIRECTORY_ENTRY & e, const UString & place)
{
    ItemInfo info;
    info.hex("Type", e.Type, 2);
    info.hex("Region type", e.RegionType, 2);
    info.hex("Flags", e.Flags.raw, 4);
    info.hex("  Subprogram", e.SubProgram, 1);
    info.hex("  Instance", e.Instance, 1);
    info.hex("  ROM ID", e.RomId, 1);
    info.yesNo("  Reset image", e.ResetImage);
    info.yesNo("  Copy image", e.CopyImage);
    info.yesNo("  Read only", e.ReadOnly);
    info.yesNo("  Writable", e.Writable);
    info.yesNo("  Compressed", e.Compressed);
    info.size("File size", e.Size);
    const UINT64 address = e.Address;
    info.phrases("File location", usprintf("%" PRIX64 "h, ", address) + place);
    info.hex("Address mode", e.AddrMode, 1);
    info.hex("Destination", e.Destination);
    return info.toString();
}

// The info of a PSP directory entry, with the place its location leads to
static UString pspEntryInfo(const AMD_PSP_DIRECTORY_ENTRY & e, const UString & place)
{
    ItemInfo info;
    info.hex("Type", e.Type, 2);
    info.hex("Subprogram", e.SubProgram, 2);
    info.hex("Flags", e.Flags.raw, 4);
    info.hex("  Instance", e.Instance, 1);
    info.hex("  ROM ID", e.RomId, 1);
    info.yesNo("  Writable", e.Writable);
    info.size("File size", e.Size);
    const UINT64 address = e.Address;
    info.phrases("File location", usprintf("%" PRIX64 "h, ", address) + place);
    info.hex("Address mode", e.AddrMode, 1);
    return info.toString();
}

// Whether the processor starts in the file of an entry, which then ends in a jump
static bool startsBios(const AMD_BIOS_DIRECTORY_ENTRY & e)
{
    return e.Type == AMD_BIOS_BIN && e.ResetImage && !e.Compressed;
}

// Where the BIOS binary of an entry begins in the data around the bank if it lies in front of that, or UINT32_MAX.
// Its address counts from the start of the flash then, and those of all other entries from the start of the bank.
// Other data can be in front of the flash, but a bank begins at a multiple of 16 MB in it
static UINT32 biosInFrontOfBank(const ParserContext & context, const UByteArray & bank,
                                const AMD_BIOS_DIRECTORY_ENTRY & e, const UINT32 fileOffset)
{
    const AmdImageState & state = context.imageState.amd;
    if (!startsBios(e) || e.AddrMode != AMD_ADDR_REL_BIOS || state.aroundBank == NULL)
        return UINT32_MAX;
    const UINT32 flashStart = state.bankStart % AMD_FLASH_WINDOW_SIZE;
    const UINT64 address = e.Address;
    const UINT32 sizeInFront = state.bankStart - flashStart;
    if (address >= sizeInFront || e.Size > sizeInFront - address)
        return UINT32_MAX;
    const UINT32 start = flashStart + (UINT32)address;
    const bool isInBank = fileOffset != UINT32_MAX && endsInStartupJump(bank, fileOffset, e.Size);
    if (isInBank || !endsInStartupJump(*state.aroundBank, start, e.Size))
        return UINT32_MAX;
    return start;
}

// Parses what a BIOS directory entry leads to: a level 2 directory, or a file, which is listed to be added once
// the directories are parsed. Returns whether the entry leads to a directory now in the tree, which names it
static bool parseBiosEntryTarget(ParserContext & context, const UByteArray & amdImage,
                                 const AMD_BIOS_DIRECTORY_ENTRY & e, const UINT32 fileOffset,
                                 const UString & fileName, const UModelIndex & entryIndex, const bool probe)
{
    TreeModel* model = context.model;
    if (e.Type == AMD_BIOS_L2_PTR) {
        // A BIOS L2 directory pointed to by a BIOS directory is not in a slot
        const UINT32 slotBase = context.imageState.amd.slotBase;
        context.imageState.amd.slotBase = 0;
        UModelIndex childIndex;
        const USTATUS result = pspParseDirectory(context, amdImage, fileOffset, Subtypes::BIOSDirectory,
                                                 entryIndex, childIndex, probe);
        context.imageState.amd.slotBase = slotBase;
        if (result == U_SUCCESS)
            return true;
        if (!probe)
            context.msgError(PspMessages::BiosFileFailed,
                             UString("Failed to parse BIOS directory file: ") + fileName, entryIndex);
        return false;
    }

    // Some images give a wrong address for the BIOS binary, and an item there would cut the volume it ends in
    if (startsBios(e) && !endsInStartupJump(amdImage, fileOffset, e.Size)) {
        if (!probe)
            context.msgWarning(PspMessages::BiosBinaryMissing,
                               usprintf("No BIOS binary at offset %Xh, the %Xh bytes there don't end in a jump",
                                        fileOffset, e.Size),
                               entryIndex);
        return false;
    }
    context.imageState.amd.files.push_back(
        { fileOffset, e.Size, model->base(entryIndex), fileName, e.Flags.raw, e.Type, (UINT8)e.SubProgram,
          (UINT8)e.Instance, (UINT8)e.RomId, (UINT8)e.Writable, 1, (UINT8)e.ResetImage, (UINT8)e.CopyImage,
          (UINT8)e.ReadOnly, (UINT8)e.Compressed, e.RegionType, e.Destination });
    return false;
}

static bool isEmptyRange(const UByteArray & amdImage, const UINT32 offset, const UINT32 size)
{
    const ByteReader reader(amdImage);
    const UINT64 fittingSize = std::min<UINT64>(size, reader.size() - offset);
    return isFilledWith(reader, offset, fittingSize, ERASED_BYTE) || isFilledWith(reader, offset, fittingSize, 0);
}

// Whether an entry of the type that leads to the BIOS directory has a file instead, as on Hygon processors. A
// packed one begins with zeros, so only an empty place counts as a missing directory
static bool isFileOfDirectoryType(const UByteArray & amdImage, const AMD_PSP_DIRECTORY_ENTRY & e,
                                  const UINT32 fileOffset)
{
    UINT32 cookie = 0;
    return e.Type == AMD_FW_BIOS_TABLE
        && ByteReader(amdImage).read(fileOffset, cookie)
        && !isAmdDirectoryCookie(cookie)
        && !isEmptyRange(amdImage, fileOffset, e.Size);
}

// Parses what a PSP directory entry at offset leads to: a level 2 directory, a recovery slot, the BIOS directory,
// or a file, which is listed to be added once the directories are parsed. Returns whether the entry leads to a
// directory now in the tree, which names it
static bool parsePspEntryTarget(ParserContext & context, const UByteArray & amdImage, const UINT32 offset,
                                const AMD_PSP_DIRECTORY_ENTRY & e, const UINT32 fileOffset,
                                const UString & fileName, const UModelIndex & entryIndex, const bool probe)
{
    TreeModel* model = context.model;
    const ByteReader reader(amdImage);
    const bool slotEntry = e.Type == AMD_FW_RECOVERYAB_A || e.Type == AMD_FW_RECOVERYAB_B;
    const bool biosEntry = e.Type == AMD_FW_BIOS_TABLE && !isFileOfDirectoryType(amdImage, e, fileOffset);
    const bool directoryEntry = e.Type == AMD_FW_L2_PTR || slotEntry || biosEntry;
    if (!directoryEntry) {
        // A directory can name a copy of the structure where other firmware has been put since
        UINT32 signature = 0;
        const bool structureCopy =
            e.Type == AMD_FW_EMBEDDED_FW_STRUCT && e.Size == AMD_EMBEDDED_FIRMWARE_COPY_SIZE;
        if (structureCopy)
            (void)reader.read(fileOffset, signature);
        if (structureCopy && signature != AMD_EMBEDDED_FIRMWARE_SIGNATURE && signature != AMD_ERASED_DWORD) {
            if (!probe)
                context.msgWarning(
                    PspMessages::EmbeddedFirmwareMissing,
                    usprintf("No embedded firmware structure at offset %Xh, other data is there", fileOffset),
                    entryIndex);
            return false;
        }
        context.imageState.amd.files.push_back({ fileOffset, e.Size, model->base(entryIndex), fileName,
                                                 e.Flags.raw, e.Type, (UINT8)e.SubProgram, (UINT8)e.Instance,
                                                 (UINT8)e.RomId, (UINT8)e.Writable, 0, 0, 0, 0, 0, 0, 0 });
        return false;
    }

    UModelIndex childIndex;
    USTATUS result;
    if (e.Type == AMD_FW_BIOS_TABLE) {
        // The BIOS directory of an A/B recovery slot is located from the PSP directory of the slot
        const UINT32 slotBase = context.imageState.amd.slotBase;
        context.imageState.amd.slotBase = offset;
        result = pspParseDirectory(context, amdImage, fileOffset, Subtypes::BIOSDirectory, entryIndex, childIndex,
                                   probe);
        context.imageState.amd.slotBase = slotBase;
    }
    else {
        // A recovery slot entry leads to a PSP directory or to an ISH table, which has no cookie
        UINT32 cookie = 0;
        (void)reader.read(fileOffset, cookie);
        if (e.Type == AMD_FW_L2_PTR || isAmdDirectoryCookie(cookie))
            result = pspParseDirectory(context, amdImage, fileOffset, Subtypes::PSPDirectory, entryIndex,
                                       childIndex, probe);
        else
            result = pspParseISHDirectory(context, amdImage, fileOffset, entryIndex, childIndex, probe);
    }
    if (result == U_SUCCESS)
        return true;
    if (!probe)
        context.msgError(PspMessages::PspFileFailed, UString("Failed to parse PSP directory file: ") + fileName,
                         entryIndex);
    return false;
}

// Notes where the signature of the BIOS, its key and the BIOS are, which are entries of one directory
static void collectSignedBios(AMD_SIGNED_BIOS & signedBios, const AMD_BIOS_DIRECTORY_ENTRY & e,
                              const ByteReader & reader, const UINT32 fileOffset, const UINT32 imageBase)
{
    const UINT32 base = imageBase + fileOffset;
    if (e.Type == AMD_BIOS_SIG && signedBios.signature == 0)
        signedBios.signature = base;
    if (e.Type == AMD_BIOS_RTM_PUBKEY && signedBios.key == 0)
        signedBios.key = base;
    if (e.Type == AMD_BIOS_BIN && e.ResetImage && signedBios.bios == 0) {
        signedBios.bios = base;
        signedBios.biosCompressed = e.Compressed != 0;
        signedBios.biosSize = e.Size;
        if (signedBios.biosCompressed)
            signedBios.biosSize = compressedBiosSize(reader, fileOffset, e.Size);
    }
}

static const UINT32 NAMING_SIZE = 0x10000; // What is read of a file lies in front of this
static UString nameByContents(const UINT8 type, const UByteArray & file)
{
    if (type == AMD_BIOS_TYPE_99 && isVideoBios(file))
        return UString("Video BIOS");
    if (isPspKey(file))
        return UString("PSP public key");
    return UString(UNKNOWN_FILE_NAME);
}

USTATUS pspParseBIOSEntries(ParserContext & context, const UByteArray & amdImage, const UINT32 offset,
                            const UINT32 headerSize, const UINT32 numEntries, const UModelIndex & parent,
                            const UModelIndex & firstTable, const bool probe)
{
    TreeModel* model = context.model;
    AMD_SIGNED_BIOS signedBios = { };
    // Entries are located in the address mode of their directory
    const ByteReader reader(amdImage);
    AMD_PSPBIOS_COMMON_HEADER dirHeader;
    if (!reader.read(offset, dirHeader))
        return U_BUFFER_TOO_SMALL;
    const UINT8 dirMode = dirHeader.Version ? (UINT8)dirHeader.v1.AddrMode : (UINT8)dirHeader.AddrMode;
    const Subtypes::DirectorySubtypes type = Subtypes::BIOSDirectory;

    for (UINT32 i = 0; i < numEntries; i++) {
        const UINT32 entryOffset = offset + headerSize + i * sizeof(AMD_BIOS_DIRECTORY_ENTRY);
        AMD_BIOS_DIRECTORY_ENTRY e;
        if (!reader.read(entryOffset, e))
            break;

        UString fileName = biosFileName(e.Type);
        const UINT32 fileOffset = pspFileOffset(context, amdImage, offset, context.imageState.amd.slotBase,
                                                dirMode, e.Size, e.AddressMode);
        const UINT32 inFront = probe ? UINT32_MAX : biosInFrontOfBank(context, amdImage, e, fileOffset);
        const UINT32 baseAround = model->base(parent) - offset - context.imageState.amd.bankStart;
        UString place;
        if (inFront != UINT32_MAX) {
            collectSignedBios(signedBios, e, reader, inFront, baseAround);
            place = usprintf("base: %Xh, in front of the bank", baseAround + inFront);
        }
        else if (!probe) {
            if (fileOffset != UINT32_MAX)
                collectSignedBios(signedBios, e, reader, fileOffset, model->base(parent) - offset);
            place = pspLocation(context, parent, fileOffset);
        }
        // A type without a known name is named after its file, when that tells what it is
        if (fileName == UNKNOWN_FILE_NAME && fileOffset != UINT32_MAX)
            fileName = nameByContents(e.Type, amdImage.mid(fileOffset, std::min<UINT32>(e.Size, NAMING_SIZE)));
        // Add BIOS table entry image tree item
        UModelIndex entryIndex;
        if (!probe)
            entryIndex =
                model->addItem(entryOffset - offset, Types::DirectoryTableEntry, type, usprintf("%u - ", i + 1),
                               entryText(e.Type, e.SubProgram, e.Instance), biosEntryInfo(e, place), UByteArray(),
                               amdImage.mid(entryOffset, sizeof(AMD_BIOS_DIRECTORY_ENTRY)), UByteArray(), parent);

        UString nameTail = entryNameTail(fileName, e.SubProgram, e.Instance);
        // A value entry holds a value in its location field, there is no file. An override block without a
        // location is made in the memory at its destination, and the size is the room for it there
        const bool onlyInMemory = e.Type == AMD_BIOS_APOB && e.Address == 0;
        const bool fileThere = e.Size != UINT32_MAX && !onlyInMemory && inFront == UINT32_MAX;
        if (fileThere && fileOffset == UINT32_MAX) {
            if (!probe && !context.imageState.amd.missingStart)
                context.msgError(PspMessages::BiosFileLocationInvalid,
                                 usprintf("Invalid location (%0" PRIX64 "h) or mode (%01Xh) for file: ",
                                          (UINT64)e.Address, (UINT8)e.AddrMode)
                                     + fileName,
                                 entryIndex);
        }
        else if (fileThere
                 && parseBiosEntryTarget(context, amdImage, e, fileOffset, fileName, entryIndex, probe)) {
            nameTail.clear();
        }
        if (!nameTail.isEmpty() && !probe)
            model->setName(entryIndex, model->name(entryIndex) + nameTail);
    }

    if (signedBios.signature != 0 && signedBios.key != 0 && signedBios.bios != 0) {
        if (firstTable.isValid())
            signedBios.tables.push_back(firstTable);
        signedBios.tables.push_back(parent);
        context.imageState.amd.signedBioses.push_back(signedBios);
    }
    return U_SUCCESS;
}

USTATUS pspParsePSPEntries(ParserContext & context, const UByteArray & amdImage, const UINT32 offset,
                           const UINT32 headerSize, const UINT32 numEntries, const UModelIndex & parent,
                           const bool probe)
{
    TreeModel* model = context.model;
    // Entries are located in the address mode of their directory
    const ByteReader reader(amdImage);
    AMD_PSPBIOS_COMMON_HEADER dirHeader;
    if (!reader.read(offset, dirHeader))
        return U_BUFFER_TOO_SMALL;
    const UINT8 dirMode = dirHeader.Version ? (UINT8)dirHeader.v1.AddrMode : (UINT8)dirHeader.AddrMode;
    const Subtypes::DirectorySubtypes type = Subtypes::PSPDirectory;

    for (UINT32 i = 0; i < numEntries; i++) {
        const UINT32 entryOffset = offset + headerSize + i * sizeof(AMD_PSP_DIRECTORY_ENTRY);
        AMD_PSP_DIRECTORY_ENTRY e;
        if (!reader.read(entryOffset, e))
            break;

        const UINT32 fileOffset = pspFileOffset(context, amdImage, offset, offset, dirMode, e.Size, e.AddressMode);
        UString fileName = pspFileName(e.Type);
        // Older directories keep data for waking from S3 under the type of the SEV driver, which is a signed file
        AMD_PSP_FILE_HEADER fileHeader;
        if (e.Type == AMD_SEV_DRIVER
            && reader.read(fileOffset, fileHeader)
            && fileHeader.Signature != AMD_PSP_FILE_HEADER_SIGNATURE)
            fileName = "S3 NV data";
        if (isFileOfDirectoryType(amdImage, e, fileOffset))
            fileName = UNKNOWN_FILE_NAME;
        // Add PSP table entry image tree item
        UModelIndex entryIndex;
        if (!probe)
            entryIndex =
                model->addItem(entryOffset - offset, Types::DirectoryTableEntry, type, usprintf("%u - ", i + 1),
                               entryText(e.Type, e.SubProgram, e.Instance),
                               pspEntryInfo(e, pspLocation(context, parent, fileOffset)), UByteArray(),
                               amdImage.mid(entryOffset, sizeof(AMD_PSP_DIRECTORY_ENTRY)), UByteArray(), parent);

        UString nameTail = entryNameTail(fileName, e.SubProgram, e.Instance);
        // The soft fuse chain and other value entries hold a value in their location field, there is no file
        const bool fileThere = e.Type != AMD_PSP_FUSE_CHAIN && e.Size != UINT32_MAX;
        if (fileThere && fileOffset == UINT32_MAX) {
            if (!probe && !context.imageState.amd.missingStart)
                context.msgError(PspMessages::PspFileLocationInvalid,
                                 usprintf("Invalid location (%0" PRIX64 "h) or mode (%01Xh) for file: ",
                                          (UINT64)e.Address, (UINT8)e.AddrMode)
                                     + fileName,
                                 entryIndex);
        }
        else if (fileThere
                 && parsePspEntryTarget(context, amdImage, offset, e, fileOffset, fileName, entryIndex, probe)) {
            nameTail.clear();
        }
        if (!nameTail.isEmpty() && !probe)
            model->setName(entryIndex, model->name(entryIndex) + nameTail);
    }

    return U_SUCCESS;
}

// Decodes any supported PSP table found at the specified offset
USTATUS pspParseDirectory(ParserContext & context, const UByteArray & amdImage, const UINT32 offset,
                          const Subtypes::DirectorySubtypes expected, const UModelIndex & parent,
                          UModelIndex & index, const bool probe)
{
    TreeModel* model = context.model;
    Subtypes::DirectorySubtypes type;
    Subtypes::DirectoryRegionSubtypes subtype;
    UString typeName;

    if (offset % 16) {
        if (!probe)
            context.msgError(PspMessages::DirectoryOffsetInvalid,
                             usprintf("Invalid offset %Xh of a directory table", offset), parent);
        return U_INVALID_PARAMETER;
    }

    if ((UINT64)offset + sizeof(UINT32) > (UINT64)amdImage.size()) {
        if (!probe)
            context.msgError(PspMessages::DirectoryOutsideImage,
                             usprintf("Directory table at offset %Xh is outside of the image", offset), parent);
        return U_BUFFER_TOO_SMALL;
    }

    if (context.imageState.amd.directoryDepth >= AMD_MAX_NESTING_LEVEL) {
        if (!probe)
            context.msgWarning(
                PspMessages::DirectoryNestedTooDeep,
                usprintf("Directory table at offset %Xh is nested more than %d levels deep, skipped", offset,
                         AMD_MAX_NESTING_LEVEL),
                parent);
        return U_INVALID_PARAMETER;
    }

    const ByteReader reader(amdImage);
    UINT32 cookie = 0;
    (void)reader.read(offset, cookie);
    switch (cookie) {
        case AMD_PSP_DIRECTORY_HEADER_SIGNATURE:
            type = Subtypes::PSPDirectory;
            subtype = Subtypes::PspL1DirectoryRegion;
            typeName = "PSP";
            break;
        case AMD_PSPL2_DIRECTORY_HEADER_SIGNATURE:
            type = Subtypes::PSPDirectory;
            subtype = Subtypes::PspL2DirectoryRegion;
            typeName = "PSP L2";
            break;
        case AMD_BIOS_HEADER_SIGNATURE:
            type = Subtypes::BIOSDirectory;
            subtype = Subtypes::BiosL1DirectoryRegion;
            typeName = "BIOS";
            break;
        case AMD_BHDL2_HEADER_SIGNATURE:
            type = Subtypes::BIOSDirectory;
            subtype = Subtypes::BiosL2DirectoryRegion;
            typeName = "BIOS L2";
            break;
        case AMD_PSP_COMBO_DIRECTORY_HEADER_SIGNATURE:
            type = Subtypes::ComboDirectory;
            subtype = Subtypes::PspL1DirectoryRegion;
            typeName = "PSP Combo";
            break;
        case AMD_PSP_BHD2_DIRECTORY_HEADER_SIGNATURE:
            type = Subtypes::ComboDirectory;
            subtype = Subtypes::BiosL1DirectoryRegion;
            typeName = "BIOS Combo";
            break;
        case 0:
        case AMD_ERASED_DWORD:
            if (!probe)
                context.msgInfo(PspMessages::DirectoryMissing,
                                usprintf("There is no directory table at offset %Xh", offset), parent);
            return U_UNKNOWN_ITEM_TYPE;
        default:
            if (!probe)
                context.msgWarning(
                    PspMessages::CookieUnsupported,
                    usprintf("Directory table header at offset %Xh has unsupported cookie %08Xh", offset, cookie),
                    parent);
            return U_UNKNOWN_ITEM_TYPE;
    }

    switch (expected) {
        case Subtypes::PSPDirectory:
        case Subtypes::BIOSDirectory:
        case Subtypes::ComboDirectory:
            if (expected != type) {
                if (!probe)
                    context.msgError(PspMessages::HeaderUnexpected,
                                     typeName + usprintf(" directory table header is unexpected here"), parent);
                return U_INVALID_IMAGE;
            }
            break;
        default: // some other type - process any directory
            break;
    }

    // The fixed part of the header has to be in the image before its fields tell how large all of it is
    UINT32 fixedHeaderSize = sizeof(AMD_PSPBIOS_COMMON_HEADER);
    if (type == Subtypes::ComboDirectory)
        fixedHeaderSize = sizeof(AMD_PSP_COMBO_DIRECTORY_HEADER);
    if (!reader.fits(offset, fixedHeaderSize)) {
        if (!probe)
            context.msgError(
                PspMessages::FixedHeaderOutsideImage,
                typeName + usprintf(" directory table header at offset %Xh is not within the image", offset),
                parent);
        return U_BUFFER_TOO_SMALL;
    }

    USTATUS result;
    UINT32 spiEraseBlockSize = 0;
    UINT32 headerSize = 0;
    UINT32 tableSize = 0;
    UINT32 regionSize = 0;
    UINT32 numEntries = 0;
    UINT64 tableSize64 = 0;
    bool additionalInfoValid = true;
    bool additionalInfoKnown = true;
    switch (type) {
        case Subtypes::PSPDirectory:
        case Subtypes::BIOSDirectory: {
            AMD_PSPBIOS_COMMON_HEADER hdr = { };
            (void)reader.read(offset, hdr);
            const UINT32 blockSizeShift = hdr.Version ? (UINT32)hdr.v1.SpiBlockSize : (UINT32)hdr.SpiBlockSize;
            spiEraseBlockSize = 4096 << blockSizeShift;
            additionalInfoValid = spiEraseBlockSize < (UINT32)amdImage.size() / 2;
            // The oldest directories have bit 31 set too, but their other fields aren't those of version 1: read
            // as such, they give regions far larger than the directory. Only those have an address mode of 0
            additionalInfoKnown = hdr.Version == 0 || hdr.v1.AddrMode != 0;
            // A version 1 header is 16 bytes too: tables whose bits 23:20 hold 2, 3 or 15 have their entries and
            // checksummed data right after those 16 bytes, so those bits don't give the header size
            headerSize = sizeof(AMD_PSPBIOS_COMMON_HEADER);
            numEntries = hdr.NumEntries;
            UINT64 entrySize = sizeof(AMD_BIOS_DIRECTORY_ENTRY);
            if (type == Subtypes::PSPDirectory)
                entrySize = sizeof(AMD_PSP_DIRECTORY_ENTRY);
            tableSize64 = headerSize + (UINT64)numEntries * entrySize;
            const UINT32 dirSize = hdr.Version ? (UINT32)hdr.v1.DirSize : (UINT32)hdr.DirSize;
            if (additionalInfoValid && additionalInfoKnown)
                regionSize = dirSize << AMD_DIRECTORY_SIZE_SHIFT;
            break;
        }
        default: {
            AMD_PSP_COMBO_DIRECTORY_HEADER hdr = { };
            (void)reader.read(offset, hdr);
            headerSize = sizeof(AMD_PSP_COMBO_DIRECTORY_HEADER);
            numEntries = hdr.NumEntries;
            tableSize64 = headerSize + (UINT64)numEntries * sizeof(AMD_PSP_COMBO_ENTRY);
            regionSize = 0; // Combo table does not have a region
            break;
        }
    }

    // Full header is part of image? Sizes come from the image, so they are checked in 64 bits.
    if ((UINT64)offset + headerSize > (UINT64)amdImage.size()) {
        if (!probe)
            context.msgError(
                PspMessages::HeaderOutsideImage,
                typeName + usprintf(" directory table header at offset %Xh is not within the image", offset),
                parent);
        return U_BUFFER_TOO_SMALL;
    }

    if (numEntries > AMD_MAX_DIRECTORY_ENTRIES) {
        if (!probe)
            context.msgError(
                PspMessages::TooManyEntries,
                typeName
                    + usprintf(" directory table at offset %Xh has too many entries (%u)", offset, numEntries),
                parent);
        return U_INVALID_IMAGE;
    }

    // Full table is part of image?
    if ((UINT64)offset + tableSize64 > (UINT64)amdImage.size()) {
        if (!probe)
            context.msgError(PspMessages::TableOutsideImage,
                             typeName + usprintf(" directory table at offset %Xh is not within the image", offset),
                             parent);
        return U_BUFFER_TOO_SMALL;
    }
    tableSize = (UINT32)tableSize64;

    // Validate table checksum ASAP
    AMD_COMMON_HEADER commonHeader = { };
    (void)reader.read(offset, commonHeader);
    const UINT32 checksum = commonHeader.Checksum;
    const UINT32 checksumOffset =
        offsetof(AMD_COMMON_HEADER, Checksum) + sizeof(AMD_COMMON_HEADER::Checksum); // Start after checksum field
    const UINT32 calcChecksum = fletcher32(amdImage.mid(offset + checksumOffset, tableSize - checksumOffset));
    if (calcChecksum != checksum) {
        if (!probe)
            context.msgError(PspMessages::TableChecksumInvalid,
                             typeName + usprintf(" directory table at offset %Xh checksum is invalid", offset),
                             parent);
        // The directory is shown all the same, as somebody may want to fix the checksum
    }

    // Validate table region size
    if (regionSize < tableSize)
        regionSize = tableSize;
    if ((UINT64)offset + regionSize > (UINT64)amdImage.size()) {
        if (!probe)
            context.msgError(
                PspMessages::RegionOutsideImage,
                typeName + usprintf(" directory region at offset %Xh is not fully within the image", offset),
                parent);
        // What the image has of the region is shown, as in a dump that was cut short
        regionSize = (UINT32)amdImage.size() - offset;
    }

    // A region size from the image can cover the start of a volume after the table, the region ends there
    for (size_t i = 0; i < context.imageState.amd.volumeRanges.size() && !probe; i++) {
        const UINT32 volumeStart = context.imageState.amd.volumeRanges[i].first;
        if (volumeStart > offset && volumeStart - offset >= tableSize && volumeStart - offset < regionSize) {
            context.msgError(PspMessages::RegionOverlapsVolume,
                             typeName
                                 + usprintf(" directory region at offset %Xh "
                                            "overlaps the volume at offset %Xh, truncated",
                                            offset, volumeStart),
                             parent);
            regionSize = volumeStart - offset;
        }
    }

    UModelIndex tableIndex;
    UModelIndex regionIndex = parent;

    if (!probe) {
        // Add directory region if exists
        bool regionAdded = false;
        if (regionSize > tableSize) {
            const UString dirName = typeName + UString(" directory region");
            const AmdItem item = {
                Types::DirectoryRegion, (UINT8)subtype, dirName, UString(), UString(), 0, regionSize
            };
            result = insertByRange(context, offset, item, parent, index);
            // The region of a directory can overlap another one, the table is added without it then
            regionAdded = result == U_SUCCESS || result == U_DIR_ALREADY_EXIST;
            if (regionAdded)
                regionIndex = index;
        }

        // Add directory table
        const UString dirName = typeName + UString(" directory table");
        if (model->type(parent) == Types::DirectoryTableEntry)
            model->setName(parent, model->name(parent) + dirName);
        ItemInfo info;
        info.number("Entry count", numEntries);
        info.checksum("Checksum", checksum, calcChecksum, 8);
        AMD_PSPBIOS_COMMON_HEADER hdr;
        const bool additionalInfo = type != Subtypes::ComboDirectory && reader.read(offset, hdr);
        if (additionalInfo && !additionalInfoKnown) {
            info.text("Additional info", usprintf("%08Xh, of unknown meaning", hdr.AdditionalInfo.raw));
        }
        else if (additionalInfo && !additionalInfoValid) {
            info.text("Additional info", usprintf("%08Xh, invalid or not present", hdr.AdditionalInfo.raw));
        }
        else if (additionalInfo) {
            const UINT8 addressMode = hdr.Version ? (UINT8)hdr.v1.AddrMode : (UINT8)hdr.AddrMode;
            info.hex("Additional info", hdr.AdditionalInfo.raw, 8);
            info.number("  Info version", hdr.Version);
            info.size("  SPI erase block size", spiEraseBlockSize);
            info.hex("  Address mode", addressMode, 1);
        }
        const AmdItem item = { Types::DirectoryTable, (UINT8)type, dirName, UString(), info.toString(), headerSize,
                               tableSize - headerSize };
        result = insertByRange(context, offset, item, regionIndex, tableIndex);
        if (result != U_SUCCESS && result != U_DIR_ALREADY_EXIST)
            return result;
        if (result == U_DIR_ALREADY_EXIST)
            return U_SUCCESS;
        if (!regionAdded)
            index = tableIndex;
    }

    // A parse stops at a table already in the tree, a probe adds nothing to it and parses each table once
    if (probe && !context.imageState.amd.probedDirectories.insert(offset).second)
        return U_SUCCESS;
    if (probe)
        context.imageState.amd.probedRanges.push_back(std::make_pair(offset, (UINT64)offset + regionSize));
    // The entries of one table can be the headers of those behind it, so a few tables can lead to very many
    if (probe && numEntries > context.pspProbeBudget)
        return U_SUCCESS;
    if (probe)
        context.pspProbeBudget -= numEntries;
    else if (!context.hasRoomForItems(numEntries, tableIndex))
        return U_SUCCESS;

    // The entry that leads to a level 2 directory is in the table of the level 1 directory
    UModelIndex firstTable;
    if (model->type(parent) == Types::DirectoryTableEntry && model->subtype(parent) == Subtypes::BIOSDirectory)
        firstTable = model->parent(parent);

    context.imageState.amd.directoryDepth++;
    switch (type) {
        case Subtypes::PSPDirectory:
            result = pspParsePSPEntries(context, amdImage, offset, headerSize, numEntries, tableIndex, probe);
            break;
        case Subtypes::BIOSDirectory:
            result = pspParseBIOSEntries(context, amdImage, offset, headerSize, numEntries, tableIndex, firstTable,
                                         probe);
            break;
        case Subtypes::ComboDirectory:
            result = pspParseComboEntries(context, amdImage, offset, headerSize, numEntries, tableIndex, probe);
            break;
        default:
            if (!probe)
                context.msgWarning(PspMessages::DirectoryUnknown, UString("Unknown directory table"), parent);
            result = U_UNKNOWN_ITEM_TYPE;
            break;
    }
    context.imageState.amd.directoryDepth--;

    return result;
}

// Reads the entries of a directory that has the data for itself. Its files have to follow each other in the data
static bool readOwnEntries(const UByteArray & data, const UINT32 count,
                           std::vector<AMD_PSP_DIRECTORY_ENTRY> & entries)
{
    const ByteReader reader(data);
    UINT64 end = sizeof(AMD_PSPBIOS_COMMON_HEADER) + (UINT64)count * sizeof(AMD_PSP_DIRECTORY_ENTRY);
    for (UINT32 i = 0; i < count; i++) {
        AMD_PSP_DIRECTORY_ENTRY entry = { };
        const UINT64 offset = sizeof(AMD_PSPBIOS_COMMON_HEADER) + (UINT64)i * sizeof(entry);
        if (!reader.read(offset, entry))
            return false;
        const UINT64 address = entry.Address;
        if (address < end || address > (UINT64)data.size() || !reader.fits(address, entry.Size))
            return false;
        end = address + entry.Size;
        entries.push_back(entry);
    }
    return true;
}

USTATUS pspParseOwnDirectory(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const UByteArray data = model->body(index);
    AMD_PSPBIOS_COMMON_HEADER header;
    std::vector<AMD_PSP_DIRECTORY_ENTRY> entries;
    if (!ByteReader(data).read(0, header)
        || header.Cookie != AMD_PSP_DIRECTORY_HEADER_SIGNATURE
        || !pspDirectoryChecksumValid(data, 0)
        || !readOwnEntries(data, header.NumEntries, entries))
        return U_INVALID_PARAMETER;

    const UINT32 start = model->headerSize(index);
    const UINT32 headerSize = sizeof(header);
    const UINT32 entrySize = sizeof(AMD_PSP_DIRECTORY_ENTRY);
    const UINT32 tableSize = headerSize + (UINT32)entries.size() * entrySize;
    ItemInfo info;
    info.number("Entry count", entries.size());
    info.checksum("Checksum", header.Checksum, header.Checksum, 8);
    info.hex("Additional info", header.AdditionalInfo.raw, 8);
    const UModelIndex table = model->addItem(
        start, Types::DirectoryTable, Subtypes::PSPDirectory, UString("PSP directory table"), UString(),
        info.lines(), data.left(headerSize), data.mid(headerSize, tableSize - headerSize), UByteArray(), index);
    UINT32 end = tableSize;
    for (UINT32 i = 0; i < (UINT32)entries.size(); i++) {
        const AMD_PSP_DIRECTORY_ENTRY & entry = entries[i];
        const UINT32 offset = (UINT32)entry.Address;
        const UINT32 size = entry.Size;
        const UString text = entryText(entry.Type, entry.SubProgram, entry.Instance);
        const UString name = pspFileName(entry.Type);
        const UINT32 entryOffset = headerSize + i * entrySize;
        model->addItem(entryOffset, Types::DirectoryTableEntry, Subtypes::PSPDirectory,
                       usprintf("%u - ", i + 1) + entryNameTail(name, entry.SubProgram, entry.Instance), text,
                       pspEntryInfo(entry, UString("from the start of the directory")), UByteArray(),
                       data.mid(entryOffset, entrySize), UByteArray(), table);
        if (offset > end)
            addPadding(model, start + end, data.mid(end, offset - end), index);
        if (size > 0)
            model->addItem(start + offset, Types::PspFile, Subtypes::PSPDirectory, name, text, UString(),
                           UByteArray(), data.mid(offset, size), UByteArray(), index);
        end = offset + size;
    }
    if (end < (UINT32)data.size())
        addPadding(model, start + end, data.mid(end), index);
    return U_SUCCESS;
}

// HP keeps a copy of the region holding the directories of the structure, which no pointer of the structure
// names, and its ROM layout table names both regions with the same size. A directory of the structure is looked
// for at the same place in the other region, and parsed when it is there with its cookie and a valid checksum
void pspParseHpCopies(ParserContext & context, const UByteArray & amdImage,
                      const std::vector<std::pair<UINT32, UINT32>> & regions,
                      const std::vector<std::pair<UINT32, UString>> & fetDirectories, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const ByteReader reader(amdImage);
    for (size_t a = 0; a < regions.size(); a++) {
        for (size_t b = 0; b < regions.size(); b++) {
            if (regions[b].second != regions[a].second || regions[b].first == regions[a].first)
                continue;
            for (size_t d = 0; d < fetDirectories.size(); d++) {
                const UINT32 directory = fetDirectories[d].first;
                if (directory < regions[a].first || directory - regions[a].first >= regions[a].second)
                    continue;
                const UINT64 copy = (UINT64)regions[b].first + (directory - regions[a].first);
                UINT32 cookie = 0;
                UINT32 copyCookie = 0;
                if (!reader.read(directory, cookie)
                    || !reader.read(copy, copyCookie)
                    || copyCookie != cookie
                    || !pspDirectoryChecksumValid(amdImage, (UINT32)copy))
                    continue;
                // Both regions can hold copies of each other, the one parsed already stays
                const UModelIndex found = model->findByBase(model->base(index) + (UINT32)copy, index);
                if (found.isValid()
                    && model->base(found) == model->base(index) + (UINT32)copy
                    && (model->type(found) == Types::DirectoryTable
                        || model->type(found) == Types::DirectoryRegion))
                    continue;
                UModelIndex copyIndex;
                if (pspParseDirectory(context, amdImage, (UINT32)copy, Subtypes::AnyDirectory, index, copyIndex)
                    != U_SUCCESS)
                    continue;
                context.msgWarning(
                    PspMessages::HpDirectoryCopy,
                    UString("Copy of the ")
                        + fetDirectories[d].second
                        + usprintf(" directory table at offset %Xh at offset %Xh, in a region HP's ROM layout "
                                   "names as large as the one at %Xh",
                                   directory, (UINT32)copy, regions[a].first),
                    copyIndex);
                model->setText(copyIndex, UString("Copy of FET ") + fetDirectories[d].second);
            }
        }
    }
}

// Parses the directories no other table of a ROM names, such as backup copies only the BIOS knows. They start at
// multiples of 4 KB, and their checksum has to be valid. What looks like one in a volume is data of a file
void pspParseUnnamedDirectories(ParserContext & context, const UByteArray & amdImage, const UModelIndex & index,
                                const bool probe)
{
    TreeModel* model = context.model;
    const ByteReader reader(amdImage);
    UINT32 cookie = 0;
    for (UINT64 offset = 0; reader.read(offset, cookie); offset += AMD_DIRECTORY_ALIGNMENT) {
        const UINT32 directory = (UINT32)offset;
        if (!isAmdDirectoryCookie(cookie)
            || inAmdVolume(context, directory, sizeof(AMD_PSPBIOS_COMMON_HEADER))
            || !pspDirectoryChecksumValid(amdImage, directory))
            continue;
        UModelIndex directoryIndex;
        if (probe) {
            (void)pspParseDirectory(context, amdImage, directory, Subtypes::AnyDirectory, index, directoryIndex,
                                    probe);
            continue;
        }
        const UINT32 base = model->base(index) + directory;
        const UModelIndex found = model->findByBase(base, index);
        if (found.isValid()
            && model->base(found) == base
            && (model->type(found) == Types::DirectoryTable || model->type(found) == Types::DirectoryRegion))
            continue;
        if (pspParseDirectory(context, amdImage, directory, Subtypes::AnyDirectory, index, directoryIndex)
                == U_SUCCESS
            && !context.imageState.amd.missingStart)
            context.msgInfo(PspMessages::DirectoryNotListed,
                            model->name(directoryIndex)
                                + usprintf(" at offset %Xh, which no other table names", directory),
                            directoryIndex);
    }
}
