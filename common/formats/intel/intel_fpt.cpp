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
#include "../../ffs.h"
#include "../../iteminfo.h"
#include "../../messagenumbers.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../utility.h"
#include "intel_bpdt.h"
#include "intel_cpd.h"
#include "intel_cse_extension.h"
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

struct FPT_PARTITION_INFO {
    FPT_HEADER_ENTRY ptEntry;
    UINT8 type;
    UModelIndex index;
    size_t container; // For a partition nested in another one, the index of that one in the partition map
    bool unlisted;    // Found behind the last partition of the table, which has no entry for it
    // A partition goes before the ones it holds, which start where it does or later and are smaller
    friend bool operator<(const FPT_PARTITION_INFO & lhs, const FPT_PARTITION_INFO & rhs)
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
static UString fitcVersionInfo(const UINT16 major, const UINT16 minor, const UINT16 hotfix, const UINT16 build)
{
    if ((major & minor & hotfix & build) == 0xFFFF)
        return UString("FITC version: not set, all FFh\n");
    return usprintf("FITC version: %u.%u.%u.%u\n", major, minor, hotfix, build);
}

// Whether an entry leads to a partition. Absent and erased ones stay in the table only
static bool fptEntryValid(const FPT_HEADER_ENTRY & entry)
{
    return entry.Offset != 0 && entry.Offset != 0xFFFFFFFF && entry.Size != 0 && entry.EntryValid != 0xFF;
}

// The header and the entries of the partition table at the offset, or nothing when none is there
static UByteArray fptBytes(const UByteArray & data, const UINT64 offset)
{
    FPT_HEADER header;
    if (!ByteReader(data).read(offset, header)
        || header.Signature != FPT_HEADER_SIGNATURE
        || header.NumEntries >= 0x100)
        return UByteArray();
    const UINT64 size = sizeof(FPT_HEADER) + (UINT64)header.NumEntries * sizeof(FPT_HEADER_ENTRY);
    return offset + size <= (UINT64)data.size() ? data.mid((int)offset, (int)size) : UByteArray();
}

// Code partitions of newer update images can hold boot partitions, with a BPDT at the start that lists them
static bool startsWithBpdt(const UByteArray & partition)
{
    BPDT_HEADER header;
    return ByteReader(partition).read(0, header)
        && (header.Signature == BPDT_GREEN_SIGNATURE || header.Signature == BPDT_YELLOW_SIGNATURE)
        && (header.HeaderVersion == BPDT_HEADER_VERSION_1 || header.HeaderVersion == BPDT_HEADER_VERSION_2);
}

// The size of the code partition at the offset given, which the partition info in its manifest holds, in one
// extension or a newer one. It is 0 without a manifest that gives one, or when the partition doesn't fit
static UINT32 cpdPartitionSize(const UByteArray & region, const UINT64 offset)
{
    const ByteReader reader(region);
    CPD_REV1_HEADER header;
    if (!reader.read(offset, header)
        || header.Signature != CPD_SIGNATURE
        || (header.HeaderVersion != 1 && header.HeaderVersion != 2))
        return 0;

    // The manifest is the first module
    const UINT64 tableHeaderSize = header.HeaderVersion == 2 ? sizeof(CPD_REV2_HEADER) : sizeof(CPD_REV1_HEADER);
    const UINT64 tableSize = tableHeaderSize + (UINT64)header.NumEntries * sizeof(CPD_ENTRY);
    CPD_ENTRY entry;
    if (header.NumEntries == 0
        || !reader.read(offset + tableHeaderSize, entry)
        || !uFromLatin1(reinterpret_cast<const char*>(entry.EntryName), sizeof(entry.EntryName)).endsWith(".man"))
        return 0;
    const UINT64 manifest = offset + entry.Offset.Offset;
    const UINT64 manifestEnd = manifest + entry.Length;
    CPD_MANIFEST_HEADER manifestHeader;
    if (!reader.read(manifest, manifestHeader) || manifestHeader.HeaderId != ME_MANIFEST_HEADER_ID)
        return 0;

    UINT32 size = 0;
    UINT64 position = manifest + (UINT64)manifestHeader.HeaderLength * sizeof(UINT32);
    CPD_EXTENTION_HEADER extension;
    while (size == 0 && position + sizeof(extension) <= manifestEnd && reader.read(position, extension)) {
        CPD_EXT_PARTITION_INFO partitionInfo;
        CPD_EXT_IFWI_PARTITION_MANIFEST partitionManifest;
        if (extension.Type == CPD_EXT_TYPE_PARTITION_INFO && reader.read(position, partitionInfo))
            size = partitionInfo.PartitionLength;
        else if (extension.Type == CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST
                 && reader.read(position, partitionManifest))
            size = partitionManifest.CompletePartitionLength;
        if (extension.Length < sizeof(extension))
            break;
        position += extension.Length;
    }

    // A partition holds its whole table and manifest
    if (size < tableSize || offset + size < manifestEnd || offset + size > (UINT64)region.size())
        return 0;
    return size;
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

static UString fptPartitionTypeLine(const UINT8 type)
{
    return usprintf("Partition type: %02Xh (%s)", type,
                    fptPartitionTypes[std::min((UINT32)type, KNOWN_FPT_PARTITION_TYPES)].name);
}

// Adds an FPT partition, and what its first ownSize bytes hold: the CPD or BPDT of a code partition, or a backup
// of the partition table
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
    UString info = unlisted ? UString("FPT entry: absent") : fptPartitionTypeLine(entry.Type);
    CPD_MANIFEST_HEADER manifest;
    UByteArray manifestName;
    const bool hasManifest = entry.Type == 0 && meManifestAt(contents, 0, manifest, manifestName);
    if (hasManifest)
        info += UString("\n") + meManifestInfo(manifest);
    UModelIndex index = context.model->addItem(offset, Types::FptPartition, subtype, name, UString(), info,
                                               UByteArray(), partition, UByteArray(), Fixed, parent);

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
        parseMeCodePartition(context, contents, index);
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
            UByteArray primaryTable = fptBytes(region, 0);
            if (primaryTable.isEmpty())
                primaryTable = fptBytes(region, ME_ROM_BYPASS_VECTOR_SIZE);
            addFptBackup(context, backupTable, primaryTable, 0, index);
            if (backupTable.size() < contents.size())
                addPadding(context.model, (UINT32)backupTable.size(), contents.mid(backupTable.size()), index);
        }
    }
    return index;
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

    // Get info
    UByteArray header = region.left(romBypassVectorSize + sizeof(FPT_HEADER));
    UByteArray body = region.mid(header.size(), ptBodySize);

    UString info;

    // Special case of FPT header version 2.1, which is as long as the others
    FPT_HEADER_21 ptHeader21;
    if (ptHeader.HeaderVersion == FPT_HEADER_VERSION_21 && reader.read(romBypassVectorSize, ptHeader21)) {

        info = usprintf(
            "ROM bypass vector: %s\nNumber of entries: %u\nHeader version: %02Xh\nEntry version: %02Xh\n"
            "Header length: %02Xh\nFlags: %Xh\nTicks to add: %04Xh\nTokens to add: %04Xh\nSPS flags: %Xh\n",
            (romBypassVectorSize ? "present" : "absent"), ptHeader21.NumEntries, ptHeader21.HeaderVersion,
            ptHeader21.EntryVersion, ptHeader21.HeaderLength, ptHeader21.Flags, ptHeader21.TicksToAdd,
            ptHeader21.TokensToAdd, ptHeader21.SPSFlags);
        info += fitcVersionInfo(ptHeader21.FitcMajor, ptHeader21.FitcMinor, ptHeader21.FitcHotfix,
                                ptHeader21.FitcBuild)
            + usprintf("CRC32 checksum: %08Xh", ptHeader21.HeaderCrc32);

        // The CRC32 covers the header and the entries, with its own field zeroed
        UByteArray covered = region.mid(romBypassVectorSize, sizeof(FPT_HEADER_21) + ptBodySize);
        memset(covered.data() + offsetof(FPT_HEADER_21, HeaderCrc32), 0, sizeof(ptHeader21.HeaderCrc32));
        const UINT32 calculated =
            (UINT32)crc32(0, reinterpret_cast<const UINT8*>(covered.constData()), (UINT32)covered.size());
        info += (calculated == ptHeader21.HeaderCrc32) ? UString(", valid")
                                                       : usprintf(", invalid, should be %08Xh", calculated);
        if (checksumValid)
            *checksumValid = calculated == ptHeader21.HeaderCrc32;
    }
    // Default handling for all other versions, may be too generic in some corner cases
    else {
        info = usprintf(
            "ROM bypass vector: %s\nNumber of entries: %u\nHeader version: %02Xh\nEntry version: %02Xh\n"
            "Header length: %02Xh\nFlash cycle life: %04Xh\nFlash cycle limit: %04Xh\nUMA size: %Xh\nFlags: %Xh\n",
            (romBypassVectorSize ? "present" : "absent"), ptHeader.NumEntries, ptHeader.HeaderVersion,
            ptHeader.EntryVersion, ptHeader.HeaderLength, ptHeader.FlashCycleLife, ptHeader.FlashCycleLimit,
            ptHeader.UmaSize, ptHeader.Flags);
        info += fitcVersionInfo(ptHeader.FitcMajor, ptHeader.FitcMinor, ptHeader.FitcHotfix, ptHeader.FitcBuild)
            + usprintf("Checksum: %02Xh", ptHeader.HeaderChecksum);

        // The checksum covers the header length bytes up to the end of the header, so a header length of 30h
        // takes in the ROM bypass vector. Another length leaves nothing known to check
        if (ptHeader.HeaderLength >= sizeof(FPT_HEADER)
            && ptHeader.HeaderLength <= romBypassVectorSize + sizeof(FPT_HEADER)) {
            const UINT32 bypassBytes = ptHeader.HeaderLength - sizeof(FPT_HEADER);
            UByteArray covered = region.mid(romBypassVectorSize - bypassBytes, ptHeader.HeaderLength);
            memset(covered.data() + bypassBytes + offsetof(FPT_HEADER, HeaderChecksum), 0,
                   sizeof(ptHeader.HeaderChecksum));
            const UINT8 calculated =
                calculateChecksum8(reinterpret_cast<const UINT8*>(covered.constData()), (UINT32)covered.size());
            info += (calculated == ptHeader.HeaderChecksum) ? UString(", valid")
                                                            : usprintf(", invalid, should be %02Xh", calculated);
            if (checksumValid)
                *checksumValid = calculated == ptHeader.HeaderChecksum;
        }
    }

    if (primaryTable != NULL) {
        info = UString("Matches the primary table: ")
            + UString(region.mid(romBypassVectorSize, primaryTable->size()) == *primaryTable ? "yes\n" : "no\n")
            + info;
    }

    // Add tree item
    return context.model->addItem(
        localOffset, Types::FptStore, primaryTable != NULL ? Subtypes::BackupFptStore : Subtypes::PrimaryFptStore,
        UString("FPT partition table"), UString(), info, header, body, UByteArray(), Fixed, parent);
}

// Adds an entry of a partition table
static UModelIndex addFptEntry(ParserContext & context, const FPT_HEADER_ENTRY & entry, const UINT32 offset,
                               const UModelIndex & table)
{
    const UString info = usprintf("Partition offset: %Xh\nPartition length: %Xh\n", entry.Offset, entry.Size)
        + fptPartitionTypeLine(entry.Type);
    return context.model->addItem(
        offset, Types::FptEntry, fptEntryValid(entry) ? Subtypes::ValidFptEntry : Subtypes::InvalidFptEntry,
        visibleAsciiOrHex(reinterpret_cast<const UINT8*>(entry.Name), 4), UString(), info, UByteArray(),
        UByteArray(reinterpret_cast<const char*>(&entry), sizeof(FPT_HEADER_ENTRY)), UByteArray(), Fixed, table);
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
    if (ptHeader.NumEntries >= 0x100) {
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
    std::vector<FPT_PARTITION_INFO> partitions;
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
            FPT_PARTITION_INFO partition = { };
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
        FPT_PARTITION_INFO partition = { };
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
    std::vector<FPT_PARTITION_INFO> consistent;
    std::vector<FPT_PARTITION_INFO> nested;
    for (size_t i = 0; i < partitions.size(); i++) {
        FPT_PARTITION_INFO & partition = partitions[i];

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
            context.msgError(FptMessages::PartitionTooBig,
                             UString("FPT partition can't fit into the region, truncated"), partition.index);
            partition.ptEntry.Size = (UINT32)region.size() - (UINT32)partition.ptEntry.Offset;
        }

        // Check for intersection with the previous partition
        const UINT32 previousPartitionEnd =
            consistent.empty() ? ptSize : consistent.back().ptEntry.Offset + consistent.back().ptEntry.Size;

        // A partition with children that starts in the previous one takes precedence there as its child, cut at
        // its end. Update partitions hold the code partitions they update, and a debug launch module can sit in
        // the unused end of a code partition. Copies of the previous partition add nothing and are skipped
        if (partition.ptEntry.Offset < previousPartitionEnd) {
            const FPT_PARTITION_INFO & previous = consistent.back();
            const size_t container = consistent.size() - 1;
            const UINT32 nestedEnd = (!nested.empty() && nested.back().container == container)
                ? nested.back().ptEntry.Offset + nested.back().ptEntry.Size
                : previous.ptEntry.Offset;
            if (partition.ptEntry.Offset >= nestedEnd
                && fptPartitionHasCpd(region, partition.ptEntry)
                && (partition.ptEntry.Offset != previous.ptEntry.Offset
                    || partition.ptEntry.Size != previous.ptEntry.Size)) {
                if (partition.ptEntry.Offset + partition.ptEntry.Size > previousPartitionEnd) {
                    context.msgError(FptMessages::PartitionCrossesEnd,
                                     UString("FPT partition crosses the end of the one it starts in, truncated"),
                                     partition.index);
                    partition.ptEntry.Size = previousPartitionEnd - partition.ptEntry.Offset;
                }
                partition.container = container;
                nested.push_back(partition);
                continue;
            }
        }
        if (partition.ptEntry.Offset < previousPartitionEnd) {
            // Check if the partition is located inside the previous one
            if (partition.ptEntry.Offset + partition.ptEntry.Size <= previousPartitionEnd) {
                context.msgInfo(FptMessages::PartitionInsideAnother,
                                UString("FPT partition is located inside another FPT partition, skipped"),
                                partition.index);
                continue;
            }
            else {
                context.msgError(FptMessages::PartitionsOverlap,
                                 UString("FPT partition intersects with previous one, skipped"), partition.index);
                continue;
            }
        }
        // Check for padding between the previous partition and this one
        else if (partition.ptEntry.Offset > previousPartitionEnd) {
            FPT_PARTITION_INFO padding = { };
            padding.ptEntry.Offset = previousPartitionEnd;
            padding.ptEntry.Size = partition.ptEntry.Offset - previousPartitionEnd;
            padding.type = Types::Padding;
            consistent.push_back(padding);
        }
        consistent.push_back(partition);
    }
    partitions.swap(consistent);

    // Without any valid partition, the rest of the region after the partition table becomes a single padding
    FPT_PARTITION_INFO padding = { };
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
    FPT_PARTITION_INFO unlisted = { };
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
        unlistedOffset =
            firstUnlisted + ((unlistedOffset + unlisted.ptEntry.Size - firstUnlisted + 0xFFF) & ~0xFFFULL);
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
        if (partitions[i].type == Types::FptPartition) {
            // Partitions nested in this one follow it in offset order, and its own contents end where they start
            const size_t firstNested = nextNested;
            while (nextNested < nested.size() && nested[nextNested].container == i) {
                nextNested++;
            }
            const UINT32 start = partitions[i].ptEntry.Offset;
            const UINT32 ownSize =
                firstNested < nextNested ? nested[firstNested].ptEntry.Offset - start : partitions[i].ptEntry.Size;
            UModelIndex partitionIndex =
                addFptPartition(context, region, partitions[i].ptEntry, ownSize, localOffset + start, parent,
                                meVersion, partitions[i].unlisted);
            if (firstNested == nextNested) {
                continue;
            }

            // Without contents of its own, the start of the partition before the nested ones becomes a padding
            if (ownSize > 0 && context.model->rowCount(partitionIndex) == 0) {
                addPadding(context.model, 0, region.mid(start, ownSize), partitionIndex);
            }
            UINT32 end = ownSize;
            for (size_t j = firstNested; j < nextNested; j++) {
                const UINT32 nestedOffset = nested[j].ptEntry.Offset - start;
                if (nestedOffset > end) {
                    addPadding(context.model, end, region.mid(start + end, nestedOffset - end), partitionIndex);
                }
                addFptPartition(context, region, nested[j].ptEntry, nested[j].ptEntry.Size, nestedOffset,
                                partitionIndex, meVersion);
                end = nestedOffset + nested[j].ptEntry.Size;
            }
            if (end < partitions[i].ptEntry.Size) {
                addPadding(context.model, end, region.mid(start + end, partitions[i].ptEntry.Size - end),
                           partitionIndex);
            }
        }
        else if (partitions[i].type == Types::FptStore) {
            addFptBackup(context, backupTable, primaryTable, localOffset + partitions[i].ptEntry.Offset, parent);
        }
        else if (partitions[i].type == Types::Padding) {
            const FPT_HEADER_ENTRY & entry = partitions[i].ptEntry;
            addPadding(context.model, localOffset + entry.Offset, region.mid(entry.Offset, entry.Size), parent);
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
