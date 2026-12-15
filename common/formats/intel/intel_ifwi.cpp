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
#include "../../messagenumbers.h"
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
    const UINT32 headerEnd = ME_ROM_BYPASS_VECTOR_SIZE + sizeof(FPT_HEADER);
    return vector == UByteArray(ME_ROM_BYPASS_VECTOR_SIZE, '\xFF')
        || vector == UByteArray(ME_ROM_BYPASS_VECTOR_SIZE, '\x00')
        || (header.HeaderLength >= sizeof(FPT_HEADER)
            && header.HeaderLength <= headerEnd
            && calculateChecksum8(
                   reinterpret_cast<const UINT8*>(data.constData()) + headerEnd - header.HeaderLength,
                   header.HeaderLength)
                == 0);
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
// whose data partition is empty and whose boot partitions start with a BPDT
bool isOsseRegion(const UByteArray & region)
{
    const ByteReader reader(region);
    IFWI_17_LAYOUT_HEADER header;
    UINT32 signature = 0;
    return reader.read(0, header)
        && reader.read(header.BootPartition[0].Offset, signature)
        && (signature == BPDT_GREEN_SIGNATURE || signature == BPDT_YELLOW_SIGNATURE);
}

static USTATUS parseIfwi16Region(ParserContext & context, const UByteArray & region, const UModelIndex & parent,
                                 UModelIndex & index, UString & meVersion);
static USTATUS parseIfwi17Region(ParserContext & context, const UByteArray & region, const UModelIndex & parent,
                                 UModelIndex & index, UString & meVersion);

struct IFWI_PARTITION_INFO {
    IFWI_HEADER_ENTRY ptEntry;
    UINT8 type;
    UINT8 subtype;
    friend bool operator<(const IFWI_PARTITION_INFO & lhs, const IFWI_PARTITION_INFO & rhs)
    {
        return lhs.ptEntry.Offset < rhs.ptEntry.Offset;
    }
};

USTATUS parseMeRegionBody(ParserContext & context, const UModelIndex & index)
{
    if (!context.nvramMeFitParsing)
        return U_SUCCESS;

    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    UString meVersion;
    USTATUS status = U_INVALID_ME_PARTITION_TABLE;
    bool parsing_done = false;

    // Obtain ME region
    UByteArray meRegion = context.model->body(index);
    const ByteReader reader(meRegion);

    // Check ME signature to determine its version
    // Try ME v11 and older layout, with the partition table at the start or after the ROM bypass vector
    {
        UINT32 signature = 0;
        UINT32 bypassedSignature = 0;
        if (!reader.read(0, signature) || !reader.read(ME_ROM_BYPASS_VECTOR_SIZE, bypassedSignature)) {
            context.msgError(MeMessages::TooSmallForBypassVector,
                             UString("ME region too small to fit ROM bypass vector"), index);
            status = U_INVALID_ME_PARTITION_TABLE;
            parsing_done = true;
        }
        else if (signature == FPT_HEADER_SIGNATURE || bypassedSignature == FPT_HEADER_SIGNATURE) {
            UModelIndex ptIndex;
            status = parseFptRegion(context, meRegion, index, ptIndex, meVersion);
            parsing_done = true;
        }
    }

    // Try IFWI 1.6, whose data partition always starts with an FPT. Any region has bytes where the layout keeps
    // the data partition's offset, so one that points outside the region only means the region isn't IFWI 1.6
    if (!parsing_done) {
        IFWI_16_LAYOUT_HEADER ifwi16Header;
        UINT32 signature = 0;
        if (!reader.read(0, ifwi16Header)) {
            context.msgError(MeMessages::TooSmallForIfwi16,
                             UString("ME region too small to fit IFWI 1.6 layout header"), index);
            status = U_INVALID_ME_PARTITION_TABLE;
            parsing_done = true;
        }
        else if (reader.read(ifwi16Header.DataPartition.Offset, signature) && signature == FPT_HEADER_SIGNATURE) {
            UModelIndex ptIndex;
            status = parseIfwi16Region(context, meRegion, index, ptIndex, meVersion);
            parsing_done = true;
        }
    }

    // Try IFWI 1.7, the same way
    if (!parsing_done) {
        IFWI_17_LAYOUT_HEADER ifwi17Header;
        UINT32 signature = 0;
        if (!reader.read(0, ifwi17Header)) {
            context.msgError(MeMessages::TooSmallForIfwi17,
                             UString("ME region too small to fit IFWI 1.7 layout header"), index);
            status = U_INVALID_ME_PARTITION_TABLE;
            parsing_done = true;
        }
        else if (reader.read(ifwi17Header.DataPartition.Offset, signature) && signature == FPT_HEADER_SIGNATURE) {
            UModelIndex ptIndex;
            status = parseIfwi17Region(context, meRegion, index, ptIndex, meVersion);
            parsing_done = true;
        }
    }

    // Something else entirely
    if (!parsing_done) {
        context.msgWarning(MeMessages::FormatUnknown, UString("Unknown ME region format"), index);
    }

    // Add version info
    if (meVersion.isEmpty()) {
        context.model->addInfo(index, UString("Version: unknown\n"));
    }
    else {
        context.model->addInfo(index, UString("Version: ") + meVersion + UString("\n"));
    }

    return status;
}

// The OSSE region is an IFWI 1.7 layout, with BPDTs in its boot partitions. The engine has no FTPR partition to
// give a version
USTATUS parseOsseRegionBody(ParserContext & context, const UModelIndex & index)
{
    if (!context.nvramMeFitParsing)
        return U_SUCCESS;

    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    UModelIndex ptIndex;
    UString version;
    return parseIfwi17Region(context, context.model->body(index), index, ptIndex, version);
}

static USTATUS parseIfwi16Region(ParserContext & context, const UByteArray & region, const UModelIndex & parent,
                                 UModelIndex & index, UString & meVersion)
{
    IFWI_16_LAYOUT_HEADER ifwiHeader;
    if (!ByteReader(region).read(0, ifwiHeader)) {
        context.msgError(IfwiMessages::V16TooSmall, UString("ME region too small to fit IFWI 1.6 layout header"),
                         parent);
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
    index = context.model->addItem(0, Types::IfwiHeader, 0, name, UString(), info, UByteArray(), header,
                                   UByteArray(), Fixed, parent);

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
            context.msgError(IfwiMessages::V16PartitionOverlapsHeader,
                             UString("IFWI partition has intersection with IFWI layout header, skipped"), index);
            continue;
        }

        // Check that the partition is fully present in the image
        if ((UINT64)partition.ptEntry.Offset + partition.ptEntry.Size > (UINT64)region.size()) {
            if ((UINT32)partition.ptEntry.Offset >= (UINT32)region.size()) {
                context.msgError(IfwiMessages::V16PartitionOutsideImage,
                                 UString("IFWI partition is located outside of the opened image, skipped"), index);
                continue;
            }
            context.msgError(IfwiMessages::V16PartitionTooBig,
                             UString("IFWI partition can't fit into the region, truncated"), index);
            partition.ptEntry.Size = (UINT32)region.size() - (UINT32)partition.ptEntry.Offset;
        }

        // Check for intersection with the previous partition
        const UINT32 previousPartitionEnd =
            consistent.empty() ? ptSize : consistent.back().ptEntry.Offset + consistent.back().ptEntry.Size;
        if (partition.ptEntry.Offset < previousPartitionEnd) {
            // Check if the partition is located inside the previous one
            if (partition.ptEntry.Offset + partition.ptEntry.Size <= previousPartitionEnd) {
                context.msgWarning(IfwiMessages::V16PartitionInsideAnother,
                                   UString("IFWI partition is located inside another IFWI partition, skipped"),
                                   index);
                continue;
            }
            else {
                context.msgError(IfwiMessages::V16PartitionsOverlap,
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
            partitionIndex = context.model->addItem(partitions[i].ptEntry.Offset, partitions[i].type,
                                                    partitions[i].subtype, name, UString(), UString(),
                                                    UByteArray(), partition, UByteArray(), Fixed, parent);

            // Parse partition further
            if (partitions[i].subtype == Subtypes::DataIfwiPartition) {
                UModelIndex dataPartitionFptRegionIndex;
                parseFptRegion(context, partition, partitionIndex, dataPartitionFptRegionIndex, meVersion);
            }
            else if (partitions[i].subtype == Subtypes::BootIfwiPartition) {
                // Parse code partition contents
                UModelIndex bootPartitionBpdtRegionIndex;
                parseBpdtRegion(context, partition, 0, 0, partitionIndex, bootPartitionBpdtRegionIndex, meVersion);
            }
        }
        else if (partitions[i].type == Types::Padding) {
            // Add tree item
            addPadding(context.model, partitions[i].ptEntry.Offset, partition, parent);
        }
    }

    return U_SUCCESS;
}

static USTATUS parseIfwi17Region(ParserContext & context, const UByteArray & region, const UModelIndex & parent,
                                 UModelIndex & index, UString & meVersion)
{
    const ByteReader reader(region);
    IFWI_17_LAYOUT_HEADER ifwiHeader;
    if (!reader.read(0, ifwiHeader)) {
        context.msgError(IfwiMessages::V17TooSmall, UString("ME region too small to fit IFWI 1.7 layout header"),
                         parent);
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
    index = context.model->addItem(0, Types::IfwiHeader, 0, name, UString(), info, UByteArray(), header,
                                   UByteArray(), Fixed, parent);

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
            context.msgError(IfwiMessages::V17PartitionOverlapsHeader,
                             UString("IFWI partition has intersection with IFWI layout header, skipped"), index);
            continue;
        }

        // Check that the partition is fully present in the image
        if ((UINT64)partition.ptEntry.Offset + partition.ptEntry.Size > (UINT64)region.size()) {
            if ((UINT32)partition.ptEntry.Offset >= (UINT32)region.size()) {
                context.msgError(IfwiMessages::V17PartitionOutsideImage,
                                 UString("IFWI partition is located outside of the opened image, skipped"), index);
                continue;
            }
            context.msgError(IfwiMessages::V17PartitionTooBig,
                             UString("IFWI partition can't fit into the region, truncated"), index);
            partition.ptEntry.Size = (UINT32)region.size() - (UINT32)partition.ptEntry.Offset;
        }

        // Check for intersection with the previous partition
        const UINT32 previousPartitionEnd =
            consistent.empty() ? ptSize : consistent.back().ptEntry.Offset + consistent.back().ptEntry.Size;
        if (partition.ptEntry.Offset < previousPartitionEnd) {
            // Check if the partition is located inside the previous one
            if (partition.ptEntry.Offset + partition.ptEntry.Size <= previousPartitionEnd) {
                context.msgWarning(IfwiMessages::V17PartitionInsideAnother,
                                   UString("IFWI partition is located inside another IFWI partition, skipped"),
                                   index);
                continue;
            }
            else {
                context.msgError(IfwiMessages::V17PartitionsOverlap,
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
            partitionIndex = context.model->addItem(partitions[i].ptEntry.Offset, partitions[i].type,
                                                    partitions[i].subtype, name, UString(), partitionInfo,
                                                    UByteArray(), partition, UByteArray(), Fixed, parent);

            // Parse partition further
            if (partitions[i].subtype == Subtypes::DataIfwiPartition) {
                if (emptyByte > UINT8_MAX) {
                    UModelIndex dataPartitionFptRegionIndex;
                    parseFptRegion(context, partition, partitionIndex, dataPartitionFptRegionIndex, meVersion, 0,
                                   NULL, redundant);
                }
            }
            else if (partitions[i].subtype == Subtypes::BootIfwiPartition) {
                // Parse code partition contents
                UModelIndex bootPartitionRegionIndex;
                UINT32 signature = 0;
                if (ByteReader(partition).read(0, signature) && signature == FPT_HEADER_SIGNATURE) {
                    // Parse as FptRegion
                    parseFptRegion(context, partition, partitionIndex, bootPartitionRegionIndex, meVersion, 0,
                                   NULL, redundant);
                }
                else {
                    // Parse as BpdtRegion
                    parseBpdtRegion(context, partition, 0, 0, partitionIndex, bootPartitionRegionIndex, meVersion);
                }
            }
        }
        else if (partitions[i].type == Types::Padding) {
            // Add tree item
            addPadding(context.model, partitions[i].ptEntry.Offset, partition, parent);
        }
    }

    return U_SUCCESS;
}
