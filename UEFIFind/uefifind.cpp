/* uefifind.cpp

Copyright (c) 2016, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "uefifind.h"
#include "../common/utility.h"
#include "../common/formats/uefi/uefi_section.h"
#include "../common/records.h"
#include <cctype>
#include <fstream>
#include <set>
#include <string>


INTN BytePattern::findIn(const UByteArray & data) const
{
    return findPattern(bytes.data(), mask.data(), bytes.size(), reinterpret_cast<const UINT8*>(data.constData()),
                       data.size(), 0);
}

UEFIFind::UEFIFind()
{
    model = new TreeModel();
    ffsParser = new FfsParser(model);
    initDone = false;
}

UEFIFind::~UEFIFind()
{
    delete ffsParser;
    delete model;
    model = NULL;
}

USTATUS UEFIFind::init(const UString & path, const bool deep)
{
    UByteArray buffer;
    if (false == readFileIntoBuffer(path, buffer))
        return U_FILE_OPEN;

    ffsParser->setNonPiParsing(deep);
    USTATUS result = ffsParser->parse(buffer);
    if (result)
        return result;

    initDone = true;
    return U_SUCCESS;
}

// A text as one byte for each character and as two, with the bit open that tells small letters from capital ones
static bool makeTextPatterns(const std::string & text, std::vector<BytePattern> & patterns)
{
    static const UINT8 caseBit = 'a' ^ 'A';
    static const UINT8 wholeByte = 0xFF;
    BytePattern narrow;
    BytePattern wide;
    for (size_t i = 0; i < text.size(); i++) {
        const unsigned char symbol = (unsigned char)text[i];
        if (symbol < ' ' || symbol > '~')
            return false;
        const UINT8 mask = std::isalpha(symbol) ? (UINT8)(wholeByte ^ caseBit) : wholeByte;
        narrow.bytes.push_back(symbol & mask);
        narrow.mask.push_back(mask);
        wide.bytes.push_back(symbol & mask);
        wide.mask.push_back(mask);
        wide.bytes.push_back(0);
        wide.mask.push_back(wholeByte);
    }
    patterns.push_back(narrow);
    patterns.push_back(wide);
    return !text.empty();
}

static bool makePatterns(const UString & pattern, std::vector<BytePattern> & patterns)
{
    const std::string text = pattern.toLocal8Bit();
    const std::string prefix = UEFIFIND_TEXT_PREFIX;
    if (text.compare(0, prefix.size(), prefix) == 0)
        return makeTextPatterns(text.substr(prefix.size()), patterns);
    BytePattern bytes;
    if (!makePattern(text.c_str(), bytes.bytes, bytes.mask))
        return false;
    // One of digits that can be anything is in all data, and says nothing
    if (!isUniformByte(UByteArray(reinterpret_cast<const char*>(bytes.mask.data()), (int)bytes.mask.size()), 0))
        patterns.push_back(bytes);
    return true;
}

USTATUS UEFIFind::findFileRecursive(const UModelIndex index, const std::vector<BytePattern> & patterns,
                                    const UINT8 mode, std::set<std::pair<UModelIndex, UModelIndex>> & files,
                                    const bool sections)
{
    if (!index.isValid())
        return U_SUCCESS;

    bool hasChildren = (model->rowCount(index) > 0);
    for (int i = 0; i < model->rowCount(index); i++) {
        findFileRecursive(index.model()->index(i, index.column(), index), patterns, mode, files, sections);
    }

    // The loop above searched the children of an item, which hold its body or what was packed in it. Only its own
    // header is searched here, and in full mode what crosses from that into a body that isn't packed
    UByteArray data;
    if (hasChildren) {
        if (mode == SEARCH_MODE_HEADER || (mode == SEARCH_MODE_ALL && !model->hasEmptyUncompressedData(index)))
            data = model->header(index);
        else if (mode == SEARCH_MODE_ALL)
            data = model->header(index) + model->body(index);
    }
    else {
        if (mode == SEARCH_MODE_HEADER)
            data = model->header(index);
        else if (mode == SEARCH_MODE_BODY)
            data = model->body(index);
        else
            data = model->header(index) + model->body(index);
    }

    bool isFound = false;
    for (size_t i = 0; i < patterns.size() && !isFound; i++) {
        const INTN offset = patterns[i].findIn(data);
        // For patterns that cross header|body boundary, skip patterns entirely located in body, since
        // children search above has already found them.
        const bool isInChildren = hasChildren && mode == SEARCH_MODE_ALL && offset >= model->headerSize(index);
        isFound = offset >= 0 && !isInChildren;
        if (!isFound && !hasChildren && mode != SEARCH_MODE_HEADER)
            isFound = patterns[i].findIn(model->uncompressedData(index)) >= 0;
    }

    // The sections result pairs a file with the innermost section the pattern is in, none for its header
    if (isFound && sections) {
        const UINT8 type = model->type(index);
        UModelIndex section;
        if (type == Types::Section)
            section = index;
        else if (type != Types::File)
            section = model->findParentOfType(index, Types::Section);
        const UModelIndex file = type == Types::File ? index : model->findParentOfType(index, Types::File);
        files.insert(std::pair<UModelIndex, UModelIndex>(file, section));
    }
    else if (isFound) {
        if (model->type(index) != Types::File) {
            UModelIndex parentFile = model->findParentOfType(index, Types::File);
            if (model->type(index) == Types::Section && model->subtype(index) == EFI_SECTION_FREEFORM_SUBTYPE_GUID)
                files.insert(std::pair<UModelIndex, UModelIndex>(parentFile, index));
            else
                files.insert(std::pair<UModelIndex, UModelIndex>(parentFile, UModelIndex()));
        }
        else {
            files.insert(std::pair<UModelIndex, UModelIndex>(index, UModelIndex()));
        }
    }

    return U_SUCCESS;
}

USTATUS UEFIFind::find(const UINT8 mode, const bool count, const UString & pattern, UString & result,
                       const bool sections)
{
    UModelIndex root = model->index(0, 0);
    std::set<std::pair<UModelIndex, UModelIndex>> files;

    result.clear();

    std::vector<BytePattern> patterns;
    if (!makePatterns(pattern, patterns))
        return U_INVALID_PARAMETER;
    USTATUS returned = findFileRecursive(root, patterns, mode, files, sections);
    if (returned)
        return returned;

    if (count) {
        if (!files.empty())
            result += usprintf("%u\n", (UINT32)files.size());
        return U_SUCCESS;
    }

    for (std::set<std::pair<UModelIndex, UModelIndex>>::const_iterator citer = files.begin(); citer != files.end();
         ++citer) {
        std::pair<UModelIndex, UModelIndex> indexes = *citer;
        FILE_RECORD fileRecord = { };
        (void)model->record(indexes.first, fileRecord);
        result += guidToUString(fileRecord.guid);

        // Section type as UEFIExtract -t takes it, where FF means none
        if (sections)
            result += usprintf(" %02X", indexes.second.isValid() ? model->subtype(indexes.second) : 0xFF);
        // Special case of freeform subtype GUID files
        else if (indexes.second.isValid() && model->subtype(indexes.second) == EFI_SECTION_FREEFORM_SUBTYPE_GUID) {
            const UByteArray data = model->header(indexes.second);
            result += UString(" ")
                + (guidToUString(
                    *reinterpret_cast<const EFI_GUID*>(data.constData() + sizeof(EFI_COMMON_SECTION_HEADER))));
        }

        result += UString("\n");
    }
    return U_SUCCESS;
}
