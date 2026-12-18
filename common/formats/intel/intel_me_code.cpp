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
                                      const UINT32 manifestSize, const UModelIndex & manifest);

struct MeCodePart {
    UINT64 offset;
    UINT64 size;
    UINT8 subtype;
    ME_MODULE_ENTRY module;
    UModelIndex entry; // The item of the manifest entry, which holds the hash
    friend bool operator<(const MeCodePart & lhs, const MeCodePart & rhs) { return lhs.offset < rhs.offset; }
};

static bool addMeModule(ParserContext & context, const UByteArray & module, const MeCodePart & part,
                        const bool isTxe, const UModelIndex & parent);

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

// Where the data of a module ends. Nothing tells that of Huffman modules without a chunk table
static UINT64 meModuleEnd(const ByteReader & reader, const ME_MODULE_ENTRY & entry)
{
    if (ME_MODULE_COMPRESSION(entry.Flags) != ME_MODULE_COMPRESSION_HUFFMAN) {
        const UINT32 size = entry.PackedSize != 0 ? entry.PackedSize : entry.CodeSize;
        return (UINT64)entry.Offset + size;
    }
    ME_CHUNK_TABLE_HEADER table;
    if (!reader.read(entry.Offset, table) || table.Signature != ME_CHUNK_TABLE_SIGNATURE)
        return reader.size();
    return (UINT64)entry.Offset + sizeof(table) + (UINT64)table.Count * sizeof(UINT32) + table.DataSize;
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

// The contents of an ME 6 to 10 or TXE 1 and 2 code partition: the manifest, the modules it lists, and in front of
// them the chunk table and the data that all Huffman modules share
void parseMeCodePartition(ParserContext & context, const UByteArray & partition, const UModelIndex & index)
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
    UINT32 chunkTableOffset = 0;
    for (UINT32 i = 0; i < header.Reserved1 && (UINT64)offset + entrySize <= manifestSize; i++) {
        ME_MODULE_ENTRY entry;
        if (!reader.read(offset, entry) || entry.Signature != ME_MODULE_SIGNATURE)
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
            info.lines(), UByteArray(), partition.mid(offset, entrySize), UByteArray(), Fixed, manifest);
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
        // Without a chunk table, nothing tells where the Huffman data ends
        ME_CHUNK_TABLE_HEADER table;
        if (entry.Offset == chunkTableOffset
            || !reader.read(entry.Offset, table)
            || table.Signature != ME_CHUNK_TABLE_SIGNATURE)
            continue;
        chunkTableOffset = entry.Offset;
        const UINT64 tableSize = sizeof(table) + (UINT64)table.Count * sizeof(UINT32);
        const MeCodePart tablePart = { entry.Offset, tableSize, Subtypes::ChunkTableMeModule, entry, entryIndex };
        const MeCodePart dataPart = { entry.Offset + tableSize, table.DataSize, Subtypes::HuffmanDataMeModule,
                                      entry, entryIndex };
        parts.push_back(tablePart);
        parts.push_back(dataPart);
    }
    const bool codeHashValid = parseMeManifestExtensions(context, partition, offset, manifestSize, manifest);

    std::stable_sort(parts.begin(), parts.end());
    bool modulesValid = true;
    UINT64 end = manifestSize;
    for (size_t i = 0; i < parts.size(); i++) {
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
            modulesValid = addMeModule(context, data, part, isTxe, index) && modulesValid;
            continue;
        }
        if (part.subtype == Subtypes::HuffmanDataMeModule) {
            context.model->addItem((UINT32)part.offset, Types::MeModule, part.subtype, name, UString(),
                                   UString("Compression algorithm: Huffman"), UByteArray(), data, UByteArray(),
                                   Fixed, index);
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
                               data.left(sizeof(table)), data.mid(sizeof(table)), UByteArray(), Fixed, index);
    }
    if (end < (UINT64)partition.size())
        addPadding(context.model, (UINT32)end, partition.mid((int)end), index);

    // Only this hash covers the Huffman modules. Tools that clean an ME erase whole modules, so the hash says
    // nothing new about a partition with one of them, or with a module that has a message of its own
    if (!codeHashValid && modulesValid)
        context.msgError(MeCodeMessages::PartitionHashInvalid, UString("Code hash of the partition is invalid"),
                         index);
}

// Adds the extensions behind the module entries, with paddings for the unused bytes between them. Returns false
// when the code of the partition doesn't match the hash one of them holds
static bool parseMeManifestExtensions(ParserContext & context, const UByteArray & partition, const UINT32 start,
                                      const UINT32 manifestSize, const UModelIndex & manifest)
{
    const ByteReader reader(partition);
    bool codeHashValid = true;
    bool codeHashChecked = false;
    UINT32 offset = start;
    while (offset < manifestSize) {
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
            UByteArray(), partition.mid(offset, size), UByteArray(), Fixed, manifest);
        // The manifest is the first item of the partition, and the code follows it
        if (isCodeHash)
            recordMeHash(context, extension, IntegrityMechanisms::MePartitionHash,
                         integrityResultOf(codeHashValid), context.model->base(manifest) + manifestSize,
                         sizes.CodeSize);
        offset += size;
    }
    return codeHashValid;
}

// Adds a module that isn't a Huffman one, with its unpacked data below it, and checks its hash, which covers the
// unpacked data. Returns false for a damaged or erased one
static bool addMeModule(ParserContext & context, const UByteArray & module, const MeCodePart & part,
                        const bool isTxe, const UModelIndex & parent)
{
    const ME_MODULE_ENTRY & entry = part.module;
    ItemInfo info;
    info.text("Compression algorithm", meCompressionToUString(entry.Flags));
    const UModelIndex index =
        context.model->addItem((UINT32)part.offset, Types::MeModule, Subtypes::CodeMeModule, meModuleName(entry),
                               UString(), info.lines(), UByteArray(), module, UByteArray(), Fixed, parent);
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
        ItemInfo hashInfo;
        const bool valid = addMeHash(hashInfo, "Image hash", hash, module);
        context.model->addInfo(index, hashInfo.below());
        recordMeHash(context, part.entry, IntegrityMechanisms::MeModuleHash, integrityResultOf(valid), base, size);
        if (!valid)
            context.msgError(MeCodeMessages::ModuleHashInvalid, UString("Module doesn't match its image hash"),
                             index);
        return valid;
    }
    if (ME_MODULE_COMPRESSION(entry.Flags) != ME_MODULE_COMPRESSION_LZMA)
        return true;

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
    if (!context.nonPiParsing || !meManifestAt(image, 0, header, name))
        return U_INVALID_ME_PARTITION_TABLE;

    const ByteReader reader(image);
    std::vector<MeUpdatePartition> partitions;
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
            if (offset + glueEntry.Size > (UINT64)image.size())
                return U_INVALID_ME_PARTITION_TABLE;
            MeUpdatePartition partition = { (UINT32)offset, glueEntry.Size, Subtypes::GlutFptPartition, 0, 0 };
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
                                   Fixed, parent);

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
                                   UString(), info.lines(), UByteArray(), body, UByteArray(), Fixed, index);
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
        if (partition.subtype == Subtypes::CodeFptPartition)
            parseMeCodePartition(context, body, partitionIndex);
        end = partition.offset + partition.size;
    }
    if (end < (UINT32)image.size())
        addPadding(context.model, end, image.mid(end), index);
    return U_SUCCESS;
}
