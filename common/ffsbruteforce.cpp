/* ffsbruteforce.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The brute-force search of FfsParser, which runs after the normal parse in brute-force mode only. Vendors put
 volumes, stores and modules where no format says they go, so the search steps through every leaf whose data
 no parser explained, one byte at a time, and adds what it finds there as children of the leaf.
 */

#include "ffsparser.h"

#include <tuple>

#include "bytereader.h"
#include "descriptor.h"
#include "ffs.h"
#include "me.h"
#include "meparser.h"
#include "types.h"
#include "utility.h"

static UINT32 subtreeSize(const TreeModel* model, const UModelIndex & index)
{
    UINT32 size = 1;
    for (int i = 0; i < model->rowCount(index); i++)
        size += subtreeSize(model, model->index(i, 0, index));
    return size;
}

static void addFoundInfo(TreeModel* model, const UModelIndex & index)
{
    model->addInfo(index,
                   model->info(index).isEmpty() ? UString("Found by brute-force search")
                                                : UString("\nFound by brute-force search"));
}

USTATUS FfsParser::performBruteForcePass(const UModelIndex & root)
{
    // Finds are parsed by the normal parsers, which also set the VTF, address, PSP and Boot Guard state, but
    // those stay what the two passes found for the image, so finds change no address or check of it
    const auto saved =
        std::make_tuple(lastVtf, x86SecCoreFound, imageBase, addressDiff, fitPointer, pspMaxOffset, pspRomSize,
                        pspSlotBase, pspOutOfRange, pspInsertAnywhere, pspDirectoryDepth, pspProbedDirectories,
                        indexesAddressDiffs, pspFilesList, amdVolumeRanges, pspDeferredFiles, securityInfo,
                        protectedRanges, ibbDigests, protectedRegionsBase, dxeCore);
    bruteForceSearch(root);
    std::tie(lastVtf, x86SecCoreFound, imageBase, addressDiff, fitPointer, pspMaxOffset, pspRomSize, pspSlotBase,
             pspOutOfRange, pspInsertAnywhere, pspDirectoryDepth, pspProbedDirectories, indexesAddressDiffs,
             pspFilesList, amdVolumeRanges, pspDeferredFiles, securityInfo, protectedRanges, ibbDigests,
             protectedRegionsBase, dxeCore) = saved;

    msg(usprintf("%s: brute-force search found %u items", __FUNCTION__, bruteForceFound));
    return U_SUCCESS;
}

void FfsParser::bruteForceSearch(const UModelIndex & root)
{
    // The raw-area scanner reports what it rejects, which says nothing about data that is no raw area, so it
    // runs in a parser of its own whose messages are dropped
    TreeModel scannerModel;
    FfsParser scanner(&scannerModel);

    // Each leaf is searched once, and the leaves of each find join the queue
    std::vector<UModelIndex> leaves;
    collectBruteForceLeaves(root, leaves);
    for (size_t i = 0; i < leaves.size(); i++) {
        std::vector<UModelIndex> found;
        bruteForceSearchLeaf(leaves[i], scanner, found);
        for (size_t j = 0; j < found.size(); j++)
            collectBruteForceLeaves(found[j], leaves);
    }
}

void FfsParser::collectBruteForceLeaves(const UModelIndex & index, std::vector<UModelIndex> & leaves) const
{
    if (bruteForceSearchable(index))
        leaves.push_back(index);
    for (int i = 0; i < model->rowCount(index); i++)
        collectBruteForceLeaves(model->index(i, 0, index), leaves);
}

// A leaf is searched when its body is data of unknown meaning, or data that can hold other structures, such as
// code. Leaves whose body a parser explained, such as microcode, ACPI tables and NVRAM, are not
bool FfsParser::bruteForceSearchable(const UModelIndex & index) const
{
    if (!index.isValid()
        || model->rowCount(index) > 0
        || model->hasEmptyBody(index)
        || bruteForceGaps.count(index.internalPointer()) > 0)
        return false;

    // A parser adds nothing below a leaf at the nesting limit
    int level = 0;
    for (UModelIndex current = index; current.isValid(); current = current.parent())
        level++;
    if (level > FFS_PARSER_MAX_NESTING_LEVEL)
        return false;

    const UINT8 subtype = model->subtype(index);
    switch (model->type(index)) {
        case Types::Image:
        case Types::Capsule:
        case Types::IfwiPartition:
        case Types::FptPartition:
        case Types::BpdtPartition:
        case Types::PspFile:       return true;
        case Types::Padding:       return subtype == Subtypes::DataPadding;
        case Types::Region:        return subtype != Subtypes::DescriptorRegion;
        case Types::Volume:        return subtype == Subtypes::UnknownVolume;
        case Types::CpdPartition:  return subtype == Subtypes::CodeCpdPartition;
        case Types::File:
            return subtype == EFI_FV_FILETYPE_RAW
                || subtype == EFI_FV_FILETYPE_ALL
                || (subtype > EFI_FV_FILETYPE_MM_CORE_STANDALONE && subtype != EFI_FV_FILETYPE_PAD);
        case Types::Section:
            // A GUID-defined section ends as a leaf only when its data didn't decompress
            switch (subtype) {
                case EFI_SECTION_COMPRESSION:
                case EFI_SECTION_GUID_DEFINED:
                case EFI_SECTION_DISPOSABLE:
                case EFI_SECTION_DXE_DEPEX:
                case EFI_SECTION_PEI_DEPEX:
                case EFI_SECTION_MM_DEPEX:
                case EFI_SECTION_VERSION:
                case EFI_SECTION_USER_INTERFACE:
                case EFI_SECTION_COMPATIBILITY16:
                case PHOENIX_SECTION_POSTCODE:
                case INSYDE_SECTION_POSTCODE:     return false;
            }
            return true;
    }
    return false;
}

void FfsParser::bruteForceSearchLeaf(const UModelIndex & leaf, FfsParser & scanner,
                                     std::vector<UModelIndex> & found)
{
    const UByteArray data = model->body(leaf);
    const UINT32 dataSize = (UINT32)data.size();
    const UINT32 headerSize = model->headerSize(leaf);
    BruteForceRawHit rawHit = { false, 0, 0, 0, 0 };

    BruteForceStarts starts;
    bruteForceFindStarts(data, starts);
    std::vector<std::pair<UModelIndex, bool>> fixedStates;
    for (UModelIndex current = leaf; current.isValid(); current = current.parent())
        fixedStates.push_back(std::make_pair(current, model->fixed(current)));
    bool anyFind = false;
    UINT32 gapOffset = 0;
    UINT32 offset = 0;
    while (offset < dataSize) {
        BruteForceFind find;
        if (!bruteForceDetectAt(scanner, data, offset, starts, rawHit, find)) {
            offset++;
            continue;
        }

        // The data between finds becomes padding, so the leaf's children cover its body
        if (offset > gapOffset) {
            const UModelIndex gap =
                addPadding(model, headerSize + gapOffset, data.mid(gapOffset, offset - gapOffset), leaf);
            bruteForceGaps.insert(gap.internalPointer());
        }
        bruteForceAddFind(leaf, find, found);
        anyFind = true;
        offset = gapOffset = offset + find.size;
    }
    if (anyFind && dataSize > gapOffset) {
        const UModelIndex gap = addPadding(model, headerSize + gapOffset, data.mid(gapOffset), leaf);
        bruteForceGaps.insert(gap.internalPointer());
    }
    scanner.clearMessages();

    // A fixed item fixes its ancestors in place, but finds are read-only, so the leaf and the items above it
    // keep the state the normal parse gave them. Restored from the root down, as a fixed item's parent is fixed
    for (size_t i = fixedStates.size(); anyFind && i > 0; i--)
        model->setFixed(fixedStates[i - 1].first, fixedStates[i - 1].second);
}

// The offsets of a signature in data, for the structures that start at or near one
static std::vector<UINT32> signatureOffsets(const UByteArray & data, const UINT32 signature)
{
    std::vector<UINT32> offsets;
    const UByteArray bytes(reinterpret_cast<const char*>(&signature), sizeof(signature));
    for (int at = data.indexOf(bytes); at >= 0; at = data.indexOf(bytes, at + 1))
        offsets.push_back((UINT32)at);
    return offsets;
}

// Images and partition tables are rare, so the signatures they start from are searched for once per leaf, not
// at every byte. An FPT follows a ROM bypass vector of 10h bytes when its header checksum covers them (header
// length 30h) or when they are zero, as in ME regions; FPT 2.1 headers have none
void FfsParser::bruteForceFindStarts(const UByteArray & data, BruteForceStarts & starts)
{
    std::vector<UINT32> at = signatureOffsets(data, FLASH_DESCRIPTOR_SIGNATURE);
    for (size_t i = 0; i < at.size(); i++) {
        if (at[i] >= 0x10)
            starts.intel.insert(at[i] - 0x10);
    }
    at = signatureOffsets(data, AMD_EMBEDDED_FIRMWARE_SIGNATURE);
    for (size_t i = 0; i < at.size(); i++) {
        for (size_t j = 0; j < sizeof(amdEfsOffsets) / sizeof(amdEfsOffsets[0]); j++) {
            if (at[i] >= amdEfsOffsets[j])
                starts.amd.insert(at[i] - amdEfsOffsets[j]);
        }
    }
    at = signatureOffsets(data, FPT_HEADER_SIGNATURE);
    const ByteReader reader(data);
    const UByteArray zeros(ME_ROM_BYPASS_VECTOR_SIZE, '\x00');
    for (size_t i = 0; i < at.size(); i++) {
        FPT_HEADER header;
        const bool bypassVector = at[i] >= ME_ROM_BYPASS_VECTOR_SIZE
            && reader.read(at[i], header)
            && header.HeaderVersion != FPT_HEADER_VERSION_21
            && (header.HeaderLength == ME_ROM_BYPASS_VECTOR_SIZE + sizeof(FPT_HEADER)
                || data.mid(at[i] - ME_ROM_BYPASS_VECTOR_SIZE, ME_ROM_BYPASS_VECTOR_SIZE) == zeros);
        starts.fpt.insert(bypassVector ? at[i] - ME_ROM_BYPASS_VECTOR_SIZE : at[i]);
    }
    at = signatureOffsets(data, CPD_SIGNATURE);
    starts.cpd.insert(at.begin(), at.end());
}

// The detectors are tried at each offset in order, and the first that accepts a candidate starting there wins
bool FfsParser::bruteForceDetectAt(FfsParser & scanner, const UByteArray & data, const UINT32 offset,
                                   const BruteForceStarts & starts, BruteForceRawHit & rawHit,
                                   BruteForceFind & find)
{
    // A flash image holds volumes and stores the raw-area scanner would find on their own
    if (starts.intel.count(offset) > 0 && bruteForceIntelImageAt(data, offset, find))
        return true;
    if (starts.amd.count(offset) > 0 && bruteForceAmdImageAt(data, offset, find))
        return true;
    if (starts.fpt.count(offset) > 0 && bruteForceMeStoreAt(BfFptStore, data, offset, find))
        return true;
    if (starts.cpd.count(offset) > 0 && bruteForceMeStoreAt(BfCpdStore, data, offset, find))
        return true;

    // The raw-area scanner reports the next item from where it starts, which stays the next one until the search
    // passes it; a candidate its parser rejects is passed, and the scanner goes on from the byte after it
    const UINT32 dataSize = (UINT32)data.size();
    if (!rawHit.valid || rawHit.offset < offset) {
        rawHit.valid = true;
        if (scanner.findNextRawAreaItem(UModelIndex(), data, offset, rawHit.type, rawHit.offset, rawHit.size,
                                        rawHit.altSize)
            != U_SUCCESS)
            rawHit.offset = UINT32_MAX;
    }
    if (rawHit.offset != offset || rawHit.size == 0)
        return false;

    // A volume may run past the end of the leaf, which then holds the part of it that is there
    const bool cut = rawHit.size > dataSize - offset;
    if (cut && rawHit.type != Types::Volume)
        return false;
    find.detector = BfRawAreaItem;
    find.offset = offset;
    find.size = cut ? dataSize - offset : rawHit.size;
    find.cutSize = rawHit.size - find.size;
    return bruteForceRawItemValid(scanner, data.mid(offset, find.size), rawHit);
}

// A candidate counts only when its parser accepts it, so it is parsed in a scratch tree first, and one that
// is rejected adds nothing to the tree, not even padding with a message
bool FfsParser::bruteForceRawItemValid(FfsParser & scanner, const UByteArray & candidate,
                                       const BruteForceRawHit & hit)
{
    // The raw-area parser parses the find on its own, where the scanner must find the same item first
    UINT8 type;
    UINT32 offset, size, altSize;
    if (scanner.findNextRawAreaItem(UModelIndex(), candidate, 0, type, offset, size, altSize) != U_SUCCESS
        || type != hit.type
        || offset != 0
        || size != hit.size)
        return false;

    TreeModel scratchModel;
    FfsParser scratchParser(&scratchModel);
    // A volume's header is all its parser checks before it adds the volume. Drivers carry header templates
    // they fill in at run time, and encrypted data holds headers by chance, so the checksum must be valid too
    if (hit.type == Types::Volume) {
        // Of a cut volume only the header can be checked, so its block map must agree with its length too
        const bool cut = (UINT32)candidate.size() < hit.size;
        if (cut && hit.altSize != hit.size)
            return false;
        UModelIndex volumeIndex;
        EFI_FIRMWARE_VOLUME_HEADER header;
        if (scratchParser.parseVolumeHeader(candidate, 0, UModelIndex(), volumeIndex) != U_SUCCESS
            || !ByteReader(candidate).read(0, header)
            || calculateChecksum16(reinterpret_cast<const UINT16*>(candidate.constData()), header.HeaderLength)
                != 0)
            return false;
        if (!cut)
            return true;

        // Drivers and files keep copies of volume headers without the volume, so a cut volume counts only
        // when the part that is there holds a file or a store
        (void)scratchParser.parseVolumeBody(volumeIndex);
        for (int row = 0; row < scratchModel.rowCount(volumeIndex); row++) {
            const UINT8 type = scratchModel.type(scratchModel.index(row, 0, volumeIndex));
            if (type != Types::Padding && type != Types::FreeSpace)
                return true;
        }
        return false;
    }
    const UModelIndex area =
        scratchModel.addItem(0, Types::Padding, Subtypes::DataPadding, UString(), UString(), UString(),
                             UByteArray(), candidate, UByteArray(), Fixed, UModelIndex());
    (void)scratchParser.parseRawArea(area);
    const UModelIndex first = scratchModel.index(0, 0, area);
    return first.isValid() && scratchModel.type(first) != Types::Padding;
}

void FfsParser::bruteForceAddFind(const UModelIndex & leaf, const BruteForceFind & find,
                                  std::vector<UModelIndex> & found)
{
    // The raw-area parser over exactly the find parses it the way it parses the same item in a raw area
    const int firstRow = model->rowCount(leaf);
    if (find.detector == BfIntelImage || find.detector == BfAmdImage) {
        UModelIndex imageIndex;
        (void)parseNestedImage(find.detector == BfAmdImage, model->body(leaf).mid(find.offset, find.size),
                               model->headerSize(leaf) + find.offset, leaf, imageIndex);
        if (imageIndex.isValid())
            bruteForceImages.insert(imageIndex.internalPointer());
    }
    else if (find.detector == BfFptStore || find.detector == BfCpdStore) {
        UModelIndex storeIndex;
        bool checksumValid;
        const UByteArray store = model->body(leaf).mid(find.offset, find.size);
        const UINT32 localOffset = model->headerSize(leaf) + find.offset;
        if (find.detector == BfFptStore)
            (void)meParser->parseFptStore(store, localOffset, leaf, storeIndex, checksumValid);
        else
            (void)parseCpdRegion(store, localOffset, leaf, storeIndex);
    }
    else if (find.cutSize > 0) {
        bruteForceAddCutVolume(leaf, find);
    }
    else {
        (void)parseRawArea(leaf, find.offset, find.size);
    }

    // A parser that added nothing leaves the bytes to padding, so the leaf's children still cover its body
    if (model->rowCount(leaf) == firstRow) {
        const UByteArray bytes = model->body(leaf).mid(find.offset, find.size);
        const UModelIndex gap = addPadding(model, model->headerSize(leaf) + find.offset, bytes, leaf);
        bruteForceGaps.insert(gap.internalPointer());
        return;
    }

    // The finds lie in the bytes the normal items do, so the same protected ranges mark them
    for (int row = firstRow; row < model->rowCount(leaf); row++) {
        const UModelIndex index = model->index(row, 0, leaf);
        if (model->type(index) == Types::Padding) {
            bruteForceGaps.insert(index.internalPointer());
            continue;
        }
        addFoundInfo(model, index);
        for (size_t i = 0; i < markedProtectedRanges.size(); i++)
            markProtectedRangeRecursive(index, markedProtectedRanges[i]);
        bruteForceFound += subtreeSize(model, index);
        found.push_back(index);
    }
}

// The raw-area parser takes a volume cut short only when the cut is in its free space. In data searched by
// brute force, where any structure can end at the end of the leaf, the volume is parsed as far as it goes
void FfsParser::bruteForceAddCutVolume(const UModelIndex & leaf, const BruteForceFind & find)
{
    UModelIndex volumeIndex;
    const UByteArray volume = model->body(leaf).mid(find.offset, find.size);
    if (parseVolumeHeader(volume, model->headerSize(leaf) + find.offset, leaf, volumeIndex) != U_SUCCESS)
        return;

    msg(usprintf("%s: volume size stored in header %Xh is cut short by %Xh bytes at the end of the data searched",
                 __FUNCTION__, find.size + find.cutSize, find.cutSize),
        volumeIndex);
    VOLUME_PARSING_DATA pdata;
    if (model->parsingData(volumeIndex, pdata)) {
        pdata.cutSize = find.cutSize;
        model->setParsingData(volumeIndex, UByteArray(reinterpret_cast<const char*>(&pdata), sizeof(pdata)));
    }
    (void)parseVolumeBody(volumeIndex);
}

// A flash image in a raw file or section spans the volumes and stores the raw-area parser would split it into, so
// brute-force mode tries such a body as an Intel and then an AMD image first. It is parsed only when a scratch
// parser accepts it, as an image parser that fails can leave its image in the tree
USTATUS FfsParser::tryImageParsersFirst(const UModelIndex & index)
{
    const UByteArray body = model->body(index);
    for (int vendor = 0; vendor < 2; vendor++) {
        TreeModel scratchModel;
        FfsParser scratchParser(&scratchModel);
        UModelIndex scratchIndex;
        const USTATUS scratchResult = vendor == 0
            ? scratchParser.parseIntelImage(body, 0, UModelIndex(), scratchIndex)
            : scratchParser.parseAMDImage(body, 0, UModelIndex(), scratchIndex, true);
        if (scratchResult != U_SUCCESS)
            continue;

        UModelIndex imageIndex;
        const USTATUS result = parseNestedImage(vendor == 1, body, model->headerSize(index), index, imageIndex);
        if (!imageIndex.isValid())
            return result;

        addFoundInfo(model, imageIndex);
        bruteForceFound += subtreeSize(model, imageIndex);
        return result;
    }
    return U_ITEM_NOT_FOUND;
}

// The image parsers set the image base and the AMD parser's state for the image they parse, which the parse
// around an image found inside another one goes on with afterwards, as does the model's insertion point
USTATUS FfsParser::parseNestedImage(const bool amd, const UByteArray & image, const UINT32 localOffset,
                                    const UModelIndex & parent, UModelIndex & imageIndex)
{
    const UModelIndex insertionPoint = model->getInsertionPoint();
    const auto saved =
        std::make_tuple(imageBase, protectedRegionsBase, addressDiff, indexesAddressDiffs, pspMaxOffset,
                        pspRomSize, pspSlotBase, pspOutOfRange, pspInsertAnywhere, pspDirectoryDepth,
                        pspProbedDirectories, pspFilesList, amdVolumeRanges, pspDeferredFiles);
    const USTATUS result = amd ? parseAMDImage(image, localOffset, parent, imageIndex, true)
                               : parseIntelImage(image, localOffset, parent, imageIndex);
    std::tie(imageBase, protectedRegionsBase, addressDiff, indexesAddressDiffs, pspMaxOffset, pspRomSize,
             pspSlotBase, pspOutOfRange, pspInsertAnywhere, pspDirectoryDepth, pspProbedDirectories, pspFilesList,
             amdVolumeRanges, pspDeferredFiles) = saved;
    model->setInsertionPoint(insertionPoint);
    return result;
}

// An Intel image ends with its last region, which the image parser finds in a scratch tree over the rest of the
// data. The parser rejects regions past the end of its data, so an image cut short isn't found
bool FfsParser::bruteForceIntelImageAt(const UByteArray & data, const UINT32 offset, BruteForceFind & find)
{
    TreeModel scratchModel;
    FfsParser scratchParser(&scratchModel);
    UModelIndex imageIndex;
    if (scratchParser.parseIntelImage(data.mid(offset), 0, UModelIndex(), imageIndex) != U_SUCCESS)
        return false;
    UINT32 size = 0;
    for (int row = 0; row < scratchModel.rowCount(imageIndex); row++) {
        const UModelIndex child = scratchModel.index(row, 0, imageIndex);
        if (scratchModel.type(child) == Types::Region)
            size = std::max(size, scratchModel.offset(child) + scratchModel.fullSize(child));
    }
    if (size == 0)
        return false;

    // The data after the last region isn't the image's, and the image must parse without it as well
    if (size < (UINT32)data.size() - offset) {
        TreeModel exactModel;
        FfsParser exactParser(&exactModel);
        UModelIndex exactIndex;
        if (exactParser.parseIntelImage(data.mid(offset, size), 0, UModelIndex(), exactIndex) != U_SUCCESS)
            return false;
    }
    find.detector = BfIntelImage;
    find.offset = offset;
    find.size = size;
    find.cutSize = 0;
    return true;
}

// An AMD ROM doesn't state its size, so it takes the rest of the data, up to the 32 MB a ROM can have, as a ROM
// in an image does. Its first ROM must start where the search is, not at a structure further in
bool FfsParser::bruteForceAmdImageAt(const UByteArray & data, const UINT32 offset, BruteForceFind & find)
{
    const UINT32 size = std::min((UINT32)data.size() - offset, (UINT32)0x2000000);
    TreeModel scratchModel;
    FfsParser scratchParser(&scratchModel);
    UModelIndex imageIndex;
    if (scratchParser.parseAMDImage(data.mid(offset, size), 0, UModelIndex(), imageIndex, true) != U_SUCCESS)
        return false;
    bool banks = false;
    for (int row = 0; row < scratchModel.rowCount(imageIndex); row++) {
        if (scratchModel.type(scratchModel.index(row, 0, imageIndex)) == Types::Image)
            banks = true;
    }
    const UModelIndex first = scratchModel.index(0, 0, imageIndex);
    if (banks && (scratchModel.type(first) != Types::Image || scratchModel.offset(first) != 0))
        return false;

    find.detector = BfAmdImage;
    find.offset = offset;
    find.size = size;
    find.cutSize = 0;
    return true;
}

// A partition table ends with the last partition its parser keeps from the rest of the data, in a scratch tree.
// Drivers and tools compare data with an FPT's signature, so an FPT counts only with a valid header checksum
bool FfsParser::bruteForceMeStoreAt(const UINT8 detector, const UByteArray & data, const UINT32 offset,
                                    BruteForceFind & find)
{
    TreeModel scratchModel;
    FfsParser scratchParser(&scratchModel);
    UModelIndex storeIndex;
    bool checksumValid = true;
    const USTATUS result = detector == BfFptStore
        ? scratchParser.meParser->parseFptStore(data.mid(offset), 0, UModelIndex(), storeIndex, checksumValid)
        : scratchParser.parseCpdRegion(data.mid(offset), 0, UModelIndex(), storeIndex);
    if (result != U_SUCCESS || !checksumValid)
        return false;
    UINT32 size = 0;
    for (int row = 0; row < scratchModel.rowCount(UModelIndex()); row++) {
        const UModelIndex child = scratchModel.index(row, 0, UModelIndex());
        if (scratchModel.type(child) == Types::FptPartition || scratchModel.type(child) == Types::CpdPartition)
            size = std::max(size, scratchModel.offset(child) + scratchModel.fullSize(child));
    }
    if (size == 0)
        return false;

    find.detector = detector;
    find.offset = offset;
    find.size = size;
    find.cutSize = 0;
    return true;
}
