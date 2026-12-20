/* insyde_version_table.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Insyde's version table, called through the table of formats.
 */

#include "insyde_version_table.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../databases.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// The bytes of a table and of what can belong to it, or an empty string if none is there
static std::string tableBytes(const ByteReader & reader, const UINT32 offset)
{
    INSYDE_VERSION_TABLE table;
    if (!reader.read(offset, table)
        || memcmp(table.Signature, INSYDE_VERSION_TABLE_SIGNATURE, sizeof(table.Signature)) != 0)
        return std::string();
    const bool separated = table.Separator == INSYDE_VERSION_TABLE_SEPARATOR
        && table.Separator2 == INSYDE_VERSION_TABLE_SEPARATOR
        && table.Separator3 == INSYDE_VERSION_TABLE_SEPARATOR
        && table.Separator4 == INSYDE_VERSION_TABLE_SEPARATOR;
    const UINT64 size = std::min(reader.size() - offset, (UINT64)INSYDE_VERSION_TABLE_MAX_SIZE);
    std::vector<char> bytes;
    if (!separated || !reader.readArray(offset, size, bytes))
        return std::string();
    return std::string(bytes.begin(), bytes.end());
}

static bool hasTextAt(const std::string & bytes, const size_t offset, const std::string & text)
{
    return bytes.size() >= offset + text.size() && bytes.compare(offset, text.size(), text) == 0;
}

// Up to the end of the last field
static UINT32 fieldsSize(const ByteReader & reader, const UINT32 offset)
{
    const std::string bytes = tableBytes(reader, offset);
    if (bytes.empty())
        return 0;
    const std::string ending = INSYDE_VERSION_TABLE_END;
    const size_t end = bytes.find(ending, sizeof(INSYDE_VERSION_TABLE) + sizeof(UINT32));
    UINT32 size = 0;
    if (end != std::string::npos
        && reader.read((UINT64)offset + end - sizeof(size), size)
        && size == end + ending.size())
        return size;

    // Without the last field the name of the compiler is the last one, or a name of the product behind it
    const std::string compiler = INSYDE_VERSION_TABLE_COMPILER;
    const size_t compilerOffset = INSYDE_VERSION_TABLE_COMPILER_END - sizeof(UINT16) - compiler.size();
    if (bytes.size() >= INSYDE_VERSION_TABLE_COMPILER_END
        && hasTextAt(bytes, INSYDE_VERSION_TABLE_RANGES_OFFSET, INSYDE_VERSION_TABLE_RANGES)
        && hasTextAt(bytes, compilerOffset, compiler))
        return (UINT32)std::min(bytes.find((char)ERASED_BYTE, INSYDE_VERSION_TABLE_COMPILER_END), bytes.size());
    return sizeof(INSYDE_VERSION_TABLE);
}

// The blank bytes that align what follows the fields belong to the table
UINT32 insydeVersionTableSize(RawAreaSearch & search, const UINT32 offset)
{
    const UINT32 size = fieldsSize(search.reader, offset);
    const UINT32 unalignedSize = size % INSYDE_VERSION_TABLE_ALIGNMENT;
    if (unalignedSize == 0)
        return size;
    const UINT32 restSize = INSYDE_VERSION_TABLE_ALIGNMENT - unalignedSize;
    if (!isFilledWith(search.reader, (UINT64)offset + size, restSize, ERASED_BYTE))
        return size;
    return size + restSize;
}

static void addBuildDate(ItemInfo & info, const INSYDE_VERSION_TABLE & table)
{
    if (!isBcd(table.Date[0], 0x00, BCD_LAST_BYTE)
        || !isBcd(table.Date[1], 0x01, BCD_LAST_MONTH)
        || !isBcd(table.Date[2], 0x01, BCD_LAST_DAY))
        return;
    info.text("Build date",
              usprintf("%02X.%02X.20%02X %02X:%02X:%02X", table.Date[2], table.Date[1], table.Date[0],
                       table.Time[0], table.Time[1], table.Time[2]));
}

static void addReleaseDate(ItemInfo & info, const UByteArray & data)
{
    const std::string name = INSYDE_VERSION_TABLE_RELEASE_DATE;
    const size_t offset = byteString(data).find(name, sizeof(INSYDE_VERSION_TABLE));
    INSYDE_VERSION_TABLE_DATE date;
    if (offset == std::string::npos || !ByteReader(data).read((UINT64)offset + name.size(), date))
        return;
    if (isBcdDate(date.Day, date.Month, date.Year, 0, INSYDE_VERSION_TABLE_BCD_LAST_YEAR)) {
        info.text("Release date", usprintf("%02X.%02X.20%02X", date.Day, date.Month, date.Year));
        return;
    }
    const bool binaryMonth = date.Month >= 1 && date.Month <= INSYDE_VERSION_TABLE_LAST_MONTH;
    const bool binaryDay = date.Day >= 1 && date.Day <= INSYDE_VERSION_TABLE_LAST_DAY;
    if (date.Year <= INSYDE_VERSION_TABLE_LAST_YEAR && binaryMonth && binaryDay)
        info.text("Release date", usprintf("%02u.%02u.20%02u", date.Day, date.Month, date.Year));
}

// An area without a size has no place, and one that runs past 4 GB is none of the flash
static void addArea(ItemInfo & info, const char* label, const UINT32 offset, const UINT32 size)
{
    if (size == 0) {
        info.text(label, UString("none"));
        return;
    }
    const UINT64 last = (UINT64)offset + size - 1;
    if (last <= UINT32_MAX)
        info.range(label, offset, (UINT32)last);
}

static void addAreas(ItemInfo & info, const UByteArray & data)
{
    INSYDE_VERSION_TABLE_RANGES_FIELD field;
    const std::string name = INSYDE_VERSION_TABLE_RANGES;
    if (!hasTextAt(byteString(data), INSYDE_VERSION_TABLE_RANGES_OFFSET, name)
        || !ByteReader(data).read((UINT64)INSYDE_VERSION_TABLE_RANGES_OFFSET + name.size(), field))
        return;
    addArea(info, "Table area", field.TableOffset, field.TableSize);
    addArea(info, "Microcode area", field.MicrocodeOffset, field.MicrocodeSize);
}

static void addEsrtEntry(ItemInfo & info, const UByteArray & data)
{
    const std::string name = INSYDE_VERSION_TABLE_ESRT;
    const size_t offset = byteString(data).find(name, sizeof(INSYDE_VERSION_TABLE));
    INSYDE_VERSION_TABLE_ESRT_FIELD field;
    if (offset == std::string::npos || !ByteReader(data).read((UINT64)offset + name.size(), field))
        return;
    info.text("ESRT GUID", guidToUString(field.Guid, false));
    info.size("ESRT version", field.Version);
}

USTATUS parseInsydeVersionTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                const UModelIndex & parent)
{
    INSYDE_VERSION_TABLE table;
    if (!ByteReader(data).read(0, table))
        return U_INVALID_PARAMETER;
    const UString version = fieldText(table.Version, sizeof(table.Version));
    const bool withCoreVersion = table.Separator5 == INSYDE_VERSION_TABLE_SEPARATOR;
    const size_t productSize = withCoreVersion ? sizeof(table.Product) : sizeof(table.Product) + 1;
    const UString product = fieldText(table.Product, productSize);
    const UString coreVersion = fieldText(table.CoreVersion, sizeof(table.CoreVersion));

    ItemInfo info;
    info.text("Version", version);
    if (!product.isEmpty())
        info.text("Product", product);
    if (withCoreVersion && !coreVersion.isEmpty())
        info.text("Core version", coreVersion);
    addBuildDate(info, table);
    addReleaseDate(info, data);
    addEsrtEntry(info, data);
    addAreas(info, data);
    context.model->addItem(localOffset, Types::InsydeVersionTable, 0, UString("Insyde version table"), version,
                           info.toString(), UByteArray(), data, UByteArray(),
                           fixedStateInRawArea(context.model, parent), parent);
    return U_SUCCESS;
}
