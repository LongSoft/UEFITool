/* volumeversion.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "volumeversion.h"

#include <algorithm>
#include <cstddef>
#include <vector>

#include "bytereader.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_section.h"
#include "formats/uefi/uefi_volume.h"
#include "types.h"
#include "utility.h"

static VersionProblem problemAt(const UModelIndex & item, const UString & text)
{
    const VersionProblem problem = { item, text };
    return problem;
}

// Collects the files of a type, wherever they are in an item
static void collectFiles(const TreeModel & model, const UModelIndex & index, const UINT8 type,
                         std::vector<UModelIndex> & files)
{
    if (model.type(index) == Types::File && model.subtype(index) == type)
        files.push_back(index);
    for (int i = 0; i < model.rowCount(index); i++)
        collectFiles(model, model.index(i, 0, index), type, files);
}

static bool holdsGuid(const UByteArray & data, const UByteArray & guid)
{
    const char* const end = data.constData() + data.size();
    return std::search(data.constData(), end, guid.constData(), guid.constData() + guid.size()) != end;
}

// Whether the code of a file holds a GUID. A core can come with a volume of drivers, whose code says nothing
// about its own
static bool holdsGuidInCode(const TreeModel & model, const UModelIndex & index, const UByteArray & guid)
{
    const UINT8 type = model.type(index);
    const UINT8 subtype = model.subtype(index);
    if (type == Types::Volume)
        return false;
    const bool isCode = subtype == EFI_SECTION_PE32 || subtype == EFI_SECTION_TE || subtype == EFI_SECTION_PIC;
    if (type == Types::Section && isCode)
        return holdsGuid(model.body(index), guid);
    bool isFound = false;
    for (int i = 0; i < model.rowCount(index) && !isFound; i++)
        isFound = holdsGuidInCode(model, model.index(i, 0, index), guid);
    return isFound;
}

static bool isPlainVersion2(const TreeModel & model, const UModelIndex & volume)
{
    const UByteArray header = model.header(volume);
    EFI_FIRMWARE_VOLUME_HEADER volumeHeader = { };
    const int offset = (int)offsetof(EFI_FIRMWARE_VOLUME_HEADER, FileSystemGuid);
    return model.type(volume) == Types::Volume
        && ByteReader(header).read(0, volumeHeader)
        && volumeHeader.Revision == 2
        && header.mid(offset, (int)sizeof(EFI_GUID)) == EFI_FIRMWARE_FILE_SYSTEM2_GUID;
}

// A large file of version 2 has a header that version 3 reads in another way. Invalid if there is none
static UModelIndex largeFileIn(const TreeModel & model, const UModelIndex & volume)
{
    for (int i = 0; i < model.rowCount(volume); i++) {
        const UModelIndex file = model.index(i, 0, volume);
        const UByteArray fileHeader = model.header(file);
        EFI_FFS_FILE_HEADER header = { };
        const bool isFile = model.type(file) == Types::File && ByteReader(fileHeader).read(0, header);
        if (isFile && (header.Attributes & FFS_ATTRIB_LARGE_FILE) != 0)
            return file;
    }
    return UModelIndex();
}

// A section with a size that is the mark of the longer header in version 3, which reads another size then. Volumes
// in the volume have versions of their own. Invalid if there is none
static UModelIndex markedSectionIn(const TreeModel & model, const UModelIndex & index)
{
    for (int i = 0; i < model.rowCount(index); i++) {
        const UModelIndex child = model.index(i, 0, index);
        if (model.type(child) == Types::Volume)
            continue;
        const UByteArray sectionHeader = model.header(child);
        EFI_COMMON_SECTION_HEADER header = { };
        const bool isSection = model.type(child) == Types::Section && ByteReader(sectionHeader).read(0, header);
        if (isSection && uint24ToUint32(header.Size) == EFI_SECTION2_IS_USED)
            return child;
        const UModelIndex inside = markedSectionIn(model, child);
        if (inside.isValid())
            return inside;
    }
    return UModelIndex();
}

VersionProblem problemOfVersion3(const TreeModel & model, const UModelIndex & volume,
                                 const std::set<const void*> & changingCores)
{
    if (!isPlainVersion2(model, volume))
        return problemAt(volume,
                         UString("The volume isn't a standard FFSv2 one, and only those can become FFSv3"));
    const UModelIndex largeFile = largeFileIn(model, volume);
    if (largeFile.isValid())
        return problemAt(largeFile, UString("The volume has a large file of a form that only FFSv2 has"));
    const UModelIndex markedSection = markedSectionIn(model, volume);
    if (markedSection.isValid())
        return problemAt(markedSection,
                         UString("The volume has a section of FFFFFFh bytes, which marks a larger one in FFSv3"));
    return problemOfCores(model, volume, changingCores);
}

VersionProblem problemOfCores(const TreeModel & model, const UModelIndex & volume,
                              const std::set<const void*> & changingCores)
{
    std::vector<UModelIndex> ownCores;
    collectFiles(model, volume, EFI_FV_FILETYPE_SECURITY_CORE, ownCores);
    collectFiles(model, volume, EFI_FV_FILETYPE_PEI_CORE, ownCores);
    if (!ownCores.empty())
        return problemAt(ownCores[0],
                         UString("The volume has a SEC or PEI core, which firmware finds in ways of its own"));

    const struct {
        UINT8 type;
        const char* name;
    } cores[] = { { EFI_FV_FILETYPE_PEI_CORE, "PEI core" }, { EFI_FV_FILETYPE_DXE_CORE, "DXE core" } };
    for (size_t i = 0; i < sizeof(cores) / sizeof(cores[0]); i++) {
        std::vector<UModelIndex> files;
        collectFiles(model, model.index(0, 0), cores[i].type, files);
        if (files.empty())
            return problemAt(volume,
                             usprintf("The image has no %s, so nothing tells whether its firmware can read FFSv3",
                                      cores[i].name));
        for (size_t k = 0; k < files.size(); k++) {
            const bool isChanging = changingCores.count(files[k].internalPointer()) > 0;
            if (!isChanging && !holdsGuidInCode(model, files[k], EFI_FIRMWARE_FILE_SYSTEM3_GUID))
                return problemAt(files[k], usprintf("The %s can't read FFSv3", cores[i].name));
        }
    }
    return problemAt(UModelIndex(), UString());
}

UByteArray withVersion3(const UByteArray & volume)
{
    const int offset = (int)offsetof(EFI_FIRMWARE_VOLUME_HEADER, FileSystemGuid);
    const int end = offset + (int)sizeof(EFI_GUID);
    if (volume.size() < end)
        return volume;
    return volume.left(offset) + EFI_FIRMWARE_FILE_SYSTEM3_GUID + volume.mid(end);
}
