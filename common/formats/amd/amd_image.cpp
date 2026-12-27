/* amd_image.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of AMD flash images.
 */

#include "amd_image.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../coreboot/coreboot_cbfs.h"
#include "../formats.h"
#include "../hp/hp_rom_layout.h"
#include "../uefi/uefi_file.h"
#include "amd_efs.h"
#include "amd_psp_directory.h"
#include "amd_psp_file.h"

static const size_t MAX_HP_REGIONS = 1024; // Each is compared with the others, and real images have a few dozen

// The regions the HP ROM layout tables in an AMD image name, as offsets and sizes in it: the addresses are those
// the flash is read at. The table's signature is also text in code, so only a table at the start of a raw file
// of its GUID counts
static void hpRomLayoutRegions(const UByteArray & amdImage, std::vector<std::pair<UINT32, UINT32>> & regions)
{
    regions.clear();
    const UByteArray signature(HP_ROM_LAYOUT_SIGNATURE, HP_ROM_LAYOUT_SIGNATURE_SIZE);
    const ByteReader reader(amdImage);
    int next = sizeof(EFI_FFS_FILE_HEADER);
    while (regions.size() < MAX_HP_REGIONS) {
        const int found = amdImage.indexOf(signature, next);
        if (found < 0)
            break;
        next = found + HP_ROM_LAYOUT_SIGNATURE_SIZE;
        EFI_FFS_FILE_HEADER header;
        if (!reader.read((UINT32)found - sizeof(EFI_FFS_FILE_HEADER), header)
            || UByteArray(reinterpret_cast<const char*>(&header.Name), sizeof(EFI_GUID)) != HP_ROM_LAYOUT_FILE_GUID
            || header.Type != EFI_FV_FILETYPE_RAW
            || (header.Attributes & FFS_ATTRIB_LARGE_FILE))
            continue;
        const UINT32 fileSize = uint24ToUint32(header.Size);
        std::vector<HP_ROM_LAYOUT_ENTRY> entries;
        bool terminated = false;
        if (fileSize < sizeof(EFI_FFS_FILE_HEADER)
            || !readHpRomLayout(amdImage, (UINT32)found, fileSize - sizeof(EFI_FFS_FILE_HEADER), entries,
                                terminated))
            continue;
        for (size_t i = 0; i < entries.size(); i++) {
            const UINT64 offset = amdPhysicalOffset(entries[i].Address, amdRomSize((UINT32)amdImage.size()));
            if (offset < (UINT64)amdImage.size() && entries[i].Size > 0)
                regions.push_back(std::make_pair((UINT32)offset, entries[i].Size));
        }
        next += (int)(entries.size() * sizeof(HP_ROM_LAYOUT_ENTRY));
    }
}

UModelIndex imageIndex(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    return model->type(index) == Types::Image ? index : model->findParentOfType(index, Types::Image);
}

UINT32 offsetToBase(ParserContext & context, const UModelIndex & index, const UINT32 offset)
{
    return context.model->base(imageIndex(context, index)) + offset;
}

// More or less AMD-specific, but can be used as common
USTATUS findByRange(ParserContext & context, const UINT32 base, const UINT32 size, const UModelIndex & index,
                    UModelIndex & found)
{
    TreeModel* model = context.model;
    if (model->holdsUnpackedData(index))
        return U_ITEM_NOT_FOUND;

    // Sort by inserting
    for (int i = 0; i < model->rowCount(index); i++) {
        UModelIndex current = model->index(i, 0, index);
        UINT32 currentSize = model->fullSize(current);

        // Must be within the existing region
        if (base < model->base(current) || (base + size) > (model->base(current) + currentSize))
            continue;
        found = current;
        if ((base == model->base(current)) && (size == currentSize))
            return U_SUCCESS;

        findByRange(context, base, size, current, found);

        return U_SUCCESS;
    }
    return U_ITEM_NOT_FOUND;
}

// Adds an item into the item of the image that holds its range, at its place among the children there, and skips
// one that would overlap another, lie in a header, go too deep or into a container whose items are complete
USTATUS insertByRange(ParserContext & context, const UINT32 offset, const AmdItem & item,
                      const UModelIndex & parent, UModelIndex & index)
{
    TreeModel* model = context.model;
    const UString & name = item.name;
    UModelIndex containerIndex = imageIndex(context, parent);
    const UINT32 imageBase = model->base(containerIndex) + offset;
    const UINT32 imageSize = model->fullSize(containerIndex);
    if (offset >= imageSize) {
        context.msgError(PspMessages::ItemOutsideImage,
                         name + usprintf(" at offset %Xh is outside of the image, skipped", offset), parent);
        return U_INVALID_PARAMETER;
    }
    const UINT64 requestedSize = (UINT64)item.headerSize + item.bodySize;
    const UINT32 fullSize = offset + requestedSize > imageSize ? imageSize - offset : (UINT32)requestedSize;

    UModelIndex foundIndex;
    USTATUS result = findByRange(context, imageBase, fullSize, containerIndex, foundIndex);
    UString parentInfo = UString("Parent: ");
    if (model->type(parent) == Types::DirectoryTableEntry) {
        parentInfo += model->name(model->parent(parent))
            + usprintf(" (entry %d), ", static_cast<TreeItem*>(parent.internalPointer())->row() + 1)
            + pspPlace(context, parent, model->base(model->parent(parent)) - model->base(containerIndex))
            + UString("\n");
    }
    else
        parentInfo += model->name(parent)
            + UString(", ")
            + pspPlace(context, parent, model->base(parent) - model->base(containerIndex))
            + UString("\n");
    if (result == U_SUCCESS && foundIndex.isValid()) {
        if (model->type(foundIndex) == item.type
            && model->subtype(foundIndex) == item.subtype
            && model->base(foundIndex) == imageBase
            && model->fullSize(foundIndex) == fullSize) {
            index = foundIndex;
            if (static_cast<TreeItem*>(parent.internalPointer())
                != static_cast<TreeItem*>(index.internalPointer())->parent())
                model->addInfoLine(index, parentInfo);
            context.msgInfo(PspMessages::ItemAlreadyAdded,
                            usprintf("Skipping already added item at %Xh: ", offset) + model->name(index), index);
            return U_DIR_ALREADY_EXIST;
        }
        containerIndex = foundIndex;
    }
    // Children lie in the body of their container, an item that would overlap its header or tail is skipped
    const UINT64 bodyBase = (UINT64)model->base(containerIndex) + model->headerSize(containerIndex);
    if (imageBase < bodyBase || (UINT64)imageBase + fullSize > bodyBase + model->bodySize(containerIndex)) {
        context.msgError(PspMessages::ItemOverlapsHeader,
                         name
                             + usprintf(" at offset %Xh overlaps the header or tail of ", offset)
                             + model->name(containerIndex)
                             + UString(", skipped"),
                         parent);
        return U_INVALID_PARAMETER;
    }

    int level = 0;
    for (UModelIndex current = containerIndex; current.isValid(); current = current.parent())
        level++;
    if (level > AMD_MAX_NESTING_LEVEL) {
        context.msgWarning(PspMessages::ItemNestedTooDeep,
                           name
                               + usprintf(" at offset %Xh would be nested more than %d levels "
                                          "deep, skipped",
                                          offset, AMD_MAX_NESTING_LEVEL),
                           parent);
        return U_INVALID_PARAMETER;
    }

    // What is in a volume or in the parsed contents of a PSP file is complete, a PSP structure in it is
    // skipped, except for a PSP file added into a volume after the volume is parsed
    if (!context.imageState.amd.insertAnywhere && !isAmdContainer(context, containerIndex)) {
        context.msgWarning(PspMessages::ItemInsideAnother,
                           name
                               + usprintf(" at offset %Xh is inside ", offset)
                               + model->name(containerIndex)
                               + UString(", skipped"),
                           parent);
        return U_INVALID_PARAMETER;
    }

    // Sort by inserting. No child contains the item, one it would overlap is already there, so it is skipped.
    UINT8 mode = CREATE_MODE_APPEND;
    UModelIndex insertIndex = containerIndex;
    TreeItem* parentItem = static_cast<TreeItem*>(containerIndex.internalPointer());
    // The base of a child is the base of its container plus its offset, computing it from the root
    // for every child made inserts into wide containers quadratic
    const UINT32 containerBase = model->base(containerIndex);
    for (int i = 0; i < model->rowCount(containerIndex); i++) {
        UModelIndex current = model->index(i, 0, containerIndex);
        const UINT32 currentBase = containerBase + model->offset(current);
        if ((UINT64)currentBase < (UINT64)imageBase + fullSize
            && (UINT64)imageBase < (UINT64)currentBase + model->fullSize(current)) {
            context.msgError(
                PspMessages::ItemsOverlap,
                name + usprintf(" at offset %Xh overlaps ", offset) + model->name(current) + UString(", skipped"),
                parent);
            return U_INVALID_PARAMETER;
        }
        if (currentBase > imageBase) {
            mode = CREATE_MODE_BEFORE;
            insertIndex = current;
            parentItem = static_cast<TreeItem*>(containerIndex.internalPointer());
            break;
        }
    }

    const UINT32 realHdrSize = std::min(item.headerSize, fullSize);
    const UINT32 realBodySize = std::min(item.bodySize, fullSize - realHdrSize);
    UString itemInfo = item.info;
    if (static_cast<TreeItem*>(parent.internalPointer()) != parentItem)
        itemInfo += parentInfo;

    // Add directory file tree item
    const UINT32 hdrOffset = imageBase - model->base(containerIndex);
    const UINT32 bodyOffset = hdrOffset + realHdrSize;
    const UByteArray containerImage = model->full(containerIndex);
    index = model->addItem(hdrOffset, item.type, item.subtype, name, item.text, itemInfo,
                           containerImage.mid(hdrOffset, realHdrSize),
                           containerImage.mid(bodyOffset, realBodySize), UByteArray(), insertIndex, mode);

    return U_SUCCESS;
}

// Where an offset in the AMD image around an item is. Data unpacked from another item has no base
UString pspPlace(ParserContext & context, const UModelIndex & index, const UINT32 offset)
{
    TreeModel* model = context.model;
    if (model->compressed(imageIndex(context, index)))
        return usprintf("offset: %Xh", offset);
    return usprintf("base: %Xh", offsetToBase(context, index, offset));
}

// The same for a location in a directory. A copy of the end of a ROM lacks files its directories name
UString pspLocation(ParserContext & context, const UModelIndex & index, const UINT32 offset)
{
    if (offset < UINT32_MAX)
        return pspPlace(context, index, offset);
    if (context.imageState.amd.missingStart)
        return UString("not in this part of the flash");
    return UString("invalid");
}

// A whole body, a raw file or section that brute-force mode tries as an image, starts where its ROM does, so an
// embedded firmware structure is also taken at each offset from its start, whatever the bytes before it are, and
// the volume around such a body is not reason to give up on the ROM
// A ROM of an AMD image: where it starts and ends, and the embedded firmware structures in it
struct AmdRom {
    UINT32 start;
    UINT32 end;
    std::vector<UINT32> efs;
};

static const size_t MAX_STRUCTURES = 256; // Each is probed in several ROMs, and real images have a few

// The embedded firmware structures of an image: one follows four empty bytes, or has a directory with a valid
// checksum when other data ends right before it. A whole body, which starts where its ROM does, also takes one at
// each offset a ROM keeps it at. The early structure at 1000h of an AM5 ROM comes after the others
static std::vector<UINT32> amdStructures(const UByteArray & amdImage, const bool wholeBody)
{
    const UINT32 imageSize = (UINT32)amdImage.size();
    const UINT32 romSizeMax = AMD_ROM_SIZE_MAX;
    const LE_UINT32 efsSignature = AMD_EMBEDDED_FIRMWARE_SIGNATURE;
    const UByteArray signature(reinterpret_cast<const char*>(&efsSignature), sizeof(efsSignature));
    std::vector<UINT32> structures;
    const ByteReader reader(amdImage);
    for (int found = amdImage.indexOf(signature, sizeof(UINT32)); found >= 0 && structures.size() < MAX_STRUCTURES;
         found = amdImage.indexOf(signature, found + 1)) {
        UINT32 before = 0;
        (void)reader.read((UINT32)found - sizeof(UINT32), before);
        bool taken = before == 0 || before == AMD_ERASED_DWORD;
        const UINT32 pageOffset = (UINT32)found % AMD_ROM_PAGE_SIZE;
        const UINT32 pageStart = (UINT32)found - pageOffset;
        if (!taken
            && std::find(std::begin(amdEfsOffsets), std::end(amdEfsOffsets), pageOffset)
                != std::end(amdEfsOffsets))
            taken = amdEfsMayPointToDirectory(amdImage, pageStart, std::min(imageSize - pageStart, romSizeMax),
                                              pageOffset, true);
        if (taken)
            structures.push_back((UINT32)found);
    }
    if (wholeBody) {
        for (size_t i = 0; i < sizeof(amdEfsOffsets) / sizeof(amdEfsOffsets[0]); i++) {
            UINT32 value = 0;
            if (reader.read(amdEfsOffsets[i], value)
                && value == efsSignature
                && std::find(structures.begin(), structures.end(), amdEfsOffsets[i]) == structures.end())
                structures.push_back(amdEfsOffsets[i]);
        }
        std::sort(structures.begin(), structures.end());
    }
    std::stable_sort(structures.begin(), structures.end(), [](UINT32 a, UINT32 b) {
        return (a % AMD_ROM_PAGE_SIZE != AMD_EARLY_EFS_OFFSET) && (b % AMD_ROM_PAGE_SIZE == AMD_EARLY_EFS_OFFSET);
    });
    return structures;
}

// The ROMs the structures are in, in their order. Each structure is probed, adding nothing, at every start of a
// ROM its offsets allow, and the start leaving the fewest entries outside of the ROM is taken, or that of a ROM
// found already. A structure at an offset a ROM keeps it at is tried first in a ROM starting with the image: a 16
// MB image with its structure at 820000h is one ROM, and an 8 MB one would mask addresses into the second half
static std::vector<AmdRom> amdRoms(ParserContext & context, const UByteArray & amdImage,
                                   const std::vector<UINT32> & structures)
{
    const UINT32 imageSize = (UINT32)amdImage.size();
    const UINT32 romSizeMax = AMD_ROM_SIZE_MAX;
    const UINT32 largeRomSizeMax = AMD_LARGE_ROM_SIZE_MAX;
    std::vector<AmdRom> roms;
    UModelIndex efsIndex;
    // Parses the structure of a ROM of the span given without adding items, counting the entries outside of it
    auto probeRom = [&](const UINT32 start, const UINT32 span, const UINT32 efsOffset) {
        context.imageState.amd.romSize = amdRomSize(span);
        context.imageState.amd.slotBase = 0;
        context.imageState.amd.maxOffset = 0;
        context.imageState.amd.outOfRange = 0;
        context.imageState.amd.probedDirectories.clear();
        context.imageState.amd.files.clear();
        AmdEfsItem efs = AmdEfsItem();
        return U_SUCCESS
            == pspParseEFSDirectories(context, amdImage.mid(start, span), efsOffset, UModelIndex(), efsIndex, efs,
                                      true);
    };
    const size_t offsetCount = sizeof(amdEfsOffsets) / sizeof(amdEfsOffsets[0]);
    for (size_t k = 0; k < structures.size(); k++) {
        const UINT32 efs = structures[k];
        UINT32 bestStart = UINT32_MAX;
        UINT32 bestSpan = 0;
        UINT32 bestOutOfRange = UINT32_MAX;
        bool joined = false;
        std::vector<size_t> order;
        for (size_t i = 0; i < offsetCount; i++) {
            if (amdEfsOffsets[i] == efs)
                order.push_back(i);
        }
        for (size_t i = 0; i < offsetCount; i++) {
            if (amdEfsOffsets[i] != efs)
                order.push_back(i);
        }
        for (size_t o = 0; o < order.size() && !joined; o++) {
            const size_t i = order[o];
            if (efs < amdEfsOffsets[i])
                continue;
            const UINT32 start = efs - amdEfsOffsets[i];
            if (amdEfsOffsets[i] == AMD_EARLY_EFS_OFFSET && start % AMD_ROM_PAGE_SIZE)
                continue;
            // Inside a ROM found already, it is another structure of it or one starting another page of it
            AmdRom* holder = NULL;
            for (size_t r = 0; r < roms.size(); r++) {
                if (start >= roms[r].start && start < roms[r].end)
                    holder = &roms[r];
            }
            if (holder && start != holder->start && (start - holder->start) % AMD_ROM_PAGE_SIZE)
                continue;
            UINT32 span = std::min(imageSize - start, romSizeMax);
            if (!amdEfsMayPointToDirectory(amdImage, start, span, amdEfsOffsets[i]))
                continue;
            if (!probeRom(start, span, amdEfsOffsets[i]))
                continue;
            // A larger ROM is taken only when its directories resolve more of their entries inside it
            UINT32 outOfRange = context.imageState.amd.outOfRange;
            const bool largerPossible =
                outOfRange > 0 && context.imageState.amd.maxOffset > span && imageSize - start > span;
            const UINT32 largeSpan = std::min(imageSize - start, largeRomSizeMax);
            if (largerPossible
                && probeRom(start, largeSpan, amdEfsOffsets[i])
                && context.imageState.amd.outOfRange < outOfRange) {
                span = largeSpan;
                outOfRange = context.imageState.amd.outOfRange;
            }
            if (holder && start == holder->start) {
                holder->efs.push_back(efs);
                joined = true;
            }
            else if (outOfRange < bestOutOfRange) {
                bestStart = start;
                bestSpan = span;
                bestOutOfRange = outOfRange;
                if (bestOutOfRange == 0)
                    break;
            }
        }
        if (!joined && bestStart != UINT32_MAX) {
            AmdRom rom = { bestStart, bestStart + bestSpan, std::vector<UINT32>() };
            rom.efs.push_back(efs);
            roms.push_back(rom);
        }
    }
    std::sort(roms.begin(), roms.end(), [](const AmdRom & a, const AmdRom & b) { return a.start < b.start; });
    for (size_t i = 0; i + 1 < roms.size(); i++)
        roms[i].end = std::min(roms[i].end, roms[i + 1].start);
    return roms;
}

// Forgets a volume around an embedded firmware structure. The structure and what it leads to are items of the
// bank, so such a volume can't be one, and nothing has to wait for it
static void dropVolumeAround(ParserContext & context, const UINT32 efsOffset)
{
    std::vector<std::pair<UINT32, UINT32>> & ranges = context.imageState.amd.volumeRanges;
    for (size_t i = ranges.size(); i > 0; i--) {
        if (ranges[i - 1].first <= efsOffset && efsOffset < ranges[i - 1].second)
            ranges.erase(ranges.begin() + (std::ptrdiff_t)(i - 1));
    }
}

// Where everything is that the structures of a bank lead to
static ByteRanges amdRangesOf(ParserContext & context, const UByteArray & bankImage, const AmdRom & rom)
{
    AmdImageState & amd = context.imageState.amd;
    const AmdImageState outerState = amd;
    amd.probedDirectories.clear();
    amd.probedRanges.clear();
    amd.files.clear();
    UModelIndex index;
    for (size_t i = 0; i < rom.efs.size(); i++) {
        AmdEfsItem efs = AmdEfsItem();
        (void)pspParseEFSDirectories(context, bankImage, rom.efs[i] - rom.start, UModelIndex(), index, efs, true);
    }
    pspParseUnnamedDirectories(context, bankImage, UModelIndex(), true);
    ByteRanges ranges = pspListedRanges(bankImage, amd.files);
    ranges.insert(ranges.end(), amd.probedRanges.begin(), amd.probedRanges.end());
    amd = outerState;
    return ranges;
}

// Adds each CBFS that has all of its AMD data in the data of single files, where the items of these data then go.
// The items cut any other CBFS, and its parts are found between them later
static void addFileSystems(ParserContext & context, const UByteArray & bankImage, const AmdRom & rom,
                           const UModelIndex & bankIndex)
{
    AmdImageState & amd = context.imageState.amd;
    amd.cbfsAmdFiles.clear();
    if (amd.fileSystems.empty())
        return;
    const ByteRanges ranges = amdRangesOf(context, bankImage, rom);
    const UINT64 imageBase = context.imageState.imageBase;
    const UINT64 protectedRegionsBase = context.imageState.protectedRegionsBase;
    context.imageState.imageBase = context.model->base(bankIndex);
    context.imageState.protectedRegionsBase = context.imageState.imageBase;
    for (size_t i = 0; i < amd.fileSystems.size(); i++) {
        const UINT64 start = amd.fileSystems[i].first;
        const UINT64 end = amd.fileSystems[i].second;
        ByteRanges inside;
        for (size_t r = 0; r < ranges.size(); r++) {
            if (ranges[r].first < end && ranges[r].second > start)
                inside.push_back(
                    std::make_pair(std::max(ranges[r].first, start) - start, ranges[r].second - start));
        }
        const UByteArray data = bankImage.mid((int)start, (int)(end - start));
        std::set<UINT32> files;
        if (!findCbfsFilesAround(data, inside, files))
            continue;
        const std::vector<UModelIndex> found = parseCbfsAround(context, data, (UINT32)start, bankIndex, files);
        amd.cbfsAmdFiles.insert(amd.cbfsAmdFiles.end(), found.begin(), found.end());
    }
    context.imageState.imageBase = imageBase;
    context.imageState.protectedRegionsBase = protectedRegionsBase;
}

// Parses a ROM of an AMD image, numbered as a bank when banks is set: its directories, the files they list, its
// structures, and the volumes and everything else between them
static void parseAmdBank(ParserContext & context, const UByteArray & amdImage, const AmdRom & rom,
                         const UINT32 number, const bool banks,
                         const std::vector<std::pair<UINT32, UINT32>> & hpRegions, const UModelIndex & amdIndex)
{
    TreeModel* model = context.model;
    UModelIndex bankIndex = amdIndex;
    const UByteArray bankImage = amdImage.mid(rom.start, rom.end - rom.start);
    if (banks)
        bankIndex = model->addItem(rom.start, Types::Image, Subtypes::AmdImage, usprintf("Bank %u", number),
                                   UString(), UString(), UByteArray(), bankImage, UByteArray(), amdIndex);
    context.imageState.amd.romSize = amdRomSize((UINT32)bankImage.size());
    context.imageState.amd.slotBase = 0;
    context.imageState.amd.aroundBank = &amdImage;
    context.imageState.amd.bankStart = rom.start;
    context.imageState.amd.hpRegions.clear();
    for (size_t r = 0; r < hpRegions.size(); r++) {
        if (hpRegions[r].first >= rom.start && hpRegions[r].first < rom.end)
            context.imageState.amd.hpRegions.push_back(
                std::make_pair(hpRegions[r].first - rom.start, hpRegions[r].second));
    }
    findAmdVolumes(context, bankImage, bankIndex);
    for (size_t k = 0; k < rom.efs.size(); k++)
        dropVolumeAround(context, rom.efs[k] - rom.start);
    context.imageState.amd.deferredFiles.clear();
    context.imageState.amd.files.clear();
    addFileSystems(context, bankImage, rom, bankIndex);
    std::vector<AmdEfsItem> parsedStructures;
    UModelIndex efsIndex;
    for (size_t k = 0; k < rom.efs.size(); k++) {
        const UINT32 efsOffset = rom.efs[k] - rom.start;
        AmdEfsItem efs = AmdEfsItem();
        if (U_SUCCESS == pspParseEFSDirectories(context, bankImage, efsOffset, bankIndex, efsIndex, efs)) {
            parsedStructures.push_back(efs);
            continue;
        }
        UString message = usprintf("Embedded firmware structure at offset %Xh was not fully parsed", efsOffset);
        if (banks)
            message += usprintf(" (bank %u)", number);
        context.msgError(AmdImageMessages::EmbeddedFirmwareIncomplete, message, bankIndex);
    }
    pspParseUnnamedDirectories(context, bankImage, bankIndex);
    context.imageState.amd.aroundBank = NULL;
    pspAddListedFiles(context, bankImage, bankIndex);
    for (size_t k = 0; k < parsedStructures.size(); k++)
        pspAddEFSTable(context, bankImage, parsedStructures[k], bankIndex);

    // Volumes and everything else of the bank no PSP structure covers are found between them,
    // then the PSP files inside volumes are added
    context.imageState.imageBase = model->base(bankIndex);
    context.imageState.protectedRegionsBase = context.imageState.imageBase;
    parseAmdRawAreas(context, bankIndex);
    for (size_t i = 0; i < context.imageState.amd.cbfsAmdFiles.size(); i++)
        parseAmdRawAreas(context, context.imageState.amd.cbfsAmdFiles[i]);
    pspAddDeferredFiles(context, bankImage, bankIndex);
    context.imageState.amd.volumeRanges.clear();
    context.imageState.amd.cbfsAmdFiles.clear();

    std::pair<UModelIndex, UINT64> p;
    p.first = bankIndex;
    // The flash of the bank ends at 4 GB
    p.second = 0x100000000ULL - model->base(p.first) - amdFlashSize(model->fullSize(p.first));
    context.imageState.addressDiff = p.second;
    context.imageState.indexesAddressDiffs.push_back(p);
}

USTATUS parseAMDImage(ParserContext & context, const UByteArray & amdImage, const UINT32 localOffset,
                      const UModelIndex & parent, UModelIndex & index, const bool wholeBody)
{
    TreeModel* model = context.model;
    const UINT32 imageSize = (UINT32)amdImage.size();
    const std::vector<AmdRom> roms = amdRoms(context, amdImage, amdStructures(amdImage, wholeBody));
    if (roms.empty()) {
        // This is not an error to be reported here, as this is the way to stop parsing non-AMD images
        return U_ITEM_NOT_FOUND;
    }

    // A ROM that starts inside a volume, with its structure in it too, is the contents of a file of the volume,
    // and the image is parsed as UEFI image to show the volume
    bool wrapped = false;
    if (roms.back().start > 0 && !wholeBody) {
        findAmdVolumes(context, amdImage, parent);
        for (size_t i = 0; i < roms.size(); i++) {
            for (size_t v = 0; v < context.imageState.amd.volumeRanges.size(); v++) {
                if (context.imageState.amd.volumeRanges[v].first < roms[i].start
                    && roms[i].efs[0] < context.imageState.amd.volumeRanges[v].second)
                    wrapped = true;
            }
        }
        context.imageState.amd.volumeRanges.clear();
    }
    if (wrapped)
        return U_ITEM_NOT_FOUND;
    const bool banks = roms.size() > 1 || roms[0].start > 0 || roms[0].end < imageSize;

    // Add AMD image tree item
    index = model->addItem(localOffset, Types::Image, Subtypes::AmdImage, "AMD image", UString(), UString(),
                           UByteArray(), amdImage, UByteArray(), parent);
    const UModelIndex amdIndex = index;
    // HP's ROM layout table can lie outside the bank whose regions it names
    std::vector<std::pair<UINT32, UINT32>> hpRegions;
    hpRomLayoutRegions(amdImage, hpRegions);
    for (size_t i = 0; i < roms.size(); i++)
        parseAmdBank(context, amdImage, roms[i], (UINT32)i, banks, hpRegions, amdIndex);

    // Bytes around and between banks are padding or anything else a raw area holds
    if (banks) {
        context.imageState.imageBase = model->base(amdIndex);
        parseAmdRawAreas(context, amdIndex, false);
    }

    context.imageState.amd.files.clear();
    context.imageState.amd.hpRegions.clear();

    return U_SUCCESS;
}

// Parses a copy of the end of an AMD ROM. Its directories are found by their checksums, because the embedded
// firmware structure that leads to them is in the part that isn't there
USTATUS parseAmdFlashEnd(ParserContext & context, const UByteArray & image, const UINT32 localOffset,
                         const UModelIndex & parent, UModelIndex & index)
{
    TreeModel* model = context.model;
    const ByteReader reader(image);
    UINT32 cookie = 0;
    UINT64 directory = 0;
    while (reader.read(directory, cookie)
           && !(isAmdDirectoryCookie(cookie) && pspDirectoryChecksumValid(image, (UINT32)directory)))
        directory += AMD_DIRECTORY_ALIGNMENT;
    // The AMD image the copy is in has the size of the flash
    const UModelIndex flash = imageIndex(context, parent);
    if (flash.isValid() && model->subtype(flash) == Subtypes::AmdImage)
        context.imageState.amd.romSize = amdRomSize(amdFlashSize(model->fullSize(flash)));
    if (!reader.fits(directory, sizeof(cookie)) || (UINT64)image.size() >= context.imageState.amd.romSize)
        return U_ITEM_NOT_FOUND;

    context.imageState.amd.missingStart = context.imageState.amd.romSize - (UINT32)image.size();
    context.imageState.amd.slotBase = 0;
    index = model->addItem(localOffset, Types::Image, Subtypes::AmdImage, "AMD image", UString(),
                           usprintf("Flash offset: %Xh", context.imageState.amd.missingStart), UByteArray(), image,
                           UByteArray(), parent);
    findAmdVolumes(context, image, index);
    context.imageState.amd.deferredFiles.clear();
    context.imageState.amd.files.clear();
    pspParseUnnamedDirectories(context, image, index);
    pspAddListedFiles(context, image, index);
    parseAmdRawAreas(context, index);
    pspAddDeferredFiles(context, image, index);
    return U_SUCCESS;
}

// An AMD image, bank, directory region, PSP file or the CBFS file with these, which PSP structures are placed into
// by range
bool isAmdContainer(ParserContext & context, const UModelIndex & index)
{
    const UINT8 type = context.model->type(index);
    if (type == Types::Image)
        return context.model->subtype(index) == Subtypes::AmdImage;
    if (type == Types::CbfsFile) {
        const std::vector<UModelIndex> & files = context.imageState.amd.cbfsAmdFiles;
        return std::find(files.begin(), files.end(), index) != files.end();
    }
    return type == Types::DirectoryRegion || type == Types::PspFile;
}

// Parses the bytes of an AMD image, bank, directory region or PSP file no item covers as raw areas,
// so volumes, microcode and padding fill the gaps between PSP structures. A PSP file without children
// is parsed only if a raw area item is found in it, so firmware binaries stay single items.
USTATUS parseAmdRawAreas(ParserContext & context, const UModelIndex & index, const bool recursive)
{
    TreeModel* model = context.model;
    if (!isAmdContainer(context, index))
        return U_SUCCESS;
    const bool pspFile = model->type(index) == Types::PspFile;

    if (model->rowCount(index) == 0 && pspFile) {
        const UByteArray body = model->body(index);
        RawAreaSearch search(context, body, index);
        RawAreaItem item;
        if (findNextRawAreaItem(search, 0, item) == U_SUCCESS)
            return parseRawArea(context, index);
        return U_SUCCESS;
    }
    parseGaps(context, index, true, recursive);
    return U_SUCCESS;
}

// Finds the volumes of a bank before its PSP structures are added, a PSP file in one is added into it later
void findAmdVolumes(ParserContext & context, const UByteArray & bankImage, const UModelIndex & bankIndex)
{
    context.imageState.amd.volumeRanges.clear();
    context.imageState.amd.fileSystems.clear();
    // What the search reports is reported again when the bank is parsed
    const size_t messageCount = context.messageCount();
    const UINT64 bankSize = (UINT64)bankImage.size();
    RawAreaSearch search(context, bankImage, bankIndex);
    RawAreaItem item;
    USTATUS result = findNextRawAreaItem(search, 0, item);
    while (result == U_SUCCESS && item.size > 0) {
        const UINT64 itemEnd = std::min((UINT64)item.offset + item.size, bankSize);
        if (item.type == Types::Volume)
            context.imageState.amd.volumeRanges.push_back(std::make_pair(item.offset, (UINT32)itemEnd));
        if (item.type == Types::CbfsFileSystem)
            context.imageState.amd.fileSystems.push_back(std::make_pair(item.offset, itemEnd));
        if (itemEnd >= bankSize)
            break;
        result = findNextRawAreaItem(search, (UINT32)itemEnd, item);
    }
    context.dropMessagesAfter(messageCount);
}

// A range inside a volume or across its boundary, but not one holding a whole volume
bool inAmdVolume(ParserContext & context, const UINT32 offset, const UINT32 size)
{
    const UINT64 end = (UINT64)offset + size;
    for (size_t i = 0; i < context.imageState.amd.volumeRanges.size(); i++) {
        const UINT32 volumeStart = context.imageState.amd.volumeRanges[i].first;
        const UINT32 volumeEnd = context.imageState.amd.volumeRanges[i].second;
        if (offset < volumeEnd && volumeStart < end && !(offset <= volumeStart && volumeEnd <= end))
            return true;
    }
    return false;
}
