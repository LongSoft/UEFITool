/* intel_bpdt.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Boot partition descriptor tables (BPDT) of IFWI images.
 */

#include "intel_bpdt.h"

#include <algorithm>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../utility.h"
#include "../formats.h"
#include "intel_me_code.h"
#include "intel_me_manifest.h"

// BPDT partition info
typedef struct BPDT_PARTITION_INFO_ {
    BPDT_ENTRY ptEntry = { };
    UINT8 type = 0;
    UModelIndex index;
    friend bool operator<(const struct BPDT_PARTITION_INFO_ & lhs, const struct BPDT_PARTITION_INFO_ & rhs)
    {
        return lhs.ptEntry.Offset < rhs.ptEntry.Offset;
    }
} BPDT_PARTITION_INFO;

UString bpdtEntryTypeToUString(const UINT16 type)
{
    switch (type) {
        case BPDT_ENTRY_TYPE_SMIP:        return UString("OEM SMIP");
        case BPDT_ENTRY_TYPE_RBEP:        return UString("ROM Boot Extensions");
        case BPDT_ENTRY_TYPE_FTPR:        return UString("Bring Up");
        case BPDT_ENTRY_TYPE_UCOD:        return UString("Microcode");
        case BPDT_ENTRY_TYPE_IBBP:        return UString("IBB");
        case BPDT_ENTRY_TYPE_S_BPDT:      return UString("Secondary BPDT");
        case BPDT_ENTRY_TYPE_OBBP:        return UString("OBB");
        case BPDT_ENTRY_TYPE_NFTP:        return UString("Main");
        case BPDT_ENTRY_TYPE_ISHC:        return UString("ISH");
        case BPDT_ENTRY_TYPE_DLMP:        return UString("Debug Launch Module");
        case BPDT_ENTRY_TYPE_UEBP:        return UString("IFP Bypass");
        case BPDT_ENTRY_TYPE_UTOK:        return UString("Debug Tokens");
        case BPDT_ENTRY_TYPE_UFS_PHY:     return UString("UFS PHY Config");
        case BPDT_ENTRY_TYPE_UFS_GPP_LUN: return UString("UFS GPP LUN");
        case BPDT_ENTRY_TYPE_PMCP:        return UString("PMC");
        case BPDT_ENTRY_TYPE_IUNP:        return UString("iUnit");
        case BPDT_ENTRY_TYPE_NVMC:        return UString("NVM Config");
        case BPDT_ENTRY_TYPE_UEP:         return UString("Unified Emulation");
        case BPDT_ENTRY_TYPE_WCOD:        return UString("WLAN Microcode");
        case BPDT_ENTRY_TYPE_LOCL:        return UString("LOCL Sprites");
        case BPDT_ENTRY_TYPE_OEMP:        return UString("OEM Key Manifest");
        case BPDT_ENTRY_TYPE_FITC:        return UString("Build Config");
        case BPDT_ENTRY_TYPE_PAVP:        return UString("PAVP");
        case BPDT_ENTRY_TYPE_IOMP:        return UString("TCSS FW IOM");
        case BPDT_ENTRY_TYPE_XPHY:        return UString("TCSS FW PHY");
        case BPDT_ENTRY_TYPE_TBTP:        return UString("TCSS TBT");
        case BPDT_ENTRY_TYPE_PLTS:        return UString("Platform Settings");
        case BPDT_ENTRY_TYPE_RES27:       return UString("Reserved 27");
        case BPDT_ENTRY_TYPE_RES28:       return UString("Reserved 28");
        case BPDT_ENTRY_TYPE_RES29:       return UString("Reserved 29");
        case BPDT_ENTRY_TYPE_RES30:       return UString("Reserved 30");
        case BPDT_ENTRY_TYPE_DPHY:        return UString("Dekel PHY");
        case BPDT_ENTRY_TYPE_PCHC:        return UString("PCH Config");
        case BPDT_ENTRY_TYPE_ISIF:        return UString("ISI FW");
        case BPDT_ENTRY_TYPE_ISIC:        return UString("ISI Config");
        case BPDT_ENTRY_TYPE_HBMI:        return UString("HBM IO");
        case BPDT_ENTRY_TYPE_OMSM:        return UString("OOB MSM");
        case BPDT_ENTRY_TYPE_GTGP:        return UString("GT-GPU");
        case BPDT_ENTRY_TYPE_MDFI:        return UString("MDF IO");
        case BPDT_ENTRY_TYPE_PUNP:        return UString("PUnit");
        case BPDT_ENTRY_TYPE_PHYP:        return UString("GSC PHY");
        case BPDT_ENTRY_TYPE_SAMF:        return UString("SAM FW");
        case BPDT_ENTRY_TYPE_PPHY:        return UString("PPHY");
        case BPDT_ENTRY_TYPE_GBST:        return UString("GBST");
        case BPDT_ENTRY_TYPE_TCCP:        return UString("TCC");
        case BPDT_ENTRY_TYPE_PSEP:        return UString("PSE");
        case BPDT_ENTRY_TYPE_EFW:         return UString("EFW");
        case BPDT_ENTRY_TYPE_SOC_ESE:     return UString("SOC ESE Package");
        // Named after the CPD partitions they hold, as found in Intel images
        case BPDT_ENTRY_TYPE_EFWP: return UString("EFWP");
        case BPDT_ENTRY_TYPE_DCOD: return UString("DCOD");
        case BPDT_ENTRY_TYPE_PCOD: return UString("PCOD");
        case BPDT_ENTRY_TYPE_ADSP: return UString("ADSP");
        case BPDT_ENTRY_TYPE_SOCC: return UString("SOCC");
        case BPDT_ENTRY_TYPE_EFWS: return UString("EFWS");
        case BPDT_ENTRY_TYPE_SSPH: return UString("SSPH");
        case BPDT_ENTRY_TYPE_PMCS: return UString("PMCS");
        case BPDT_ENTRY_TYPE_ACOD: return UString("ACOD");
        case BPDT_ENTRY_TYPE_CNVI: return UString("CNVI");
        case BPDT_ENTRY_TYPE_OSSR: return UString("OSSR");
        case BPDT_ENTRY_TYPE_OSKM: return UString("OSKM");
        case BPDT_ENTRY_TYPE_OSRT: return UString("OSRT");
    }
    return usprintf("Unknown %04Xh", type);
}

// An entry without an offset or a size leads to no partition
static bool bpdtEntryUsed(const BPDT_ENTRY & entry)
{
    return entry.Offset != 0 && entry.Offset != BPDT_ENTRY_OFFSET_UNUSED && entry.Size != 0;
}

// The flags of an entry, which the info of its partition repeats
static void bpdtEntryFlags(ItemInfo & info, const BPDT_ENTRY & entry)
{
    info.yesNo("Split sub-partition first part", entry.SplitSubPartitionFirstPart);
    info.yesNo("Split sub-partition second part", entry.SplitSubPartitionSecondPart);
    info.yesNo("Code sub-partition", entry.CodeSubPartition);
    info.yesNo("UMA cacheable", entry.UmaCacheable);
}

// Version 2 headers keep a CRC32 of the header after the signature and of the entries, with the checksum field
// zeroed
static UINT32 bpdtChecksum(const UByteArray & region, const BPDT_HEADER & header, const UINT32 tableSize)
{
    const UINT32 coveredOffset = sizeof(header.Signature);
    const UByteArray covered =
        withZeroedField(region.mid(coveredOffset, tableSize - coveredOffset),
                        offsetof(BPDT_HEADER, Checksum) - coveredOffset, sizeof(header.Checksum));
    return (UINT32)crc32(0, reinterpret_cast<const UINT8*>(covered.constData()), (UINT32)covered.size());
}

// The size of a BPDT that the search found by its signature, from the ends of its partitions, or 0 if it only
// looks like one
UINT32 bpdtStoreSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    const UINT32 restSize = (UINT32)search.data.size() - offset;
    BPDT_HEADER bpdtHeader;
    if (!reader.read(offset, bpdtHeader))
        return 0;

    // Check NumEntries to be sane
    if (bpdtHeader.NumEntries > 0x100)
        return 0;

    // Check HeaderVersion to be 1
    if (bpdtHeader.HeaderVersion != BPDT_HEADER_VERSION_1) // Check only for IFWI 2.0 headers in raw areas
        return 0;

    // Check RedundancyFlag to be 0 or 1, only for IFWI 2.0 headers in raw areas
    if (bpdtHeader.RedundancyFlag != 0 && bpdtHeader.RedundancyFlag != 1)
        return 0;

    // Check data size again
    std::vector<BPDT_ENTRY> ptEntries;
    if (!reader.readArray(offset + sizeof(BPDT_HEADER), bpdtHeader.NumEntries, ptEntries))
        return 0;

    // The partitions' ends are added in 64 bits, so an end past 4 GB doesn't wrap around to one that fits
    UINT64 sizeCandidate = 0;
    for (UINT16 i = 0; i < bpdtHeader.NumEntries; i++) {
        const BPDT_ENTRY & ptEntry = ptEntries[i];
        const UINT64 partitionEnd = (UINT64)ptEntry.Offset + ptEntry.Size;
        if (bpdtEntryUsed(ptEntry) && sizeCandidate < partitionEnd)
            sizeCandidate = partitionEnd;
    }

    // Check size candidate
    if (sizeCandidate == 0 || sizeCandidate > restSize) {
        if (!search.placeOnly)
            search.context.msgError(BpdtMessages::StoreSizeInvalid,
                                    usprintf("Invalid BpdtStore size (sizeCandidate = %" PRIX64
                                             "h, restSize = %Xh)",
                                             sizeCandidate, restSize),
                                    search.index);
        return 0;
    }

    return (UINT32)sizeCandidate;
}

// Parses what a partition holds: a secondary BPDT, whose offsets count from the start of the table that lists
// it, a code partition directory, a BPDT of its own, or the second part of a split partition
static void parseBpdtPartition(ParserContext & context, const UByteArray & partition, const BPDT_ENTRY & entry,
                               const UModelIndex & partitionIndex,
                               std::vector<SplitPartitionPart>* splitPartitions)
{
    if (entry.Type == BPDT_ENTRY_TYPE_S_BPDT && !context.nestedTooDeep(partitionIndex)) {
        UModelIndex sbpdtIndex;
        UString sbpdtVersion;
        parseBpdtRegion(context, partition, 0, entry.Offset, partitionIndex, sbpdtIndex, sbpdtVersion,
                        splitPartitions);
    }

    UINT32 partitionSignature = 0;
    (void)ByteReader(partition).read(0, partitionSignature);
    SplitPartitionPart splitPartition;
    splitPartition.type = entry.Type;
    splitPartition.isFirst = entry.SplitSubPartitionFirstPart != 0;
    splitPartition.index = partitionIndex;
    const bool isBpdt = partitionSignature == BPDT_GREEN_SIGNATURE || partitionSignature == BPDT_YELLOW_SIGNATURE;
    if (partitionSignature == CPD_SIGNATURE && splitPartition.isFirst && splitPartitions != NULL) {
        splitPartitions->push_back(splitPartition);
    }
    else if (partitionSignature == CPD_SIGNATURE) {
        UModelIndex cpdIndex;
        parseCpdRegion(context, partition, 0, partitionIndex, cpdIndex);
    }
    // EFW and SOC ESE package partitions, and some of unknown type, hold a BPDT of their own with offsets from
    // their start
    else if (entry.Type != BPDT_ENTRY_TYPE_S_BPDT && isBpdt && !context.nestedTooDeep(partitionIndex)) {
        UModelIndex nestedIndex;
        UString nestedVersion;
        parseBpdtRegion(context, partition, 0, 0, partitionIndex, nestedIndex, nestedVersion, splitPartitions);
    }
    // The second part of a split sub-partition goes on where the first part, listed in another BPDT, stops, so its
    // modules can't be placed from here. Volumes in it, like the NVRAM of an OBB, are found
    else if (entry.SplitSubPartitionSecondPart && splitPartitions != NULL && !splitPartition.isFirst) {
        splitPartitions->push_back(splitPartition);
    }
    else if (entry.SplitSubPartitionSecondPart) {
        (void)parseRawArea(context, partitionIndex);
    }
}

USTATUS parseBpdtRegion(ParserContext & context, const UByteArray & region, const UINT32 localOffset,
                        const UINT32 sbpdtOffsetFixup, const UModelIndex & parent, UModelIndex & index,
                        UString & meVersion, std::vector<SplitPartitionPart>* splitPartitions)
{
    TreeModel* model = context.model;
    UINT32 regionSize = (UINT32)region.size();

    // Populate partition table header
    const ByteReader reader(region);
    BPDT_HEADER ptHeader;
    if (!reader.read(0, ptHeader)) {
        context.msgError(BpdtMessages::TooSmallForHeader,
                         UString("BPDT region too small to fit BPDT partition table header"), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // Check numEntries to be sane
    if (ptHeader.NumEntries >= 0x100) {
        context.msgError(BpdtMessages::TooManyEntries, UString("Too many BPDT partition table entries"), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // Check region size again
    std::vector<BPDT_ENTRY> ptEntries;
    if (!reader.readArray(sizeof(BPDT_HEADER), ptHeader.NumEntries, ptEntries)) {
        context.msgError(BpdtMessages::TooSmallForTable,
                         UString("BPDT region too small to fit BPDT partition table"), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }
    UINT32 ptBodySize = ptHeader.NumEntries * sizeof(BPDT_ENTRY);
    UINT32 ptSize = sizeof(BPDT_HEADER) + ptBodySize;

    // Get info
    UByteArray header = region.left(sizeof(BPDT_HEADER));
    UByteArray body = region.mid(sizeof(BPDT_HEADER), ptBodySize);

    ItemInfo tableInfo;
    tableInfo.number("Number of entries", ptHeader.NumEntries);
    tableInfo.hex("Version", ptHeader.HeaderVersion, 2);
    tableInfo.hex("Redundancy flag", ptHeader.RedundancyFlag);
    // What version 1 headers keep in the checksum field is not known, so only its value is shown
    bool isChecksumValid = true;
    if (ptHeader.HeaderVersion == BPDT_HEADER_VERSION_2)
        isChecksumValid =
            tableInfo.checksum("Checksum", ptHeader.Checksum, bpdtChecksum(region, ptHeader, ptSize), 8);
    else
        tableInfo.hex("Checksum", ptHeader.Checksum, 8);
    tableInfo.hex("IFWI version", ptHeader.IfwiVersion);
    tableInfo.text(
        "FITC version",
        usprintf("%u.%u.%u.%u", ptHeader.FitcMajor, ptHeader.FitcMinor, ptHeader.FitcHotfix, ptHeader.FitcBuild));
    index = model->addItem(localOffset, Types::BpdtStore, 0, UString("BPDT partition table"), UString(),
                           tableInfo.lines(), header, body, UByteArray(), parent);
    if (!isChecksumValid)
        context.msgError(BpdtMessages::ChecksumInvalid, UString("BPDT partition table checksum is invalid"),
                         index);

    // Adjust offset
    UINT32 offset = sizeof(BPDT_HEADER);

    // Add partition table entries
    std::vector<BPDT_PARTITION_INFO> partitions;
    for (size_t i = 0; i < ptEntries.size(); i++) {
        // Populate entry header
        const BPDT_ENTRY & ptEntry = ptEntries[i];

        ItemInfo entryInfo;
        entryInfo.hex("Type", ptEntry.Type);
        entryInfo.hex("Partition offset", ptEntry.Offset);
        entryInfo.hex("Partition length", ptEntry.Size);
        bpdtEntryFlags(entryInfo, ptEntry);
        UByteArray entry(reinterpret_cast<const char*>(&ptEntry), sizeof(BPDT_ENTRY));
        UModelIndex entryIndex =
            model->addItem(localOffset + offset, Types::BpdtEntry, 0, bpdtEntryTypeToUString(ptEntry.Type),
                           UString(), entryInfo.lines(), UByteArray(), entry, UByteArray(), index);

        // Adjust offset
        offset += sizeof(BPDT_ENTRY);

        if (bpdtEntryUsed(ptEntry)) {
            // Add to partitions vector
            BPDT_PARTITION_INFO partition = { };
            partition.type = Types::BpdtPartition;
            partition.ptEntry = ptEntry;
            partition.ptEntry.Offset -= sbpdtOffsetFixup;
            partition.index = entryIndex;
            partitions.push_back(partition);
        }
    }

    // Sort partitions by offset, equal ones in table order, then keep the ones that fit into the region and don't
    // intersect the previous one, with paddings between them. A single pass keeps tables with many invalid
    // entries from taking quadratic time
    std::stable_sort(partitions.begin(), partitions.end());
    std::vector<BPDT_PARTITION_INFO> consistent;
    for (size_t i = 0; i < partitions.size(); i++) {
        BPDT_PARTITION_INFO & partition = partitions[i];

        // Check intersection with the partition table header
        if (partition.ptEntry.Offset < ptSize) {
            context.msgError(BpdtMessages::PartitionOverlapsTable,
                             UString("BPDT partition has intersection with BPDT partition table, skipped"),
                             partition.index);
            continue;
        }

        // Check that the partition is fully present in the image
        if ((UINT64)partition.ptEntry.Offset + (UINT64)partition.ptEntry.Size > regionSize) {
            if ((UINT64)partition.ptEntry.Offset >= (UINT64)region.size()) {
                context.msgError(BpdtMessages::PartitionOutsideImage,
                                 UString("BPDT partition is located outside of the opened image, skipped"),
                                 partition.index);
                continue;
            }
            context.msgError(BpdtMessages::PartitionTooBig,
                             UString("BPDT partition can't fit into its region, truncated"), partition.index);
            partition.ptEntry.Size = regionSize - (UINT32)partition.ptEntry.Offset;
        }

        // Check for intersection with the previous partition
        const UINT32 previousPartitionEnd =
            consistent.empty() ? ptSize : consistent.back().ptEntry.Offset + consistent.back().ptEntry.Size;
        if (partition.ptEntry.Offset < previousPartitionEnd) {
            // Check if the partition is located inside the previous one
            if (partition.ptEntry.Offset + partition.ptEntry.Size <= previousPartitionEnd) {
                context.msgWarning(BpdtMessages::PartitionInsideAnother,
                                   UString("BPDT partition is located inside another BPDT partition, skipped"),
                                   partition.index);
                continue;
            }
            context.msgError(BpdtMessages::PartitionsOverlap,
                             UString("BPDT partition intersects with previous one, skipped"), partition.index);
            continue;
        }
        // Check for padding between the previous partition and this one
        if (partition.ptEntry.Offset > previousPartitionEnd) {
            BPDT_PARTITION_INFO padding = { };
            padding.ptEntry.Offset = previousPartitionEnd;
            padding.ptEntry.Size = partition.ptEntry.Offset - previousPartitionEnd;
            padding.type = Types::Padding;
            consistent.push_back(padding);
        }
        consistent.push_back(partition);
    }
    partitions.swap(consistent);

    // Without any valid partition, the rest of the region after the partition table becomes a single padding
    BPDT_PARTITION_INFO padding = { };
    if (partitions.empty()) {
        padding.ptEntry.Offset = ptSize;
        padding.ptEntry.Size = ptSize < regionSize ? regionSize - ptSize : 0;
        padding.type = Types::Padding;
        partitions.push_back(padding);
    }
    // Check for padding after the last partition
    if ((UINT32)partitions.back().ptEntry.Offset + (UINT32)partitions.back().ptEntry.Size < regionSize) {
        padding.ptEntry.Offset = partitions.back().ptEntry.Offset + partitions.back().ptEntry.Size;
        padding.ptEntry.Size = regionSize - padding.ptEntry.Offset;
        padding.type = Types::Padding;
        partitions.push_back(padding);
    }

    // Partition map is consistent
    for (size_t i = 0; i < partitions.size(); i++) {
        const BPDT_ENTRY & entry = partitions[i].ptEntry;
        UByteArray partition = region.mid(entry.Offset, entry.Size);
        if (partitions[i].type == Types::Padding) {
            addPadding(model, localOffset + entry.Offset, partition, parent);
            continue;
        }
        if (partitions[i].type != Types::BpdtPartition)
            continue;
        // The contents of a split partition go on in its other part
        UINT32 usedSize = entry.Size;
        if (!entry.SplitSubPartitionFirstPart && !entry.SplitSubPartitionSecondPart)
            usedSize = mePartitionUsedSize(partition);
        partition = partition.left(usedSize);

        const UString name = bpdtEntryTypeToUString(entry.Type);
        ItemInfo info;
        info.hex("Type", entry.Type);
        bpdtEntryFlags(info, entry);
        const UModelIndex partitionIndex =
            model->addItem(localOffset + entry.Offset, Types::BpdtPartition, 0, name, UString(), info.lines(),
                           UByteArray(), partition, UByteArray(), parent);
        if (usedSize < entry.Size)
            model->addInfoLine(partitionIndex, meReservedSizeInfo(entry.Size));
        if (entry.Type == BPDT_ENTRY_TYPE_FTPR)
            meVersion = getMeVersionFromPartition(partition);
        parseBpdtPartition(context, partition, entry, partitionIndex, splitPartitions);

        // Known types have gaps between them, so the name table decides which ones are known
        if (name.startsWith("Unknown")) {
            context.msgWarning(BpdtMessages::EntryTypeUnknown, UString("BPDT entry of unknown type found"),
                               partitionIndex);
        }
        MePartitionGap gap = { entry.Offset + usedSize, entry.Offset + entry.Size, entry.Offset + entry.Size };
        if (i + 1 < partitions.size() && partitions[i + 1].type == Types::Padding) {
            i += 1;
            gap.end += partitions[i].ptEntry.Size;
        }
        addMePartitionGap(model, region, gap, localOffset, parent);
    }

    // Without a Bring Up partition, the version comes from the ROM Boot Extensions, the last of them
    if (!meVersion.isEmpty())
        return U_SUCCESS;
    for (size_t i = 0; i < partitions.size(); i++) {
        const BPDT_ENTRY & entry = partitions[i].ptEntry;
        if (partitions[i].type == Types::BpdtPartition && entry.Type == BPDT_ENTRY_TYPE_RBEP)
            meVersion = getMeVersionFromPartition(region.mid(entry.Offset, entry.Size));
    }

    return U_SUCCESS;
}
