/* coreboot_cbfs.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of CBFS, called through the table of formats.
 */

#include "coreboot_cbfs.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "../../bytereader.h"
#include "../../compression/lz4.h"
#include "../../compression/zstandard.h"
#include "../../crypto/sha2.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "coreboot_flash_map.h"

#define CBFS_HASH_SIZE 32
// In the header of an LZMA stream, behind the properties and the size of the dictionary
#define LZMA_UNPACKED_SIZE_OFFSET 5

namespace {

struct CbfsFile {
    UINT32 offset;     // Of the header
    UINT32 headerSize; // With the name and the attributes
    UINT32 dataSize;
    UINT32 type;
    UINT32 attributesOffset; // From the start of the header
    std::string name;

    UINT32 end() const { return offset + headerSize + dataSize; }
};

}

UString cbfsFileSubtypeToUString(const UINT8 subtype)
{
    switch (subtype) {
        case CBFS_FILE_DELETED:        return UString("Deleted");
        case CBFS_FILE_BOOT_BLOCK:     return UString("Boot block");
        case CBFS_FILE_MASTER_HEADER:  return UString("Master header");
        case CBFS_FILE_CACHE:          return UString("Metadata cache");
        case CBFS_FILE_OLD_STAGE:      return UString("Stage (old)");
        case CBFS_FILE_STAGE:          return UString("Stage");
        case CBFS_FILE_PAYLOAD:        return UString("Payload");
        case CBFS_FILE_FIT_PAYLOAD:    return UString("FIT payload");
        case CBFS_FILE_OPTION_ROM:     return UString("Option ROM");
        case CBFS_FILE_BOOT_SPLASH:    return UString("Boot splash");
        case CBFS_FILE_RAW:            return UString("Raw");
        case CBFS_FILE_VSA:            return UString("VSA");
        case CBFS_FILE_MBI:            return UString("MBI");
        case CBFS_FILE_MICROCODE:      return UString("Microcode");
        case CBFS_FILE_INTEL_FIT:      return UString("Intel FIT");
        case CBFS_FILE_FSP:            return UString("FSP");
        case CBFS_FILE_MRC:            return UString("MRC");
        case CBFS_FILE_MMA:            return UString("MMA");
        case CBFS_FILE_EFI:            return UString("EFI");
        case CBFS_FILE_STRUCTURE:      return UString("Structure");
        case CBFS_FILE_AMD_FIRMWARE:   return UString("AMD firmware");
        case CBFS_FILE_CMOS_DEFAULT:   return UString("CMOS default");
        case CBFS_FILE_SPD:            return UString("SPD");
        case CBFS_FILE_MRC_CACHE:      return UString("MRC cache");
        case CBFS_SUBTYPE_CMOS_LAYOUT: return UString("CMOS layout");
        case CBFS_SUBTYPE_EMPTY:       return UString("Empty");
    }
    return UString("Unknown");
}

static UINT8 fileSubtype(const UINT32 type)
{
    if (type == CBFS_FILE_EMPTY)
        return CBFS_SUBTYPE_EMPTY;
    if (type == CBFS_FILE_CMOS_LAYOUT)
        return CBFS_SUBTYPE_CMOS_LAYOUT;
    return type < CBFS_SUBTYPE_UNKNOWN ? (UINT8)type : CBFS_SUBTYPE_UNKNOWN;
}

// The tools that write the file system hold the signature too, so the fields behind it have to make sense
static bool readFile(const ByteReader & reader, const UINT64 offset, CbfsFile & file)
{
    CBFS_FILE_HEADER header;
    if (!reader.read(offset, header)
        || header.Signature != CBFS_FILE_SIGNATURE
        || header.Signature2 != CBFS_FILE_SIGNATURE2)
        return false;
    file.offset = (UINT32)offset;
    file.headerSize = bigEndian32(header.DataOffset);
    file.dataSize = bigEndian32(header.DataSize);
    file.type = bigEndian32(header.Type);
    file.attributesOffset = bigEndian32(header.AttributesOffset);
    if (file.headerSize <= sizeof(header) || !reader.fits(offset, (UINT64)file.headerSize + file.dataSize))
        return false;
    const bool hasAttributes = file.attributesOffset != 0;
    if (hasAttributes && (file.attributesOffset <= sizeof(header) || file.attributesOffset >= file.headerSize))
        return false;

    file.name.clear();
    const UINT32 nameEnd = hasAttributes ? file.attributesOffset : file.headerSize;
    UINT8 c = 0;
    for (UINT32 i = sizeof(header); i < nameEnd && reader.read(offset + i, c) && c != 0; i++) {
        if (c < ' ' || c > '~')
            return false;
        file.name += (char)c;
    }
    return c == 0;
}

// The boundary at or behind the offset, counted from the start of the file system
static UINT64 nextBoundary(const UINT32 start, const UINT32 offset)
{
    const UINT64 size = offset - start;
    return start + (size + CBFS_FILE_ALIGNMENT - 1) / CBFS_FILE_ALIGNMENT * CBFS_FILE_ALIGNMENT;
}

// The files follow each other, each at the next boundary. Nothing tells how many there are, but firmware looks for
// them only in the area of the flash map that they start in. The one behind it can start with files too
static std::vector<CbfsFile> readFiles(const ByteReader & reader, const UINT32 start, const UINT64 areaEnd)
{
    std::vector<CbfsFile> files;
    CbfsFile file;
    UINT64 offset = start;
    while (offset < areaEnd && readFile(reader, offset, file)) {
        files.push_back(file);
        offset = nextBoundary(start, file.end());
    }
    return files;
}

// Where the area of the flash map ends that has an offset in the searched data, from the start of the data on.
// Unpacked data isn't in an area
static UINT64 areaEndIn(const RawAreaSearch & search, const UINT32 offset)
{
    const TreeModel* const model = search.context.model;
    if (!search.index.isValid() || !model->inImage(search.index))
        return UINT64_MAX;
    const UINT64 start = (UINT64)model->base(search.index) + model->headerSize(search.index) + search.dataOffset;
    const UINT64 end = corebootFlashAreaEnd(search.context.flashMapAreas, start + offset);
    return end == UINT64_MAX ? end : end - start;
}

// The blank bytes up to the next boundary belong to the last file, as those between two files to the first one
UINT32 cbfsSize(RawAreaSearch & search, const UINT32 offset)
{
    const UINT64 areaEnd = areaEndIn(search, offset);
    const std::vector<CbfsFile> files = readFiles(search.reader, offset, areaEnd);
    if (files.empty())
        return 0;
    const UINT32 end = files.back().end();
    const UINT64 boundary = std::max<UINT64>(end, std::min(nextBoundary(offset, end), areaEnd));
    const bool blankRest = search.reader.fits(end, boundary - end)
        && isUniformByte(search.data.mid((int)end, (int)(boundary - end)), ERASED_BYTE);
    return blankRest ? (UINT32)(boundary - offset) : end - offset;
}

static UString compressionName(const UINT32 algorithm)
{
    switch (algorithm) {
        case CBFS_COMPRESSION_NONE: return UString("None");
        case CBFS_COMPRESSION_LZMA: return UString("LZMA");
        case CBFS_COMPRESSION_LZ4:  return UString("LZ4");
        case CBFS_COMPRESSION_ZSTD: return UString("Zstandard");
    }
    return usprintf("Unknown (%Xh)", algorithm);
}

static UINT8 packingOf(const UINT32 algorithm)
{
    switch (algorithm) {
        case CBFS_COMPRESSION_NONE: return COMPRESSION_ALGORITHM_NONE;
        case CBFS_COMPRESSION_LZMA: return COMPRESSION_ALGORITHM_LZMA;
        case CBFS_COMPRESSION_LZ4:  return COMPRESSION_ALGORITHM_LZ4;
        case CBFS_COMPRESSION_ZSTD: return COMPRESSION_ALGORITHM_ZSTD;
        default:                    return COMPRESSION_ALGORITHM_UNKNOWN;
    }
}

static UINT64 bigEndian64(const UINT8* high, const UINT8* low)
{
    return (UINT64)bigEndian32(high) << 32 | bigEndian32(low);
}

static void addStageInfo(const UINT64 loadAddress, const UINT64 entryPoint, const UINT32 memorySize,
                         ItemInfo & info)
{
    info.hex("Load address", loadAddress, 8);
    info.hex("Entry point", entryPoint, 8);
    info.size("Memory size", memorySize);
}

namespace {

struct CbfsCompression {
    CbfsCompression() : algorithm(CBFS_COMPRESSION_NONE), unpackedSize(0) { }
    CbfsCompression(const UINT32 packedWith, const UINT32 size) : algorithm(packedWith), unpackedSize(size) { }

    UINT32 algorithm;
    UINT32 unpackedSize; // In a payload and an old stage, where the memory for it can be larger, the size of that
};

// What the attributes of a file say that its item needs after it was made
struct CbfsAttributes {
    CbfsAttributes() : hashOffset(0), hashSize(0), hashResult(IntegrityResults::NotVerified) { }

    ItemInfo info;
    CbfsCompression compression;
    UINT32 hashOffset; // Of the attribute, from the start of the header. Without a hash its size is 0
    UINT32 hashSize;
    UINT8 hashResult;
};

}

static std::string sha256Of(const UByteArray & data)
{
    UINT8 hash[CBFS_HASH_SIZE];
    sha256(data.constData(), (unsigned long)data.size(), hash);
    return std::string(hash, hash + sizeof(hash));
}

static void readHash(const ByteReader & reader, const CbfsFile & file, const UByteArray & body,
                     CbfsAttributes & attributes)
{
    CBFS_HASH_ATTRIBUTE hash;
    std::vector<UINT8> stored;
    const UINT64 offset = (UINT64)file.offset + attributes.hashOffset;
    const bool isSha256 = reader.read(offset, hash)
        && bigEndian32(hash.Algorithm) == CBFS_HASH_SHA256
        && attributes.hashSize >= sizeof(hash) + CBFS_HASH_SIZE
        && reader.readArray(offset + sizeof(hash), CBFS_HASH_SIZE, stored);
    if (!isSha256) {
        attributes.info.notVerified("Data hash", "the algorithm isn't supported");
        return;
    }
    const std::string storedHash(stored.begin(), stored.end());
    const std::string computedHash = sha256Of(body);
    // The build makes the hash of a file that it fills in later while that still holds zeros, and nothing checks
    // it
    const bool isOfZeros =
        storedHash != computedHash && storedHash == sha256Of(UByteArray((int)body.size(), '\0'));
    if (isOfZeros) {
        attributes.info.notVerified("SHA256 data hash", "it is that of zeros");
        return;
    }
    attributes.hashResult = storedHash == computedHash ? IntegrityResults::Valid : IntegrityResults::Invalid;
    attributes.info.hash("SHA256 data hash", storedHash, computedHash);
}

static CbfsAttributes readAttributes(const ByteReader & reader, const CbfsFile & file, const UByteArray & body)
{
    CbfsAttributes attributes;
    UINT32 offset = file.attributesOffset;
    CBFS_ATTRIBUTE common;
    while (offset != 0 && offset < file.headerSize && reader.read((UINT64)file.offset + offset, common)) {
        const UINT32 tag = bigEndian32(common.Tag);
        const UINT32 size = bigEndian32(common.Size);
        // Blank bytes behind the last attribute give no size that fits either
        if (size < sizeof(common) || size > file.headerSize - offset)
            break;

        const UINT64 place = (UINT64)file.offset + offset;
        CBFS_COMPRESSION_ATTRIBUTE compression;
        CBFS_NUMBER_ATTRIBUTE number;
        CBFS_STAGE_ATTRIBUTE stage;
        if (tag == CBFS_ATTRIBUTE_COMPRESSION && size >= sizeof(compression) && reader.read(place, compression)) {
            const UINT32 algorithm = bigEndian32(compression.Algorithm);
            attributes.compression = CbfsCompression(algorithm, bigEndian32(compression.UnpackedSize));
            attributes.info.text("Compression algorithm", compressionName(algorithm));
            if (algorithm != CBFS_COMPRESSION_NONE)
                attributes.info.size("Uncompressed size", attributes.compression.unpackedSize);
        }
        else if (tag == CBFS_ATTRIBUTE_STAGE && size >= sizeof(stage) && reader.read(place, stage)) {
            const UINT64 loadAddress = bigEndian64(stage.LoadAddressHigh, stage.LoadAddressLow);
            addStageInfo(loadAddress, loadAddress + bigEndian32(stage.EntryOffset), bigEndian32(stage.MemorySize),
                         attributes.info);
        }
        else if (tag == CBFS_ATTRIBUTE_POSITION && size >= sizeof(number) && reader.read(place, number))
            attributes.info.hex("Fixed position", bigEndian32(number.Value));
        else if (tag == CBFS_ATTRIBUTE_ALIGNMENT && size >= sizeof(number) && reader.read(place, number))
            attributes.info.hex("Alignment", bigEndian32(number.Value));
        else if (tag == CBFS_ATTRIBUTE_BOOT_BLOCK)
            attributes.info.yesNo("Initial boot block", true);
        // Only the first hash counts for a boot
        else if (tag == CBFS_ATTRIBUTE_HASH && attributes.hashSize != 0)
            attributes.info.notVerified("Data hash", "the file has another one");
        else if (tag == CBFS_ATTRIBUTE_HASH) {
            attributes.hashOffset = offset;
            attributes.hashSize = size;
            readHash(reader, file, body, attributes);
        }
        else if (tag != CBFS_ATTRIBUTE_PADDING)
            attributes.info.hex("Unknown attribute", tag, 8);
        offset += size;
    }
    return attributes;
}

namespace {

// What a stage or a payload holds in front of its code
struct CbfsContents {
    CbfsContents() : headerSize(0) { }

    ItemInfo info;
    UINT32 headerSize;
    CbfsCompression compression;
    std::vector<CBFS_PAYLOAD_SEGMENT> segments; // Those with data, in the order of it
};

}

static void readOldStage(const ByteReader & reader, CbfsContents & contents)
{
    CBFS_OLD_STAGE_HEADER header;
    if (!reader.read(0, header) || header.DataSize != reader.size() - sizeof(header))
        return;
    contents.headerSize = sizeof(header);
    contents.compression = CbfsCompression(header.Compression, header.MemorySize);
    contents.info.text("Compression algorithm", compressionName(header.Compression));
    addStageInfo(header.LoadAddress, header.EntryPoint, header.MemorySize, contents.info);
}

// Segments whose data isn't behind the list in their order aren't taken apart
static void readPayload(const ByteReader & reader, CbfsContents & contents)
{
    std::vector<CBFS_PAYLOAD_SEGMENT> segments;
    CBFS_PAYLOAD_SEGMENT segment;
    UINT32 offset = 0;
    do {
        if (!reader.read(offset, segment))
            return;
        if (bigEndian32(segment.DataSize) != 0)
            segments.push_back(segment);
        offset += sizeof(segment);
    } while (bigEndian32(segment.Type) != CBFS_SEGMENT_ENTRY);

    UINT64 end = offset;
    for (size_t i = 0; i < segments.size(); i++) {
        const UINT32 dataOffset = bigEndian32(segments[i].DataOffset);
        const UINT32 dataSize = bigEndian32(segments[i].DataSize);
        if (dataOffset < end || !reader.fits(dataOffset, dataSize))
            return;
        end = (UINT64)dataOffset + dataSize;
    }
    contents.headerSize = offset;
    contents.segments = segments;
    contents.info.hex("Entry point", bigEndian64(segment.AddressHigh, segment.AddressLow), 8);
}

static void readMasterHeader(const ByteReader & reader, CbfsContents & contents)
{
    CBFS_MASTER_HEADER header;
    if (!reader.read(0, header) || bigEndian32(header.Signature) != CBFS_MASTER_HEADER_SIGNATURE)
        return;
    const UINT32 architecture = bigEndian32(header.Architecture);
    contents.info.hex("Version", bigEndian32(header.Version));
    contents.info.size("Flash size", bigEndian32(header.FlashSize));
    contents.info.size("Boot block size", bigEndian32(header.BootBlockSize));
    contents.info.size("Alignment", bigEndian32(header.Alignment));
    contents.info.hex("Files offset", bigEndian32(header.FilesOffset));
    if (architecture == CBFS_ARCHITECTURE_NOT_SET)
        contents.info.text("Architecture", "not set");
    else
        contents.info.hex("Architecture", architecture);
}

static CbfsContents readContents(const UINT32 type, const UByteArray & body)
{
    const ByteReader reader(body);
    CbfsContents contents;
    if (type == CBFS_FILE_OLD_STAGE)
        readOldStage(reader, contents);
    else if (type == CBFS_FILE_PAYLOAD)
        readPayload(reader, contents);
    else if (type == CBFS_FILE_MASTER_HEADER)
        readMasterHeader(reader, contents);
    return contents;
}

// An LZMA stream gives the size it unpacks to, or 0 is returned when that is too large to be true. An LZ4 stream
// gives none, so it may reach the size the file system has for it. A Zstandard stream may reach the lower one of
// what both state
static UINT64 expectedSize(const UByteArray & stream, const CbfsCompression & compression)
{
    if (compression.algorithm == CBFS_COMPRESSION_LZ4)
        return std::min((UINT64)compression.unpackedSize, (UINT64)stream.size() * LZ4_MAX_RATIO);
    if (compression.algorithm == CBFS_COMPRESSION_ZSTD)
        return std::min((UINT64)compression.unpackedSize, zstdSizeLimit(stream));
    UINT64 size = 0;
    (void)ByteReader(stream).read(LZMA_UNPACKED_SIZE_OFFSET, size);
    return size <= maxDecompressedSize(stream.size()) ? size : 0;
}

static bool unpackData(const UByteArray & stream, const UINT32 algorithm, const UINT64 maxSize,
                       UByteArray & unpacked)
{
    if (algorithm == CBFS_COMPRESSION_LZ4)
        return lz4Decompress(stream, (UINT32)maxSize, unpacked) && !unpacked.isEmpty();
    if (algorithm == CBFS_COMPRESSION_ZSTD)
        return zstdDecompress(stream, (UINT32)maxSize, unpacked) && !unpacked.isEmpty();
    UINT8 lzmaAlgorithm = COMPRESSION_ALGORITHM_UNKNOWN;
    UINT32 dictionarySize = 0;
    const USTATUS result = decompress(stream, EFI_CUSTOMIZED_COMPRESSION, lzmaAlgorithm, dictionarySize, unpacked);
    return result == U_SUCCESS && !unpacked.isEmpty();
}

// Firmware skips the checksum, so data with a wrong one are used, but a change of them by hand shows in it
static void verifyLz4Header(ParserContext & context, const UModelIndex & index, const UByteArray & stream)
{
    LZ4_FRAME_HEADER header = { };
    if (!ByteReader(stream).read(0, header) || header.Signature != LZ4_FRAME_SIGNATURE)
        return;
    if (header.Flags != LZ4_FRAME_FLAGS && header.Flags != LZ4_FRAME_FLAGS_INDEPENDENT_BLOCKS)
        return;
    const UINT8 checksum = lz4HeaderChecksum(header);
    ItemInfo info;
    info.checksum("LZ4 header checksum", header.Checksum, checksum, 2);
    context.model->addInfoLine(index, info.lines());
    if (header.Checksum != checksum)
        context.msgWarning(CbfsMessages::Lz4ChecksumInvalid, UString("Checksum of the LZ4 header is invalid"),
                           index);
}

// Searches the data of an item for known ones, and unpacks it first
static void parseData(ParserContext & context, const UModelIndex & index, const CbfsCompression & compression)
{
    const UINT8 packing = packingOf(compression.algorithm);
    context.model->setPacking(index, packing);
    if (compression.algorithm == CBFS_COMPRESSION_NONE)
        (void)parseRawArea(context, index);
    if (compression.algorithm == CBFS_COMPRESSION_NONE || compression.algorithm > CBFS_COMPRESSION_ZSTD)
        return;

    const UByteArray stream = context.model->body(index);
    if (compression.algorithm == CBFS_COMPRESSION_LZ4)
        verifyLz4Header(context, index, stream);
    const UINT64 size = expectedSize(stream, compression);
    if (!context.mayUnpack(index, size))
        return;
    UByteArray unpacked;
    if (!unpackData(stream, compression.algorithm, size, unpacked)) {
        context.msgError(CbfsMessages::UnpackFailed, context.model->name(index) + UString(" can't be unpacked"),
                         index);
        return;
    }
    context.setUnpackedData(index, unpacked, packing);
    context.searchUnpackedData(index);
}

static UINT8 segmentSubtype(const UINT32 type)
{
    if (type == CBFS_SEGMENT_CODE)
        return Subtypes::CodeCbfsPayloadSegment;
    if (type == CBFS_SEGMENT_DATA)
        return Subtypes::DataCbfsPayloadSegment;
    return Subtypes::UnknownCbfsPayloadSegment;
}

static void addSegments(ParserContext & context, const UByteArray & body, const CbfsContents & contents,
                        const UINT32 bodyOffset, const UModelIndex & file)
{
    TreeModel* model = context.model;
    // Each can have a padding in front of it
    if (!context.hasRoomForItems(contents.segments.size() * 2, file))
        return;
    UINT32 end = contents.headerSize;
    for (size_t i = 0; i < contents.segments.size(); i++) {
        const CBFS_PAYLOAD_SEGMENT & segment = contents.segments[i];
        const UINT32 offset = bigEndian32(segment.DataOffset);
        const UINT32 size = bigEndian32(segment.DataSize);
        const UINT32 type = bigEndian32(segment.Type);
        const CbfsCompression compression(bigEndian32(segment.Compression), bigEndian32(segment.MemorySize));
        if (offset > end)
            addPadding(model, bodyOffset + end, body.mid((int)end, (int)(offset - end)), file);

        ItemInfo info;
        info.hex("Segment type", type, 8);
        info.text("Compression algorithm", compressionName(compression.algorithm));
        info.hex("Load address", bigEndian64(segment.AddressHigh, segment.AddressLow), 8);
        info.size("Memory size", compression.unpackedSize);
        const UModelIndex index = model->addItem(
            bodyOffset + offset, Types::CbfsPayloadSegment, segmentSubtype(type), UString("CBFS payload segment"),
            UString(), info.toString(), UByteArray(), body.mid((int)offset, (int)size), UByteArray(), file);
        parseData(context, index, compression);
        end = offset + size;
    }
    if (end < (UINT32)body.size())
        addPadding(model, bodyOffset + end, body.mid((int)end), file);
}

static UModelIndex addFile(ParserContext & context, const UByteArray & data, const CbfsFile & file,
                           const UINT32 fullSize, const UModelIndex & parent, const bool withoutData)
{
    TreeModel* model = context.model;
    const UByteArray body = data.mid((int)(file.offset + file.headerSize), (int)file.dataSize);
    const CbfsAttributes attributes = readAttributes(ByteReader(data), file, body);
    CbfsCompression compression = attributes.compression;
    CbfsContents contents;
    if (compression.algorithm == CBFS_COMPRESSION_NONE) {
        contents = readContents(file.type, body);
        compression = contents.compression;
    }

    const UString name(file.name.c_str());
    ItemInfo info;
    if (!file.name.empty())
        info.text("File name", name);
    info.hex("File type", file.type, 2);
    info.add(attributes.info);
    info.add(contents.info);
    const UINT32 headerSize = file.headerSize + contents.headerSize;
    const UModelIndex index = model->addItem(
        file.offset, Types::CbfsFile, fileSubtype(file.type), UString("CBFS file"), name, info.toString(),
        data.mid((int)file.offset, (int)headerSize), body.mid((int)contents.headerSize),
        data.mid((int)file.end(), (int)(fullSize - file.headerSize - file.dataSize)), parent);

    if (attributes.hashSize > 0) {
        const ItemProtection protection = { IntegrityMechanisms::CbfsFileHash,
                                            TCG_HASH_ALGORITHM_ID_SHA256,
                                            attributes.hashResult,
                                            { file.headerSize, file.dataSize },
                                            { attributes.hashOffset, attributes.hashSize } };
        const UINT32 lastGroup = context.integrityGroups;
        context.addOwnProtection(index, protection);
        // A hash of no data and one in unpacked data have no records
        const bool isRecorded = context.integrityGroups != lastGroup;
        if (isRecorded && attributes.hashResult != IntegrityResults::NotVerified)
            context.addStoredHash(index, context.integrityGroups, TCG_HASH_ALGORITHM_ID_SHA256,
                                  attributes.hashOffset + (UINT32)sizeof(CBFS_HASH_ATTRIBUTE),
                                  StoredHashForms::CbfsData);
        if (attributes.hashResult == IntegrityResults::Invalid)
            context.msgError(CbfsMessages::FileHashInvalid, UString("Hash of the CBFS file is invalid"), index);
    }
    if (withoutData)
        return index;
    if (contents.segments.empty())
        parseData(context, index, compression);
    else
        addSegments(context, body, contents, file.headerSize, index);
    return index;
}

// A boot block ends at 4 GB, and the address in its last bytes is that of the master header. Where it leads there,
// the block tells the addresses of the image, if nothing lies between it and the end of the BIOS region. Elsewhere
// another program loads the block, so it tells nothing about the flash
static void parseBootBlock(ParserContext & context, const ByteReader & reader, const UModelIndex & block)
{
    TreeModel* model = context.model;
    X86_RESET_VECTOR_DATA resetData;
    if (model->bodySize(block) < sizeof(resetData) || !reader.read(reader.size() - sizeof(resetData), resetData))
        return;
    const UINT32 address = resetData.BootFvBaseAddress;
    const UINT64 distance = 0x100000000ULL - address;
    CBFS_MASTER_HEADER header;
    if (distance > reader.size()
        || !reader.read(reader.size() - distance, header)
        || bigEndian32(header.Signature) != CBFS_MASTER_HEADER_SIGNATURE)
        return;

    ItemInfo info;
    const char* reset = reinterpret_cast<const char*>(resetData.ResetVector);
    info.text("Reset vector", spacedHexBytes(UByteArray(reset, sizeof(resetData.ResetVector))));
    info.hex("Master header address", address, 8);
    model->addInfo(block, info.toString());
    const UModelIndex area = model->parent(model->parent(block));
    const UINT64 areaEnd = (UINT64)model->base(area) + model->headerSize(area) + model->bodySize(area);
    if (!model->compressed(block) && (UINT64)model->base(block) + model->fullSize(block) == areaEnd)
        context.imageState.bootBlock = block;
}

static bool endsBefore(const CbfsFile & file, const UINT64 end)
{
    return file.end() < end;
}

bool findCbfsFilesAround(const UByteArray & system, const ByteRanges & ranges, std::set<UINT32> & files)
{
    const std::vector<CbfsFile> all = readFiles(ByteReader(system), 0, UINT64_MAX);
    for (size_t r = 0; r < ranges.size(); r++) {
        const UINT64 start = ranges[r].first;
        const UINT64 end = ranges[r].second;
        if (start >= (UINT64)system.size() || end == 0)
            continue;
        const size_t i = (size_t)(std::lower_bound(all.begin(), all.end(), end, endsBefore) - all.begin());
        if (i == all.size() || start < (UINT64)all[i].offset + all[i].headerSize)
            return false;
        if (files.count(all[i].offset) != 0)
            continue;
        const UByteArray file = system.mid((int)all[i].offset, (int)(all[i].headerSize + all[i].dataSize));
        const CbfsContents contents = readContents(all[i].type, file.mid((int)all[i].headerSize));
        if (isPackedCbfsFile(file) || contents.headerSize != 0)
            return false;
        files.insert(all[i].offset);
    }
    return true;
}

std::vector<UModelIndex> parseCbfsAround(ParserContext & context, const UByteArray & data,
                                         const UINT32 localOffset, const UModelIndex & parent,
                                         const std::set<UINT32> & files)
{
    std::vector<UModelIndex> found;
    const std::vector<CbfsFile> all = readFiles(ByteReader(data), 0, UINT64_MAX);
    if (all.empty())
        return found;

    ItemInfo info;
    info.number("File count", all.size());
    const UModelIndex index =
        context.model->addItem(localOffset, Types::CbfsFileSystem, 0, UString("CBFS"), UString(), info.toString(),
                               UByteArray(), data, UByteArray(), parent);
    if (context.model->inImage(index)) {
        UINT32 areaEnd = 0;
        context.model->setText(index, context.flashAreaAt(context.model->base(index), areaEnd));
        context.verifyLater(ItemLists::CbfsFileSystems, index);
    }
    if (!context.hasRoomForItems(all.size(), index))
        return found;
    for (size_t i = 0; i < all.size(); i++) {
        const UINT32 next = i + 1 < all.size() ? all[i + 1].offset : (UINT32)data.size();
        const bool withoutData = files.count(all[i].offset) != 0;
        const UModelIndex file = addFile(context, data, all[i], next - all[i].offset, index, withoutData);
        if (withoutData)
            found.push_back(file);
    }
    if (all.back().type == CBFS_FILE_BOOT_BLOCK)
        parseBootBlock(context, ByteReader(data), context.model->index((int)all.size() - 1, 0, index));
    return found;
}

USTATUS parseCbfs(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                  const UModelIndex & parent)
{
    if (readFiles(ByteReader(data), 0, UINT64_MAX).empty())
        return U_INVALID_PARAMETER;
    (void)parseCbfsAround(context, data, localOffset, parent, std::set<UINT32>());
    return U_SUCCESS;
}

static ByteRanges headerRanges(const UByteArray & image, const std::vector<FlashMapArea> & areas,
                               const UINT32 start)
{
    ByteRanges ranges;
    const std::vector<CbfsFile> files = readFiles(ByteReader(image), start, corebootFlashAreaEnd(areas, start));
    for (size_t i = 0; i < files.size(); i++) {
        const UINT64 offset = files[i].offset;
        if (files[i].type != CBFS_FILE_EMPTY && files[i].type != CBFS_FILE_DELETED)
            ranges.push_back(std::make_pair(offset, offset + files[i].headerSize));
    }
    return ranges;
}

ByteRanges cbfsHeaderRanges(const UByteArray & image, const UINT32 start)
{
    return headerRanges(image, corebootFlashAreas(image), start);
}

namespace {

struct CbfsHeaders {
    UModelIndex item; // Of the file system, or of its part that starts with these files
    ByteRanges ranges;
    std::string hash;
};

}

// The hash is mostly that of the files which no update changes, so these come first
static std::vector<UModelIndex> systemsByUse(const ParserContext & context, const std::vector<UModelIndex> & items)
{
    std::vector<UModelIndex> first;
    std::vector<UModelIndex> others;
    for (size_t i = 0; i < items.size(); i++) {
        if (context.model->text(items[i]) == UString("COREBOOT"))
            first.push_back(items[i]);
        else
            others.push_back(items[i]);
    }
    first.insert(first.end(), others.begin(), others.end());
    return first;
}

static std::vector<CbfsHeaders> readAllHeaders(ParserContext & context)
{
    const std::vector<UModelIndex> items =
        systemsByUse(context, context.itemsToVerify[ItemLists::CbfsFileSystems]);
    std::vector<CbfsHeaders> all;
    for (size_t i = 0; i < items.size() && i < MAX_VERIFIED_ITEMS; i++) {
        CbfsHeaders headers;
        headers.item = items[i];
        headers.ranges = headerRanges(context.openedImage, context.flashMapAreas, context.model->base(items[i]));
        UByteArray data;
        for (size_t k = 0; k < headers.ranges.size(); k++) {
            const UINT64 start = headers.ranges[k].first;
            data += context.openedImage.mid((int)start, (int)(headers.ranges[k].second - start));
        }
        const UByteArray hash = hashOf(TCG_HASH_ALGORITHM_ID_SHA256, data);
        headers.hash.assign(hash.constData(), (size_t)hash.size());
        if (!headers.ranges.empty())
            all.push_back(headers);
    }
    return all;
}

// The file system a hash fits. One that fits none is for the files that no update changes, or for those around it
static const CbfsHeaders & headersOf(const ParserContext & context, const UModelIndex & holder,
                                     const std::string & stored, const std::vector<CbfsHeaders> & all)
{
    for (size_t i = 0; i < all.size(); i++) {
        if (all[i].hash == stored)
            return all[i];
    }
    const UModelIndex around = context.model->findParentOfType(holder, Types::CbfsFileSystem);
    if (context.model->text(all[0].item) == UString("COREBOOT") || !around.isValid())
        return all[0];
    for (size_t i = 0; i < all.size(); i++) {
        if (all[i].item == around)
            return all[i];
    }
    return all[0];
}

// The hash is that of the map it fits, and one that fits none is that of the first. Without a hash, all bytes in
// its place are the same
static void verifyFlashMapHash(ParserContext & context, const UModelIndex & holder, const UINT32 hashOffset,
                               const ByteRanges & maps)
{
    TreeModel* model = context.model;
    const UINT64 place = (UINT64)model->base(holder) + hashOffset;
    const UByteArray stored = context.openedImage.mid((int)place, CBFS_HASH_SIZE);
    const bool fits = (UINT64)hashOffset + CBFS_HASH_SIZE <= model->fullSize(holder);
    if (maps.empty() || !fits || isUniformByte(stored, (UINT8)stored.at(0)))
        return;
    std::pair<UINT64, UINT64> map;
    UByteArray calculated;
    for (size_t i = 0; i < maps.size() && calculated != stored; i++) {
        const UByteArray data = context.openedImage.mid((int)maps[i].first, (int)(maps[i].second - maps[i].first));
        const UByteArray hash = hashOf(TCG_HASH_ALGORITHM_ID_SHA256, data);
        if (i == 0 || hash == stored) {
            map = maps[i];
            calculated = hash;
        }
    }
    ItemInfo info;
    info.hash("SHA256 flash map hash", byteString(stored), byteString(calculated));
    model->addInfoLine(holder, info.toString());
    const UINT8 result = integrityResultOf(stored == calculated);
    context.integrityGroups++;
    context.addIntegrity(holder, IntegrityMechanisms::FlashMapHash, TCG_HASH_ALGORITHM_ID_SHA256, result,
                         context.integrityGroups, (UINT32)map.first, (UINT32)(map.second - map.first));
    context.addStoredHash(holder, context.integrityGroups, TCG_HASH_ALGORITHM_ID_SHA256, hashOffset);
    if (result == IntegrityResults::Invalid)
        context.msgError(CbfsMessages::FlashMapHashInvalid, UString("Hash of the flash map is invalid"), holder);
}

static const char* const headersHashLabel = "CBFS headers hash";

static void verifyHeadersHash(ParserContext & context, const UINT32 place, const std::vector<CbfsHeaders> & all,
                              const bool isAllRead, const ByteRanges & maps)
{
    TreeModel* model = context.model;
    const ByteReader reader(context.openedImage);
    CBFS_HEADERS_HASH start;
    std::vector<UINT8> bytes;
    UINT32 offset = 0;
    const UModelIndex holder = model->findByBase(place, UModelIndex(), &offset);
    const UINT32 hashOffset = offset + (UINT32)sizeof(start);
    const bool fits = holder.isValid()
        && (UINT64)hashOffset + CBFS_HASH_SIZE <= model->fullSize(holder)
        && reader.read(place, start)
        && reader.readArray((UINT64)place + sizeof(start), CBFS_HASH_SIZE, bytes);
    if (!fits)
        return;
    ItemInfo info;
    if (bigEndian32(start.Algorithm) != CBFS_HASH_SHA256) {
        info.notVerified(headersHashLabel, "the algorithm isn't supported");
        model->addInfoLine(holder, info.toString());
        return;
    }
    const std::string stored(bytes.begin(), bytes.end());
    const CbfsHeaders & headers = headersOf(context, holder, stored, all);
    if (headers.hash != stored && !isAllRead) {
        info.notVerified(headersHashLabel, "the image has too many file systems");
        model->addInfoLine(holder, info.toString());
        return;
    }
    info.hash("SHA256 CBFS headers hash", stored, headers.hash);
    model->addInfoLine(holder, info.toString());
    context.integrityGroups++;
    const UINT8 result = integrityResultOf(stored == headers.hash);
    for (size_t i = 0; i < headers.ranges.size(); i++) {
        const UINT64 rangeStart = headers.ranges[i].first;
        context.addIntegrity(holder, IntegrityMechanisms::CbfsHeadersHash, TCG_HASH_ALGORITHM_ID_SHA256, result,
                             context.integrityGroups, (UINT32)rangeStart,
                             (UINT32)(headers.ranges[i].second - rangeStart));
    }
    context.addStoredHash(holder, context.integrityGroups, TCG_HASH_ALGORITHM_ID_SHA256, hashOffset,
                          StoredHashForms::CbfsHeaders);
    if (result == IntegrityResults::Invalid)
        context.msgError(CbfsMessages::HeadersHashInvalid, UString("Hash of the CBFS headers is invalid"), holder);
    verifyFlashMapHash(context, holder, hashOffset + CBFS_HASH_SIZE, maps);
}

void verifyCbfsHeaders(ParserContext & context)
{
    const std::vector<CbfsHeaders> all = readAllHeaders(context);
    if (all.empty())
        return;
    const bool isAllRead = context.itemsToVerify[ItemLists::CbfsFileSystems].size() <= MAX_VERIFIED_ITEMS;
    const UByteArray signature(CBFS_HEADERS_HASH_SIGNATURE, (int)sizeof(CBFS_HEADERS_HASH().Signature));
    int place = context.openedImage.indexOf(signature);
    ByteRanges maps;
    if (place >= 0)
        maps = corebootFlashMaps(context.openedImage);
    for (int i = 0; place >= 0 && i < MAX_VERIFIED_ITEMS; i++) {
        verifyHeadersHash(context, (UINT32)place, all, isAllRead, maps);
        place = context.openedImage.indexOf(signature, place + signature.size());
    }
    // An item can hold many of the rest, so only the first of them is told
    if (place >= 0) {
        ItemInfo info;
        info.notVerified(headersHashLabel, "the image has too many of them");
        context.model->addInfoLine(context.model->findByBase((UINT32)place), info.lines());
    }
}

UINT32 cbfsAttributeOffset(const UByteArray & file, const UINT32 tag)
{
    const ByteReader reader(file);
    CBFS_FILE_HEADER header;
    CBFS_ATTRIBUTE attribute;
    if (!reader.read(0, header))
        return 0;
    const UINT32 end = bigEndian32(header.DataOffset);
    UINT32 offset = bigEndian32(header.AttributesOffset);
    while (offset != 0 && offset < end && reader.read(offset, attribute)) {
        const UINT32 size = bigEndian32(attribute.Size);
        if (size < sizeof(attribute) || size > end - offset)
            return 0;
        if (bigEndian32(attribute.Tag) == tag)
            return offset;
        offset += size;
    }
    return 0;
}

static UINT8 algorithmOf(const UINT32 compression)
{
    switch (compression) {
        case CBFS_COMPRESSION_NONE: return COMPRESSION_ALGORITHM_NONE;
        case CBFS_COMPRESSION_LZMA: return COMPRESSION_ALGORITHM_LZMA;
        case CBFS_COMPRESSION_LZ4:  return COMPRESSION_ALGORITHM_LZ4;
        case CBFS_COMPRESSION_ZSTD: return COMPRESSION_ALGORITHM_ZSTD;
    }
    return COMPRESSION_ALGORITHM_UNKNOWN;
}

// Reads the entry in the list of a payload that leads to a segment
static bool readSegmentOf(const TreeModel* model, const UModelIndex & index, CBFS_PAYLOAD_SEGMENT & segment)
{
    const UModelIndex file = model->parent(index);
    const UByteArray headerBytes = model->header(file);
    const ByteReader reader(headerBytes);
    CBFS_FILE_HEADER header;
    if (!reader.read(0, header))
        return false;
    const UINT32 list = bigEndian32(header.DataOffset);
    const UINT32 place = model->offset(index) - list;
    for (UINT32 offset = list; reader.read(offset, segment); offset += sizeof(segment)) {
        if (bigEndian32(segment.DataSize) != 0 && bigEndian32(segment.DataOffset) == place)
            return true;
    }
    return false;
}

// The header of an old stage is in that of its item, unless it makes no sense
static bool readOldStage(const UByteArray & file, CBFS_OLD_STAGE_HEADER & stage)
{
    const ByteReader reader(file);
    CBFS_FILE_HEADER header;
    return reader.read(0, header)
        && bigEndian32(header.Type) == CBFS_FILE_OLD_STAGE
        && reader.read(bigEndian32(header.DataOffset), stage);
}

// How the data behind the header of a file are packed
static UINT8 compressionIn(const UByteArray & header)
{
    CBFS_COMPRESSION_ATTRIBUTE compression;
    const UINT32 offset = cbfsAttributeOffset(header, CBFS_ATTRIBUTE_COMPRESSION);
    if (offset != 0
        && ByteReader(header).read(offset, compression)
        && bigEndian32(compression.Algorithm) != CBFS_COMPRESSION_NONE)
        return algorithmOf(bigEndian32(compression.Algorithm));
    CBFS_OLD_STAGE_HEADER stage;
    return readOldStage(header, stage) ? algorithmOf(stage.Compression) : COMPRESSION_ALGORITHM_NONE;
}

static UINT32 memorySizeIn(const UByteArray & header)
{
    CBFS_STAGE_ATTRIBUTE stage;
    const UINT32 offset = cbfsAttributeOffset(header, CBFS_ATTRIBUTE_STAGE);
    if (offset != 0 && ByteReader(header).read(offset, stage))
        return bigEndian32(stage.MemorySize);
    CBFS_OLD_STAGE_HEADER oldStage;
    return readOldStage(header, oldStage) ? (UINT32)oldStage.MemorySize : UINT32_MAX;
}

UINT8 cbfsCompressionOf(const TreeModel* model, const UModelIndex & index)
{
    if (model->type(index) != Types::CbfsPayloadSegment)
        return compressionIn(model->header(index));
    CBFS_PAYLOAD_SEGMENT segment;
    if (!readSegmentOf(model, index, segment))
        return COMPRESSION_ALGORITHM_UNKNOWN;
    return algorithmOf(bigEndian32(segment.Compression));
}

UINT32 cbfsMemorySizeOf(const TreeModel* model, const UModelIndex & index)
{
    if (model->type(index) != Types::CbfsPayloadSegment)
        return memorySizeIn(model->header(index));
    CBFS_PAYLOAD_SEGMENT segment;
    return readSegmentOf(model, index, segment) ? bigEndian32(segment.MemorySize) : UINT32_MAX;
}

CbfsStream cbfsStreamLike(const TreeModel* model, const UModelIndex & index, const UByteArray & data)
{
    CbfsStream stream = { data, cbfsCompressionOf(model, index), cbfsMemorySizeOf(model, index), false };
    stream.isStage = model->type(index) == Types::CbfsFile && stream.memorySize != UINT32_MAX;
    return stream;
}

std::vector<CbfsStream> cbfsStreamsOf(const UByteArray & file)
{
    std::vector<CbfsStream> streams;
    CBFS_FILE_HEADER header;
    if (!ByteReader(file).read(0, header))
        return streams;
    const UByteArray data = file.mid((int)bigEndian32(header.DataOffset));
    CbfsStream whole = { data, compressionIn(file), memorySizeIn(file), false };
    whole.isStage = whole.memorySize != UINT32_MAX;
    CBFS_OLD_STAGE_HEADER stage;
    if (readOldStage(file, stage))
        whole.bytes = data.mid((int)sizeof(stage)).left((int)std::min((UINT32)stage.DataSize, (UINT32)INT32_MAX));
    const bool isList =
        bigEndian32(header.Type) == CBFS_FILE_PAYLOAD && whole.algorithm == COMPRESSION_ALGORITHM_NONE;
    if (!isList)
        return std::vector<CbfsStream>(1, whole);
    const ByteReader reader(data);
    CBFS_PAYLOAD_SEGMENT segment;
    for (UINT64 offset = 0; reader.read(offset, segment) && bigEndian32(segment.Type) != CBFS_SEGMENT_ENTRY;
         offset += sizeof(segment)) {
        const UINT32 start = bigEndian32(segment.DataOffset);
        const UINT32 size = bigEndian32(segment.DataSize);
        if (size == 0 || !reader.fits(start, size))
            continue;
        const CbfsStream part = { data.mid((int)start, (int)size), algorithmOf(bigEndian32(segment.Compression)),
                                  bigEndian32(segment.MemorySize), false };
        streams.push_back(part);
    }
    return streams;
}

static void putBigEndian(UByteArray & bytes, const size_t offset, const UINT32 value)
{
    static const UINT32 BITS_PER_BYTE = 8;
    char* const place = bytes.data() + offset;
    for (UINT32 i = 0; i < sizeof(value); i++)
        place[i] = (char)(UINT8)(value >> (BITS_PER_BYTE * (sizeof(value) - 1 - i)));
}

UByteArray cbfsPayloadHeader(const UByteArray & header, const std::vector<std::pair<UINT32, UINT32>> & places)
{
    UByteArray changed = header;
    const ByteReader reader(header);
    CBFS_FILE_HEADER file;
    CBFS_PAYLOAD_SEGMENT segment;
    if (!reader.read(0, file))
        return changed;
    size_t next = 0;
    for (UINT32 offset = bigEndian32(file.DataOffset); next < places.size() && reader.read(offset, segment);
         offset += sizeof(segment)) {
        if (bigEndian32(segment.DataSize) == 0)
            continue;
        putBigEndian(changed, offset + offsetof(CBFS_PAYLOAD_SEGMENT, DataOffset), places[next].first);
        putBigEndian(changed, offset + offsetof(CBFS_PAYLOAD_SEGMENT, DataSize), places[next].second);
        next++;
    }
    return changed;
}

bool holdsCbfsSegments(const TreeModel* model, const UModelIndex & index)
{
    for (int i = 0; model->type(index) == Types::CbfsFile && i < model->rowCount(index); i++) {
        if (model->type(model->index(i, 0, index)) == Types::CbfsPayloadSegment)
            return true;
    }
    return false;
}

bool unpackCbfsData(const UByteArray & data, const UINT8 algorithm, UByteArray & unpacked)
{
    unpacked = data;
    if (algorithm == COMPRESSION_ALGORITHM_NONE)
        return true;
    const UINT64 mostData = std::min((UINT64)data.size() * LZ4_MAX_RATIO, (UINT64)INT32_MAX);
    if (algorithm == COMPRESSION_ALGORITHM_LZ4)
        return unpackData(data, CBFS_COMPRESSION_LZ4, mostData, unpacked);
    if (algorithm == COMPRESSION_ALGORITHM_ZSTD)
        return unpackData(data, CBFS_COMPRESSION_ZSTD, zstdSizeLimit(data), unpacked);
    return algorithm == COMPRESSION_ALGORITHM_LZMA && unpackData(data, CBFS_COMPRESSION_LZMA, 0, unpacked);
}

UINT32 cbfsDataOffset(const UByteArray & file)
{
    CBFS_FILE_HEADER header;
    return ByteReader(file).read(0, header) ? bigEndian32(header.DataOffset) : 0;
}

UINT32 cbfsDataEnd(const UByteArray & file)
{
    const UINT32 size = (UINT32)file.size();
    CBFS_FILE_HEADER header;
    if (!ByteReader(file).read(0, header))
        return size;
    const UINT64 end = (UINT64)bigEndian32(header.DataOffset) + bigEndian32(header.DataSize);
    return end <= size && size - end < CBFS_FILE_ALIGNMENT ? (UINT32)end : size;
}

static void collectSystems(const TreeModel* model, const UModelIndex & index, std::vector<UModelIndex> & systems)
{
    if (!model->inImage(index))
        return;
    if (model->type(index) == Types::CbfsFileSystem)
        systems.push_back(index);
    for (int i = 0; i < model->rowCount(index); i++)
        collectSystems(model, model->index(i, 0, index), systems);
}

namespace {

// All files of a CBFS, also those between its parts
struct CbfsWalk {
    std::vector<CbfsFile> files;
    std::vector<UModelIndex> systems; // Those in the image with the name of the same area
};

}

// The files of the first part lead to all others
static CbfsWalk walkAround(const TreeModel* model, const UModelIndex & system)
{
    CbfsWalk walk;
    if (!model->inImage(system)) {
        const UByteArray body = model->body(system);
        walk.files = readFiles(ByteReader(body), 0, UINT64_MAX);
        return walk;
    }
    std::vector<UModelIndex> all;
    collectSystems(model, model->index(0, 0), all);
    for (size_t i = 0; i < all.size(); i++) {
        if (model->text(all[i]) == model->text(system))
            walk.systems.push_back(all[i]);
    }
    const UByteArray image = model->full(model->index(0, 0));
    const std::vector<FlashMapArea> areas = corebootFlashAreas(image);
    const UINT32 base = model->base(system);
    for (size_t i = 0; i < walk.systems.size() && model->base(walk.systems[i]) <= base; i++) {
        const UINT32 start = model->base(walk.systems[i]);
        walk.files = readFiles(ByteReader(image), start, corebootFlashAreaEnd(areas, start));
        for (size_t k = 0; k < walk.files.size(); k++) {
            if (walk.files[k].offset == base)
                return walk;
        }
    }
    return walk;
}

bool findCbfsWithHeaders(const TreeModel* model, const ByteRanges & headers, UINT32 & start)
{
    std::vector<UModelIndex> systems;
    collectSystems(model, model->index(0, 0), systems);
    const UByteArray image = model->full(model->index(0, 0));
    const std::vector<FlashMapArea> areas = corebootFlashAreas(image);
    for (size_t i = 0; i < systems.size(); i++) {
        start = model->base(systems[i]);
        if (headerRanges(image, areas, start) == headers)
            return true;
    }
    return false;
}

std::vector<UModelIndex> cbfsPartsOf(const TreeModel* model, const UModelIndex & system)
{
    const CbfsWalk walk = walkAround(model, system);
    std::vector<UModelIndex> parts;
    for (size_t i = 0; i < walk.systems.size(); i++) {
        const UModelIndex & other = walk.systems[i];
        bool isReached = false;
        for (size_t k = 0; k < walk.files.size(); k++)
            isReached = isReached || walk.files[k].offset == model->base(other);
        if (isReached && model->parent(other) == model->parent(system))
            parts.push_back(other);
    }
    if (parts.empty())
        parts.push_back(system);
    return parts;
}

bool hasCbfsNamesake(const TreeModel* model, const UModelIndex & file, const UString & name)
{
    const UModelIndex system = model->parent(file);
    const CbfsWalk walk = walkAround(model, system);
    UINT32 offset = model->offset(file);
    if (model->inImage(system))
        offset = model->base(file);
    for (size_t i = 0; i < walk.files.size(); i++) {
        if (walk.files[i].offset != offset && UString(walk.files[i].name.c_str()) == name)
            return true;
    }
    return false;
}

UString cbfsFileName(const UByteArray & file)
{
    CbfsFile found;
    return readFile(ByteReader(file), 0, found) ? UString(found.name.c_str()) : UString();
}

bool isWholeCbfsFile(const UByteArray & data)
{
    CbfsFile found;
    return readFile(ByteReader(data), 0, found) && (UINT32)data.size() - found.end() < CBFS_FILE_ALIGNMENT;
}

bool hasCbfsPlace(const UByteArray & file)
{
    return cbfsAttributeOffset(file, CBFS_ATTRIBUTE_POSITION) != 0
        || cbfsAttributeOffset(file, CBFS_ATTRIBUTE_ALIGNMENT) != 0
        || cbfsAttributeOffset(file, CBFS_ATTRIBUTE_PADDING) != 0;
}

bool isPackedCbfsFile(const UByteArray & file)
{
    const std::vector<CbfsStream> streams = cbfsStreamsOf(file);
    for (size_t i = 0; i < streams.size(); i++) {
        if (streams[i].algorithm != COMPRESSION_ALGORITHM_NONE)
            return true;
    }
    return false;
}

UByteArray emptyCbfsFile(const UINT32 size)
{
    static const UINT32 HEADER_SIZE = CBFS_EMPTY_FILE_SIZE;
    UByteArray file((int)size, (char)ERASED_BYTE);
    CBFS_FILE_HEADER header = { };
    header.Signature = CBFS_FILE_SIGNATURE;
    header.Signature2 = CBFS_FILE_SIGNATURE2;
    UByteArray bytes(reinterpret_cast<const char*>(&header), (int)sizeof(header));
    putBigEndian(bytes, offsetof(CBFS_FILE_HEADER, DataSize), size - HEADER_SIZE);
    putBigEndian(bytes, offsetof(CBFS_FILE_HEADER, Type), CBFS_FILE_EMPTY);
    putBigEndian(bytes, offsetof(CBFS_FILE_HEADER, DataOffset), HEADER_SIZE);
    bytes += UByteArray((int)(HEADER_SIZE - sizeof(header)), '\0'); // Its name
    return bytes + file.mid((int)HEADER_SIZE);
}

bool isEmptyCbfsFile(const UByteArray & file)
{
    CbfsFile found;
    if (!readFile(ByteReader(file), 0, found) || found.type != CBFS_FILE_EMPTY)
        return false;
    const UByteArray data = file.mid((int)found.headerSize);
    return data.isEmpty() || isUniformByte(data, ERASED_BYTE);
}

UINT32 cbfsDataHashOffset(const UByteArray & file)
{
    CBFS_HASH_ATTRIBUTE hash;
    const UINT32 offset = cbfsAttributeOffset(file, CBFS_ATTRIBUTE_HASH);
    const bool isSha256 = offset != 0
        && ByteReader(file).read(offset, hash)
        && bigEndian32(hash.Algorithm) == CBFS_HASH_SHA256
        && bigEndian32(hash.Common.Size) >= sizeof(hash) + CBFS_HASH_SIZE;
    return isSha256 ? offset + (UINT32)sizeof(hash) : 0;
}

UByteArray cbfsDataHash(const UByteArray & file)
{
    CBFS_FILE_HEADER header;
    if (!ByteReader(file).read(0, header))
        return UByteArray();
    const UINT32 start = bigEndian32(header.DataOffset);
    return hashOf(TCG_HASH_ALGORITHM_ID_SHA256, file.mid((int)start, (int)bigEndian32(header.DataSize)));
}
