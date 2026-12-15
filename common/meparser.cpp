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
#include "formats/intel/intel_cpd.h"
#include "formats/intel/intel_cse_extension.h"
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

// The manifest an ME 6 to 10 code partition starts with, all of it in the data, and its partition name
static bool meManifestAt(const UByteArray & data, const UINT64 offset, CPD_MANIFEST_HEADER & header,
                         UByteArray & name)
{
    if (!ByteReader(data).read(offset, header)
        || header.HeaderType != ME_MANIFEST_HEADER_TYPE
        || header.Vendor != ME_MANIFEST_VENDOR_INTEL
        || header.HeaderId != ME_MANIFEST_HEADER_ID)
        return false;
    const UINT64 nameOffset = (UINT64)header.HeaderLength * sizeof(UINT32);
    const UINT64 size = (UINT64)header.Size * sizeof(UINT32);
    if (nameOffset + ME_MANIFEST_NAME_AREA_SIZE > size || offset + size > (UINT64)data.size())
        return false;
    name = data.mid((int)(offset + nameOffset), 4);
    return true;
}

static UString meManifestInfo(const CPD_MANIFEST_HEADER & header)
{
    return usprintf("Version: %u.%u.%u.%u\nModules: %u", header.VersionMajor, header.VersionMinor,
                    header.VersionBugfix, header.VersionBuild, header.Reserved1);
}

// A SHA-256, given in hash order, as lines of an info that start with a line break, with whether the data matches
static UString meHashInfo(const char* label, const UByteArray & stored, const UByteArray & data, bool & valid)
{
    UByteArray calculated(SHA256_HASH_SIZE, '\x00');
    sha256(data.constData(), (unsigned long)data.size(), calculated.data());
    valid = stored == calculated;
    ItemInfo info;
    info.hash(label, byteString(stored), byteString(calculated));
    if (valid)
        info.text("  Stored hash", UString(stored.toHex().constData()));
    return info.below();
}

static UString meModuleName(const ME_MODULE_ENTRY & entry)
{
    return uFromLatin1(reinterpret_cast<const char*>(entry.Name), sizeof(entry.Name));
}

static UString meCompressionToUString(const UINT32 flags)
{
    const UINT32 compression = ME_MODULE_COMPRESSION(flags);
    switch (compression) {
        case ME_MODULE_COMPRESSION_NONE:    return UString("None");
        case ME_MODULE_COMPRESSION_HUFFMAN: return UString("Huffman");
        case ME_MODULE_COMPRESSION_LZMA:    return UString("LZMA");
    }
    return usprintf("Unknown %u", compression);
}

// The hash of a module in hash order
static UByteArray meModuleHash(const ME_MODULE_ENTRY & entry)
{
    UByteArray hash(reinterpret_cast<const char*>(entry.Hash), sizeof(entry.Hash));
    std::reverse(hash.begin(), hash.end());
    return hash;
}

// The length of the manifest extension at the offset in bytes, or 0 when none is there
static UINT32 meExtensionSize(const ByteReader & reader, const UINT64 offset, const UINT64 end)
{
    ME_EXTENSION_HEADER header;
    return reader.read(offset, header)
            && (header.Signature & 0xFF) == '$'
            && header.Length >= sizeof(header) / sizeof(UINT32)
            && offset + (UINT64)header.Length * sizeof(UINT32) <= end
        ? header.Length * (UINT32)sizeof(UINT32)
        : 0;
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
        meVersion = ffsParser->getMeVersionFromPartition(partition);
    }

    // Parse code partition contents
    if (ownSize > 0 && fptPartitionHasCpd(region, entry)) {
        UModelIndex cpdIndex;
        parseCpdRegion(*ffsParser, contents, 0, index, cpdIndex);
    }
    else if (hasManifest) {
        parseMeCodePartition(contents, index);
    }
    else if (entry.Type == 0 && startsWithBpdt(contents)) {
        UModelIndex bpdtIndex;
        UString bpdtVersion;
        ffsParser->parseBpdtRegion(contents, 0, 0, index, bpdtIndex, bpdtVersion);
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
                meVersion = ffsParser->getMeVersionFromPartition(region.mid(entry.Offset, entry.Size));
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
                ffsParser->parseBpdtRegion(partition, 0, 0, partitionIndex, bootPartitionBpdtRegionIndex,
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
                    ffsParser->parseBpdtRegion(partition, 0, 0, partitionIndex, bootPartitionRegionIndex,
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

struct ME_CODE_PART {
    UINT64 offset;
    UINT64 size;
    UINT8 subtype;
    ME_MODULE_ENTRY module;
    friend bool operator<(const ME_CODE_PART & lhs, const ME_CODE_PART & rhs) { return lhs.offset < rhs.offset; }
};

// The contents of an ME 6 to 10 or TXE 1 and 2 code partition: the manifest, the modules it lists, and in front of
// them the chunk table and the data that all Huffman modules share
void MeParser::parseMeCodePartition(const UByteArray & partition, const UModelIndex & index)
{
    CPD_MANIFEST_HEADER header;
    UByteArray partitionName;
    if (!meManifestAt(partition, 0, header, partitionName))
        return;
    const ByteReader reader(partition);
    const UINT32 manifestSize = header.Size * (UINT32)sizeof(UINT32);
    UINT32 offset = header.HeaderLength * (UINT32)sizeof(UINT32) + ME_MANIFEST_NAME_AREA_SIZE;
    const UModelIndex manifest =
        addMeManifest(*ffsParser, 0, Types::MeModule, Subtypes::ManifestMeModule, UString("Manifest"),
                      partition.left(offset), partition.mid(offset, manifestSize - offset), index);
    model->addInfo(manifest, usprintf("\nModules: %u", header.Reserved1));

    // The place of the second entry, or of the blank one behind the last, tells how long entries are
    UINT32 next = 0;
    const bool isTxe = reader.read((UINT64)offset + ME_MANIFEST_MODULE_SIZE, next)
        && next != ME_MODULE_SIGNATURE
        && next != 0xFFFFFFFF;
    const UINT32 entrySize = isTxe ? ME_MANIFEST_TXE_MODULE_SIZE : ME_MANIFEST_MODULE_SIZE;
    std::vector<ME_CODE_PART> parts;
    UINT32 chunkTableOffset = 0;
    for (UINT32 i = 0; i < header.Reserved1 && (UINT64)offset + entrySize <= manifestSize; i++) {
        ME_MODULE_ENTRY entry;
        if (!reader.read(offset, entry) || entry.Signature != ME_MODULE_SIGNATURE)
            break;
        UString info = UString("Compression algorithm: ") + meCompressionToUString(entry.Flags);
        info += usprintf("\nModule offset: %Xh\nPacked size: %Xh (%u)\nCode size: %Xh (%u)\nMemory size: %Xh (%u)"
                         "\nMemory address: %08Xh\nEntry point: %08Xh\nFlags: %08Xh\nUnknown: %Xh\nImage hash: ",
                         entry.Offset, entry.PackedSize, entry.PackedSize, entry.CodeSize, entry.CodeSize,
                         entry.MemorySize, entry.MemorySize, entry.MemoryAddress, entry.EntryPoint, entry.Flags,
                         entry.Unknown2[0]);
        info += UString(meModuleHash(entry).toHex().constData());
        model->addItem(offset, Types::MeManifestEntry, Subtypes::ModuleMeManifestEntry, meModuleName(entry),
                       UString(), info, UByteArray(), partition.mid(offset, entrySize), UByteArray(), Fixed,
                       manifest);
        offset += entrySize;

        // Partitions of one name come once for each language or chip, and the name of their one module tells
        // which: LOCL_FR in a LOCL partition
        if (header.Reserved1 == 1
            && (partitionName == UByteArray("LOCL", 4) || partitionName == UByteArray("WCOD", 4))) {
            model->setText(index, meModuleName(entry));
            model->addInfoLine(index, UString("Module name: ") + meModuleName(entry));
        }

        if (ME_MODULE_COMPRESSION(entry.Flags) != ME_MODULE_COMPRESSION_HUFFMAN) {
            const ME_CODE_PART part = { entry.Offset, entry.PackedSize != 0 ? entry.PackedSize : entry.CodeSize,
                                        Subtypes::CodeMeModule, entry };
            parts.push_back(part);
            continue;
        }
        // Without a chunk table, nothing tells where the Huffman data ends
        ME_CHUNK_TABLE_HEADER table;
        if (entry.Offset == chunkTableOffset
            || !reader.read(entry.Offset, table)
            || table.Signature != ME_CHUNK_TABLE_SIGNATURE)
            continue;
        chunkTableOffset = entry.Offset;
        const UINT64 tableSize = sizeof(table) + (UINT64)table.Count * sizeof(UINT32);
        const ME_CODE_PART tablePart = { entry.Offset, tableSize, Subtypes::ChunkTableMeModule, entry };
        const ME_CODE_PART dataPart = { entry.Offset + tableSize, table.DataSize, Subtypes::HuffmanDataMeModule,
                                        entry };
        parts.push_back(tablePart);
        parts.push_back(dataPart);
    }
    const bool codeHashValid = parseMeManifestExtensions(partition, offset, manifestSize, manifest);

    std::stable_sort(parts.begin(), parts.end());
    bool modulesValid = true;
    UINT64 end = manifestSize;
    for (size_t i = 0; i < parts.size(); i++) {
        const ME_CODE_PART & part = parts[i];
        const UString name = part.subtype == Subtypes::ChunkTableMeModule ? UString("Chunk table")
            : part.subtype == Subtypes::HuffmanDataMeModule               ? UString("Huffman data")
                                                                          : meModuleName(part.module);
        if (part.offset + part.size > (UINT64)partition.size()) {
            ffsParser->msgError(MeCodeMessages::ModuleTooBig,
                                name + UString(" doesn't fit into its partition, skipped"), index);
            modulesValid = false;
            continue;
        }
        if (part.offset < end) {
            ffsParser->msgError(MeCodeMessages::ModuleInsideAnother,
                                name + UString(" starts in another module, skipped"), index);
            modulesValid = false;
            continue;
        }
        if (part.offset > end)
            addPadding(model, (UINT32)end, partition.mid((int)end, (int)(part.offset - end)), index);
        end = part.offset + part.size;
        const UByteArray data = partition.mid((int)part.offset, (int)part.size);
        if (part.subtype == Subtypes::CodeMeModule) {
            modulesValid = addMeModule(data, (UINT32)part.offset, part.module, isTxe, index) && modulesValid;
            continue;
        }
        if (part.subtype == Subtypes::HuffmanDataMeModule) {
            model->addItem((UINT32)part.offset, Types::MeModule, part.subtype, name, UString(),
                           UString("Compression algorithm: Huffman"), UByteArray(), data, UByteArray(), Fixed,
                           index);
            continue;
        }
        ME_CHUNK_TABLE_HEADER table;
        (void)reader.read(part.offset, table);
        const UString info = usprintf("Chunks: %u\nChunk size: %Xh (%u)\nMemory address: %08Xh\nData offset: %Xh\n"
                                      "Data size: %Xh (%u)\nChipset: ",
                                      table.Count, table.ChunkSize, table.ChunkSize, table.MemoryAddress,
                                      table.DataOffset, table.DataSize, table.DataSize)
            + uFromLatin1(reinterpret_cast<const char*>(table.Chipset), sizeof(table.Chipset));
        model->addItem((UINT32)part.offset, Types::MeModule, part.subtype, name, UString(), info,
                       data.left(sizeof(table)), data.mid(sizeof(table)), UByteArray(), Fixed, index);
    }
    if (end < (UINT64)partition.size())
        addPadding(model, (UINT32)end, partition.mid((int)end), index);

    // Only this hash covers the Huffman modules. Tools that clean an ME erase whole modules, so the hash says
    // nothing new about a partition with one of them, or with a module that has a message of its own
    if (!codeHashValid && modulesValid)
        ffsParser->msgError(MeCodeMessages::PartitionHashInvalid, UString("Code hash of the partition is invalid"),
                            index);
}

// Adds the extensions behind the module entries, with paddings for the unused bytes between them. Returns false
// when the code of the partition doesn't match the hash one of them holds
bool MeParser::parseMeManifestExtensions(const UByteArray & partition, const UINT32 start,
                                         const UINT32 manifestSize, const UModelIndex & manifest)
{
    const ByteReader reader(partition);
    bool codeHashValid = true;
    bool codeHashChecked = false;
    UINT32 offset = start;
    while (offset < manifestSize) {
        UINT32 next = offset;
        while (next < manifestSize && meExtensionSize(reader, next, manifestSize) == 0)
            next = std::min(next + (UINT32)sizeof(UINT32), manifestSize);
        if (next > offset)
            addPadding(model, offset, partition.mid(offset, next - offset), manifest);
        offset = next;
        if (offset == manifestSize)
            break;

        const UINT32 size = meExtensionSize(reader, offset, manifestSize);
        ME_EXTENSION_HEADER header;
        (void)reader.read(offset, header);
        UString info;
        ME_MCP_EXTENSION sizes;
        ME_UPV_EXTENSION versions;
        if (header.Signature == ME_MCP_SIGNATURE && size >= sizeof(sizes) && reader.read(offset, sizes)) {
            info = usprintf("Code size: %Xh (%u)\nManifest size: %Xh (%u)\nPartition offset: %Xh", sizes.CodeSize,
                            sizes.CodeSize, sizes.ManifestSize, sizes.ManifestSize, sizes.PartitionOffset);
            ME_MCP_EXTENSION_VERSION version;
            if (size >= sizeof(sizes) + sizeof(version) && reader.read(offset + sizeof(sizes), version))
                info += usprintf("\nPartition version: %Xh", version.PartitionVersion);
            // A manifest has one, and only the first is checked
            const UByteArray hash(reinterpret_cast<const char*>(sizes.CodeHash), sizeof(sizes.CodeHash));
            if (!codeHashChecked && reader.fits(manifestSize, sizes.CodeSize)) {
                const UByteArray code = partition.mid(manifestSize, sizes.CodeSize);
                info += meHashInfo("Code hash", hash, code, codeHashValid);
                codeHashChecked = true;
            }
            else {
                ItemInfo hashInfo;
                hashInfo.text("Code hash", UString(hash.toHex().constData()));
                info += hashInfo.below();
            }
        }
        else if (header.Signature == ME_UPV_SIGNATURE && reader.read(offset, versions)) {
            for (UINT32 i = 0; i < versions.Count; i++) {
                const UINT64 entryOffset = sizeof(versions) + (UINT64)i * sizeof(ME_UPV_ENTRY);
                ME_UPV_ENTRY entry;
                if (entryOffset + sizeof(entry) > size || !reader.read(offset + entryOffset, entry))
                    break;
                if (i > 0)
                    info += UString("\n");
                info += visibleAsciiOrHex(reinterpret_cast<const UINT8*>(entry.Name), sizeof(entry.Name))
                    + usprintf(" version: %Xh", entry.Version);
            }
        }
        const UString name =
            visibleAsciiOrHex(reinterpret_cast<const UINT8*>(&header.Signature), sizeof(header.Signature));
        model->addItem(offset, Types::MeManifestEntry, Subtypes::ExtensionMeManifestEntry, name, UString(), info,
                       UByteArray(), partition.mid(offset, size), UByteArray(), Fixed, manifest);
        offset += size;
    }
    return codeHashValid;
}

// Adds a module that isn't a Huffman one, with its unpacked data below it, and checks its hash, which covers the
// unpacked data. Returns false for a damaged or erased one
bool MeParser::addMeModule(const UByteArray & module, const UINT32 offset, const ME_MODULE_ENTRY & entry,
                           const bool isTxe, const UModelIndex & parent)
{
    UString info = UString("Compression algorithm: ") + meCompressionToUString(entry.Flags);
    const UModelIndex index = model->addItem(offset, Types::MeModule, Subtypes::CodeMeModule, meModuleName(entry),
                                             UString(), info, UByteArray(), module, UByteArray(), Fixed, parent);
    if (isUniformByte(module, 0xFF))
        return false;

    const UByteArray hash = meModuleHash(entry);
    if (ME_MODULE_COMPRESSION(entry.Flags) == ME_MODULE_COMPRESSION_NONE) {
        bool valid = true;
        model->addInfo(index, meHashInfo("Image hash", hash, module, valid));
        if (!valid)
            ffsParser->msgError(MeCodeMessages::ModuleHashInvalid, UString("Module doesn't match its image hash"),
                                index);
        return valid;
    }
    if (ME_MODULE_COMPRESSION(entry.Flags) != ME_MODULE_COMPRESSION_LZMA)
        return true;

    // TXE has the three zero bytes behind the LZMA header that newer partitions have
    UByteArray unpacked;
    UINT8 algorithm = COMPRESSION_ALGORITHM_UNKNOWN;
    UINT32 dictionarySize = 0;
    USTATUS result;
    if (isTxe)
        result = cseLzmaDecompress(module, dictionarySize, unpacked);
    else
        result = decompress(module, EFI_CUSTOMIZED_COMPRESSION, algorithm, dictionarySize, unpacked);
    if (result) {
        ffsParser->msgError(MeCodeMessages::ModuleUnpackFailed,
                            UString("Decompression failed with error ") + errorCodeToUString(result), index);
        return false;
    }
    if (unpacked.isEmpty()) {
        ffsParser->msgError(MeCodeMessages::ModuleDataEmpty, UString("Decompressed data is empty"), index);
        return false;
    }
    model->addInfo(index, usprintf("\nLZMA dictionary size: %Xh", dictionarySize));
    return addUnpackedMeModule(*ffsParser, index, unpacked, hash);
}

// The offsets of a manifest's extensions with the signature and length given, at dword offsets past its module
// entries, as some extensions have unused bytes before them
static std::vector<UINT64> meManifestExtensions(const UByteArray & data, const UINT64 offset,
                                                const CPD_MANIFEST_HEADER & header, const UINT32 signature,
                                                const UINT32 length)
{
    std::vector<UINT64> found;
    const ByteReader reader(data);
    const UINT64 end = offset + (UINT64)header.Size * sizeof(UINT32);
    for (UINT64 position = offset
             + (UINT64)header.HeaderLength * sizeof(UINT32)
             + ME_MANIFEST_NAME_AREA_SIZE
             + (UINT64)header.Reserved1 * ME_MANIFEST_MODULE_SIZE;
         position + length <= end; position += sizeof(UINT32)) {
        UINT32 tag = 0;
        UINT32 dwords = 0;
        if (reader.read(position, tag)
            && tag == signature
            && reader.read(position + sizeof(UINT32), dwords)
            && dwords == length / sizeof(UINT32))
            found.push_back(position);
    }
    return found;
}

struct ME_UPDATE_PARTITION {
    UINT32 offset;
    UINT32 size;
    UINT8 subtype;
    UINT64 entryOffset; // The update partition's entry naming the partition, or 0
    UINT32 codeSize;    // From the manifest that gives the partition's size, or 0
    friend bool operator<(const ME_UPDATE_PARTITION & lhs, const ME_UPDATE_PARTITION & rhs)
    {
        return lhs.offset < rhs.offset;
    }
};

USTATUS MeParser::parseMeUpdateImage(const UByteArray & image, const UINT32 localOffset,
                                     const UModelIndex & parent, UModelIndex & index)
{
    CPD_MANIFEST_HEADER header;
    UByteArray name;
    if (!ffsParser->nvramMeFitParsing || !meManifestAt(image, 0, header, name))
        return U_INVALID_ME_PARTITION_TABLE;

    const ByteReader reader(image);
    std::vector<ME_UPDATE_PARTITION> partitions;
    if (name == UByteArray("UPDP", 4)) {
        // An ME 6 update partition names the other code partitions of the image in entries leading to their
        // manifests, places the glue partition, if any, and ends where the first of them starts
        const std::vector<UINT64> entries =
            meManifestExtensions(image, 0, header, ME_UDC_SIGNATURE, sizeof(ME_UDC_ENTRY));
        for (size_t i = 0; i < entries.size(); i++) {
            ME_UDC_ENTRY entry;
            CPD_MANIFEST_HEADER partitionHeader;
            UByteArray partitionName;
            if (!reader.read(entries[i], entry))
                return U_INVALID_ME_PARTITION_TABLE;
            const UINT64 offset = entries[i] + entry.Offset;
            if (!meManifestAt(image, offset, partitionHeader, partitionName)
                || partitionName != UByteArray(entry.Name, sizeof(entry.Name))
                || entry.Size < (UINT64)partitionHeader.Size * sizeof(UINT32)
                || offset + entry.Size > (UINT64)image.size())
                return U_INVALID_ME_PARTITION_TABLE;
            ME_UPDATE_PARTITION partition = { (UINT32)offset, entry.Size, Subtypes::CodeFptPartition, entries[i],
                                              0 };
            partitions.push_back(partition);
        }
        if (partitions.empty())
            return U_INVALID_ME_PARTITION_TABLE;
        const std::vector<UINT64> glue =
            meManifestExtensions(image, 0, header, ME_GLT_SIGNATURE, sizeof(ME_GLT_ENTRY));
        if (glue.size() > 1)
            return U_INVALID_ME_PARTITION_TABLE;
        ME_GLT_ENTRY glueEntry;
        if (glue.size() == 1 && reader.read(glue[0], glueEntry) && glueEntry.Size > 0) {
            const UINT64 offset = glue[0] + glueEntry.Offset;
            if (offset + glueEntry.Size > (UINT64)image.size())
                return U_INVALID_ME_PARTITION_TABLE;
            ME_UPDATE_PARTITION partition = { (UINT32)offset, glueEntry.Size, Subtypes::GlutFptPartition, 0, 0 };
            partitions.push_back(partition);
        }
        std::sort(partitions.begin(), partitions.end());
        if (partitions[0].offset < (UINT64)header.Size * sizeof(UINT32))
            return U_INVALID_ME_PARTITION_TABLE;
        ME_UPDATE_PARTITION updatePartition = { 0, partitions[0].offset, Subtypes::CodeFptPartition, 0, 0 };
        partitions.insert(partitions.begin(), updatePartition);
        for (size_t i = 1; i < partitions.size(); i++) {
            if (partitions[i].offset < (UINT64)partitions[i - 1].offset + partitions[i - 1].size)
                return U_INVALID_ME_PARTITION_TABLE;
        }
    }
    else {
        // ME 7 code partitions follow each other at 1000h boundaries, each a manifest and the code whose size it
        // gives, with FFh bytes up to the next one
        UINT64 offset = 0;
        CPD_MANIFEST_HEADER partitionHeader;
        UByteArray partitionName;
        while (offset < (UINT64)image.size() && meManifestAt(image, offset, partitionHeader, partitionName)) {
            const std::vector<UINT64> sizes =
                meManifestExtensions(image, offset, partitionHeader, ME_MCP_SIGNATURE, sizeof(ME_MCP_EXTENSION));
            ME_MCP_EXTENSION extension;
            if (sizes.size() != 1 || !reader.read(sizes[0], extension) || extension.CodeSize == 0)
                break;
            const UINT64 size = (UINT64)partitionHeader.Size * sizeof(UINT32) + extension.CodeSize;
            if (offset + size > (UINT64)image.size())
                break;
            ME_UPDATE_PARTITION partition = { (UINT32)offset, (UINT32)size, Subtypes::CodeFptPartition, 0,
                                              extension.CodeSize };
            partitions.push_back(partition);
            offset = (offset + size + 0xFFF) & ~0xFFFULL;
        }
        if (partitions.empty())
            return U_INVALID_ME_PARTITION_TABLE;
    }

    // The image takes the version of FTPR, as an ME region does
    UString version;
    for (size_t i = 0; i < partitions.size(); i++) {
        if (meManifestAt(image, partitions[i].offset, header, name)
            && (name == UByteArray("FTPR", 4) || version.isEmpty()))
            version = usprintf("%u.%u.%u.%u", header.VersionMajor, header.VersionMinor, header.VersionBugfix,
                               header.VersionBuild);
    }
    index =
        model->addItem(localOffset, Types::Image, Subtypes::MeUpdateImage, UString("ME update image"), UString(),
                       UString("Version: ") + version, UByteArray(), image, UByteArray(), Fixed, parent);

    UINT32 end = 0;
    for (size_t i = 0; i < partitions.size(); i++) {
        const ME_UPDATE_PARTITION & partition = partitions[i];
        if (partition.offset > end)
            addPadding(model, end, image.mid(end, partition.offset - end), index);
        const UByteArray body = image.mid(partition.offset, partition.size);
        UString partitionName("GLUT");
        UString info;
        if (partition.subtype == Subtypes::CodeFptPartition) {
            (void)meManifestAt(image, partition.offset, header, name);
            partitionName = visibleAsciiOrHex(reinterpret_cast<const UINT8*>(name.constData()), 4);
            info = meManifestInfo(header);
        }
        bool hashValid = true;
        if (partition.codeSize != 0) {
            info += usprintf("\nCode size: %Xh (%u)", partition.codeSize, partition.codeSize);
        }
        else if (partition.entryOffset != 0) {
            // The entry keeps the partition's SHA-256 byte-reversed, which the info shows in hash order
            ME_UDC_ENTRY entry;
            (void)reader.read(partition.entryOffset, entry);
            UByteArray stored(reinterpret_cast<const char*>(entry.Hash), sizeof(entry.Hash));
            std::reverse(stored.begin(), stored.end());
            info += meHashInfo("Hash", stored, body, hashValid);
        }
        const UModelIndex partitionIndex =
            model->addItem(partition.offset, Types::MePartition, partition.subtype, partitionName, UString(), info,
                           UByteArray(), body, UByteArray(), Fixed, index);
        if (!hashValid)
            ffsParser->msgError(MeCodeMessages::UpdatePartitionHashInvalid,
                                partitionName + UString(" partition hash is invalid"), partitionIndex);
        if (partition.subtype == Subtypes::CodeFptPartition)
            parseMeCodePartition(body, partitionIndex);
        end = partition.offset + partition.size;
    }
    if (end < (UINT32)image.size())
        addPadding(model, end, image.mid(end), index);
    return U_SUCCESS;
}
