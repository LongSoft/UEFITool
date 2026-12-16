/* uefi_build_path.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The reader of the build paths of PE and TE images.
 */

#include "uefi_build_path.h"

#include <algorithm>
#include <cctype>
#include <vector>

#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"

// A name of hexadecimal digits alone is a hash from this length on
#define MIN_HASH_NAME_SIZE 16

static std::string printablePath(const ByteReader & reader, const UINT64 offset, const UINT64 size)
{
    std::string path;
    UINT8 character = 0;
    const UINT64 length = std::min(size, (UINT64)MAX_BUILD_PATH_SIZE);
    while (path.size() < length && reader.read(offset + path.size(), character)) {
        if (character < ' ' || character > '~')
            break;
        path += (char)character;
    }
    return path;
}

static std::string pathOfCodeView(const ByteReader & reader, const UINT64 offset, const UINT32 size)
{
    UINT32 signature = 0;
    if (!reader.read(offset, signature))
        return std::string();
    UINT32 pathOffset = 0;
    switch (signature) {
        case CODEVIEW_SIGNATURE_RSDS: pathOffset = sizeof(EFI_IMAGE_DEBUG_CODEVIEW_RSDS_ENTRY); break;
        case CODEVIEW_SIGNATURE_NB10: pathOffset = sizeof(EFI_IMAGE_DEBUG_CODEVIEW_NB10_ENTRY); break;
        case CODEVIEW_SIGNATURE_MTOC: pathOffset = sizeof(EFI_IMAGE_DEBUG_CODEVIEW_MTOC_ENTRY); break;
    }
    if (pathOffset == 0 || size <= pathOffset)
        return std::string();
    return printablePath(reader, offset + pathOffset, size - pathOffset);
}

// The directory's size isn't always a multiple of its entries', as some tools count the data behind it in
static bool findCodeView(const ByteReader & reader, const UINT64 directory, const UINT32 size,
                         EFI_IMAGE_DEBUG_DIRECTORY_ENTRY & entry)
{
    for (UINT64 offset = 0; offset + sizeof(entry) <= size; offset += sizeof(entry)) {
        if (!reader.read(directory + offset, entry))
            return false;
        if (entry.Type == EFI_IMAGE_DEBUG_TYPE_CODEVIEW)
            return true;
    }
    return false;
}

std::string buildPathOfPe(const ByteReader & reader, const UINT64 sectionHeaders, const UINT16 sectionCount,
                          const EFI_IMAGE_DATA_DIRECTORY & debugDirectory)
{
    const UINT32 address = debugDirectory.VirtualAddress;
    EFI_IMAGE_SECTION_HEADER section;
    for (UINT16 i = 0; i < sectionCount && reader.read(sectionHeaders + i * sizeof(section), section); i++) {
        if (address < section.VirtualAddress || address - section.VirtualAddress >= section.SizeOfRawData)
            continue;
        const UINT64 directory = (UINT64)section.PointerToRawData + (address - section.VirtualAddress);
        EFI_IMAGE_DEBUG_DIRECTORY_ENTRY entry;
        if (!findCodeView(reader, directory, debugDirectory.Size, entry))
            return std::string();
        return pathOfCodeView(reader, entry.FileOffset, entry.SizeOfData);
    }
    return std::string();
}

// Addresses in a TE image count from the start of the PE image it was made of, whose headers were replaced by a
// shorter one. The file offsets of its debug entries are still those of the PE image
std::string buildPathOfTe(const ByteReader & reader, const EFI_IMAGE_TE_HEADER & header)
{
    const EFI_IMAGE_DATA_DIRECTORY directory = header.DataDirectory[EFI_IMAGE_TE_DIRECTORY_ENTRY_DEBUG];
    EFI_IMAGE_DEBUG_DIRECTORY_ENTRY entry;
    if (directory.VirtualAddress < header.StrippedSize
        || !findCodeView(reader, (UINT64)directory.VirtualAddress - header.StrippedSize + sizeof(header),
                         directory.Size, entry)
        || entry.RVA < header.StrippedSize)
        return std::string();
    return pathOfCodeView(reader, (UINT64)entry.RVA - header.StrippedSize + sizeof(header), entry.SizeOfData);
}

std::string moduleNameOfBuildPath(const std::string & path)
{
    std::string name = path.substr(path.find_last_of("\\/") + 1);
    name = name.substr(0, name.find_last_of('.'));
    bool isHexadecimal = true;
    bool hasLetters = false;
    for (size_t i = 0; i < name.size(); i++) {
        const unsigned char character = (unsigned char)name[i];
        isHexadecimal = isHexadecimal && (isxdigit(character) || character == '-');
        hasLetters = hasLetters || isalpha(character);
    }
    if (!hasLetters || (isHexadecimal && name.size() >= MIN_HASH_NAME_SIZE))
        return std::string();
    return name;
}

// The name in the path waits until the files are whole, as a UI section can follow the image
void addBuildPath(ParserContext & context, const UModelIndex & index, const std::string & path)
{
    TreeModel* model = context.model;
    if (path.empty())
        return;
    ItemInfo info;
    info.text("Build path", UString(path.c_str()));
    model->addInfo(index, info.below());
    const std::string name = moduleNameOfBuildPath(path);
    if (!name.empty())
        context.builtModules.push_back(std::make_pair(index, UString(name.c_str())));
}

// Files without a UI section, and images outside of a file, have no other name
void nameBuiltModules(ParserContext & context)
{
    TreeModel* model = context.model;
    for (size_t i = 0; i < context.builtModules.size(); i++) {
        UModelIndex module = context.builtModules[i].first;
        if (model->type(module) != Types::ExecutableImage)
            module = model->findParentOfType(module, Types::File);
        if (!module.isValid() || !model->text(module).isEmpty())
            continue;
        model->setText(module, context.builtModules[i].second);
        model->addInfoLine(module, UString("Module name: ") + context.builtModules[i].second);
    }
    context.builtModules.clear();
}
