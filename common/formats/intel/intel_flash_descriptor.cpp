/* intel_flash_descriptor.cpp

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

#include "intel_flash_descriptor.h"

#include <cstddef>
#include <vector>

#include "../../bytereader.h"
#include "../../crypto/sha2.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../utility.h"
#include "intel_ifwi.h"
#include "../uefi/uefi_file.h"
#include "intel_me_manifest.h"

// Calculate offset of region using its base
UINT32 calculateRegionOffset(const UINT16 base)
{
    return base * 0x1000;
}

//Calculate size of region using its base and limit
UINT32 calculateRegionSize(const UINT16 base, const UINT16 limit)
{
    if (limit)
        return (limit + 1 - base) * 0x1000;
    return 0;
}

// The vendor of a flash chip by the first byte of its JEDEC ID, or NULL. 7Fh isn't listed: it only says that the
// byte of the vendor follows
static const char* jedecVendor(const UINT8 vendorId)
{
    static const struct {
        UINT8 id;
        const char* name;
    } vendors[] = {
        { 0x01, "Spansion" },      { 0x0B, "XTX" },        { 0x1C, "EON" },     { 0x1F, "Atmel" },
        { 0x20, "Micron or XMC" }, { 0x37, "AMIC" },       { 0x85, "Puya" },    { 0x89, "Intel" },
        { 0x8C, "ESMT" },          { 0x9D, "ISSI" },       { 0xA1, "Fudan" },   { 0xBF, "Microchip" },
        { 0xC2, "Macronix" },      { 0xC8, "GigaDevice" }, { 0xEF, "Winbond" }, { 0xF8, "Fidelix" },
    };
    for (size_t i = 0; i < sizeof(vendors) / sizeof(vendors[0]); i++) {
        if (vendors[i].id == vendorId)
            return vendors[i].name;
    }
    return NULL;
}

// Return human-readable chip name for given JEDEC ID
// The names of flash chips by their JEDEC ID: the vendor's byte, then the two of the device
struct JedecChip {
    UINT32 id;
    const char* name;
};

// clang-format off
static const JedecChip jedecChips[] = {
    // Winbond
    { 0xEF3010, "Winbond W25X05" },
    { 0xEF3011, "Winbond W25X10" },
    { 0xEF3012, "Winbond W25X20" },
    { 0xEF3013, "Winbond W25X40" },
    { 0xEF3014, "Winbond W25X80" },
    { 0xEF3015, "Winbond W25X16" },
    { 0xEF3016, "Winbond W25X32" },
    { 0xEF3017, "Winbond W25X64" },
    { 0xEF4012, "Winbond W25Q20" },
    { 0xEF4013, "Winbond W25Q40" },
    { 0xEF4014, "Winbond W25Q80" },
    { 0xEF4015, "Winbond W25Q16" },
    { 0xEF4016, "Winbond W25Q32" },
    { 0xEF4017, "Winbond W25Q64" },
    { 0xEF4018, "Winbond W25Q128" },
    { 0xEF4019, "Winbond W25Q256" },
    { 0xEF4020, "Winbond W25Q512" },
    { 0xEF6011, "Winbond W25Q10" },
    { 0xEF6012, "Winbond W25Q20" },
    { 0xEF6013, "Winbond W25Q40" },
    { 0xEF6014, "Winbond W25Q80" },
    { 0xEF6015, "Winbond W25Q16" },
    { 0xEF6016, "Winbond W25Q32" },
    { 0xEF6017, "Winbond W25Q64" },
    { 0xEF6018, "Winbond W25Q128" },
    { 0xEF6019, "Winbond W25Q256" },
    { 0xEF7019, "Winbond W25Q256JV-M" },
    { 0xEF7118, "Winbond W25M256" },
    { 0xEF7119, "Winbond W25M512" },

    // Macronix
    { 0xC22013, "Macronix MX25L40" },
    { 0xC22014, "Macronix MX25L80" },
    { 0xC22015, "Macronix MX25L16" },
    { 0xC22016, "Macronix MX25L32" },
    { 0xC22017, "Macronix MX25L64" },
    { 0xC22018, "Macronix MX25L128" },
    { 0xC22019, "Macronix MX25L256" },
    { 0xC2201A, "Macronix MX66L512" },
    { 0xC22415, "Macronix MX25L16" },
    { 0xC22515, "Macronix MX25L16" },
    { 0xC22534, "Macronix MX25U80" },
    { 0xC22535, "Macronix MX25U16" },
    { 0xC22536, "Macronix MX25U32" },
    { 0xC22537, "Macronix MX25U64" },
    { 0xC22538, "Macronix MX25U128" },
    { 0xC22539, "Macronix MX25U256" },
    { 0xC2253A, "Macronix MX25U512" },
    { 0xC22617, "Macronix MX25L64" },
    { 0xC22618, "Macronix MX25L128" },
    { 0xC25E16, "Macronix MX25L32" },
    { 0xC27518, "Macronix MX77L12850F" },
    { 0xC27519, "Macronix MX77L25650F" },
    { 0xC2751A, "Macronix MX77L51250F" },
    { 0xC27539, "Macronix MX77U25650F" },
    { 0xC29517, "Macronix MX25L64" },

    // Micron
    { 0x202014, "Micron M25P80" },
    { 0x202015, "Micron M25P16" },
    { 0x202016, "Micron M25P32" },
    { 0x202017, "Micron M25P64" },
    { 0x202018, "Micron M25P128" },
    { 0x204011, "Micron M45PE10" },
    { 0x204012, "Micron M45PE20" },
    { 0x204013, "Micron M45PE40" },
    { 0x204014, "Micron M45PE80" },
    { 0x204015, "Micron M45PE16" },
    { 0x207114, "Micron M25PX80" },
    { 0x207115, "Micron M25PX16" },
    { 0x207116, "Micron M25PX32" },
    { 0x207117, "Micron M25PX64" },
    { 0x208011, "Micron M25PE10" },
    { 0x208012, "Micron M25PE20" },
    { 0x208013, "Micron M25PE40" },
    { 0x208014, "Micron M25PE80" },
    { 0x208015, "Micron M25PE16" },
    { 0x20BA15, "Micron N25Q016" },
    { 0x20BA16, "Micron N25Q032" },
    { 0x20BA17, "Micron N25Q064" },
    { 0x20BA18, "Micron N25Q128" },
    { 0x20BA19, "Micron N25Q256" },
    { 0x20BA20, "Micron N25Q512" },
    { 0x20BA21, "Micron N25Q00A" },
    { 0x20BB15, "Micron N25Q016" },
    { 0x20BB16, "Micron N25Q032" },
    { 0x20BB17, "Micron N25Q064" },
    { 0x20BB18, "Micron MT25Q128" },
    { 0x20BB19, "Micron MT25Q256" },
    { 0x20BB20, "Micron MT25Q512" },

    // XMC
    { 0x203817, "XMC XM25QU64A" },
    { 0x204017, "XMC XM25QH64C" },
    { 0x204018, "XMC XM25QH128C" },
    { 0x204019, "XMC XM25QH256C" },
    { 0x204318, "XMC XM25RH128C" },
    { 0x204319, "XMC XM25RH256C" },
    { 0x204320, "XMC XM25RH512C" },
    { 0x206019, "XMC XM25QH256B" },
    { 0x207016, "XMC XM25QH32A" },
    { 0x207017, "XMC XM25QH64A" },
    { 0x207018, "XMC XM25QH128A" },

    // Intel
    { 0x898911, "Intel 25F160S33B8" },
    { 0x898912, "Intel 25F320S33B8" },
    { 0x898913, "Intel 25F640S33B8" },
    { 0x898915, "Intel 25F160S33T8" },
    { 0x898916, "Intel 25F320S33T8" },
    { 0x898917, "Intel 25F640S33T8" },

    // Atmel / Adesto
    { 0x1F3217, "Atmel AT25SF641" },
    { 0x1F4216, "Atmel AT25SL321" },
    { 0x1F4218, "Atmel AT25SL128A" },
    { 0x1F4317, "Atmel AT25SL641" },
    { 0x1F4500, "Atmel AT26DF081" },
    { 0x1F4501, "Atmel AT26DF081A" },
    { 0x1F4502, "Atmel AT25DF081" },
    { 0x1F4600, "Atmel AT26DF161" },
    { 0x1F4601, "Atmel AT26DF161A" },
    { 0x1F4602, "Atmel AT25DF161" },
    { 0x1F4700, "Atmel AT25DF321" },
    { 0x1F4701, "Atmel AT25DF321A" },
    { 0x1F4800, "Atmel AT25DF641" },
    { 0x1F7018, "Atmel AT25QF128" },
    { 0x1F8600, "Atmel AT25DQ161" },
    { 0x1F8800, "Atmel AT25DQ641" },

    // Microchip
    { 0xBF2541, "Microchip SST25VF016B" },
    { 0xBF254A, "Microchip SST25VF032B" },
    { 0xBF258D, "Microchip SST25VF040B" },
    { 0xBF258E, "Microchip SST25VF080B" },
    { 0xBF254B, "Microchip SST25VF064C" },

    // EON / ESMT
    { 0x1C3013, "EON EN25Q40" },
    { 0x1C3014, "EON EN25Q80" },
    { 0x1C3015, "EON EN25Q16" },
    { 0x1C3016, "EON EN25Q32" },
    { 0x1C3017, "EON EN25Q64" },
    { 0x1C3018, "EON EN25Q128" },
    { 0x1C3114, "EON EN25F80" },
    { 0x1C3115, "EON EN25F16" },
    { 0x1C3116, "EON EN25F32" },
    { 0x1C3117, "EON EN25F64" },
    { 0x1C3811, "EON EN25S10" },
    { 0x1C3812, "EON EN25S20" },
    { 0x1C3813, "EON EN25S40" },
    { 0x1C3814, "EON EN25S80" },
    { 0x1C3815, "EON EN25S16" },
    { 0x1C3816, "EON EN25S32" },
    { 0x1C3817, "EON EN25S64" },
    { 0x1C7014, "EON EN25QH80" },
    { 0x1C7015, "EON EN25QH16" },
    { 0x1C7016, "EON EN25QH32" },
    { 0x1C7017, "EON EN25QH64" },
    { 0x1C7018, "EON EN25QH128" },
    { 0x1C7019, "EON EN25QH256" },
    { 0x8C2117, "ESMT F25L64PA" },

    // GigaDevice
    { 0xC84014, "GigaDevice GD25x80" },
    { 0xC84015, "GigaDevice GD25x16" },
    { 0xC84016, "GigaDevice GD25x32" },
    { 0xC84017, "GigaDevice GD25x64" },
    { 0xC84018, "GigaDevice GD25x128" },
    { 0xC84019, "GigaDevice GD25x256" },
    { 0xC8401A, "GigaDevice GD25x512" },
    { 0xC8471A, "GigaDevice GD25B512ME" },
    { 0xC86015, "GigaDevice GD25LQ16V" },
    { 0xC86017, "GigaDevice GD25Lx64" },
    { 0xC86018, "GigaDevice GD25Lx128" },
    { 0xC86019, "GigaDevice GD25LQ256C" },

    // Fidelix
    { 0xF83215, "Fidelix FM25Q16" },
    { 0xF83216, "Fidelix FM25Q32" },
    { 0xF83217, "Fidelix FM25Q64" },
    { 0xF83218, "Fidelix FM25Q128" },

    // Spansion
    { 0x014015, "Spansion S25FL116K" },
    { 0x014016, "Spansion S25FL132K" },
    { 0x014017, "Spansion S25FL164K" },

    // AMIC Technology
    { 0x373015, "AMIC A25L016" },
    { 0x373016, "AMIC A25L032" },
    { 0x374015, "AMIC A25LQ16" },
    { 0x374016, "AMIC A25LQ32A" },
    { 0x374017, "AMIC A25LQ64" },

    // PMC
    { 0x7F9D13, "PMC Pm25LV080B" },
    { 0x7F9D14, "PMC Pm25LV016B" },
    { 0x7F9D44, "PMC Pm25LQ080C" },
    { 0x7F9D45, "PMC Pm25LQ016C" },
    { 0x7F9D46, "PMC Pm25LQ032C" },
    { 0x7F9D7B, "PMC Pm25LV512A" },
    { 0x7F9D7C, "PMC Pm25LV010A" },
    { 0x7F9D7D, "PMC Pm25LV020" },
    { 0x7F9D7E, "PMC Pm25LV040" },

    // ISSI
    { 0x9D6014, "ISSI Ix25LP080" },
    { 0x9D6015, "ISSI Ix25LP016" },
    { 0x9D6016, "ISSI Ix25LP032" },
    { 0x9D6017, "ISSI Ix25LP064" },
    { 0x9D6018, "ISSI Ix25LP128" },
    { 0x9D6019, "ISSI Ix25LP256" },
    { 0x9D7014, "ISSI Ix25WP080" },
    { 0x9D7015, "ISSI Ix25WP016" },
    { 0x9D7016, "ISSI Ix25WP032" },
    { 0x9D7017, "ISSI Ix25WP064" },
    { 0x9D7018, "ISSI Ix25WP128" },
    { 0x9D7019, "ISSI Ix25WP256" },

    // XTX
    { 0x0B4019, "XTX XT25F256B" },

    // Fudan
    { 0xA12818, "Fudan FM25W128" },

    // Puya
    { 0x852318, "Puya PY25F128HA" },
};
// clang-format on

UString jedecIdToUString(UINT8 vendorId, UINT8 deviceId0, UINT8 deviceId1)
{
    const UINT32 jedecId = (UINT32)deviceId1 + ((UINT32)deviceId0 << 8) + ((UINT32)vendorId << 16);
    for (size_t i = 0; i < sizeof(jedecChips) / sizeof(jedecChips[0]); i++) {
        if (jedecChips[i].id == jedecId)
            return UString(jedecChips[i].name);
    }

    const char* vendor = jedecVendor(vendorId);
    return vendor ? usprintf("Unknown %s chip", vendor) : UString("Unknown");
}

// A flash master's read and write access bits, or "erased" for a master left erased, whose bits would read as
// access to every region. Legacy masters keep the bits in bytes 2 and 3, later ones in bits 8 to 31
static UString masterAccess(const UINT32 master, const UINT8 descriptorVersion)
{
    if (master == FLASH_DESCRIPTOR_MAP_ERASED)
        return UString("erased");
    if (descriptorVersion == 1) {
        const UINT8 read = (UINT8)(master >> FLASH_DESCRIPTOR_MASTER_V1_READ_SHIFT);
        return usprintf("%02Xh %02Xh", read, master >> FLASH_DESCRIPTOR_MASTER_V1_WRITE_SHIFT);
    }
    const UINT32 read = (master >> FLASH_DESCRIPTOR_MASTER_V2_READ_SHIFT) & FLASH_DESCRIPTOR_MASTER_V2_ACCESS_MASK;
    return usprintf("%03Xh %03Xh", read, master >> FLASH_DESCRIPTOR_MASTER_V2_WRITE_SHIFT);
}

// Where a strap layout, told by the count of its straps, keeps the size of the blocks a top swap exchanges: the
// offset of the strap from the first one, the lowest bit and the mask of the value, and the highest valid value.
// The size is 64 KB shifted left by the value
struct TopSwapStrap {
    UINT8 count;
    UINT16 offset;
    UINT8 shift;
    UINT8 mask;
    UINT8 maxValue;
    UINT16 family; // Two layouts of 90 straps differ in bits 9:8 of the second strap, zero for any other count
};

// clang-format off
static const TopSwapStrap topSwapStraps[] = {
    {  11, 0x008,  0, 3, 2, 0 },     {  14, 0x008,  0, 3, 2, 0 },     {  16, 0x000, 29, 3, 2, 0 },
    {  18, 0x000, 29, 3, 2, 0 },     {  19, 0x008,  4, 7, 7, 0 },     {  21, 0x000, 29, 7, 4, 0 },
    {  23, 0x008,  4, 7, 7, 0 },     {  42, 0x040,  4, 7, 7, 0 },     {  66, 0x0F0,  4, 7, 7, 0 },
    {  69, 0x038,  4, 7, 7, 0 },     {  70, 0x04C,  4, 7, 7, 0 },     {  74, 0x040,  4, 7, 7, 0 },
    {  80, 0x060,  4, 7, 7, 0 },     {  88, 0x148,  4, 7, 7, 0 },     {  90, 0x148,  4, 7, 7, 0x100 },
    {  90, 0x038,  4, 7, 7, 0x200 }, { 101, 0x044,  4, 7, 7, 0 },     { 115, 0x068,  4, 7, 7, 0 },
    { 120, 0x178,  4, 7, 7, 0 },     { 126, 0x13C,  4, 7, 7, 0 },     { 130, 0x0F8,  4, 7, 7, 0 },
    { 139, 0x214,  4, 7, 7, 0 },     { 154, 0x1D0,  4, 7, 7, 0 },     { 179, 0x150,  4, 7, 7, 0 },
};
// Descriptors with 179 chipset straps keep the size for the processor in a strap of its own
static const TopSwapStrap processorTopSwapStrap = { 179, 0x070, 4, 7, 7, 0 };
// clang-format on

static UString topSwapSizeToUString(const UINT32 size)
{
    return size < 0x100000 ? usprintf("%u KB", size / 0x400) : usprintf("%u MB", size / 0x100000);
}

// The block size a strap states, 0 for a reserved value
static UINT32 topSwapSize(const TopSwapStrap & layout, const UINT32 strap)
{
    const UINT32 value = (strap >> layout.shift) & layout.mask;
    return value > layout.maxValue ? 0 : TOP_SWAP_MIN_SIZE << value;
}

// A top swap block size line, with the strap that states it below
static void addTopSwapLine(ItemInfo & info, const char* lineName, const TopSwapStrap & layout,
                           const char* strapName, const UINT32 strap)
{
    const UINT32 size = topSwapSize(layout, strap);
    UString value = usprintf("reserved value %u", (strap >> layout.shift) & layout.mask);
    if (size)
        value = topSwapSizeToUString(size);
    info.text(lineName, value);
    const UString strapLabel = usprintf("  %s strap %Xh", strapName, layout.offset);
    info.hex(strapLabel.toLocal8Bit(), strap, 8);
}

// Reads the strap of a layout from the straps at strapsOffset, which all lie in the 4 KB of the descriptor
static bool readTopSwapStrap(const ByteReader & reader, const UINT32 strapsOffset, const TopSwapStrap & layout,
                             UINT32 & strap)
{
    const UINT32 offset = strapsOffset + layout.offset;
    return offset + sizeof(strap) <= FLASH_DESCRIPTOR_SIZE && reader.read(offset, strap);
}

// The top swap block size lines of a descriptor, each with its strap below, none when the layout of its straps
// isn't known. The size is the one the processor starts by after a swap, or 0 when the straps state none
static UINT32 addTopSwapInfo(ItemInfo & info, const ByteReader & reader,
                             const FLASH_DESCRIPTOR_MAP & descriptorMap)
{
    UINT32 size = 0;
    UINT32 strap = 0;
    const UINT32 processorStraps = (UINT32)descriptorMap.ProcStrapsBase * 0x10;
    const bool processorStrapListed = descriptorMap.NumberOfPchStraps == processorTopSwapStrap.count
        && processorTopSwapStrap.offset < descriptorMap.NumberOfProcStraps * sizeof(UINT32);
    if (processorStrapListed && readTopSwapStrap(reader, processorStraps, processorTopSwapStrap, strap)) {
        size = topSwapSize(processorTopSwapStrap, strap);
        addTopSwapLine(info, "Top swap block size", processorTopSwapStrap, "Processor", strap);
    }

    const UINT32 pchStraps = (UINT32)descriptorMap.PchStrapsBase * 0x10;
    UINT32 secondStrap = 0;
    (void)reader.read(pchStraps + sizeof(UINT32), secondStrap);
    for (size_t i = 0; i < sizeof(topSwapStraps) / sizeof(topSwapStraps[0]); i++) {
        const TopSwapStrap & layout = topSwapStraps[i];
        const UINT32 family = secondStrap & FLASH_DESCRIPTOR_STRAP_FAMILY_MASK;
        if (layout.count != descriptorMap.NumberOfPchStraps || (layout.family != 0 && layout.family != family))
            continue;
        if (!readTopSwapStrap(reader, pchStraps, layout, strap))
            continue;
        if (layout.count == processorTopSwapStrap.count) {
            addTopSwapLine(info, "Chipset top swap block size", layout, "PCH", strap);
            continue;
        }
        size = topSwapSize(layout, strap);
        addTopSwapLine(info, "Top swap block size", layout, "PCH", strap);
    }
    return size;
}

// Whether a byte begins one of the jumps a processor can start with
static bool isJumpOpcode(const UINT8 opcode)
{
    return opcode == X86_JMP_NEAR_OPCODE || opcode == X86_JMP_FAR_OPCODE || opcode == X86_JMP_SHORT_OPCODE;
}

// The distance from the end of the BIOS region to a copy of its reset vector, when a swap of blocks of the given
// size leads to an erased reset vector instead. 0 when the size is right, or when there is no copy to tell by
static UINT32 misplacedTopSwapCopy(const UByteArray & bios, const UINT32 size)
{
    const UINT32 vectorSize = 16;
    const UINT32 biosSize = (UINT32)bios.size();
    if (size == 0 || biosSize < 2 * (UINT64)size)
        return 0;

    // The processor starts with a jump, alone or after two bytes of other instructions
    const UByteArray vector = bios.right(vectorSize);
    if (!isJumpOpcode((UINT8)vector[0]) && !isJumpOpcode((UINT8)vector[2]))
        return 0;

    if (bios.mid(biosSize - size - vectorSize, vectorSize) != UByteArray(vectorSize, '\xFF'))
        return 0;
    for (UINT32 other = TOP_SWAP_MIN_SIZE; other <= TOP_SWAP_MAX_SIZE && 2 * (UINT64)other <= biosSize;
         other *= 2) {
        if (bios.mid(biosSize - other - vectorSize, vectorSize) == vector)
            return other;
    }
    return 0;
}

USTATUS readIntelDescriptor(ParserContext & context, const UByteArray & image, IntelDescriptor & descriptor)
{
    // Check for buffer size to be greater or equal to descriptor region size
    if (image.size() < FLASH_DESCRIPTOR_SIZE) {
        context.msgError(IntelImageMessages::TooSmall,
                         usprintf("Input file is smaller than minimum descriptor size of %Xh (%u) bytes",
                                  FLASH_DESCRIPTOR_SIZE, FLASH_DESCRIPTOR_SIZE));
        return U_ITEM_NOT_FOUND;
    }
    const ByteReader reader(image);
    if (!reader.read(0, descriptor.header))
        return U_ITEM_NOT_FOUND;

    // Check descriptor signature. ICH8 to ICH10 put it at the start, with the map right after it and no reserved
    // vector; every other base in the descriptor counts from the start of the flash either way
    descriptor.mapOffset = sizeof(FLASH_DESCRIPTOR_HEADER);
    if (descriptor.header.Signature != FLASH_DESCRIPTOR_SIGNATURE) {
        UINT32 ichSignature = 0;
        if (!reader.read(0, ichSignature) || ichSignature != FLASH_DESCRIPTOR_SIGNATURE)
            return U_ITEM_NOT_FOUND;
        descriptor.mapOffset = sizeof(UINT32);
    }

    // The image holds 4 KB, and every part read here lies in them
    FLASH_DESCRIPTOR_MAP & map = descriptor.map;
    if (!reader.read(descriptor.mapOffset, map)
        || !reader.read(descriptor.mapOffset + FLASH_DESCRIPTOR_FLMAP2_OFFSET, descriptor.flmap2)
        || !reader.read(FLASH_DESCRIPTOR_UPPER_MAP_BASE, descriptor.upperMap)
        || !reader.read(FLASH_DESCRIPTOR_UPPER_MAP_BASE, descriptor.upperMapDword))
        return U_INVALID_FLASH_DESCRIPTOR;

    // Check sanity of base values
    if (map.MasterBase > FLASH_DESCRIPTOR_MAX_BASE
        || map.MasterBase == map.RegionBase
        || map.MasterBase == map.ComponentBase) {
        context.msgError(IntelImageMessages::MasterBaseInvalid,
                         usprintf("Invalid descriptor master base %02Xh", (UINT32)map.MasterBase));
        return U_INVALID_FLASH_DESCRIPTOR;
    }
    if (map.RegionBase > FLASH_DESCRIPTOR_MAX_BASE || map.RegionBase == map.ComponentBase) {
        context.msgError(IntelImageMessages::RegionBaseInvalid,
                         usprintf("Invalid descriptor region base %02Xh", (UINT32)map.RegionBase));
        return U_INVALID_FLASH_DESCRIPTOR;
    }
    if (map.ComponentBase > FLASH_DESCRIPTOR_MAX_BASE) {
        context.msgError(IntelImageMessages::ComponentBaseInvalid,
                         usprintf("Invalid descriptor component base %02Xh", (UINT32)map.ComponentBase));
        return U_INVALID_FLASH_DESCRIPTOR;
    }

    // The bases of descriptor sections count 16-byte units
    descriptor.regionSectionOffset = (UINT32)map.RegionBase * 0x10;
    if (!reader.read(descriptor.regionSectionOffset, descriptor.regionSection)
        || !reader.read((UINT32)map.ComponentBase * 0x10, descriptor.componentSection))
        return U_INVALID_FLASH_DESCRIPTOR;

    // Legacy descriptors hardcode a read clock of zero, and put masters 20h after the regions, room for 8 entries.
    // Alder Lake and later zero the read clock too, but their masters leave room for 16 region entries
    const bool roomForRegions =
        map.MasterBase > map.RegionBase && (UINT32)(map.MasterBase - map.RegionBase) * 0x10 >= 16 * sizeof(UINT32);
    descriptor.version = 1;
    if (descriptor.componentSection.FlashParameters.ReadClockFrequency != 0 || roomForRegions)
        descriptor.version = 2;
    return U_SUCCESS;
}

UINT32 intelDescriptorRegionSize(const IntelDescriptor & descriptor, const UINT32 firstRegionOffset)
{
    // Region 0 is the descriptor region: 16 KB from Meteor Lake on, with the descriptor, its backup copy and spare
    // space, and 64 KB on some server boards. Older descriptors leave the entry zero for 4 KB
    const UINT32 entrySize = calculateRegionSize(0, descriptor.regionSection.DescriptorLimit);
    const bool entryFits = descriptor.regionSection.DescriptorBase == 0
        && entrySize > FLASH_DESCRIPTOR_SIZE
        && entrySize <= firstRegionOffset;
    if (entryFits)
        return entrySize;
    return FLASH_DESCRIPTOR_SIZE;
}

bool isResilientDescriptor(const IntelDescriptor & descriptor, const UINT32 regionSize)
{
    return descriptor.version == 2 && regionSize == FLASH_DESCRIPTOR_RESILIENT_REGION_SIZE;
}

void addIntelDescriptorCounts(ItemInfo & info, const IntelDescriptor & descriptor, const UByteArray & meRegion,
                              const UINT32 localOffset)
{
    // Counts are zero-based in storage. Skylake and later reserve the region count and keep it zero
    const FLASH_DESCRIPTOR_MAP & map = descriptor.map;
    info.number("Flash chips", map.NumberOfFlashChips + 1);
    if (descriptor.version == 1)
        info.number("Regions", map.NumberOfRegions + 1);
    info.number("Masters", map.NumberOfMasters + 1);
    info.number("PCH straps", map.NumberOfPchStraps);

    // Tiger Lake and later keep the CPU straps after the MIP table, with their offset from it and their count in
    // FLMAP2. Nothing in the descriptor marks that form: an IFWI 1.7 ME region and the bits it reserves tell it
    // from the older strap base and count, which Meteor Lake S and some servers keep
    const UINT32 flmap2 = descriptor.flmap2;
    const UINT32 cpuStraps = (UINT8)(flmap2 >> FLASH_DESCRIPTOR_CPU_STRAPS_COUNT_SHIFT);
    const UINT8 mipTableBase = descriptor.upperMap.MipTableBase;
    const bool cpuStrapsCounted = cpuStraps != 0 && (flmap2 & FLASH_DESCRIPTOR_CPU_STRAPS_RESERVED) == 0;
    const bool mipTableSet = mipTableBase != 0 && mipTableBase != FLASH_DESCRIPTOR_BASE_ERASED;
    if (descriptor.version == 2 && cpuStrapsCounted && mipTableSet && isIfwi17MeRegion(meRegion)) {
        const UINT32 cpuStrapsOffset =
            ((UINT32)mipTableBase << 4) + (flmap2 & FLASH_DESCRIPTOR_CPU_STRAPS_OFFSET_MASK);
        info.text("CPU straps", usprintf("%u at %Xh", cpuStraps, cpuStrapsOffset + localOffset));
        return;
    }
    // Descriptors without processor straps, such as some server ones, leave FLMAP2 erased, and its count would
    // read as 255 straps
    if (flmap2 == FLASH_DESCRIPTOR_MAP_ERASED) {
        info.text("PROC straps", UString("none"));
        return;
    }
    info.number("PROC straps", map.NumberOfProcStraps);
}

// The version a descriptor of version 2 keeps, from Coffee Lake on. Some later descriptors leave the field zero,
// which is no version either
static bool readDescriptorVersion(const ByteReader & reader, const IntelDescriptor & descriptor,
                                  FLASH_DESCRIPTOR_VERSION & version)
{
    const UINT32 field = descriptor.map.DescriptorVersion;
    if (descriptor.version != 2 || field == FLASH_DESCRIPTOR_VERSION_INVALID || field == 0)
        return false;
    return reader.read(descriptor.mapOffset + offsetof(FLASH_DESCRIPTOR_MAP, DescriptorVersion), version);
}

// The 16 bytes in front of the signature, which are the EC region pointer from Skylake on. ICH8 to ICH10 have
// no such bytes
static void addDescriptorHeader(ItemInfo & info, const IntelDescriptor & descriptor)
{
    if (descriptor.mapOffset != sizeof(FLASH_DESCRIPTOR_HEADER)) {
        info.text("Layout", UString("ICH8 to ICH10, signature at 0h"));
        return;
    }
    const UINT8* vector = descriptor.header.ReservedVector;
    const UINT32 rowSize = sizeof(descriptor.header.ReservedVector) / 2;
    std::vector<UString> rows;
    for (UINT32 row = 0; row < 2; row++) {
        UString text = usprintf("%02X", vector[row * rowSize]);
        for (UINT32 i = 1; i < rowSize; i++)
            text += usprintf(" %02X", vector[row * rowSize + i]);
        rows.push_back(text);
    }
    const char* heading = "EC region pointer";
    if (descriptor.version == 1)
        heading = "Reserved vector";
    info.rows(heading, rows);
}

// The top swap block size, and a warning when a swap would lead to an erased block of the BIOS region. ICH8 to
// ICH10 have no strap for the size
static void addTopSwap(ParserContext & context, ItemInfo & info, const ByteReader & reader,
                       const IntelDescriptor & descriptor, const std::vector<IntelRegion> & regions,
                       const UModelIndex & imageIndex)
{
    if (descriptor.mapOffset != sizeof(FLASH_DESCRIPTOR_HEADER)) {
        info.text("Top swap block size", UString("64 KB, fixed by the chipset"));
        return;
    }
    const UINT32 topSwapBlockSize = addTopSwapInfo(info, reader, descriptor.map);
    for (size_t i = 0; i < regions.size(); i++) {
        if (regions[i].type != Subtypes::BiosRegion)
            continue;
        const UINT32 copy = misplacedTopSwapCopy(regions[i].data, topSwapBlockSize);
        if (copy)
            context.msgWarning(IntelImageMessages::TopSwapBlockEmpty,
                               UString("The top swap block size of ")
                                   + topSwapSizeToUString(topSwapBlockSize)
                                   + UString(" leads to an empty block, the copy of the startup code is ")
                                   + topSwapSizeToUString(copy)
                                   + UString(" below the end of the BIOS region"),
                               imageIndex);
    }
}

static void addSameBytes(ItemInfo & info, const char* other, const UINT32 offset, const bool identical)
{
    const UString label = UString(other) + usprintf(" at %Xh", offset);
    UString value("differs");
    if (identical)
        value = UString("identical");
    info.text(label.toLocal8Bit(), value);
}

// The 16 KB descriptor region keeps a backup copy of the descriptor after it, for the platform to recover from. A
// copy that differs is worth a message: an edit made to one of them only
static void addBackupCopy(ParserContext & context, ItemInfo & info, const UByteArray & image,
                          const UINT32 regionSize, const UINT32 localOffset, const UModelIndex & imageIndex)
{
    const ByteReader reader(image);
    FLASH_DESCRIPTOR_HEADER backupHeader;
    const bool hasBackup = regionSize >= 2 * FLASH_DESCRIPTOR_SIZE
        && reader.read(FLASH_DESCRIPTOR_SIZE, backupHeader)
        && backupHeader.Signature == FLASH_DESCRIPTOR_SIGNATURE;
    if (!hasBackup)
        return;
    const bool identical =
        image.mid(FLASH_DESCRIPTOR_SIZE, FLASH_DESCRIPTOR_SIZE) == image.left(FLASH_DESCRIPTOR_SIZE);
    addSameBytes(info, "Backup copy", FLASH_DESCRIPTOR_SIZE + localOffset, identical);
    if (!identical)
        context.msgError(IntelImageMessages::BackupCopyDiffers,
                         usprintf("Descriptor backup copy at %Xh differs from the descriptor",
                                  FLASH_DESCRIPTOR_SIZE + localOffset),
                         imageIndex);
}

// The 16 KB layout hashes the descriptor with SHA-256, over its dwords byte-swapped and with the hash field set to
// FFh, and stores the hash byte-reversed
UByteArray calculateDescriptorHash(const UByteArray & image)
{
    if (image.size() < FLASH_DESCRIPTOR_SIZE)
        return UByteArray();
    // The index of a byte with this mask flipped is that of its mirror in the same dword
    const UINT32 byteInDword = sizeof(UINT32) - 1;
    UByteArray hashed(FLASH_DESCRIPTOR_SIZE, '\xFF');
    for (UINT32 i = 0; i < FLASH_DESCRIPTOR_SIZE; i++) {
        if (i < FLASH_DESCRIPTOR_HASH_OFFSET || i >= FLASH_DESCRIPTOR_HASH_OFFSET + FLASH_DESCRIPTOR_HASH_SIZE)
            hashed[i ^ byteInDword] = image[i];
    }
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(hashed.constData(), hashed.size(), hash);
    UByteArray expectedHash(FLASH_DESCRIPTOR_HASH_SIZE, '\x00');
    for (UINT32 i = 0; i < FLASH_DESCRIPTOR_HASH_SIZE; i++)
        expectedHash[i] = (char)hash[FLASH_DESCRIPTOR_HASH_SIZE - 1 - i];
    return expectedHash;
}

bool isDescriptorHashSet(const UByteArray & storedHash)
{
    return storedHash != UByteArray(FLASH_DESCRIPTOR_HASH_SIZE, '\x00');
}

// A signed manifest at 800h lets the platform verify the descriptor, when the image enables that
static bool hasDescriptorManifest(const UByteArray & image)
{
    CPD_MANIFEST_HEADER fdvManifest = { };
    return ByteReader(image).read(FLASH_DESCRIPTOR_FDV_MANIFEST_OFFSET, fdvManifest)
        && fdvManifest.HeaderId == ME_MANIFEST_HEADER_ID;
}

static void addDescriptorHash(ParserContext & context, ItemInfo & info, const UByteArray & image,
                              const UINT32 localOffset, const UModelIndex & imageIndex)
{
    const UByteArray storedHash = image.mid(FLASH_DESCRIPTOR_HASH_OFFSET, FLASH_DESCRIPTOR_HASH_SIZE);
    if (!isDescriptorHashSet(storedHash)) {
        info.text("Descriptor hash", UString("not set"));
        return;
    }
    const UByteArray expectedHash = calculateDescriptorHash(image);
    if (storedHash == expectedHash) {
        info.result("Descriptor hash", true);
        info.text("  Stored hash", UString(storedHash.toHex().constData()));
        return;
    }
    info.hash("Descriptor hash", byteString(storedHash), byteString(expectedHash));
    context.msgError(IntelImageMessages::HashInvalid,
                     usprintf("Descriptor hash at %Xh doesn't match the descriptor",
                              FLASH_DESCRIPTOR_HASH_OFFSET + localOffset),
                     imageIndex);
}

// A row of the BIOS access table: whether the BIOS master may read and write a region, by the region's bit
static UString accessRow(const char* region, const UINT32 read, const UINT32 write, const UINT32 bit)
{
    UString readCell("No  ");
    if (read & bit)
        readCell = UString("Yes ");
    UString writeCell("No  ");
    if (write & bit)
        writeCell = UString("Yes ");
    return usprintf("%-4s  ", region) + readCell + UString("  ") + writeCell;
}

// The regions the BIOS master may read and write, by the bits of its read and write fields. Version 2 adds the EC
// region, and the 16 KB layout region 10, the ESE region or the OSSE region of Lunar Lake and later
static void addBiosAccessTable(ItemInfo & info, const UINT32 biosMaster, const UINT32 read, const UINT32 write,
                               const UINT8 version, const bool resilient, const bool osse)
{
    if (biosMaster == FLASH_DESCRIPTOR_MAP_ERASED) {
        info.text("BIOS access table", UString("none, the BIOS master is erased"));
        return;
    }
    std::vector<UString> rows;
    rows.push_back(UString("      Read  Write"));
    rows.push_back(accessRow("Desc", read, write, FLASH_DESCRIPTOR_REGION_ACCESS_DESC));
    rows.push_back(UString("BIOS  Yes   Yes"));
    rows.push_back(accessRow("ME", read, write, FLASH_DESCRIPTOR_REGION_ACCESS_ME));
    rows.push_back(accessRow("GbE", read, write, FLASH_DESCRIPTOR_REGION_ACCESS_GBE));
    rows.push_back(accessRow("PDR", read, write, FLASH_DESCRIPTOR_REGION_ACCESS_PDR));
    if (version == 2)
        rows.push_back(accessRow("EC", read, write, FLASH_DESCRIPTOR_REGION_ACCESS_EC));
    const char* region10 = "ESE";
    if (osse)
        region10 = "OSSE";
    if (resilient)
        rows.push_back(accessRow(region10, read, write, FLASH_DESCRIPTOR_REGION_ACCESS_ESE));
    info.rows("BIOS access table", rows);
}

// The access of legacy masters: BIOS, ME and GbE
static bool addMastersV1(ItemInfo & info, const ByteReader & reader, const IntelDescriptor & descriptor)
{
    const UINT32 masterSectionOffset = (UINT32)descriptor.map.MasterBase * 0x10;
    FLASH_DESCRIPTOR_MASTER_SECTION masterSection;
    std::vector<UINT32> masters;
    if (!reader.read(masterSectionOffset, masterSection)
        || !reader.readArray(masterSectionOffset, FLASH_DESCRIPTOR_MASTERS_V1, masters))
        return false;
    std::vector<UString> rows;
    rows.push_back(
        UString("BIOS: ") + masterAccess(masters[0], 1) + UString(" ME: ") + masterAccess(masters[1], 1));
    rows.push_back(UString("GbE:  ") + masterAccess(masters[2], 1));
    info.rows("Region access settings", rows);
    addBiosAccessTable(info, masters[0], masterSection.BiosRead, masterSection.BiosWrite, 1, false, false);
    return true;
}

// The access of masters from Skylake on: BIOS, ME, GbE, a reserved one and EC, and the 16 KB layout adds masters 6
// and 7. Lunar Lake and later put an OSSE master before the ESE one. Only their OSSE region tells them from Meteor
// Lake and Arrow Lake, so one without that region shows the Meteor Lake masters
static bool addMastersV2(ItemInfo & info, const ByteReader & reader, const IntelDescriptor & descriptor,
                         const bool resilient, const bool osse)
{
    const UINT32 masterSectionOffset = (UINT32)descriptor.map.MasterBase * 0x10;
    FLASH_DESCRIPTOR_MASTER_SECTION_V2 masterSection;
    std::vector<UINT32> masters;
    UINT32 count = FLASH_DESCRIPTOR_MASTERS_V2;
    if (resilient)
        count = FLASH_DESCRIPTOR_MASTER_7_INDEX + 1;
    if (!reader.read(masterSectionOffset, masterSection) || !reader.readArray(masterSectionOffset, count, masters))
        return false;
    std::vector<UString> rows;
    rows.push_back(UString("BIOS: ") + masterAccess(masters[0], 2));
    rows.push_back(UString("ME:   ") + masterAccess(masters[1], 2));
    rows.push_back(UString("GbE:  ") + masterAccess(masters[2], 2));
    rows.push_back(UString("EC:   ") + masterAccess(masters[FLASH_DESCRIPTOR_MASTER_EC_INDEX], 2));
    if (resilient && osse) {
        rows.push_back(UString("OSSE: ") + masterAccess(masters[FLASH_DESCRIPTOR_MASTER_6_INDEX], 2));
        rows.push_back(UString("ESE:  ") + masterAccess(masters[FLASH_DESCRIPTOR_MASTER_7_INDEX], 2));
    }
    else if (resilient) {
        rows.push_back(UString("ESE:  ") + masterAccess(masters[FLASH_DESCRIPTOR_MASTER_6_INDEX], 2));
    }
    info.rows("Region access settings", rows);
    addBiosAccessTable(info, masters[0], masterSection.BiosRead, masterSection.BiosWrite, 2, resilient, osse);
    return true;
}

// The flash chips the VSCC table lists. The table is part of the descriptor: one that runs past it would list
// bytes of the next region. Descriptors without a table, such as some server ones, leave the upper map erased
static void addVsccTable(ParserContext & context, ItemInfo & info, const ByteReader & reader,
                         const IntelDescriptor & descriptor, const UModelIndex & imageIndex)
{
    const UINT32 tableOffset = (UINT32)descriptor.upperMap.VsccTableBase << 4;
    const UINT32 tableBytes = (UINT32)descriptor.upperMap.VsccTableSize * sizeof(UINT32);
    const bool tableSet = descriptor.upperMapDword != FLASH_DESCRIPTOR_MAP_ERASED;
    const bool tableFits = tableOffset + tableBytes <= FLASH_DESCRIPTOR_SIZE;
    if (tableSet && !tableFits)
        context.msgError(
            IntelImageMessages::VsccTableTooBig,
            usprintf("VSCC table at %Xh, %Xh bytes, runs past the descriptor", tableOffset, tableBytes),
            imageIndex);
    UINT32 entries = 0;
    if (tableSet && tableFits)
        entries = tableBytes / sizeof(VSCC_TABLE_ENTRY);

    std::vector<UString> chips;
    for (UINT32 i = 0; i < entries; i++) {
        VSCC_TABLE_ENTRY entry;
        if (!reader.read(tableOffset + i * sizeof(VSCC_TABLE_ENTRY), entry))
            break;
        // ICH9 tables leave their unused slots zero
        if (entry.VendorId == 0 && entry.DeviceId0 == 0 && entry.DeviceId1 == 0)
            continue;
        const UString name = jedecIdToUString(entry.VendorId, entry.DeviceId0, entry.DeviceId1);
        chips.push_back(
            usprintf("%02X%02X%02X (", entry.VendorId, entry.DeviceId0, entry.DeviceId1) + name + UString(")"));
        if (name.startsWith("Unknown"))
            context.msgWarning(IntelImageMessages::FlashChipUnknown,
                               usprintf("SPI flash with unknown JEDEC ID %02X%02X%02X found in VSCC table",
                                        entry.VendorId, entry.DeviceId0, entry.DeviceId1),
                               imageIndex);
    }
    // Meteor Lake and later descriptors, and a few older ones, give the VSCC table no entries. Saying so keeps the
    // heading from reading as a list that failed to show
    if (chips.empty()) {
        info.text("Flash chips in VSCC table", UString("none"));
        return;
    }
    info.rows("Flash chips in VSCC table", chips);
}

USTATUS addIntelDescriptorInfo(ParserContext & context, const UByteArray & image,
                               const IntelDescriptor & descriptor, const std::vector<IntelRegion> & regions,
                               const UINT32 regionSize, const UINT32 localOffset, const UModelIndex & imageIndex,
                               ItemInfo & info)
{
    const ByteReader reader(image);
    const bool resilient = isResilientDescriptor(descriptor, regionSize);
    FLASH_DESCRIPTOR_VERSION version;
    const bool hasVersion = readDescriptorVersion(reader, descriptor, version);
    const bool knownVersion = hasVersion
        && version.Major == FLASH_DESCRIPTOR_VERSION_MAJOR
        && version.Minor == FLASH_DESCRIPTOR_VERSION_MINOR;
    if (knownVersion)
        info.text("Flash descriptor version", usprintf("%d.%d", (UINT32)version.Major, (UINT32)version.Minor));
    else if (hasVersion)
        info.text("Flash descriptor version",
                  usprintf("%d.%d, unknown", (UINT32)version.Major, (UINT32)version.Minor));
    addDescriptorHeader(info, descriptor);

    // The offsets of the regions, not of the paddings between them
    bool osse = false;
    for (size_t i = 0; i < regions.size(); i++) {
        const UINT8 type = regions[i].type;
        if (type == Subtypes::OsseRegion)
            osse = true;
        if (type == Subtypes::ZeroPadding || type == Subtypes::OnePadding || type == Subtypes::DataPadding)
            continue;
        const UString label = itemSubtypeToUString(Types::Region, type) + UString(" region offset");
        info.hex(label.toLocal8Bit(), regions[i].offset + localOffset);
    }

    addTopSwap(context, info, reader, descriptor, regions, imageIndex);
    addBackupCopy(context, info, image, regionSize, localOffset, imageIndex);
    if (resilient) {
        addDescriptorHash(context, info, image, localOffset, imageIndex);
        UINT32 recoveryPolicy = 0;
        if (!reader.read(FLASH_DESCRIPTOR_RECOVERY_POLICY_OFFSET, recoveryPolicy))
            return U_INVALID_FLASH_DESCRIPTOR;
        info.hex("Recovery policy", recoveryPolicy, 8);
        UString manifest("none");
        if (hasDescriptorManifest(image))
            manifest = UString("present");
        info.text("FDV manifest", manifest);
    }

    if (descriptor.version == 1 && !addMastersV1(info, reader, descriptor))
        return U_INVALID_FLASH_DESCRIPTOR;
    if (descriptor.version == 2 && !addMastersV2(info, reader, descriptor, resilient, osse))
        return U_INVALID_FLASH_DESCRIPTOR;
    if (hasVersion && !knownVersion)
        context.msgWarning(
            IntelImageMessages::VersionUnknown,
            usprintf("Unknown flash descriptor version %d.%d", (UINT32)version.Major, (UINT32)version.Minor));
    addVsccTable(context, info, reader, descriptor, imageIndex);
    return U_SUCCESS;
}

UByteArray descriptorInSlot(const UByteArray & region, const UINT32 slot)
{
    const UByteArray data = region.mid(slot * FLASH_DESCRIPTOR_SIZE, FLASH_DESCRIPTOR_SIZE);
    // Whoever knows the layout has read the first one already
    if (slot == 0)
        return data;
    FLASH_DESCRIPTOR_HEADER header;
    if (!ByteReader(data).read(0, header) || header.Signature != FLASH_DESCRIPTOR_SIGNATURE)
        return UByteArray();
    return data;
}

// Says of the first descriptor whether each copy is the same, and of a copy whether the first one is
static void addComparison(ItemInfo & info, const UByteArray & region, const UINT32 slot, const UINT32 localOffset)
{
    const UByteArray first = descriptorInSlot(region, 0);
    if (slot > 0) {
        const UByteArray copy = descriptorInSlot(region, slot);
        if (!copy.isEmpty())
            addSameBytes(info, "Descriptor", localOffset, copy == first);
        return;
    }
    for (UINT32 i = 1; i < FlashDescriptorSlots; i++) {
        const UByteArray copy = descriptorInSlot(region, i);
        if (!copy.isEmpty())
            addSameBytes(info, "Backup copy", localOffset + i * FLASH_DESCRIPTOR_SIZE, copy == first);
    }
}

// Each descriptor stores a hash of its own bytes, so a copy can be whole when the first one isn't. That of the
// first one is in the info of the region, which has its records too
static void addDescriptorProtection(ParserContext & context, const UByteArray & region, const UINT32 slot,
                                    const UModelIndex & part, const UModelIndex & regionIndex)
{
    const UByteArray descriptor = descriptorInSlot(region, slot);
    const UByteArray storedHash = descriptor.mid(FLASH_DESCRIPTOR_HASH_OFFSET, FLASH_DESCRIPTOR_HASH_SIZE);
    if (descriptor.isEmpty() || !isDescriptorHashSet(storedHash))
        return;
    const ItemProtection protection = { IntegrityMechanisms::DescriptorHash,
                                        TCG_HASH_ALGORITHM_ID_SHA256,
                                        integrityResultOf(storedHash == calculateDescriptorHash(descriptor)),
                                        { 0, FLASH_DESCRIPTOR_SIZE },
                                        { FLASH_DESCRIPTOR_HASH_OFFSET, FLASH_DESCRIPTOR_HASH_SIZE } };
    const UModelIndex holder = slot == 0 ? regionIndex : part;
    context.addOwnProtection(holder, protection);
    // The manifest can cover the hash as well, and nobody but its vendor can sign it anew. A copy follows the
    // changes only as long as it is one
    if (!hasDescriptorManifest(descriptor) && descriptor == descriptorInSlot(region, 0))
        context.addStoredHash(part, context.integrityGroups, TCG_HASH_ALGORITHM_ID_SHA256,
                              FLASH_DESCRIPTOR_HASH_OFFSET, StoredHashForms::FlashDescriptor);
}

void addResilientDescriptorParts(ParserContext & context, const UByteArray & region, const UINT32 localOffset,
                                 const std::vector<ItemInfo> & details, const UModelIndex & regionIndex)
{
    static const char* const names[] = { "Descriptor", "Backup 1", "Backup 2" };
    for (UINT32 slot = 0; slot < FlashDescriptorSlots; slot++) {
        const UINT32 offset = slot * FLASH_DESCRIPTOR_SIZE;
        ItemInfo info;
        addComparison(info, region, slot, localOffset);
        info.add(details[slot]);
        UINT8 subtype = Subtypes::BackupFlashDescriptor;
        if (slot == 0)
            subtype = Subtypes::MainFlashDescriptor;
        const UModelIndex part = context.model->addItem(
            offset, Types::FlashDescriptor, subtype, UString(names[slot]), UString(), info.lines(), UByteArray(),
            region.mid(offset, FLASH_DESCRIPTOR_SIZE), UByteArray(), regionIndex);
        addDescriptorProtection(context, region, slot, part, regionIndex);
    }
    const UINT32 spareOffset = FlashDescriptorSlots * FLASH_DESCRIPTOR_SIZE;
    (void)context.model->addItem(spareOffset, Types::FlashDescriptor, Subtypes::SpareFlashDescriptor,
                                 UString("Spare"), UString(), UString(), UByteArray(),
                                 region.mid(spareOffset, FLASH_DESCRIPTOR_SIZE), UByteArray(), regionIndex);
}
