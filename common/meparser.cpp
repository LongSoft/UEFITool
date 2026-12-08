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

#include "ffs.h"
#include "me.h"
#include "meparser.h"
#include "parsingdata.h"
#include "utility.h"

#ifdef U_ENABLE_ME_PARSING_SUPPORT

struct FPT_PARTITION_INFO {
    FPT_HEADER_ENTRY ptEntry;
    UINT8 type;
    UModelIndex index;
    size_t container; // For a partition nested in another one, the index of that one in the partition map
    // A partition goes before the ones it holds, which start where it does or later and are smaller
    friend bool operator< (const FPT_PARTITION_INFO & lhs, const FPT_PARTITION_INFO & rhs) {
        return lhs.ptEntry.Offset < rhs.ptEntry.Offset
            || (lhs.ptEntry.Offset == rhs.ptEntry.Offset && lhs.ptEntry.Size > rhs.ptEntry.Size);
    }
};

// Code partitions that start with a CPD get its modules as children
static bool fptPartitionHasCpd(const UByteArray & region, const FPT_HEADER_ENTRY & entry)
{
    return entry.Type == 0 && entry.Size >= sizeof(UINT32)
        && (UINT64)entry.Offset + sizeof(UINT32) <= (UINT64)region.size()
        && readUnaligned((const UINT32*)(region.constData() + entry.Offset)) == CPD_SIGNATURE;
}

struct IFWI_PARTITION_INFO {
    IFWI_HEADER_ENTRY ptEntry;
    UINT8 type;
    UINT8 subtype;
    friend bool operator< (const IFWI_PARTITION_INFO & lhs, const IFWI_PARTITION_INFO & rhs){ return lhs.ptEntry.Offset < rhs.ptEntry.Offset; }
};

USTATUS MeParser::parseMeRegionBody(const UModelIndex & index)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    UString meVersion;
    USTATUS status = U_INVALID_ME_PARTITION_TABLE;
    bool parsing_done = false;

    // Obtain ME region
    UByteArray meRegion = model->body(index);
    UINT32 regionSize = (UINT32)meRegion.size();

    // Check ME signature to determine its version
    // Try ME v11 and older layout
    {
        // Check region size
        if ((UINT32)meRegion.size() < ME_ROM_BYPASS_VECTOR_SIZE + sizeof(UINT32)) {
            msg(usprintf("%s: ME region too small to fit ROM bypass vector", __FUNCTION__), index);
            status = U_INVALID_ME_PARTITION_TABLE;
            parsing_done = true;
        }

        if (!parsing_done &&
            (readUnaligned((const UINT32*)meRegion.constData()) == FPT_HEADER_SIGNATURE
             || readUnaligned((const UINT32*)(meRegion.constData() + ME_ROM_BYPASS_VECTOR_SIZE))
                == FPT_HEADER_SIGNATURE)) {
            UModelIndex ptIndex;
            status = parseFptRegion(meRegion, index, ptIndex, meVersion);
            parsing_done = true;
        }
    }

    // Try IFWI 1.6
    if (!parsing_done) {
        // Check region size
        if (regionSize < sizeof(IFWI_16_LAYOUT_HEADER)) {
            msg(usprintf("%s: ME region too small to fit IFWI 1.6 layout header", __FUNCTION__), index);
            status = U_INVALID_ME_PARTITION_TABLE;
            parsing_done = true;
        }

        const IFWI_16_LAYOUT_HEADER* ifwi16Header = (const IFWI_16_LAYOUT_HEADER*)meRegion.constData();
        // Check region size again
        // In 64 bits, an offset from the image plus 4 can wrap a 32-bit size_t
        if (!parsing_done && (UINT64)regionSize < (UINT64)ifwi16Header->DataPartition.Offset + sizeof(UINT32)) {
            msg(usprintf("%s: ME region too small to fit IFWI 1.6 data partition", __FUNCTION__), index);
            status = U_INVALID_ME_PARTITION_TABLE;
            parsing_done = true;
        }
        // Data partition always points to FPT header
        if (!parsing_done
            && readUnaligned((const UINT32*)(meRegion.constData() + ifwi16Header->DataPartition.Offset))
                == FPT_HEADER_SIGNATURE) {
            UModelIndex ptIndex;
            status = parseIfwi16Region(meRegion, index, ptIndex, meVersion);
            parsing_done = true;
        }
    }

    // Try IFWI 1.7
    if (!parsing_done) {
        // Check region size
        if (regionSize < sizeof(IFWI_17_LAYOUT_HEADER)) {
            msg(usprintf("%s: ME region too small to fit IFWI 1.7 layout header", __FUNCTION__), index);
            status = U_INVALID_ME_PARTITION_TABLE;
            parsing_done = true;
        }

        const IFWI_17_LAYOUT_HEADER* ifwi17Header = (const IFWI_17_LAYOUT_HEADER*)meRegion.constData();
        // Check region size agan
        // In 64 bits, an offset from the image plus 4 can wrap a 32-bit size_t
        if (!parsing_done && (UINT64)regionSize < (UINT64)ifwi17Header->DataPartition.Offset + sizeof(UINT32)) {
            msg(usprintf("%s: ME region too small to fit IFWI 1.7 data partition", __FUNCTION__), index);
            status = U_INVALID_ME_PARTITION_TABLE;
            parsing_done = true;
        }
        // Data partition always points to FPT header
        if (!parsing_done
            && readUnaligned((const UINT32*)(meRegion.constData() + ifwi17Header->DataPartition.Offset))
                == FPT_HEADER_SIGNATURE) {
            UModelIndex ptIndex;
            status = parseIfwi17Region(meRegion, index, ptIndex, meVersion);
            parsing_done = true;
        }
    }

    // Something else entirely
    if (!parsing_done) {
        msg(usprintf("%s: unknown ME region format", __FUNCTION__), index);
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

// Adds an FPT partition, with the CPD of a code partition parsed over its first cpdSize bytes
UModelIndex MeParser::addFptPartition(const UByteArray & region, const FPT_HEADER_ENTRY & entry,
                                      const UINT32 cpdSize, const UINT32 offset, const UModelIndex & parent,
                                      UString & meVersion)
{
    UByteArray partition = region.mid(entry.Offset, entry.Size);
    UString name = visibleAsciiOrHex((UINT8*)entry.Name, 4);
    const UINT8 subtype = (UINT8)(Subtypes::CodeFptPartition + entry.Type);
    UModelIndex index = model->addItem(offset, Types::FptPartition, subtype, name, UString(),
                                       usprintf("Partition type: %02Xh\n", entry.Type), UByteArray(), partition,
                                       UByteArray(), Fixed, parent);

    // Populate ME version from FTPR partition
    if (name == UString("FTPR")) {
        meVersion = ffsParser->getMeVersionFromPartition(partition);
    }

    // Parse code partition contents
    if (cpdSize > 0 && fptPartitionHasCpd(region, entry)) {
        UModelIndex cpdIndex;
        ffsParser->parseCpdRegion(partition.left(cpdSize), 0, index, cpdIndex);
    }
    return index;
}

USTATUS MeParser::parseFptRegion(const UByteArray & region, const UModelIndex & parent, UModelIndex & index, UString & meVersion)
{
    // Check region size
    if ((UINT32)region.size() < sizeof(FPT_HEADER)) {
        msg(usprintf("%s: region too small to fit the FPT partition table header", __FUNCTION__), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // Populate partition table header
    const FPT_HEADER* ptHeader = (const FPT_HEADER*)region.constData();
    UINT32 romBypassVectorSize = 0;
    if (readUnaligned((const UINT32*)region.constData()) != FPT_HEADER_SIGNATURE) {
        // Adjust the header to skip ROM bypass vector
        romBypassVectorSize = ME_ROM_BYPASS_VECTOR_SIZE;
        ptHeader = (const FPT_HEADER*)(region.constData() + romBypassVectorSize);
    }

    // Check numEntries to be sane
    if (ptHeader->NumEntries >= 0x100) {
        msg(usprintf("%s: too many FPT partition table entries", __FUNCTION__), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // Check region size again
    UINT32 ptBodySize = ptHeader->NumEntries * sizeof(FPT_HEADER_ENTRY);
    UINT32 ptSize = romBypassVectorSize + sizeof(FPT_HEADER) + ptBodySize;
    if ((UINT32)region.size() < ptSize) {
        msg(usprintf("%s: ME region too small to fit the FPT partition table", __FUNCTION__), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // Get info
    UByteArray header = region.left(romBypassVectorSize + sizeof(FPT_HEADER));
    UByteArray body = region.mid(header.size(), ptBodySize);

    UString name = UString("FPT partition table");
    UString info;

    // Special case of FPT header version 2.1
    if (ptHeader->HeaderVersion == FPT_HEADER_VERSION_21) {
        const FPT_HEADER_21* ptHeader21 = (const FPT_HEADER_21*)ptHeader;

        info = usprintf("ROM bypass vector: %s\nNumber of entries: %u\nHeader version: %02Xh\nEntry version: %02Xh\n"
                        "Header length: %02Xh\nFlags: %Xh\nTicks to add: %04Xh\nTokens to add: %04Xh\nSPS flags: %Xh\nFITC version: %u.%u.%u.%u\nCRC32 checksum: %08Xh",
                        (romBypassVectorSize ? "present" : "absent"),
                        ptHeader21->NumEntries,
                        ptHeader21->HeaderVersion,
                        ptHeader21->EntryVersion,
                        ptHeader21->HeaderLength,
                        ptHeader21->Flags,
                        ptHeader21->TicksToAdd,
                        ptHeader21->TokensToAdd,
                        ptHeader21->SPSFlags,
                        ptHeader21->FitcMajor, ptHeader21->FitcMinor, ptHeader21->FitcHotfix, ptHeader21->FitcBuild,
                        ptHeader21->HeaderCrc32);
        // TODO: verify header crc32
    }
    // Default handling for all other versions, may be too generic in some corner cases
    else {
        info = usprintf("ROM bypass vector: %s\nNumber of entries: %u\nHeader version: %02Xh\nEntry version: %02Xh\n"
                        "Header length: %02Xh\nFlash cycle life: %04Xh\nFlash cycle limit: %04Xh\nUMA size: %Xh\nFlags: %Xh\nFITC version: %u.%u.%u.%u\nChecksum: %02Xh",
                        (romBypassVectorSize ? "present" : "absent"),
                        ptHeader->NumEntries,
                        ptHeader->HeaderVersion,
                        ptHeader->EntryVersion,
                        ptHeader->HeaderLength,
                        ptHeader->FlashCycleLife,
                        ptHeader->FlashCycleLimit,
                        ptHeader->UmaSize,
                        ptHeader->Flags,
                        ptHeader->FitcMajor, ptHeader->FitcMinor, ptHeader->FitcHotfix, ptHeader->FitcBuild,
                        ptHeader->HeaderChecksum);
        // TODO: verify header checksum8
    }

    // Add tree item
    index = model->addItem(0, Types::FptStore, 0, name, UString(), info, header, body, UByteArray(), Fixed, parent);

    // Add partition table entries
    std::vector<FPT_PARTITION_INFO> partitions;
    UINT32 offset = (UINT32)header.size();
    UINT32 numEntries = ptHeader->NumEntries;
    const FPT_HEADER_ENTRY* firstPtEntry = (const FPT_HEADER_ENTRY*)(region.constData() + offset);

    if ((UINT32)offset + sizeof(FPT_HEADER_ENTRY) * numEntries >= region.size()) {
        msg(usprintf("%s: corrupted ME region, too many header entries", __FUNCTION__), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    for (UINT32 i = 0; i < numEntries; i++) {
        // Populate entry header
        const FPT_HEADER_ENTRY* ptEntry = firstPtEntry + i;

        // Get info
        name = visibleAsciiOrHex((UINT8*)ptEntry->Name, 4);
        info = usprintf("Partition offset: %Xh\nPartition length: %Xh\nPartition type: %02Xh",
                        ptEntry->Offset,
                        ptEntry->Size,
                        ptEntry->Type);

        // Add tree item
        const UINT8 type = (ptEntry->Offset != 0 && ptEntry->Offset != 0xFFFFFFFF && ptEntry->Size != 0 && ptEntry->EntryValid != 0xFF) ? Subtypes::ValidFptEntry : Subtypes::InvalidFptEntry;
        UModelIndex entryIndex = model->addItem(offset, Types::FptEntry, type, name, UString(), info, UByteArray(), UByteArray((const char*)ptEntry, sizeof(FPT_HEADER_ENTRY)), UByteArray(), Fixed, index);

        // Adjust offset
        offset += sizeof(FPT_HEADER_ENTRY);

        // Add valid partitions
        if (type == Subtypes::ValidFptEntry) { // Skip absent and invalid partitions
            // Add to partitions vector
            FPT_PARTITION_INFO partition = {};
            partition.type = Types::FptPartition;
            partition.ptEntry = *ptEntry;
            partition.index = entryIndex;
            partitions.push_back(partition);
        }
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
            msg(usprintf("%s: ME partition has intersection with ME partition table, skipped", __FUNCTION__),
                partition.index);
            continue;
        }

        // Check that the partition is fully present in the image
        if ((UINT64)partition.ptEntry.Offset + partition.ptEntry.Size > (UINT64)region.size()) {
            if ((UINT32)partition.ptEntry.Offset >= (UINT32)region.size()) {
                msg(usprintf("%s: FPT partition is located outside of the opened image, skipped", __FUNCTION__),
                    partition.index);
                continue;
            }
            msg(usprintf("%s: FPT partition can't fit into the region, truncated", __FUNCTION__), partition.index);
            partition.ptEntry.Size = (UINT32)region.size() - (UINT32)partition.ptEntry.Offset;
        }

        // Check for intersection with the previous partition
        const UINT32 previousPartitionEnd = consistent.empty() ? ptSize
            : consistent.back().ptEntry.Offset + consistent.back().ptEntry.Size;

        // A partition with children that starts in the previous one takes precedence there as its child, cut at
        // its end. Update partitions hold the code partitions they update, and a debug launch module can sit in
        // the unused end of a code partition. Copies of the previous partition add nothing and are skipped
        if (partition.ptEntry.Offset < previousPartitionEnd) {
            const FPT_PARTITION_INFO & previous = consistent.back();
            const size_t container = consistent.size() - 1;
            const UINT32 nestedEnd = (!nested.empty() && nested.back().container == container)
                ? nested.back().ptEntry.Offset + nested.back().ptEntry.Size : previous.ptEntry.Offset;
            if (partition.ptEntry.Offset >= nestedEnd && fptPartitionHasCpd(region, partition.ptEntry)
                && (partition.ptEntry.Offset != previous.ptEntry.Offset
                    || partition.ptEntry.Size != previous.ptEntry.Size)) {
                if (partition.ptEntry.Offset + partition.ptEntry.Size > previousPartitionEnd) {
                    msg(usprintf("%s: FPT partition crosses the end of the one it starts in, truncated",
                                 __FUNCTION__), partition.index);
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
                msg(usprintf("%s: FPT partition is located inside another FPT partition, skipped", __FUNCTION__),
                    partition.index);
                continue;
            }
            else {
                msg(usprintf("%s: FPT partition intersects with previous one, skipped", __FUNCTION__),
                    partition.index);
                continue;
            }
        }
        // Check for padding between the previous partition and this one
        else if (partition.ptEntry.Offset > previousPartitionEnd) {
            FPT_PARTITION_INFO padding = {};
            padding.ptEntry.Offset = previousPartitionEnd;
            padding.ptEntry.Size = partition.ptEntry.Offset - previousPartitionEnd;
            padding.type = Types::Padding;
            consistent.push_back(padding);
        }
        consistent.push_back(partition);
    }
    partitions.swap(consistent);

    // Without any valid partition, the rest of the region after the partition table becomes a single padding
    FPT_PARTITION_INFO padding = {};
    if (partitions.empty()) {
        padding.ptEntry.Offset = ptSize;
        padding.ptEntry.Size = ptSize < (UINT32)region.size() ? (UINT32)region.size() - ptSize : 0;
        padding.type = Types::Padding;
        partitions.push_back(padding);
    }
    // Check for padding after the last partition
    if ((UINT32)partitions.back().ptEntry.Offset + (UINT32)partitions.back().ptEntry.Size < (UINT32)region.size()) {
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
            const UINT32 ownSize = firstNested < nextNested ? nested[firstNested].ptEntry.Offset - start
                : partitions[i].ptEntry.Size;
            UModelIndex partitionIndex = addFptPartition(region, partitions[i].ptEntry, ownSize, start, parent,
                                                          meVersion);
            if (firstNested == nextNested) {
                continue;
            }

            // Without a CPD of its own, the start of the partition before the nested ones becomes a padding
            if (ownSize > 0 && !fptPartitionHasCpd(region, partitions[i].ptEntry)) {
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
        else if (partitions[i].type == Types::Padding) {
            const FPT_HEADER_ENTRY & entry = partitions[i].ptEntry;
            addPadding(model, entry.Offset, region.mid(entry.Offset, entry.Size), parent);
        }
    }

    // Try getting ME version from RBEP partition if it's still not found
    if (meVersion.isEmpty()) {
        for (size_t i = 0; i < partitions.size(); i++) {
            if (partitions[i].type == Types::FptPartition) {
                name = visibleAsciiOrHex((UINT8*) partitions[i].ptEntry.Name, 4);
                // Populate ME version from RBEP partition
                if (name == UString("RBEP")) {
                    UByteArray partition = region.mid(partitions[i].ptEntry.Offset, partitions[i].ptEntry.Size);
                    meVersion = ffsParser->getMeVersionFromPartition(partition);
                }
            }
        }
    }

    return U_SUCCESS;
}

USTATUS MeParser::parseIfwi16Region(const UByteArray & region, const UModelIndex & parent, UModelIndex & index, UString & meVersion)
{
    // Check region size again
    if ((UINT32)region.size() < sizeof(IFWI_16_LAYOUT_HEADER)) {
        msg(usprintf("%s: ME region too small to fit IFWI 1.6 layout header", __FUNCTION__), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    const IFWI_16_LAYOUT_HEADER* ifwiHeader = (const IFWI_16_LAYOUT_HEADER*)region.constData();

    // Add header
    UINT32 ptSize = sizeof(IFWI_16_LAYOUT_HEADER);
    UByteArray header = region.left(ptSize);

    UString name = UString("IFWI 1.6 header");
    UString info = usprintf("Data  partition offset: %Xh\nData  partition size:   %Xh\n"
                            "Boot1 partition offset: %Xh\nBoot1 partition size:   %Xh\n"
                            "Boot2 partition offset: %Xh\nBoot2 partition size:   %Xh\n"
                            "Boot3 partition offset: %Xh\nBoot3 partition size:   %Xh\n"
                            "Boot4 partition offset: %Xh\nBoot4 partition size:   %Xh\n"
                            "Boot5 partition offset: %Xh\nBoot5 partition size:   %Xh\n"
                            "Checksum: %" PRIX64 "h",
                            ifwiHeader->DataPartition.Offset, ifwiHeader->DataPartition.Size,
                            ifwiHeader->BootPartition[0].Offset, ifwiHeader->BootPartition[0].Size,
                            ifwiHeader->BootPartition[1].Offset, ifwiHeader->BootPartition[1].Size,
                            ifwiHeader->BootPartition[2].Offset, ifwiHeader->BootPartition[2].Size,
                            ifwiHeader->BootPartition[3].Offset, ifwiHeader->BootPartition[3].Size,
                            ifwiHeader->BootPartition[4].Offset, ifwiHeader->BootPartition[4].Size,
                            ifwiHeader->Checksum);
    // Add tree item
    index = model->addItem(0, Types::IfwiHeader, 0, name, UString(), info, UByteArray(), header, UByteArray(), Fixed, parent);

    std::vector<IFWI_PARTITION_INFO> partitions;
    // Add data partition
    {
        IFWI_PARTITION_INFO partition = {};
        partition.type = Types::IfwiPartition;
        partition.subtype = Subtypes::DataIfwiPartition;
        partition.ptEntry = ifwiHeader->DataPartition;
        partitions.push_back(partition);
    }
    // Add boot partitions
    for (UINT8 i = 0 ; i < 5; i++) {
        if (ifwiHeader->BootPartition[i].Offset != 0 && ifwiHeader->BootPartition[i].Offset != 0xFFFFFFFF) {
            IFWI_PARTITION_INFO partition = {};
            partition.type = Types::IfwiPartition;
            partition.subtype = Subtypes::BootIfwiPartition;
            partition.ptEntry = ifwiHeader->BootPartition[i];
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
            msg(usprintf("%s: IFWI partition has intersection with IFWI layout header, skipped", __FUNCTION__),
                index);
            continue;
        }

        // Check that the partition is fully present in the image
        if ((UINT64)partition.ptEntry.Offset + partition.ptEntry.Size > (UINT64)region.size()) {
            if ((UINT32)partition.ptEntry.Offset >= (UINT32)region.size()) {
                msg(usprintf("%s: IFWI partition is located outside of the opened image, skipped", __FUNCTION__),
                    index);
                continue;
            }
            msg(usprintf("%s: IFWI partition can't fit into the region, truncated", __FUNCTION__), index);
            partition.ptEntry.Size = (UINT32)region.size() - (UINT32)partition.ptEntry.Offset;
        }

        // Check for intersection with the previous partition
        const UINT32 previousPartitionEnd = consistent.empty() ? ptSize
            : consistent.back().ptEntry.Offset + consistent.back().ptEntry.Size;
        if (partition.ptEntry.Offset < previousPartitionEnd) {
            // Check if the partition is located inside the previous one
            if (partition.ptEntry.Offset + partition.ptEntry.Size <= previousPartitionEnd) {
                msg(usprintf("%s: IFWI partition is located inside another IFWI partition, skipped", __FUNCTION__),
                    index);
                continue;
            }
            else {
                msg(usprintf("%s: IFWI partition intersects with previous one, skipped", __FUNCTION__), index);
                continue;
            }
        }
        // Check for padding between the previous partition and this one
        else if (partition.ptEntry.Offset > previousPartitionEnd) {
            IFWI_PARTITION_INFO padding = {};
            padding.ptEntry.Offset = previousPartitionEnd;
            padding.ptEntry.Size = partition.ptEntry.Offset - previousPartitionEnd;
            padding.type = Types::Padding;
            consistent.push_back(padding);
        }
        consistent.push_back(partition);
    }
    partitions.swap(consistent);

    // Without any valid partition, the rest of the region after the partition table becomes a single padding
    IFWI_PARTITION_INFO padding = {};
    if (partitions.empty()) {
        padding.ptEntry.Offset = ptSize;
        padding.ptEntry.Size = ptSize < (UINT32)region.size() ? (UINT32)region.size() - ptSize : 0;
        padding.type = Types::Padding;
        partitions.push_back(padding);
    }
    // Check for padding after the last partition
    if ((UINT32)partitions.back().ptEntry.Offset + (UINT32)partitions.back().ptEntry.Size < (UINT32)region.size()) {
        padding.ptEntry.Offset = partitions.back().ptEntry.Offset + partitions.back().ptEntry.Size;
        padding.ptEntry.Size = (UINT32)region.size() - padding.ptEntry.Offset;
        padding.type = Types::Padding;
        partitions.push_back(padding);
    }

    // Partition map is consistent
    for (size_t i = 0; i < partitions.size(); i++) {
        // Sanity check
        if (partitions[i].ptEntry.Offset >= region.size())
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
            partitionIndex = model->addItem(partitions[i].ptEntry.Offset, partitions[i].type, partitions[i].subtype, name, UString(), UString(), UByteArray(), partition, UByteArray(), Fixed, parent);

            // Parse partition further
            if (partitions[i].subtype == Subtypes::DataIfwiPartition) {
                UModelIndex dataPartitionFptRegionIndex;
                parseFptRegion(partition, partitionIndex, dataPartitionFptRegionIndex, meVersion);
            }
            else if (partitions[i].subtype == Subtypes::BootIfwiPartition) {
                // Parse code partition contents
                UModelIndex bootPartitionBpdtRegionIndex;
                ffsParser->parseBpdtRegion(partition, 0, 0, partitionIndex, bootPartitionBpdtRegionIndex, meVersion);
            }
        }
        else if (partitions[i].type == Types::Padding) {
            // Add tree item
            addPadding(model, partitions[i].ptEntry.Offset, partition, parent);
        }
    }

    return U_SUCCESS;
}

USTATUS MeParser::parseIfwi17Region(const UByteArray & region, const UModelIndex & parent, UModelIndex & index, UString & meVersion)
{
    // Check region size again
    if ((UINT32)region.size() < sizeof(IFWI_17_LAYOUT_HEADER)) {
        msg(usprintf("%s: ME region too small to fit IFWI 1.7 layout header", __FUNCTION__), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    const IFWI_17_LAYOUT_HEADER* ifwiHeader = (const IFWI_17_LAYOUT_HEADER*)region.constData();

    // HeaderSize counts from the end of the ROM bypass vector. Newer images set it to 48h for one more entry,
    // the error log, which the data partition also holds as its ELOG partition. A size reaching into the data
    // partition is not taken, so a broken field can't push every partition out
    UINT32 ptSize = sizeof(IFWI_17_LAYOUT_HEADER);
    const UINT32 declaredSize = (UINT32)sizeof(ifwiHeader->RomBypassVector) + ifwiHeader->HeaderSize;
    if (declaredSize > ptSize && declaredSize <= ifwiHeader->DataPartition.Offset
        && declaredSize <= (UINT32)region.size()) {
        ptSize = declaredSize;
    }

    // Add header
    UByteArray header = region.left(ptSize);

    UString name = UString("IFWI 1.7 header");
    UString info = usprintf("Header size: %Xh\n", ifwiHeader->HeaderSize) + usprintf("Flags: %02Xh\n"
                            "Reserved: %02Xh\n"
                            "Checksum: %Xh\n"
                            "Data  partition offset: %Xh\nData  partition size:   %Xh\n"
                            "Boot1 partition offset: %Xh\nBoot1 partition size:   %Xh\n"
                            "Boot2 partition offset: %Xh\nBoot2 partition size:   %Xh\n"
                            "Boot3 partition offset: %Xh\nBoot3 partition size:   %Xh\n"
                            "Boot4 partition offset: %Xh\nBoot4 partition size:   %Xh\n"
                            "Boot5 partition offset: %Xh\nBoot5 partition size:   %Xh\n"
                            "Temp page offset:       %Xh\nTemp page size:         %Xh\n",
                            ifwiHeader->Flags,
                            ifwiHeader->Reserved,
                            ifwiHeader->Checksum,
                            ifwiHeader->DataPartition.Offset, ifwiHeader->DataPartition.Size,
                            ifwiHeader->BootPartition[0].Offset, ifwiHeader->BootPartition[0].Size,
                            ifwiHeader->BootPartition[1].Offset, ifwiHeader->BootPartition[1].Size,
                            ifwiHeader->BootPartition[2].Offset, ifwiHeader->BootPartition[2].Size,
                            ifwiHeader->BootPartition[3].Offset, ifwiHeader->BootPartition[3].Size,
                            ifwiHeader->BootPartition[4].Offset, ifwiHeader->BootPartition[4].Size,
                            ifwiHeader->TempPage.Offset, ifwiHeader->TempPage.Size);
    if (ptSize >= sizeof(IFWI_17_LAYOUT_HEADER) + sizeof(IFWI_HEADER_ENTRY)) {
        const IFWI_HEADER_ENTRY* errorLog = (const IFWI_HEADER_ENTRY*)(region.constData()
                                                                       + sizeof(IFWI_17_LAYOUT_HEADER));
        info += usprintf("Error log offset:       %Xh\nError log size:         %Xh\n",
                         errorLog->Offset, errorLog->Size);
    }
    // Add tree item
    index = model->addItem(0, Types::IfwiHeader, 0, name, UString(), info, UByteArray(), header, UByteArray(), Fixed, parent);

    std::vector<IFWI_PARTITION_INFO> partitions;
    // Add data partition
    {
        IFWI_PARTITION_INFO partition = {};
        partition.type = Types::IfwiPartition;
        partition.subtype = Subtypes::DataIfwiPartition;
        partition.ptEntry = ifwiHeader->DataPartition;
        partitions.push_back(partition);
    }
    // Add boot partitions
    for (UINT8 i = 0 ; i < 5; i++) {
        if (ifwiHeader->BootPartition[i].Offset != 0 && ifwiHeader->BootPartition[i].Offset != 0xFFFFFFFF) {
            IFWI_PARTITION_INFO partition = {};
            partition.type = Types::IfwiPartition;
            partition.subtype = Subtypes::BootIfwiPartition;
            partition.ptEntry = ifwiHeader->BootPartition[i];
            partitions.push_back(partition);
        }
    }
    // Add temp page
    if (ifwiHeader->TempPage.Offset != 0 && ifwiHeader->TempPage.Offset != 0xFFFFFFFF) {
        IFWI_PARTITION_INFO partition = {};
        partition.type = Types::IfwiPartition;
        partition.subtype = Subtypes::DataPadding;
        partition.ptEntry = ifwiHeader->TempPage;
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
            msg(usprintf("%s: IFWI partition has intersection with IFWI layout header, skipped", __FUNCTION__),
                index);
            continue;
        }

        // Check that the partition is fully present in the image
        if ((UINT64)partition.ptEntry.Offset + partition.ptEntry.Size > (UINT64)region.size()) {
            if ((UINT32)partition.ptEntry.Offset >= (UINT32)region.size()) {
                msg(usprintf("%s: IFWI partition is located outside of the opened image, skipped", __FUNCTION__),
                    index);
                continue;
            }
            msg(usprintf("%s: IFWI partition can't fit into the region, truncated", __FUNCTION__), index);
            partition.ptEntry.Size = (UINT32)region.size() - (UINT32)partition.ptEntry.Offset;
        }

        // Check for intersection with the previous partition
        const UINT32 previousPartitionEnd = consistent.empty() ? ptSize
            : consistent.back().ptEntry.Offset + consistent.back().ptEntry.Size;
        if (partition.ptEntry.Offset < previousPartitionEnd) {
            // Check if the partition is located inside the previous one
            if (partition.ptEntry.Offset + partition.ptEntry.Size <= previousPartitionEnd) {
                msg(usprintf("%s: IFWI partition is located inside another IFWI partition, skipped", __FUNCTION__),
                    index);
                continue;
            }
            else {
                msg(usprintf("%s: IFWI partition intersects with previous one, skipped", __FUNCTION__), index);
                continue;
            }
        }
        // Check for padding between the previous partition and this one
        else if (partition.ptEntry.Offset > previousPartitionEnd) {
            IFWI_PARTITION_INFO padding = {};
            padding.ptEntry.Offset = previousPartitionEnd;
            padding.ptEntry.Size = partition.ptEntry.Offset - previousPartitionEnd;
            padding.type = Types::Padding;
            consistent.push_back(padding);
        }
        consistent.push_back(partition);
    }
    partitions.swap(consistent);

    // Without any valid partition, the rest of the region after the partition table becomes a single padding
    IFWI_PARTITION_INFO padding = {};
    if (partitions.empty()) {
        padding.ptEntry.Offset = ptSize;
        padding.ptEntry.Size = ptSize < (UINT32)region.size() ? (UINT32)region.size() - ptSize : 0;
        padding.type = Types::Padding;
        partitions.push_back(padding);
    }
    // Check for padding after the last partition
    if ((UINT32)partitions.back().ptEntry.Offset + (UINT32)partitions.back().ptEntry.Size < (UINT32)region.size()) {
        padding.ptEntry.Offset = partitions.back().ptEntry.Offset + partitions.back().ptEntry.Size;
        padding.ptEntry.Size = (UINT32)region.size() - padding.ptEntry.Offset;
        padding.type = Types::Padding;
        partitions.push_back(padding);
    }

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

            // Add tree item
            partitionIndex = model->addItem(partitions[i].ptEntry.Offset, partitions[i].type, partitions[i].subtype, name, UString(), UString(), UByteArray(), partition, UByteArray(), Fixed, parent);

            // Parse partition further
            if (partitions[i].subtype == Subtypes::DataIfwiPartition) {
                UModelIndex dataPartitionFptRegionIndex;
                parseFptRegion(partition, partitionIndex, dataPartitionFptRegionIndex, meVersion);
            }
            else if (partitions[i].subtype == Subtypes::BootIfwiPartition) {
                // Parse code partition contents
                UModelIndex bootPartitionRegionIndex;
                if ((UINT32)partition.size() >= sizeof(UINT32)
                    && readUnaligned((const UINT32*)partition.constData()) == FPT_HEADER_SIGNATURE) {
                    // Parse as FptRegion
                    parseFptRegion(partition, partitionIndex, bootPartitionRegionIndex, meVersion);
                }
                else {
                    // Parse as BpdtRegion
                    ffsParser->parseBpdtRegion(partition, 0, 0, partitionIndex, bootPartitionRegionIndex, meVersion);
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

#endif // U_ENABLE_ME_PARSING_SUPPORT

