/* buildsession.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "buildsession.h"

#include <cstddef>

#include "builderfields.h"
#include "bytereader.h"
#include "ffsparser.h"
#include "formats/intel/intel_microcode.h"
#include "formats/coreboot/coreboot_cbfs.h"
#include "formats/phoenix/phoenix_volume.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_section.h"
#include "formats/uefi/uefi_volume.h"
#include "types.h"
#include "utility.h"

static UINT8 placeOf(const UINT8 kind)
{
    switch (kind) {
        case ChangeKinds::InsertBefore: return InsertPlaces::Before;
        case ChangeKinds::InsertBehind: return InsertPlaces::Behind;
    }
    return InsertPlaces::Into;
}

ItemChanges itemChangesOf(const std::vector<ImageChange> & changes)
{
    ItemChanges sorted;
    for (size_t i = 0; i < changes.size(); i++) {
        const ImageChange & change = changes[i];
        switch (change.kind) {
            case ChangeKinds::Replace:
            case ChangeKinds::ReplaceBody: {
                const ItemReplacement replacement = { change.index, change.bytes,
                                                      change.kind == ChangeKinds::ReplaceBody };
                sorted.replacements.push_back(replacement);
                break;
            }
            case ChangeKinds::InsertBefore:
            case ChangeKinds::InsertBehind:
            case ChangeKinds::InsertInto:   {
                const ItemInsertion insertion = { change.index, placeOf(change.kind), change.bytes };
                sorted.insertions.push_back(insertion);
                break;
            }
            case ChangeKinds::Remove: sorted.removals.push_back(change.index); break;
            case ChangeKinds::Keep:   sorted.kept.push_back(change.index); break;
        }
    }
    return sorted;
}

// Builds, parses and judges once. Volumes with large data that this finds need another build
static BuildOutcome tryOnce(const ParsedImage & image, const ItemChanges & sorted,
                            std::vector<UModelIndex> & largeDataIn)
{
    BuildOutcome outcome;
    FfsBuilder builder(&image.model);
    UByteArray bytes;
    const ReplaceResult result = builder.build(image.model.index(0, 0), sorted, bytes);
    outcome.log = builder.log();
    if (result.error != ReplaceErrors::None) {
        outcome.refusals.push_back(refusalOf(image.model, sorted, result, outcome.log));
        return outcome;
    }
    outcome.image = bytes;
    if (bytes == image.bytes) // It has the tree and the messages it had, and a change that got lost shows there
        return judgeBuild(image, image, sorted, outcome.log);

    TreeModel model;
    FfsParser parser(&model);
    const USTATUS status = parser.parse(bytes);
    if (status != U_SUCCESS) {
        const UString text = UString("Reading the changed image fails with the error \"")
            + errorCodeToUString(status)
            + UString("\"");
        const OutcomeLine tried = { image.model.index(0, 0), text };
        const BuildRefusal refusal = { RefusalKinds::NotParsed,
                                       ReplaceErrors::None,
                                       0,
                                       tried,
                                       OutcomeLine(),
                                       UString("Take back the change that the image can't be read with") };
        outcome.isChanged = true;
        outcome.refusals.push_back(refusal);
        return outcome;
    }
    const std::vector<Message> messages = parser.getMessages();
    const ParsedImage changed = { bytes, model, messages };
    if (sorted.largeDataIn.empty())
        largeDataIn = volumesOfLargeData(image, changed, sorted, outcome.log);
    if (!largeDataIn.empty())
        return outcome;
    return judgeBuild(image, changed, sorted, outcome.log);
}

BuildOutcome tryChanges(const ParsedImage & image, const std::vector<ImageChange> & changes)
{
    BuildOutcome outcome;
    ItemChanges sorted = itemChangesOf(changes);
    outcome.refusals = refusalsBefore(image.model, sorted);
    if (!outcome.refusals.empty())
        return outcome;

    std::vector<UModelIndex> largeDataIn;
    outcome = tryOnce(image, sorted, largeDataIn);
    if (largeDataIn.empty())
        return outcome;
    sorted.largeDataIn = largeDataIn;
    largeDataIn.clear();
    return tryOnce(image, sorted, largeDataIn);
}

// What a change does to its item, to go on after its name
static UString deedOf(const UINT8 kind)
{
    switch (kind) {
        case ChangeKinds::Replace:
        case ChangeKinds::ReplaceBody: return UString("replaced");
        case ChangeKinds::Remove:      return UString("removed");
        case ChangeKinds::Keep:        return UString("kept in place");
    }
    return UString();
}

static bool isInsertion(const UINT8 kind)
{
    return deedOf(kind).isEmpty();
}

// The beginning of a sentence on a change that can't be made, which goes on with the reason
static UString cantBeDone(const TreeModel & model, const ImageChange & change)
{
    if (isInsertion(change.kind))
        return UString("Nothing can be inserted at ") + nameOf(model, change.index);
    return nameOf(model, change.index) + UString(" can't be ") + deedOf(change.kind);
}

static bool isOldPhoenixVolume(const TreeModel & model, const UModelIndex & index)
{
    return model.type(index) == Types::Volume && model.subtype(index) == Subtypes::PhoenixVolume;
}

// The largest header of what can be inserted: a file, a section, or a microcode update
static const int LARGEST_NEW_HEADER = (int)sizeof(INTEL_MICROCODE_HEADER);

// What is wrong with a change by itself
static UString faultOf(const TreeModel & model, const ImageChange & change, const UINT8 error)
{
    if (error == ReplaceErrors::NoSuchItem)
        return nameOf(model, change.index) + UString(" isn't in the image, or not in the part that is built");
    const bool isFreeSpace = model.type(change.index) == Types::FreeSpace;
    if (isFreeSpace && !isInsertion(change.kind))
        return cantBeDone(model, change) + UString(", as the free space of a volume is what its files leave");
    if (isOldPhoenixVolume(model, change.index) || isOldPhoenixVolume(model, model.parent(change.index)))
        return cantBeDone(model, change)
            + UString(", as the files of older Phoenix firmware can only be replaced");
    const UINT8 type = model.type(change.index);
    if (!isInsertion(change.kind) && (type == Types::IntelMicrocode || type == Types::AmdMicrocode))
        return cantBeDone(model, change) + UString(", as the item around it can't follow that");
    if (!isInsertion(change.kind))
        return cantBeDone(model, change) + UString(", as only files of volumes and sections can");
    ImageChange larger = change;
    larger.bytes = UByteArray(LARGEST_NEW_HEADER, '\0');
    const ItemChanges changes = itemChangesOf(std::vector<ImageChange>(1, larger));
    const bool isTooSmall = FfsBuilder(&model).check(model.index(0, 0), changes).error == ReplaceErrors::None;
    if (isTooSmall && type == Types::IntelMicrocode)
        return faultOfUpdate(change.bytes);
    if (isTooSmall)
        return UString("The new data is too small for a file or section");
    if (type == Types::IntelMicrocode)
        return cantBeDone(model, change) + UString(", as the item around it has no place for another");
    VOLUME_RECORD volumeRecord = { };
    const bool isAmongFiles = change.kind != ChangeKinds::InsertInto
        && model.record(model.parent(change.index), volumeRecord)
        && volumeRecord.ffsVersion != 0;
    if (isAmongFiles)
        return cantBeDone(model, change) + UString(", as the files of a volume end where its free space begins");
    return cantBeDone(model, change)
        + UString(", as only volumes take files, and only files and sections with sections in them take sections");
}

// Whether data is a file as it comes out of a volume. The builder corrects the size and the checksum of a header,
// so data without one would become a file that nothing can read
static bool isWholeFile(const UByteArray & data, const VOLUME_RECORD & volumeRecord)
{
    EFI_FFS_FILE_HEADER fileHeader;
    if (!ByteReader(data).read(0, fileHeader))
        return false;
    const UINT32 headerSize =
        fileHeaderSize(fileHeader.Attributes, volumeRecord.ffsVersion, volumeRecord.revision);
    const UINT32 size = getFileSize(data, 0, volumeRecord.ffsVersion, volumeRecord.revision);
    if (headerSize > (UINT32)data.size() || (size != (UINT32)data.size() && !statesTooLittle(data)))
        return false;
    // It leaves out the data checksum and the state
    const UINT8 sum = calculateSum8(reinterpret_cast<const UINT8*>(data.constData()), headerSize);
    return sum == (UINT8)(fileHeader.IntegrityCheck.Checksum.File + fileHeader.State);
}

// The same for a file of older Phoenix firmware
static bool isWholePhoenixFile(const UByteArray & data)
{
    PHOENIX_FILE_HEADER fileHeader;
    if (!ByteReader(data).read(0, fileHeader) || uint24ToUint32(fileHeader.Size) != (UINT32)data.size())
        return false;
    const UINT8 sum = calculateSum8(reinterpret_cast<const UINT8*>(data.constData()), sizeof(fileHeader));
    return sum == (UINT8)(fileHeader.DataChecksum + fileHeader.State);
}

// The size of a section in new data. One of 16 MB and more has the longer header of version 3 in a volume of
// version 2 too, as the builder decides whether that becomes one of version 3
static UINT32 newSectionSize(const UByteArray & data, const UINT32 offset, const UINT8 ffsVersion)
{
    const UINT32 longSize = getSectionSize(data, offset, FFS_VERSION_3);
    const bool isLarge = longSize > EFI_SECTION2_IS_USED && (UINT64)offset + longSize <= (UINT64)data.size();
    if (isLarge && ffsVersion == FFS_VERSION_2)
        return longSize;
    return getSectionSize(data, offset, ffsVersion);
}

// Whether data is nothing but sections, one after the other
static bool isSections(const UByteArray & data, const UINT8 ffsVersion, const bool isAligned)
{
    UINT64 offset = 0;
    while (offset < (UINT64)data.size()) {
        const UINT32 size = newSectionSize(data, (UINT32)offset, ffsVersion);
        if (size < sizeof(EFI_COMMON_SECTION_HEADER) || offset + size > (UINT64)data.size())
            return false;
        offset += size;
        if (isAligned)
            offset = ALIGN4(offset);
    }
    return !data.isEmpty();
}

// What is wrong with the new data of a change that the builder takes. An item with the header it had can have a
// wrong one, as the image has it already
static UString dataFaultOf(const TreeModel & model, const ImageChange & change)
{
    const UModelIndex & index = change.index;
    const bool isUpdate = model.type(index) == Types::IntelMicrocode;
    if (isUpdate && isInsertion(change.kind))
        return faultOfUpdate(change.bytes);
    if (isUpdate)
        return UString();
    if (model.type(index) == Types::CbfsFile && change.kind == ChangeKinds::Replace) {
        if (isWholeCbfsFile(change.bytes))
            return UString();
        return UString("The new data isn't a whole coreboot file with its header. To give a file other data, "
                       "replace its body");
    }
    UModelIndex holder = model.parent(index);
    if (change.kind == ChangeKinds::InsertInto)
        holder = index;
    UModelIndex volume = holder;
    if (model.type(volume) != Types::Volume)
        volume = model.findParentOfType(volume, Types::Volume);
    VOLUME_RECORD volumeRecord = { };
    const bool isPart = model.type(index) == Types::File || model.type(index) == Types::Section;
    const bool hasData = isInsertion(change.kind)
        || (isPart && (change.kind == ChangeKinds::Replace || change.kind == ChangeKinds::ReplaceBody));
    const bool isPhoenix = isOldPhoenixVolume(model, volume);
    if (!hasData || (!isPhoenix && !model.record(volume, volumeRecord)))
        return UString();
    // The sections of older Phoenix firmware are those of FFS v2, but follow each other without alignment
    if (isPhoenix)
        volumeRecord.ffsVersion = FFS_VERSION_2;

    if (change.kind == ChangeKinds::ReplaceBody) {
        const bool holdsSections = model.type(index) == Types::File
            && model.rowCount(index) > 0
            && model.type(model.index(0, 0, index)) == Types::Section;
        if (!holdsSections || isSections(change.bytes, volumeRecord.ffsVersion, !isPhoenix))
            return UString();
        return nameOf(model, index)
            + UString(
                   " holds sections, and the new data isn't any. To give it other code or data, replace the body "
                   "of the section that holds them");
    }
    const bool hasOldHeader = change.kind == ChangeKinds::Replace
        && (UINT32)change.bytes.size() == model.fullSize(index)
        && change.bytes.left((int)model.headerSize(index)) == model.header(index);
    if (hasOldHeader)
        return UString();
    if (model.type(holder) == Types::Volume) {
        if ((isPhoenix && isWholePhoenixFile(change.bytes))
            || (!isPhoenix && isWholeFile(change.bytes, volumeRecord)))
            return UString();
        return UString("The new data isn't a whole file with a valid header. To give a file other code or data, "
                       "replace the body of the section that holds them");
    }
    const bool isSection = isSections(change.bytes, volumeRecord.ffsVersion, !isPhoenix)
        && newSectionSize(change.bytes, 0, volumeRecord.ffsVersion) == (UINT32)change.bytes.size();
    if (isSection)
        return UString();
    return UString("The new data isn't a whole section with its header. To give a section other data, replace its "
                   "body");
}

// Why a change can't be together with one that is in the list
static UString conflictOf(const TreeModel & model, const ImageChange & change, const ImageChange & other)
{
    UString second = nameOf(model, other.index) + UString(" is ") + deedOf(other.kind);
    if (isInsertion(other.kind))
        second = UString("something is inserted at ") + nameOf(model, other.index);
    return cantBeDone(model, change) + UString(", as ") + second + UString(" already");
}

// Whether the builder takes changes together. Without a conflict there is none among fewer of them either
static bool fitTogether(const TreeModel & model, const std::vector<ImageChange> & changes)
{
    return FfsBuilder(&model).check(model.index(0, 0), itemChangesOf(changes)).error == ReplaceErrors::None;
}

// How many changes, from the first one on, can be together with others. Each check goes through the whole tree, so
// all are tried first, and then half of those between the ones that fit and the ones that don't
static size_t countFitting(const TreeModel & model, const std::vector<ImageChange> & others,
                           const std::vector<ImageChange> & changes)
{
    size_t fitting = 0;
    size_t tooMany = changes.size() + 1;
    size_t tried = changes.size();
    while (fitting + 1 < tooMany) {
        std::vector<ImageChange> together = others;
        together.insert(together.end(), changes.begin(), changes.begin() + (std::ptrdiff_t)tried);
        if (fitTogether(model, together))
            fitting = tried;
        else
            tooMany = tried;
        tried = fitting + (tooMany - fitting) / 2;
    }
    return fitting;
}

static bool isKnownKind(const UINT8 kind)
{
    return kind >= ChangeKinds::Replace && kind <= ChangeKinds::Keep;
}

// Why a change can't be added, and the number of the one in the list that it can't be together with, or 0
UString BuildSession::problemWith(const ImageChange & change, UINT32 & other) const
{
    other = 0;
    if (!isKnownKind(change.kind))
        return UString("This kind of change isn't known");
    const std::vector<ImageChange> alone(1, change);
    const UINT8 fault = FfsBuilder(model).check(model->index(0, 0), itemChangesOf(alone)).error;
    if (fault != ReplaceErrors::None)
        return faultOf(*model, change, fault);
    const UString dataFault = dataFaultOf(*model, change);
    if (!dataFault.isEmpty())
        return dataFault;
    const size_t fitting = countFitting(*model, alone, changes());
    if (fitting < entries.size()) {
        const NumberedChange & against = entries[fitting].numbered;
        std::vector<ImageChange> both = alone;
        both.push_back(against.change);
        if (!fitTogether(*model, both)) {
            other = against.number;
            return conflictOf(*model, change, against.change);
        }
    }
    return nameOf(*model, change.index) + UString(" can't be changed together with the others in the list");
}

// Whether a kind of change makes sense for the type of an item. The builder would take more, such as other bytes
// for a single entry of a table, but nobody could tell what that leads to
static bool suitsType(const TreeModel & model, const UModelIndex & index, const UINT8 kind)
{
    const UINT8 type = model.type(index);
    const bool isPart = type == Types::File || type == Types::Section;
    const bool isVolumeOrPart = isPart || type == Types::Volume;
    const bool isMicrocode = type == Types::IntelMicrocode || type == Types::AmdMicrocode;
    switch (kind) {
        case ChangeKinds::Replace:
            return isVolumeOrPart || isMicrocode || type == Types::Region || type == Types::Padding;
        case ChangeKinds::ReplaceBody:  return isVolumeOrPart && !model.hasEmptyHeader(index);
        case ChangeKinds::InsertBefore:
        case ChangeKinds::InsertBehind:
        case ChangeKinds::Remove:       return isPart || type == Types::IntelMicrocode;
        case ChangeKinds::InsertInto:
        case ChangeKinds::Keep:         return isVolumeOrPart;
    }
    return false;
}

bool BuildSession::allows(const UModelIndex & index, const UINT8 kind) const
{
    if (!index.isValid() || !suitsType(*model, index, kind))
        return false;
    // Data that is large enough for whatever can go there, as only the item is in question
    const ImageChange change = { kind, index, UByteArray(LARGEST_NEW_HEADER, '\0'), UString() };
    const ItemChanges changes = itemChangesOf(std::vector<ImageChange>(1, change));
    return FfsBuilder(model).checkAlone(model->index(0, 0), changes) == ReplaceErrors::None;
}

size_t BuildSession::addFitting(const std::vector<ImageChange> & changes, UString & problem, UINT32 & other)
{
    problem = UString();
    other = 0;
    const size_t fitting = countFitting(*model, this->changes(), changes);
    size_t count = 0;
    while (count < fitting && isKnownKind(changes[count].kind) && dataFaultOf(*model, changes[count]).isEmpty()) {
        lastNumber++;
        const Entry entry = { { lastNumber, changes[count] }, lastNumber };
        entries.push_back(entry);
        count++;
    }
    if (count < changes.size())
        problem = problemWith(changes[count], other);
    return count;
}

UINT32 BuildSession::add(const ImageChange & change, UString & problem)
{
    UINT32 other = 0;
    if (addFitting(std::vector<ImageChange>(1, change), problem, other) == 0)
        return 0;
    return lastNumber;
}

UINT32 BuildSession::addAll(const std::vector<ImageChange> & changes, UString & problem)
{
    problem = UString();
    if (changes.empty()) {
        problem = UString("There are no changes to add");
        return 0;
    }
    const std::vector<Entry> before = entries;
    const UINT32 first = lastNumber + 1;
    UINT32 other = 0;
    if (addFitting(changes, problem, other) < changes.size()) {
        entries = before;
        return 0;
    }
    for (size_t i = before.size(); i < entries.size(); i++)
        entries[i].step = first;
    return first;
}

bool BuildSession::takeBack(const UINT32 number)
{
    for (size_t i = 0; i < entries.size(); i++) {
        if (entries[i].numbered.number != number)
            continue;
        entries.erase(entries.begin() + (std::ptrdiff_t)i);
        return true;
    }
    return false;
}

bool BuildSession::takeBackLast()
{
    if (entries.empty())
        return false;
    const UINT32 step = entries.back().step;
    while (!entries.empty() && entries.back().step == step)
        entries.pop_back();
    return true;
}

std::vector<NumberedChange> BuildSession::list() const
{
    std::vector<NumberedChange> numbered;
    for (size_t i = 0; i < entries.size(); i++)
        numbered.push_back(entries[i].numbered);
    return numbered;
}

std::vector<ImageChange> BuildSession::changes() const
{
    std::vector<ImageChange> list;
    for (size_t i = 0; i < entries.size(); i++)
        list.push_back(entries[i].numbered.change);
    return list;
}
