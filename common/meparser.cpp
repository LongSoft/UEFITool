/* meparser.cpp

 Copyright (c) 2019, Nikolaj Schlej. All rights reserved.

 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php.

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include <algorithm>
#include <map>

#include "bytereader.h"
#include "ffs.h"
#include "formats/intel/intel_bpdt.h"
#include "formats/intel/intel_cpd.h"
#include "formats/intel/intel_cse_extension.h"
#include "formats/intel/intel_me_code.h"
#include "formats/intel/intel_me_manifest.h"
#include "iteminfo.h"
#include "me.h"
#include "meparser.h"
#include "messagenumbers.h"
#include "records.h"
#include "utility.h"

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

struct IFWI_PARTITION_INFO {
    IFWI_HEADER_ENTRY ptEntry;
    UINT8 type;
    UINT8 subtype;
    friend bool operator<(const IFWI_PARTITION_INFO & lhs, const IFWI_PARTITION_INFO & rhs)
    {
        return lhs.ptEntry.Offset < rhs.ptEntry.Offset;
    }
};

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

USTATUS MeParser::parseMeRegionBody(const UModelIndex & index)
{
    if (!ffsParser->nvramMeFitParsing)
        return U_SUCCESS;

    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    UString meVersion;
    USTATUS status = U_INVALID_ME_PARTITION_TABLE;
    bool parsing_done = false;

    // Obtain ME region
    UByteArray meRegion = model->body(index);
    const ByteReader reader(meRegion);

    // Check ME signature to determine its version
    // Try ME v11 and older layout, with the partition table at the start or after the ROM bypass vector
    {
        UINT32 signature = 0;
        UINT32 bypassedSignature = 0;
        if (!reader.read(0, signature) || !reader.read(ME_ROM_BYPASS_VECTOR_SIZE, bypassedSignature)) {
            ffsParser->msgError(MeMessages::TooSmallForBypassVector,
                                UString("ME region too small to fit ROM bypass vector"), index);
            status = U_INVALID_ME_PARTITION_TABLE;
            parsing_done = true;
        }
        else if (signature == FPT_HEADER_SIGNATURE || bypassedSignature == FPT_HEADER_SIGNATURE) {
            UModelIndex ptIndex;
            status = parseFptRegion(meRegion, index, ptIndex, meVersion);
            parsing_done = true;
        }
    }

    // Try IFWI 1.6, whose data partition always starts with an FPT. Any region has bytes where the layout keeps
    // the data partition's offset, so one that points outside the region only means the region isn't IFWI 1.6
    if (!parsing_done) {
        IFWI_16_LAYOUT_HEADER ifwi16Header;
        UINT32 signature = 0;
        if (!reader.read(0, ifwi16Header)) {
            ffsParser->msgError(MeMessages::TooSmallForIfwi16,
                                UString("ME region too small to fit IFWI 1.6 layout header"), index);
            status = U_INVALID_ME_PARTITION_TABLE;
            parsing_done = true;
        }
        else if (reader.read(ifwi16Header.DataPartition.Offset, signature) && signature == FPT_HEADER_SIGNATURE) {
            UModelIndex ptIndex;
            status = parseIfwi16Region(meRegion, index, ptIndex, meVersion);
            parsing_done = true;
        }
    }

    // Try IFWI 1.7, the same way
    if (!parsing_done) {
        IFWI_17_LAYOUT_HEADER ifwi17Header;
        UINT32 signature = 0;
        if (!reader.read(0, ifwi17Header)) {
            ffsParser->msgError(MeMessages::TooSmallForIfwi17,
                                UString("ME region too small to fit IFWI 1.7 layout header"), index);
            status = U_INVALID_ME_PARTITION_TABLE;
            parsing_done = true;
        }
        else if (reader.read(ifwi17Header.DataPartition.Offset, signature) && signature == FPT_HEADER_SIGNATURE) {
            UModelIndex ptIndex;
            status = parseIfwi17Region(meRegion, index, ptIndex, meVersion);
            parsing_done = true;
        }
    }

    // Something else entirely
    if (!parsing_done) {
        ffsParser->msgWarning(MeMessages::FormatUnknown, UString("Unknown ME region format"), index);
    }

    // Add version info
    if (meVersion.isEmpty()) {
        model->addInfo(index, UString("Version: unknown\n"));
    }
    else {
        model->addInfo(index, UString("Version: ") + meVersion + UString("\n"));
    }

    return status;
}

// The OSSE region is an IFWI 1.7 layout, with BPDTs in its boot partitions. The engine has no FTPR partition to
// give a version
USTATUS MeParser::parseOsseRegionBody(const UModelIndex & index)
{
    if (!ffsParser->nvramMeFitParsing)
        return U_SUCCESS;

    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    UModelIndex ptIndex;
    UString version;
    return parseIfwi17Region(model->body(index), index, ptIndex, version);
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
UModelIndex MeParser::addFptPartition(const UByteArray & region, const FPT_HEADER_ENTRY & entry,
                                      const UINT32 ownSize, const UINT32 offset, const UModelIndex & parent,
                                      UString & meVersion, const bool unlisted)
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
    UModelIndex index = model->addItem(offset, Types::FptPartition, subtype, name, UString(), info, UByteArray(),
                                       partition, UByteArray(), Fixed, parent);

    // Populate ME version from FTPR partition
    if (name == UString("FTPR")) {
        meVersion = getMeVersionFromPartition(partition);
    }

    // Parse code partition contents
    if (ownSize > 0 && fptPartitionHasCpd(region, entry)) {
        UModelIndex cpdIndex;
        parseCpdRegion(*ffsParser, contents, 0, index, cpdIndex);
    }
    else if (hasManifest) {
        parseMeCodePartition(*ffsParser, contents, index);
    }
    else if (entry.Type == 0 && startsWithBpdt(contents)) {
        UModelIndex bpdtIndex;
        UString bpdtVersion;
        parseBpdtRegion(*ffsParser, contents, 0, 0, index, bpdtIndex, bpdtVersion);
    }
    // Server firmware keeps a backup of the partition table in a partition of its own
    else if (name == UString("FPTB")) {
        const UByteArray backupTable = fptBytes(contents, 0);
        if (!backupTable.isEmpty()) {
            UByteArray primaryTable = fptBytes(region, 0);
            if (primaryTable.isEmpty())
                primaryTable = fptBytes(region, ME_ROM_BYPASS_VECTOR_SIZE);
            addFptBackup(backupTable, primaryTable, 0, index);
            if (backupTable.size() < contents.size())
                addPadding(model, (UINT32)backupTable.size(), contents.mid(backupTable.size()), index);
        }
    }
    return index;
}

// Adds the item of the partition table at the start of the region, behind the ROM bypass vector. For a backup, the
// info says whether it is a copy of the primary table
UModelIndex MeParser::addFptStore(const UByteArray & region, const UINT32 romBypassVectorSize,
                                  const UINT32 localOffset, const UModelIndex & parent,
                                  const UByteArray* primaryTable, bool* checksumValid)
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
    return model->addItem(
        localOffset, Types::FptStore, primaryTable != NULL ? Subtypes::BackupFptStore : Subtypes::PrimaryFptStore,
        UString("FPT partition table"), UString(), info, header, body, UByteArray(), Fixed, parent);
}

// Adds an entry of a partition table
UModelIndex MeParser::addFptEntry(const FPT_HEADER_ENTRY & entry, const UINT32 offset, const UModelIndex & table)
{
    const UString info = usprintf("Partition offset: %Xh\nPartition length: %Xh\n", entry.Offset, entry.Size)
        + fptPartitionTypeLine(entry.Type);
    return model->addItem(
        offset, Types::FptEntry, fptEntryValid(entry) ? Subtypes::ValidFptEntry : Subtypes::InvalidFptEntry,
        visibleAsciiOrHex(reinterpret_cast<const UINT8*>(entry.Name), 4), UString(), info, UByteArray(),
        UByteArray(reinterpret_cast<const char*>(&entry), sizeof(FPT_HEADER_ENTRY)), UByteArray(), Fixed, table);
}

// Adds a backup of the partition table with its entries. The partitions come from the primary table only
void MeParser::addFptBackup(const UByteArray & backupTable, const UByteArray & primaryTable,
                            const UINT32 localOffset, const UModelIndex & parent)
{
    const UModelIndex index = addFptStore(backupTable, 0, localOffset, parent, &primaryTable, NULL);
    const ByteReader reader(backupTable);
    FPT_HEADER_ENTRY entry;
    for (UINT32 offset = sizeof(FPT_HEADER); reader.read(offset, entry); offset += sizeof(FPT_HEADER_ENTRY))
        addFptEntry(entry, offset, index);
}

USTATUS MeParser::parseFptRegion(const UByteArray & region, const UModelIndex & parent, UModelIndex & index,
                                 UString & meVersion, const UINT32 localOffset, bool* checksumValid,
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
        ffsParser->msgError(FptMessages::TooSmallForHeader,
                            UString("Region too small to fit the FPT partition table header"), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // Check numEntries to be sane
    if (ptHeader.NumEntries >= 0x100) {
        ffsParser->msgError(FptMessages::TooManyEntries, UString("Too many FPT partition table entries"), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // Read the entries after the header
    UINT32 ptBodySize = ptHeader.NumEntries * sizeof(FPT_HEADER_ENTRY);
    UINT32 ptSize = romBypassVectorSize + sizeof(FPT_HEADER) + ptBodySize;
    std::vector<FPT_HEADER_ENTRY> entries;
    if (!reader.readArray(romBypassVectorSize + sizeof(FPT_HEADER), ptHeader.NumEntries, entries)) {
        ffsParser->msgError(FptMessages::TooSmallForTable,
                            UString("ME region too small to fit the FPT partition table"), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // Add tree item
    index = addFptStore(region, romBypassVectorSize, localOffset, parent, NULL, checksumValid);

    // Add partition table entries
    std::vector<FPT_PARTITION_INFO> partitions;
    UINT32 offset = romBypassVectorSize + sizeof(FPT_HEADER);
    if ((UINT64)ptSize >= reader.size()) {
        ffsParser->msgError(FptMessages::TableFillsRegion, UString("Corrupted ME region, too many header entries"),
                            parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    for (size_t i = 0; i < entries.size(); i++) {
        const UModelIndex entryIndex = addFptEntry(entries[i], offset, index);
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
            ffsParser->msgError(FptMessages::PartitionOverlapsTable,
                                UString("ME partition has intersection with ME partition table, skipped"),
                                partition.index);
            continue;
        }

        // Check that the partition is fully present in the image
        if ((UINT64)partition.ptEntry.Offset + partition.ptEntry.Size > (UINT64)region.size()) {
            if ((UINT32)partition.ptEntry.Offset >= (UINT32)region.size()) {
                ffsParser->msgError(FptMessages::PartitionOutsideImage,
                                    UString("FPT partition is located outside of the opened image, skipped"),
                                    partition.index);
                continue;
            }
            ffsParser->msgError(FptMessages::PartitionTooBig,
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
                    ffsParser->msgError(
                        FptMessages::PartitionCrossesEnd,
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
                ffsParser->msgInfo(FptMessages::PartitionInsideAnother,
                                   UString("FPT partition is located inside another FPT partition, skipped"),
                                   partition.index);
                continue;
            }
            else {
                ffsParser->msgError(FptMessages::PartitionsOverlap,
                                    UString("FPT partition intersects with previous one, skipped"),
                                    partition.index);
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
                addFptPartition(region, partitions[i].ptEntry, ownSize, localOffset + start, parent, meVersion,
                                partitions[i].unlisted);
            if (firstNested == nextNested) {
                continue;
            }

            // Without contents of its own, the start of the partition before the nested ones becomes a padding
            if (ownSize > 0 && model->rowCount(partitionIndex) == 0) {
                addPadding(model, 0, region.mid(start, ownSize), partitionIndex);
            }
            UINT32 end = ownSize;
            for (size_t j = firstNested; j < nextNested; j++) {
                const UINT32 nestedOffset = nested[j].ptEntry.Offset - start;
                if (nestedOffset > end) {
                    addPadding(model, end, region.mid(start + end, nestedOffset - end), partitionIndex);
                }
                addFptPartition(region, nested[j].ptEntry, nested[j].ptEntry.Size, nestedOffset, partitionIndex,
                                meVersion);
                end = nestedOffset + nested[j].ptEntry.Size;
            }
            if (end < partitions[i].ptEntry.Size) {
                addPadding(model, end, region.mid(start + end, partitions[i].ptEntry.Size - end), partitionIndex);
            }
        }
        else if (partitions[i].type == Types::FptStore) {
            addFptBackup(backupTable, primaryTable, localOffset + partitions[i].ptEntry.Offset, parent);
        }
        else if (partitions[i].type == Types::Padding) {
            const FPT_HEADER_ENTRY & entry = partitions[i].ptEntry;
            addPadding(model, localOffset + entry.Offset, region.mid(entry.Offset, entry.Size), parent);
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

USTATUS MeParser::parseIfwi16Region(const UByteArray & region, const UModelIndex & parent, UModelIndex & index,
                                    UString & meVersion)
{
    IFWI_16_LAYOUT_HEADER ifwiHeader;
    if (!ByteReader(region).read(0, ifwiHeader)) {
        ffsParser->msgError(IfwiMessages::V16TooSmall,
                            UString("ME region too small to fit IFWI 1.6 layout header"), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // Add header
    UINT32 ptSize = sizeof(IFWI_16_LAYOUT_HEADER);
    UByteArray header = region.left(ptSize);

    UString name = UString("IFWI 1.6 header");
    UString info = usprintf(
        "Data  partition offset: %Xh\nData  partition size:   %Xh\n"
        "Boot1 partition offset: %Xh\nBoot1 partition size:   %Xh\n"
        "Boot2 partition offset: %Xh\nBoot2 partition size:   %Xh\n"
        "Boot3 partition offset: %Xh\nBoot3 partition size:   %Xh\n"
        "Boot4 partition offset: %Xh\nBoot4 partition size:   %Xh\n"
        "Boot5 partition offset: %Xh\nBoot5 partition size:   %Xh\n"
        "Checksum: %" PRIX64 "h",
        ifwiHeader.DataPartition.Offset, ifwiHeader.DataPartition.Size, ifwiHeader.BootPartition[0].Offset,
        ifwiHeader.BootPartition[0].Size, ifwiHeader.BootPartition[1].Offset, ifwiHeader.BootPartition[1].Size,
        ifwiHeader.BootPartition[2].Offset, ifwiHeader.BootPartition[2].Size, ifwiHeader.BootPartition[3].Offset,
        ifwiHeader.BootPartition[3].Size, ifwiHeader.BootPartition[4].Offset, ifwiHeader.BootPartition[4].Size,
        ifwiHeader.Checksum);
    // Add tree item
    index = model->addItem(0, Types::IfwiHeader, 0, name, UString(), info, UByteArray(), header, UByteArray(),
                           Fixed, parent);

    std::vector<IFWI_PARTITION_INFO> partitions;
    // Add data partition
    {
        IFWI_PARTITION_INFO partition = { };
        partition.type = Types::IfwiPartition;
        partition.subtype = Subtypes::DataIfwiPartition;
        partition.ptEntry = ifwiHeader.DataPartition;
        partitions.push_back(partition);
    }
    // Add boot partitions
    for (UINT8 i = 0; i < 5; i++) {
        if (ifwiHeader.BootPartition[i].Offset != 0 && ifwiHeader.BootPartition[i].Offset != 0xFFFFFFFF) {
            IFWI_PARTITION_INFO partition = { };
            partition.type = Types::IfwiPartition;
            partition.subtype = Subtypes::BootIfwiPartition;
            partition.ptEntry = ifwiHeader.BootPartition[i];
            partitions.push_back(partition);
        }
    }

    // Sort partitions by offset, equal ones in table order, then keep the ones that fit into the region and don't
    // intersect the previous one, with paddings between them. A single pass keeps tables with many invalid
    // entries from taking quadratic time
    std::stable_sort(partitions.begin(), partitions.end());
    std::vector<IFWI_PARTITION_INFO> consistent;
    for (size_t i = 0; i < partitions.size(); i++) {
        IFWI_PARTITION_INFO & partition = partitions[i];

        // Check intersection with the partition table header
        if (partition.ptEntry.Offset < ptSize) {
            ffsParser->msgError(IfwiMessages::V16PartitionOverlapsHeader,
                                UString("IFWI partition has intersection with IFWI layout header, skipped"),
                                index);
            continue;
        }

        // Check that the partition is fully present in the image
        if ((UINT64)partition.ptEntry.Offset + partition.ptEntry.Size > (UINT64)region.size()) {
            if ((UINT32)partition.ptEntry.Offset >= (UINT32)region.size()) {
                ffsParser->msgError(IfwiMessages::V16PartitionOutsideImage,
                                    UString("IFWI partition is located outside of the opened image, skipped"),
                                    index);
                continue;
            }
            ffsParser->msgError(IfwiMessages::V16PartitionTooBig,
                                UString("IFWI partition can't fit into the region, truncated"), index);
            partition.ptEntry.Size = (UINT32)region.size() - (UINT32)partition.ptEntry.Offset;
        }

        // Check for intersection with the previous partition
        const UINT32 previousPartitionEnd =
            consistent.empty() ? ptSize : consistent.back().ptEntry.Offset + consistent.back().ptEntry.Size;
        if (partition.ptEntry.Offset < previousPartitionEnd) {
            // Check if the partition is located inside the previous one
            if (partition.ptEntry.Offset + partition.ptEntry.Size <= previousPartitionEnd) {
                ffsParser->msgWarning(IfwiMessages::V16PartitionInsideAnother,
                                      UString("IFWI partition is located inside another IFWI partition, skipped"),
                                      index);
                continue;
            }
            else {
                ffsParser->msgError(IfwiMessages::V16PartitionsOverlap,
                                    UString("IFWI partition intersects with previous one, skipped"), index);
                continue;
            }
        }
        // Check for padding between the previous partition and this one
        else if (partition.ptEntry.Offset > previousPartitionEnd) {
            IFWI_PARTITION_INFO padding = { };
            padding.ptEntry.Offset = previousPartitionEnd;
            padding.ptEntry.Size = partition.ptEntry.Offset - previousPartitionEnd;
            padding.type = Types::Padding;
            consistent.push_back(padding);
        }
        consistent.push_back(partition);
    }
    partitions.swap(consistent);

    // Without any valid partition, the rest of the region after the partition table becomes a single padding
    IFWI_PARTITION_INFO padding = { };
    if (partitions.empty()) {
        padding.ptEntry.Offset = ptSize;
        padding.ptEntry.Size = ptSize < (UINT32)region.size() ? (UINT32)region.size() - ptSize : 0;
        padding.type = Types::Padding;
        partitions.push_back(padding);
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
    for (size_t i = 0; i < partitions.size(); i++) {
        // Sanity check
        if (partitions[i].ptEntry.Offset >= (UINT32)region.size())
            break;

        UByteArray partition = region.mid(partitions[i].ptEntry.Offset, partitions[i].ptEntry.Size);
        if (partitions[i].type == Types::IfwiPartition) {
            UModelIndex partitionIndex;
            if (partitions[i].subtype == Subtypes::DataIfwiPartition) {
                name = "Data partition";
            }
            else if (partitions[i].subtype == Subtypes::BootIfwiPartition) {
                name = "Boot partition";
            }

            // Add tree item
            partitionIndex =
                model->addItem(partitions[i].ptEntry.Offset, partitions[i].type, partitions[i].subtype, name,
                               UString(), UString(), UByteArray(), partition, UByteArray(), Fixed, parent);

            // Parse partition further
            if (partitions[i].subtype == Subtypes::DataIfwiPartition) {
                UModelIndex dataPartitionFptRegionIndex;
                parseFptRegion(partition, partitionIndex, dataPartitionFptRegionIndex, meVersion);
            }
            else if (partitions[i].subtype == Subtypes::BootIfwiPartition) {
                // Parse code partition contents
                UModelIndex bootPartitionBpdtRegionIndex;
                parseBpdtRegion(*ffsParser, partition, 0, 0, partitionIndex, bootPartitionBpdtRegionIndex,
                                meVersion);
            }
        }
        else if (partitions[i].type == Types::Padding) {
            // Add tree item
            addPadding(model, partitions[i].ptEntry.Offset, partition, parent);
        }
    }

    return U_SUCCESS;
}

USTATUS MeParser::parseIfwi17Region(const UByteArray & region, const UModelIndex & parent, UModelIndex & index,
                                    UString & meVersion)
{
    const ByteReader reader(region);
    IFWI_17_LAYOUT_HEADER ifwiHeader;
    if (!reader.read(0, ifwiHeader)) {
        ffsParser->msgError(IfwiMessages::V17TooSmall,
                            UString("ME region too small to fit IFWI 1.7 layout header"), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // HeaderSize counts from the end of the ROM bypass vector. Newer images set it to 48h for one more entry,
    // the error log, which the data partition also holds as its ELOG partition. A size reaching into the data
    // partition is not taken, so a broken field can't push every partition out
    UINT32 ptSize = sizeof(IFWI_17_LAYOUT_HEADER);
    const UINT32 declaredSize = (UINT32)sizeof(ifwiHeader.RomBypassVector) + ifwiHeader.HeaderSize;
    if (declaredSize > ptSize
        && declaredSize <= ifwiHeader.DataPartition.Offset
        && declaredSize <= (UINT32)region.size()) {
        ptSize = declaredSize;
    }

    // Add header
    UByteArray header = region.left(ptSize);

    UString name = UString("IFWI 1.7 header");
    UString info = usprintf("Header size: %Xh\n", ifwiHeader.HeaderSize)
        + usprintf("Flags: %02Xh\n"
                   "Reserved: %02Xh\n"
                   "Checksum: %Xh\n"
                   "Data  partition offset: %Xh\nData  partition size:   %Xh\n"
                   "Boot1 partition offset: %Xh\nBoot1 partition size:   %Xh\n"
                   "Boot2 partition offset: %Xh\nBoot2 partition size:   %Xh\n"
                   "Boot3 partition offset: %Xh\nBoot3 partition size:   %Xh\n"
                   "Boot4 partition offset: %Xh\nBoot4 partition size:   %Xh\n"
                   "Boot5 partition offset: %Xh\nBoot5 partition size:   %Xh\n"
                   "Temp page offset:       %Xh\nTemp page size:         %Xh\n",
                   ifwiHeader.Flags, ifwiHeader.Reserved, ifwiHeader.Checksum, ifwiHeader.DataPartition.Offset,
                   ifwiHeader.DataPartition.Size, ifwiHeader.BootPartition[0].Offset,
                   ifwiHeader.BootPartition[0].Size, ifwiHeader.BootPartition[1].Offset,
                   ifwiHeader.BootPartition[1].Size, ifwiHeader.BootPartition[2].Offset,
                   ifwiHeader.BootPartition[2].Size, ifwiHeader.BootPartition[3].Offset,
                   ifwiHeader.BootPartition[3].Size, ifwiHeader.BootPartition[4].Offset,
                   ifwiHeader.BootPartition[4].Size, ifwiHeader.TempPage.Offset, ifwiHeader.TempPage.Size);
    IFWI_HEADER_ENTRY errorLog;
    if (ptSize >= sizeof(IFWI_17_LAYOUT_HEADER) + sizeof(IFWI_HEADER_ENTRY)
        && reader.read(sizeof(IFWI_17_LAYOUT_HEADER), errorLog)) {
        info +=
            usprintf("Error log offset:       %Xh\nError log size:         %Xh\n", errorLog.Offset, errorLog.Size);
    }
    // Add tree item
    index = model->addItem(0, Types::IfwiHeader, 0, name, UString(), info, UByteArray(), header, UByteArray(),
                           Fixed, parent);

    std::vector<IFWI_PARTITION_INFO> partitions;
    // Add data partition
    {
        IFWI_PARTITION_INFO partition = { };
        partition.type = Types::IfwiPartition;
        partition.subtype = Subtypes::DataIfwiPartition;
        partition.ptEntry = ifwiHeader.DataPartition;
        partitions.push_back(partition);
    }
    // Add boot partitions
    for (UINT8 i = 0; i < 5; i++) {
        if (ifwiHeader.BootPartition[i].Offset != 0 && ifwiHeader.BootPartition[i].Offset != 0xFFFFFFFF) {
            IFWI_PARTITION_INFO partition = { };
            partition.type = Types::IfwiPartition;
            partition.subtype = Subtypes::BootIfwiPartition;
            partition.ptEntry = ifwiHeader.BootPartition[i];
            partitions.push_back(partition);
        }
    }
    // Add temp page
    if (ifwiHeader.TempPage.Offset != 0 && ifwiHeader.TempPage.Offset != 0xFFFFFFFF) {
        IFWI_PARTITION_INFO partition = { };
        partition.type = Types::IfwiPartition;
        partition.subtype = Subtypes::DataPadding;
        partition.ptEntry = ifwiHeader.TempPage;
        partitions.push_back(partition);
    }

    // Sort partitions by offset, equal ones in table order, then keep the ones that fit into the region and don't
    // intersect the previous one, with paddings between them. A single pass keeps tables with many invalid
    // entries from taking quadratic time
    std::stable_sort(partitions.begin(), partitions.end());
    std::vector<IFWI_PARTITION_INFO> consistent;
    for (size_t i = 0; i < partitions.size(); i++) {
        IFWI_PARTITION_INFO & partition = partitions[i];

        // Check intersection with the partition table header
        if (partition.ptEntry.Offset < ptSize) {
            ffsParser->msgError(IfwiMessages::V17PartitionOverlapsHeader,
                                UString("IFWI partition has intersection with IFWI layout header, skipped"),
                                index);
            continue;
        }

        // Check that the partition is fully present in the image
        if ((UINT64)partition.ptEntry.Offset + partition.ptEntry.Size > (UINT64)region.size()) {
            if ((UINT32)partition.ptEntry.Offset >= (UINT32)region.size()) {
                ffsParser->msgError(IfwiMessages::V17PartitionOutsideImage,
                                    UString("IFWI partition is located outside of the opened image, skipped"),
                                    index);
                continue;
            }
            ffsParser->msgError(IfwiMessages::V17PartitionTooBig,
                                UString("IFWI partition can't fit into the region, truncated"), index);
            partition.ptEntry.Size = (UINT32)region.size() - (UINT32)partition.ptEntry.Offset;
        }

        // Check for intersection with the previous partition
        const UINT32 previousPartitionEnd =
            consistent.empty() ? ptSize : consistent.back().ptEntry.Offset + consistent.back().ptEntry.Size;
        if (partition.ptEntry.Offset < previousPartitionEnd) {
            // Check if the partition is located inside the previous one
            if (partition.ptEntry.Offset + partition.ptEntry.Size <= previousPartitionEnd) {
                ffsParser->msgWarning(IfwiMessages::V17PartitionInsideAnother,
                                      UString("IFWI partition is located inside another IFWI partition, skipped"),
                                      index);
                continue;
            }
            else {
                ffsParser->msgError(IfwiMessages::V17PartitionsOverlap,
                                    UString("IFWI partition intersects with previous one, skipped"), index);
                continue;
            }
        }
        // Check for padding between the previous partition and this one
        else if (partition.ptEntry.Offset > previousPartitionEnd) {
            IFWI_PARTITION_INFO padding = { };
            padding.ptEntry.Offset = previousPartitionEnd;
            padding.ptEntry.Size = partition.ptEntry.Offset - previousPartitionEnd;
            padding.type = Types::Padding;
            consistent.push_back(padding);
        }
        consistent.push_back(partition);
    }
    partitions.swap(consistent);

    // Without any valid partition, the rest of the region after the partition table becomes a single padding
    IFWI_PARTITION_INFO padding = { };
    if (partitions.empty()) {
        padding.ptEntry.Offset = ptSize;
        padding.ptEntry.Size = ptSize < (UINT32)region.size() ? (UINT32)region.size() - ptSize : 0;
        padding.type = Types::Padding;
        partitions.push_back(padding);
    }
    // Check for padding after the last partition
    if ((UINT32)partitions.back().ptEntry.Offset + (UINT32)partitions.back().ptEntry.Size
        < (UINT32)region.size()) {
        padding.ptEntry.Offset = partitions.back().ptEntry.Offset + partitions.back().ptEntry.Size;
        padding.ptEntry.Size = (UINT32)region.size() - padding.ptEntry.Offset;
        padding.type = Types::Padding;
        partitions.push_back(padding);
    }

    // The redundancy flag means that the partition tables stand twice
    const bool redundant = (ifwiHeader.Flags & IFWI_17_FLAG_REDUNDANT) != 0;

    // Partition map is consistent
    for (size_t i = 0; i < partitions.size(); i++) {
        UByteArray partition = region.mid(partitions[i].ptEntry.Offset, partitions[i].ptEntry.Size);
        if (partitions[i].type == Types::IfwiPartition) {
            UModelIndex partitionIndex;
            if (partitions[i].subtype == Subtypes::DataIfwiPartition) {
                name = "Data partition";
            }
            else if (partitions[i].subtype == Subtypes::BootIfwiPartition) {
                name = "Boot partition";
            }
            else {
                name = "Temp page";
            }

            // The OSSE leaves its data partition empty, with no FPT to parse
            UString partitionInfo;
            const UINT32 emptyByte =
                partitions[i].subtype == Subtypes::DataIfwiPartition ? uniformByte(partition) : UINT32_MAX;
            if (emptyByte <= UINT8_MAX)
                partitionInfo = usprintf("State: empty (%02Xh)", (UINT8)emptyByte);

            // Add tree item
            partitionIndex =
                model->addItem(partitions[i].ptEntry.Offset, partitions[i].type, partitions[i].subtype, name,
                               UString(), partitionInfo, UByteArray(), partition, UByteArray(), Fixed, parent);

            // Parse partition further
            if (partitions[i].subtype == Subtypes::DataIfwiPartition) {
                if (emptyByte > UINT8_MAX) {
                    UModelIndex dataPartitionFptRegionIndex;
                    parseFptRegion(partition, partitionIndex, dataPartitionFptRegionIndex, meVersion, 0, NULL,
                                   redundant);
                }
            }
            else if (partitions[i].subtype == Subtypes::BootIfwiPartition) {
                // Parse code partition contents
                UModelIndex bootPartitionRegionIndex;
                UINT32 signature = 0;
                if (ByteReader(partition).read(0, signature) && signature == FPT_HEADER_SIGNATURE) {
                    // Parse as FptRegion
                    parseFptRegion(partition, partitionIndex, bootPartitionRegionIndex, meVersion, 0, NULL,
                                   redundant);
                }
                else {
                    // Parse as BpdtRegion
                    parseBpdtRegion(*ffsParser, partition, 0, 0, partitionIndex, bootPartitionRegionIndex,
                                    meVersion);
                }
            }
        }
        else if (partitions[i].type == Types::Padding) {
            // Add tree item
            addPadding(model, partitions[i].ptEntry.Offset, partition, parent);
        }
    }

    return U_SUCCESS;
}
