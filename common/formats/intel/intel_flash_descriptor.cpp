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

#include "../../bytereader.h"
#include "../../utility.h"

// Calculate address of data structure addressed by descriptor address format
// 8 bit base or limit
const UINT8* calculateAddress8(const UINT8* baseAddress, const UINT8 baseOrLimit)
{
    return baseAddress + baseOrLimit * 0x10;
}

// 16 bit base or limit
const UINT8* calculateAddress16(const UINT8* baseAddress, const UINT16 baseOrLimit)
{
    return baseAddress + baseOrLimit * 0x1000;
}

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

// The maker of a flash chip by the first byte of its JEDEC ID, or NULL. 7Fh isn't listed: it only says that the
// byte of the maker follows
static const char* jedecMaker(const UINT8 vendorId)
{
    switch (vendorId) {
            // clang-format off
        case 0x01: return "Spansion";
        case 0x0B: return "XTX";
        case 0x1C: return "EON";
        case 0x1F: return "Atmel";
        case 0x20: return "Micron or XMC";
        case 0x37: return "AMIC";
        case 0x85: return "Puya";
        case 0x89: return "Intel";
        case 0x8C: return "ESMT";
        case 0x9D: return "ISSI";
        case 0xA1: return "Fudan";
        case 0xBF: return "Microchip";
        case 0xC2: return "Macronix";
        case 0xC8: return "GigaDevice";
        case 0xEF: return "Winbond";
        case 0xF8: return "Fidelix";
            // clang-format on
    }
    return NULL;
}

// Return human-readable chip name for given JEDEC ID
UString jedecIdToUString(UINT8 vendorId, UINT8 deviceId0, UINT8 deviceId1)
{
    UINT32 jedecId = (UINT32)deviceId1 + ((UINT32)deviceId0 << 8) + ((UINT32)vendorId << 16);
    switch (jedecId) {
        // Winbond
        case 0xEF3010: return UString("Winbond W25X05");
        case 0xEF3011: return UString("Winbond W25X10");
        case 0xEF3012: return UString("Winbond W25X20");
        case 0xEF3013: return UString("Winbond W25X40");
        case 0xEF3014: return UString("Winbond W25X80");
        case 0xEF3015: return UString("Winbond W25X16");
        case 0xEF3016: return UString("Winbond W25X32");
        case 0xEF3017: return UString("Winbond W25X64");
        case 0xEF4012: return UString("Winbond W25Q20");
        case 0xEF4013: return UString("Winbond W25Q40");
        case 0xEF4014: return UString("Winbond W25Q80");
        case 0xEF4015: return UString("Winbond W25Q16");
        case 0xEF4016: return UString("Winbond W25Q32");
        case 0xEF4017: return UString("Winbond W25Q64");
        case 0xEF4018: return UString("Winbond W25Q128");
        case 0xEF4019: return UString("Winbond W25Q256");
        case 0xEF4020: return UString("Winbond W25Q512");
        case 0xEF6011: return UString("Winbond W25Q10");
        case 0xEF6012: return UString("Winbond W25Q20");
        case 0xEF6013: return UString("Winbond W25Q40");
        case 0xEF6014: return UString("Winbond W25Q80");
        case 0xEF6015: return UString("Winbond W25Q16");
        case 0xEF6016: return UString("Winbond W25Q32");
        case 0xEF6017: return UString("Winbond W25Q64");
        case 0xEF6018: return UString("Winbond W25Q128");
        case 0xEF6019: return UString("Winbond W25Q256");
        case 0xEF7019: return UString("Winbond W25Q256JV-M");
        case 0xEF7118: return UString("Winbond W25M256");
        case 0xEF7119: return UString("Winbond W25M512");

        // Macronix
        case 0xC22013: return UString("Macronix MX25L40");
        case 0xC22014: return UString("Macronix MX25L80");
        case 0xC22015: return UString("Macronix MX25L16");
        case 0xC22016: return UString("Macronix MX25L32");
        case 0xC22017: return UString("Macronix MX25L64");
        case 0xC22018: return UString("Macronix MX25L128");
        case 0xC22019: return UString("Macronix MX25L256");
        case 0xC2201A: return UString("Macronix MX66L512");
        case 0xC22415: return UString("Macronix MX25L16");
        case 0xC22515: return UString("Macronix MX25L16");
        case 0xC22534: return UString("Macronix MX25U80");
        case 0xC22535: return UString("Macronix MX25U16");
        case 0xC22536: return UString("Macronix MX25U32");
        case 0xC22537: return UString("Macronix MX25U64");
        case 0xC22538: return UString("Macronix MX25U128");
        case 0xC22539: return UString("Macronix MX25U256");
        case 0xC2253A: return UString("Macronix MX25U512");
        case 0xC22617: return UString("Macronix MX25L64");
        case 0xC22618: return UString("Macronix MX25L128");
        case 0xC25E16: return UString("Macronix MX25L32");
        case 0xC27518: return UString("Macronix MX77L12850F");
        case 0xC27519: return UString("Macronix MX77L25650F");
        case 0xC2751A: return UString("Macronix MX77L51250F");
        case 0xC27539: return UString("Macronix MX77U25650F");
        case 0xC29517: return UString("Macronix MX25L64");

        // Micron
        case 0x202014: return UString("Micron M25P80");
        case 0x202015: return UString("Micron M25P16");
        case 0x202016: return UString("Micron M25P32");
        case 0x202017: return UString("Micron M25P64");
        case 0x202018: return UString("Micron M25P128");
        case 0x204011: return UString("Micron M45PE10");
        case 0x204012: return UString("Micron M45PE20");
        case 0x204013: return UString("Micron M45PE40");
        case 0x204014: return UString("Micron M45PE80");
        case 0x204015: return UString("Micron M45PE16");
        case 0x207114: return UString("Micron M25PX80");
        case 0x207115: return UString("Micron M25PX16");
        case 0x207116: return UString("Micron M25PX32");
        case 0x207117: return UString("Micron M25PX64");
        case 0x208011: return UString("Micron M25PE10");
        case 0x208012: return UString("Micron M25PE20");
        case 0x208013: return UString("Micron M25PE40");
        case 0x208014: return UString("Micron M25PE80");
        case 0x208015: return UString("Micron M25PE16");
        case 0x20BA15: return UString("Micron N25Q016");
        case 0x20BA16: return UString("Micron N25Q032");
        case 0x20BA17: return UString("Micron N25Q064");
        case 0x20BA18: return UString("Micron N25Q128");
        case 0x20BA19: return UString("Micron N25Q256");
        case 0x20BA20: return UString("Micron N25Q512");
        case 0x20BA21: return UString("Micron N25Q00A");
        case 0x20BB15: return UString("Micron N25Q016");
        case 0x20BB16: return UString("Micron N25Q032");
        case 0x20BB17: return UString("Micron N25Q064");
        case 0x20BB18: return UString("Micron MT25Q128");
        case 0x20BB19: return UString("Micron MT25Q256");
        case 0x20BB20: return UString("Micron MT25Q512");

        // XMC
        case 0x203817: return UString("XMC XM25QU64A");
        case 0x204017: return UString("XMC XM25QH64C");
        case 0x204018: return UString("XMC XM25QH128C");
        case 0x204019: return UString("XMC XM25QH256C");
        case 0x204318: return UString("XMC XM25RH128C");
        case 0x204319: return UString("XMC XM25RH256C");
        case 0x204320: return UString("XMC XM25RH512C");
        case 0x206019: return UString("XMC XM25QH256B");
        case 0x207016: return UString("XMC XM25QH32A");
        case 0x207017: return UString("XMC XM25QH64A");
        case 0x207018: return UString("XMC XM25QH128A");

        // Intel
        case 0x898911: return UString("Intel 25F160S33B8");
        case 0x898912: return UString("Intel 25F320S33B8");
        case 0x898913: return UString("Intel 25F640S33B8");
        case 0x898915: return UString("Intel 25F160S33T8");
        case 0x898916: return UString("Intel 25F320S33T8");
        case 0x898917: return UString("Intel 25F640S33T8");

        // Atmel / Adesto
        case 0x1F3217: return UString("Atmel AT25SF641");
        case 0x1F4216: return UString("Atmel AT25SL321");
        case 0x1F4218: return UString("Atmel AT25SL128A");
        case 0x1F4317: return UString("Atmel AT25SL641");
        case 0x1F4500: return UString("Atmel AT26DF081");
        case 0x1F4501: return UString("Atmel AT26DF081A");
        case 0x1F4502: return UString("Atmel AT25DF081");
        case 0x1F4600: return UString("Atmel AT26DF161");
        case 0x1F4601: return UString("Atmel AT26DF161A");
        case 0x1F4602: return UString("Atmel AT25DF161");
        case 0x1F4700: return UString("Atmel AT25DF321");
        case 0x1F4701: return UString("Atmel AT25DF321A");
        case 0x1F4800: return UString("Atmel AT25DF641");
        case 0x1F7018: return UString("Atmel AT25QF128");
        case 0x1F8600: return UString("Atmel AT25DQ161");
        case 0x1F8800: return UString("Atmel AT25DQ641");

        // Microchip
        case 0xBF2541: return UString("Microchip SST25VF016B");
        case 0xBF254A: return UString("Microchip SST25VF032B");
        case 0xBF258D: return UString("Microchip SST25VF040B");
        case 0xBF258E: return UString("Microchip SST25VF080B");
        case 0xBF254B: return UString("Microchip SST25VF064C");

        // EON / ESMT
        case 0x1C3013: return UString("EON EN25Q40");
        case 0x1C3014: return UString("EON EN25Q80");
        case 0x1C3015: return UString("EON EN25Q16");
        case 0x1C3016: return UString("EON EN25Q32");
        case 0x1C3017: return UString("EON EN25Q64");
        case 0x1C3018: return UString("EON EN25Q128");
        case 0x1C3114: return UString("EON EN25F80");
        case 0x1C3115: return UString("EON EN25F16");
        case 0x1C3116: return UString("EON EN25F32");
        case 0x1C3117: return UString("EON EN25F64");
        case 0x1C3811: return UString("EON EN25S10");
        case 0x1C3812: return UString("EON EN25S20");
        case 0x1C3813: return UString("EON EN25S40");
        case 0x1C3814: return UString("EON EN25S80");
        case 0x1C3815: return UString("EON EN25S16");
        case 0x1C3816: return UString("EON EN25S32");
        case 0x1C3817: return UString("EON EN25S64");
        case 0x1C7014: return UString("EON EN25QH80");
        case 0x1C7015: return UString("EON EN25QH16");
        case 0x1C7016: return UString("EON EN25QH32");
        case 0x1C7017: return UString("EON EN25QH64");
        case 0x1C7018: return UString("EON EN25QH128");
        case 0x1C7019: return UString("EON EN25QH256");
        case 0x8C2117: return UString("ESMT F25L64PA");

        // GigaDevice
        case 0xC84014: return UString("GigaDevice GD25x80");
        case 0xC84015: return UString("GigaDevice GD25x16");
        case 0xC84016: return UString("GigaDevice GD25x32");
        case 0xC84017: return UString("GigaDevice GD25x64");
        case 0xC84018: return UString("GigaDevice GD25x128");
        case 0xC84019: return UString("GigaDevice GD25x256");
        case 0xC8401A: return UString("GigaDevice GD25x512");
        case 0xC8471A: return UString("GigaDevice GD25B512ME");
        case 0xC86015: return UString("GigaDevice GD25LQ16V");
        case 0xC86017: return UString("GigaDevice GD25Lx64");
        case 0xC86018: return UString("GigaDevice GD25Lx128");
        case 0xC86019: return UString("GigaDevice GD25LQ256C");

        // Fidelix
        case 0xF83215: return UString("Fidelix FM25Q16");
        case 0xF83216: return UString("Fidelix FM25Q32");
        case 0xF83217: return UString("Fidelix FM25Q64");
        case 0xF83218: return UString("Fidelix FM25Q128");

        // Spansion
        case 0x014015: return UString("Spansion S25FL116K");
        case 0x014016: return UString("Spansion S25FL132K");
        case 0x014017: return UString("Spansion S25FL164K");

        // AMIC Technology
        case 0x373015: return UString("AMIC A25L016");
        case 0x373016: return UString("AMIC A25L032");
        case 0x374015: return UString("AMIC A25LQ16");
        case 0x374016: return UString("AMIC A25LQ32A");
        case 0x374017: return UString("AMIC A25LQ64");

        // PMC
        case 0x7F9D13: return UString("PMC Pm25LV080B");
        case 0x7F9D14: return UString("PMC Pm25LV016B");
        case 0x7F9D44: return UString("PMC Pm25LQ080C");
        case 0x7F9D45: return UString("PMC Pm25LQ016C");
        case 0x7F9D46: return UString("PMC Pm25LQ032C");
        case 0x7F9D7B: return UString("PMC Pm25LV512A");
        case 0x7F9D7C: return UString("PMC Pm25LV010A");
        case 0x7F9D7D: return UString("PMC Pm25LV020");
        case 0x7F9D7E: return UString("PMC Pm25LV040");

        // ISSI
        case 0x9D6014: return UString("ISSI Ix25LP080");
        case 0x9D6015: return UString("ISSI Ix25LP016");
        case 0x9D6016: return UString("ISSI Ix25LP032");
        case 0x9D6017: return UString("ISSI Ix25LP064");
        case 0x9D6018: return UString("ISSI Ix25LP128");
        case 0x9D6019: return UString("ISSI Ix25LP256");
        case 0x9D7014: return UString("ISSI Ix25WP080");
        case 0x9D7015: return UString("ISSI Ix25WP016");
        case 0x9D7016: return UString("ISSI Ix25WP032");
        case 0x9D7017: return UString("ISSI Ix25WP064");
        case 0x9D7018: return UString("ISSI Ix25WP128");
        case 0x9D7019: return UString("ISSI Ix25WP256");

        // XTX
        case 0x0B4019: return UString("XTX XT25F256B");

        // Fudan
        case 0xA12818: return UString("Fudan FM25W128");

        // Puya
        case 0x852318: return UString("Puya PY25F128HA");
    }

    const char* maker = jedecMaker(vendorId);
    return maker ? usprintf("Unknown %s chip", maker) : UString("Unknown");
}

// A flash master's read and write access bits, or "erased" for a master left erased, whose bits would read as
// access to every region. Legacy masters keep the bits in bytes 2 and 3, later ones in bits 8 to 31
UString masterAccess(const UINT32 master, const UINT8 descriptorVersion)
{
    if (master == FLASH_DESCRIPTOR_MAP_ERASED)
        return UString("erased");
    if (descriptorVersion == 1)
        return usprintf("%02Xh %02Xh", (master >> 16) & 0xFF, master >> 24);
    return usprintf("%03Xh %03Xh", (master >> 8) & 0xFFF, master >> 20);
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

UString topSwapSizeToUString(const UINT32 size)
{
    return size < 0x100000 ? usprintf("%u KB", size / 0x400) : usprintf("%u MB", size / 0x100000);
}

// The block size a strap states, 0 for a reserved value
static UINT32 topSwapSize(const TopSwapStrap & layout, const UINT32 strap)
{
    const UINT32 value = (strap >> layout.shift) & layout.mask;
    return value > layout.maxValue ? 0 : TOP_SWAP_MIN_SIZE << value;
}

static UString topSwapLine(const char* lineName, const TopSwapStrap & layout, const char* strapName,
                           const UINT32 strap)
{
    const UINT32 size = topSwapSize(layout, strap);
    return usprintf("\n%s: ", lineName)
        + (size ? topSwapSizeToUString(size)
                : usprintf("reserved value %u", (strap >> layout.shift) & layout.mask))
        + usprintf("\n  %s strap %Xh: %08Xh", strapName, layout.offset, strap);
}

// Reads the strap of a layout from the straps at strapsOffset, which all lie in the 4 KB of the descriptor
static bool readTopSwapStrap(const ByteReader & reader, const UINT32 strapsOffset, const TopSwapStrap & layout,
                             UINT32 & strap)
{
    const UINT32 offset = strapsOffset + layout.offset;
    return offset + sizeof(strap) <= FLASH_DESCRIPTOR_SIZE && reader.read(offset, strap);
}

// The top swap block size lines of a descriptor, each with its strap below, empty when the layout of its straps
// isn't known. The size is the one the processor starts by after a swap, or 0 when the straps state none
UString topSwapInfo(const ByteReader & reader, const FLASH_DESCRIPTOR_MAP & descriptorMap, UINT32 & size)
{
    UString info;
    size = 0;
    UINT32 strap = 0;
    const UINT32 processorStraps = (UINT32)descriptorMap.ProcStrapsBase * 0x10;
    if (descriptorMap.NumberOfPchStraps == processorTopSwapStrap.count
        && processorTopSwapStrap.offset < descriptorMap.NumberOfProcStraps * sizeof(UINT32)
        && readTopSwapStrap(reader, processorStraps, processorTopSwapStrap, strap)) {
        size = topSwapSize(processorTopSwapStrap, strap);
        info += topSwapLine("Top swap block size", processorTopSwapStrap, "Processor", strap);
    }

    const UINT32 pchStraps = (UINT32)descriptorMap.PchStrapsBase * 0x10;
    UINT32 secondStrap = 0;
    (void)reader.read(pchStraps + sizeof(UINT32), secondStrap);
    for (size_t i = 0; i < sizeof(topSwapStraps) / sizeof(topSwapStraps[0]); i++) {
        const TopSwapStrap & layout = topSwapStraps[i];
        if (layout.count == descriptorMap.NumberOfPchStraps
            && (layout.family == 0 || layout.family == (secondStrap & 0x300))
            && readTopSwapStrap(reader, pchStraps, layout, strap)) {
            const bool chipsetOnly = layout.count == processorTopSwapStrap.count;
            if (!chipsetOnly)
                size = topSwapSize(layout, strap);
            info += topSwapLine(chipsetOnly ? "Chipset top swap block size" : "Top swap block size", layout, "PCH",
                                strap);
        }
    }
    return info;
}

// The distance from the end of the BIOS region to a copy of its reset vector, when a swap of blocks of the given
// size leads to an erased reset vector instead. 0 when the size is right, or when there is no copy to tell by
UINT32 misplacedTopSwapCopy(const UByteArray & bios, const UINT32 size)
{
    const UINT32 vectorSize = 16;
    const UINT32 biosSize = (UINT32)bios.size();
    if (size == 0 || biosSize < 2 * (UINT64)size)
        return 0;

    // The processor starts with a jump, alone or after two bytes of other instructions
    const UByteArray vector = bios.right(vectorSize);
    const UINT8 first = (UINT8)vector[0];
    const UINT8 third = (UINT8)vector[2];
    if (first != 0xE9 && first != 0xEA && first != 0xEB && third != 0xE9 && third != 0xEA && third != 0xEB)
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
