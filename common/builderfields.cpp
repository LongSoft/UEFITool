/* builderfields.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "builderfields.h"

#include <cstddef>

#include "bytereader.h"
#include "formats/amd/amd_psp_file.h"
#include "formats/coreboot/coreboot_cbfs.h"
#include "formats/hp/hp_version_block.h"
#include "formats/hp/hp_volume_blocks.h"
#include "formats/intel/intel_fit.h"
#include "formats/intel/intel_vbt.h"
#include "formats/phoenix/phoenix_hash_file.h"
#include "formats/phoenix/phoenix_volume.h"
#include "formats/uefi/uefi_acpi.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_section.h"
#include "formats/uefi/uefi_volume.h"
#include "third-party/zlib/zlib.h"
#include "utility.h"

static const UINT8 BITS_PER_BYTE = 8;

// Where the byte with these bits of the value lies, the lowest ones first
static int placeOfBits(const DerivedField & field, const UINT8 i)
{
    const UINT32 place = field.isBigEndian ? field.width - 1U - i : i;
    return (int)(field.offset + place);
}

UINT64 storedValue(const UByteArray & item, const DerivedField & field)
{
    UINT64 value = 0;
    for (UINT8 i = 0; i < field.width; i++)
        value |= (UINT64)(UINT8)item.at(placeOfBits(field, i)) << (BITS_PER_BYTE * i);
    return value;
}

void writeField(UByteArray & item, const DerivedField & field)
{
    char* const bytes = item.data();
    for (UINT8 i = 0; i < field.width; i++)
        bytes[placeOfBits(field, i)] = (char)(UINT8)(field.value >> (BITS_PER_BYTE * i));
}

static UINT8 sumOfBytes(const UByteArray & item, const UINT32 offset, const UINT32 size)
{
    return calculateSum8(reinterpret_cast<const UINT8*>(item.constData()) + offset, size);
}

// Fills in a size, which is shown without zeros in front. Returns false when the item has no room for the field
static bool setSize(const UByteArray & item, DerivedField & field, const char* name, const size_t offset,
                    const UINT8 width, const UINT64 value)
{
    field.name = name;
    field.offset = (UINT32)offset;
    field.width = width;
    field.digits = 1;
    field.isBigEndian = false;
    field.value = value;
    return (UINT64)offset + width <= (UINT32)item.size();
}

// Fills in a checksum, which is shown with all of its digits
static bool setChecksum(const UByteArray & item, DerivedField & field, const char* name, const size_t offset,
                        const UINT8 width, const UINT64 value)
{
    const bool fits = setSize(item, field, name, offset, width, value);
    field.digits = (UINT8)(2 * width);
    return fits;
}

// The header of a section of version 3 goes on with a size of 32 bits when the one of 24 bits is all ones
static bool isLargeSection(const EFI_COMMON_SECTION_HEADER & header, const FieldFacts & facts)
{
    return facts.ffsVersion == FFS_VERSION_3 && uint24ToUint32(header.Size) == EFI_SECTION2_IS_USED;
}

// A GUIDed section says where its data begins. The header of every other kind covers no field
void readSectionSizes(const UByteArray & section, FieldFacts & facts)
{
    const ByteReader reader(section);
    EFI_COMMON_SECTION_HEADER header;
    EFI_GUID_DEFINED_SECTION guidedHeader;
    facts.headerSize = sizeof(EFI_COMMON_SECTION_HEADER);
    if (!reader.read(0, header))
        return;
    if (isLargeSection(header, facts))
        facts.headerSize = sizeof(EFI_COMMON_SECTION_HEADER2);
    if (header.Type == EFI_SECTION_GUID_DEFINED && reader.read(facts.headerSize, guidedHeader))
        facts.headerSize = guidedHeader.DataOffset;
}

UINT32 innerSectionsOf(const UByteArray & section, const FieldFacts & facts)
{
    const ByteReader reader(section);
    EFI_COMMON_SECTION_HEADER header;
    if (!reader.read(0, header))
        return 0;
    UINT32 offset = sizeof(EFI_COMMON_SECTION_HEADER);
    if (isLargeSection(header, facts))
        offset = sizeof(EFI_COMMON_SECTION_HEADER2);
    EFI_COMPRESSION_SECTION compression;
    if (header.Type == EFI_SECTION_COMPRESSION && reader.read(offset, compression))
        return compression.CompressionType == EFI_NOT_COMPRESSED ? offset + (UINT32)sizeof(compression) : 0;
    EFI_GUID_DEFINED_SECTION guided;
    if (header.Type != EFI_SECTION_GUID_DEFINED || !reader.read(offset, guided))
        return 0;
    const bool isPlain = (guided.Attributes & EFI_GUIDED_SECTION_PROCESSING_REQUIRED) == 0
        && guided.DataOffset >= offset + sizeof(guided);
    return isPlain ? (UINT32)guided.DataOffset : 0;
}

static bool sectionSize(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    EFI_COMMON_SECTION_HEADER header;
    if (!ByteReader(item).read(0, header))
        return false;
    size_t offset = offsetof(EFI_COMMON_SECTION_HEADER, Size);
    UINT8 width = sizeof(header.Size);
    if (isLargeSection(header, facts)) {
        offset = offsetof(EFI_COMMON_SECTION_HEADER2, ExtendedSize);
        width = sizeof(UINT32);
    }
    return setSize(item, field, "Section size", offset, width, (UINT32)item.size());
}

// The CRC32 stands right behind the fields every GUIDed section has, and covers what follows the header
static bool sectionCrc32(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    const ByteReader reader(item);
    EFI_COMMON_SECTION_HEADER header;
    if (!reader.read(0, header) || header.Type != EFI_SECTION_GUID_DEFINED)
        return false;
    UINT32 offset = sizeof(EFI_COMMON_SECTION_HEADER);
    if (isLargeSection(header, facts))
        offset = sizeof(EFI_COMMON_SECTION_HEADER2);
    if (item.mid((int)offset, sizeof(EFI_GUID)) != EFI_GUIDED_SECTION_CRC32)
        return false;
    offset += sizeof(EFI_GUID_DEFINED_SECTION);
    if ((UINT64)offset + sizeof(UINT32) > facts.headerSize || facts.headerSize > (UINT32)item.size())
        return false;
    const UINT8* const data = reinterpret_cast<const UINT8*>(item.constData()) + facts.headerSize;
    const UINT32 crc = (UINT32)crc32(0, data, (uInt)((UINT32)item.size() - facts.headerSize));
    return setChecksum(item, field, "Section checksum", offset, sizeof(UINT32), crc);
}

// A compressed section states the size of its data. It follows the data only when that gets another size, so that
// a wrong one isn't taken for a change. In older Phoenix firmware only the stream states it, right behind the
// common header
static bool sectionUnpackedSize(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    EFI_COMMON_SECTION_HEADER header;
    if (!facts.hasOtherSize || !ByteReader(item).read(0, header) || header.Type != EFI_SECTION_COMPRESSION)
        return false;
    size_t offset = sizeof(EFI_COMMON_SECTION_HEADER);
    if (isLargeSection(header, facts))
        offset = sizeof(EFI_COMMON_SECTION_HEADER2);
    return facts.headerSize > offset
        && setSize(item, field, "Uncompressed size", offset, sizeof(UINT32), facts.unpackedSize);
}

// Where the data of a section with a GUID begins by its header, 0 for a section with another one. Some kinds have
// a header of their own there, which belongs to the header of the item
static UINT32 dataOffsetOf(const UByteArray & item, const FieldFacts & facts, const UByteArray & guid)
{
    const ByteReader reader(item);
    EFI_COMMON_SECTION_HEADER header;
    EFI_GUID_DEFINED_SECTION guidedHeader;
    if (!reader.read(0, header) || header.Type != EFI_SECTION_GUID_DEFINED)
        return 0;
    UINT32 offset = sizeof(EFI_COMMON_SECTION_HEADER);
    if (isLargeSection(header, facts))
        offset = sizeof(EFI_COMMON_SECTION_HEADER2);
    if (!reader.read(offset, guidedHeader) || item.mid((int)offset, sizeof(EFI_GUID)) != guid)
        return 0;
    // Data that begins inside of the header has no fields in front of it, and theirs would be those of the header
    if (guidedHeader.DataOffset < offset + sizeof(guidedHeader))
        return 0;
    return guidedHeader.DataOffset;
}

static bool brotliUnpackedSize(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    const UINT32 ownHeader = dataOffsetOf(item, facts, EFI_GUIDED_SECTION_BROTLI);
    const size_t offset = ownHeader + offsetof(EFI_BROTLI_SECTION_HEADER, DecompressedSize);
    return facts.hasOtherSize
        && ownHeader != 0
        && setSize(item, field, "Uncompressed size", offset, sizeof(UINT64), facts.unpackedSize);
}

static bool brotliMemory(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    const UINT32 ownHeader = dataOffsetOf(item, facts, EFI_GUIDED_SECTION_BROTLI);
    const size_t offset = ownHeader + offsetof(EFI_BROTLI_SECTION_HEADER, ScratchBufferSize);
    return facts.unpackerMemory != 0
        && ownHeader != 0
        && setSize(item, field, "Memory for unpacking", offset, sizeof(UINT64), facts.unpackerMemory);
}

// The size of the stream in AMD's Zlib section, which reaches to the end of the section
static bool amdZlibSize(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    const UINT32 ownHeader = dataOffsetOf(item, facts, EFI_GUIDED_SECTION_ZLIB_AMD);
    const size_t offset = ownHeader + offsetof(EFI_AMD_ZLIB_SECTION_HEADER, CompressedSize);
    const UINT64 stream = (UINT64)ownHeader + sizeof(EFI_AMD_ZLIB_SECTION_HEADER);
    return ownHeader != 0
        && stream <= (UINT32)item.size()
        && setSize(item, field, "Compressed size", offset, sizeof(UINT32), (UINT32)item.size() - stream);
}

std::vector<FieldCalculator> sectionFields()
{
    const FieldCalculator fields[] = { sectionSize,  sectionUnpackedSize, brotliUnpackedSize,
                                       brotliMemory, amdZlibSize,         sectionCrc32 };
    return std::vector<FieldCalculator>(fields, fields + sizeof(fields) / sizeof(fields[0]));
}

bool needsLongSectionHeader(const UINT64 shortSize)
{
    return shortSize >= EFI_SECTION2_IS_USED;
}

bool needsLongFileHeader(const UINT64 shortSize)
{
    return shortSize > FFS_LARGEST_SHORT_FILE;
}

UByteArray withSectionHeader(const UByteArray & section, const bool isLong)
{
    const ByteReader reader(section);
    EFI_COMMON_SECTION_HEADER2 longHeader = { };
    EFI_COMMON_SECTION_HEADER header = { };
    if (!reader.read(0, header))
        return section;
    const bool wasLong = uint24ToUint32(header.Size) == EFI_SECTION2_IS_USED;
    const size_t oldSize = wasLong ? sizeof(longHeader) : sizeof(header);
    if (wasLong == isLong || (wasLong && !reader.read(0, longHeader)))
        return section;

    UByteArray rest = section.mid((int)oldSize);
    const int difference = (int)(sizeof(longHeader) - sizeof(header));
    if (header.Type == EFI_SECTION_GUID_DEFINED) {
        EFI_GUID_DEFINED_SECTION guidedHeader = { };
        if (!ByteReader(rest).read(0, guidedHeader))
            return section;
        const int start = isLong ? difference : -difference;
        guidedHeader.DataOffset = (UINT16)(guidedHeader.DataOffset + start);
        rest = UByteArray(reinterpret_cast<const char*>(&guidedHeader), (int)sizeof(guidedHeader))
            + rest.mid((int)sizeof(guidedHeader));
    }
    if (!isLong) {
        uint32ToUint24((UINT32)(rest.size() + sizeof(header)), header.Size);
        return UByteArray(reinterpret_cast<const char*>(&header), (int)sizeof(header)) + rest;
    }
    uint32ToUint24(EFI_SECTION2_IS_USED, longHeader.Size);
    longHeader.Type = header.Type;
    longHeader.ExtendedSize = (UINT32)(rest.size() + sizeof(longHeader));
    return UByteArray(reinterpret_cast<const char*>(&longHeader), (int)sizeof(longHeader)) + rest;
}

UByteArray withFileHeader(const UByteArray & file, const bool isLong)
{
    const ByteReader reader(file);
    EFI_FFS_FILE_HEADER header = { };
    EFI_FFS_FILE_HEADER2 longHeader = { };
    if (!reader.read(0, header))
        return file;
    const bool wasLong = (header.Attributes & FFS_ATTRIB_LARGE_FILE) != 0;
    if (wasLong == isLong || (wasLong && !reader.read(0, longHeader)))
        return file;

    UINT32 shortSize = 0;
    LE_UINT64 longSize = 0;
    UByteArray rest = file.mid((int)sizeof(header));
    if (isLong) {
        header.Attributes |= FFS_ATTRIB_LARGE_FILE;
        longSize = (UINT64)(file.size() + sizeof(longSize));
        rest = UByteArray(reinterpret_cast<const char*>(&longSize), (int)sizeof(longSize)) + rest;
    }
    else {
        header.Attributes &= (UINT8)~FFS_ATTRIB_LARGE_FILE;
        shortSize = (UINT32)(file.size() - sizeof(longSize));
        rest = rest.mid((int)sizeof(longSize));
    }
    uint32ToUint24(shortSize, header.Size);
    return UByteArray(reinterpret_cast<const char*>(&header), (int)sizeof(header)) + rest;
}

// The same attribute stands for a tail in revision 1, and for a size behind the header in version 3 and in later
// revisions
void readFileSizes(const UByteArray & file, FieldFacts & facts)
{
    EFI_FFS_FILE_HEADER header;
    facts.headerSize = sizeof(header);
    facts.tailSize = 0;
    if (!ByteReader(file).read(0, header) || (header.Attributes & FFS_ATTRIB_LARGE_FILE) == 0)
        return;
    if (facts.volumeRevision == 1)
        facts.tailSize = sizeof(UINT16);
    if (facts.ffsVersion == FFS_VERSION_3)
        facts.headerSize = sizeof(EFI_FFS_FILE_HEADER2);
    else if (facts.volumeRevision != 1)
        facts.headerSize = sizeof(EFI_FFS_FILE_HEADER2_LENOVO);
}

// Two kinds of file state a size that is too small: one with an encrypted volume has the size from before the
// encryption, and a Phoenix hash file can have the size of its table
bool statesTooLittle(const UByteArray & file)
{
    EFI_FFS_FILE_HEADER header;
    if (!ByteReader(file).read(0, header))
        return false;
    const UINT32 statedSize = uint24ToUint32(header.Size);
    if (statedSize >= (UINT32)file.size())
        return false;
    return encryptedDataSize(ByteReader(file), sizeof(EFI_FFS_FILE_HEADER)) > 0
        || phoenixHashFileShortBy(file, 0, statedSize) > 0;
}

// A large file has its size behind the common header, with 64 bits in version 3 and 32 bits in the variant of
// version 2 by Lenovo. The 24-bit size then stays as it is
static bool fileSize(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    EFI_FFS_FILE_HEADER header;
    if (!ByteReader(item).read(0, header) || statesTooLittle(item))
        return false;
    size_t offset = offsetof(EFI_FFS_FILE_HEADER, Size);
    UINT8 width = sizeof(header.Size);
    if (facts.headerSize == sizeof(EFI_FFS_FILE_HEADER2)) {
        offset = offsetof(EFI_FFS_FILE_HEADER2, ExtendedSize);
        width = sizeof(UINT64);
    }
    else if (facts.headerSize == sizeof(EFI_FFS_FILE_HEADER2_LENOVO)) {
        offset = offsetof(EFI_FFS_FILE_HEADER2_LENOVO, ExtendedSize);
        width = sizeof(UINT32);
    }
    return setSize(item, field, "File size", offset, width, (UINT32)item.size());
}

static bool fileDataChecksum(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    EFI_FFS_FILE_HEADER header;
    if (!ByteReader(item).read(0, header) || (UINT64)facts.headerSize + facts.tailSize > (UINT32)item.size())
        return false;
    // Firmware checks it in files without data too
    UINT8 checksum = FFS_FIXED_CHECKSUM2;
    if (header.Attributes & FFS_ATTRIB_CHECKSUM) {
        const UINT32 dataSize = (UINT32)item.size() - facts.headerSize - facts.tailSize;
        checksum = (UINT8)-sumOfBytes(item, facts.headerSize, dataSize);
    }
    else if (facts.volumeRevision == 1) {
        checksum = FFS_FIXED_CHECKSUM;
    }
    return setChecksum(item, field, "File data checksum",
                       offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck.Checksum.File), sizeof(UINT8), checksum);
}

// The whole header adds up to 0 with the data checksum and the state taken as 0
static bool fileHeaderChecksum(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    EFI_FFS_FILE_HEADER header;
    if (!ByteReader(item).read(0, header) || facts.headerSize > (UINT32)item.size())
        return false;
    const UINT8 leftOut =
        (UINT8)(header.IntegrityCheck.Checksum.Header + header.IntegrityCheck.Checksum.File + header.State);
    const UINT8 checksum = (UINT8)(leftOut - sumOfBytes(item, 0, facts.headerSize));
    return setChecksum(item, field, "File header checksum",
                       offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck.Checksum.Header), sizeof(UINT8), checksum);
}

// The tail is the inverse of the two checksums, so it is the last field to write
static bool fileTail(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    EFI_FFS_FILE_HEADER header;
    const bool hasTail =
        facts.tailSize == sizeof(UINT16) && (UINT64)facts.headerSize + facts.tailSize <= (UINT32)item.size();
    if (!hasTail || !ByteReader(item).read(0, header))
        return false;
    const UINT16 tail = (UINT16) ~(UINT16)header.IntegrityCheck.TailReference;
    return setChecksum(item, field, "File tail", (UINT32)item.size() - facts.tailSize, sizeof(UINT16), tail);
}

std::vector<FieldCalculator> fileFields()
{
    const FieldCalculator fields[] = { fileSize, fileDataChecksum, fileHeaderChecksum, fileTail };
    return std::vector<FieldCalculator>(fields, fields + sizeof(fields) / sizeof(fields[0]));
}

static bool phoenixFileSize(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    U_UNUSED_PARAMETER(facts);
    PHOENIX_FILE_HEADER header;
    return ByteReader(item).read(0, header)
        && setSize(item, field, "File size", offsetof(PHOENIX_FILE_HEADER, Size), sizeof(header.Size),
                   (UINT32)item.size());
}

// The data adds up to 0 with its checksum. A pad file has none
static bool phoenixFileDataChecksum(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    U_UNUSED_PARAMETER(facts);
    PHOENIX_FILE_HEADER header;
    if (!ByteReader(item).read(0, header) || header.Type == EFI_FV_FILETYPE_PAD)
        return false;
    const UINT8 sum = sumOfBytes(item, sizeof(header), (UINT32)item.size() - (UINT32)sizeof(header));
    return setChecksum(item, field, "File data checksum", offsetof(PHOENIX_FILE_HEADER, DataChecksum),
                       sizeof(UINT8), (UINT8)-sum);
}

// So does the header, with the state and the checksum of the data taken as 0
static bool phoenixFileHeaderChecksum(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    U_UNUSED_PARAMETER(facts);
    PHOENIX_FILE_HEADER header;
    if (!ByteReader(item).read(0, header))
        return false;
    const UINT8 leftOut = (UINT8)(header.HeaderChecksum + header.DataChecksum + header.State);
    const UINT8 checksum = (UINT8)(leftOut - sumOfBytes(item, 0, sizeof(header)));
    return setChecksum(item, field, "File header checksum", offsetof(PHOENIX_FILE_HEADER, HeaderChecksum),
                       sizeof(UINT8), checksum);
}

std::vector<FieldCalculator> phoenixFileFields()
{
    const FieldCalculator fields[] = { phoenixFileSize, phoenixFileDataChecksum, phoenixFileHeaderChecksum };
    return std::vector<FieldCalculator>(fields, fields + sizeof(fields) / sizeof(fields[0]));
}

static bool volumeLength(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    U_UNUSED_PARAMETER(facts);
    return setSize(item, field, "Volume length", offsetof(EFI_FIRMWARE_VOLUME_HEADER, FvLength), sizeof(UINT64),
                   (UINT32)item.size());
}

// The first entry of the block map takes what the size of the volume changed by
static bool volumeBlocks(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    EFI_FIRMWARE_VOLUME_HEADER header;
    const ByteReader reader(item);
    if (!facts.hasOtherSize || !reader.read(0, header))
        return false;
    UINT64 others = 0;
    EFI_FV_BLOCK_MAP_ENTRY first = { };
    EFI_FV_BLOCK_MAP_ENTRY entry = { };
    for (UINT32 offset = sizeof(header); offset + sizeof(entry) <= header.HeaderLength; offset += sizeof(entry)) {
        if (!reader.read(offset, entry) || entry.Length == 0)
            break;
        if (offset == sizeof(header))
            first = entry;
        else
            others += (UINT64)entry.NumBlocks * entry.Length;
    }
    if (first.Length == 0 || others > (UINT32)item.size() || ((UINT32)item.size() - others) % first.Length != 0)
        return false;
    return setSize(item, field, "Volume blocks", sizeof(header), sizeof(UINT32),
                   ((UINT32)item.size() - others) / first.Length);
}

static bool volumeUsedSpace(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    const size_t offset = offsetof(EFI_FIRMWARE_VOLUME_HEADER, ZeroVector) + VOLUME_ZERO_VECTOR_USED_SPACE_OFFSET;
    return facts.hasUsedSpace
        && setSize(item, field, "Volume used space", offset, sizeof(UINT32), facts.usedSpace);
}

// Reads the header of a volume whose header can be summed: its length is a multiple of 2 and fits into the volume
static bool readVolumeHeader(const UByteArray & item, EFI_FIRMWARE_VOLUME_HEADER & header)
{
    return ByteReader(item).read(0, header)
        && header.HeaderLength >= sizeof(header)
        && header.HeaderLength % sizeof(UINT16) == 0
        && header.HeaderLength <= (UINT32)item.size();
}

static const UINT32 APPLE_CRC32_OFFSET =
    (UINT32)offsetof(EFI_FIRMWARE_VOLUME_HEADER, ZeroVector) + VOLUME_ZERO_VECTOR_APPLE_CRC32_OFFSET;

bool statesAppleCrc32(const UByteArray & volume)
{
    UINT32 crc = 0;
    return ByteReader(volume).read(APPLE_CRC32_OFFSET, crc) && crc != 0;
}

// The CRC32 covers all that follows the header without its extension
static bool volumeCrc32(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    EFI_FIRMWARE_VOLUME_HEADER header;
    if (!facts.hasAppleCrc32 || !readVolumeHeader(item, header))
        return false;
    const UINT8* const data = reinterpret_cast<const UINT8*>(item.constData()) + header.HeaderLength;
    const UINT32 crc = (UINT32)crc32(0, data, (uInt)((UINT32)item.size() - header.HeaderLength));
    return setChecksum(item, field, "Volume CRC32", APPLE_CRC32_OFFSET, sizeof(UINT32), crc);
}

static bool volumeChecksum(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    U_UNUSED_PARAMETER(facts);
    EFI_FIRMWARE_VOLUME_HEADER header;
    return readVolumeHeader(item, header)
        && setChecksum(item, field, "Volume header checksum", offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum),
                       sizeof(UINT16), volumeHeaderChecksum(item, header));
}

// The sum of the 32-bit words that an item is made of
static bool sumOfWords(const UByteArray & item, UINT32 & sum)
{
    std::vector<LE_UINT32> words;
    const UINT32 size = (UINT32)item.size();
    if (size % sizeof(UINT32) != 0 || !ByteReader(item).readArray(0, size / sizeof(UINT32), words))
        return false;
    sum = 0;
    for (size_t i = 0; i < words.size(); i++)
        sum += words[i];
    return true;
}

// The 32-bit words of a volume that ends with a version block of HP add up to 0, unless the volume is signed
static bool volumeHpVersionSum(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    U_UNUSED_PARAMETER(facts);
    const UINT32 size = (UINT32)item.size();
    HP_VERSION_BLOCK block;
    if (size < sizeof(block) || !ByteReader(item).read(size - sizeof(block), block))
        return false;
    if (block.Signature != HP_VERSION_SIGNATURE || block.Checksum == HP_VERSION_CHECKSUM_NOT_SET)
        return false;
    UINT32 sum = 0;
    if (!sumOfWords(item, sum))
        return false;
    return setChecksum(item, field, "HP version block checksum", size - sizeof(UINT32), sizeof(UINT32),
                       (UINT32)(block.Checksum - sum));
}

// So do those of one with the $HCS block of HP
static bool volumeHpBlockSum(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    U_UNUSED_PARAMETER(facts);
    UINT32 offset = 0;
    HP_VOLUME_CHECKSUM_BLOCK block;
    UINT32 sum = 0;
    if (!findHpVolumeChecksum(item, offset, block)
        || block.Checksum == HP_VOLUME_CHECKSUM_NOT_SET
        || !sumOfWords(item, sum))
        return false;
    return setChecksum(item, field, "HP $HCS block checksum",
                       offset + offsetof(HP_VOLUME_CHECKSUM_BLOCK, Checksum), sizeof(UINT32),
                       (UINT32)(block.Checksum - sum));
}

std::vector<FieldCalculator> volumeFields()
{
    const FieldCalculator fields[] = { volumeLength,   volumeBlocks,       volumeUsedSpace, volumeCrc32,
                                       volumeChecksum, volumeHpVersionSum, volumeHpBlockSum };
    return std::vector<FieldCalculator>(fields, fields + sizeof(fields) / sizeof(fields[0]));
}

// All bytes of the table add up to 0, those of the entries included
static bool fitChecksum(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    U_UNUSED_PARAMETER(facts);
    const ByteReader reader(item);
    INTEL_FIT_ENTRY header;
    std::vector<UINT8> bytes;
    if (!reader.read(0, header) || !header.ChecksumValid)
        return false;
    if (!reader.readArray(0, (UINT64)header.Size * sizeof(header), bytes))
        return false;
    UINT8 sum = 0;
    for (size_t i = 0; i < bytes.size(); i++)
        sum = (UINT8)(sum + bytes[i]);
    return setChecksum(item, field, "FIT checksum", offsetof(INTEL_FIT_ENTRY, Checksum), sizeof(header.Checksum),
                       (UINT8)(header.Checksum - sum));
}

std::vector<FieldCalculator> fitFields()
{
    return std::vector<FieldCalculator>(1, fitChecksum);
}

// Fills in the byte that makes the first bytes of a table add up to 0
static bool setTableChecksum(const UByteArray & item, DerivedField & field, const size_t offset, const UINT32 size)
{
    const UINT8 stored = (UINT8)item.at((int)offset);
    return setChecksum(item, field, "Checksum", offset, sizeof(UINT8),
                       (UINT8)(stored - sumOfBytes(item, 0, size)));
}

// FACS has no checksum. Other data can begin with four letters and its length, but not with the length twice, as
// a table has its revision and its checksum there
static bool acpiTableChecksum(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    U_UNUSED_PARAMETER(facts);
    const ByteReader reader(item);
    EFI_ACPI_DESCRIPTION_HEADER header;
    UINT32 secondLength = 0;
    if (!reader.read(0, header)
        || !reader.read(offsetof(EFI_ACPI_DESCRIPTION_HEADER, Revision), secondLength)
        || !acpiSignatureValid(header.Signature)
        || memcmp(header.Signature, "FACS", sizeof(header.Signature)) == 0)
        return false;
    if (header.Length != (UINT32)item.size() || header.Length == secondLength)
        return false;
    return setTableChecksum(item, field, offsetof(EFI_ACPI_DESCRIPTION_HEADER, Checksum), header.Length);
}

void readCbfsFileSizes(const UByteArray & file, FieldFacts & facts)
{
    CBFS_FILE_HEADER header;
    facts.headerSize = 0;
    if (!ByteReader(file).read(0, header))
        return;
    facts.headerSize = bigEndian32(header.DataOffset);
    if (bigEndian32(header.Type) == CBFS_FILE_OLD_STAGE)
        facts.headerSize += (UINT32)sizeof(CBFS_OLD_STAGE_HEADER);
}

// Up to the tail, which goes on to the place of the next file
static bool cbfsDataSize(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    CBFS_FILE_HEADER header;
    if (!ByteReader(item).read(0, header))
        return false;
    const UINT64 dataEnd = (UINT64)item.size() - facts.tailSize;
    const UINT32 dataOffset = bigEndian32(header.DataOffset);
    if (dataEnd < dataOffset
        || !setSize(item, field, "Data size", offsetof(CBFS_FILE_HEADER, DataSize), sizeof(header.DataSize),
                    dataEnd - dataOffset))
        return false;
    field.isBigEndian = true;
    return true;
}

// Follows only data that got another size, as that of a compressed section does
static bool cbfsUnpackedSize(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    CBFS_COMPRESSION_ATTRIBUTE compression;
    const UINT32 offset = cbfsAttributeOffset(item, CBFS_ATTRIBUTE_COMPRESSION);
    if (!facts.hasOtherSize || offset == 0 || !ByteReader(item).read(offset, compression))
        return false;
    if (!setSize(item, field, "Uncompressed size", offset + offsetof(CBFS_COMPRESSION_ATTRIBUTE, UnpackedSize),
                 sizeof(compression.UnpackedSize), facts.unpackedSize))
        return false;
    field.isBigEndian = true;
    return true;
}

// The header of an old stage belongs to that of the item, and has its lowest bytes first
static bool cbfsOldStageSize(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    CBFS_FILE_HEADER header;
    if (!ByteReader(item).read(0, header) || bigEndian32(header.Type) != CBFS_FILE_OLD_STAGE)
        return false;
    const UINT32 stage = bigEndian32(header.DataOffset);
    const UINT64 code = (UINT64)stage + sizeof(CBFS_OLD_STAGE_HEADER);
    const UINT64 end = (UINT64)item.size() - facts.tailSize;
    return code == facts.headerSize
        && code <= end
        && setSize(item, field, "Packed size", stage + offsetof(CBFS_OLD_STAGE_HEADER, DataSize), sizeof(UINT32),
                   end - code);
}

std::vector<FieldCalculator> cbfsFileFields()
{
    const FieldCalculator fields[] = { cbfsDataSize, cbfsUnpackedSize, cbfsOldStageSize };
    return std::vector<FieldCalculator>(fields, fields + sizeof(fields) / sizeof(fields[0]));
}

bool writeTableLength(const UByteArray & oldTable, UByteArray & table)
{
    EFI_ACPI_DESCRIPTION_HEADER header;
    if (!ByteReader(oldTable).read(0, header)
        || header.Length != (UINT32)oldTable.size()
        || table.size() == oldTable.size())
        return false;
    header.Length = (UINT32)table.size();
    const UByteArray newHeader(reinterpret_cast<const char*>(&header), (int)sizeof(header));
    table = newHeader + table.mid(newHeader.size());
    return true;
}

std::vector<FieldCalculator> acpiTableFields()
{
    return std::vector<FieldCalculator>(1, acpiTableChecksum);
}

// The name of the platform can have spaces in front
static bool hasPlatform(const VIDEO_BIOS_TABLE_HEADER & header)
{
    size_t start = 0;
    while (start < sizeof(header.Platform) && header.Platform[start] == ' ')
        start++;
    return start < sizeof(header.Platform) && header.Platform[start] > ' ' && header.Platform[start] <= '~';
}

// Whether the bytes at an offset are a table of a platform with a name, whose data lie in it
static bool readVideoBiosTable(const ByteReader & reader, const UINT32 offset, VIDEO_BIOS_TABLE_HEADER & header)
{
    VIDEO_BIOS_TABLE_DATA data;
    if (!reader.read(offset, header)
        || header.Signature != VIDEO_BIOS_TABLE_SIGNATURE
        || header.DataOffset < sizeof(header)
        || !reader.read((UINT64)offset + header.DataOffset, data))
        return false;
    return hasPlatform(header)
        && memcmp(data.Signature, VIDEO_BIOS_TABLE_DATA_SIGNATURE, sizeof(data.Signature)) == 0
        && (UINT64)header.DataOffset + data.Size <= header.TableSize;
}

// In a block with a header of its own, the checksum goes over all of the block
static bool videoBiosTableChecksum(const UByteArray & item, const FieldFacts & facts, DerivedField & field)
{
    U_UNUSED_PARAMETER(facts);
    const ByteReader reader(item);
    VIDEO_BIOS_TABLE_BLOCK_HEADER block;
    const bool isBlock = reader.read(0, block)
        && block.Signature == VIDEO_BIOS_TABLE_BLOCK_SIGNATURE
        && strncmp(block.Name, VIDEO_BIOS_TABLE_BLOCK_NAME, sizeof(block.Name)) == 0;
    const UINT32 start = isBlock ? (UINT32)sizeof(block) : 0;
    VIDEO_BIOS_TABLE_HEADER header;
    if (!readVideoBiosTable(reader, start, header))
        return false;
    const UINT32 size = isBlock ? VIDEO_BIOS_TABLE_BLOCK_SIZE : (UINT32)header.TableSize;
    if (start + (UINT32)header.TableSize > size || !reader.fits(0, size))
        return false;
    return setTableChecksum(item, field, start + offsetof(VIDEO_BIOS_TABLE_HEADER, Checksum), size);
}

std::vector<FieldCalculator> videoBiosTableFields()
{
    return std::vector<FieldCalculator>(1, videoBiosTableChecksum);
}

// The size of the stream behind the header, which reaches to the end of the binary
static bool compressedBiosSize(const UByteArray & item, const FieldFacts &, DerivedField & field)
{
    const size_t offset = offsetof(AMD_COMPRESSED_BIOS_HEADER, CompressedSize);
    return (size_t)item.size() >= sizeof(AMD_COMPRESSED_BIOS_HEADER)
        && setSize(item, field, "Compressed size", offset, sizeof(UINT32),
                   (UINT32)item.size() - sizeof(AMD_COMPRESSED_BIOS_HEADER));
}

std::vector<FieldCalculator> compressedBiosFields()
{
    return std::vector<FieldCalculator>(1, compressedBiosSize);
}
