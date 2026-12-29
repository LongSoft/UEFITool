/* intel_me_code.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Code partitions of ME 6 to 10 and TXE 1 and 2, and the update images of ME 6 and 7.
 */

#include "intel_me_code.h"

#include <algorithm>
#include <map>
#include <vector>

#include "../../bytereader.h"
#include "../../crypto/sha2.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../utility.h"
#include "../uefi/uefi_section.h"
#include "intel_cpd.h"
#include "intel_me_manifest.h"

// The manifest an ME 6 to 10 code partition starts with, all of it in the data, and its partition name
bool meManifestAt(const UByteArray & data, const UINT64 offset, CPD_MANIFEST_HEADER & header, UByteArray & name)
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

void addMeManifestInfo(ItemInfo & info, const CPD_MANIFEST_HEADER & header)
{
    info.text("Version",
              usprintf("%u.%u.%u.%u", header.VersionMajor, header.VersionMinor, header.VersionBugfix,
                       header.VersionBuild));
    info.number("Modules", header.Reserved1);
}

// Adds the lines of a SHA-256, given in hash order, and returns whether the data matches it
static bool addMeHash(ItemInfo & info, const char* label, const UByteArray & stored, const UByteArray & data)
{
    UByteArray calculated(SHA256_HASH_SIZE, '\x00');
    sha256(data.constData(), (unsigned long)data.size(), calculated.data());
    const bool valid = stored == calculated;
    info.hash(label, byteString(stored), byteString(calculated));
    if (valid)
        info.text("  Stored hash", UString(stored.toHex().constData()));
    return valid;
}

// Records the bytes of the image that a hash in the source covers
static void recordMeHash(ParserContext & context, const UModelIndex & source, const UINT8 mechanism,
                         const UINT8 result, const UINT32 base, const UINT32 size)
{
    if (!source.isValid() || !context.model->inImage(source))
        return;
    context.integrityGroups++;
    context.addIntegrity(source, mechanism, TCG_HASH_ALGORITHM_ID_SHA256, result, context.integrityGroups, base,
                         size);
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
    if (!reader.read(offset, header) || (UINT8)header.Signature != ME_EXTENSION_SIGNATURE_START)
        return 0;
    if (header.Length < sizeof(header) / sizeof(UINT32) || offset + (UINT64)header.Length * sizeof(UINT32) > end)
        return 0;
    return header.Length * (UINT32)sizeof(UINT32);
}

static bool parseMeManifestExtensions(ParserContext & context, const UByteArray & partition, const UINT32 start,
                                      const UINT32 manifestSize, const UModelIndex & manifest,
                                      UINT32 & provenSize);

struct MeCodePart {
    UINT64 offset;
    UINT64 size;
    UINT8 subtype;
    ME_MODULE_ENTRY module;
    UModelIndex entry; // The item of the manifest entry, which holds the hash
    friend bool operator<(const MeCodePart & lhs, const MeCodePart & rhs) { return lhs.offset < rhs.offset; }
};

static bool addMeModule(ParserContext & context, const UByteArray & module, const MeCodePart & part,
                        const bool isTxe, const bool isProven, const UModelIndex & parent);

// The name of a module, or of the chunk table and the data that the Huffman modules share
static UString meCodePartName(const MeCodePart & part)
{
    if (part.subtype == Subtypes::ChunkTableMeModule)
        return UString("Chunk table");
    if (part.subtype == Subtypes::HuffmanDataMeModule)
        return UString("Huffman data");
    return meModuleName(part.module);
}

// What stands behind a short entry tells how long entries are: the next one, a blank one, or an extension when
// there is only one module. Both have signatures that start alike
static bool hasTxeEntries(const ByteReader & reader, const UINT32 firstEntry)
{
    UINT32 next = 0;
    return reader.read((UINT64)firstEntry + ME_MANIFEST_MODULE_SIZE, next)
        && (UINT8)next != ME_EXTENSION_SIGNATURE_START
        && next != ME_BLANK_ENTRY;
}

// Where the chunk tables at the offset start, then where the last of them ends, or nothing without one
static std::vector<UINT64> meChunkTableBounds(const ByteReader & reader, const UINT64 offset)
{
    std::vector<UINT64> bounds;
    UINT64 next = offset;
    ME_CHUNK_TABLE_HEADER table;
    while (bounds.size() < ME_MAX_CHUNK_TABLES
           && reader.read(next, table)
           && table.Signature == ME_CHUNK_TABLE_SIGNATURE) {
        bounds.push_back(next);
        next += sizeof(table) + (UINT64)table.Count * sizeof(UINT32);
    }
    if (!bounds.empty())
        bounds.push_back(next);
    return bounds;
}

// Where the data of a module ends. Nothing tells that of Huffman modules without a chunk table
static UINT64 meModuleEnd(const ByteReader & reader, const ME_MODULE_ENTRY & entry)
{
    if (ME_MODULE_COMPRESSION(entry.Flags) != ME_MODULE_COMPRESSION_HUFFMAN) {
        const UINT32 size = entry.PackedSize != 0 ? entry.PackedSize : entry.CodeSize;
        return (UINT64)entry.Offset + size;
    }
    const std::vector<UINT64> bounds = meChunkTableBounds(reader, entry.Offset);
    ME_CHUNK_TABLE_HEADER table;
    if (bounds.empty() || !reader.read(entry.Offset, table))
        return reader.size();
    return bounds.back() + table.DataSize;
}

// Where the code ends that the hash in the manifest covers, or 0 without an extension that tells
static UINT64 meHashedCodeEnd(const ByteReader & reader, const UINT64 firstExtension, const UINT64 manifestEnd)
{
    UINT64 offset = firstExtension;
    while (offset < manifestEnd) {
        const UINT32 size = meExtensionSize(reader, offset, manifestEnd);
        ME_MCP_EXTENSION sizes;
        if (size >= sizeof(sizes) && reader.read(offset, sizes) && sizes.Signature == ME_MCP_SIGNATURE)
            return manifestEnd + sizes.CodeSize;
        offset += std::max(size, (UINT32)sizeof(UINT32));
    }
    return 0;
}

static UINT64 meCodeContentsEnd(const UByteArray & partition)
{
    const ByteReader reader(partition);
    CPD_MANIFEST_HEADER header;
    UByteArray name;
    if (!meManifestAt(partition, 0, header, name))
        return reader.size();
    const UINT64 manifestEnd = (UINT64)header.Size * sizeof(UINT32);
    const UINT32 firstEntry = header.HeaderLength * (UINT32)sizeof(UINT32) + ME_MANIFEST_NAME_AREA_SIZE;
    const bool isTxe = hasTxeEntries(reader, firstEntry);
    const UINT32 entrySize = isTxe ? ME_MANIFEST_TXE_MODULE_SIZE : ME_MANIFEST_MODULE_SIZE;
    UINT64 offset = firstEntry;
    UINT64 end = manifestEnd;
    for (UINT32 i = 0; i < header.Reserved1 && offset + entrySize <= manifestEnd; i++) {
        ME_MODULE_ENTRY entry;
        if (!reader.read(offset, entry) || entry.Signature != ME_MODULE_SIGNATURE)
            break;
        end = std::max(end, meModuleEnd(reader, entry));
        offset += entrySize;
    }
    return std::max(end, meHashedCodeEnd(reader, offset, manifestEnd));
}

UINT32 mePartitionUsedSize(const UByteArray & partition)
{
    const UINT32 size = (UINT32)partition.size();
    UINT32 signature = 0;
    (void)ByteReader(partition).read(0, signature);
    UINT64 end = 0;
    if (signature == CPD_SIGNATURE)
        end = cpdContentsEnd(partition);
    else
        end = meCodeContentsEnd(partition);
    if (end >= size || getPaddingType(partition.mid((int)end)) == Subtypes::DataPadding)
        return size;
    return (UINT32)end;
}

void addMePartitionGap(TreeModel* model, const UByteArray & region, const MePartitionGap & gap,
                       const UINT32 localOffset, const UModelIndex & parent)
{
    const UByteArray whole = region.mid(gap.start, gap.end - gap.start);
    if (gap.start == gap.reservedEnd || getPaddingType(whole) != Subtypes::DataPadding) {
        if (!whole.isEmpty())
            addPadding(model, localOffset + gap.start, whole, parent);
        return;
    }
    const UINT32 restSize = gap.reservedEnd - gap.start;
    addPadding(model, localOffset + gap.start, whole.left(restSize), parent);
    if (gap.end > gap.reservedEnd)
        addPadding(model, localOffset + gap.reservedEnd, whole.mid(restSize), parent);
}

UString meReservedSizeInfo(const UINT32 reservedSize)
{
    ItemInfo info;
    info.size("Reserved size", reservedSize);
    return info.toString();
}

// What the Huffman modules need of a chunk table
struct MeChunkTable {
    std::vector<UINT32> chunks;
    UINT32 chunkSize;
    UINT32 firstAddress; // The memory address of the first chunk, without its top bits
    UINT32 dataPlace;    // The place that the table gives to the first byte of the data
};

// Reads the chunk table at the offset. A glue partition can end before its table does
static bool readMeChunkTable(const UByteArray & bytes, const UINT32 offset, MeChunkTable & table)
{
    const ByteReader reader(bytes);
    ME_CHUNK_TABLE_HEADER header;
    if (!reader.read(offset, header)
        || (header.Signature != ME_CHUNK_TABLE_SIGNATURE && header.Signature != ME_GLUE_TABLE_SIGNATURE))
        return false;
    const UINT64 chunks = (UINT64)offset + sizeof(header);
    const UINT64 count = std::min((UINT64)header.Count, (reader.size() - chunks) / sizeof(UINT32));
    table.chunkSize = header.ChunkSize;
    table.firstAddress = header.MemoryAddress & ME_MODULE_ADDRESS_MASK;
    table.dataPlace = header.DataOffset;
    return count != 0 && reader.readArray(chunks, count, table.chunks);
}

// A Huffman module put together from its chunks
struct MeHuffmanModule {
    UByteArray unpacked;
    UINT32 chunks;
    UINT32 emptyChunks;
    bool isErased;  // Whether a chunk begins with erased bytes. They can be the packed form of real ones, too
    UString damage; // Why it can't be unpacked, or nothing
};

// Unpacks a chunk of the size given, whose bytes start in the data. Returns what is wrong with it, or NULL
static const char* unpackMeChunk(const UByteArray & data, const MeChunkTable & table, const UINT32 chunk,
                                 const bool me6Codes, MeHuffmanModule & module, UByteArray & unpacked)
{
    const UINT32 kind = chunk >> ME_CHUNK_KIND_SHIFT;
    const UINT32 place = chunk & ME_CHUNK_PLACE_MASK;
    if (place < table.dataPlace || place - table.dataPlace >= (UINT32)data.size())
        return "lies outside the data";
    const int offset = (int)(place - table.dataPlace);
    const int erasedSize = 16; // More than any chunk but one of zeros begins with
    module.isErased = module.isErased || isUniformByte(data.mid(offset, erasedSize), ERASED_BYTE);
    if (kind == ME_CHUNK_STORED) {
        unpacked = data.mid(offset, (int)table.chunkSize);
        return NULL;
    }
    if (kind != ME_CHUNK_CODE && kind != ME_CHUNK_DATA)
        return "is of an unknown kind";
    const UByteArray packed = data.mid(offset, (int)ME_CHUNK_MAX_PACKED_SIZE(table.chunkSize));
    if (!meHuffmanDecompress(packed, me6Codes, kind == ME_CHUNK_DATA, table.chunkSize, unpacked))
        return "is damaged";
    return NULL;
}

// Puts the chunks of a module together. The empty ones add nothing, nor do those in front of the table's first one
static void unpackMeHuffmanModule(const UByteArray & data, const MeChunkTable & table,
                                  const ME_MODULE_ENTRY & entry, const bool me6Codes, MeHuffmanModule & module)
{
    const UINT64 start = entry.MemoryAddress & ME_MODULE_ADDRESS_MASK;
    for (UINT64 done = 0; done < entry.CodeSize; done += table.chunkSize) {
        const UINT32 number = module.chunks;
        module.chunks++;
        const UINT64 distance = start + done - table.firstAddress;
        const bool isInFront = start + done < table.firstAddress;
        if (!isInFront && distance / table.chunkSize >= table.chunks.size()) {
            module.damage = usprintf("its chunk %u isn't in the table", number);
            return;
        }
        UINT32 chunk = ME_CHUNK_EMPTY << ME_CHUNK_KIND_SHIFT;
        if (!isInFront)
            chunk = table.chunks[(size_t)(distance / table.chunkSize)];
        if (chunk >> ME_CHUNK_KIND_SHIFT == ME_CHUNK_EMPTY) {
            module.emptyChunks++;
            continue;
        }
        UByteArray unpacked;
        const char* damage = unpackMeChunk(data, table, chunk, me6Codes, module, unpacked);
        if (damage) {
            module.damage = usprintf("its chunk %u ", number) + UString(damage);
            return;
        }
        module.unpacked += unpacked.left((int)std::min((UINT64)table.chunkSize, entry.CodeSize - done));
    }
    if (module.unpacked.isEmpty())
        module.damage = UString("it has no data");
}

// The hash of this module of ME 6 isn't the one of its data in any version, so it tells nothing about an image
static bool hashNeverMatches(const ME_MODULE_ENTRY & entry)
{
    return meModuleName(entry) == UString("VE_FW_NAND");
}

// Adds the result of a module's hash to its item. Returns false, with a message, when the data don't match it
static bool checkMeModuleHash(ParserContext & context, const UModelIndex & index, const ME_MODULE_ENTRY & entry,
                              const UByteArray & data)
{
    ItemInfo info;
    const bool valid = addMeHash(info, "Image hash", meModuleHash(entry), data);
    context.model->addInfo(index, info.below());
    if (!valid)
        context.msgError(MeCodeMessages::ModuleHashInvalid, UString("Module doesn't match its image hash"), index);
    return valid;
}

// Adds the item of a module at its offset in all the unpacked data, and returns the result of its hash
static UINT8 addMeHuffmanModule(ParserContext & context, const UModelIndex & parent, const ME_MODULE_ENTRY & entry,
                                const MeHuffmanModule & module, const UINT32 offset)
{
    UString chunks = usprintf("%u", module.chunks);
    if (module.emptyChunks != 0)
        chunks += usprintf(", %u of them empty", module.emptyChunks);
    ItemInfo info;
    info.text("Compression algorithm", meCompressionToUString(entry.Flags));
    info.text("Chunks", chunks);
    const UModelIndex index =
        context.model->addItem(offset, Types::MeModule, Subtypes::CodeMeModule, meModuleName(entry), UString(),
                               info.lines(), UByteArray(), module.unpacked, UByteArray(), parent);
    UINT8 result = IntegrityResults::NotVerified;
    if (hashNeverMatches(entry)) {
        ItemInfo hash;
        hash.text("Image hash", UString("not verified, it never matches this module"));
        context.model->addInfo(index, hash.below());
    }
    else {
        result = integrityResultOf(checkMeModuleHash(context, index, entry, module.unpacked));
    }
    context.ownResults.push_back(std::make_pair(index, result));
    return result;
}

// The codes and the chunk table that the Huffman modules of a partition share, and the modules
struct MeHuffmanModules {
    MeChunkTable table;
    bool me6Codes;
    std::vector<MeCodePart> modules;
};

// Adds the modules that Huffman data unpack to below their item, one behind the other, and checks their hashes.
// The chunks of all modules are mixed, so the record of each hash covers all data. Returns false when the hash of
// the partition can't say more: with a message for a module, or an erased one
static bool addMeHuffmanModules(ParserContext & context, const UModelIndex & index,
                                const MeHuffmanModules & shared)
{
    TreeModel* model = context.model;
    model->setPacking(index, COMPRESSION_ALGORITHM_HUFFMAN);
    const UByteArray data = model->body(index);
    std::vector<MeHuffmanModule> modules;
    UByteArray allUnpacked;
    UString erased;
    bool allValid = true;
    const bool knownSize =
        shared.table.chunkSize == ME_CHUNK_SIZE || shared.table.chunkSize == ME_CHUNK_SIZE_LARGE;
    if (!knownSize) {
        context.msgError(MeCodeMessages::ChunkSizeUnknown,
                         usprintf("Huffman modules have chunks of an unknown size, %Xh", shared.table.chunkSize),
                         index);
        allValid = false;
    }
    for (size_t i = 0; i < shared.modules.size(); i++) {
        const MeCodePart & part = shared.modules[i];
        MeHuffmanModule module = { UByteArray(), 0, 0, false, UString() };
        const bool mayUnpack = knownSize && context.mayUnpack(index, part.module.CodeSize);
        if (mayUnpack)
            unpackMeHuffmanModule(data, shared.table, part.module, shared.me6Codes, module);

        // Real chunks can begin with FFh too, so only a module that is wrong as well counts as erased
        UByteArray hash(SHA256_HASH_SIZE, '\x00');
        sha256(module.unpacked.constData(), (unsigned long)module.unpacked.size(), hash.data());
        const bool isRight = module.damage.isEmpty() && hash == meModuleHash(part.module);
        if (mayUnpack && !isRight && module.isErased) {
            if (!erased.isEmpty())
                erased += UString(", ");
            erased += meModuleName(part.module);
            module.unpacked.clear();
            allValid = false;
        }
        else if (!module.damage.isEmpty()) {
            context.msgError(MeCodeMessages::HuffmanModuleNotUnpacked,
                             meModuleName(part.module) + UString(" can't be unpacked: ") + module.damage, index);
            module.unpacked.clear();
            allValid = false;
        }
        allUnpacked += module.unpacked;
        modules.push_back(module);
    }
    ItemInfo info;
    info.number("Modules", (UINT32)shared.modules.size());
    if (!erased.isEmpty())
        info.text("Erased modules", erased);
    model->addInfo(index, info.below());
    if (!allUnpacked.isEmpty())
        context.setUnpackedData(index, allUnpacked, COMPRESSION_ALGORITHM_HUFFMAN);

    UINT32 offset = 0;
    UINT8 worst = IntegrityResults::Valid;
    for (size_t i = 0; i < modules.size(); i++) {
        UINT8 result = IntegrityResults::NotVerified;
        if (!modules[i].unpacked.isEmpty())
            result = addMeHuffmanModule(context, index, shared.modules[i].module, modules[i], offset);
        offset += (UINT32)modules[i].unpacked.size();
        allValid = allValid && result != IntegrityResults::Invalid;
        if (worst != IntegrityResults::Invalid && result != IntegrityResults::Valid)
            worst = result;
        recordMeHash(context, shared.modules[i].entry, IntegrityMechanisms::MeModuleHash, result,
                     model->base(index), (UINT32)data.size());
    }
    context.ownResults.push_back(std::make_pair(index, worst));
    return allValid;
}

// Adds the chunk tables and the data that the Huffman modules share to the parts of the partition, and reads the
// table. The modules without one of their own are in the glue table, if any. Without both, nothing tells what is
// where the modules should be
static void addMeHuffmanParts(const UByteArray & partition, const MeGlueTable & glue, MeHuffmanModules & huffman,
                              std::vector<MeCodePart> & parts)
{
    if (huffman.modules.empty())
        return;
    MeCodePart part = huffman.modules[0];
    const UINT32 offset = (UINT32)part.offset;
    const ByteReader reader(partition);
    const std::vector<UINT64> bounds = meChunkTableBounds(reader, offset);
    if (!bounds.empty()) {
        for (size_t i = 0; i + 1 < bounds.size(); i++) {
            const MeCodePart table = { bounds[i], bounds[i + 1] - bounds[i], Subtypes::ChunkTableMeModule,
                                       part.module, part.entry };
            parts.push_back(table);
        }
        ME_CHUNK_TABLE_HEADER header = { };
        (void)reader.read(offset, header);
        part.offset = bounds.back();
        part.size = header.DataSize;
        (void)readMeChunkTable(partition, offset, huffman.table);
        parts.push_back(part);
        return;
    }

    // The data go up to the next module
    if (!readMeChunkTable(glue.bytes, 0, huffman.table) || offset >= (UINT32)partition.size())
        return;
    UINT64 end = (UINT64)partition.size();
    for (size_t i = 0; i < parts.size(); i++) {
        if (parts[i].offset > offset)
            end = std::min(end, parts[i].offset);
    }
    huffman.table.dataPlace = glue.partitionOffset + offset;
    part.size = end - offset;
    parts.push_back(part);
}

// The contents of an ME 6 to 10 or TXE 1 and 2 code partition: the manifest, the modules it lists, and in front of
// them the chunk table and the data that all Huffman modules share
void parseMeCodePartition(ParserContext & context, const UByteArray & partition, const UModelIndex & index,
                          const MeGlueTable & glue)
{
    CPD_MANIFEST_HEADER header;
    UByteArray partitionName;
    if (!meManifestAt(partition, 0, header, partitionName))
        return;
    const ByteReader reader(partition);
    const UINT32 manifestSize = header.Size * (UINT32)sizeof(UINT32);
    UINT32 offset = header.HeaderLength * (UINT32)sizeof(UINT32) + ME_MANIFEST_NAME_AREA_SIZE;
    const UModelIndex manifest =
        addMeManifest(context, 0, Types::MeModule, Subtypes::ManifestMeModule, UString("Manifest"),
                      partition.left(offset), partition.mid(offset, manifestSize - offset), index);
    ItemInfo modules;
    modules.number("Modules", header.Reserved1);
    context.model->addInfo(manifest, modules.below());

    const bool isTxe = hasTxeEntries(reader, offset);
    const UINT32 entrySize = isTxe ? ME_MANIFEST_TXE_MODULE_SIZE : ME_MANIFEST_MODULE_SIZE;
    std::vector<MeCodePart> parts;
    MeHuffmanModules huffman = { };
    huffman.me6Codes = header.VersionMajor == ME_HUFFMAN_CODES_6_MAJOR;
    for (UINT32 i = 0; i < header.Reserved1 && (UINT64)offset + entrySize <= manifestSize; i++) {
        ME_MODULE_ENTRY entry;
        if (!reader.read(offset, entry) || entry.Signature != ME_MODULE_SIGNATURE || context.hasMaxItems(manifest))
            break;
        ItemInfo info;
        info.text("Compression algorithm", meCompressionToUString(entry.Flags));
        info.hex("Module offset", entry.Offset);
        info.size("Packed size", entry.PackedSize);
        info.size("Code size", entry.CodeSize);
        info.size("Memory size", entry.MemorySize);
        info.hex("Memory address", entry.MemoryAddress, 8);
        info.hex("Entry point", entry.EntryPoint, 8);
        info.hex("Flags", entry.Flags, 8);
        info.hex("Unknown", entry.Unknown2[0]);
        info.text("Image hash", UString(meModuleHash(entry).toHex().constData()));
        const UModelIndex entryIndex = context.model->addItem(
            offset, Types::MeManifestEntry, Subtypes::ModuleMeManifestEntry, meModuleName(entry), UString(),
            info.lines(), UByteArray(), partition.mid(offset, entrySize), UByteArray(), manifest);
        offset += entrySize;

        // Partitions of one name come once for each language or chip, and the name of their one module tells
        // which: LOCL_FR in a LOCL partition
        if (header.Reserved1 == 1
            && (partitionName == UByteArray("LOCL", 4) || partitionName == UByteArray("WCOD", 4))) {
            context.model->setText(index, meModuleName(entry));
            context.model->addInfoLine(index, UString("Module name: ") + meModuleName(entry));
        }

        if (ME_MODULE_COMPRESSION(entry.Flags) != ME_MODULE_COMPRESSION_HUFFMAN) {
            const UINT32 size = entry.PackedSize != 0 ? entry.PackedSize : entry.CodeSize;
            const MeCodePart part = { entry.Offset, size, Subtypes::CodeMeModule, entry, entryIndex };
            parts.push_back(part);
            continue;
        }
        const MeCodePart part = { entry.Offset, 0, Subtypes::HuffmanDataMeModule, entry, entryIndex };
        huffman.modules.push_back(part);
    }
    addMeHuffmanParts(partition, glue, huffman, parts);
    UINT32 provenSize = 0;
    const bool codeHashValid =
        parseMeManifestExtensions(context, partition, offset, manifestSize, manifest, provenSize);

    std::stable_sort(parts.begin(), parts.end());
    bool modulesValid = true;
    UINT64 end = manifestSize;
    for (size_t i = 0; i < parts.size() && !context.hasMaxItems(index); i++) {
        const MeCodePart & part = parts[i];
        const UString name = meCodePartName(part);
        if (part.offset + part.size > (UINT64)partition.size()) {
            context.msgError(MeCodeMessages::ModuleTooBig,
                             name + UString(" doesn't fit into its partition, skipped"), index);
            modulesValid = false;
            continue;
        }
        if (part.offset < end) {
            context.msgError(MeCodeMessages::ModuleInsideAnother,
                             name + UString(" starts in another module, skipped"), index);
            modulesValid = false;
            continue;
        }
        if (part.offset > end)
            addPadding(context.model, (UINT32)end, partition.mid((int)end, (int)(part.offset - end)), index);
        end = part.offset + part.size;
        const UByteArray data = partition.mid((int)part.offset, (int)part.size);
        if (part.subtype == Subtypes::CodeMeModule) {
            const bool isProven = provenSize != 0 && end <= (UINT64)manifestSize + provenSize;
            modulesValid = addMeModule(context, data, part, isTxe, isProven, index) && modulesValid;
            continue;
        }
        if (part.subtype == Subtypes::HuffmanDataMeModule) {
            const UModelIndex dataIndex = context.model->addItem(
                (UINT32)part.offset, Types::MeModule, part.subtype, name, UString(),
                UString("Compression algorithm: Huffman"), UByteArray(), data, UByteArray(), index);
            modulesValid = addMeHuffmanModules(context, dataIndex, huffman) && modulesValid;
            continue;
        }
        ME_CHUNK_TABLE_HEADER table = { };
        (void)reader.read(part.offset, table);
        ItemInfo info;
        info.number("Chunks", table.Count);
        info.size("Chunk size", table.ChunkSize);
        info.hex("Memory address", table.MemoryAddress, 8);
        info.hex("Data offset", table.DataOffset);
        info.size("Data size", table.DataSize);
        info.text("Chipset", uFromLatin1(reinterpret_cast<const char*>(table.Chipset), sizeof(table.Chipset)));
        context.model->addItem((UINT32)part.offset, Types::MeModule, part.subtype, name, UString(), info.lines(),
                               data.left(sizeof(table)), data.mid(sizeof(table)), UByteArray(), index);
    }
    if (end < (UINT64)partition.size())
        addPadding(context.model, (UINT32)end, partition.mid((int)end), index);

    // Tools that clean an ME erase whole modules, so the hash says nothing new about a partition with one of them,
    // or with a module that has a message of its own
    if (!codeHashValid && modulesValid)
        context.msgError(MeCodeMessages::PartitionHashInvalid, UString("Code hash of the partition is invalid"),
                         index);
}

// Adds the extensions behind the module entries, with paddings for the unused bytes between them. Returns false
// when the code of the partition doesn't match the hash one of them holds, and else how much of it that proves
static bool parseMeManifestExtensions(ParserContext & context, const UByteArray & partition, const UINT32 start,
                                      const UINT32 manifestSize, const UModelIndex & manifest, UINT32 & provenSize)
{
    const ByteReader reader(partition);
    bool codeHashValid = true;
    bool codeHashChecked = false;
    UINT32 offset = start;
    while (offset < manifestSize) {
        if (context.hasMaxItems(manifest)) {
            addPadding(context.model, offset, partition.mid(offset, manifestSize - offset), manifest);
            break;
        }
        UINT32 next = offset;
        while (next < manifestSize && meExtensionSize(reader, next, manifestSize) == 0)
            next = std::min(next + (UINT32)sizeof(UINT32), manifestSize);
        if (next > offset)
            addPadding(context.model, offset, partition.mid(offset, next - offset), manifest);
        offset = next;
        if (offset == manifestSize)
            break;

        const UINT32 size = meExtensionSize(reader, offset, manifestSize);
        ME_EXTENSION_HEADER header = { };
        (void)reader.read(offset, header);
        UString info;
        bool isCodeHash = false;
        ME_MCP_EXTENSION sizes = { };
        ME_UPV_EXTENSION versions;
        if (header.Signature == ME_MCP_SIGNATURE && size >= sizeof(sizes) && reader.read(offset, sizes)) {
            ItemInfo lines;
            lines.size("Code size", sizes.CodeSize);
            lines.size("Manifest size", sizes.ManifestSize);
            lines.hex("Partition offset", sizes.PartitionOffset);
            ME_MCP_EXTENSION_VERSION version;
            if (size >= sizeof(sizes) + sizeof(version) && reader.read(offset + sizeof(sizes), version))
                lines.hex("Partition version", version.PartitionVersion);
            // A manifest has one, and only the first is checked
            const UByteArray hash(reinterpret_cast<const char*>(sizes.CodeHash), sizeof(sizes.CodeHash));
            if (!codeHashChecked && reader.fits(manifestSize, sizes.CodeSize)) {
                const UByteArray code = partition.mid(manifestSize, sizes.CodeSize);
                codeHashValid = addMeHash(lines, "Code hash", hash, code);
                if (codeHashValid)
                    provenSize = sizes.CodeSize;
                codeHashChecked = true;
                isCodeHash = true;
            }
            else {
                lines.text("Code hash", UString(hash.toHex().constData()));
            }
            info = lines.lines();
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
        const UModelIndex extension = context.model->addItem(
            offset, Types::MeManifestEntry, Subtypes::ExtensionMeManifestEntry, name, UString(), info,
            UByteArray(), partition.mid(offset, size), UByteArray(), manifest);
        // The manifest is the first item of the partition, and the code follows it
        if (isCodeHash)
            recordMeHash(context, extension, IntegrityMechanisms::MePartitionHash,
                         integrityResultOf(codeHashValid), context.model->base(manifest) + manifestSize,
                         sizes.CodeSize);
        offset += size;
    }
    return codeHashValid;
}

// The size that LZMA data unpacks to stands behind five bytes of settings
static const UINT32 LZMA_UNPACKED_SIZE_OFFSET = 5;

// Whether a module begins like LZMA data, which states a size that fits into the module's code
static bool hasLzmaHeader(const UByteArray & module, const ME_MODULE_ENTRY & entry)
{
    LE_UINT64 unpackedSize = { };
    return ByteReader(module).read(LZMA_UNPACKED_SIZE_OFFSET, unpackedSize) && unpackedSize <= entry.CodeSize;
}

static void leaveModulePacked(ParserContext & context, const UModelIndex & index, const MeCodePart & part)
{
    ItemInfo info;
    info.text("Image hash", UString("not verified, the module isn't unpacked"));
    context.model->addInfo(index, info.below());
    recordMeHash(context, part.entry, IntegrityMechanisms::MeModuleHash, IntegrityResults::NotVerified,
                 context.model->base(index), context.model->bodySize(index));
}

// Adds a module that isn't a Huffman one, with its unpacked data below it, and checks its hash, which covers the
// unpacked data. Returns false for a damaged or erased one. The hash of the partition can prove that it isn't
static bool addMeModule(ParserContext & context, const UByteArray & module, const MeCodePart & part,
                        const bool isTxe, const bool isProven, const UModelIndex & parent)
{
    const ME_MODULE_ENTRY & entry = part.module;
    ItemInfo info;
    info.text("Compression algorithm", meCompressionToUString(entry.Flags));
    const UModelIndex index =
        context.model->addItem((UINT32)part.offset, Types::MeModule, Subtypes::CodeMeModule, meModuleName(entry),
                               UString(), info.lines(), UByteArray(), module, UByteArray(), parent);
    const UINT32 base = context.model->base(index);
    const UINT32 size = (UINT32)module.size();
    if (isUniformByte(module, ERASED_BYTE)) {
        ItemInfo erased;
        erased.text("Image hash", UString("not verified, the module is erased"));
        context.model->addInfo(index, erased.below());
        recordMeHash(context, part.entry, IntegrityMechanisms::MeModuleHash, IntegrityResults::NotVerified, base,
                     size);
        return false;
    }

    const UByteArray hash = meModuleHash(entry);
    if (ME_MODULE_COMPRESSION(entry.Flags) == ME_MODULE_COMPRESSION_NONE) {
        const bool valid = checkMeModuleHash(context, index, entry, module);
        recordMeHash(context, part.entry, IntegrityMechanisms::MeModuleHash, integrityResultOf(valid), base, size);
        return valid;
    }
    if (ME_MODULE_COMPRESSION(entry.Flags) != ME_MODULE_COMPRESSION_LZMA)
        return true;

    // Some versions of TXE have a module that is no LZMA data, whatever its entry states
    context.model->setPacking(index, COMPRESSION_ALGORITHM_LZMA);
    if (isProven && !hasLzmaHeader(module, entry)) {
        context.model->setPacking(index, COMPRESSION_ALGORITHM_UNKNOWN);
        leaveModulePacked(context, index, part);
        context.msgInfo(MeCodeMessages::ModuleNotLzma,
                        UString("Module is marked as LZMA, but isn't LZMA data, left packed"), index);
        return true;
    }

    // The size counts before, as data that fail can take the time for all of it
    if (!context.mayUnpack(index, statedDecompressedSize(module, EFI_CUSTOMIZED_COMPRESSION))) {
        leaveModulePacked(context, index, part);
        return true;
    }

    // TXE has the three zero bytes behind the LZMA header that newer partitions have
    UByteArray unpacked;
    UINT8 algorithm = COMPRESSION_ALGORITHM_UNKNOWN;
    UINT32 dictionarySize = 0;
    USTATUS result;
    if (isTxe)
        result = cseLzmaDecompress(module, dictionarySize, unpacked);
    else
        result = decompress(module, EFI_CUSTOMIZED_COMPRESSION, algorithm, dictionarySize, unpacked);
    if (result || unpacked.isEmpty())
        recordMeHash(context, part.entry, IntegrityMechanisms::MeModuleHash, IntegrityResults::NotVerified, base,
                     size);
    if (result) {
        context.msgError(MeCodeMessages::ModuleUnpackFailed,
                         UString("Decompression failed with error ") + errorCodeToUString(result), index);
        return false;
    }
    if (unpacked.isEmpty()) {
        context.msgError(MeCodeMessages::ModuleDataEmpty, UString("Decompressed data is empty"), index);
        return false;
    }
    ItemInfo dictionary;
    dictionary.hex("LZMA dictionary size", dictionarySize);
    context.model->addInfo(index, dictionary.below());
    const bool unpackedValid = addUnpackedMeModule(context, index, unpacked, hash);
    recordMeHash(context, part.entry, IntegrityMechanisms::MeModuleHash, integrityResultOf(unpackedValid), base,
                 size);
    return unpackedValid;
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

// Where a partition starts in the ME region, by the place that its own chunk table gives to the data behind it
static bool meOffsetInRegion(const UByteArray & partition, UINT64 & offset)
{
    const ByteReader reader(partition);
    CPD_MANIFEST_HEADER header;
    UByteArray name;
    ME_MODULE_ENTRY entry;
    if (!meManifestAt(partition, 0, header, name))
        return false;
    UINT64 entryOffset = (UINT64)header.HeaderLength * sizeof(UINT32) + ME_MANIFEST_NAME_AREA_SIZE;
    while (reader.read(entryOffset, entry) && entry.Signature == ME_MODULE_SIGNATURE) {
        entryOffset += ME_MANIFEST_MODULE_SIZE;
        ME_CHUNK_TABLE_HEADER table;
        const std::vector<UINT64> bounds = meChunkTableBounds(reader, entry.Offset);
        if (ME_MODULE_COMPRESSION(entry.Flags) != ME_MODULE_COMPRESSION_HUFFMAN
            || bounds.empty()
            || !reader.read(entry.Offset, table))
            continue;
        offset = table.DataOffset - bounds.back();
        return table.DataOffset >= bounds.back();
    }
    return false;
}

struct MeUpdatePartition {
    UINT32 offset;
    UINT32 size;
    UINT8 subtype;
    UINT64 entryOffset; // The update partition's entry naming the partition, or 0
    UINT32 codeSize;    // From the manifest that gives the partition's size, or 0
    friend bool operator<(const MeUpdatePartition & lhs, const MeUpdatePartition & rhs)
    {
        return lhs.offset < rhs.offset;
    }
};

USTATUS parseMeUpdateImage(ParserContext & context, const UByteArray & image, const UINT32 localOffset,
                           const UModelIndex & parent, UModelIndex & index)
{
    CPD_MANIFEST_HEADER header;
    UByteArray name;
    if (!meManifestAt(image, 0, header, name))
        return U_INVALID_ME_PARTITION_TABLE;

    const ByteReader reader(image);
    std::vector<MeUpdatePartition> partitions;
    UINT64 glueMissing = 0;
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
            MeUpdatePartition partition = { (UINT32)offset, entry.Size, Subtypes::CodeFptPartition, entries[i],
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
            const UINT64 imageSize = (UINT64)image.size();
            if (offset >= imageSize)
                return U_INVALID_ME_PARTITION_TABLE;
            // Some images end a few bytes before their glue partition does
            const UINT64 size = std::min((UINT64)glueEntry.Size, imageSize - offset);
            glueMissing = glueEntry.Size - size;
            MeUpdatePartition partition = { (UINT32)offset, (UINT32)size, Subtypes::GlutFptPartition, 0, 0 };
            partitions.push_back(partition);
        }
        std::sort(partitions.begin(), partitions.end());
        if (partitions[0].offset < (UINT64)header.Size * sizeof(UINT32))
            return U_INVALID_ME_PARTITION_TABLE;
        MeUpdatePartition updatePartition = { 0, partitions[0].offset, Subtypes::CodeFptPartition, 0, 0 };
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
            MeUpdatePartition partition = { (UINT32)offset, (UINT32)size, Subtypes::CodeFptPartition, 0,
                                            extension.CodeSize };
            partitions.push_back(partition);
            offset = (offset + size + ME_UPDATE_PARTITION_ALIGNMENT - 1)
                / ME_UPDATE_PARTITION_ALIGNMENT
                * ME_UPDATE_PARTITION_ALIGNMENT;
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
    index = context.model->addItem(localOffset, Types::Image, Subtypes::MeUpdateImage, UString("ME update image"),
                                   UString(), UString("Version: ") + version, UByteArray(), image, UByteArray(),
                                   parent);

    if (glueMissing != 0)
        context.msgWarning(MeCodeMessages::GluePartitionCut,
                           usprintf("Glue partition ends %Xh bytes behind the image", (UINT32)glueMissing), index);

    // The distances between the partitions are those they have in the ME region
    MeGlueTable glue;
    UINT64 imageOffset = 0;
    bool knownOffset = false;
    for (size_t i = 0; i < partitions.size(); i++) {
        const UByteArray body = image.mid(partitions[i].offset, partitions[i].size);
        UINT64 offset = 0;
        if (partitions[i].subtype == Subtypes::GlutFptPartition) {
            glue.bytes = body;
        }
        else if (!knownOffset && meOffsetInRegion(body, offset) && offset >= partitions[i].offset) {
            imageOffset = offset - partitions[i].offset;
            knownOffset = true;
        }
    }
    if (!knownOffset)
        glue.bytes.clear();

    UINT32 end = 0;
    for (size_t i = 0; i < partitions.size(); i++) {
        const MeUpdatePartition & partition = partitions[i];
        if (partition.offset > end)
            addPadding(context.model, end, image.mid(end, partition.offset - end), index);
        const UByteArray body = image.mid(partition.offset, partition.size);
        UString partitionName("GLUT");
        ItemInfo info;
        if (partition.subtype == Subtypes::CodeFptPartition) {
            (void)meManifestAt(image, partition.offset, header, name);
            partitionName = visibleAsciiOrHex(reinterpret_cast<const UINT8*>(name.constData()), 4);
            addMeManifestInfo(info, header);
        }
        bool hashValid = true;
        if (partition.codeSize != 0) {
            info.size("Code size", partition.codeSize);
        }
        else if (partition.entryOffset != 0) {
            // The entry keeps the partition's SHA-256 byte-reversed, which the info shows in hash order
            ME_UDC_ENTRY entry = { };
            (void)reader.read(partition.entryOffset, entry);
            UByteArray stored(reinterpret_cast<const char*>(entry.Hash), sizeof(entry.Hash));
            std::reverse(stored.begin(), stored.end());
            hashValid = addMeHash(info, "Hash", stored, body);
        }
        const UModelIndex partitionIndex =
            context.model->addItem(partition.offset, Types::MePartition, partition.subtype, partitionName,
                                   UString(), info.lines(), UByteArray(), body, UByteArray(), index);
        // The update partition comes first, so the item of the entry with the hash is in the tree already
        if (partition.entryOffset != 0 && partition.codeSize == 0 && context.model->inImage(index)) {
            const UINT32 entryBase = context.model->base(index) + (UINT32)partition.entryOffset;
            recordMeHash(context, context.model->findByBase(entryBase, index),
                         IntegrityMechanisms::MePartitionHash, integrityResultOf(hashValid),
                         context.model->base(partitionIndex), partition.size);
        }
        if (!hashValid)
            context.msgError(MeCodeMessages::UpdatePartitionHashInvalid,
                             partitionName + UString(" partition hash is invalid"), partitionIndex);
        glue.partitionOffset = (UINT32)(imageOffset + partition.offset);
        if (partition.subtype == Subtypes::CodeFptPartition)
            parseMeCodePartition(context, body, partitionIndex, glue);
        end = partition.offset + partition.size;
    }
    if (end < (UINT32)image.size())
        addPadding(context.model, end, image.mid(end), index);
    return U_SUCCESS;
}
