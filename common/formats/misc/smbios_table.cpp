/* smbios_table.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of SMBIOS tables, called for the file that holds one.
 */

#include "smbios_table.h"

#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../ffs.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"

extern const UByteArray SMBIOS_STATIC_DATA_SECTION_GUID // AB56DC60-0057-11DA-A8DB-000102EEE626
    ("\x60\xDC\x56\xAB\x57\x00\xDA\x11\xA8\xDB\x00\x01\x02\xEE\xE6\x26", 16);

struct SmbiosStructure {
    SMBIOS_STRUCTURE_HEADER header;
    UINT32 offset;
    UINT32 size; // With the strings
    UINT32 strings;
};

const char* smbiosTypeName(const UINT8 type)
{
    static const char* const names[] = { "BIOS information",
                                         "System information",
                                         "Baseboard information",
                                         "System enclosure",
                                         "Processor information",
                                         "Memory controller information",
                                         "Memory module information",
                                         "Cache information",
                                         "Port connector information",
                                         "System slots",
                                         "On board devices information",
                                         "OEM strings",
                                         "System configuration options",
                                         "BIOS language information",
                                         "Group associations",
                                         "System event log",
                                         "Physical memory array",
                                         "Memory device",
                                         "32-bit memory error information",
                                         "Memory array mapped address",
                                         "Memory device mapped address",
                                         "Built-in pointing device",
                                         "Portable battery",
                                         "System reset",
                                         "Hardware security",
                                         "System power controls",
                                         "Voltage probe",
                                         "Cooling device",
                                         "Temperature probe",
                                         "Electrical current probe",
                                         "Out-of-band remote access",
                                         "Boot integrity services entry point",
                                         "System boot information",
                                         "64-bit memory error information",
                                         "Management device",
                                         "Management device component",
                                         "Management device threshold data",
                                         "Memory channel",
                                         "IPMI device information",
                                         "System power supply",
                                         "Additional information",
                                         "Onboard devices extended information",
                                         "Management controller host interface",
                                         "TPM device",
                                         "Processor additional information",
                                         "Firmware inventory information",
                                         "String property" };
    if (type < sizeof(names) / sizeof(names[0]))
        return names[type];
    if (type == SMBIOS_INACTIVE)
        return "Inactive structure";
    if (type == SMBIOS_END_OF_TABLE)
        return "End of table";
    if (type >= SMBIOS_FIRST_OEM)
        return "OEM structure";
    return "SMBIOS structure";
}

const char* smbiosFieldName(const UINT8 type, const UINT8 offset)
{
    static const struct {
        UINT8 type;
        UINT8 offset;
        const char* name;
    } fields[] = {
        { SMBIOS_BIOS, 0x04, "BIOS vendor" },
        { SMBIOS_BIOS, 0x05, "BIOS version" },
        { SMBIOS_SYSTEM, 0x04, "System manufacturer" },
        { SMBIOS_SYSTEM, 0x05, "System product name" },
        { SMBIOS_SYSTEM, 0x06, "System version" },
        { SMBIOS_SYSTEM, 0x07, "System serial number" },
        { SMBIOS_SYSTEM, SMBIOS_SYSTEM_UUID, "System UUID" },
        { SMBIOS_SYSTEM, 0x19, "System SKU number" },
        { SMBIOS_SYSTEM, 0x1A, "System family" },
        { SMBIOS_BOARD, 0x04, "Board manufacturer" },
        { SMBIOS_BOARD, 0x05, "Board product name" },
        { SMBIOS_BOARD, 0x06, "Board version" },
        { SMBIOS_BOARD, 0x07, "Board serial number" },
        { SMBIOS_BOARD, 0x08, "Board asset tag" },
        { SMBIOS_CHASSIS, 0x04, "Chassis manufacturer" },
        { SMBIOS_CHASSIS, 0x05, "Chassis type" },
        { SMBIOS_CHASSIS, 0x06, "Chassis version" },
        { SMBIOS_CHASSIS, 0x07, "Chassis serial number" },
        { SMBIOS_CHASSIS, 0x08, "Chassis asset tag" },
        { SMBIOS_CHASSIS, 0x15, "Chassis SKU number" },
    };
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        if (fields[i].type == type && fields[i].offset == offset)
            return fields[i].name;
    }
    return type == SMBIOS_OEM_STRINGS ? "OEM string" : "DMI record";
}

UString smbiosText(const UByteArray & value)
{
    std::string text = byteString(value);
    if (!text.empty() && text[text.size() - 1] == '\0')
        text.erase(text.size() - 1);
    // A lone zero is no text
    bool printable = !text.empty() || value.isEmpty();
    for (size_t i = 0; printable && i < text.size(); i++)
        printable = text[i] >= ' ' && text[i] <= '~';
    if (!printable)
        return hexBytes(byteString(value));
    return UString(text.c_str());
}

UString smbiosValueText(const UINT8 type, const UINT8 offset, const UByteArray & value)
{
    EFI_GUID uuid;
    const bool isUuid =
        type == SMBIOS_SYSTEM && offset == SMBIOS_SYSTEM_UUID && (size_t)value.size() == sizeof(uuid);
    if (isUuid && ByteReader(value).read(0, uuid))
        return guidToUString(uuid, false);
    return smbiosText(value);
}

// The strings behind a formatted area, a line each, as "String 1" and so on. Each ends with a zero
static void describeStrings(const UByteArray & strings, const UINT32 count, ItemInfo & info)
{
    const std::string bytes = byteString(strings);
    size_t start = 0;
    for (UINT32 i = 0; i < count; i++) {
        const size_t end = bytes.find('\0', start);
        if (end == std::string::npos)
            return;
        const std::string label = "String " + std::to_string(i + 1);
        info.text(label.c_str(), smbiosText(strings.mid((int)start, (int)(end - start))));
        start = end + 1;
    }
}

// Reads the structure at the offset and finds the end of its strings. Returns false if it doesn't fit the data
static bool readStructure(const ByteReader & reader, const UINT32 offset, SmbiosStructure & structure)
{
    if (!reader.read(offset, structure.header) || structure.header.Length < sizeof(structure.header))
        return false;
    structure.offset = offset;
    structure.strings = 0;
    UINT64 position = (UINT64)offset + structure.header.Length;
    UINT8 byte = 0;
    UINT8 next = 0;
    if (!reader.read(position, byte) || !reader.read(position + 1, next))
        return false;
    if (byte == 0 && next == 0) {
        structure.size = structure.header.Length + 2;
        return true;
    }
    // Each string ends with a zero, and the one after the last zero is the end of them
    while (byte != 0) {
        while (byte != 0) {
            position++;
            if (!reader.read(position, byte))
                return false;
        }
        structure.strings++;
        position++;
        if (!reader.read(position, byte))
            return false;
    }
    structure.size = (UINT32)(position + 1 - offset);
    return true;
}

// Reads the structures from the start of the data up to the one that ends the table
static bool readTable(const ByteReader & reader, std::vector<SmbiosStructure> & structures, UINT32 & size)
{
    UINT32 offset = 0;
    while (structures.size() < SMBIOS_MAX_STRUCTURES) {
        SmbiosStructure structure;
        if (!readStructure(reader, offset, structure))
            return false;
        structures.push_back(structure);
        offset += structure.size;
        if (structure.header.Type == SMBIOS_END_OF_TABLE) {
            size = offset;
            return true;
        }
    }
    return false;
}

USTATUS parseSmbiosTable(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const UByteArray data = model->body(index);
    std::vector<SmbiosStructure> structures;
    UINT32 size = 0;
    if (!readTable(ByteReader(data), structures, size))
        return U_INVALID_PARAMETER;

    ItemInfo info;
    info.number("Structures", structures.size());
    const UINT32 offset = model->headerSize(index);
    const UModelIndex tableIndex =
        model->addItem(offset, Types::SmbiosTable, 0, UString("SMBIOS table"), UString(), info.toString(),
                       UByteArray(), data.left(size), UByteArray(), Movable, index);
    for (size_t i = 0; i < structures.size(); i++) {
        const SmbiosStructure & structure = structures[i];
        ItemInfo structureInfo;
        structureInfo.number("Type", structure.header.Type);
        structureInfo.size("Formatted size", structure.header.Length);
        structureInfo.number("Strings", structure.strings);
        const UINT32 stringsSize = structure.size - structure.header.Length;
        describeStrings(data.mid(structure.offset + structure.header.Length, stringsSize), structure.strings,
                        structureInfo);
        model->addItem(structure.offset, Types::SmbiosStructure, 0, UString(smbiosTypeName(structure.header.Type)),
                       UString(), structureInfo.toString(), data.mid(structure.offset, structure.header.Length),
                       data.mid(structure.offset + structure.header.Length, stringsSize), UByteArray(), Movable,
                       tableIndex);
    }
    // The free space after the table moves with it, as the table does: a padding of the raw area would fix the
    // section, which can be in compressed data
    if (size < (UINT32)data.size()) {
        const UByteArray rest = data.mid(size);
        model->addItem(offset + size, Types::Padding, getPaddingType(rest), UString("Padding"), UString(),
                       UString(), UByteArray(), rest, UByteArray(), Movable, index);
    }
    return U_SUCCESS;
}
