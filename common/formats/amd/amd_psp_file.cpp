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
#include "../../ffs.h"
#include "../../iteminfo.h"
#include "../../messagenumbers.h"
#include "../../parsercontext.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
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
    return entrySize - header.SizeInFlash >= signatureSize ? header.SizeInFlash + signatureSize
                                                           : header.SizeInFlash;
}

// The size of a signed file that is a part of a PSP file, or of the first file in front of the parts
static UINT64 pspPartSize(const AMD_PSP_FILE_HEADER & header)
{
    if (header.SizeInFlash != 0)
        return header.SizeInFlash;
    return (UINT64)AMD_PSP_FILE_HEADER_SIZE
        + header.SignedSize
        + (header.SignatureType == AMD_PSP_SIGNATURE_TYPE_RSA4096 ? AMD_PSP_SIGNATURE_SIZE_RSA4096
                                                                  : AMD_PSP_SIGNATURE_SIZE_RSA2048);
}

static UString pspFileHeaderInfo(const AMD_PSP_FILE_HEADER & header)
{
    UString info = usprintf("Signed size: %Xh (%u)\nCompressed: %s\n", header.SignedSize, header.SignedSize,
                            header.Compressed != 0 ? "Yes" : "No");
    if (header.Compressed != 0)
        info += usprintf("Uncompressed size: %Xh (%u)\n", header.UncompressedSize, header.UncompressedSize);
    return info;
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
        if ((parts.empty() ? part.Offset != next : part.Offset < next)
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

USTATUS decompressBios(const UByteArray & fileImage, UByteArray & decompressed)
{
    USTATUS result;

    if (fileImage.size() < 256) {
        return U_BUFFER_TOO_SMALL;
    }
    result = zlibDecompress(fileImage.mid(256, fileImage.size() - 256), decompressed);
    if (result) {
        return result;
    }

    return U_SUCCESS;
}

// Adds the files the directories parsed so far list
void pspAddListedFiles(ParserContext & context, const UByteArray & amdImage, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const ByteReader reader(amdImage);
    USTATUS result;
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
    UINT32 prevParentBase, prevOffset, prevSize;
    prevParentBase = prevOffset = prevSize = UINT32_MAX;
    std::vector<std::vector<PSP_FILE_SPEC*>> quantiList;
    for (auto & f : context.imageState.amd.files) {
        if (prevParentBase == f.parent)
            continue;
        prevParentBase = f.parent;
        if (prevOffset != f.offset || prevSize != f.size)
            quantiList.push_back(std::vector<PSP_FILE_SPEC*>());
        prevOffset = f.offset;
        prevSize = f.size;
        quantiList.back().push_back(&f);
    }
    // This complicated logic is only to get informed
    // about duplicated binaries properties are identical or not
    for (const auto & qf : quantiList) {
        int nameDiff, typeDiff, subDiff, instDiff, romDiff, dirDiff, wrDiff, flagsDiff, rstDiff, cpyDiff, roDiff,
            compDiff, regDiff, destDiff;
        bool first = true;
        PSP_FILE_SPEC ref;
        for (const auto* f : qf) {
            if (first) {
                ref = *f;
                nameDiff = typeDiff = subDiff = instDiff = romDiff = dirDiff = wrDiff = flagsDiff = rstDiff =
                    cpyDiff = roDiff = compDiff = regDiff = destDiff = 0;
                first = false;
            }
            else {
                nameDiff += ref.name == f->name ? 0 : 1;
                typeDiff += ref.type == f->type ? 0 : 1;
                subDiff += ref.sub == f->sub ? 0 : 1;
                instDiff += ref.inst == f->inst ? 0 : 1;
                romDiff += ref.rom == f->rom ? 0 : 1;
                dirDiff += ref.dir == f->dir ? 0 : 1;
                wrDiff += ref.wr == f->wr ? 0 : 1;
                flagsDiff += ref.flags == f->flags ? 0 : 1;
                if (f->dir) {
                    rstDiff += ref.rst == f->rst ? 0 : 1;
                    cpyDiff += ref.cpy == f->cpy ? 0 : 1;
                    roDiff += ref.ro == f->ro ? 0 : 1;
                    compDiff += ref.comp == f->comp ? 0 : 1;
                    regDiff += ref.reg == f->reg ? 0 : 1;
                    destDiff += ref.dest == f->dest ? 0 : 1;
                }
            }
        }
        UString nameStr = nameDiff ? "Different types from multiple parents" : ref.name;
        if ((subDiff || ref.sub || instDiff || ref.inst) && !(subDiff && instDiff)) {
            nameStr += " ("
                + UString(subDiff ? "*" : usprintf("%X", ref.sub))
                + ":"
                + UString(instDiff ? "*" : usprintf("%01X", ref.inst))
                + ")";
        }
        if (ref.size == 0 || ref.size == UINT32_MAX) {
            context.msgInfo(PspMessages::FileWithoutSize,
                            usprintf("Skipping %s directory regular file with no size: ",
                                     dirDiff ? "PSP/BIOS" : (ref.dir ? "BIOS" : "PSP"))
                                + nameStr,
                            model->findByBase(ref.parent, index));
            continue;
        }
        UString typeStr = "Type: " + UString(typeDiff ? "*" : usprintf("%02Xh", ref.type));
        typeStr += dirDiff ? " (different directories types)"
                           : usprintf(" (%s directory file)", ref.dir ? "BIOS" : "PSP");
        const UString subStr = "Subprogram: " + UString(subDiff ? "*" : usprintf("%02Xh", ref.sub));
        const UString instStr = "Instance: " + UString(instDiff ? "*" : usprintf("%01Xh", ref.inst));
        const UString romStr = "ROM ID: " + UString(romDiff ? "*" : usprintf("%01Xh", ref.rom));
        const UString wrStr = "Writable: " + UString(wrDiff ? "*" : ref.wr ? "Yes" : "No");
        const UString flagsStr = "Flags: " + UString(flagsDiff ? "*" : usprintf("%04Xh", ref.flags));
        UString infoStr = typeStr + "\n" + subStr + "\n" + instStr + "\n" + romStr + "\n" + wrStr + "\n";
        if (!dirDiff && ref.dir) {
            const UString rstStr = "Reset image: " + UString(rstDiff ? "*" : ref.rst ? "Yes" : "No");
            const UString cpyStr = "Copy image: " + UString(cpyDiff ? "*" : ref.cpy ? "Yes" : "No");
            const UString roStr = "Read only: " + UString(roDiff ? "*" : ref.ro ? "Yes" : "No");
            const UString compStr = "Compressed: " + UString(compDiff ? "*" : ref.comp ? "Yes" : "No");
            const UString regStr = "Region type: " + UString(regDiff ? "*" : usprintf("%02Xh", ref.reg));
            const UString destStr = "Destination: " + UString(destDiff ? "*" : usprintf("%" PRIX64 "h", ref.dest));
            infoStr += rstStr
                + "\n"
                + cpyStr
                + "\n"
                + roStr
                + "\n"
                + compStr
                + "\n"
                + flagsStr
                + "\n"
                + regStr
                + "\n"
                + destStr
                + "\n";
        }
        else
            infoStr += flagsStr + "\n";
        UString textStr = "Type " + UString(typeDiff ? "*" : usprintf("%02Xh", ref.type));
        if (subDiff || ref.sub)
            textStr += ", Subprogram " + UString(subDiff ? "*" : usprintf("%Xh", ref.sub));
        if (instDiff || ref.inst)
            textStr += ", Instance " + UString(instDiff ? "*" : usprintf("%01Xh", ref.inst));
        first = true;
        const UINT8 subtype =
            dirDiff ? Subtypes::AnyDirectory : (ref.dir ? Subtypes::BIOSDirectory : Subtypes::PSPDirectory);
        for (const auto* f : qf) {
            UINT32 fileSize = f->size;
            UString entrySizeInfo;
            const bool hasHeader =
                f->size >= AMD_PSP_FILE_HEADER_SIZE && reader.fits(f->offset, AMD_PSP_FILE_HEADER_SIZE);
            if (f->type == AMD_BIOS_BIN && f->comp) {
                // A compressed BIOS binary has a header with the size of the data after it,
                // its entry states the uncompressed size
                UINT32 dataSize = 0;
                if (hasHeader)
                    (void)reader.read((UINT64)f->offset + 0x14, dataSize);
                if (dataSize > 0 && dataSize <= f->size - AMD_PSP_FILE_HEADER_SIZE)
                    fileSize = AMD_PSP_FILE_HEADER_SIZE + dataSize;
            }
            else if (hasHeader) {
                AMD_PSP_FILE_HEADER header;
                std::vector<AMD_PSP_FILE_PART> parts;
                const UINT32 partsEnd = pspFileParts(reader, f->offset, f->size, parts);
                if (partsEnd != 0)
                    fileSize = partsEnd;
                else if (reader.read(f->offset, header))
                    fileSize = pspFileSize(header, f->size);
            }
            if (fileSize != f->size)
                entrySizeInfo = usprintf("Entry size: %Xh (%u)\n", f->size, f->size);

            // Preprocess special file types
            UByteArray uncompressed;
            bool compressed = false;
            if (first) {
                first = false;
                if (f->type == AMD_BIOS_BIN && f->comp) {
                    // Entries naming one destination are a fact: the data's items keep their addresses
                    if (f->dir && !dirDiff && !destDiff)
                        context.imageState.amd.biosImages.push_back(
                            std::make_pair(offsetToBase(context, index, f->offset), f->dest));
                    result = decompressBios(amdImage.mid(f->offset, fileSize), uncompressed);
                    if (result == U_SUCCESS) {
                        compressed = true;
                        infoStr += usprintf("Compression algorithm: Zlib\nDecompressed size: %Xh (%u)\n",
                                            (UINT32)uncompressed.size(), (UINT32)uncompressed.size());
                    }
                    else {
                        infoStr += "Compression algorithm: unknown\n";
                        context.msgError(PspMessages::FileUnpackFailed,
                                         UString("Decompression failed with error: ") + errorCodeToUString(result),
                                         model->findByBase(f->parent, index));
                    }
                }
            }
            const PSP_FILE_ITEM file = { f->offset,  fileSize,     f->parent, f->type, f->dir != 0,
                                         compressed, uncompressed, nameStr,   textStr, infoStr + entrySizeInfo,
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
}

// Adds a PSP or BIOS directory file into the item that holds its range, and parses what is known to be in it
USTATUS pspAddFile(ParserContext & context, const UByteArray & amdImage, const PSP_FILE_ITEM & file,
                   const UModelIndex & index, UModelIndex & fileIndex)
{
    TreeModel* model = context.model;
    const UModelIndex entryIndex = model->findByBase(file.parent, index);
    USTATUS result = insertByRange(context, file.offset, Types::PspFile, file.subtype, file.name, file.text,
                                   file.info, 0, file.size, 0, entryIndex, fileIndex);
    if (result != U_SUCCESS)
        return result;
    pspParseFile(context, amdImage, file, fileIndex);
    return U_SUCCESS;
}

// Parses what is known to be in a PSP or BIOS directory file
void pspParseFile(ParserContext & context, const UByteArray & amdImage, const PSP_FILE_ITEM & file,
                  const UModelIndex & fileIndex)
{
    TreeModel* model = context.model;
    UModelIndex dumbIndex;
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
            model->setUncompressedData(fileIndex, file.uncompressed);
            model->setCompressed(fileIndex, true);
            context.addPspDecompression(fileIndex);
            context.parseGenericImage(file.uncompressed, 0, fileIndex, dumbIndex);
        }
        else {
            context.parseGenericImage(amdImage.mid(file.offset, file.size), 0, fileIndex, dumbIndex);
        }
    }
    else {
        pspAddFileParts(context, amdImage.mid(file.offset, file.size), file, fileIndex);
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
    const UString countInfo = usprintf("Number of parts: %u\n", (UINT32)parts.size());
    model->addInfo(fileIndex, countInfo);
    model->addItem(0, Types::PspFile, file.subtype, UString("Part table"), UString(), countInfo, UByteArray(),
                   data.left(parts.front().Offset), UByteArray(), Fixed, fileIndex);
    for (size_t i = 0; i < parts.size(); i++) {
        const UINT32 partOffset = parts[i].Offset;
        const UINT32 maxSize = (i + 1 < parts.size() ? parts[i + 1].Offset : dataSize) - partOffset;
        AMD_PSP_FILE_HEADER header;
        (void)reader.read(partOffset, header);
        UINT32 partSize = 0;
        if (pspPartSize(header) >= AMD_PSP_FILE_HEADER_SIZE && pspPartSize(header) <= maxSize) {
            partSize = (UINT32)pspPartSize(header);
            const UString info = usprintf("Part number: %Xh\n", parts[i].Number) + pspFileHeaderInfo(header);
            model->addItem(partOffset, Types::PspFile, file.subtype, file.name,
                           usprintf("Part %Xh", parts[i].Number), info, UByteArray(),
                           data.mid(partOffset, partSize), UByteArray(), Fixed, fileIndex);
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
                         PSP_FILE_ITEM & file)
{
    const ByteReader reader(data);
    const UINT32 dataSize = (UINT32)data.size();
    const UINT32 misaligned = ((UINT64)dataOffset + start) % AMD_PSP_FILE_HEADER_SIZE;
    bool searchBinaries = true;
    for (UINT64 i = (UINT64)start + (misaligned ? AMD_PSP_FILE_HEADER_SIZE - misaligned : 0);
         reader.fits(i, AMD_PSP_FILE_HEADER_SIZE); i += AMD_PSP_FILE_HEADER_SIZE) {
        const UINT32 offset = (UINT32)i;
        const UINT32 maxSize = dataSize - offset;
        AMD_PSP_FILE_HEADER header;
        (void)reader.read(i, header);
        if (header.Signature == AMD_PSP_FILE_HEADER_SIGNATURE) {
            const UINT64 size = pspPartSize(header);
            const UINT64 signedEnd = (UINT64)AMD_PSP_FILE_HEADER_SIZE + header.SignedSize;
            if (header.SignedSize == 0 || size < signedEnd || size > signedEnd + AMD_PSP_SIGNATURE_SIZE_RSA4096)
                continue;
            UString info = pspFileHeaderInfo(header);
            if (size > maxSize)
                info +=
                    usprintf("Size in header: %Xh (%u), cut off by the next item\n", (UINT32)size, (UINT32)size);
            file = PSP_FILE_ITEM();
            file.offset = offset;
            file.size = (UINT32)std::min(size, (UINT64)maxSize);
            file.subtype = Subtypes::UnlistedPspFile;
            file.name = UString("Signed PSP file");
            file.info = info;
            return true;
        }
        if (!searchBinaries || (dataOffset + i) % AMD_DIRECTORY_ALIGNMENT != 0)
            continue;
        AMD_COMPRESSED_BIOS_HEADER binaryHeader, onlySize = AMD_COMPRESSED_BIOS_HEADER();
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
        file.info = usprintf("Compression algorithm: Zlib\nDecompressed size: %Xh (%u)\n",
                             (UINT32)uncompressed.size(), (UINT32)uncompressed.size());
        return true;
    }
    return false;
}

// Adds the PSP files in volumes once the volumes are parsed: into the deepest item that holds each, padded
// around. Padding of exactly its range becomes the file. Another item of its range, or one holding it with
// decompressed contents, which already show what the file holds, gets a note about it.
void pspAddDeferredFiles(ParserContext & context, const UByteArray & amdImage, const UModelIndex & index)
{
    TreeModel* model = context.model;
    std::vector<PSP_FILE_ITEM> files;
    files.swap(context.imageState.amd.deferredFiles);
    UINT32 notedOffset = UINT32_MAX, notedSize = 0;
    context.imageState.amd.insertAnywhere = true;
    for (size_t i = 0; i < files.size(); i++) {
        const PSP_FILE_ITEM & file = files[i];
        const UINT32 base = model->base(index) + file.offset;
        UModelIndex found;
        if (U_SUCCESS != findByRange(context, base, file.size, index, found)
            || !found.isValid()
            || model->type(found) == Types::PspFile) {
            UModelIndex fileIndex;
            if (U_SUCCESS == pspAddFile(context, amdImage, file, index, fileIndex))
                context.parseGaps(model->parent(fileIndex), false, false);
            continue;
        }
        const bool exact = model->base(found) == base && model->fullSize(found) == file.size;
        if (exact && model->type(found) == Types::Padding && model->rowCount(found) == 0) {
            model->setType(found, Types::PspFile);
            model->setSubtype(found, file.subtype);
            model->setName(found, file.name);
            model->setText(found, file.text);
            model->setInfo(found, file.info);
            pspParseFile(context, amdImage, file, found);
        }
        else if (exact || (model->rowCount(found) > 0 && model->compressed(model->index(0, 0, found)))) {
            if (file.offset != notedOffset || file.size != notedSize) {
                const UString label = itemSubtypeToUString(Types::PspFile, file.subtype) + UString(" file");
                const UString value =
                    usprintf("offset %Xh, ", file.offset) + file.name + UString(", ") + file.text;
                ItemInfo fileInfo;
                fileInfo.phrases(label.toLocal8Bit(), value);
                // Parts added after the note start with a line break
                model->addInfoLine(found, fileInfo.lines());
                notedOffset = file.offset;
                notedSize = file.size;
            }
        }
        else {
            UModelIndex fileIndex;
            if (U_SUCCESS == pspAddFile(context, amdImage, file, index, fileIndex))
                context.parseGaps(model->parent(fileIndex), false, false);
        }
    }
    context.imageState.amd.insertAnywhere = false;
}
