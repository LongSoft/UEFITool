/* ami_bios_guard_package.cpp

 Copyright (c) 2027, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of AMI's update packages for BIOS Guard.
 */

#include "ami_bios_guard_package.h"

#include <cstring>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../intel/intel_bios_guard.h"

struct PackageBlock {
    UINT32 offset; // In the file
    BiosGuardBlock block;
};

struct PackagePart {
    UINT32 flags;
    std::string option;
    UINT32 blockCount;
    std::string name;
    std::vector<PackageBlock> blocks;
};

struct PackageList {
    std::string index; // Four digits for each part, or empty
    std::vector<PackagePart> parts;
};

static const char* const lineEnd = "\r\n";
static const size_t digitsPerPart = 4;

// A decimal number of the list
static bool readNumber(const std::string & text, UINT32 & number)
{
    const size_t maxDigits = 4;
    const UINT32 base = 10;
    if (text.empty() || text.size() > maxDigits)
        return false;
    number = 0;
    for (const char c : text) {
        if (c < '0' || c > '9')
            return false;
        number = number * base + (UINT32)(c - '0');
    }
    return true;
}

static bool isPrintable(const std::string & text)
{
    for (const char c : text) {
        if (c < ' ' || c > '~')
            return false;
    }
    return !text.empty();
}

// The text up to the separator, which the rest begins behind
static bool takeField(std::string & rest, const char* separator, std::string & field)
{
    const size_t end = rest.find(separator);
    if (end == std::string::npos)
        return false;
    field = rest.substr(0, end);
    rest = rest.substr(end + strlen(separator));
    return isPrintable(field);
}

static bool readPart(const std::string & line, PackagePart & part)
{
    std::string rest = line;
    std::string flags;
    std::string count;
    if (!takeField(rest, " ", flags) || !takeField(rest, " ", part.option) || !takeField(rest, " ;", count))
        return false;
    part.name = rest;
    return readNumber(flags, part.flags) && readNumber(count, part.blockCount) && isPrintable(part.name);
}

static bool readTitle(const std::string & line, std::string & index)
{
    const std::string title = AMI_BIOS_GUARD_PACKAGE_TITLE;
    const std::string mark = AMI_BIOS_GUARD_PACKAGE_INDEX;
    if (line == title)
        return true;
    if (line.compare(0, title.size() + mark.size(), title + mark) != 0)
        return false;
    index = line.substr(title.size() + mark.size());
    return index.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
}

// Reads the list behind the header
static bool readList(const UByteArray & file, const AMI_BIOS_GUARD_PACKAGE_HEADER & header, PackageList & list)
{
    const UINT32 headerSize = header.HeaderSize;
    if (headerSize > AMI_BIOS_GUARD_PACKAGE_MAX_HEADER_SIZE || headerSize > (UINT32)file.size())
        return false;
    // Empty for a size that ends in the fields in front of the list
    std::string text = byteString(file.left((int)headerSize).mid((int)sizeof(header)));
    std::string line;
    if (!takeField(text, lineEnd, line) || !readTitle(line, list.index))
        return false;
    while (!text.empty()) {
        PackagePart part;
        if (list.parts.size() == AMI_BIOS_GUARD_PACKAGE_MAX_PARTS
            || !takeField(text, lineEnd, line)
            || !readPart(line, part))
            return false;
        list.parts.push_back(part);
    }
    return !list.parts.empty() && (list.index.empty() || list.index.size() == list.parts.size() * digitsPerPart);
}

// Reads the blocks of a part, which begin at the offset, and moves it behind them
static bool readBlocks(const ByteReader & reader, UINT32 & offset, PackagePart & part)
{
    for (UINT32 i = 0; i < part.blockCount; i++) {
        PackageBlock block = { };
        block.offset = offset;
        if (!readBiosGuardBlock(reader, offset, block.block) || block.block.header.DataSize == 0)
            return false;
        part.blocks.push_back(block);
        offset += block.block.size;
    }
    return !part.blocks.empty();
}

// Where a part goes in the flash. Returns false if a block doesn't tell or doesn't follow the one in front of it
static bool partAddress(const UByteArray & file, const PackagePart & part, UINT32 & address)
{
    UINT64 next = 0;
    for (size_t i = 0; i < part.blocks.size(); i++) {
        const BiosGuardBlock & block = part.blocks[i].block;
        const UINT32 script = part.blocks[i].offset + (UINT32)sizeof(block.header);
        UINT32 blockAddress = 0;
        if (!biosGuardBlockAddress(file.mid((int)script, (int)(UINT32)block.header.ScriptSize), blockAddress))
            return false;
        if (i == 0) {
            address = blockAddress;
            next = blockAddress;
        }
        if (blockAddress != next)
            return false;
        next += block.header.DataSize;
    }
    return next <= (UINT64)UINT32_MAX + 1;
}

static UByteArray joinedData(const UByteArray & file, const PackagePart & part)
{
    UByteArray data;
    for (const PackageBlock & block : part.blocks)
        data += file.mid((int)(block.offset + block.block.dataOffset), (int)(UINT32)block.block.header.DataSize);
    return data;
}

// The number that the field has in all blocks, or the lowest and the highest one
static UString numbersOf(const PackagePart & part, LE_UINT32 BIOS_GUARD_HEADER::* field)
{
    UINT32 lowest = UINT32_MAX;
    UINT32 highest = 0;
    for (const PackageBlock & block : part.blocks) {
        const UINT32 value = block.block.header.*field;
        lowest = std::min(lowest, value);
        highest = std::max(highest, value);
    }
    return lowest == highest ? usprintf("%Xh", lowest) : usprintf("%Xh-%Xh", lowest, highest);
}

static UString platformsOf(const PackagePart & part)
{
    std::string names;
    std::string last;
    for (const PackageBlock & block : part.blocks) {
        const std::string name = biosGuardPlatformName(block.block.header);
        if (name == last)
            continue;
        if (!names.empty())
            names += ", ";
        names += name;
        last = name;
    }
    return UString(names.c_str());
}

static void addPart(ParserContext & context, const UByteArray & file, const PackageList & list,
                    const size_t number, const UModelIndex & package)
{
    TreeModel* model = context.model;
    const PackagePart & part = list.parts[number];
    const UByteArray data = joinedData(file, part);
    PACKAGE_PART_RECORD record = { };
    if (partAddress(file, part, record.address))
        record.flags |= PackagePartFlags::HasAddress;
    else
        record.address = 0;
    const bool isBackup = (part.flags & AMI_BIOS_GUARD_PART_BACKUP) != 0;
    if (isBackup)
        record.flags |= PackagePartFlags::IsBackup;

    ItemInfo info;
    info.text("Name", UString(part.name.c_str()));
    info.text("Option", UString(part.option.c_str()));
    if (isBackup)
        info.named("Flags", part.flags, UString("backup"));
    else
        info.hex("Flags", part.flags);
    if (!list.index.empty()) {
        const std::string digits = list.index.substr(number * digitsPerPart, digitsPerPart);
        info.hex("Index", strtoul(digits.c_str(), NULL, 16));
    }
    info.number("Blocks", part.blocks.size());
    if ((record.flags & PackagePartFlags::HasAddress) != 0)
        info.range("Written to", record.address, record.address + (UINT32)data.size() - 1);
    else
        info.text("Written to", UString("not known"));
    info.text("Platform", platformsOf(part));
    info.text("BIOS SVN", numbersOf(part, &BIOS_GUARD_HEADER::BiosSvn));
    info.text("EC SVN", numbersOf(part, &BIOS_GUARD_HEADER::EcSvn));

    const UINT32 offset = part.blocks.front().offset;
    const UINT32 size = part.blocks.back().offset + part.blocks.back().block.size - offset;
    const UModelIndex index = model->addItem(offset, Types::AmiBiosGuardPackagePart, 0, UString("Package part"),
                                             UString(part.name.c_str()), info.toString(), UByteArray(),
                                             file.mid((int)offset, (int)size), UByteArray(), package);
    model->addRecord(index, record);

    // The parts of a real package are more than the blocks of packed vendor data that an image can have, so only
    // their size counts
    if (!context.mayUnpack(index, (UINT64)data.size()))
        return;
    context.setUnpackedData(index, data, COMPRESSION_ALGORITHM_CHUNKS);
    context.searchUnpackedData(index);
}

static void tellMisfit(ParserContext & context, const UString & what)
{
    context.msgWarning(AmiPackageMessages::DoesNotFit,
                       UString("File has the mark of an AMI BIOS Guard package, but its ")
                           + what
                           + UString(" doesn't fit, so it is read as an image"));
}

USTATUS parseAmiBiosGuardPackage(ParserContext & context, const UByteArray & file, UModelIndex & index)
{
    AMI_BIOS_GUARD_PACKAGE_HEADER header;
    const ByteReader reader(file);
    if (!reader.read(0, header)
        || memcmp(header.Signature, AMI_BIOS_GUARD_PACKAGE_SIGNATURE, sizeof(header.Signature)) != 0)
        return U_INVALID_PARAMETER;
    PackageList list;
    if (!readList(file, header, list)) {
        tellMisfit(context, UString("header"));
        return U_INVALID_PARAMETER;
    }
    const UINT32 headerSize = header.HeaderSize;
    UINT32 offset = headerSize;
    UINT32 blockCount = 0;
    for (size_t i = 0; i < list.parts.size(); i++) {
        if (!readBlocks(reader, offset, list.parts[i])) {
            tellMisfit(context, usprintf("part %u (%s)", (UINT32)i + 1, list.parts[i].name.c_str()));
            return U_INVALID_PARAMETER;
        }
        blockCount += list.parts[i].blockCount;
    }

    ItemInfo info;
    info.hex("Value at 10h", header.Unknown);
    info.number("Parts", list.parts.size());
    info.number("Blocks", blockCount);
    TreeModel* model = context.model;
    index = model->addItem(0, Types::AmiBiosGuardPackage, 0, UString("AMI BIOS Guard package"), UString(),
                           info.toString(), file.left((int)headerSize), file.mid((int)headerSize), UByteArray());
    for (size_t i = 0; i < list.parts.size(); i++)
        addPart(context, file, list, i, index);
    if (offset < (UINT32)file.size())
        parseGap(context, index, offset - headerSize, (UINT32)file.size() - offset);
    return U_SUCCESS;
}
