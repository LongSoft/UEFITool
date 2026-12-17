/* intel_fsp_settings.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include "intel_fsp_settings.h"

#include <cstring>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// The header of the settings with the architecture part behind it, of the kind the component and revision have
struct FspSettings {
    FspSettings() : subtype(0), headerSize(0), hasMemoryPart(false), hasMemoryPart2(false), hasPart(false) { }

    INTEL_FSP_SETTINGS_HEADER header;
    UINT8 subtype;
    UINT32 headerSize;
    bool hasMemoryPart;
    INTEL_FSPM_ARCHITECTURE memoryPart;
    bool hasMemoryPart2;
    INTEL_FSPM_ARCHITECTURE2 memoryPart2;
    bool hasPart;
    INTEL_FSP_ARCHITECTURE part;
};

static UINT8 subtypeOfComponent(const CHAR8 letter)
{
    switch (letter) {
        case INTEL_FSP_SETTINGS_TEMPORARY: return Subtypes::FspTSettings;
        case INTEL_FSP_SETTINGS_MEMORY:    return Subtypes::FspMSettings;
        case INTEL_FSP_SETTINGS_SILICON:   return Subtypes::FspSSettings;
    }
    return 0;
}

static bool isZero(const UINT8* bytes, const UINT32 size)
{
    for (UINT32 i = 0; i < size; i++) {
        if (bytes[i] != 0)
            return false;
    }
    return true;
}

// FSP-M settings always have the architecture part, in one of two layouts by its revision
static bool readMemoryPart(const ByteReader & reader, const UINT64 offset, FspSettings & settings)
{
    const UINT64 partOffset = offset + sizeof(settings.header);
    UINT8 revision = 0;
    if (!reader.read(partOffset, revision))
        return false;
    if (revision < INTEL_FSPM_ARCHITECTURE2_REVISION) {
        settings.hasMemoryPart = reader.read(partOffset, settings.memoryPart);
        settings.headerSize += sizeof(settings.memoryPart);
        return settings.hasMemoryPart;
    }
    settings.hasMemoryPart2 = reader.read(partOffset, settings.memoryPart2);
    settings.headerSize += sizeof(settings.memoryPart2);
    return settings.hasMemoryPart2;
}

static bool readSettings(const ByteReader & reader, const UINT64 offset, FspSettings & settings)
{
    INTEL_FSP_SETTINGS_HEADER & header = settings.header;
    if (!reader.read(offset, header))
        return false;
    const LE_UINT32 value = INTEL_FSP_SETTINGS_VALUE;
    const bool signatureFits =
        memcmp(header.Signature + INTEL_FSP_SETTINGS_VALUE_OFFSET, &value, sizeof(value)) == 0;
    settings.subtype = subtypeOfComponent(header.Signature[sizeof(header.Signature) - 1]);
    if (!signatureFits || settings.subtype == 0 || !isZero(header.Reserved, sizeof(header.Reserved)))
        return false;
    settings.headerSize = sizeof(header);
    if (settings.subtype == Subtypes::FspMSettings)
        return readMemoryPart(reader, offset, settings);
    if (header.Revision < INTEL_FSP_SETTINGS_ALL_PARTS_REVISION)
        return true;
    settings.hasPart = reader.read(offset + sizeof(header), settings.part);
    settings.headerSize += sizeof(settings.part);
    return settings.hasPart;
}

UINT32 intelFspSettingsSize(RawAreaSearch & search, const UINT32 offset)
{
    // Nothing gives the size of the settings, but the build puts them alone into a section
    if (offset != 0)
        return 0;
    FspSettings settings;
    if (!readSettings(search.reader, offset, settings))
        return 0;
    return (UINT32)search.data.size() - offset;
}

static void addArchitecture(const FspSettings & settings, ItemInfo & info)
{
    if (settings.hasMemoryPart) {
        info.number("Architecture revision", settings.memoryPart.Revision);
        info.hex("Stack base", settings.memoryPart.StackBase, 8);
        info.size("Stack size", settings.memoryPart.StackSize);
    }
    if (settings.hasMemoryPart2) {
        info.number("Architecture revision", settings.memoryPart2.Revision);
        info.size("Architecture size", settings.memoryPart2.Length);
        info.hex("Stack base", settings.memoryPart2.StackBase, 8);
        const UINT64 stackSize = settings.memoryPart2.StackSize;
        if (stackSize <= UINT32_MAX)
            info.size("Stack size", (UINT32)stackSize);
        else
            info.hex("Stack size", stackSize);
    }
    if (settings.hasPart) {
        info.number("Architecture revision", settings.part.Revision);
        info.size("Architecture size", settings.part.Length);
    }
}

USTATUS parseIntelFspSettings(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              const UModelIndex & parent)
{
    const ByteReader reader(data);
    FspSettings settings;
    if (!readSettings(reader, 0, settings))
        return U_INVALID_STORE;

    const UString signature = fieldText(settings.header.Signature, sizeof(settings.header.Signature));
    ItemInfo info;
    info.text("Signature", signature);
    info.number("Header revision", settings.header.Revision);
    addArchitecture(settings, info);

    context.model->addItem(localOffset, Types::FspSettings, settings.subtype, UString("FSP settings"), signature,
                           info.lines(), data.left(settings.headerSize), data.mid(settings.headerSize),
                           UByteArray(), fixedStateInRawArea(context.model, parent), parent);
    return U_SUCCESS;
}
