/* bruteforce.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The brute-force search, which runs after the normal parse in brute-force mode only. Vendors put
 volumes, stores and modules where no format says they go, so the search steps through every leaf whose data
 no parser explained, one byte at a time, and adds what it finds there as children of the leaf.
 */

#include "bruteforce.h"

#include <algorithm>
#include <cstring>

#include "formats/uefi/uefi_acpi.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_section.h"
#include "formats/uefi/uefi_volume.h"
#include "bytereader.h"
#include "formats/amd/amd_efs.h"
#include "formats/formats.h"
#include "formats/intel/intel_flash_descriptor.h"
#include "formats/intel/intel_cpd.h"
#include "formats/intel/intel_fpt.h"
#include "formats/intel/intel_image.h"
#include "messages.h"
#include "nvramparser.h"
#include "formats/uefi/uefi_pe.h"
#include "rawarea.h"
#include "types.h"
#include "utility.h"
#include "formats/ami/ami_nvar.h"

// Data packed with one kind of header makes candidates that overlap, each of which its detector would parse over
// the rest of the data. Each detector parses at most a few times the leaf's size, so the search stays linear in
// the data whatever it holds, and one that runs out tries no more candidates in the leaf
static const UINT32 BRUTE_FORCE_WORK_FACTOR = 64;
// The work of a detector is told in hundredths of the size of the leaf
static const UINT32 BRUTE_FORCE_WORK_SCALE = 100;

// The kinds of item the search looks for, each with a budget of work of its own
enum BruteForceDetector {
    BfRawAreaItem,
    BfIntelImage,
    BfAmdImage,
    BfFptStore,
    BfCpdStore,
    BfNvarStore,
    BfAcpiTable,
    BfExecutable,
    BfFfsFiles,
    BfSections,
    BfDetectorCount
};

// A find cut short by the end of its leaf has the size that is there, and the bytes it lacks in cutSize
struct BruteForceFind {
    UINT8 detector;
    UINT32 offset;
    UINT32 size;
    UINT32 cutSize;
};

// The next item the raw-area scanner finds in a leaf, which holds until the search gets past it
struct BruteForceRawHit {
    BruteForceRawHit() : valid(false), coveredEnd(0) { }
    bool valid;
    RawAreaItem item;
    UINT32 coveredEnd;
};

// What the search reads from a leaf once: the kinds of candidate that may start at each offset, running byte
// sums for the checksums of files, and the facts of the volume it is in. The search marks where no run of
// sections starts, and counts down the bytes each detector may still parse candidates over
struct BruteForceLeafIndex {
    bool ownImageAtStart;
    std::vector<UINT8> starts;
    std::vector<UINT8> sums;
    VOLUME_RECORD facts;
    std::vector<bool> noSections;
    UINT64 work[BfDetectorCount];
    UINT32 workOutAt[BfDetectorCount];
};

// The file goes from the pass down to the detectors, so the functions are declared before their callers
static void bruteForceSearch(ParserContext & context, BruteForceState & bruteForceState, const UModelIndex & root);
static void collectBruteForceLeaves(const ParserContext & context, const BruteForceState & bruteForceState,
                                    const UModelIndex & index, std::vector<UModelIndex> & leaves);
static bool bruteForceSearchable(const ParserContext & context, const BruteForceState & bruteForceState,
                                 const UModelIndex & index);
static void bruteForceSearchLeaf(ParserContext & context, BruteForceState & bruteForceState,
                                 const UModelIndex & leaf, ParserContext & scanner,
                                 std::vector<UModelIndex> & found);
static void bruteForceJoinCutAreas(ParserContext & context, const UModelIndex & index);
static const char* bruteForceDetectorName(const UINT8 detector);
static void bruteForceIndexLeaf(const UByteArray & data, BruteForceLeafIndex & leafIndex);
static bool bruteForceDetectAt(ParserContext & scanner, const UByteArray & data, const UINT32 offset,
                               BruteForceLeafIndex & leafIndex, BruteForceRawHit & rawHit, BruteForceFind & find);
static bool bruteForceRawAreaItemAt(ParserContext & scanner, const UByteArray & data, const UINT32 offset,
                                    BruteForceLeafIndex & leafIndex, BruteForceRawHit & rawHit,
                                    BruteForceFind & find);
static bool bruteForceRawItemValid(ParserContext & scanner, const UByteArray & candidate, const RawAreaItem & hit);
static void bruteForceAddFind(ParserContext & context, BruteForceState & bruteForceState, const UModelIndex & leaf,
                              const BruteForceFind & find, std::vector<UModelIndex> & found);
static void bruteForceAddCutVolume(ParserContext & context, const UModelIndex & leaf, const BruteForceFind & find);
static void bruteForceParseImageBodies(ParserContext & context, BruteForceState & bruteForceState);
static bool bruteForceRemoved(const ParserContext & context, const UModelIndex & index);
static USTATUS bruteForceParseBodyAsImage(ParserContext & context, BruteForceState & bruteForceState,
                                          const UModelIndex & index, UModelIndex & imageIndex);
static bool bruteForceIntelImageAt(const UByteArray & data, const UINT32 offset, BruteForceLeafIndex & leafIndex,
                                   BruteForceFind & find);
static bool bruteForceAmdImageAt(const UByteArray & data, const UINT32 offset, BruteForceLeafIndex & leafIndex,
                                 BruteForceFind & find);
static bool bruteForceMeStoreAt(const UINT8 detector, const UByteArray & data, const UINT32 offset,
                                BruteForceLeafIndex & leafIndex, BruteForceFind & find);
static void bruteForceAddFfsRun(ParserContext & context, const UModelIndex & leaf, const BruteForceFind & find);
static bool bruteForceNvarStoreAt(const UByteArray & data, const UINT32 offset, BruteForceLeafIndex & leafIndex,
                                  BruteForceFind & find);
static bool bruteForceAcpiTableAt(const UByteArray & data, const std::vector<UINT8> & sums, const UINT32 offset,
                                  BruteForceFind & find);
static bool bruteForceExecutableAt(const UByteArray & data, const UINT32 offset, BruteForceLeafIndex & leafIndex,
                                   BruteForceFind & find);
static void bruteForceAddExecutable(ParserContext & context, const UModelIndex & leaf,
                                    const BruteForceFind & find);
static bool bruteForceSectionsAt(const UByteArray & data, const UINT32 offset, BruteForceLeafIndex & leafIndex,
                                 BruteForceFind & find);

static UINT32 subtreeSize(const TreeModel* model, const UModelIndex & index)
{
    UINT32 size = 1;
    for (int i = 0; i < model->rowCount(index); i++)
        size += subtreeSize(model, model->index(i, 0, index));
    return size;
}

// Tells the program how far the search got. Its answer can stop the search, which then ends at the next point
// where the tree is whole
static bool bruteForceGoesOn(BruteForceState & bruteForceState, const UINT64 done)
{
    if (bruteForceState.progress != NULL
        && !bruteForceState.progress(bruteForceState.progressOwner, done, bruteForceState.queued))
        bruteForceState.stopped = true;
    return !bruteForceState.stopped;
}

// A find is marked in its info and listed, and the items it brings are counted
static void bruteForceRecordFind(ParserContext & context, BruteForceState & bruteForceState,
                                 const UModelIndex & index)
{
    TreeModel* model = context.model;
    model->addInfoLine(index, UString("Found by brute-force search"));
    bruteForceState.finds.push_back(index);
    bruteForceState.found += subtreeSize(model, index);
}

USTATUS performBruteForcePass(ParserContext & context, BruteForceState & bruteForceState, const UModelIndex & root)
{
    // Finds are parsed by the normal parsers, which also set the state of the image and find ranges to verify, but
    // those stay what the two passes found for the image, so finds change no address or check of it
    const ImageState outerState = context.imageState;
    const UString outerSecurityInfo = context.securityInfo;
    const std::vector<PROTECTED_RANGE> outerRanges = context.protectedRanges;
    const std::vector<PROTECTED_RANGE> outerIbbHashes = context.ibbHashes;
    bruteForceParseImageBodies(context, bruteForceState);
    bruteForceSearch(context, bruteForceState, root);
    context.imageState = outerState;
    context.securityInfo = outerSecurityInfo;
    context.protectedRanges = outerRanges;
    context.ibbHashes = outerIbbHashes;

    context.msgInfo(BruteForceMessages::ItemsFound,
                    usprintf("Brute-force search found %u items", bruteForceState.found));
    if (bruteForceState.stopped)
        context.msgWarning(BruteForceMessages::Stopped,
                           UString("Brute-force search was stopped before it searched all data"));
    return U_SUCCESS;
}

static void bruteForceSearch(ParserContext & context, BruteForceState & bruteForceState, const UModelIndex & root)
{
    TreeModel* model = context.model;
    // The raw-area scanner reports what it rejects, which says nothing about data that is no raw area, so it
    // runs in a parser of its own whose messages are dropped
    TreeModel scannerModel;
    ParserContext scanner(&scannerModel);

    // Each leaf is searched once, and the leaves of each find join the queue. Progress is in bytes of the leaves
    // searched out of those queued so far, as finds add leaves while the search goes on
    std::vector<UModelIndex> leaves;
    bruteForceJoinCutAreas(context, root);
    collectBruteForceLeaves(context, bruteForceState, root, leaves);
    for (size_t i = 0; i < leaves.size(); i++)
        bruteForceState.queued += model->bodySize(leaves[i]);
    for (size_t i = 0; i < leaves.size() && !bruteForceState.stopped; i++) {
        std::vector<UModelIndex> found;
        bruteForceSearchLeaf(context, bruteForceState, leaves[i], scanner, found);
        bruteForceParseImageBodies(context, bruteForceState);
        const size_t queued = leaves.size();
        for (size_t j = 0; j < found.size(); j++) {
            bruteForceJoinCutAreas(context, found[j]);
            collectBruteForceLeaves(context, bruteForceState, found[j], leaves);
        }
        for (size_t j = queued; j < leaves.size(); j++)
            bruteForceState.queued += model->bodySize(leaves[j]);
        bruteForceState.searched += model->bodySize(leaves[i]);
        (void)bruteForceGoesOn(bruteForceState, bruteForceState.searched);
    }
}

static void collectBruteForceLeaves(const ParserContext & context, const BruteForceState & bruteForceState,
                                    const UModelIndex & index, std::vector<UModelIndex> & leaves)
{
    const TreeModel* model = context.model;
    if (model->action(index) == Actions::Remove)
        return;
    if (bruteForceSearchable(context, bruteForceState, index))
        leaves.push_back(index);
    for (int i = 0; i < model->rowCount(index); i++)
        collectBruteForceLeaves(context, bruteForceState, model->index(i, 0, index), leaves);
}

// A leaf is searched when its body is data of unknown meaning, or data that can hold other structures, such as
// code. Leaves whose body a parser explained, such as microcode, ACPI tables and NVRAM, are not
static bool bruteForceSearchable(const ParserContext & context, const BruteForceState & bruteForceState,
                                 const UModelIndex & index)
{
    const TreeModel* model = context.model;
    if (!index.isValid()
        || model->rowCount(index) > 0
        || model->hasEmptyBody(index)
        || bruteForceState.gaps.count(index.internalPointer()) > 0)
        return false;

    // The rest of split data is searched as part of the whole
    SPLIT_ITEM_REST_RECORD restRecord = { };
    if (model->record(index, restRecord))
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
        case Types::MePartition:
        case Types::BpdtPartition:
        case Types::PspFile:
        case Types::IntelAcm:
        case Types::PpamModule:
        case Types::ExecutableImage: return true;
        case Types::Padding:         return subtype == Subtypes::DataPadding;
        case Types::Region:          return subtype != Subtypes::DescriptorRegion;
        case Types::Volume:          return subtype == Subtypes::UnknownVolume;
        case Types::CpdPartition:    return subtype == Subtypes::CodeCpdPartition;
        case Types::MeModule:        return subtype == Subtypes::CodeMeModule;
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

// An image found before, or a section that holds one. A Freeform section holds one when the normal parse took its
// body as an executable, which gave it the record of an executable section
static bool isExecutable(const ParserContext & context, const UModelIndex & index)
{
    const TreeModel* model = context.model;
    const UINT8 type = model->type(index);
    const UINT8 subtype = model->subtype(index);
    if (type != Types::Section)
        return type == Types::ExecutableImage;
    if (subtype == EFI_SECTION_FREEFORM_SUBTYPE_GUID)
        return !model->records(index, RecordKinds::Pe32ImageSection).empty();
    return subtype == EFI_SECTION_PE32
        || subtype == PHOENIX_SECTION_PE32
        || subtype == EFI_SECTION_PIC
        || subtype == EFI_SECTION_TE;
}

// An image at the start of an executable, or of a raw section or file, is that item's own, which the find or the
// normal parse already shows. Other sections, such as unknown ones or freeform ones without an executable, are
// data to the normal parse, so an image at their start is a find
static bool startsWithOwnImage(const ParserContext & context, const UModelIndex & leaf)
{
    const TreeModel* model = context.model;
    const UINT8 subtype = model->subtype(leaf);
    switch (model->type(leaf)) {
        case Types::File: return subtype == EFI_FV_FILETYPE_RAW || subtype == EFI_FV_FILETYPE_ALL;
        // The start of an executable that is split around the tables in it
        case Types::Padding: return leaf.row() == 0 && isExecutable(context, leaf.parent());
        case Types::Section: return subtype == EFI_SECTION_RAW || isExecutable(context, leaf);
        default:             return isExecutable(context, leaf);
    }
}

static void bruteForceSearchLeaf(ParserContext & context, BruteForceState & bruteForceState,
                                 const UModelIndex & leaf, ParserContext & scanner,
                                 std::vector<UModelIndex> & found)
{
    TreeModel* model = context.model;
    const UByteArray data = model->wholeBody(leaf);
    const UINT32 dataSize = (UINT32)data.size();
    const UINT32 headerSize = model->headerSize(leaf);
    BruteForceRawHit rawHit;

    BruteForceLeafIndex leafIndex;
    bruteForceIndexLeaf(data, leafIndex);
    leafIndex.ownImageAtStart = startsWithOwnImage(context, leaf);
    // Sections found take their header layout from the volume the leaf is in, as those of its files do, and the
    // one of FFS version 2 outside a volume
    if (!volumeFacts(context, leaf, leafIndex.facts)) {
        leafIndex.facts = VOLUME_RECORD();
        leafIndex.facts.ffsVersion = FFS_VERSION_2;
        leafIndex.facts.emptyByte = ERASED_BYTE;
    }
    // A UI section names the file it is in, but a find says nothing about the items above it, which keep the texts
    // the normal parse gave them
    const std::vector<ParserContext::AncestorText> ancestorTexts = context.saveAncestorTexts(leaf);
    bool anyFind = false;
    UINT32 gapOffset = 0;
    UINT32 offset = 0;
    UINT32 reported = 0;
    while (offset < dataSize) {
        // A stop ends the search of the leaf too, whose rest is padding after the finds before it
        if (bruteForceState.progress != NULL && offset - reported >= 0x10000) {
            reported = offset;
            if (!bruteForceGoesOn(bruteForceState, bruteForceState.searched + offset))
                break;
        }
        BruteForceFind find;
        if (!bruteForceDetectAt(scanner, data, offset, leafIndex, rawHit, find)) {
            offset++;
            continue;
        }

        // The data between finds becomes padding, so the leaf's children cover its body
        if (offset > gapOffset) {
            const UModelIndex gap =
                addPadding(model, headerSize + gapOffset, data.mid(gapOffset, offset - gapOffset), leaf);
            bruteForceState.gaps.insert(gap.internalPointer());
        }
        bruteForceAddFind(context, bruteForceState, leaf, find, found);
        anyFind = true;
        offset = gapOffset = offset + find.size;
    }
    if (anyFind && dataSize > gapOffset) {
        const UModelIndex gap = addPadding(model, headerSize + gapOffset, data.mid(gapOffset), leaf);
        bruteForceState.gaps.insert(gap.internalPointer());
    }
    scanner.clearMessages();
    bruteForceState.work.resize(BfDetectorCount, 0);
    for (UINT8 detector = 0; detector < BfDetectorCount; detector++) {
        // A detector stopped by the budget used all of it, as the charge that stopped it isn't taken
        const UINT64 budget = (UINT64)dataSize * BRUTE_FORCE_WORK_FACTOR;
        const UINT64 used =
            leafIndex.workOutAt[detector] != UINT32_MAX ? budget : budget - leafIndex.work[detector];
        if (dataSize > 0)
            bruteForceState.work[detector] =
                std::max(bruteForceState.work[detector], (UINT32)(used * BRUTE_FORCE_WORK_SCALE / dataSize));
        if (leafIndex.workOutAt[detector] != UINT32_MAX)
            context.msgWarning(
                BruteForceMessages::DetectorStopped,
                usprintf("Brute-force search stopped looking for %s at offset %Xh, after parsing candidates "
                         "over %u times the size of the data",
                         bruteForceDetectorName(detector), headerSize + leafIndex.workOutAt[detector],
                         BRUTE_FORCE_WORK_FACTOR),
                leaf);
    }
    if (anyFind)
        context.restoreAncestorTexts(ancestorTexts);
}

// The kinds of candidate that may start at an offset of a leaf, from the first bytes each detector checks, found
// in one pass over the leaf. The search calls only the detectors of the kinds marked at an offset, which still
// check the candidate in full, as calling each of them at every offset would take most of the search's time
enum BruteForceStart {
    BfStartSignature = 0x01,
    BfStartAcpiTable = 0x02,
    BfStartExecutable = 0x04,
    BfStartFileHeader = 0x08,
    BfStartSections = 0x10
};

// Running byte sums of data, from which the 8-bit sum of any range of it takes one subtraction. The sum is kept
// in a local, as the compiler must read it back from the vector otherwise: a byte store may change any byte
static void runningSums(const UByteArray & data, std::vector<UINT8> & sums)
{
    const size_t size = (size_t)data.size();
    sums.resize(size + 1);
    const UINT8* bytes = reinterpret_cast<const UINT8*>(data.constData());
    UINT8 sum = 0;
    sums[0] = sum;
    for (size_t i = 0; i < size; i++) {
        sum = (UINT8)(sum + bytes[i]);
        sums[i + 1] = sum;
    }
}

// A file type is a standard or an OEM one, and a state has the header and the data valid, for either erase
// polarity. These two bytes rule out most offsets of data, before anything else is read
static bool ffsFileTypeValid(const UINT8 type)
{
    const bool standard = type >= EFI_FV_FILETYPE_RAW && type <= EFI_FV_FILETYPE_MM_CORE_STANDALONE;
    const bool oem = type >= EFI_FV_FILETYPE_OEM_MIN && type <= EFI_FV_FILETYPE_OEM_MAX;
    return standard || oem || type == EFI_FV_FILETYPE_PAD;
}

static bool ffsFileStateValid(const UINT8 state)
{
    const UINT8 bits = (state & EFI_FILE_ERASE_POLARITY) ? (UINT8)~state : state;
    return (bits & ~(EFI_FILE_HEADER_CONSTRUCTION | EFI_FILE_MARKED_FOR_UPDATE))
        == (EFI_FILE_HEADER_VALID | EFI_FILE_DATA_VALID);
}

// An FFS file header outside a volume counts when its checksums are valid, its type is a standard or OEM one,
// its state has the header and data valid for either erase polarity, and the file fits in the data. The data
// checksum comes from the running sums, as checking each candidate's body would take quadratic time
static bool ffsFileAt(const UByteArray & data, const std::vector<UINT8> & sums, const UINT32 offset, UINT32 & size,
                      bool & large, UINT8 & emptyByte)
{
    const ByteReader reader(data);
    EFI_FFS_FILE_HEADER header;
    if (!reader.read(offset, header))
        return false;
    if (!ffsFileTypeValid(header.Type) || !ffsFileStateValid(header.State))
        return false;

    const bool largeFile = (header.Attributes & FFS_ATTRIB_LARGE_FILE) != 0;
    UINT32 headerSize = sizeof(EFI_FFS_FILE_HEADER);
    UINT64 fileSize = uint24ToUint32(header.Size);
    if (largeFile) {
        EFI_FFS_FILE_HEADER2 header2;
        if (!reader.read(offset, header2))
            return false;
        headerSize = sizeof(EFI_FFS_FILE_HEADER2);
        fileSize = header2.ExtendedSize;
    }
    if (fileSize < headerSize || fileSize > (UINT64)data.size() - offset)
        return false;

    // The header checksum leaves out both checksums and the state, as the file header parser does
    const UINT8 headerSum = (UINT8)(sums[offset + headerSize]
                                    - sums[offset]
                                    - header.IntegrityCheck.Checksum.Header
                                    - header.IntegrityCheck.Checksum.File
                                    - header.State);
    if ((UINT8)(header.IntegrityCheck.Checksum.Header + headerSum) != 0)
        return false;
    const UINT8 bodySum = (UINT8)(sums[offset + (UINT32)fileSize] - sums[offset + headerSize]);
    // A file without a checksum of its data has a fixed value in its place
    bool bodyValid = header.IntegrityCheck.Checksum.File == FFS_FIXED_CHECKSUM2;
    if (header.Attributes & FFS_ATTRIB_CHECKSUM)
        bodyValid = (UINT8)(header.IntegrityCheck.Checksum.File + bodySum) == 0;
    if (!bodyValid)
        return false;

    size = (UINT32)fileSize;
    large = largeFile;
    emptyByte = (header.State & EFI_FILE_ERASE_POLARITY) ? ERASED_BYTE : 0x00;
    return true;
}

// Files in a volume follow each other at 8-byte boundaries, and some capsules pack them at 4-byte ones, so a run
// goes on at the next of either where a file of the same erase polarity starts. The steps count from the run's
// first file, which was on one in its volume, as the data around a copied run can start anywhere. Its facts
// stand in for those of the volume the files would be in: FFS version 3 when one of them is a large file
static bool ffsRunAt(const UByteArray & data, const std::vector<UINT8> & sums, const UINT32 offset,
                     std::vector<std::pair<UINT32, UINT32>> & files, VOLUME_RECORD & facts)
{
    UINT32 size;
    bool large;
    UINT8 emptyByte;
    if (!ffsFileAt(data, sums, offset, size, large, emptyByte))
        return false;
    facts = VOLUME_RECORD();
    facts.alignment = 8;
    facts.ffsVersion = FFS_VERSION_2;
    facts.emptyByte = emptyByte;
    facts.revision = 2;
    facts.isWeakAligned = TRUE;
    files.clear();
    UINT32 at = offset;
    for (;;) {
        files.push_back(std::make_pair(at, size));
        if (large)
            facts.ffsVersion = FFS_VERSION_3;
        const UINT64 end = (UINT64)at + size - offset;
        const UINT64 next[2] = { offset + ((end + 7) & ~(UINT64)7), offset + ((end + 3) & ~(UINT64)3) };
        bool found = false;
        for (int i = 0; i < 2 && !found; i++) {
            UINT8 nextEmptyByte;
            if (next[i] < (UINT64)data.size()
                && ffsFileAt(data, sums, (UINT32)next[i], size, large, nextEmptyByte)
                && nextEmptyByte == emptyByte) {
                at = (UINT32)next[i];
                found = true;
            }
        }
        if (!found)
            return true;
    }
}

// Whether a signature, or its first bytes, is at an offset of data, for the structures that start at or near one
static bool signatureAt(const UByteArray & data, const UINT64 offset, const LE_UINT32 signature,
                        const UINT32 size = sizeof(UINT32))
{
    return offset + size <= (UINT64)data.size() && std::memcmp(data.constData() + offset, &signature, size) == 0;
}

// An FPT follows a ROM bypass vector of 10h bytes when its header checksum covers them (header length 30h) or when
// they are zero, as in ME regions; FPT 2.1 headers have none. A table starts at the vector when it has one
static bool fptStoreStartsAt(const UByteArray & data, const UINT32 offset)
{
    for (UINT32 vector = 0; vector <= ME_ROM_BYPASS_VECTOR_SIZE; vector += ME_ROM_BYPASS_VECTOR_SIZE) {
        const UINT64 signatureOffset = (UINT64)offset + vector;
        if (!signatureAt(data, signatureOffset, FPT_HEADER_SIGNATURE))
            continue;
        FPT_HEADER header;
        const bool roomForVector = signatureOffset >= ME_ROM_BYPASS_VECTOR_SIZE;
        const bool readable = roomForVector && ByteReader(data).read(signatureOffset, header);
        const bool lengthHoldsVector =
            readable && header.HeaderLength == ME_ROM_BYPASS_VECTOR_SIZE + sizeof(FPT_HEADER);
        const bool zerosInFront = roomForVector
            && data.mid((int)(signatureOffset - ME_ROM_BYPASS_VECTOR_SIZE), ME_ROM_BYPASS_VECTOR_SIZE)
                == UByteArray(ME_ROM_BYPASS_VECTOR_SIZE, '\x00');
        const bool hasVector =
            readable && header.HeaderVersion != FPT_HEADER_VERSION_21 && (lengthHoldsVector || zerosInFront);
        if (hasVector == (vector > 0))
            return true;
    }
    return false;
}

// The bytes past an FPT's start that its header, entries and partitions reach, or 0 when its parser rejects the
// header, which is all of the data the parser reads. Entries it skips count too, so it is an upper bound
static UINT64 fptStoreExtent(const UByteArray & data, const UINT32 offset)
{
    const ByteReader reader(data);
    const UINT32 vectorSize = signatureAt(data, offset, FPT_HEADER_SIGNATURE) ? 0 : ME_ROM_BYPASS_VECTOR_SIZE;
    const UINT64 headerOffset = (UINT64)offset + vectorSize;
    FPT_HEADER header;
    if (!reader.read(headerOffset, header) || header.NumEntries >= 0x100)
        return 0;
    const UINT64 entriesOffset = headerOffset + sizeof(FPT_HEADER);
    UINT64 extent = entriesOffset - offset + (UINT64)header.NumEntries * sizeof(FPT_HEADER_ENTRY) + 1;
    for (UINT32 i = 0; i < header.NumEntries; i++) {
        FPT_HEADER_ENTRY entry;
        if (!reader.read(entriesOffset + (UINT64)i * sizeof(entry), entry))
            return 0;
        extent = std::max(extent, (UINT64)entry.Offset + entry.Size);
    }
    return extent;
}

// The same for a CPD, whose entries the parser reads only when all of them are in the data
static UINT64 cpdStoreExtent(const UByteArray & data, const UINT32 offset)
{
    const ByteReader reader(data);
    CPD_REV1_HEADER header;
    if (!reader.read(offset, header) || (header.HeaderVersion != 1 && header.HeaderVersion != 2))
        return 0;
    const UINT64 headerSize = header.HeaderVersion == 2 ? sizeof(CPD_REV2_HEADER) : sizeof(CPD_REV1_HEADER);
    UINT64 extent = headerSize + (UINT64)header.NumEntries * sizeof(CPD_ENTRY);
    if (extent > (UINT64)data.size() - offset)
        return 0;
    for (UINT32 i = 0; i < header.NumEntries; i++) {
        CPD_ENTRY entry;
        if (!reader.read((UINT64)offset + headerSize + (UINT64)i * sizeof(entry), entry))
            return 0;
        extent = std::max(extent, (UINT64)entry.Offset.Offset + entry.Length);
    }
    return extent;
}

// The bytes of an ME image that starts at the offset, or 0. The last ones can be missing
static UINT32 meImageExtent(const UByteArray & data, const UINT32 offset)
{
    UINT64 extent = 0;
    if (fptStoreStartsAt(data, offset))
        extent = fptStoreExtent(data, offset);
    else if (signatureAt(data, offset, CPD_SIGNATURE))
        extent = cpdStoreExtent(data, offset);
    return (UINT32)std::min(extent, (UINT64)data.size() - offset);
}

// Whether a file or an ME image starts before one of the places, which are in offset order, and ends behind it, or
// the link of an NVAR entry leads past it
static bool bruteForceCutAt(const UByteArray & data, const std::vector<UINT32> & places)
{
    const ByteReader reader(data);
    std::vector<UINT8> sums;
    runningSums(data, sums);
    UINT32 offset = 0;
    for (size_t i = 0; i < places.size(); i++) {
        for (; offset < places[i]; offset++) {
            UINT32 size = 0;
            bool large;
            UINT8 emptyByte;
            NVAR_ENTRY_HEADER entry;
            if (signatureAt(data, offset, NVRAM_NVAR_ENTRY_SIGNATURE)) {
                if (reader.read(offset, entry)
                    && entry.Next != NVRAM_NVAR_NO_NEXT_ENTRY
                    && reader.fits(offset, entry.Next))
                    size = entry.Next;
            }
            else if (!ffsFileAt(data, sums, offset, size, large, emptyByte)) {
                size = meImageExtent(data, offset);
            }
            if (size > places[i] - offset)
                return true;
        }
    }
    return false;
}

// Whether the normal parse takes items of the type out of the middle of a raw area
static bool cutsRawArea(const UINT8 type)
{
    switch (type) {
        case Types::Picture:
        case Types::OptionRom:
        case Types::VideoBiosTable:
        case Types::AmiMicrocodeTable:
        case Types::AsusBackupStore:
        case Types::DellRecordTable:
        case Types::DellSistBlock:
        case Types::DellWlanFirmware:
        case Types::FujitsuPackedData:
        case Types::AbsoluteAgent:
        case Types::HpBootBlock:
        case Types::HpSignaturePage:
        case Types::HpCopyTable:
        case Types::HpFlashLog:
        case Types::HpHashTable:
        case Types::HpHashTableSignature:
        case Types::HpVersionBlock:
        case Types::LenovoVpd:
        case Types::SonyPicture:
        case Types::InsydeBlock:
        case Types::InsydeDmiStore:
        case Types::InsydeStoredFile:
        case Types::InsydeSoftwareList:
        case Types::InsydeVersionTable:
        case Types::PcdDatabase:
        case Types::FspInfoHeader:
        case Types::FspSettings:
        case Types::BiosGuardScript:
        case Types::ImageDescriptor:
        case Types::AmiFirmwareId:
        case Types::AmiDmiStore:
        case Types::BiosId:
        case Types::VssStore:
        case Types::Vss2Store:
        case Types::FdcStore:
        case Types::DellDvarStore:
        case Types::PowerUnitFirmware:
        case Types::CorebootFlashMap:
        case Types::CbfsFileSystem:
        case Types::VbootBlock:
        case Types::VbootGbb:
        case Types::QualcommImage:
        case Types::CorebootArchive:
        case Types::Sound:
        case Types::DellVolumeHashTable:
        case Types::LenovoTcpaBlock:
        case Types::SurfaceRegionList:    return true;
        default:                          return false;
    }
}

// The normal parse takes pictures, option ROMs, variable stores and vendor data wherever they are in a raw area,
// with padding around them. That cuts files, ME images and NVAR stores which only the search finds. Where there is
// one, the normal items stay, marked for removal, and one padding with all their data follows them for the search
static void bruteForceJoinCutAreas(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    if (model->action(index) == Actions::Remove)
        return;
    for (int row = 0; row < model->rowCount(index); row++)
        bruteForceJoinCutAreas(context, model->index(row, 0, index));

    int first = 0;
    while (first < model->rowCount(index)) {
        std::vector<UINT32> places;
        const UINT32 start = model->offset(model->index(first, 0, index));
        UINT32 end = start;
        int row = first;
        for (; row < model->rowCount(index); row++) {
            const UModelIndex child = model->index(row, 0, index);
            const UINT8 type = model->type(child);
            const bool data = cutsRawArea(type);
            if ((!data && type != Types::Padding) || model->action(child) == Actions::Remove)
                break;
            if (data)
                places.push_back(model->offset(child) - start);
            end = model->offset(child) + model->fullSize(child);
        }
        UByteArray area;
        if (!places.empty())
            area = model->wholeBody(index).mid(start - model->headerSize(index), end - start);
        if (!places.empty() && bruteForceCutAt(area, places)) {
            const UModelIndex last = model->index(row - 1, 0, index);
            model->addItem(start, Types::Padding, getPaddingType(area), UString("Padding"), UString(), UString(),
                           UByteArray(), area, UByteArray(), last, CREATE_MODE_AFTER);
            for (int i = first; i < row; i++)
                model->setAction(model->index(i, 0, index), Actions::Remove);
            row++;
        }
        first = std::max(row, first + 1);
    }
}

std::vector<std::pair<UString, UINT32>> bruteForceWorkByDetector(const BruteForceState & bruteForceState)
{
    std::vector<std::pair<UString, UINT32>> out;
    for (size_t detector = 0; detector < bruteForceState.work.size(); detector++)
        out.push_back(
            std::make_pair(UString(bruteForceDetectorName((UINT8)detector)), bruteForceState.work[detector]));
    return out;
}

static bool bruteForceSpend(BruteForceLeafIndex & leafIndex, const UINT8 detector, const UINT32 offset,
                            const UINT64 bytes)
{
    if (leafIndex.workOutAt[detector] != UINT32_MAX)
        return false;
    if (bytes > leafIndex.work[detector]) {
        leafIndex.workOutAt[detector] = offset;
        return false;
    }
    leafIndex.work[detector] -= bytes;
    return true;
}

static const char* bruteForceDetectorName(const UINT8 detector)
{
    switch (detector) {
        case BfRawAreaItem: return "volumes and stores";
        case BfIntelImage:  return "Intel images";
        case BfAmdImage:    return "AMD images";
        case BfFptStore:    return "FPT partition tables";
        case BfCpdStore:    return "CPD partition tables";
        case BfNvarStore:   return "NVAR stores";
        case BfAcpiTable:   return "ACPI tables";
        case BfExecutable:  return "PE and TE images";
        case BfFfsFiles:    return "FFS files";
        case BfSections:    return "sections";
    }
    return "items";
}

// The section types files hold, of which a run of sections is made
static bool bruteForceSectionTypeKnown(const UINT8 type)
{
    switch (type) {
        case EFI_SECTION_COMPRESSION:
        case EFI_SECTION_GUID_DEFINED:
        case EFI_SECTION_DISPOSABLE:
        case EFI_SECTION_PE32:
        case EFI_SECTION_PIC:
        case EFI_SECTION_TE:
        case EFI_SECTION_DXE_DEPEX:
        case EFI_SECTION_VERSION:
        case EFI_SECTION_USER_INTERFACE:
        case EFI_SECTION_COMPATIBILITY16:
        case EFI_SECTION_FIRMWARE_VOLUME_IMAGE:
        case EFI_SECTION_FREEFORM_SUBTYPE_GUID:
        case EFI_SECTION_RAW:
        case EFI_SECTION_PEI_DEPEX:
        case EFI_SECTION_MM_DEPEX:
        case PHOENIX_SECTION_POSTCODE:
        case INSYDE_SECTION_POSTCODE:           return true;
    }
    return false;
}

static void bruteForceIndexLeaf(const UByteArray & data, BruteForceLeafIndex & leafIndex)
{
    runningSums(data, leafIndex.sums);
    for (UINT8 detector = 0; detector < BfDetectorCount; detector++) {
        leafIndex.work[detector] = (UINT64)data.size() * BRUTE_FORCE_WORK_FACTOR;
        leafIndex.workOutAt[detector] = UINT32_MAX;
    }

    // What each byte value can be in the first bytes of a candidate, from the checks the detectors make. The pass
    // looks the bytes up and combines the answers with & instead of comparing them, as on most data the branches
    // of the comparisons go either way at random. The last kind is the first byte of an image or store signature
    enum {
        ByteAcpi = 0x01,
        ByteFileType = 0x02,
        ByteFileState = 0x04,
        ByteSectionType = 0x08,
        ByteSignature = 0x10
    };
    UINT8 kinds[256];
    for (int value = 0; value < 256; value++) {
        UINT8 kind = 0;
        if (acpiSignatureCharValid((CHAR8)value))
            kind |= ByteAcpi;
        if (ffsFileTypeValid((UINT8)value))
            kind |= ByteFileType;
        if (ffsFileStateValid((UINT8)value))
            kind |= ByteFileState;
        if (bruteForceSectionTypeKnown((UINT8)value))
            kind |= ByteSectionType;
        kinds[value] = kind;
    }
    const UINT32 signatures[] = { FLASH_DESCRIPTOR_SIGNATURE, AMD_EMBEDDED_FIRMWARE_SIGNATURE,
                                  FPT_HEADER_SIGNATURE, CPD_SIGNATURE, NVRAM_NVAR_ENTRY_SIGNATURE };
    for (size_t i = 0; i < sizeof(signatures) / sizeof(signatures[0]); i++)
        kinds[(UINT8)signatures[i]] |= ByteSignature; // The lowest byte comes first in the data

    // The signature of an image or store marks the offset its structure would start at, which lies before it when
    // the signature isn't the structure's first field. Other kinds are marked by their own first bytes: two for
    // images, four for ACPI tables, the type and state of a file and the type of a section
    const UINT64 size = (UINT64)data.size();
    const UINT8* bytes = reinterpret_cast<const UINT8*>(data.constData());
    std::vector<UINT8> & starts = leafIndex.starts;
    starts.assign((size_t)size, 0);
    for (UINT64 at = 0; at < size; at++) {
        UINT8 marks = 0;
        if (at + sizeof(EFI_ACPI_DESCRIPTION_HEADER) <= size) {
            UINT8 acpi = ByteAcpi;
            for (UINT64 i = 0; i < sizeof(UINT32); i++)
                acpi &= kinds[bytes[at + i]];
            if (acpi)
                marks |= BfStartAcpiTable;
        }
        if (signatureAt(data, at, EFI_IMAGE_DOS_SIGNATURE, sizeof(UINT16))
            || signatureAt(data, at, EFI_IMAGE_TE_SIGNATURE, sizeof(UINT16)))
            marks |= BfStartExecutable;
        if (at + sizeof(EFI_FFS_FILE_HEADER) <= size) {
            const bool typeValid = (kinds[bytes[at + offsetof(EFI_FFS_FILE_HEADER, Type)]] & ByteFileType) != 0;
            const bool stateValid = (kinds[bytes[at + offsetof(EFI_FFS_FILE_HEADER, State)]] & ByteFileState) != 0;
            if (typeValid & stateValid)
                marks |= BfStartFileHeader;
        }
        if (at + sizeof(EFI_COMMON_SECTION_HEADER) <= size
            && (kinds[bytes[at + offsetof(EFI_COMMON_SECTION_HEADER, Type)]] & ByteSectionType))
            marks |= BfStartSections;
        starts[(size_t)at] |= marks;

        LE_UINT32 signature;
        if (at + sizeof(signature) > size || !(kinds[bytes[at]] & ByteSignature))
            continue;
        std::memcpy(&signature, bytes + at, sizeof(signature));
        switch (signature) {
            case FLASH_DESCRIPTOR_SIGNATURE:
                if (at >= offsetof(FLASH_DESCRIPTOR_HEADER, Signature))
                    starts[(size_t)(at - offsetof(FLASH_DESCRIPTOR_HEADER, Signature))] |= BfStartSignature;
                break;
            case AMD_EMBEDDED_FIRMWARE_SIGNATURE:
                for (size_t i = 0; i < sizeof(amdEfsOffsets) / sizeof(amdEfsOffsets[0]); i++) {
                    if (at >= amdEfsOffsets[i])
                        starts[(size_t)(at - amdEfsOffsets[i])] |= BfStartSignature;
                }
                break;
            // A partition table may start at the ROM bypass vector before its signature
            case FPT_HEADER_SIGNATURE:
                starts[(size_t)at] |= BfStartSignature;
                if (at >= ME_ROM_BYPASS_VECTOR_SIZE)
                    starts[(size_t)(at - ME_ROM_BYPASS_VECTOR_SIZE)] |= BfStartSignature;
                break;
            case CPD_SIGNATURE:
            case NVRAM_NVAR_ENTRY_SIGNATURE: starts[(size_t)at] |= BfStartSignature; break;
        }
    }
    leafIndex.noSections.assign((size_t)size, false);
}

// The detectors are tried at each offset in order, and the first that accepts a candidate starting there wins.
// Those of the kinds the leaf's index rules out at the offset aren't called
static bool bruteForceDetectAt(ParserContext & scanner, const UByteArray & data, const UINT32 offset,
                               BruteForceLeafIndex & leafIndex, BruteForceRawHit & rawHit, BruteForceFind & find)
{
    const UINT8 starts = leafIndex.starts[offset];
    // A flash image holds volumes and stores the raw-area scanner would find on their own
    if (starts & BfStartSignature) {
        if (bruteForceIntelImageAt(data, offset, leafIndex, find)
            || bruteForceAmdImageAt(data, offset, leafIndex, find))
            return true;
        if (bruteForceMeStoreAt(BfFptStore, data, offset, leafIndex, find)
            || bruteForceMeStoreAt(BfCpdStore, data, offset, leafIndex, find)
            || bruteForceNvarStoreAt(data, offset, leafIndex, find))
            return true;
    }
    // The next item the raw-area scanner found lies ahead until the search gets to it
    if ((!rawHit.valid || rawHit.item.offset <= offset)
        && bruteForceRawAreaItemAt(scanner, data, offset, leafIndex, rawHit, find))
        return true;

    // ACPI tables, images, files and sections outside volumes, which no parser looks for, come last, as they have
    // no signature or a short one. Sections have the weakest headers of all
    if ((starts & BfStartAcpiTable) && bruteForceAcpiTableAt(data, leafIndex.sums, offset, find))
        return true;
    if ((starts & BfStartExecutable) && bruteForceExecutableAt(data, offset, leafIndex, find))
        return true;
    std::vector<std::pair<UINT32, UINT32>> files;
    VOLUME_RECORD facts;
    if ((starts & BfStartFileHeader) && ffsRunAt(data, leafIndex.sums, offset, files, facts)) {
        find.detector = BfFfsFiles;
        find.offset = offset;
        find.size = files.back().first + files.back().second - offset;
        find.cutSize = 0;
        return true;
    }
    return (starts & BfStartSections) && bruteForceSectionsAt(data, offset, leafIndex, find);
}

static bool bruteForceRawAreaItemAt(ParserContext & scanner, const UByteArray & data, const UINT32 offset,
                                    BruteForceLeafIndex & leafIndex, BruteForceRawHit & rawHit,
                                    BruteForceFind & find)
{
    // The raw-area scanner reports the next item from where it starts, which stays the next one until the search
    // passes it; a candidate its parser rejects is passed, and the scanner goes on from the byte after it
    const UINT32 dataSize = (UINT32)data.size();
    if (!rawHit.valid || rawHit.item.offset < offset) {
        rawHit.valid = true;
        RawAreaSearch search(scanner, data);
        search.coveredEnd = rawHit.coveredEnd;
        if (findNextRawAreaItem(scanner, search, offset, rawHit.item) != U_SUCCESS)
            rawHit.item.offset = UINT32_MAX;
        rawHit.coveredEnd = search.coveredEnd;
    }
    if (rawHit.item.offset != offset || rawHit.item.size == 0)
        return false;

    // A volume may run past the end of the leaf, which then holds the part of it that is there
    const bool cut = rawHit.item.size > dataSize - offset;
    if (cut && rawHit.item.type != Types::Volume)
        return false;
    find.detector = BfRawAreaItem;
    find.offset = offset;
    find.size = cut ? dataSize - offset : rawHit.item.size;
    find.cutSize = rawHit.item.size - find.size;
    return bruteForceSpend(leafIndex, BfRawAreaItem, offset, find.size)
        && bruteForceRawItemValid(scanner, data.mid(offset, find.size), rawHit.item);
}

// A candidate counts only when its parser accepts it, so it is parsed in a scratch tree first, and one that
// is rejected adds nothing to the tree, not even padding with a message
static bool bruteForceRawItemValid(ParserContext & scanner, const UByteArray & candidate, const RawAreaItem & hit)
{
    // The raw-area parser parses the find on its own, where the scanner must find the same item first
    RawAreaSearch search(scanner, candidate);
    RawAreaItem item;
    if (findNextRawAreaItem(scanner, search, 0, item) != U_SUCCESS
        || item.type != hit.type
        || item.offset != 0
        || item.size != hit.size)
        return false;

    TreeModel scratchModel;
    ParserContext scratchParser(&scratchModel);
    // A volume's header is all its parser checks before it adds the volume. Drivers carry header templates
    // they fill in at run time, and encrypted data holds headers by chance, so the checksum must be valid too
    if (hit.type == Types::Volume) {
        // Of a cut volume only the header can be checked, so its block map must agree with its length too
        const bool cut = (UINT32)candidate.size() < hit.size;
        if (cut && hit.alternativeSize != hit.size)
            return false;
        UModelIndex volumeIndex;
        EFI_FIRMWARE_VOLUME_HEADER header;
        if (parseVolumeHeader(scratchParser, candidate, 0, UModelIndex(), volumeIndex) != U_SUCCESS
            || !ByteReader(candidate).read(0, header)
            || calculateChecksum16(reinterpret_cast<const UINT16*>(candidate.constData()), header.HeaderLength)
                != 0)
            return false;
        if (!cut)
            return true;

        // Drivers and files keep copies of volume headers without the volume, so a cut volume counts only
        // when the part that is there holds a file or a store
        (void)parseVolumeBody(scratchParser, volumeIndex);
        for (int row = 0; row < scratchModel.rowCount(volumeIndex); row++) {
            const UINT8 type = scratchModel.type(scratchModel.index(row, 0, volumeIndex));
            if (type != Types::Padding && type != Types::FreeSpace)
                return true;
        }
        return false;
    }
    const UModelIndex area = scratchModel.addItem(0, Types::Padding, Subtypes::DataPadding, UString(), UString(),
                                                  UString(), UByteArray(), candidate, UByteArray(), UModelIndex());
    (void)parseRawArea(scratchParser, area);
    const UModelIndex first = scratchModel.index(0, 0, area);
    return first.isValid() && scratchModel.type(first) != Types::Padding;
}

static void bruteForceAddFind(ParserContext & context, BruteForceState & bruteForceState, const UModelIndex & leaf,
                              const BruteForceFind & find, std::vector<UModelIndex> & found)
{
    TreeModel* model = context.model;
    // The raw-area parser over exactly the find parses it the way it parses the same item in a raw area
    const int firstRow = model->rowCount(leaf);
    if (find.detector == BfIntelImage || find.detector == BfAmdImage) {
        UModelIndex imageIndex;
        const NestedImageKind kind = find.detector == BfAmdImage ? NestedAmdImage : NestedIntelImage;
        (void)parseNestedImage(context, kind, model->wholeBody(leaf).mid(find.offset, find.size),
                               model->headerSize(leaf) + find.offset, leaf, imageIndex);
        if (imageIndex.isValid())
            context.bruteForceImages.insert(imageIndex.internalPointer());
    }
    else if (find.detector == BfFptStore || find.detector == BfCpdStore) {
        UModelIndex storeIndex;
        bool checksumValid;
        const UByteArray store = model->wholeBody(leaf).mid(find.offset, find.size);
        const UINT32 localOffset = model->headerSize(leaf) + find.offset;
        if (find.detector == BfFptStore)
            (void)parseFptStore(context, store, localOffset, leaf, storeIndex, checksumValid);
        else
            (void)parseCpdRegion(context, store, localOffset, leaf, storeIndex);
    }
    else if (find.detector == BfNvarStore) {
        (void)parseNvarStore(context, leaf, find.offset, find.size);
    }
    else if (find.detector == BfAcpiTable) {
        UModelIndex tableIndex;
        (void)parseAcpiTable(context, model->wholeBody(leaf).mid(find.offset, find.size),
                             model->headerSize(leaf) + find.offset, leaf, tableIndex);
    }
    else if (find.detector == BfExecutable) {
        bruteForceAddExecutable(context, leaf, find);
    }
    else if (find.detector == BfFfsFiles) {
        bruteForceAddFfsRun(context, leaf, find);
    }
    else if (find.detector == BfSections) {
        (void)parseSections(context, model->wholeBody(leaf).mid(find.offset, find.size), leaf, false, find.offset);
    }
    else if (find.cutSize > 0) {
        bruteForceAddCutVolume(context, leaf, find);
    }
    else {
        (void)parseRawArea(context, leaf, find.offset, find.size);
    }

    // A parser that added nothing leaves the bytes to padding, so the leaf's children still cover its body
    if (model->rowCount(leaf) == firstRow) {
        const UByteArray bytes = model->wholeBody(leaf).mid(find.offset, find.size);
        const UModelIndex gap = addPadding(model, model->headerSize(leaf) + find.offset, bytes, leaf);
        bruteForceState.gaps.insert(gap.internalPointer());
        return;
    }

    for (int row = firstRow; row < model->rowCount(leaf); row++) {
        const UModelIndex index = model->index(row, 0, leaf);
        if (model->type(index) == Types::Padding) {
            bruteForceState.gaps.insert(index.internalPointer());
            continue;
        }
        bruteForceRecordFind(context, bruteForceState, index);
        found.push_back(index);
    }
}

// The raw-area parser takes a volume cut short only when the cut is in its free space. In data the brute-force
// search goes through, where any structure can end at the end of the leaf, the volume is parsed as far as it goes
static void bruteForceAddCutVolume(ParserContext & context, const UModelIndex & leaf, const BruteForceFind & find)
{
    TreeModel* model = context.model;
    UModelIndex volumeIndex;
    const UByteArray volume = model->wholeBody(leaf).mid(find.offset, find.size);
    if (parseVolumeHeader(context, volume, model->headerSize(leaf) + find.offset, leaf, volumeIndex) != U_SUCCESS)
        return;

    context.msgError(
        BruteForceMessages::VolumeCutShort,
        usprintf("Volume size stored in header %Xh is cut short by %Xh bytes at the end of the data searched",
                 find.size + find.cutSize, find.cutSize),
        volumeIndex);
    VOLUME_CUT_RECORD cutRecord = { };
    cutRecord.cutSize = find.cutSize;
    model->addRecord(volumeIndex, cutRecord);
    (void)parseVolumeBody(context, volumeIndex);
}

// The raw file and section bodies the normal parse saw are tried as images, those in finds too, before the
// leaves below them are queued. An image parsed adds bodies of its own to the list, which the loop then reaches
static void bruteForceParseImageBodies(ParserContext & context, BruteForceState & bruteForceState)
{
    TreeModel* model = context.model;
    for (; bruteForceState.imageBodiesTried < context.bruteForceImageBodies.size() && !bruteForceState.stopped;
         bruteForceState.imageBodiesTried++) {
        const UModelIndex stored = context.bruteForceImageBodies[bruteForceState.imageBodiesTried];
        const UModelIndex index = model->updatedIndex(&stored);
        UModelIndex imageIndex;
        if (!bruteForceRemoved(context, index))
            (void)bruteForceParseBodyAsImage(context, bruteForceState, index, imageIndex);
    }
}

// An item is removed when it or an item above it is marked for removal
static bool bruteForceRemoved(const ParserContext & context, const UModelIndex & index)
{
    const TreeModel* model = context.model;
    for (UModelIndex current = index; current.isValid(); current = current.parent()) {
        if (model->action(current) == Actions::Remove)
            return true;
    }
    return false;
}

// A flash image in a raw file or section spans the volumes and stores the raw-area parser split it into, so
// brute-force mode parses such a body as an Intel and then an AMD image after the normal parse. The normal items
// of the body stay, marked for removal, and the image follows them. It is parsed only when a scratch parser
// accepts it, as an image parser that fails can leave its image in the tree
static USTATUS bruteForceParseBodyAsImage(ParserContext & context, BruteForceState & bruteForceState,
                                          const UModelIndex & index, UModelIndex & imageIndex)
{
    TreeModel* model = context.model;
    imageIndex = UModelIndex();
    const UByteArray body = model->body(index);
    const int normalRows = model->rowCount(index);
    const std::vector<ParserContext::AncestorText> ancestorTexts = context.saveAncestorTexts(index);
    for (int vendor = 0; vendor < 2; vendor++) {
        TreeModel scratchModel;
        ParserContext scratchParser(&scratchModel);
        UModelIndex scratchIndex;
        USTATUS scratchResult = U_SUCCESS;
        if (vendor == 0)
            scratchResult = parseIntelImage(scratchParser, body, 0, UModelIndex(), scratchIndex);
        else
            scratchResult = parseAMDImage(scratchParser, body, 0, UModelIndex(), scratchIndex, true);
        if (scratchResult != U_SUCCESS || scratchParser.imageState.intelImageIsCut)
            continue;

        const NestedImageKind kind = vendor == 1 ? NestedAmdImage : NestedIntelImage;
        const USTATUS result = parseNestedImage(context, kind, body, model->headerSize(index), index, imageIndex);
        if (!imageIndex.isValid())
            return result;
        for (int row = 0; row < normalRows; row++)
            model->setAction(model->index(row, 0, index), Actions::Remove);
        context.restoreAncestorTexts(ancestorTexts);
        if (result != U_SUCCESS)
            context.msgError(BruteForceMessages::ImageParsingFailed,
                             UString("Image parsing failed with error ")
                                 + errorCodeToUString(result)
                                 + UString(" after the image was added"),
                             imageIndex);
        bruteForceRecordFind(context, bruteForceState, imageIndex);
        return U_SUCCESS;
    }
    return U_ITEM_NOT_FOUND;
}

// An Intel image ends with its last region, which the image parser finds in a scratch tree over the rest of the
// data. An image with regions past the end of that data isn't found
static bool bruteForceIntelImageAt(const UByteArray & data, const UINT32 offset, BruteForceLeafIndex & leafIndex,
                                   BruteForceFind & find)
{
    if (!signatureAt(data, (UINT64)offset + offsetof(FLASH_DESCRIPTOR_HEADER, Signature),
                     FLASH_DESCRIPTOR_SIGNATURE)
        || !bruteForceSpend(leafIndex, BfIntelImage, offset, (UINT32)data.size() - offset))
        return false;
    TreeModel scratchModel;
    ParserContext scratchParser(&scratchModel);
    UModelIndex imageIndex;
    if (parseIntelImage(scratchParser, data.mid(offset), 0, UModelIndex(), imageIndex) != U_SUCCESS
        || scratchParser.imageState.intelImageIsCut)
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
        if (!bruteForceSpend(leafIndex, BfIntelImage, offset, size))
            return false;
        TreeModel exactModel;
        ParserContext exactParser(&exactModel);
        UModelIndex exactIndex;
        if (parseIntelImage(exactParser, data.mid(offset, size), 0, UModelIndex(), exactIndex) != U_SUCCESS)
            return false;
    }
    find.detector = BfIntelImage;
    find.offset = offset;
    find.size = size;
    find.cutSize = 0;
    return true;
}

// Whether another signature of the embedded firmware structure lies two or four bytes before or after the one at
// the offset
static bool amdEfsSignatureNearby(const UByteArray & data, const UINT64 at)
{
    return signatureAt(data, at + 2, AMD_EMBEDDED_FIRMWARE_SIGNATURE)
        || signatureAt(data, at + 4, AMD_EMBEDDED_FIRMWARE_SIGNATURE)
        || signatureAt(data, at - 2, AMD_EMBEDDED_FIRMWARE_SIGNATURE)
        || signatureAt(data, at - 4, AMD_EMBEDDED_FIRMWARE_SIGNATURE);
}

// An AMD ROM doesn't state its size, so it takes the rest of the data, up to the 32 MB a ROM can have, as a ROM
// in an image does. Its first ROM must start where the search is, not at a structure further in
static bool bruteForceAmdImageAt(const UByteArray & data, const UINT32 offset, BruteForceLeafIndex & leafIndex,
                                 BruteForceFind & find)
{
    // Fill made of the signature's bytes holds it at every other byte, and a structure holds no signature in its
    // first fields, so a signature with another one next to it starts none. A structure that points to no
    // directory header can't start a ROM, which is checked before the candidate is copied
    const UINT32 size = std::min((UINT32)data.size() - offset, (UINT32)0x2000000);
    std::vector<UINT32> structures;
    for (size_t i = 0; i < sizeof(amdEfsOffsets) / sizeof(amdEfsOffsets[0]); i++) {
        const UINT64 at = (UINT64)offset + amdEfsOffsets[i];
        if (signatureAt(data, at, AMD_EMBEDDED_FIRMWARE_SIGNATURE)
            && !amdEfsSignatureNearby(data, at)
            && amdEfsMayPointToDirectory(data, offset, size, amdEfsOffsets[i]))
            structures.push_back(amdEfsOffsets[i]);
    }
    if (structures.empty() || !bruteForceSpend(leafIndex, BfAmdImage, offset, size))
        return false;

    // The image parser looks for every structure in its data before it parses one, so it runs only once one of
    // the structures at the listed offsets points to a directory with the ROM starting at the candidate
    const UByteArray candidate = data.mid(offset, size);
    TreeModel scratchModel;
    ParserContext scratchParser(&scratchModel);
    bool rom = false;
    for (size_t i = 0; i < structures.size() && !rom; i++)
        rom = amdRomAt(scratchParser, candidate, structures[i]);
    UModelIndex imageIndex;
    if (!rom || parseAMDImage(scratchParser, candidate, 0, UModelIndex(), imageIndex, true) != U_SUCCESS)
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
static bool bruteForceMeStoreAt(const UINT8 detector, const UByteArray & data, const UINT32 offset,
                                BruteForceLeafIndex & leafIndex, BruteForceFind & find)
{
    const bool startsHere =
        detector == BfFptStore ? fptStoreStartsAt(data, offset) : signatureAt(data, offset, CPD_SIGNATURE);
    if (!startsHere || leafIndex.workOutAt[detector] != UINT32_MAX)
        return false;

    // A table is parsed over the bytes its entries reach, which its parser reads no further than, not over all
    // the rest of the data. A header its parser rejects is rejected here
    const UINT64 extent = detector == BfFptStore ? fptStoreExtent(data, offset) : cpdStoreExtent(data, offset);
    const UINT32 rest = (UINT32)data.size() - offset;
    const UINT32 candidateSize = extent < rest ? (UINT32)extent : rest;
    if (extent == 0 || !bruteForceSpend(leafIndex, detector, offset, candidateSize))
        return false;
    TreeModel scratchModel;
    ParserContext scratchParser(&scratchModel);
    UModelIndex storeIndex;
    bool checksumValid = true;
    const UByteArray candidate = data.mid(offset, candidateSize);
    USTATUS result;
    if (detector == BfFptStore)
        result = parseFptStore(scratchParser, candidate, 0, UModelIndex(), storeIndex, checksumValid);
    else
        result = parseCpdRegion(scratchParser, candidate, 0, UModelIndex(), storeIndex);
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

// Files outside a volume take their FFS version, erase polarity and alignment from their run, which the leaf holds
// while their headers are parsed, and each file afterwards, for the sections in it and the searches below it.
// The leaf may itself be a file of another run, whose facts it gets back
static void bruteForceAddFfsRun(ParserContext & context, const UModelIndex & leaf, const BruteForceFind & find)
{
    TreeModel* model = context.model;
    const UByteArray run = model->wholeBody(leaf).mid(find.offset, find.size);
    std::vector<UINT8> sums;
    runningSums(run, sums);
    std::vector<std::pair<UINT32, UINT32>> files;
    VOLUME_RECORD facts;
    if (!ffsRunAt(run, sums, 0, files, facts))
        return;

    const void* leafKey = leaf.internalPointer();
    const std::map<const void*, VOLUME_RECORD>::const_iterator previous =
        context.bruteForceFileFacts.find(leafKey);
    const bool leafHadFacts = previous != context.bruteForceFileFacts.end();
    const VOLUME_RECORD leafFacts = leafHadFacts ? previous->second : VOLUME_RECORD();
    context.bruteForceFileFacts[leafKey] = facts;
    const UINT32 localOffset = model->headerSize(leaf) + find.offset;
    UINT32 end = 0;
    for (size_t i = 0; i < files.size(); i++) {
        const UINT32 start = files[i].first;
        if (start > end)
            addPadding(model, localOffset + end, run.mid(end, start - end), leaf);
        UModelIndex fileIndex;
        const UByteArray file = run.mid(start, files[i].second);
        if (parseFileHeader(context, file, localOffset + start, leaf, fileIndex) == U_SUCCESS) {
            context.bruteForceFileFacts[fileIndex.internalPointer()] = facts;
            (void)parseFileBody(context, fileIndex);
        }
        else {
            addPadding(model, localOffset + start, file, leaf);
        }
        end = start + files[i].second;
    }
    if (leafHadFacts)
        context.bruteForceFileFacts[leafKey] = leafFacts;
    else
        context.bruteForceFileFacts.erase(leafKey);
}

// An NVAR entry has the signature, a size past its header that fits, and a link, if any, that stays in the data
static bool readNvarEntryHeader(const ByteReader & reader, const UINT32 offset, NVAR_ENTRY_HEADER & header)
{
    if (!reader.read(offset, header)
        || header.Signature != NVRAM_NVAR_ENTRY_SIGNATURE
        || header.Size <= sizeof(header)
        || !reader.fits(offset, header.Size))
        return false;
    return header.Next == NVRAM_NVAR_NO_NEXT_ENTRY || reader.fits(offset, (UINT64)header.Next + 1);
}

// A run of NVAR entries parses in a scratch tree as it will in the leaf, and a lone entry counts only with a name
// and data, as code that looks for entries holds their signature too. A store holds at least one entry with the
// valid bit, so a run with none, such as data that repeats the header, is no store
static bool bruteForceNvarStoreAt(const UByteArray & data, const UINT32 offset, BruteForceLeafIndex & leafIndex,
                                  BruteForceFind & find)
{
    // The walk over the entries costs as much as the parse, so it doesn't start once the detector ran out
    if (!signatureAt(data, offset, NVRAM_NVAR_ENTRY_SIGNATURE) || leafIndex.workOutAt[BfNvarStore] != UINT32_MAX)
        return false;
    const ByteReader reader(data);
    UINT32 end = offset;
    UINT32 entries = 0;
    bool anyValid = false;
    NVAR_ENTRY_HEADER header;
    while (readNvarEntryHeader(reader, end, header)) {
        end += header.Size;
        entries++;
        anyValid = anyValid || (header.Attributes & NVRAM_NVAR_ENTRY_VALID) != 0;
    }
    // The walk is charged whether the run counts or not, as each entry of a run that doesn't starts another walk
    if (entries == 0 || !bruteForceSpend(leafIndex, BfNvarStore, offset, end - offset) || !anyValid)
        return false;

    TreeModel scratchModel;
    ParserContext scratchParser(&scratchModel);
    const UModelIndex area =
        scratchModel.addItem(0, Types::Padding, Subtypes::DataPadding, UString(), UString(), UString(),
                             UByteArray(), data.mid(offset, end - offset), UByteArray(), UModelIndex());
    if (parseAmiNvar(scratchParser, area, true, 0, end - offset) != U_SUCCESS
        || (UINT32)scratchModel.rowCount(area) != entries)
        return false;
    const UModelIndex first = scratchModel.index(0, 0, area);
    if (entries == 1
        && (scratchModel.subtype(first) != Subtypes::FullNvarEntry
            || scratchModel.text(first).isEmpty()
            || scratchModel.hasEmptyBody(first)))
        return false;

    find.detector = BfNvarStore;
    find.offset = offset;
    find.size = end - offset;
    find.cutSize = 0;
    return true;
}

// The OEM and creator IDs of a table are text, padded with spaces or zeros
static bool acpiIdValid(const CHAR8* id, const UINT32 size)
{
    bool padding = false;
    for (UINT32 i = 0; i < size; i++) {
        if (id[i] == 0)
            padding = true;
        else if (padding || id[i] < ' ' || id[i] > '~')
            return false;
    }
    return id[0] != 0;
}

// The OEM and creator revisions are numbers, and four printable characters in both are a piece of text
static bool acpiRevisionIsText(const UINT32 revision)
{
    for (UINT32 shift = 0; shift < 32; shift += 8) {
        const UINT8 c = (UINT8)(revision >> shift);
        if (c < ' ' || c > '~')
            return false;
    }
    return true;
}

// Any offset whose first four bytes could make a signature is a candidate. Unlike in a raw section, where a table
// fills the body, the checksum must be valid, which leaves out FACS, and the revision and IDs must look like a
// table's: string lists in code make many candidates with a small length and a valid checksum, whose revision is
// zero or a character. Tables whose checksum the installer fills in are missed
static bool bruteForceAcpiTableAt(const UByteArray & data, const std::vector<UINT8> & sums, const UINT32 offset,
                                  BruteForceFind & find)
{
    EFI_ACPI_DESCRIPTION_HEADER header;
    if ((UINT64)offset + sizeof(header) > (UINT64)data.size()
        || !acpiSignatureValid(data.constData() + offset)
        || !ByteReader(data).read(offset, header))
        return false;
    const bool lengthFits = header.Length >= sizeof(header) && header.Length <= (UINT64)data.size() - offset;
    if (!lengthFits || (UINT8)(sums[offset + header.Length] - sums[offset]) != 0)
        return false;
    const bool revisionValid = header.Revision != 0 && header.Revision < 0x20;
    if (!revisionValid || UByteArray(header.Signature, sizeof(header.Signature)) == UByteArray("FACS", 4))
        return false;
    const bool idsValid = acpiIdValid(header.OemId, sizeof(header.OemId))
        && acpiIdValid(header.OemTableId, sizeof(header.OemTableId))
        && acpiIdValid(header.CreatorId, sizeof(header.CreatorId));
    if (!idsValid || (acpiRevisionIsText(header.OemRevision) && acpiRevisionIsText(header.CreatorRevision)))
        return false;

    find.detector = BfAcpiTable;
    find.offset = offset;
    find.size = header.Length;
    find.cutSize = 0;
    return true;
}

// The PE format allows 96 sections, and real images hold a few
static const UINT32 PE_MAX_SECTIONS = 96;

// A PE image ends where the last of its headers, section data and certificates ends, and 0 says the bytes hold
// none. The ends are taken in 64 bits, as each adds up two 32-bit fields, and section data can't start in the
// headers
static UINT64 peImageEnd(const UByteArray & data, const UINT32 offset, UINT64 & headersEnd)
{
    const ByteReader reader(data);
    EFI_IMAGE_DOS_HEADER dosHeader;
    UINT32 peSignature;
    EFI_IMAGE_FILE_HEADER fileHeader;
    if (!reader.read(offset, dosHeader) || dosHeader.e_magic != EFI_IMAGE_DOS_SIGNATURE)
        return 0;
    if (!reader.read((UINT64)offset + dosHeader.e_lfanew, peSignature) || peSignature != EFI_IMAGE_PE_SIGNATURE)
        return 0;
    if (!reader.read((UINT64)offset + dosHeader.e_lfanew + sizeof(peSignature), fileHeader)
        || fileHeader.NumberOfSections == 0
        || fileHeader.NumberOfSections > PE_MAX_SECTIONS)
        return 0;

    const UINT64 optionalHeaderOffset =
        (UINT64)offset + dosHeader.e_lfanew + sizeof(peSignature) + sizeof(fileHeader);
    UINT16 magic = 0;
    EFI_IMAGE_OPTIONAL_HEADER32 optionalHeader32;
    EFI_IMAGE_OPTIONAL_HEADER64 optionalHeader64;
    UINT32 sizeOfHeaders;
    UINT32 directoryCount;
    EFI_IMAGE_DATA_DIRECTORY security;
    if (!reader.read(optionalHeaderOffset, magic))
        return 0;
    if (magic == EFI_IMAGE_PE_OPTIONAL_HDR32_MAGIC && reader.read(optionalHeaderOffset, optionalHeader32)) {
        sizeOfHeaders = optionalHeader32.SizeOfHeaders;
        directoryCount = optionalHeader32.NumberOfRvaAndSizes;
        security = optionalHeader32.DataDirectory[EFI_IMAGE_DIRECTORY_ENTRY_SECURITY];
    }
    else if (magic == EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC && reader.read(optionalHeaderOffset, optionalHeader64)) {
        sizeOfHeaders = optionalHeader64.SizeOfHeaders;
        directoryCount = optionalHeader64.NumberOfRvaAndSizes;
        security = optionalHeader64.DataDirectory[EFI_IMAGE_DIRECTORY_ENTRY_SECURITY];
    }
    else {
        return 0;
    }

    const UINT64 sectionTableOffset = optionalHeaderOffset + fileHeader.SizeOfOptionalHeader;
    headersEnd =
        sectionTableOffset - offset + (UINT64)fileHeader.NumberOfSections * sizeof(EFI_IMAGE_SECTION_HEADER);
    UINT64 end = headersEnd > sizeOfHeaders ? headersEnd : sizeOfHeaders;
    for (UINT32 i = 0; i < fileHeader.NumberOfSections; i++) {
        EFI_IMAGE_SECTION_HEADER section;
        if (!reader.read(sectionTableOffset + (UINT64)i * sizeof(section), section))
            return 0;
        if (section.SizeOfRawData == 0)
            continue;
        if (section.PointerToRawData < headersEnd)
            return 0;
        end = std::max(end, (UINT64)section.PointerToRawData + section.SizeOfRawData);
    }
    if (directoryCount > EFI_IMAGE_DIRECTORY_ENTRY_SECURITY && security.Size > 0)
        end = std::max(end, (UINT64)security.VirtualAddress + security.Size);
    return end;
}

// A TE image is a PE image with most of its headers stripped, so its section data lies StrippedSize bytes, less
// its own header, before where the section table says. Only the machines and subsystems of firmware are taken,
// as its signature is short
static UINT64 teImageEnd(const UByteArray & data, const UINT32 offset, UINT64 & headersEnd)
{
    const ByteReader reader(data);
    EFI_IMAGE_TE_HEADER teHeader;
    if (!reader.read(offset, teHeader) || teHeader.Signature != EFI_IMAGE_TE_SIGNATURE)
        return 0;
    switch (teHeader.Machine) {
        case EFI_IMAGE_FILE_MACHINE_I386:
        case EFI_IMAGE_FILE_MACHINE_AMD64:
        case EFI_IMAGE_FILE_MACHINE_ARM:
        case EFI_IMAGE_FILE_MACHINE_THUMB:
        case EFI_IMAGE_FILE_MACHINE_ARMNT:
        case EFI_IMAGE_FILE_MACHINE_AARCH64:
        case EFI_IMAGE_FILE_MACHINE_EBC:
        case EFI_IMAGE_FILE_MACHINE_IA64:
        case EFI_IMAGE_FILE_MACHINE_RISCV64:
        case EFI_IMAGE_FILE_MACHINE_LOONGARCH64: break;
        default:                                 return 0;
    }
    const bool subsystemValid = teHeader.Subsystem >= EFI_IMAGE_SUBSYSTEM_EFI_APPLICATION
        && teHeader.Subsystem <= EFI_IMAGE_SUBSYSTEM_SAL_RUNTIME_DRIVER;
    const bool sectionsValid = teHeader.NumberOfSections != 0 && teHeader.NumberOfSections <= PE_MAX_SECTIONS;
    if (!subsystemValid || !sectionsValid || teHeader.StrippedSize < sizeof(teHeader))
        return 0;

    headersEnd = sizeof(teHeader) + (UINT64)teHeader.NumberOfSections * sizeof(EFI_IMAGE_SECTION_HEADER);
    const UINT64 stripped = teHeader.StrippedSize - sizeof(teHeader);
    UINT64 end = headersEnd;
    for (UINT32 i = 0; i < teHeader.NumberOfSections; i++) {
        EFI_IMAGE_SECTION_HEADER section;
        if (!reader.read((UINT64)offset + sizeof(teHeader) + (UINT64)i * sizeof(section), section))
            return 0;
        if (section.SizeOfRawData == 0)
            continue;
        if (section.PointerToRawData < headersEnd + stripped)
            return 0;
        end = std::max(end, (UINT64)section.PointerToRawData + section.SizeOfRawData - stripped);
    }
    return end;
}

// The first image that starts inside the bytes an image or a section is given and ends past them. The outer one
// must have been cut short before it, as images whose files were cut to their headers and packed one after
// another are
static UINT32 nextOverrunningImage(const UByteArray & data, const bool te, const UINT32 offset, const UINT32 limit)
{
    const UINT32 signature = te ? EFI_IMAGE_TE_SIGNATURE : EFI_IMAGE_DOS_SIGNATURE;
    for (UINT64 at = (UINT64)offset + 1; at < (UINT64)offset + limit; at++) {
        if (!signatureAt(data, at, signature, sizeof(UINT16)))
            continue;
        UINT64 headersEnd;
        const UINT64 innerEnd =
            te ? teImageEnd(data, (UINT32)at, headersEnd) : peImageEnd(data, (UINT32)at, headersEnd);
        if (innerEnd > 0 && at + innerEnd > (UINT64)offset + limit)
            return (UINT32)at;
    }
    return UINT32_MAX;
}

// The same for FFS files, whose checksums make them surer than an image's sizes. A volume an image carries holds
// files that end inside the image
static UINT32 nextOverrunningFile(const UByteArray & data, const std::vector<UINT8> & starts,
                                  const std::vector<UINT8> & sums, const UINT32 offset, const UINT32 limit)
{
    for (UINT64 at = (UINT64)offset + 1; at < (UINT64)offset + limit; at++) {
        UINT32 size;
        bool large;
        UINT8 emptyByte;
        if ((starts[(size_t)at] & BfStartFileHeader)
            && ffsFileAt(data, sums, (UINT32)at, size, large, emptyByte)
            && at + size > (UINT64)offset + limit)
            return (UINT32)at;
    }
    return UINT32_MAX;
}

// An image whose end lies past the leaf is taken cut short at the leaf's end, as other finds are, and one whose
// bytes hold the start of an image or file that runs past them is cut short where that starts. None that ends
// past 4 GB is taken, as its sizes must have wrapped, and none whose headers a cut would leave incomplete
static bool bruteForceExecutableAt(const UByteArray & data, const UINT32 offset, BruteForceLeafIndex & leafIndex,
                                   BruteForceFind & find)
{
    if (offset == 0 && leafIndex.ownImageAtStart)
        return false;
    UINT64 headersEnd = 0;
    UINT64 end = 0;
    if (signatureAt(data, offset, EFI_IMAGE_DOS_SIGNATURE, sizeof(UINT16)))
        end = peImageEnd(data, offset, headersEnd);
    else if (signatureAt(data, offset, EFI_IMAGE_TE_SIGNATURE, sizeof(UINT16)))
        end = teImageEnd(data, offset, headersEnd);
    if (end == 0 || end > UINT32_MAX)
        return false;

    // A cut can leave another image or file across the new end, so the cuts go on until none does
    UINT32 limit = (UINT32)std::min(end, (UINT64)data.size() - offset);
    for (;;) {
        if (!bruteForceSpend(leafIndex, BfExecutable, offset, limit))
            return false;
        const UINT32 next = std::min(std::min(nextOverrunningImage(data, false, offset, limit),
                                              nextOverrunningImage(data, true, offset, limit)),
                                     nextOverrunningFile(data, leafIndex.starts, leafIndex.sums, offset, limit));
        if (next == UINT32_MAX)
            break;
        limit = next - offset;
    }
    if (limit < headersEnd)
        return false;

    find.detector = BfExecutable;
    find.offset = offset;
    find.size = limit;
    find.cutSize = (UINT32)(end - limit);
    return true;
}

static void bruteForceAddExecutable(ParserContext & context, const UModelIndex & leaf, const BruteForceFind & find)
{
    TreeModel* model = context.model;
    const UModelIndex index = addExecutableImage(context, model->wholeBody(leaf).mid(find.offset, find.size),
                                                 model->headerSize(leaf) + find.offset, leaf);
    if (find.cutSize > 0) {
        UString where("where an image or file that runs past it starts");
        if (find.offset + find.size == (UINT32)model->wholeBody(leaf).size())
            where = UString("at the end of the data searched");
        context.msgError(
            BruteForceMessages::ExecutableCutShort,
            usprintf("Image size %Xh is cut short by %Xh bytes ", find.size + find.cutSize, find.cutSize) + where,
            index);
    }
    parseExecutableImage(context, index);
}

// The size of the header of a section that can be in a run, or 0 for one that can't: a type no file holds, or a
// size smaller than the header or past the data. Volumes of FFS version 3 state a size past the common header
// when it doesn't fit its 24 bits
static UINT32 bruteForceSectionHeaderSize(const UByteArray & data, const UINT64 offset, const UINT8 ffsVersion,
                                          UINT32 & size)
{
    const ByteReader reader(data);
    EFI_COMMON_SECTION_HEADER header;
    if (!reader.read(offset, header) || !bruteForceSectionTypeKnown(header.Type))
        return 0;

    UINT32 headerSize = sizeof(EFI_COMMON_SECTION_HEADER);
    size = uint24ToUint32(header.Size);
    EFI_COMMON_SECTION_HEADER2 header2;
    if (ffsVersion == FFS_VERSION_3 && size == EFI_SECTION2_IS_USED) {
        if (!reader.read(offset, header2))
            return 0;
        size = header2.ExtendedSize;
        headerSize = sizeof(EFI_COMMON_SECTION_HEADER2);
    }
    if (size < headerSize || size > (UINT64)data.size() - offset)
        return 0;
    return headerSize;
}

// An image section holds one image, which ends at the end of its body or a few bytes before it, where the body
// is aligned. Code that happens to hold a section header before an image of its own claims more or less
static bool bruteForceSectionImageFits(const UByteArray & data, const UINT32 offset, const UINT32 size,
                                       const bool te)
{
    UINT64 headersEnd;
    const UINT64 end = te ? teImageEnd(data, offset, headersEnd) : peImageEnd(data, offset, headersEnd);
    return end > 0 && end <= size && size - end <= 8;
}

// A section parsed in a scratch tree shows that its run is real when it holds what its type says: an image that
// fits it, a volume, or sections of which one shows it in turn
static bool bruteForceSectionContentsValid(const TreeModel* model, const UModelIndex & index)
{
    if (model->type(index) == Types::Volume)
        return true;
    if (model->type(index) != Types::Section)
        return false;
    const UByteArray body = model->body(index);
    switch (model->subtype(index)) {
        case EFI_SECTION_PE32:
        case EFI_SECTION_PIC:          return bruteForceSectionImageFits(body, 0, (UINT32)body.size(), false);
        case EFI_SECTION_TE:           return bruteForceSectionImageFits(body, 0, (UINT32)body.size(), true);
        case EFI_SECTION_COMPRESSION:
        case EFI_SECTION_GUID_DEFINED:
        case EFI_SECTION_FIRMWARE_VOLUME_IMAGE: break;
        default:                                return false;
    }
    for (int row = 0; row < model->rowCount(index); row++) {
        if (bruteForceSectionContentsValid(model, model->index(row, 0, index)))
            return true;
    }
    return false;
}

// The GUID-defined sections the normal parse knows: compressed, checksummed and signed ones
static bool guidedSectionKnown(const UByteArray & guid)
{
    const UByteArray* const known[] = { &EFI_GUIDED_SECTION_CRC32,         &EFI_GUIDED_SECTION_TIANO,
                                        &EFI_GUIDED_SECTION_LZMA,          &EFI_GUIDED_SECTION_LZMA_HP,
                                        &EFI_GUIDED_SECTION_LZMA_MS,       &EFI_GUIDED_SECTION_LZMAF86,
                                        &EFI_GUIDED_SECTION_GZIP,          &EFI_GUIDED_SECTION_ZLIB_AMD,
                                        &EFI_GUIDED_SECTION_BROTLI,        &EFI_CERT_TYPE_RSA2048_SHA256_GUID,
                                        &EFI_FIRMWARE_CONTENTS_SIGNED_GUID };
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
        if (guid == *known[i])
            return true;
    }
    return false;
}

// A section that holds others is taken only when its first bytes are those of a real one: a GUID its parser
// knows, sizes that agree with the compressed data, or a volume signature. Data holds headers of such sections by
// chance, which can claim megabytes and run up to a real section, and a disposable section shows nothing
static bool bruteForceSectionLooksReal(const UByteArray & data, const UINT32 offset, const UINT32 size,
                                       const UINT32 headerSize)
{
    const ByteReader reader(data);
    const UINT32 bodyOffset = offset + headerSize;
    const UINT32 bodySize = size - headerSize;
    EFI_COMMON_SECTION_HEADER header;
    if (!reader.read(offset, header))
        return false;
    switch (header.Type) {
        case EFI_SECTION_COMPRESSION: {
            // A compressed body states its sizes too, and real sections agree with them
            EFI_COMPRESSION_SECTION compression;
            if (bodySize < sizeof(compression) || !reader.read(bodyOffset, compression))
                return false;
            const UINT32 dataOffset = bodyOffset + sizeof(compression);
            const UINT32 dataSize = bodySize - sizeof(compression);
            UINT32 compressedSize = 0;
            UINT32 originalSize = 0;
            UINT64 lzmaSize = 0;
            UINT64 legacyLzmaSize = 0;
            if (compression.CompressionType == EFI_NOT_COMPRESSED) {
                if (compression.UncompressedLength != dataSize)
                    return false;
            }
            else if (compression.CompressionType == EFI_STANDARD_COMPRESSION) {
                if (!reader.read(dataOffset, compressedSize)
                    || !reader.read(dataOffset + sizeof(UINT32), originalSize)
                    || (UINT64)compressedSize + 2 * sizeof(UINT32) != dataSize
                    || originalSize != compression.UncompressedLength)
                    return false;
            }
            else if (compression.CompressionType == EFI_CUSTOMIZED_COMPRESSION) {
                // An LZMA header holds its decoded size at 5, and Intel's legacy LZMA one follows a size
                const bool lzma =
                    reader.read(dataOffset + 5, lzmaSize) && lzmaSize == compression.UncompressedLength;
                const bool legacy = reader.read(dataOffset + sizeof(UINT32) + 5, legacyLzmaSize)
                    && legacyLzmaSize == compression.UncompressedLength;
                if (!lzma && !legacy)
                    return false;
            }
            else {
                return false;
            }
            break;
        }
        case EFI_SECTION_GUID_DEFINED: {
            EFI_GUID_DEFINED_SECTION guided;
            if (bodySize < sizeof(guided) || !reader.read(bodyOffset, guided))
                return false;
            const UByteArray guid(reinterpret_cast<const char*>(&guided.SectionDefinitionGuid), sizeof(EFI_GUID));
            if (!guidedSectionKnown(guid))
                return false;
            break;
        }
        case EFI_SECTION_FIRMWARE_VOLUME_IMAGE: {
            UINT32 signature;
            if (!reader.read((UINT64)bodyOffset + EFI_FV_SIGNATURE_OFFSET, signature)
                || signature != EFI_FV_SIGNATURE)
                return false;
            break;
        }
        case EFI_SECTION_DISPOSABLE: return false;
        default:                     break;
    }
    return true;
}

// Image sections are checked in place, and the others that hold what shows a run real are parsed in a scratch
// tree, once the walk found their first bytes are those of a real one
static bool bruteForceSectionValid(const UByteArray & data, const UINT32 offset, const UINT32 size,
                                   const UINT32 headerSize, BruteForceLeafIndex & leafIndex)
{
    EFI_COMMON_SECTION_HEADER header;
    if (!ByteReader(data).read(offset, header))
        return false;
    switch (header.Type) {
        case EFI_SECTION_PE32:
        case EFI_SECTION_PIC:
            return bruteForceSectionImageFits(data, offset + headerSize, size - headerSize, false);
        case EFI_SECTION_TE: return bruteForceSectionImageFits(data, offset + headerSize, size - headerSize, true);
        case EFI_SECTION_COMPRESSION:
        case EFI_SECTION_GUID_DEFINED:
        case EFI_SECTION_FIRMWARE_VOLUME_IMAGE: break;
        default:                                return false;
    }
    if (!bruteForceSpend(leafIndex, BfSections, offset, size))
        return false;

    // The scratch tree's root stands for the leaf, whose facts the sections below it get
    TreeModel scratchModel;
    ParserContext scratchParser(&scratchModel);
    const UByteArray section = data.mid(offset, size);
    const UModelIndex root = scratchModel.addItem(0, Types::Padding, Subtypes::DataPadding, UString(), UString(),
                                                  UString(), UByteArray(), section, UByteArray(), UModelIndex());
    scratchParser.bruteForceFileFacts[root.internalPointer()] = leafIndex.facts;
    (void)parseSections(scratchParser, section, root);
    const UModelIndex first = scratchModel.index(0, 0, root);
    return first.isValid() && bruteForceSectionContentsValid(&scratchModel, first);
}

// Sections outside a file follow each other at 4-byte steps from the first, with zeros between them, and a run of
// them counts only when one of them shows it is real, as most data holds a few bytes that look like a section
// header. A run that doesn't count holds no run that does from any of its sections on, which the leaf index marks,
// so each section is walked over once
static bool bruteForceSectionsAt(const UByteArray & data, const UINT32 offset, BruteForceLeafIndex & leafIndex,
                                 BruteForceFind & find)
{
    // Most offsets fail on the type byte, which is read before anything else
    const UINT8* bytes = reinterpret_cast<const UINT8*>(data.constData());
    if ((UINT64)offset + sizeof(EFI_COMMON_SECTION_HEADER) > (UINT64)data.size()
        || !bruteForceSectionTypeKnown(bytes[offset + offsetof(EFI_COMMON_SECTION_HEADER, Type)])
        || leafIndex.noSections[offset])
        return false;
    std::vector<UINT32> starts;
    std::vector<UINT32> sizes;
    size_t firstValid = SIZE_MAX;
    bool joined = false;
    UINT64 at = offset;
    for (;;) {
        UINT32 size;
        const UINT32 headerSize = bruteForceSectionHeaderSize(data, at, leafIndex.facts.ffsVersion, size);
        if (headerSize == 0 || !bruteForceSectionLooksReal(data, (UINT32)at, size, headerSize))
            break;

        // A run that reaches the start of one that didn't count goes on with sections known to show nothing
        joined = joined || leafIndex.noSections[(size_t)at];
        if (joined && firstValid == SIZE_MAX)
            break;
        starts.push_back((UINT32)at);
        sizes.push_back(size);
        if (!joined
            && firstValid == SIZE_MAX
            && bruteForceSectionValid(data, (UINT32)at, size, headerSize, leafIndex))
            firstValid = starts.size() - 1;

        const UINT64 end = at + size;
        const UINT64 next = offset + ALIGN4(end - offset);
        if (next > (UINT64)data.size())
            break;
        UINT64 zeros = end;
        while (zeros < next && data.at((int)zeros) == '\x00')
            zeros++;
        if (zeros < next)
            break;
        at = next;
    }
    if (firstValid == SIZE_MAX) {
        for (size_t i = 0; i < starts.size(); i++)
            leafIndex.noSections[starts[i]] = true;
        return false;
    }

    // A header that passes the walk can still fail its parser, such as a GUID-defined one whose data offset lies
    // past it, and a section's bytes never hold the start of an FFS file or an image that ends past them, as
    // headers that data holds by chance and files cut short do. The run ends before such a section. If that
    // leaves out the section that shows the run real, the runs from the sections before it don't count either
    TreeModel scratchModel;
    ParserContext scratchParser(&scratchModel);
    const UModelIndex root =
        scratchModel.addItem(0, Types::Padding, Subtypes::DataPadding, UString(), UString(), UString(),
                             UByteArray(), UByteArray(), UByteArray(), UModelIndex());
    scratchParser.bruteForceFileFacts[root.internalPointer()] = leafIndex.facts;
    for (size_t i = 0; i < starts.size(); i++) {
        const UINT32 start = starts[i];
        const UINT32 size = sizes[i];
        UModelIndex probed;
        const bool parsed = bruteForceSpend(leafIndex, BfSections, offset, size)
            && parseSectionHeader(scratchParser, data.mid(start, size), 0, root, probed, true) == U_SUCCESS;
        const bool overrun = parsed
            && (nextOverrunningFile(data, leafIndex.starts, leafIndex.sums, start, size) != UINT32_MAX
                || nextOverrunningImage(data, false, start, size) != UINT32_MAX
                || nextOverrunningImage(data, true, start, size) != UINT32_MAX);
        if (parsed && !overrun)
            continue;
        // The section that fails ends every run it is in there, so none from it on counts either
        if (i <= firstValid) {
            for (size_t j = 0; j <= i; j++)
                leafIndex.noSections[starts[j]] = true;
            return false;
        }
        starts.resize(i);
        sizes.resize(i);
        break;
    }

    find.detector = BfSections;
    find.offset = offset;
    find.size = starts.back() + sizes.back() - offset;
    find.cutSize = 0;
    return true;
}
