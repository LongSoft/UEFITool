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
#include "../../ffs.h"
#include "../../messagenumbers.h"
#include "../../parsercontext.h"
#include "../../utility.h"
#include "../formats.h"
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

    UINT32 sizeCandidate = 0;
    // Parse partition table
    for (UINT16 i = 0; i < bpdtHeader.NumEntries; i++) {
        const BPDT_ENTRY & ptEntry = ptEntries[i];
        // Check that entry is present in the image
        if (ptEntry.Offset != 0
            && ptEntry.Offset != 0xFFFFFFFF
            && ptEntry.Size != 0
            && sizeCandidate < ptEntry.Offset + ptEntry.Size) {
            sizeCandidate = ptEntry.Offset + ptEntry.Size;
        }
    }

    // Check size candidate
    if (sizeCandidate == 0 || sizeCandidate > restSize) {
        if (!search.placeOnly)
            search.context.msgError(
                BpdtMessages::StoreSizeInvalid,
                usprintf("Invalid BpdtStore size (sizeCandidate = %Xh, restSize = %Xh)", sizeCandidate, restSize),
                search.index);
        return 0;
    }

    return sizeCandidate;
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

    UString name = UString("BPDT partition table");
    UString info =
        usprintf("Number of entries: %u\nVersion: %02Xh\nRedundancy flag: %Xh\nChecksum: %08Xh",
                 ptHeader.NumEntries, ptHeader.HeaderVersion, ptHeader.RedundancyFlag, ptHeader.Checksum);
    // Version 2 headers keep a CRC32 of the header after the signature and of the entries, with the checksum
    // field zeroed. What version 1 headers keep there is not known, so only its value is shown
    if (ptHeader.HeaderVersion == BPDT_HEADER_VERSION_2) {
        const UINT32 coveredOffset = sizeof(ptHeader.Signature);
        UByteArray covered = region.mid(coveredOffset, ptSize - coveredOffset);
        memset(covered.data() + offsetof(BPDT_HEADER, Checksum) - coveredOffset, 0, sizeof(ptHeader.Checksum));
        const UINT32 calculated =
            (UINT32)crc32(0, reinterpret_cast<const UINT8*>(covered.constData()), (UINT32)covered.size());
        info += (calculated == ptHeader.Checksum) ? UString(", valid")
                                                  : usprintf(", invalid, should be %08Xh", calculated);
    }
    info += usprintf("\nIFWI version: %Xh\nFITC version: %u.%u.%u.%u", ptHeader.IfwiVersion, ptHeader.FitcMajor,
                     ptHeader.FitcMinor, ptHeader.FitcHotfix, ptHeader.FitcBuild);

    // Add tree item
    index = model->addItem(localOffset, Types::BpdtStore, 0, name, UString(), info, header, body, UByteArray(),
                           Fixed, parent);

    // Adjust offset
    UINT32 offset = sizeof(BPDT_HEADER);

    // Add partition table entries
    std::vector<BPDT_PARTITION_INFO> partitions;
    for (size_t i = 0; i < ptEntries.size(); i++) {
        // Populate entry header
        const BPDT_ENTRY & ptEntry = ptEntries[i];

        // Get info
        name = bpdtEntryTypeToUString(ptEntry.Type);
        info = usprintf("Type: %Xh\nPartition offset: %Xh\nPartition length: %Xh", ptEntry.Type, ptEntry.Offset,
                        ptEntry.Size)
            + UString("\nSplit sub-partition first part: ")
            + (ptEntry.SplitSubPartitionFirstPart ? "Yes" : "No")
            + UString("\nSplit sub-partition second part: ")
            + (ptEntry.SplitSubPartitionSecondPart ? "Yes" : "No")
            + UString("\nCode sub-partition: ")
            + (ptEntry.CodeSubPartition ? "Yes" : "No")
            + UString("\nUMA cacheable: ")
            + (ptEntry.UmaCacheable ? "Yes" : "No");

        // Add tree item
        UByteArray entry(reinterpret_cast<const char*>(&ptEntry), sizeof(BPDT_ENTRY));
        UModelIndex entryIndex = model->addItem(localOffset + offset, Types::BpdtEntry, 0, name, UString(), info,
                                                UByteArray(), entry, UByteArray(), Fixed, index);

        // Adjust offset
        offset += sizeof(BPDT_ENTRY);

        if (ptEntry.Offset != 0 && ptEntry.Offset != 0xFFFFFFFF && ptEntry.Size != 0) {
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
            else {
                context.msgError(BpdtMessages::PartitionsOverlap,
                                 UString("BPDT partition intersects with previous one, skipped"), partition.index);
                continue;
            }
        }
        // Check for padding between the previous partition and this one
        else if (partition.ptEntry.Offset > previousPartitionEnd) {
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
        if (partitions[i].type == Types::BpdtPartition) {
            // Get info
            UString name = bpdtEntryTypeToUString(partitions[i].ptEntry.Type);
            UByteArray partition = region.mid(partitions[i].ptEntry.Offset, partitions[i].ptEntry.Size);

            UString info = usprintf("Type: %Xh", partitions[i].ptEntry.Type)
                + UString("\nSplit sub-partition first part: ")
                + (partitions[i].ptEntry.SplitSubPartitionFirstPart ? "Yes" : "No")
                + UString("\nSplit sub-partition second part: ")
                + (partitions[i].ptEntry.SplitSubPartitionSecondPart ? "Yes" : "No")
                + UString("\nCode sub-partition: ")
                + (partitions[i].ptEntry.CodeSubPartition ? "Yes" : "No")
                + UString("\nUMA cacheable: ")
                + (partitions[i].ptEntry.UmaCacheable ? "Yes" : "No");

            UString text = name;

            // Add tree item
            UModelIndex partitionIndex =
                model->addItem(localOffset + partitions[i].ptEntry.Offset, Types::BpdtPartition, 0, name, text,
                               info, UByteArray(), partition, UByteArray(), Fixed, parent);

            // Populate ME version from FTPR partition
            if (partitions[i].ptEntry.Type == BPDT_ENTRY_TYPE_FTPR) {
                meVersion = getMeVersionFromPartition(partition);
            }

            // Special case of S-BPDT
            if (partitions[i].ptEntry.Type == BPDT_ENTRY_TYPE_S_BPDT && !context.nestedTooDeep(partitionIndex)) {
                UModelIndex sbpdtIndex;
                UString meVersion;
                // Third parameter is a fixup for S-BPDT offset entries, because they are calculated from the start
                // of BIOS region
                parseBpdtRegion(context, partition, 0, partitions[i].ptEntry.Offset, partitionIndex, sbpdtIndex,
                                meVersion, splitPartitions);
            }

            // Parse code partitions
            UINT32 partitionSignature = 0;
            (void)ByteReader(partition).read(0, partitionSignature);
            SplitPartitionPart splitPartition;
            splitPartition.type = partitions[i].ptEntry.Type;
            splitPartition.isFirst = partitions[i].ptEntry.SplitSubPartitionFirstPart != 0;
            splitPartition.index = partitionIndex;
            if (partitionSignature == CPD_SIGNATURE && splitPartition.isFirst && splitPartitions != NULL) {
                splitPartitions->push_back(splitPartition);
            }
            else if (partitionSignature == CPD_SIGNATURE) {
                // Parse code partition contents
                UModelIndex cpdIndex;
                parseCpdRegion(context, partition, 0, partitionIndex, cpdIndex);
            }
            // EFW and SOC ESE package partitions, and some of unknown type, hold a BPDT of their own with offsets
            // from their start
            else if (partitions[i].ptEntry.Type != BPDT_ENTRY_TYPE_S_BPDT
                     && (partitionSignature == BPDT_GREEN_SIGNATURE || partitionSignature == BPDT_YELLOW_SIGNATURE)
                     && !context.nestedTooDeep(partitionIndex)) {
                UModelIndex nestedIndex;
                UString nestedVersion;
                parseBpdtRegion(context, partition, 0, 0, partitionIndex, nestedIndex, nestedVersion,
                                splitPartitions);
            }
            // The second part of a split sub-partition goes on where the first part, listed in another BPDT,
            // stops, so its modules can't be placed from here. Volumes in it, like the NVRAM of an OBB, are found
            else if (partitions[i].ptEntry.SplitSubPartitionSecondPart) {
                if (splitPartitions != NULL && !splitPartition.isFirst)
                    splitPartitions->push_back(splitPartition);
                else
                    (void)context.parseRawArea(partitionIndex);
            }

            // Known types have gaps between them, so the name table decides which ones are known
            if (name.startsWith("Unknown")) {
                context.msgWarning(BpdtMessages::EntryTypeUnknown, UString("BPDT entry of unknown type found"),
                                   partitionIndex);
            }
        }
        else if (partitions[i].type == Types::Padding) {
            UByteArray padding = region.mid(partitions[i].ptEntry.Offset, partitions[i].ptEntry.Size);

            // Add tree item
            addPadding(model, localOffset + partitions[i].ptEntry.Offset, padding, parent);
        }
    }

    // Try getting ME version from RBEP partition if it's still not found
    if (meVersion.isEmpty()) {
        for (size_t i = 0; i < partitions.size(); i++) {
            if (partitions[i].type == Types::BpdtPartition) {
                // Populate ME version from RBEP partition
                if (partitions[i].ptEntry.Type == BPDT_ENTRY_TYPE_RBEP) {
                    UByteArray partition = region.mid(partitions[i].ptEntry.Offset, partitions[i].ptEntry.Size);
                    meVersion = getMeVersionFromPartition(partition);
                }
            }
        }
    }

    return U_SUCCESS;
}
