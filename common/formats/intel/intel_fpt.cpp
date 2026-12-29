/* intel_fpt.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The partition tables (FPT) of ME regions, their entries and partitions.
 */

#include "intel_fpt.h"

#include <algorithm>
#include <map>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../utility.h"
#include "intel_bpdt.h"
#include "intel_cpd.h"
#include "intel_cse_extension.h"
#include "intel_cse_fs.h"
#include "intel_me_code.h"
#include "intel_me_manifest.h"

static UModelIndex addFptPartition(ParserContext & context, const UByteArray & region,
                                   const FPT_HEADER_ENTRY & entry, const UINT32 ownSize, const UINT32 offset,
                                   const UModelIndex & parent, UString & meVersion, const bool unlisted = false);
static UModelIndex addFptStore(ParserContext & context, const UByteArray & region,
                               const UINT32 romBypassVectorSize, const UINT32 localOffset,
                               const UModelIndex & parent, const UByteArray* primaryTable, bool* checksumValid);
static UModelIndex addFptEntry(ParserContext & context, const FPT_HEADER_ENTRY & entry, const UINT32 offset,
                               const UModelIndex & table);
static void addFptBackup(ParserContext & context, const UByteArray & backupTable, const UByteArray & primaryTable,
                         const UINT32 localOffset, const UModelIndex & parent);

struct FptPartitionInfo {
    FPT_HEADER_ENTRY ptEntry;
    UINT8 type;
    UModelIndex index;
    size_t container; // For a partition nested in another one, the index of that one in the partition map
    bool unlisted;    // Found behind the last partition of the table, which has no entry for it
    UINT32 cutOff;    // For a nested one, the bytes its entry reserves behind the end of the outer one
    // A partition goes before the ones it holds, which start where it does or later and are smaller
    friend bool operator<(const FptPartitionInfo & lhs, const FptPartitionInfo & rhs)
    {
        return lhs.ptEntry.Offset < rhs.ptEntry.Offset
            || (lhs.ptEntry.Offset == rhs.ptEntry.Offset && lhs.ptEntry.Size > rhs.ptEntry.Size);
    }
};

// Code partitions that start with a CPD get its modules as children
static bool fptPartitionHasCpd(const UByteArray & region, const FPT_HEADER_ENTRY & entry)
{
    UINT32 signature = 0;
    return entry.Type == 0
        && entry.Size >= sizeof(UINT32)
        && ByteReader(region).read(entry.Offset, signature)
        && signature == CPD_SIGNATURE;
}

// The version of the tool that made the image. Some tables were written without one, which left the field blank
static void addFitcVersion(ItemInfo & info, const UINT16 major, const UINT16 minor, const UINT16 hotfix,
                           const UINT16 build)
{
    if ((major & minor & hotfix & build) == FPT_FITC_VERSION_NOT_SET) {
        info.text("FITC version", UString("not set, all FFh"));
        return;
    }
    info.text("FITC version", usprintf("%u.%u.%u.%u", major, minor, hotfix, build));
}

// Whether an entry leads to a partition. Absent and erased ones stay in the table only
static bool fptEntryValid(const FPT_HEADER_ENTRY & entry)
{
    return entry.Offset != 0
        && entry.Offset != FPT_ENTRY_OFFSET_ERASED
        && entry.Size != 0
        && entry.EntryValid != FPT_ENTRY_NOT_VALID;
}

// The header and the entries of the partition table at the offset, or nothing when none is there
static UByteArray fptBytes(const UByteArray & data, const UINT64 offset)
{
    FPT_HEADER header;
    if (!ByteReader(data).read(offset, header)
        || header.Signature != FPT_HEADER_SIGNATURE
        || header.NumEntries >= FPT_ENTRIES_LIMIT)
        return UByteArray();
    const UINT64 size = sizeof(FPT_HEADER) + (UINT64)header.NumEntries * sizeof(FPT_HEADER_ENTRY);
    return offset + size <= (UINT64)data.size() ? data.mid((int)offset, (int)size) : UByteArray();
}

// The table at the start of the region or behind its ROM bypass vector
static UByteArray primaryFptBytes(const UByteArray & region)
{
    const UByteArray table = fptBytes(region, 0);
    return table.isEmpty() ? fptBytes(region, ME_ROM_BYPASS_VECTOR_SIZE) : table;
}

// The glue partition of ME 6, or nothing when the table of the region has none
static UByteArray fptGluePartition(const UByteArray & region)
{
    const UByteArray table = primaryFptBytes(region);
    const ByteReader reader(table);
    FPT_HEADER_ENTRY entry;
    for (UINT64 offset = sizeof(FPT_HEADER); reader.read(offset, entry); offset += sizeof(entry)) {
        if (fptEntryValid(entry)
            && memcmp(entry.Name, "GLUT", sizeof(entry.Name)) == 0
            && ByteReader(region).fits(entry.Offset, entry.Size))
            return region.mid(entry.Offset, entry.Size);
    }
    return UByteArray();
}

// Code partitions of newer update images can hold boot partitions, with a BPDT at the start that lists them
static bool startsWithBpdt(const UByteArray & partition)
{
    BPDT_HEADER header;
    if (!ByteReader(partition).read(0, header))
        return false;
    const bool knownSignature =
        header.Signature == BPDT_GREEN_SIGNATURE || header.Signature == BPDT_YELLOW_SIGNATURE;
    const bool knownVersion =
        header.HeaderVersion == BPDT_HEADER_VERSION_1 || header.HeaderVersion == BPDT_HEADER_VERSION_2;
    return knownSignature && knownVersion;
}

// A code partition behind the last one of the table, with no entry of its own. The manifest gives its size, or in
// older firmware, the entry of the partition with the same name does
static bool findUnlistedPartition(const UByteArray & region, const UINT64 offset,
                                  const std::vector<FPT_HEADER_ENTRY> & entries, FPT_HEADER_ENTRY & partition)
{
    UINT32 size = cpdPartitionSize(region, offset);
    CPD_REV1_HEADER cpdHeader;
    CPD_MANIFEST_HEADER manifest;
    UByteArray name;
    if (size != 0 && ByteReader(region).read(offset, cpdHeader)) {
        name = UByteArray(reinterpret_cast<const char*>(cpdHeader.ShortName), sizeof(cpdHeader.ShortName));
    }
    else if (meManifestAt(region, offset, manifest, name)) {
        for (size_t i = 0; i < entries.size() && size == 0; i++) {
            if (fptEntryValid(entries[i])
                && memcmp(entries[i].Name, name.constData(), sizeof(entries[i].Name)) == 0
                && entries[i].Size >= (UINT64)manifest.Size * sizeof(UINT32)
                && offset + entries[i].Size <= (UINT64)region.size())
                size = entries[i].Size;
        }
    }
    if (size == 0)
        return false;
    memcpy(partition.Name, name.constData(), sizeof(partition.Name));
    partition.Offset = (UINT32)offset;
    partition.Size = size;
    return true;
}

static const struct {
    const char* name;
    UINT8 subtype;
} fptPartitionTypes[] = {
    { "code", Subtypes::CodeFptPartition },   { "data", Subtypes::DataFptPartition },
    { "NVRAM", Subtypes::NvramFptPartition }, { "generic", Subtypes::GenericFptPartition },
    { "EFFS", Subtypes::EffsFptPartition },   { "unknown", Subtypes::UnknownFptPartition },
};
#define KNOWN_FPT_PARTITION_TYPES 5U // All but the last one, which stands for the others

static void addFptPartitionType(ItemInfo & info, const UINT8 type)
{
    const char* name = fptPartitionTypes[std::min((UINT32)type, KNOWN_FPT_PARTITION_TYPES)].name;
    info.named("Partition type", type, UString(name), 2);
}

// Whether a partition that starts inside the one before it becomes that one's child: it has modules, starts behind
// the partitions nested there before it, and isn't a copy of the one before
static bool nestsInPrevious(const UByteArray & region, const FptPartitionInfo & partition,
                            const std::vector<FptPartitionInfo> & consistent,
                            const std::vector<FptPartitionInfo> & nested)
{
    const FptPartitionInfo & previous = consistent.back();
    UINT32 nestedEnd = previous.ptEntry.Offset;
    if (!nested.empty() && nested.back().container == consistent.size() - 1)
        nestedEnd = nested.back().ptEntry.Offset + nested.back().ptEntry.Size;
    const bool copy =
        partition.ptEntry.Offset == previous.ptEntry.Offset && partition.ptEntry.Size == previous.ptEntry.Size;
    return partition.ptEntry.Offset >= nestedEnd && fptPartitionHasCpd(region, partition.ptEntry) && !copy;
}

// Adds an FPT partition, and what its first ownSize bytes hold: the CPD, the modules of ME 6 to 10 or the BPDT of
// a code partition, a CSE file system, or a backup of the partition table
static UModelIndex addFptPartition(ParserContext & context, const UByteArray & region,
                                   const FPT_HEADER_ENTRY & entry, const UINT32 ownSize, const UINT32 offset,
                                   const UModelIndex & parent, UString & meVersion, const bool unlisted)
{
    UByteArray partition = region.mid(entry.Offset, entry.Size);
    UString name = visibleAsciiOrHex(reinterpret_cast<const UINT8*>(entry.Name), 4);
    // An empty partition says so in its subtype, as the info has the type anyway
    UINT8 subtype = fptPartitionTypes[std::min((UINT32)entry.Type, KNOWN_FPT_PARTITION_TYPES)].subtype;
    const UINT8 fill = getPaddingType(partition);
    if (!partition.isEmpty() && fill != Subtypes::DataPadding)
        subtype = fill == Subtypes::OnePadding ? Subtypes::OneFptPartition : Subtypes::ZeroFptPartition;
    const UByteArray contents = partition.left(ownSize);
    ItemInfo info;
    if (unlisted)
        info.text("FPT entry", UString("absent"));
    else
        addFptPartitionType(info, entry.Type);
    CPD_MANIFEST_HEADER manifest;
    UByteArray manifestName;
    const bool hasManifest = entry.Type == 0 && meManifestAt(contents, 0, manifest, manifestName);
    if (hasManifest)
        addMeManifestInfo(info, manifest);
    UModelIndex index = context.model->addItem(offset, Types::FptPartition, subtype, name, UString(), info.lines(),
                                               UByteArray(), partition, UByteArray(), parent);

    // Populate ME version from FTPR partition
    if (name == UString("FTPR")) {
        meVersion = getMeVersionFromPartition(partition);
    }

    // Parse code partition contents
    if (ownSize > 0 && fptPartitionHasCpd(region, entry)) {
        UModelIndex cpdIndex;
        parseCpdRegion(context, contents, 0, index, cpdIndex);
    }
    else if (hasManifest) {
        MeGlueTable glue;
        glue.bytes = fptGluePartition(region);
        glue.partitionOffset = entry.Offset;
        parseMeCodePartition(context, contents, index, glue);
    }
    else if (entry.Type == 0 && startsWithBpdt(contents)) {
        UModelIndex bpdtIndex;
        UString bpdtVersion;
        parseBpdtRegion(context, contents, 0, 0, index, bpdtIndex, bpdtVersion);
    }
    // Server firmware keeps a backup of the partition table in a partition of its own
    else if (name == UString("FPTB")) {
        const UByteArray backupTable = fptBytes(contents, 0);
        if (!backupTable.isEmpty()) {
            const UByteArray primaryTable = primaryFptBytes(region);
            addFptBackup(context, backupTable, primaryTable, 0, index);
            if (backupTable.size() < contents.size())
                addPadding(context.model, (UINT32)backupTable.size(), contents.mid(backupTable.size()), index);
        }
    }
    else if (entry.Type != 0) {
        parseCseFileSystem(context, contents, index);
    }
    return index;
}

// Adds a partition without others nested in it, which ends with its contents. Returns the size of the item
static UINT32 addWholeFptPartition(ParserContext & context, const UByteArray & region,
                                   const FptPartitionInfo & partition, const UINT32 offset,
                                   const UModelIndex & parent, UString & meVersion)
{
    FPT_HEADER_ENTRY entry = partition.ptEntry;
    if (entry.Type == 0)
        entry.Size = mePartitionUsedSize(region.mid(entry.Offset, entry.Size));
    const UModelIndex index =
        addFptPartition(context, region, entry, entry.Size, offset, parent, meVersion, partition.unlisted);
    const UINT32 reservedSize = partition.ptEntry.Size + partition.cutOff;
    if (entry.Size < reservedSize)
        context.model->addInfoLine(index, meReservedSizeInfo(reservedSize));
    return entry.Size;
}

// The fields of a header of version 21h, and its CRC32 of the header and the entries, with its own field zeroed.
// Returns whether the CRC32 matches
static bool addFpt21Header(ItemInfo & info, const UByteArray & table, const FPT_HEADER_21 & header)
{
    info.hex("Flags", header.Flags);
    info.hex("Ticks to add", header.TicksToAdd, 4);
    info.hex("Tokens to add", header.TokensToAdd, 4);
    info.hex("SPS flags", header.SPSFlags);
    addFitcVersion(info, header.FitcMajor, header.FitcMinor, header.FitcHotfix, header.FitcBuild);
    const UByteArray covered =
        withZeroedField(table, offsetof(FPT_HEADER_21, HeaderCrc32), sizeof(header.HeaderCrc32));
    const UINT32 calculated =
        (UINT32)crc32(0, reinterpret_cast<const UINT8*>(covered.constData()), (UINT32)covered.size());
    info.checksum("CRC32 checksum", header.HeaderCrc32, calculated, 8);
    return calculated == header.HeaderCrc32;
}

// The fields of an older header, and its checksum8 of HeaderLength bytes up to the end of the header, so a length
// of 30h takes in the ROM bypass vector. Another length leaves nothing known to check. Returns whether the
// checksum could be checked and matches
static bool addFptHeader(ItemInfo & info, const UByteArray & region, const UINT32 romBypassVectorSize,
                         const FPT_HEADER & header)
{
    info.hex("Flash cycle life", header.FlashCycleLife, 4);
    info.hex("Flash cycle limit", header.FlashCycleLimit, 4);
    info.hex("UMA size", header.UmaSize);
    info.hex("Flags", header.Flags);
    addFitcVersion(info, header.FitcMajor, header.FitcMinor, header.FitcHotfix, header.FitcBuild);
    const bool checkable = header.HeaderLength >= sizeof(FPT_HEADER)
        && header.HeaderLength <= romBypassVectorSize + sizeof(FPT_HEADER);
    if (!checkable) {
        info.hex("Checksum", header.HeaderChecksum, 2);
        return false;
    }
    const UINT32 bypassBytes = header.HeaderLength - sizeof(FPT_HEADER);
    const UByteArray covered =
        withZeroedField(region.mid(romBypassVectorSize - bypassBytes, header.HeaderLength),
                        bypassBytes + offsetof(FPT_HEADER, HeaderChecksum), sizeof(header.HeaderChecksum));
    const UINT8 calculated =
        calculateChecksum8(reinterpret_cast<const UINT8*>(covered.constData()), (UINT32)covered.size());
    info.checksum("Checksum", header.HeaderChecksum, calculated, 2);
    return calculated == header.HeaderChecksum;
}

// Adds the item of the partition table at the start of the region, behind the ROM bypass vector. For a backup, the
// info says whether it is a copy of the primary table
static UModelIndex addFptStore(ParserContext & context, const UByteArray & region,
                               const UINT32 romBypassVectorSize, const UINT32 localOffset,
                               const UModelIndex & parent, const UByteArray* primaryTable, bool* checksumValid)
{
    const ByteReader reader(region);
    FPT_HEADER ptHeader;
    if (!reader.read(romBypassVectorSize, ptHeader))
        return UModelIndex();
    const UINT32 ptBodySize = ptHeader.NumEntries * sizeof(FPT_HEADER_ENTRY);
    const UByteArray header = region.left(romBypassVectorSize + sizeof(FPT_HEADER));
    const UByteArray body = region.mid(header.size(), ptBodySize);

    // A backup says first whether it is a copy of the primary table
    ItemInfo info;
    if (primaryTable != NULL) {
        const bool matches = region.mid(romBypassVectorSize, primaryTable->size()) == *primaryTable;
        const char* answer = matches ? "yes" : "no";
        info.text("Matches the primary table", UString(answer));
    }
    const char* vector = romBypassVectorSize != 0 ? "present" : "absent";
    info.text("ROM bypass vector", UString(vector));
    info.number("Number of entries", ptHeader.NumEntries);
    info.hex("Header version", ptHeader.HeaderVersion, 2);
    info.hex("Entry version", ptHeader.EntryVersion, 2);
    info.hex("Header length", ptHeader.HeaderLength, 2);

    // Headers of version 21h are as long as the others, with other fields and a CRC32
    bool valid = false;
    FPT_HEADER_21 ptHeader21;
    if (ptHeader.HeaderVersion == FPT_HEADER_VERSION_21 && reader.read(romBypassVectorSize, ptHeader21)) {
        const UByteArray table = region.mid(romBypassVectorSize, sizeof(FPT_HEADER_21) + ptBodySize);
        valid = addFpt21Header(info, table, ptHeader21);
    }
    else {
        valid = addFptHeader(info, region, romBypassVectorSize, ptHeader);
    }
    if (checksumValid)
        *checksumValid = valid;

    const UINT8 subtype = primaryTable != NULL ? Subtypes::BackupFptStore : Subtypes::PrimaryFptStore;
    return context.model->addItem(localOffset, Types::FptStore, subtype, UString("FPT partition table"), UString(),
                                  info.lines(), header, body, UByteArray(), parent);
}

// An entry names the owner of its partition only in some tables; the others leave the field blank
static void addFptOwnerAndFlags(ItemInfo & info, const FPT_HEADER_ENTRY & entry)
{
    const UByteArray owner(entry.Owner, sizeof(entry.Owner));
    const bool blankOwner =
        owner == UByteArray(sizeof(entry.Owner), '\x00') || owner == UByteArray(sizeof(entry.Owner), '\xFF');
    if (!blankOwner)
        info.text("Owner", visibleAsciiOrHex(reinterpret_cast<const UINT8*>(entry.Owner), sizeof(entry.Owner)));

    std::vector<UString> flags;
    if (entry.CopyToDramCache)
        flags.push_back(UString("copy to DRAM cache"));
    if (entry.BuiltWithLength1)
        flags.push_back(UString("built with length 1"));
    if (entry.BuiltWithLength2)
        flags.push_back(UString("built with length 2"));
    info.names("Flags", flags);
}

// Adds an entry of a partition table
static UModelIndex addFptEntry(ParserContext & context, const FPT_HEADER_ENTRY & entry, const UINT32 offset,
                               const UModelIndex & table)
{
    ItemInfo info;
    info.hex("Partition offset", entry.Offset);
    if (entry.Size == FPT_ENTRY_SIZE_NOT_SET)
        info.named("Partition length", entry.Size, UString("not set"));
    else
        info.hex("Partition length", entry.Size);
    addFptPartitionType(info, entry.Type);
    addFptOwnerAndFlags(info, entry);
    const UINT8 subtype = fptEntryValid(entry) ? Subtypes::ValidFptEntry : Subtypes::InvalidFptEntry;
    return context.model->addItem(
        offset, Types::FptEntry, subtype, visibleAsciiOrHex(reinterpret_cast<const UINT8*>(entry.Name), 4),
        UString(), info.lines(), UByteArray(),
        UByteArray(reinterpret_cast<const char*>(&entry), sizeof(FPT_HEADER_ENTRY)), UByteArray(), table);
}

// Adds a backup of the partition table with its entries. The partitions come from the primary table only
static void addFptBackup(ParserContext & context, const UByteArray & backupTable, const UByteArray & primaryTable,
                         const UINT32 localOffset, const UModelIndex & parent)
{
    const UModelIndex index = addFptStore(context, backupTable, 0, localOffset, parent, &primaryTable, NULL);
    const ByteReader reader(backupTable);
    FPT_HEADER_ENTRY entry;
    for (UINT32 offset = sizeof(FPT_HEADER); reader.read(offset, entry); offset += sizeof(FPT_HEADER_ENTRY))
        addFptEntry(context, entry, offset, index);
}

USTATUS parseFptRegion(ParserContext & context, const UByteArray & region, const UModelIndex & parent,
                       UModelIndex & index, UString & meVersion, const UINT32 localOffset, bool* checksumValid,
                       const bool hasBackup)
{
    if (checksumValid)
        *checksumValid = false;

    // The partition table header starts the region or follows the ROM bypass vector
    const ByteReader reader(region);
    UINT32 signature = 0;
    const UINT32 romBypassVectorSize =
        (reader.read(0, signature) && signature == FPT_HEADER_SIGNATURE) ? 0 : ME_ROM_BYPASS_VECTOR_SIZE;
    FPT_HEADER ptHeader;
    if (!reader.read(romBypassVectorSize, ptHeader)) {
        context.msgError(FptMessages::TooSmallForHeader,
                         UString("Region too small to fit the FPT partition table header"), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // Check numEntries to be sane
    if (ptHeader.NumEntries >= FPT_ENTRIES_LIMIT) {
        context.msgError(FptMessages::TooManyEntries, UString("Too many FPT partition table entries"), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // Read the entries after the header
    UINT32 ptBodySize = ptHeader.NumEntries * sizeof(FPT_HEADER_ENTRY);
    UINT32 ptSize = romBypassVectorSize + sizeof(FPT_HEADER) + ptBodySize;
    std::vector<FPT_HEADER_ENTRY> entries;
    if (!reader.readArray(romBypassVectorSize + sizeof(FPT_HEADER), ptHeader.NumEntries, entries)) {
        context.msgError(FptMessages::TooSmallForTable,
                         UString("ME region too small to fit the FPT partition table"), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // Add tree item
    index = addFptStore(context, region, romBypassVectorSize, localOffset, parent, NULL, checksumValid);

    // Add partition table entries
    std::vector<FptPartitionInfo> partitions;
    UINT32 offset = romBypassVectorSize + sizeof(FPT_HEADER);
    if ((UINT64)ptSize >= reader.size()) {
        context.msgError(FptMessages::TableFillsRegion, UString("Corrupted ME region, too many header entries"),
                         parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    for (size_t i = 0; i < entries.size(); i++) {
        const UModelIndex entryIndex = addFptEntry(context, entries[i], offset, index);
        offset += sizeof(FPT_HEADER_ENTRY);

        // Add valid partitions
        if (fptEntryValid(entries[i])) { // Skip absent and invalid partitions
            // Add to partitions vector
            FptPartitionInfo partition = { };
            partition.type = Types::FptPartition;
            partition.ptEntry = entries[i];
            partition.index = entryIndex;
            partitions.push_back(partition);
        }
    }

    // The backup goes into the partition map like a partition, when it overlaps none of them
    const UByteArray primaryTable = region.mid(romBypassVectorSize, sizeof(FPT_HEADER) + ptBodySize);
    const UINT64 backupOffset = (UINT64)romBypassVectorSize + FPT_BACKUP_DISTANCE;
    const UByteArray backupTable = hasBackup ? fptBytes(region, backupOffset) : UByteArray();
    bool backupFits = !backupTable.isEmpty() && backupOffset >= ptSize;
    for (size_t i = 0; i < partitions.size(); i++) {
        const FPT_HEADER_ENTRY & entry = partitions[i].ptEntry;
        backupFits = backupFits
            && (entry.Offset >= backupOffset + backupTable.size()
                || (UINT64)entry.Offset + entry.Size <= backupOffset);
    }
    if (backupFits) {
        FptPartitionInfo partition = { };
        partition.type = Types::FptStore;
        partition.ptEntry.Offset = (UINT32)backupOffset;
        partition.ptEntry.Size = (UINT32)backupTable.size();
        partition.index = index;
        partitions.push_back(partition);
    }

    // Sort partitions by offset, equal ones in table order, then keep the ones that fit into the region and don't
    // intersect the previous one, with paddings between them. A single pass keeps tables with many invalid
    // entries from taking quadratic time
    std::stable_sort(partitions.begin(), partitions.end());
    std::vector<FptPartitionInfo> consistent;
    std::vector<FptPartitionInfo> nested;
    for (size_t i = 0; i < partitions.size(); i++) {
        FptPartitionInfo & partition = partitions[i];

        // Check intersection with the partition table header
        if (partition.ptEntry.Offset < ptSize) {
            context.msgError(FptMessages::PartitionOverlapsTable,
                             UString("ME partition has intersection with ME partition table, skipped"),
                             partition.index);
            continue;
        }

        // Check that the partition is fully present in the image
        if ((UINT64)partition.ptEntry.Offset + partition.ptEntry.Size > (UINT64)region.size()) {
            if ((UINT32)partition.ptEntry.Offset >= (UINT32)region.size()) {
                context.msgError(FptMessages::PartitionOutsideImage,
                                 UString("FPT partition is located outside of the opened image, skipped"),
                                 partition.index);
                continue;
            }
            // A partition without a size ends with the region, so no other one can start behind it
            const bool takesRest = partition.ptEntry.Size == FPT_ENTRY_SIZE_NOT_SET && i + 1 == partitions.size();
            if (!takesRest)
                context.msgError(FptMessages::PartitionTooBig,
                                 UString("FPT partition can't fit into the region, truncated"), partition.index);
            partition.ptEntry.Size = (UINT32)region.size() - (UINT32)partition.ptEntry.Offset;
        }

        // Check for intersection with the previous partition
        const UINT32 previousPartitionEnd =
            consistent.empty() ? ptSize : consistent.back().ptEntry.Offset + consistent.back().ptEntry.Size;

        // A partition with children that starts in the previous one takes precedence there as its child, cut at
        // its end. Update partitions hold the code partitions they update, and a debug launch module can sit in
        // the unused end of a code partition, with an entry that reserves bytes of the next partition too
        if (partition.ptEntry.Offset < previousPartitionEnd
            && nestsInPrevious(region, partition, consistent, nested)) {
            const UINT32 room = previousPartitionEnd - partition.ptEntry.Offset;
            if (partition.ptEntry.Size > room) {
                const UByteArray reserved = region.mid(partition.ptEntry.Offset, partition.ptEntry.Size);
                if (cpdContentsEnd(reserved) > room)
                    context.msgError(FptMessages::PartitionCrossesEnd,
                                     UString("FPT partition crosses the end of the one it starts in, truncated"),
                                     partition.index);
                partition.cutOff = partition.ptEntry.Size - room;
                partition.ptEntry.Size = room;
            }
            partition.container = consistent.size() - 1;
            nested.push_back(partition);
            continue;
        }
        if (partition.ptEntry.Offset < previousPartitionEnd) {
            // Inside the previous partition, or running past its end
            if (partition.ptEntry.Offset + partition.ptEntry.Size <= previousPartitionEnd)
                context.msgInfo(FptMessages::PartitionInsideAnother,
                                UString("FPT partition is located inside another FPT partition, skipped"),
                                partition.index);
            else
                context.msgError(FptMessages::PartitionsOverlap,
                                 UString("FPT partition intersects with previous one, skipped"), partition.index);
            continue;
        }
        // Check for padding between the previous partition and this one
        if (partition.ptEntry.Offset > previousPartitionEnd) {
            FptPartitionInfo padding = { };
            padding.ptEntry.Offset = previousPartitionEnd;
            padding.ptEntry.Size = partition.ptEntry.Offset - previousPartitionEnd;
            padding.type = Types::Padding;
            consistent.push_back(padding);
        }
        consistent.push_back(partition);
    }
    partitions.swap(consistent);

    // Without any valid partition, the rest of the region after the partition table becomes a single padding
    FptPartitionInfo padding = { };
    if (partitions.empty()) {
        padding.ptEntry.Offset = ptSize;
        padding.ptEntry.Size = ptSize < (UINT32)region.size() ? (UINT32)region.size() - ptSize : 0;
        padding.type = Types::Padding;
        partitions.push_back(padding);
    }
    // Update images hold more code partitions behind the last one of the table. Each starts at a 1000h boundary
    // counted from the first of them, with a padding before it when needed
    const UINT64 firstUnlisted = (UINT64)partitions.back().ptEntry.Offset + partitions.back().ptEntry.Size;
    UINT64 unlistedOffset = firstUnlisted;
    FptPartitionInfo unlisted = { };
    unlisted.type = Types::FptPartition;
    unlisted.unlisted = true;
    while (findUnlistedPartition(region, unlistedOffset, entries, unlisted.ptEntry)) {
        const UINT32 previousEnd = partitions.back().ptEntry.Offset + partitions.back().ptEntry.Size;
        if (unlistedOffset > previousEnd) {
            padding.ptEntry.Offset = previousEnd;
            padding.ptEntry.Size = (UINT32)unlistedOffset - previousEnd;
            padding.type = Types::Padding;
            partitions.push_back(padding);
        }
        partitions.push_back(unlisted);
        const UINT64 used = unlistedOffset + unlisted.ptEntry.Size - firstUnlisted;
        unlistedOffset = firstUnlisted
            + (used + FPT_UNLISTED_PARTITION_ALIGNMENT - 1)
                / FPT_UNLISTED_PARTITION_ALIGNMENT
                * FPT_UNLISTED_PARTITION_ALIGNMENT;
    }
    // Check for padding after the last partition
    if ((UINT32)partitions.back().ptEntry.Offset + (UINT32)partitions.back().ptEntry.Size
        < (UINT32)region.size()) {
        padding.ptEntry.Offset = partitions.back().ptEntry.Offset + partitions.back().ptEntry.Size;
        padding.ptEntry.Size = (UINT32)region.size() - padding.ptEntry.Offset;
        padding.type = Types::Padding;
        partitions.push_back(padding);
    }

    // Partition map is consistent
    size_t nextNested = 0;
    for (size_t i = 0; i < partitions.size(); i++) {
        const FPT_HEADER_ENTRY & entry = partitions[i].ptEntry;
        if (partitions[i].type == Types::FptStore) {
            addFptBackup(context, backupTable, primaryTable, localOffset + entry.Offset, parent);
            continue;
        }
        if (partitions[i].type == Types::Padding) {
            addPadding(context.model, localOffset + entry.Offset, region.mid(entry.Offset, entry.Size), parent);
            continue;
        }

        // Partitions nested in this one follow it in offset order, and its own contents end where they start
        const size_t firstNested = nextNested;
        while (nextNested < nested.size() && nested[nextNested].container == i)
            nextNested++;
        const UINT32 start = entry.Offset;
        if (firstNested == nextNested) {
            const UINT32 usedSize =
                addWholeFptPartition(context, region, partitions[i], localOffset + start, parent, meVersion);
            MePartitionGap gap = { start + usedSize, start + entry.Size, start + entry.Size };
            if (i + 1 < partitions.size() && partitions[i + 1].type == Types::Padding) {
                i += 1;
                gap.end += partitions[i].ptEntry.Size;
            }
            addMePartitionGap(context.model, region, gap, localOffset, parent);
            continue;
        }
        const UINT32 ownSize = nested[firstNested].ptEntry.Offset - start;
        const UModelIndex partitionIndex = addFptPartition(context, region, entry, ownSize, localOffset + start,
                                                           parent, meVersion, partitions[i].unlisted);

        // Without contents of its own, the start of the partition before the nested ones becomes a padding
        if (ownSize > 0 && context.model->rowCount(partitionIndex) == 0)
            addPadding(context.model, 0, region.mid(start, ownSize), partitionIndex);
        const UByteArray container = region.mid(start, entry.Size);
        for (size_t j = firstNested; j < nextNested; j++) {
            const UINT32 nestedOffset = nested[j].ptEntry.Offset - start;
            const UINT32 usedSize =
                addWholeFptPartition(context, region, nested[j], nestedOffset, partitionIndex, meVersion);
            MePartitionGap gap = { nestedOffset + usedSize, nestedOffset + nested[j].ptEntry.Size, entry.Size };
            if (j + 1 < nextNested)
                gap.end = nested[j + 1].ptEntry.Offset - start;
            addMePartitionGap(context.model, container, gap, 0, partitionIndex);
        }
    }

    // Without a version in FTPR, take the one of RBEP, or in firmware older than FTPR, of CODE
    const char* const versionPartitions[] = { "RBEP", "CODE" };
    for (size_t k = 0; k < sizeof(versionPartitions) / sizeof(versionPartitions[0]) && meVersion.isEmpty(); k++) {
        for (size_t i = 0; i < partitions.size() && meVersion.isEmpty(); i++) {
            const FPT_HEADER_ENTRY & entry = partitions[i].ptEntry;
            if (partitions[i].type == Types::FptPartition
                && memcmp(entry.Name, versionPartitions[k], sizeof(entry.Name)) == 0)
                meVersion = getMeVersionFromPartition(region.mid(entry.Offset, entry.Size));
        }
    }

    return U_SUCCESS;
}

USTATUS parseFptStore(ParserContext & context, const UByteArray & store, const UINT32 localOffset,
                      const UModelIndex & parent, UModelIndex & index, bool & checksumValid)
{
    UString meVersion;
    return parseFptRegion(context, store, parent, index, meVersion, localOffset, &checksumValid);
}
