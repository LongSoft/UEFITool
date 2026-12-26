/* qualcomm_image.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The ELF files that Qualcomm's boot loaders are kept in.
 */

#include "qualcomm_image.h"

#include <algorithm>

#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

namespace {

// Segments whose data overlaps, and their data as a whole
struct SegmentGroup {
    UINT32 offset;
    UINT32 end;
    std::vector<ElfSegment> members;
};

}

bool ElfFile::hasHashes() const
{
    for (size_t i = 0; i < segments.size(); i++) {
        if (segments[i].kind() == QualcommSegments::Hashes && segments[i].size != 0)
            return true;
    }
    return false;
}

static bool isOwnHeaders(const ElfFile & file, const ElfSegment & segment)
{
    return segment.offset == 0 && segment.size == file.headersSize;
}

template <typename SEGMENT>
static bool readSegment(const ByteReader & reader, const UINT64 fileOffset, const UINT64 entryOffset,
                        ElfSegment & segment)
{
    SEGMENT entry;
    if (!reader.read(entryOffset, entry))
        return false;
    segment.flags = entry.Flags;
    segment.offset = 0;
    segment.size = 0;
    segment.address = entry.PhysicalAddress;
    segment.memorySize = entry.MemorySize;
    if (entry.FileSize == 0)
        return true;
    if (entry.Offset > UINT32_MAX || !reader.fits(fileOffset + entry.Offset, entry.FileSize))
        return false;
    segment.offset = (UINT32)entry.Offset;
    segment.size = (UINT32)entry.FileSize;
    return true;
}

template <typename HEADER, typename SEGMENT>
static bool readElf(const ByteReader & reader, const UINT32 offset, ElfFile & file)
{
    HEADER header;
    if (!reader.read(offset, header)
        || header.SegmentSize != sizeof(SEGMENT)
        || header.SegmentCount == 0
        || header.SegmentCount > MAX_ELF_SEGMENTS)
        return false;
    const UINT64 listSize = header.SegmentCount * sizeof(SEGMENT);
    if (header.SegmentsOffset < sizeof(header)
        || header.SegmentsOffset > UINT32_MAX
        || !reader.fits((UINT64)offset + header.SegmentsOffset, listSize))
        return false;
    file.machine = header.Machine;
    file.entryPoint = header.EntryPoint;
    file.headersSize = (UINT32)(header.SegmentsOffset + listSize);
    file.size = file.headersSize;
    file.segments.clear();
    UINT64 dataSize = 0;
    for (UINT32 i = 0; i < header.SegmentCount; i++) {
        ElfSegment segment = { };
        segment.number = i;
        const UINT64 entryOffset = (UINT64)offset + header.SegmentsOffset + i * sizeof(SEGMENT);
        if (!readSegment<SEGMENT>(reader, offset, entryOffset, segment))
            return false;
        // An ordinary program is loaded with its headers. Qualcomm's files have a segment for them alone
        const bool startsInHeaders = segment.size != 0 && segment.offset < file.headersSize;
        if (startsInHeaders && !isOwnHeaders(file, segment))
            return false;
        file.size = std::max(file.size, segment.offset + segment.size);
        dataSize += segment.size;
        file.segments.push_back(segment);
    }
    return dataSize <= (UINT64)file.size * MAX_ELF_DATA_RATIO;
}

bool readElfFile(const ByteReader & reader, const UINT32 offset, ElfFile & file)
{
    ELF_IDENTIFIER identifier;
    if (!reader.read(offset, identifier)
        || identifier.Signature != ELF_SIGNATURE
        || identifier.Encoding != ELF_LITTLE_ENDIAN
        || identifier.Version != ELF_VERSION)
        return false;
    file.is64 = identifier.Class == ELF_CLASS_64;
    if (file.is64)
        return readElf<ELF64_HEADER, ELF64_SEGMENT>(reader, offset, file);
    return identifier.Class == ELF_CLASS_32 && readElf<ELF32_HEADER, ELF32_SEGMENT>(reader, offset, file);
}

UINT32 qualcommImageSize(RawAreaSearch & search, const UINT32 offset)
{
    ElfFile file;
    if (!readElfFile(search.reader, offset, file))
        return 0;
    // A boot loader can be several files, and the first one of them can lack the hashes
    ElfFile next;
    if (file.hasHashes() || (readElfFile(search.reader, offset + file.size, next) && next.hasHashes()))
        return file.size;
    return 0;
}

static bool liesInFront(const ElfSegment & first, const ElfSegment & second)
{
    if (first.offset != second.offset)
        return first.offset < second.offset;
    return first.number < second.number;
}

static bool hasSmallerNumber(const ElfSegment & first, const ElfSegment & second)
{
    return first.number < second.number;
}

// The segments with data in the order of the file, but for the one of its headers
static std::vector<SegmentGroup> groupsOf(const ElfFile & file)
{
    std::vector<ElfSegment> segments;
    for (size_t i = 0; i < file.segments.size(); i++) {
        if (file.segments[i].size != 0 && !isOwnHeaders(file, file.segments[i]))
            segments.push_back(file.segments[i]);
    }
    std::sort(segments.begin(), segments.end(), liesInFront);
    std::vector<SegmentGroup> groups;
    for (size_t i = 0; i < segments.size(); i++) {
        const UINT32 end = segments[i].offset + segments[i].size;
        if (groups.empty() || segments[i].offset >= groups.back().end) {
            const SegmentGroup group = { segments[i].offset, end, std::vector<ElfSegment>() };
            groups.push_back(group);
        }
        groups.back().end = std::max(groups.back().end, end);
        groups.back().members.push_back(segments[i]);
    }
    for (size_t i = 0; i < groups.size(); i++)
        std::sort(groups[i].members.begin(), groups[i].members.end(), hasSmallerNumber);
    return groups;
}

// Segment 3, or Segments 4, 5 and 6
static UString nameOf(const SegmentGroup & group)
{
    static const size_t maxListed = 4;
    const std::vector<ElfSegment> & members = group.members;
    if (members.size() == 1)
        return usprintf("Segment %u", members[0].number);
    UString name = usprintf("Segments %u", members[0].number);
    const size_t listed = std::min(members.size(), maxListed) - 1;
    for (size_t i = 1; i < listed; i++)
        name += usprintf(", %u", members[i].number);
    if (members.size() > maxListed)
        return name + usprintf(" and %u more", (UINT32)(members.size() - listed));
    return name + usprintf(" and %u", members.back().number);
}

// Where the data of a group is loaded to. Returns false when its segments don't agree on that
static bool addressOf(const SegmentGroup & group, UINT64 & address)
{
    for (size_t i = 0; i < group.members.size(); i++) {
        const ElfSegment & segment = group.members[i];
        const UINT64 start = segment.address - (segment.offset - group.offset);
        if (i != 0 && start != address)
            return false;
        address = start;
    }
    return true;
}

static UString infoOf(const SegmentGroup & group)
{
    ItemInfo info;
    if (group.members.size() == 1) {
        const ElfSegment & segment = group.members[0];
        info.hex("Flags", segment.flags, 8);
        info.hex("Load address", segment.address);
        if (segment.memorySize != segment.size)
            info.hex("Size in memory", segment.memorySize);
        return info.toString();
    }
    for (size_t i = 0; i < group.members.size(); i++) {
        const ElfSegment & segment = group.members[i];
        const UString label = usprintf("Segment %u", segment.number);
        info.text(label.toLocal8Bit(), usprintf("%Xh bytes at %" PRIX64 "h", segment.size, segment.address));
    }
    return info.toString();
}

static UString machineName(const UINT16 machine)
{
    switch (machine) {
        case ELF_MACHINE_ARM:     return UString("Arm");
        case ELF_MACHINE_HEXAGON: return UString("Hexagon");
        case ELF_MACHINE_AARCH64: return UString("AArch64");
        case ELF_MACHINE_RISCV:   return UString("RISC-V");
        default:                  return UString("unknown");
    }
}

static UString infoOf(const ElfFile & file)
{
    ItemInfo info;
    const char* const className = file.is64 ? "64-bit" : "32-bit";
    info.text("Class", UString(className));
    info.named("Machine", file.machine, machineName(file.machine));
    info.hex("Entry point", file.entryPoint);
    info.number("Segments", file.segments.size());
    // Those without data have no item of their own
    for (size_t i = 0; i < file.segments.size(); i++) {
        const ElfSegment & segment = file.segments[i];
        if (segment.size != 0)
            continue;
        UString text("no data");
        if (segment.memorySize != 0)
            text += usprintf(", %" PRIX64 "h bytes at %" PRIX64 "h", segment.memorySize, segment.address);
        info.text(usprintf("Segment %u", segment.number).toLocal8Bit(), text);
    }
    return info.toString();
}

static void parseSegments(ParserContext & context, const UByteArray & data, const SegmentGroup & group,
                          const UModelIndex & image)
{
    TreeModel* model = context.model;
    const bool isHashSegment = group.members.size() == 1 && group.members[0].kind() == QualcommSegments::Hashes;
    const UINT8 type = isHashSegment ? Types::QualcommHashSegment : Types::ElfSegment;
    const UByteArray body = data.mid((int)group.offset, (int)(group.end - group.offset));
    const UModelIndex index = model->addItem(group.offset, type, 0, nameOf(group), UString(), infoOf(group),
                                             UByteArray(), body, UByteArray(), image);
    if (isHashSegment)
        return;
    UINT64 address = 0;
    if (addressOf(group, address)) {
        ADDRESS_MAPPING_RECORD mappingRecord = { };
        mappingRecord.addressDiff = address;
        model->addRecord(index, mappingRecord);
    }
    (void)parseRawArea(context, index);
}

USTATUS parseQualcommImage(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent)
{
    ElfFile file;
    const ByteReader reader(data);
    if (!readElfFile(reader, 0, file))
        return U_INVALID_PARAMETER;
    TreeModel* model = context.model;
    const char* const name = file.hasHashes() ? "Qualcomm image" : "ELF file";
    const UModelIndex index = model->addItem(localOffset, Types::QualcommImage, 0, UString(name), UString(),
                                             infoOf(file), UByteArray(), data, UByteArray(), parent);
    model->addItem(0, Types::ElfHeaders, 0, UString("ELF headers"), UString(), UString(), UByteArray(),
                   data.left((int)file.headersSize), UByteArray(), index);
    const std::vector<SegmentGroup> groups = groupsOf(file);
    for (size_t i = 0; i < groups.size(); i++)
        parseSegments(context, data, groups[i], index);
    parseGaps(context, index);
    return U_SUCCESS;
}
