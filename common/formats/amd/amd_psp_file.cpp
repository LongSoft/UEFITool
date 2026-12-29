/* amd_psp_file.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parsers of the files that the directories of AMD flash images list.
 */

#include "amd_psp_file.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "amd_apcb.h"
#include "../formats.h"
#include "amd_efs.h"
#include "amd_image.h"
#include "amd_psp_directory.h"

// The size of a PSP file. The entry size can be the size of a slot, while a header states the size of the file.
// Some signed files leave the signature out of that size, it then follows right behind the signed data
static UINT32 pspFileSize(const AMD_PSP_FILE_HEADER & header, const UINT32 entrySize)
{
    if (header.Signature != AMD_PSP_FILE_HEADER_SIGNATURE
        || header.SizeInFlash < AMD_PSP_FILE_HEADER_SIZE
        || header.SizeInFlash >= entrySize) {
        return entrySize;
    }
    UINT32 signatureSize = 0;
    if (header.Signed == 1
        && header.Compressed == 0
        && header.SizeInFlash == (UINT64)AMD_PSP_FILE_HEADER_SIZE + header.SignedSize) {
        if (header.SignatureType == AMD_PSP_SIGNATURE_TYPE_RSA2048)
            signatureSize = AMD_PSP_SIGNATURE_SIZE_RSA2048;
        else if (header.SignatureType == AMD_PSP_SIGNATURE_TYPE_RSA4096)
            signatureSize = AMD_PSP_SIGNATURE_SIZE_RSA4096;
    }
    if (entrySize - header.SizeInFlash < signatureSize)
        return header.SizeInFlash;
    return header.SizeInFlash + signatureSize;
}

// The size of a signed file that is a part of a PSP file, or of the first file in front of the parts
static UINT64 pspPartSize(const AMD_PSP_FILE_HEADER & header)
{
    if (header.SizeInFlash != 0)
        return header.SizeInFlash;
    UINT32 signatureSize = AMD_PSP_SIGNATURE_SIZE_RSA2048;
    if (header.SignatureType == AMD_PSP_SIGNATURE_TYPE_RSA4096)
        signatureSize = AMD_PSP_SIGNATURE_SIZE_RSA4096;
    return (UINT64)AMD_PSP_FILE_HEADER_SIZE + header.SignedSize + signatureSize;
}

static void addPspFileHeader(ItemInfo & info, const AMD_PSP_FILE_HEADER & header)
{
    info.size("Signed size", header.SignedSize);
    info.yesNo("Compressed", header.Compressed != 0);
    if (header.Compressed != 0)
        info.size("Uncompressed size", header.UncompressedSize);
}

// Reads the table of parts of a PSP file, the first of which follows the file with the table. Returns the end of
// the last part, or 0 when the file has no such table
static UINT32 pspFileParts(const ByteReader & reader, const UINT32 offset, const UINT32 size,
                           std::vector<AMD_PSP_FILE_PART> & parts)
{
    parts.clear();
    AMD_PSP_FILE_HEADER header;
    if (size < AMD_PSP_FILE_HEADER_SIZE || !reader.read(offset, header))
        return 0;
    UINT64 next = pspPartSize(header);
    for (UINT64 i = 0; i + sizeof(AMD_PSP_FILE_PART) <= header.SignedSize; i += sizeof(AMD_PSP_FILE_PART)) {
        AMD_PSP_FILE_PART part;
        if (!reader.read((UINT64)offset + AMD_PSP_FILE_HEADER_SIZE + i, part) || part.Offset == 0)
            break;
        // The first part follows the file with the table, the others come in their order
        bool misplaced = part.Offset < next;
        if (parts.empty())
            misplaced = part.Offset != next;
        if (misplaced
            || (UINT64)part.Offset + AMD_PSP_FILE_HEADER_SIZE > size
            || parts.size() == AMD_PSP_FILE_MAX_PARTS)
            return 0;
        parts.push_back(part);
        next = (UINT64)part.Offset + AMD_PSP_FILE_HEADER_SIZE;
    }
    if (parts.empty() || !reader.read((UINT64)offset + parts.back().Offset, header))
        return 0;
    const UINT64 end = parts.back().Offset + pspPartSize(header);
    return end <= size ? (UINT32)end : 0;
}

UINT32 compressedBiosSize(const ByteReader & reader, const UINT32 offset, const UINT32 unpackedSize)
{
    AMD_COMPRESSED_BIOS_HEADER header;
    if (unpackedSize < sizeof(header) || !reader.read(offset, header))
        return unpackedSize;
    if (header.CompressedSize == 0 || header.CompressedSize > unpackedSize - sizeof(header))
        return unpackedSize;
    return (UINT32)sizeof(header) + header.CompressedSize;
}

USTATUS decompressBios(const UByteArray & fileImage, UByteArray & decompressed)
{
    if ((UINT64)fileImage.size() < sizeof(AMD_COMPRESSED_BIOS_HEADER))
        return U_BUFFER_TOO_SMALL;
    return zlibDecompress(fileImage.mid(sizeof(AMD_COMPRESSED_BIOS_HEADER)), decompressed);
}

// What the entries that name one file, at one offset and of one size, disagree in
struct FileSpecDifferences {
    bool name;
    bool type;
    bool sub;
    bool inst;
    bool rom;
    bool dir;
    bool wr;
    bool flags;
    bool rst;
    bool cpy;
    bool ro;
    bool comp;
    bool reg;
    bool dest;
};

// Compares the entries of a group with its first one. The fields only BIOS directories have count only for their
// entries
static FileSpecDifferences specDifferences(const std::vector<PSP_FILE_SPEC*> & group)
{
    FileSpecDifferences diff = FileSpecDifferences();
    const PSP_FILE_SPEC & ref = *group.front();
    for (size_t i = 1; i < group.size(); i++) {
        const PSP_FILE_SPEC & f = *group[i];
        diff.name = diff.name || ref.name != f.name;
        diff.type = diff.type || ref.type != f.type;
        diff.sub = diff.sub || ref.sub != f.sub;
        diff.inst = diff.inst || ref.inst != f.inst;
        diff.rom = diff.rom || ref.rom != f.rom;
        diff.dir = diff.dir || ref.dir != f.dir;
        diff.wr = diff.wr || ref.wr != f.wr;
        diff.flags = diff.flags || ref.flags != f.flags;
        if (!f.dir)
            continue;
        diff.rst = diff.rst || ref.rst != f.rst;
        diff.cpy = diff.cpy || ref.cpy != f.cpy;
        diff.ro = diff.ro || ref.ro != f.ro;
        diff.comp = diff.comp || ref.comp != f.comp;
        diff.reg = diff.reg || ref.reg != f.reg;
        diff.dest = diff.dest || ref.dest != f.dest;
    }
    return diff;
}

// A value the entries of a file agree in, or a star when they don't
static UString agreed(const bool differs, const UString & value)
{
    if (differs)
        return UString("*");
    return value;
}

static UString agreedYesNo(const bool differs, const bool value)
{
    const char* word = value ? "Yes" : "No";
    return agreed(differs, UString(word));
}

static const char* directoryKind(const bool biosDirectory)
{
    return biosDirectory ? "BIOS" : "PSP";
}

// The name of a file its entries give, with the subprogram and instance they agree in
static UString listedFileName(const PSP_FILE_SPEC & ref, const FileSpecDifferences & diff)
{
    UString name = ref.name;
    if (diff.name)
        name = UString("Different types from multiple parents");
    const bool numbered = diff.sub || ref.sub || diff.inst || ref.inst;
    if (!numbered || (diff.sub && diff.inst))
        return name;
    return name
        + UString(" (")
        + agreed(diff.sub, usprintf("%X", ref.sub))
        + UString(":")
        + agreed(diff.inst, usprintf("%01X", ref.inst))
        + UString(")");
}

static UString listedFileText(const PSP_FILE_SPEC & ref, const FileSpecDifferences & diff)
{
    UString text = UString("Type ") + agreed(diff.type, usprintf("%02Xh", ref.type));
    if (diff.sub || ref.sub)
        text += UString(", Subprogram ") + agreed(diff.sub, usprintf("%Xh", ref.sub));
    if (diff.inst || ref.inst)
        text += UString(", Instance ") + agreed(diff.inst, usprintf("%01Xh", ref.inst));
    return text;
}

// The fields of the entries of a file, a star where they disagree
static ItemInfo listedFileInfo(const PSP_FILE_SPEC & ref, const FileSpecDifferences & diff)
{
    ItemInfo info;
    UString type = agreed(diff.type, usprintf("%02Xh", ref.type));
    if (diff.dir)
        type += UString(" (different directories types)");
    else
        type += UString(" (") + UString(directoryKind(ref.dir)) + UString(" directory file)");
    info.text("Type", type);
    info.text("Subprogram", agreed(diff.sub, usprintf("%02Xh", ref.sub)));
    info.text("Instance", agreed(diff.inst, usprintf("%01Xh", ref.inst)));
    info.text("ROM ID", agreed(diff.rom, usprintf("%01Xh", ref.rom)));
    info.text("Writable", agreedYesNo(diff.wr, ref.wr));
    const UString flags = agreed(diff.flags, usprintf("%04Xh", ref.flags));
    if (diff.dir || !ref.dir) {
        info.text("Flags", flags);
        return info;
    }
    info.text("Reset image", agreedYesNo(diff.rst, ref.rst));
    info.text("Copy image", agreedYesNo(diff.cpy, ref.cpy));
    info.text("Read only", agreedYesNo(diff.ro, ref.ro));
    info.text("Compressed", agreedYesNo(diff.comp, ref.comp));
    info.text("Flags", flags);
    info.text("Region type", agreed(diff.reg, usprintf("%02Xh", ref.reg)));
    info.text("Destination", agreed(diff.dest, usprintf("%" PRIX64 "h", ref.dest)));
    return info;
}

// The size of a listed file in the flash, which its header can give, or the size of the compressed data behind
// the header of a compressed BIOS binary, whose entry states the uncompressed size
static UINT32 listedFileSize(const ByteReader & reader, const PSP_FILE_SPEC & f)
{
    if (f.type == AMD_BIOS_BIN && f.comp)
        return compressedBiosSize(reader, f.offset, f.size);
    if (f.size < AMD_PSP_FILE_HEADER_SIZE || !reader.fits(f.offset, AMD_PSP_FILE_HEADER_SIZE))
        return f.size;
    std::vector<AMD_PSP_FILE_PART> parts;
    const UINT32 partsEnd = pspFileParts(reader, f.offset, f.size, parts);
    if (partsEnd != 0)
        return partsEnd;
    AMD_PSP_FILE_HEADER header;
    if (reader.read(f.offset, header))
        return pspFileSize(header, f.size);
    return f.size;
}

static bool hasFileSize(const PSP_FILE_SPEC & file)
{
    return file.size != 0 && file.size != UINT32_MAX;
}

// Adds a file the entries of a group name, an item for each entry whose parent differs. A compressed BIOS binary
// is decompressed once, for the first of them
static void addListedFileGroup(ParserContext & context, const UByteArray & amdImage,
                               const std::vector<PSP_FILE_SPEC*> & group, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const ByteReader reader(amdImage);
    const PSP_FILE_SPEC & ref = *group.front();
    const FileSpecDifferences diff = specDifferences(group);
    const UString name = listedFileName(ref, diff);
    if (!hasFileSize(ref)) {
        const char* kind = directoryKind(ref.dir);
        if (diff.dir)
            kind = "PSP/BIOS";
        context.msgInfo(PspMessages::FileWithoutSize,
                        usprintf("Skipping %s directory regular file with no size: ", kind) + name,
                        model->findByBase(ref.parent, index));
        return;
    }
    ItemInfo groupInfo = listedFileInfo(ref, diff);
    const UString text = listedFileText(ref, diff);
    UINT8 subtype = Subtypes::PSPDirectory;
    if (ref.dir)
        subtype = Subtypes::BIOSDirectory;
    if (diff.dir)
        subtype = Subtypes::AnyDirectory;

    for (size_t i = 0; i < group.size(); i++) {
        const PSP_FILE_SPEC & f = *group[i];
        const UINT32 fileSize = listedFileSize(reader, f);
        UByteArray uncompressed;
        bool compressed = false;
        if (i == 0 && f.type == AMD_BIOS_BIN && f.comp) {
            // Entries naming one destination are a fact: the data's items keep their addresses
            if (f.dir && !diff.dir && !diff.dest)
                context.imageState.amd.biosImages.push_back(
                    std::make_pair(offsetToBase(context, index, f.offset), f.dest));
            USTATUS result = U_SUCCESS;
            if (!context.unpackingStopped)
                result = decompressBios(amdImage.mid(f.offset, fileSize), uncompressed);
            compressed = result == U_SUCCESS;
            if (compressed && !context.mayUnpack(index, (UINT64)uncompressed.size())) {
                uncompressed.clear();
                groupInfo.text("Compression algorithm", UString("Zlib"));
            }
            else if (compressed) {
                groupInfo.text("Compression algorithm", UString("Zlib"));
                groupInfo.size("Decompressed size", (UINT32)uncompressed.size());
            }
            else {
                (void)context.mayUnpack(index, (UINT64)uncompressed.size()); // What was unpacked before it failed
                uncompressed.clear();
                groupInfo.text("Compression algorithm", UString("unknown"));
                context.msgError(PspMessages::FileUnpackFailed,
                                 UString("Decompression failed with error: ") + errorCodeToUString(result),
                                 model->findByBase(f.parent, index));
            }
        }
        ItemInfo fileInfo = groupInfo;
        if (fileSize != f.size)
            fileInfo.size("Entry size", f.size);
        const PSP_FILE_ITEM file = { f.offset,   fileSize,     f.parent, f.type, f.dir != 0,
                                     compressed, uncompressed, name,     text,   fileInfo.toString(),
                                     subtype };

        // A file in a volume is added once the volume is parsed, into the item that holds it
        if (inAmdVolume(context, file.offset, file.size)) {
            context.imageState.amd.deferredFiles.push_back(file);
            continue;
        }
        UModelIndex fileIndex;
        pspAddFile(context, amdImage, file, index, fileIndex);
    }
}

ByteRanges pspListedRanges(const UByteArray & amdImage, const std::vector<PSP_FILE_SPEC> & files)
{
    const ByteReader reader(amdImage);
    ByteRanges ranges;
    for (size_t i = 0; i < files.size(); i++) {
        if (!hasFileSize(files[i]))
            continue;
        const UINT64 start = files[i].offset;
        ranges.push_back(std::make_pair(start, start + listedFileSize(reader, files[i])));
    }
    return ranges;
}

// Adds the files the directories parsed so far list
void pspAddListedFiles(ParserContext & context, const UByteArray & amdImage, const UModelIndex & index)
{
    // Sort files by offset, then larger size, BIOS before PSP directory, parent's base and flags. The specs
    // hold strings, so they are sorted as objects, and equal ones keep the order of their directories.
    std::stable_sort(context.imageState.amd.files.begin(), context.imageState.amd.files.end(),
                     [](const PSP_FILE_SPEC & a, const PSP_FILE_SPEC & b) {
                         if (a.offset != b.offset)
                             return a.offset < b.offset;
                         if (a.size != b.size)
                             return a.size > b.size;
                         if (a.dir != b.dir)
                             return a.dir > b.dir;
                         if (a.parent != b.parent)
                             return a.parent < b.parent;
                         return a.flags < b.flags;
                     });
    // Group identical binaries with same offset and size, drop with same parents
    UINT32 prevParentBase = UINT32_MAX;
    UINT32 prevOffset = UINT32_MAX;
    UINT32 prevSize = UINT32_MAX;
    std::vector<std::vector<PSP_FILE_SPEC*>> groups;
    for (auto & f : context.imageState.amd.files) {
        if (prevParentBase == f.parent)
            continue;
        prevParentBase = f.parent;
        if (prevOffset != f.offset || prevSize != f.size)
            groups.push_back(std::vector<PSP_FILE_SPEC*>());
        prevOffset = f.offset;
        prevSize = f.size;
        groups.back().push_back(&f);
    }
    for (size_t i = 0; i < groups.size(); i++)
        addListedFileGroup(context, amdImage, groups[i], index);
}

// Adds a PSP or BIOS directory file into the item that holds its range, and parses what is known to be in it
USTATUS pspAddFile(ParserContext & context, const UByteArray & amdImage, const PSP_FILE_ITEM & file,
                   const UModelIndex & index, UModelIndex & fileIndex)
{
    TreeModel* model = context.model;
    const UModelIndex entryIndex = model->findByBase(file.parent, index);
    const AmdItem item = { Types::PspFile, file.subtype, file.name, file.text, file.info, 0, file.size };
    USTATUS result = insertByRange(context, file.offset, item, entryIndex, fileIndex);
    if (result != U_SUCCESS)
        return result;
    pspParseFile(context, amdImage, file, fileIndex);
    return U_SUCCESS;
}

// Parses what is known to be in a PSP or BIOS directory file
void pspParseFile(ParserContext & context, const UByteArray & amdImage, const PSP_FILE_ITEM & file,
                  const UModelIndex & fileIndex)
{
    UModelIndex dumbIndex;
    context.verifyLater(ItemLists::PspFiles, fileIndex);
    if (!file.biosDirectory && file.type == AMD_EFS_BACKUP) {
        // A copy of the structure is parsed with lists of its own, the ones of the outer structure stay
        const UINT64 maxOffset = context.imageState.amd.maxOffset;
        std::vector<PSP_FILE_SPEC> filesList;
        std::vector<std::pair<UINT32, UINT32>> volumeRanges;
        std::vector<PSP_FILE_ITEM> deferredFiles;
        std::vector<std::pair<UINT32, UINT64>> biosImages;
        context.imageState.amd.files.swap(filesList);
        context.imageState.amd.volumeRanges.swap(volumeRanges);
        context.imageState.amd.deferredFiles.swap(deferredFiles);
        context.imageState.amd.biosImages.swap(biosImages);
        pspParseEFStructure(context, amdImage.mid(file.offset, file.size), 0, fileIndex, dumbIndex);
        context.imageState.amd.files.swap(filesList);
        context.imageState.amd.volumeRanges.swap(volumeRanges);
        context.imageState.amd.deferredFiles.swap(deferredFiles);
        context.imageState.amd.biosImages.swap(biosImages);
        context.imageState.amd.maxOffset = maxOffset;
    }
    else if (file.biosDirectory && file.type == AMD_BIOS_BIN) {
        if (file.compressed && !file.uncompressed.isEmpty()) {
            context.setUnpackedData(fileIndex, file.uncompressed, COMPRESSION_ALGORITHM_ZLIB);
            addPspDecompression(context, fileIndex);
            parseGenericImage(context, file.uncompressed, 0, fileIndex, dumbIndex);
        }
        else {
            parseGenericImage(context, amdImage.mid(file.offset, file.size), 0, fileIndex, dumbIndex);
        }
    }
    else {
        const UByteArray data = amdImage.mid(file.offset, file.size);
        const bool isApcb = file.biosDirectory && (file.type == AMD_BIOS_APCB || file.type == AMD_BIOS_APCB_BK);
        if (!isApcb || parseAmdApcb(context, data, fileIndex) != U_SUCCESS)
            pspAddFileParts(context, data, file, fileIndex);
    }
}

// Adds the parts of a PSP file that lists them. A part whose header states no size that fits, such as an erased
// one, stays padding
void pspAddFileParts(ParserContext & context, const UByteArray & data, const PSP_FILE_ITEM & file,
                     const UModelIndex & fileIndex)
{
    TreeModel* model = context.model;
    const ByteReader reader(data);
    std::vector<AMD_PSP_FILE_PART> parts;
    const UINT32 dataSize = (UINT32)data.size();
    if (pspFileParts(reader, 0, dataSize, parts) == 0)
        return;
    ItemInfo countInfo;
    countInfo.number("Number of parts", parts.size());
    model->addInfo(fileIndex, countInfo.toString());
    const UModelIndex table =
        model->addItem(0, Types::PspFile, file.subtype, UString("Part table"), UString(), countInfo.toString(),
                       UByteArray(), data.left(parts.front().Offset), UByteArray(), fileIndex);
    context.verifyLater(ItemLists::PspFiles, table);
    for (size_t i = 0; i < parts.size(); i++) {
        const UINT32 partOffset = parts[i].Offset;
        UINT32 partEnd = dataSize;
        if (i + 1 < parts.size())
            partEnd = parts[i + 1].Offset;
        const UINT32 maxSize = partEnd - partOffset;
        AMD_PSP_FILE_HEADER header = { };
        (void)reader.read(partOffset, header);
        UINT32 partSize = 0;
        if (pspPartSize(header) >= AMD_PSP_FILE_HEADER_SIZE && pspPartSize(header) <= maxSize) {
            partSize = (UINT32)pspPartSize(header);
            ItemInfo info;
            info.hex("Part number", parts[i].Number);
            addPspFileHeader(info, header);
            const UModelIndex part = model->addItem(
                partOffset, Types::PspFile, file.subtype, file.name, usprintf("Part %Xh", parts[i].Number),
                info.toString(), UByteArray(), data.mid(partOffset, partSize), UByteArray(), fileIndex);
            context.verifyLater(ItemLists::PspFiles, part);
        }
        if (partSize < maxSize)
            addPadding(model, partOffset + partSize, data.mid(partOffset + partSize, maxSize - partSize),
                       fileIndex);
    }
}

// Finds the next PSP file in data of an AMD image that no directory lists: a compressed BIOS binary, whose stream
// ends at the size in front of it, or a signed file, which the next item can cut off. A broken stream ends the
// search for BIOS binaries, as trying one at every offset would take too long
bool pspNextUnlistedFile(const UByteArray & data, const UINT32 dataOffset, const UINT32 start,
                         bool & searchBinaries, PSP_FILE_ITEM & file)
{
    const ByteReader reader(data);
    const UINT32 dataSize = (UINT32)data.size();
    const UINT32 misaligned = ((UINT64)dataOffset + start) % AMD_PSP_FILE_HEADER_SIZE;
    UINT64 first = start;
    if (misaligned)
        first += AMD_PSP_FILE_HEADER_SIZE - misaligned;
    for (UINT64 i = first; reader.fits(i, AMD_PSP_FILE_HEADER_SIZE); i += AMD_PSP_FILE_HEADER_SIZE) {
        const UINT32 offset = (UINT32)i;
        const UINT32 maxSize = dataSize - offset;
        AMD_PSP_FILE_HEADER header = { };
        (void)reader.read(i, header);
        if (header.Signature == AMD_PSP_FILE_HEADER_SIGNATURE) {
            const UINT64 size = pspPartSize(header);
            const UINT64 signedEnd = (UINT64)AMD_PSP_FILE_HEADER_SIZE + header.SignedSize;
            if (header.SignedSize == 0 || size < signedEnd || size > signedEnd + AMD_PSP_SIGNATURE_SIZE_RSA4096)
                continue;
            ItemInfo info;
            addPspFileHeader(info, header);
            if (size > maxSize)
                info.phrases("Size in header",
                             usprintf("%Xh (%u), cut off by the next item", (UINT32)size, (UINT32)size));
            file = PSP_FILE_ITEM();
            file.offset = offset;
            file.size = (UINT32)std::min(size, (UINT64)maxSize);
            file.subtype = Subtypes::UnlistedPspFile;
            file.name = UString("Signed PSP file");
            file.info = info.toString();
            return true;
        }
        if (!searchBinaries || (dataOffset + i) % AMD_DIRECTORY_ALIGNMENT != 0)
            continue;
        AMD_COMPRESSED_BIOS_HEADER binaryHeader = { };
        AMD_COMPRESSED_BIOS_HEADER onlySize = AMD_COMPRESSED_BIOS_HEADER();
        (void)reader.read(i, binaryHeader);
        const UINT32 binarySize = binaryHeader.CompressedSize;
        onlySize.CompressedSize = binarySize;
        if (binarySize == 0
            || binarySize > maxSize - AMD_PSP_FILE_HEADER_SIZE
            || memcmp(&binaryHeader, &onlySize, sizeof(onlySize)) != 0)
            continue;
        UByteArray uncompressed;
        UINT32 streamSize = 0;
        const USTATUS result =
            zlibDecompress(data.mid(offset + AMD_PSP_FILE_HEADER_SIZE, binarySize), uncompressed, &streamSize);
        if (result != U_SUCCESS || streamSize != binarySize) {
            searchBinaries = false;
            continue;
        }
        file = PSP_FILE_ITEM();
        file.offset = offset;
        file.size = AMD_PSP_FILE_HEADER_SIZE + binarySize;
        file.type = AMD_BIOS_BIN;
        file.biosDirectory = true;
        file.compressed = true;
        file.uncompressed = uncompressed;
        file.subtype = Subtypes::UnlistedPspFile;
        file.name = UString("BIOS binary");
        ItemInfo info;
        info.text("Compression algorithm", UString("Zlib"));
        info.size("Decompressed size", (UINT32)uncompressed.size());
        file.info = info.toString();
        return true;
    }
    return false;
}

// The NVRAM volume that shares bytes with a file
static UModelIndex nvramVolumeOf(ParserContext & context, const PSP_FILE_ITEM & file, const UModelIndex & index)
{
    const TreeModel* model = context.model;
    const std::vector<std::pair<UINT32, UINT32>> & ranges = context.imageState.amd.volumeRanges;
    const UINT64 end = (UINT64)file.offset + file.size;
    for (size_t i = 0; i < ranges.size(); i++) {
        if (file.offset >= ranges[i].second || ranges[i].first >= end)
            continue;
        const UModelIndex volume = model->findByBase(model->base(index) + ranges[i].first, index);
        if (model->type(volume) == Types::Volume && model->subtype(volume) == Subtypes::NvramVolume)
            return volume;
    }
    return UModelIndex();
}

// The volume that a part of the BIOS begins in: its start-up firmware, its data for waking from S3, or its binary
static UModelIndex volumeOfBiosPart(ParserContext & context, const PSP_FILE_ITEM & file, const UModelIndex & index)
{
    bool isPart = file.type == AMD_FW_BIOS_RTM || file.type == AMD_SEV_DRIVER;
    if (file.biosDirectory)
        isPart = file.type == AMD_BIOS_BIN;
    if (!isPart)
        return UModelIndex();
    const std::vector<std::pair<UINT32, UINT32>> & ranges = context.imageState.amd.volumeRanges;
    for (size_t i = 0; i < ranges.size(); i++) {
        if (file.offset < ranges[i].first || file.offset >= ranges[i].second)
            continue;
        const UModelIndex volume = context.model->findByBase(context.model->base(index) + ranges[i].first, index);
        if (context.model->type(volume) == Types::Volume)
            return volume;
    }
    return UModelIndex();
}

// Adds a PSP file that waited for the volumes as an item. The entries for the BIOS NV storage divide an NVRAM
// volume by ranges that don't follow the stores in it, or begin in front of it. Those for a part of the BIOS can
// begin between the items of a volume, and end behind it. For one that can't be an item there, the volume shows
// what is in it, and is returned
static UModelIndex addDeferredFile(ParserContext & context, const UByteArray & amdImage,
                                   const PSP_FILE_ITEM & file, const UModelIndex & index)
{
    const size_t messageCount = context.messageCount();
    UModelIndex fileIndex;
    const USTATUS result = pspAddFile(context, amdImage, file, index, fileIndex);
    if (result == U_SUCCESS) {
        context.addPin(fileIndex, PinReasons::LocatedByAddress);
        parseAmdRawAreas(context, fileIndex);
        parseGaps(context, context.model->parent(fileIndex), false, false);
        return UModelIndex();
    }
    if (result != U_INVALID_PARAMETER)
        return UModelIndex();
    UModelIndex volume = volumeOfBiosPart(context, file, index);
    if (file.biosDirectory && file.type == AMD_BIOS_NV_ST)
        volume = nvramVolumeOf(context, file, index);
    if (volume.isValid())
        context.dropMessagesAfter(messageCount);
    return volume;
}

// Adds a line about a file to the item that shows what is in it
static void addFileNote(TreeModel* model, const PSP_FILE_ITEM & file, const bool exact, const UModelIndex & index)
{
    const UString label = itemSubtypeToUString(Types::PspFile, file.subtype) + UString(" file");
    UString value = usprintf("offset %Xh, ", file.offset);
    if (!exact)
        value += usprintf("size %Xh, ", file.size);
    value += file.name + UString(", ") + file.text;
    ItemInfo fileInfo;
    fileInfo.phrases(label.toLocal8Bit(), value);
    // Parts added after the note start with a line break
    model->addInfoLine(index, fileInfo.lines());
}

bool pspListsItem(ParserContext & context, const UModelIndex & index)
{
    const TreeModel* model = context.model;
    const std::vector<PSP_FILE_ITEM> & files = context.imageState.amd.deferredFiles;
    if (files.empty() || !model->inImage(index))
        return false;
    const UINT32 base = model->base(index);
    const UINT32 size = model->fullSize(index);
    for (size_t i = 0; i < files.size(); i++) {
        if (files[i].size == size && offsetToBase(context, index, files[i].offset) == base)
            return true;
    }
    return false;
}

// Adds the PSP files in volumes once the volumes are parsed: into the deepest item that holds each, padded
// around. Padding of exactly its range becomes the file. An item that already shows what the file holds gets a
// note about it: another one of its range, one with decompressed contents, or a volume that starts with it or
// shares the BIOS NV storage with it. The directories give the addresses of them all, so they are pinned.
void pspAddDeferredFiles(ParserContext & context, const UByteArray & amdImage, const UModelIndex & index)
{
    TreeModel* model = context.model;
    std::vector<PSP_FILE_ITEM> files;
    files.swap(context.imageState.amd.deferredFiles);
    UINT32 notedOffset = UINT32_MAX;
    UINT32 notedSize = 0;
    context.imageState.amd.insertAnywhere = true;
    for (size_t i = 0; i < files.size(); i++) {
        const PSP_FILE_ITEM & file = files[i];
        const UINT32 base = model->base(index) + file.offset;
        UModelIndex found;
        const bool inItem = U_SUCCESS == findByRange(context, base, file.size, index, found)
            && found.isValid()
            && model->type(found) != Types::PspFile;
        const bool sameStart = inItem && model->base(found) == base;
        const bool exact = sameStart && model->fullSize(found) == file.size;
        const bool volumeStart = sameStart && model->type(found) == Types::Volume;
        const bool unpacked = inItem && model->rowCount(found) > 0 && model->compressed(model->index(0, 0, found));
        if (exact && model->type(found) == Types::Padding && model->rowCount(found) == 0) {
            model->setType(found, Types::PspFile);
            model->setSubtype(found, file.subtype);
            model->setName(found, file.name);
            model->setText(found, file.text);
            model->setInfo(found, file.info);
            pspParseFile(context, amdImage, file, found);
            parseAmdRawAreas(context, found);
            context.addPin(found, PinReasons::LocatedByAddress);
            continue;
        }

        UModelIndex shownIn = found;
        if (!exact && !volumeStart && !unpacked)
            shownIn = addDeferredFile(context, amdImage, file, index);
        if (!shownIn.isValid())
            continue;
        context.addPin(shownIn, PinReasons::LocatedByAddress);
        if (model->type(shownIn) == Types::Volume) {
            ItemInfo entryInfo;
            entryInfo.phrases("In volume",
                              usprintf("offset %Xh, ", model->base(shownIn) - model->base(index))
                                  + model->name(shownIn));
            model->addInfoLine(model->findByBase(file.parent, index), entryInfo.lines());
        }
        if (file.offset == notedOffset && file.size == notedSize)
            continue;
        addFileNote(model, file, exact, shownIn);
        notedOffset = file.offset;
        notedSize = file.size;
    }
    context.imageState.amd.insertAnywhere = false;
}

void addPspDecompression(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const std::vector<std::pair<UINT32, UINT64>> & biosImages = context.imageState.amd.biosImages;
    if (!model->inImage(index))
        return;
    const UINT64 base = model->base(index);
    const UINT64 end = base + model->fullSize(index);
    for (size_t i = 0; i < biosImages.size(); i++) {
        if (biosImages[i].first >= base && biosImages[i].first < end) {
            PSP_DECOMPRESSION_RECORD pspRecord = { };
            pspRecord.destination = biosImages[i].second;
            model->addRecord(index, pspRecord);
            return;
        }
    }
}
