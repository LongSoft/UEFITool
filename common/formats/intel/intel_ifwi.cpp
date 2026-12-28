/* intel_ifwi.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The layouts of ME regions: a partition table at the start, or an IFWI 1.6 or 1.7 layout.
 */

#include "intel_ifwi.h"

#include <algorithm>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../utility.h"
#include "intel_bpdt.h"
#include "intel_fpt.h"

// ME region extracts and the engine's update images keep their partition table after the ROM bypass vector:
// 16 bytes of FFh or zeros, with any header checksum, or code before a header whose checksum holds. As in the
// partition table parser, the checksum covers the header length's bytes up to the end of the header
bool isMeRegionFile(const UByteArray & data)
{
    FPT_HEADER header;
    if (!ByteReader(data).read(ME_ROM_BYPASS_VECTOR_SIZE, header) || header.Signature != FPT_HEADER_SIGNATURE)
        return false;
    const UByteArray vector = data.left(ME_ROM_BYPASS_VECTOR_SIZE);
    if (vector == UByteArray(ME_ROM_BYPASS_VECTOR_SIZE, '\xFF')
        || vector == UByteArray(ME_ROM_BYPASS_VECTOR_SIZE, '\x00'))
        return true;
    const UINT32 headerEnd = ME_ROM_BYPASS_VECTOR_SIZE + sizeof(FPT_HEADER);
    if (header.HeaderLength < sizeof(FPT_HEADER) || header.HeaderLength > headerEnd)
        return false;
    const UINT8* covered = reinterpret_cast<const UINT8*>(data.constData()) + headerEnd - header.HeaderLength;
    return calculateChecksum8(covered, header.HeaderLength) == 0;
}

// Tiger Lake and later ME regions start with an IFWI 1.7 layout. Tried after IFWI 1.6, as the layout search does:
// both keep an FPT at the start of their data partition
bool isIfwi17MeRegion(const UByteArray & region)
{
    const ByteReader reader(region);
    IFWI_16_LAYOUT_HEADER header16;
    IFWI_17_LAYOUT_HEADER header17;
    UINT32 signature = 0;
    if (reader.read(0, header16)
        && reader.read(header16.DataPartition.Offset, signature)
        && signature == FPT_HEADER_SIGNATURE)
        return false;
    return reader.read(0, header17)
        && reader.read(header17.DataPartition.Offset, signature)
        && signature == FPT_HEADER_SIGNATURE;
}

// Region 10 holds the Innovation Engine on servers, and on Lunar Lake and later the OSSE: an IFWI 1.7 layout
// whose boot partitions start with a BPDT. Its data partition is empty or holds program code
bool isOsseRegion(const UByteArray & region)
{
    const ByteReader reader(region);
    IFWI_17_LAYOUT_HEADER header;
    UINT32 signature = 0;
    return reader.read(0, header)
        && reader.read(header.BootPartition[0].Offset, signature)
        && (signature == BPDT_GREEN_SIGNATURE || signature == BPDT_YELLOW_SIGNATURE);
}

static void addIfwi17Backup(ParserContext & context, const UByteArray & region, const IFWI_HEADER_ENTRY & place,
                            const UModelIndex & parent);

struct IfwiPartitionInfo {
    IFWI_HEADER_ENTRY ptEntry;
    UINT8 type;
    UINT8 subtype;
    friend bool operator<(const IfwiPartitionInfo & lhs, const IfwiPartitionInfo & rhs)
    {
        return lhs.ptEntry.Offset < rhs.ptEntry.Offset;
    }
};

// The numbers of the messages about the partitions of one layout
struct IfwiPartitionMessages {
    UINT32 overlapsHeader;
    UINT32 outsideImage;
    UINT32 tooBig;
    UINT32 insideAnother;
    UINT32 overlap;
};

static const IfwiPartitionMessages ifwi16Messages = {
    IfwiMessages::V16PartitionOverlapsHeader, IfwiMessages::V16PartitionOutsideImage,
    IfwiMessages::V16PartitionTooBig,         IfwiMessages::V16PartitionInsideAnother,
    IfwiMessages::V16PartitionsOverlap,
};
static const IfwiPartitionMessages ifwi17Messages = {
    IfwiMessages::V17PartitionOverlapsHeader, IfwiMessages::V17PartitionOutsideImage,
    IfwiMessages::V17PartitionTooBig,         IfwiMessages::V17PartitionInsideAnother,
    IfwiMessages::V17PartitionsOverlap,
};

// The labels of the boot partitions' offsets and sizes in the info of a header
static const char* const bootPartitionLabels[IFWI_BOOT_PARTITIONS][2] = {
    { "Boot1 partition offset", "Boot1 partition size" }, { "Boot2 partition offset", "Boot2 partition size" },
    { "Boot3 partition offset", "Boot3 partition size" }, { "Boot4 partition offset", "Boot4 partition size" },
    { "Boot5 partition offset", "Boot5 partition size" },
};

// Adds the offsets and sizes of the data and boot partitions to the info of a header
static void addIfwiPartitionEntries(ItemInfo & info, const IFWI_HEADER_ENTRY & data,
                                    const IFWI_HEADER_ENTRY (&boot)[IFWI_BOOT_PARTITIONS])
{
    info.hex("Data partition offset", data.Offset);
    info.hex("Data partition size", data.Size);
    for (UINT32 i = 0; i < IFWI_BOOT_PARTITIONS; i++) {
        info.hex(bootPartitionLabels[i][0], boot[i].Offset);
        info.hex(bootPartitionLabels[i][1], boot[i].Size);
    }
}

// Whether an entry other than the data partition's places a partition
static bool ifwiEntryUsed(const IFWI_HEADER_ENTRY & entry)
{
    return entry.Offset != 0 && entry.Offset != IFWI_ENTRY_OFFSET_ERASED && entry.Size != 0;
}

static IfwiPartitionInfo ifwiPartition(const UINT8 type, const UINT8 subtype, const UINT32 offset,
                                       const UINT32 size)
{
    IfwiPartitionInfo partition = { };
    partition.type = type;
    partition.subtype = subtype;
    partition.ptEntry.Offset = offset;
    partition.ptEntry.Size = size;
    return partition;
}

// The data partition and the boot partitions in use, in the order of the header
static std::vector<IfwiPartitionInfo> ifwiPartitions(const IFWI_HEADER_ENTRY & data,
                                                     const IFWI_HEADER_ENTRY (&boot)[IFWI_BOOT_PARTITIONS])
{
    std::vector<IfwiPartitionInfo> partitions;
    partitions.push_back(ifwiPartition(Types::IfwiPartition, Subtypes::DataIfwiPartition, data.Offset, data.Size));
    for (UINT32 i = 0; i < IFWI_BOOT_PARTITIONS; i++) {
        if (ifwiEntryUsed(boot[i]))
            partitions.push_back(
                ifwiPartition(Types::IfwiPartition, Subtypes::BootIfwiPartition, boot[i].Offset, boot[i].Size));
    }
    return partitions;
}

// The partition map: the partitions in offset order that fit into the region and overlap neither the header nor
// the partition before them, cut at the region's end, with paddings between them and up to the end. A single
// pass keeps tables with many invalid entries from taking quadratic time
static std::vector<IfwiPartitionInfo>
ifwiPartitionMap(ParserContext & context, std::vector<IfwiPartitionInfo> partitions, const UINT32 headerSize,
                 const UINT32 regionSize, const IfwiPartitionMessages & messages, const UModelIndex & header)
{
    std::stable_sort(partitions.begin(), partitions.end());
    std::vector<IfwiPartitionInfo> consistent;
    for (size_t i = 0; i < partitions.size(); i++) {
        IfwiPartitionInfo & partition = partitions[i];
        if (partition.ptEntry.Offset < headerSize) {
            context.msgError(messages.overlapsHeader,
                             UString("IFWI partition has intersection with IFWI layout header, skipped"), header);
            continue;
        }
        if ((UINT64)partition.ptEntry.Offset + partition.ptEntry.Size > (UINT64)regionSize) {
            if (partition.ptEntry.Offset >= regionSize) {
                context.msgError(messages.outsideImage,
                                 UString("IFWI partition is located outside of the opened image, skipped"),
                                 header);
                continue;
            }
            context.msgError(messages.tooBig, UString("IFWI partition can't fit into the region, truncated"),
                             header);
            partition.ptEntry.Size = regionSize - partition.ptEntry.Offset;
        }

        // Inside the previous partition, running past its end, or behind it with a gap
        const UINT32 previousEnd =
            consistent.empty() ? headerSize : consistent.back().ptEntry.Offset + consistent.back().ptEntry.Size;
        if (partition.ptEntry.Offset < previousEnd) {
            if (partition.ptEntry.Offset + partition.ptEntry.Size <= previousEnd)
                context.msgInfo(messages.insideAnother,
                                UString("IFWI partition is located inside another IFWI partition, skipped"),
                                header);
            else
                context.msgError(messages.overlap, UString("IFWI partition intersects with previous one, skipped"),
                                 header);
            continue;
        }
        if (partition.ptEntry.Offset > previousEnd)
            consistent.push_back(
                ifwiPartition(Types::Padding, 0, previousEnd, partition.ptEntry.Offset - previousEnd));
        consistent.push_back(partition);
    }

    // Without any valid partition, the rest of the region after the header becomes a single padding
    if (consistent.empty()) {
        UINT32 rest = 0;
        if (headerSize < regionSize)
            rest = regionSize - headerSize;
        consistent.push_back(ifwiPartition(Types::Padding, 0, headerSize, rest));
    }
    const UINT32 end = consistent.back().ptEntry.Offset + consistent.back().ptEntry.Size;
    if (end < regionSize)
        consistent.push_back(ifwiPartition(Types::Padding, 0, end, regionSize - end));
    return consistent;
}

// Whether a partition table starts the partition, or follows a ROM bypass vector there
static bool holdsPartitionTable(const UByteArray & partition)
{
    const ByteReader reader(partition);
    UINT32 signature = 0;
    if (reader.read(0, signature) && signature == FPT_HEADER_SIGNATURE)
        return true;
    return reader.read(ME_ROM_BYPASS_VECTOR_SIZE, signature) && signature == FPT_HEADER_SIGNATURE;
}

// Adds the partitions of the map and parses what they hold: a data partition starts with a partition table, a
// boot partition with a BPDT. In IFWI 1.7, a boot partition can start with a partition table, an empty data
// partition says so, and the redundancy flag adds a backup to each partition table
static void addIfwiPartitions(ParserContext & context, const UByteArray & region,
                              const std::vector<IfwiPartitionInfo> & partitions, const bool isIfwi17,
                              const bool redundant, const UModelIndex & parent, UString & meVersion)
{
    const bool isOsse =
        context.model->type(parent) == Types::Region && context.model->subtype(parent) == Subtypes::OsseRegion;
    for (size_t i = 0; i < partitions.size(); i++) {
        const IfwiPartitionInfo & entry = partitions[i];
        if (entry.ptEntry.Offset >= (UINT32)region.size())
            break;
        const UByteArray partition = region.mid(entry.ptEntry.Offset, entry.ptEntry.Size);
        if (entry.type == Types::Padding) {
            addPadding(context.model, entry.ptEntry.Offset, partition, parent);
            continue;
        }
        if (entry.type == Types::IfwiHeader) {
            addIfwi17Backup(context, region, entry.ptEntry, parent);
            continue;
        }

        UString name("Temp page");
        if (entry.subtype == Subtypes::DataIfwiPartition)
            name = UString("Data partition");
        else if (entry.subtype == Subtypes::BootIfwiPartition)
            name = UString("Boot partition");
        UINT32 emptyByte = UINT32_MAX;
        if (isIfwi17 && entry.subtype == Subtypes::DataIfwiPartition)
            emptyByte = uniformByte(partition);
        ItemInfo info;
        if (emptyByte <= UINT8_MAX)
            info.text("State", usprintf("empty (%02Xh)", emptyByte));
        const UModelIndex partitionIndex =
            context.model->addItem(entry.ptEntry.Offset, entry.type, entry.subtype, name, UString(), info.lines(),
                                   UByteArray(), partition, UByteArray(), parent);

        UModelIndex tableIndex;
        UINT32 signature = 0;
        const bool isData = entry.subtype == Subtypes::DataIfwiPartition;
        const bool isBoot = entry.subtype == Subtypes::BootIfwiPartition;
        const bool startsWithFpt = ByteReader(partition).read(0, signature) && signature == FPT_HEADER_SIGNATURE;
        const bool fptInBootPartition = isIfwi17 && startsWithFpt;
        // The OSSE leaves its data partition empty or keeps program code in it. In an ME region, a data partition
        // without a partition table is damaged
        bool holdsFpt = isBoot && fptInBootPartition;
        if (isData && emptyByte > UINT8_MAX)
            holdsFpt = !isOsse || holdsPartitionTable(partition);
        if (holdsFpt)
            parseFptRegion(context, partition, partitionIndex, tableIndex, meVersion, 0, NULL, redundant);
        else if (isBoot)
            parseBpdtRegion(context, partition, 0, 0, partitionIndex, tableIndex, meVersion);
    }
}

static USTATUS parseIfwi16Region(ParserContext & context, const UByteArray & region, const UModelIndex & parent,
                                 UModelIndex & index, UString & meVersion)
{
    IFWI_16_LAYOUT_HEADER header;
    if (!ByteReader(region).read(0, header)) {
        context.msgError(IfwiMessages::V16TooSmall, UString("ME region too small to fit IFWI 1.6 layout header"),
                         parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    ItemInfo info;
    addIfwiPartitionEntries(info, header.DataPartition, header.BootPartition);
    info.hex("Checksum", header.Checksum);
    index = context.model->addItem(0, Types::IfwiHeader, 0, UString("IFWI 1.6 header"), UString(), info.lines(),
                                   UByteArray(), region.left(sizeof(header)), UByteArray(), parent);

    const std::vector<IfwiPartitionInfo> map =
        ifwiPartitionMap(context, ifwiPartitions(header.DataPartition, header.BootPartition), sizeof(header),
                         (UINT32)region.size(), ifwi16Messages, index);
    addIfwiPartitions(context, region, map, false, false, parent, meVersion);
    return U_SUCCESS;
}

// The checksum is a CRC32 of HeaderSize bytes from the end of the ROM bypass vector, with the checksum zeroed. A
// size that leaves the checksum out or runs past the data gives none
static bool calculateIfwi17Checksum(const UByteArray & data, const IFWI_17_LAYOUT_HEADER & header,
                                    UINT32 & checksum)
{
    const UINT32 start = sizeof(header.RomBypassVector);
    const UINT32 checksumEnd = offsetof(IFWI_17_LAYOUT_HEADER, Checksum) + sizeof(header.Checksum);
    const UINT64 end = (UINT64)start + header.HeaderSize;
    if (end < checksumEnd || end > (UINT64)data.size())
        return false;
    const UByteArray covered =
        withZeroedField(data.mid(start, header.HeaderSize), offsetof(IFWI_17_LAYOUT_HEADER, Checksum) - start,
                        sizeof(header.Checksum));
    const UINT8* bytes = reinterpret_cast<const UINT8*>(covered.constData());
    checksum = (UINT32)crc32(0, bytes, (UINT32)covered.size());
    return true;
}

static bool addIfwi17Checksum(ItemInfo & info, const UByteArray & data, const IFWI_17_LAYOUT_HEADER & header)
{
    UINT32 computed = 0;
    if (calculateIfwi17Checksum(data, header, computed))
        return info.checksum("Checksum", header.Checksum, computed, 8);
    info.text("Checksum", usprintf("%08Xh, not verified, header size is invalid", header.Checksum));
    return true;
}

// What the fields of an IFWI 1.7 header at the start of the data say, with all its bytes behind it. Returns
// whether nothing is wrong with the checksum
static bool addIfwi17Fields(ItemInfo & info, const UByteArray & data, const IFWI_17_LAYOUT_HEADER & header,
                            const UINT32 headerSize)
{
    info.hex("Header size", header.HeaderSize);
    info.hex("Flags", header.Flags, 2);
    info.hex("Reserved", header.Reserved, 2);
    const bool isChecksumValid = addIfwi17Checksum(info, data, header);
    addIfwiPartitionEntries(info, header.DataPartition, header.BootPartition);
    info.hex("Temp page offset", header.TempPage.Offset);
    info.hex("Temp page size", header.TempPage.Size);
    IFWI_HEADER_ENTRY errorLog;
    const bool hasErrorLog = headerSize >= sizeof(IFWI_17_LAYOUT_HEADER) + sizeof(IFWI_HEADER_ENTRY)
        && ByteReader(data).read(sizeof(IFWI_17_LAYOUT_HEADER), errorLog);
    if (hasErrorLog) {
        info.hex("Error log offset", errorLog.Offset);
        info.hex("Error log size", errorLog.Size);
    }
    return isChecksumValid;
}

// Whether the bytes are a header like the first one: the same, or one of its size with a checksum that holds
static bool isIfwi17Backup(const UByteArray & data, const UByteArray & primary)
{
    if (data == primary)
        return true;
    IFWI_17_LAYOUT_HEADER header;
    IFWI_17_LAYOUT_HEADER first;
    const bool isOfItsSize = ByteReader(data).read(0, header)
        && ByteReader(primary).read(0, first)
        && header.HeaderSize == first.HeaderSize;
    UINT32 checksum = 0;
    return isOfItsSize && calculateIfwi17Checksum(data, header, checksum) && header.Checksum == checksum;
}

// The place of the copy of the header, in the gap between the header and the partitions, or 0 without one
static UINT32 findIfwi17Backup(const UByteArray & region, const UByteArray & primary,
                               const std::vector<IfwiPartitionInfo> & partitions)
{
    const UINT32 size = (UINT32)primary.size();
    for (size_t i = 0; i < sizeof(Ifwi17BackupOffsets) / sizeof(Ifwi17BackupOffsets[0]); i++) {
        const UINT32 offset = Ifwi17BackupOffsets[i];
        bool isFree = offset >= size;
        for (size_t j = 0; j < partitions.size(); j++) {
            const IFWI_HEADER_ENTRY & entry = partitions[j].ptEntry;
            const bool isApart = entry.Offset >= offset + size || (UINT64)entry.Offset + entry.Size <= offset;
            isFree = isFree && isApart;
        }
        if (isFree && isIfwi17Backup(region.mid(offset, size), primary))
            return offset;
    }
    return 0;
}

// Says in the info of one header whether the other one is the same
static void addComparison(ItemInfo & info, const char* other, const UINT32 offset, const bool identical)
{
    const UString label = UString(other) + usprintf(" header at %Xh", offset);
    UString value("differs");
    if (identical)
        value = UString("identical");
    info.text(label.toLocal8Bit(), value);
}

static void addIfwi17Backup(ParserContext & context, const UByteArray & region, const IFWI_HEADER_ENTRY & place,
                            const UModelIndex & parent)
{
    const UByteArray data = region.mid(place.Offset, place.Size);
    IFWI_17_LAYOUT_HEADER header;
    if (!ByteReader(data).read(0, header))
        return;
    ItemInfo info;
    addComparison(info, "Primary", 0, data == region.left(place.Size));
    (void)addIfwi17Fields(info, data, header, place.Size); // A wrong checksum is the one of the first header too
    (void)context.model->addItem(place.Offset, Types::IfwiHeader, Subtypes::BackupIfwiHeader,
                                 UString("IFWI 1.7 header"), UString(), info.lines(), UByteArray(), data,
                                 UByteArray(), parent);
}

static USTATUS parseIfwi17Region(ParserContext & context, const UByteArray & region, const UModelIndex & parent,
                                 UModelIndex & index, UString & meVersion)
{
    const ByteReader reader(region);
    IFWI_17_LAYOUT_HEADER header;
    if (!reader.read(0, header)) {
        context.msgError(IfwiMessages::V17TooSmall, UString("ME region too small to fit IFWI 1.7 layout header"),
                         parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // HeaderSize counts from the end of the ROM bypass vector. Newer images set it to 48h for one more entry,
    // the error log, which the data partition also holds as its ELOG partition. A size reaching into the data
    // partition is not taken, so a broken field can't push every partition out
    UINT32 headerSize = sizeof(IFWI_17_LAYOUT_HEADER);
    const UINT32 declaredSize = (UINT32)sizeof(header.RomBypassVector) + header.HeaderSize;
    const bool declaredSizeFits = declaredSize > headerSize
        && declaredSize <= header.DataPartition.Offset
        && declaredSize <= (UINT32)region.size();
    if (declaredSizeFits)
        headerSize = declaredSize;

    std::vector<IfwiPartitionInfo> partitions = ifwiPartitions(header.DataPartition, header.BootPartition);
    if (ifwiEntryUsed(header.TempPage))
        partitions.push_back(ifwiPartition(Types::IfwiPartition, Subtypes::DataPadding, header.TempPage.Offset,
                                           header.TempPage.Size));
    const UByteArray primary = region.left(headerSize);
    const UINT32 backupOffset = findIfwi17Backup(region, primary, partitions);

    ItemInfo info;
    if (backupOffset > 0) {
        addComparison(info, "Backup", backupOffset, region.mid(backupOffset, headerSize) == primary);
        partitions.push_back(ifwiPartition(Types::IfwiHeader, 0, backupOffset, headerSize));
    }
    const bool isChecksumValid = addIfwi17Fields(info, region, header, headerSize);
    index = context.model->addItem(0, Types::IfwiHeader, Subtypes::PrimaryIfwiHeader, UString("IFWI 1.7 header"),
                                   UString(), info.lines(), UByteArray(), primary, UByteArray(), parent);
    if (!isChecksumValid)
        context.msgError(IfwiMessages::V17ChecksumInvalid, UString("IFWI 1.7 header checksum is invalid"), index);

    const std::vector<IfwiPartitionInfo> map =
        ifwiPartitionMap(context, partitions, headerSize, (UINT32)region.size(), ifwi17Messages, index);
    const bool redundant = (header.Flags & IFWI_17_FLAG_REDUNDANT) != 0;
    addIfwiPartitions(context, region, map, true, redundant, parent, meVersion);
    return U_SUCCESS;
}

// The layout of an ME region: a partition table at the start or behind the ROM bypass vector, IFWI 1.6, or IFWI
// 1.7, whose data partitions always start with a partition table. Any region has bytes where the layouts keep the
// data partition's offset, so one that points outside the region only means the region hasn't that layout
static USTATUS parseMeRegionLayout(ParserContext & context, const UByteArray & meRegion, const UModelIndex & index,
                                   UString & meVersion)
{
    const ByteReader reader(meRegion);
    UModelIndex ptIndex;
    UINT32 signature = 0;
    UINT32 bypassedSignature = 0;
    if (!reader.read(0, signature) || !reader.read(ME_ROM_BYPASS_VECTOR_SIZE, bypassedSignature)) {
        context.msgError(MeMessages::TooSmallForBypassVector,
                         UString("ME region too small to fit ROM bypass vector"), index);
        return U_INVALID_ME_PARTITION_TABLE;
    }
    if (signature == FPT_HEADER_SIGNATURE || bypassedSignature == FPT_HEADER_SIGNATURE)
        return parseFptRegion(context, meRegion, index, ptIndex, meVersion);

    IFWI_16_LAYOUT_HEADER ifwi16Header;
    if (!reader.read(0, ifwi16Header)) {
        context.msgError(MeMessages::TooSmallForIfwi16,
                         UString("ME region too small to fit IFWI 1.6 layout header"), index);
        return U_INVALID_ME_PARTITION_TABLE;
    }
    if (reader.read(ifwi16Header.DataPartition.Offset, signature) && signature == FPT_HEADER_SIGNATURE)
        return parseIfwi16Region(context, meRegion, index, ptIndex, meVersion);

    IFWI_17_LAYOUT_HEADER ifwi17Header;
    if (!reader.read(0, ifwi17Header)) {
        context.msgError(MeMessages::TooSmallForIfwi17,
                         UString("ME region too small to fit IFWI 1.7 layout header"), index);
        return U_INVALID_ME_PARTITION_TABLE;
    }
    if (reader.read(ifwi17Header.DataPartition.Offset, signature) && signature == FPT_HEADER_SIGNATURE)
        return parseIfwi17Region(context, meRegion, index, ptIndex, meVersion);

    context.msgWarning(MeMessages::FormatUnknown, UString("Unknown ME region format"), index);
    return U_INVALID_ME_PARTITION_TABLE;
}

USTATUS parseMeRegionBody(ParserContext & context, const UModelIndex & index)
{
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    UString meVersion;
    const USTATUS status = parseMeRegionLayout(context, context.model->body(index), index, meVersion);
    if (meVersion.isEmpty())
        meVersion = UString("unknown");
    context.model->addInfo(index, UString("Version: ") + meVersion + UString("\n"));
    return status;
}

// The OSSE region is an IFWI 1.7 layout, with BPDTs in its boot partitions. The engine has no FTPR partition to
// give a version
USTATUS parseOsseRegionBody(ParserContext & context, const UModelIndex & index)
{
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    UModelIndex ptIndex;
    UString version;
    return parseIfwi17Region(context, context.model->body(index), index, ptIndex, version);
}
