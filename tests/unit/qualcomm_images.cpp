/* qualcomm_images.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 ELF files with the segments of Qualcomm's boot images, for the tests.
 */

#include "qualcomm_images.h"

#include <algorithm>

#include "../../common/formats/qualcomm/qualcomm_hash_segment.h"
#include "../../common/formats/qualcomm/qualcomm_image.h"
#include "../../common/utility.h"
#include "image_helpers.h"

static const size_t SEGMENT_STEP = 0x10;
static const UINT32 LOADED_SEGMENT = 1;
static const UINT64 ENTRY_POINT = 0x80001000;

size_t TestElfFile::count() const
{
    return hasHeadersSegment ? segments.size() + 1 : segments.size();
}

size_t TestElfFile::headersSize() const
{
    if (is64)
        return sizeof(ELF64_HEADER) + count() * sizeof(ELF64_SEGMENT);
    return sizeof(ELF32_HEADER) + count() * sizeof(ELF32_SEGMENT);
}

std::vector<size_t> TestElfFile::places() const
{
    std::vector<size_t> result;
    size_t free = headersSize();
    for (size_t i = 0; i < segments.size(); i++) {
        const TestSegment & segment = segments[i];
        size_t place = (free + SEGMENT_STEP - 1) / SEGMENT_STEP * SEGMENT_STEP;
        if (segment.place != ELF_AT_NEXT_PLACE)
            place = (size_t)segment.place;
        result.push_back(place);
        if (!segment.data.empty())
            free = std::max(free, place + segment.data.size());
    }
    return result;
}

static std::string elfHeader(const bool is64, const size_t count)
{
    const size_t size = is64 ? sizeof(ELF64_HEADER) : sizeof(ELF32_HEADER);
    std::string header(size, '\0');
    put(header, offsetof(ELF_IDENTIFIER, Signature), ELF_SIGNATURE, 4);
    const UINT8 elfClass = is64 ? ELF_CLASS_64 : ELF_CLASS_32;
    header[offsetof(ELF_IDENTIFIER, Class)] = (char)elfClass;
    header[offsetof(ELF_IDENTIFIER, Encoding)] = ELF_LITTLE_ENDIAN;
    header[offsetof(ELF_IDENTIFIER, Version)] = ELF_VERSION;
    if (is64) {
        put(header, offsetof(ELF64_HEADER, Machine), ELF_MACHINE_AARCH64, 2);
        put(header, offsetof(ELF64_HEADER, EntryPoint), ENTRY_POINT, 8);
        put(header, offsetof(ELF64_HEADER, SegmentsOffset), sizeof(ELF64_HEADER), 8);
        put(header, offsetof(ELF64_HEADER, SegmentSize), sizeof(ELF64_SEGMENT), 2);
        put(header, offsetof(ELF64_HEADER, SegmentCount), count, 2);
        return header;
    }
    put(header, offsetof(ELF32_HEADER, Machine), ELF_MACHINE_ARM, 2);
    put(header, offsetof(ELF32_HEADER, EntryPoint), ENTRY_POINT, 4);
    put(header, offsetof(ELF32_HEADER, SegmentsOffset), sizeof(ELF32_HEADER), 4);
    put(header, offsetof(ELF32_HEADER, SegmentSize), sizeof(ELF32_SEGMENT), 2);
    put(header, offsetof(ELF32_HEADER, SegmentCount), count, 2);
    return header;
}

static std::string segmentEntry(const bool is64, const TestSegment & segment, const UINT64 place)
{
    const UINT64 size = segment.data.size();
    const UINT64 memorySize = std::max(size, segment.memorySize);
    const UINT32 flags = segment.kind << QUALCOMM_SEGMENT_KIND_SHIFT;
    const size_t entrySize = is64 ? sizeof(ELF64_SEGMENT) : sizeof(ELF32_SEGMENT);
    std::string entry(entrySize, '\0');
    if (is64) {
        put(entry, offsetof(ELF64_SEGMENT, Type), LOADED_SEGMENT, 4);
        put(entry, offsetof(ELF64_SEGMENT, Flags), flags, 4);
        put(entry, offsetof(ELF64_SEGMENT, Offset), place, 8);
        put(entry, offsetof(ELF64_SEGMENT, PhysicalAddress), segment.address, 8);
        put(entry, offsetof(ELF64_SEGMENT, FileSize), size, 8);
        put(entry, offsetof(ELF64_SEGMENT, MemorySize), memorySize, 8);
        return entry;
    }
    put(entry, offsetof(ELF32_SEGMENT, Type), LOADED_SEGMENT, 4);
    put(entry, offsetof(ELF32_SEGMENT, Flags), flags, 4);
    put(entry, offsetof(ELF32_SEGMENT, Offset), place, 4);
    put(entry, offsetof(ELF32_SEGMENT, PhysicalAddress), segment.address, 4);
    put(entry, offsetof(ELF32_SEGMENT, FileSize), size, 4);
    put(entry, offsetof(ELF32_SEGMENT, MemorySize), memorySize, 4);
    return entry;
}

std::string TestElfFile::make() const
{
    const std::vector<size_t> offsets = places();
    std::string file = elfHeader(is64, count());
    if (hasHeadersSegment) {
        const TestSegment headers(QualcommSegments::Headers, std::string(headersSize(), '\0'));
        file += segmentEntry(is64, headers, 0);
    }
    for (size_t i = 0; i < segments.size(); i++)
        file += segmentEntry(is64, segments[i], offsets[i]);
    for (size_t i = 0; i < segments.size(); i++) {
        const std::string & data = segments[i].data;
        if (data.empty())
            continue;
        if (file.size() < offsets[i] + data.size())
            file.resize(offsets[i] + data.size(), '\0');
        file.replace(offsets[i], data.size(), data);
    }
    return file;
}

TestElfFile elfFileWith(const std::string & data, const UINT64 address, const bool large)
{
    static const size_t hashSegmentSize = 0x80;
    TestElfFile file(large);
    file.add(TestSegment(QualcommSegments::Hashes, std::string(hashSegmentSize, '\0')));
    file.add(TestSegment(QualcommSegments::Data, data, address));
    return file;
}

static void putField(std::string & header, const size_t offset, const size_t value)
{
    put(header, offset, value, sizeof(UINT32));
}

static std::string oldHashHeader(const TestHashSegment & segment)
{
    const bool hasMetadata = segment.version == QUALCOMM_HASH_VERSION_6;
    const size_t size = hasMetadata ? sizeof(QUALCOMM_HASH_HEADER_6) : sizeof(QUALCOMM_HASH_HEADER_5);
    std::string header(size, '\0');
    putField(header, offsetof(QUALCOMM_HASH_HEADER_5, QualcommSignatureSize), segment.qualcommSignature.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_5, QualcommCertificatesSize),
             segment.qualcommCertificates.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_5, TableSize), segment.table.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_5, SignatureSize), segment.vendorSignature.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_5, CertificatesSize), segment.vendorCertificates.size());
    if (hasMetadata) {
        putField(header, offsetof(QUALCOMM_HASH_HEADER_6, QualcommMetadataSize), segment.qualcommMetadata.size());
        putField(header, offsetof(QUALCOMM_HASH_HEADER_6, MetadataSize), segment.vendorMetadata.size());
    }
    return header;
}

static std::string newHashHeader(const TestHashSegment & segment)
{
    const bool hasOther = segment.version == QUALCOMM_HASH_VERSION_8;
    const size_t size = hasOther ? sizeof(QUALCOMM_HASH_HEADER_8) : sizeof(QUALCOMM_HASH_HEADER_7);
    std::string header(size, '\0');
    putField(header, offsetof(QUALCOMM_HASH_HEADER_7, CommonMetadataSize), segment.commonMetadata.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_7, QualcommMetadataSize), segment.qualcommMetadata.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_7, MetadataSize), segment.vendorMetadata.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_7, TableSize), segment.table.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_7, QualcommSignatureSize), segment.qualcommSignature.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_7, QualcommCertificatesSize),
             segment.qualcommCertificates.size());
    if (!hasOther) {
        putField(header, offsetof(QUALCOMM_HASH_HEADER_7, SignatureSize), segment.vendorSignature.size());
        putField(header, offsetof(QUALCOMM_HASH_HEADER_7, CertificatesSize), segment.vendorCertificates.size());
        return header;
    }
    putField(header, offsetof(QUALCOMM_HASH_HEADER_8, OtherSignatureSize), segment.otherSignature.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_8, OtherCertificatesSize), segment.otherCertificates.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_8, SignatureSize), segment.vendorSignature.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_8, CertificatesSize), segment.vendorCertificates.size());
    return header;
}

std::string TestHashSegment::make() const
{
    std::string header = version < QUALCOMM_HASH_VERSION_7 ? oldHashHeader(*this) : newHashHeader(*this);
    putField(header, offsetof(QUALCOMM_HASH_HEADER_5, Version), version);
    return header
        + commonMetadata
        + qualcommMetadata
        + vendorMetadata
        + table
        + qualcommSignature
        + qualcommCertificates
        + otherSignature
        + otherCertificates
        + vendorSignature
        + vendorCertificates;
}

std::string hashedElfFile(TestElfFile file, TestHashSegment hashes, const bool isShort)
{
    size_t own = 0;
    while (file.segments[own].kind != QualcommSegments::Hashes)
        own++;
    const size_t hashSize = isShort ? SHA256_HASH_SIZE : SHA384_HASH_SIZE;
    const std::string none(hashSize, '\0');
    hashes.table = std::string(file.count() * none.size(), '\0');
    file.segments[own].data = hashes.make();
    const std::string image = file.make();
    hashes.table.clear();
    if (file.hasHeadersSegment)
        hashes.table += sha2(image.substr(0, file.headersSize()), !isShort);
    const std::vector<size_t> places = file.places();
    for (size_t i = 0; i < file.segments.size(); i++) {
        const size_t size = file.segments[i].data.size();
        const bool isHashed = i != own && size != 0;
        hashes.table += isHashed ? sha2(image.substr(places[i], size), !isShort) : none;
    }
    file.segments[own].data = hashes.make();
    return file.make();
}
